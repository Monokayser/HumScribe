// HumScribe audio processor: capture, import, background analysis, instant re-detection,
// playback with preview synth and MIDI output, MIDI export, state and per-user settings.
//
// Thread hand-offs (see docs/developer/Architecture.md):
//   audio -> capture thread : lock-free FIFO of mono samples (the take grows off the audio thread)
//   message -> audio        : RtHandoff (atomic pointer swap, old objects freed on the message thread)
//   analysis -> message     : result slot + AsyncUpdater
//   any -> message          : atomics polled by a 30 ms Timer (auto-stop, re-detect, deferred state)
#include "PluginProcessor.h"

#include "HumScribeData.h"

#include "engine/AudioImport.h"
#include "engine/ClipData.h"
#include "engine/Instruments.h"
#include "engine/LayerJob.h"
#include "engine/NotePlayer.h"
#include "engine/PreviewSynth.h"
#include "engine/RtHandoff.h"
#include "engine/TestHooks.h"
#include "engine/UserSettings.h"

#include "hs/Engine.h"
#include "hs/MidiFile.h"
#include "hs/WavIO.h"
#include "hs/NoteOps.h"
#include "hs/Resampler.h"
#include "hs/Separation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>

namespace humscribe
{

namespace
{
    constexpr int kCaptureFifoSize = 1 << 19;     // ~2.7 s at 192 kHz, ~11 s at 48 kHz of slack
    constexpr int kMinScratch = 8192;
    constexpr double kMinTakeSeconds = 0.3;
    constexpr double kSilentPeak = 1.0e-4;
    constexpr int kStateVersion = 1;
    constexpr int kTimerIntervalMs = 30;          // also the re-detect coalescing interval
    constexpr juce::uint32 kLiveCommitQuietMs = 350;
    constexpr juce::uint32 kLiveCommitMaxQuietMs = 2000;
    constexpr int kAuditionCapacity = 32;

    const juce::Identifier kStateType ("HumScribeState");
    const juce::Identifier kNotesType ("NOTES");
    const juce::Identifier kLayersType ("LAYERS");
    const juce::Identifier kLayerType ("LAYER");

    // Display order of the layers; the original song comes last.
    constexpr hs::Stem kLayerOrder[] = { hs::Stem::Vocals, hs::Stem::Drums, hs::Stem::Bass, hs::Stem::Piano, hs::Stem::Other };

    juce::String layerName (int stem)
    {
        return stem < 0 ? juce::String ("Original") : juce::String (hs::stemName ((hs::Stem) stem));
    }

    // Parameters whose change re-creates the notes from the stored analysis.
    const char* const kRedetectParams[] = {
        ParamID::sensitivity, ParamID::minNoteMs, ParamID::smoothing, ParamID::splitRepeated,
        ParamID::monophonic, ParamID::quantize, ParamID::quantizeStrength, ParamID::scaleKey,
        ParamID::scaleType, ParamID::octave, ParamID::tempoMode, ParamID::tempo, ParamID::autoScale,
        ParamID::autoScaleStrength
    };

    juce::String formatDuration (double seconds)
    {
        if (! std::isfinite (seconds) || seconds < 0.0)
            seconds = 0.0;

        if (seconds < 60.0)
            return juce::String (seconds, 1) + " s";

        const int total = juce::roundToInt (seconds);
        const int minutes = total / 60, rest = total % 60;
        return rest == 0 ? juce::String (minutes) + " min"
                         : juce::String (minutes) + " min " + juce::String (rest) + " s";
    }

    juce::String kindNoun (hs::Mode mode)
    {
        switch (mode)
        {
            case hs::Mode::Drums:      return "Drums";
            case hs::Mode::Instrument: return "Notes";
            case hs::Mode::Voice:      break;
        }
        return "Melody";
    }

    juce::String noNotesHint (hs::Mode mode)
    {
        switch (mode)
        {
            case hs::Mode::Drums:
                return "No drum hits were found. Try raising Sensitivity, or play the hits louder and closer to the microphone.";
            case hs::Mode::Instrument:
                return "No notes were found. Try raising Sensitivity, or choose Single melody for a solo line.";
            case hs::Mode::Voice:
                break;
        }
        return "No notes were found. Try raising Sensitivity, or sing or hum louder and closer to the microphone.";
    }

    /** Small helper thread that runs a body repeatedly; the body returns the wait time in ms. */
    class LoopThread : public juce::Thread
    {
    public:
        LoopThread (const juce::String& name, std::function<int()> bodyIn)
            : juce::Thread (name), body (std::move (bodyIn)) {}

        void run() override
        {
            while (! threadShouldExit())
                wait (body());
        }

    private:
        std::function<int()> body;
    };

    /** Runs hs::Engine::analyze for one job at a time. */
    class AnalysisWorker : public juce::Thread
    {
    public:
        struct Job
        {
            std::shared_ptr<const engine::AudioClip> clip;
            hs::Mode mode = hs::Mode::Voice;
            int id = 0;
            /** When set, runs instead of a single analysis (layer separation). */
            std::function<std::shared_ptr<engine::LayerJobOutput> (const hs::RunContext&)> layerTask;
        };

        struct Result
        {
            int id = 0;
            hs::Analysis analysis;
            std::shared_ptr<engine::LayerJobOutput> layers;   // set for a layer task
        };

        AnalysisWorker (hs::Engine& e, std::function<void()> onFinishedIn)
            : juce::Thread ("HumScribe analysis"), engine (e), onFinished (std::move (onFinishedIn)) {}

        ~AnalysisWorker() override { shutdown(); }

        void shutdown()
        {
            {
                std::lock_guard<std::mutex> lock (mutex);
                cancelFlag.store (true);
                pending.reset();
            }
            signalThreadShouldExit();
            notify();
            stopThread (20000);
        }

        void post (Job job)
        {
            {
                std::lock_guard<std::mutex> lock (mutex);
                cancelFlag.store (true);        // abandon whatever is running
                pending = std::move (job);
                result.reset();
                progress.store (0.0f);
            }

            if (! isThreadRunning())
                startThread();

            notify();
        }

        void cancel()
        {
            std::lock_guard<std::mutex> lock (mutex);
            cancelFlag.store (true);
            pending.reset();
        }

        std::optional<Result> takeResult()
        {
            std::lock_guard<std::mutex> lock (mutex);
            auto r = std::move (result);
            result.reset();
            return r;
        }

        float getProgress() const noexcept { return progress.load(); }

        void run() override
        {
            while (! threadShouldExit())
            {
                std::optional<Job> job;
                {
                    std::lock_guard<std::mutex> lock (mutex);
                    if (pending.has_value())
                    {
                        job = std::move (pending);
                        pending.reset();
                        cancelFlag.store (false);
                    }
                }

                if (! job.has_value())
                {
                    wait (-1);
                    continue;
                }

                hs::RunContext ctx;
                ctx.cancel = &cancelFlag;
                ctx.progress = [this] (float p)
                {
                    if (std::isfinite (p) && p > progress.load())
                        progress.store (juce::jlimit (0.0f, 1.0f, p));
                };

                if (job->layerTask)
                {
                    auto layers = job->layerTask (ctx);
                    {
                        std::lock_guard<std::mutex> lock (mutex);
                        result = Result { job->id, {}, std::move (layers) };
                    }
                    onFinished();
                    continue;
                }

                const hs::AudioView view { job->clip->samples.data(), job->clip->samples.size(), job->clip->sampleRate };
                auto analysis = engine.analyze (view, job->mode, ctx);

                if (cancelFlag.load() && analysis.ok)
                {
                    analysis.ok = false;
                    analysis.error = "cancelled";
                }

                {
                    std::lock_guard<std::mutex> lock (mutex);
                    result = Result { job->id, std::move (analysis), nullptr };
                }

                onFinished();
            }
        }

    private:
        hs::Engine& engine;
        std::function<void()> onFinished;
        std::mutex mutex;
        std::optional<Job> pending;
        std::optional<Result> result;
        std::atomic<bool> cancelFlag { false };
        std::atomic<float> progress { 0.0f };
    };

    struct ClipRef
    {
        std::shared_ptr<const engine::AudioClip> clip;
    };

    struct AuditionRequest
    {
        int pitch = 60;
        float velocity = 0.8f;
        bool drum = false;
    };

    enum class StopReason { User, Limit, RateChange };
}

//==============================================================================
namespace
{
    /** Where the AI runtime (ONNX Runtime) is looked for, in order:
         1. next to this module (development builds; also a self-contained copy if someone puts one there).
            On Windows currentExecutableFile is the module containing this code (GetModuleHandleEx
            FROM_ADDRESS in juce_Threads_windows), i.e. the .vst3/.dll inside a host, not the host's .exe;
         2. the shared folder the installer uses for all users: Common Files\HumScribe;
         3. the shared folder of a "me only" install: %LOCALAPPDATA%\Programs\Common\HumScribe.
        One shared copy serves the VST3, LV2 and Standalone builds, so it is installed once, not three
        times. When nothing is found, the first location is returned so the error message names it. */
    /** The folders the AI runtime and models are looked for in, in order (see findAiRuntime). */
    juce::Array<juce::File> runtimeFolders()
    {
        juce::Array<juce::File> folders { juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory() };
       #if JUCE_WINDOWS
        const auto common = juce::SystemStats::getEnvironmentVariable ("CommonProgramFiles", {});
        if (juce::File::isAbsolutePath (common))
            folders.add (juce::File (common).getChildFile ("HumScribe"));
        const auto local = juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {});
        if (juce::File::isAbsolutePath (local))
            folders.add (juce::File (local).getChildFile ("Programs").getChildFile ("Common").getChildFile ("HumScribe"));
       #endif
        return folders;
    }

    juce::File findAiRuntime()
    {
        for (const auto& folder : runtimeFolders())
        {
            const auto f = folder.getChildFile (HS_ORT_RUNTIME_NAME);
            if (f.existsAsFile())
                return f;
        }
        return runtimeFolders().getFirst().getChildFile (HS_ORT_RUNTIME_NAME);
    }
}

namespace
{
    constexpr const char* kSeparationModelName = "spleeter-5stems.onnx";

    /** The layer separation model: HUMSCRIBE_SEPARATION_MODEL (development and tests), else the first
        runtime folder that has it (next to this module, the all-users folder, the "me only" folder). */
    juce::File findSeparationModel()
    {
        const auto env = juce::SystemStats::getEnvironmentVariable ("HUMSCRIBE_SEPARATION_MODEL", {});
        if (env == "none")   // tests: behave as if no model were installed
            return {};
        if (env.isNotEmpty() && juce::File::isAbsolutePath (env) && juce::File (env).existsAsFile())
            return juce::File (env);
        // Every runtime folder is searched, not only the one the runtime was taken from: an older
        // all-users install (without the model) and a newer "me only" install (with it) can coexist.
        for (const auto& folder : runtimeFolders())
        {
            const auto f = folder.getChildFile (kSeparationModelName);
            if (f.existsAsFile())
                return f;
        }
        return runtimeFolders().getFirst().getChildFile (kSeparationModelName);
    }

    juce::File layersTempRoot()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("HumScribe").getChildFile ("Layers");
    }
}

struct HumScribeProcessor::Impl : private juce::Timer,
                                  private juce::AsyncUpdater,
                                  private juce::ChangeListener,
                                  private juce::AudioProcessorValueTreeState::Listener,
                                  private juce::AudioProcessorListener
{
    explicit Impl (HumScribeProcessor& o)
        : owner (o),
          worker (engine, [this] { triggerAsyncUpdate(); }),
          aiThread ("HumScribe AI check", [this] { return runAiCheck(); }),
          drainer ("HumScribe capture", [this] { return drainLoop(); })
    {
        auto& vts = owner.apvts;
        pMode          = vts.getRawParameterValue (ParamID::mode);
        pImportContent = vts.getRawParameterValue (ParamID::importContent);
        pSensitivity   = vts.getRawParameterValue (ParamID::sensitivity);
        pMinNoteMs     = vts.getRawParameterValue (ParamID::minNoteMs);
        pSmoothing     = vts.getRawParameterValue (ParamID::smoothing);
        pSplitRepeated = vts.getRawParameterValue (ParamID::splitRepeated);
        pMonophonic    = vts.getRawParameterValue (ParamID::monophonic);
        pQuantize      = vts.getRawParameterValue (ParamID::quantize);
        pQuantStrength = vts.getRawParameterValue (ParamID::quantizeStrength);
        pScaleKey      = vts.getRawParameterValue (ParamID::scaleKey);
        pScaleType     = vts.getRawParameterValue (ParamID::scaleType);
        pOctave        = vts.getRawParameterValue (ParamID::octave);
        pTempoMode     = vts.getRawParameterValue (ParamID::tempoMode);
        pTempo         = vts.getRawParameterValue (ParamID::tempo);
        pMonitor       = vts.getRawParameterValue (ParamID::monitor);
        pPlayAudio     = vts.getRawParameterValue (ParamID::playAudio);
        pPlayNotes     = vts.getRawParameterValue (ParamID::playNotes);
        pPreviewLevel  = vts.getRawParameterValue (ParamID::previewLevel);
        pAutoScale     = vts.getRawParameterValue (ParamID::autoScale);
        pAutoStrength  = vts.getRawParameterValue (ParamID::autoScaleStrength);
        pInstrument    = vts.getRawParameterValue (ParamID::instrument);

        for (auto* id : kRedetectParams)
            vts.addParameterListener (id, this);

        owner.addListener (this);
        owner.document.addChangeListener (this);

        formats.registerBasicFormats();

        engine.configureAi (findAiRuntime().getFullPathName().toStdString(),
                            HumScribeData::nmp_onnx, (size_t) HumScribeData::nmp_onnxSize);

        captureData.allocate ((size_t) kCaptureFifoSize, true);
        allocateScratch (kMinScratch);
        rt.synth.prepare (rt.sampleRate);
        rt.player.prepare (rt.sampleRate);
        rt.previewGain.reset (rt.sampleRate, 0.02);
        rt.previewGain.setCurrentAndTargetValue (pPreviewLevel->load());
        rt.limiterEnv = 0.0f;
        rt.limiterRelease = (float) std::exp (-1.0 / (0.15 * rt.sampleRate));
        rt.monitorGain = pMonitor->load() > 0.5f ? 1.0f : 0.0f;

        clipHandoff.publish (std::make_unique<ClipRef>());
        notesHandoff.publish (engine::NoteList::fromNotes ({}, hs::Mode::Voice));

        drainer.startThread();
        startTimer (kTimerIntervalMs);

        // Separated layers of sessions that ended without cleaning up (a crash, a killed host).
        const auto cutoff = juce::Time::getCurrentTime() - juce::RelativeTime::days (2.0);
        for (const auto& entry : juce::RangedDirectoryIterator (layersTempRoot(), false, "*", juce::File::findDirectories))
            if (entry.getModificationTime() < cutoff)
                entry.getFile().deleteRecursively();
    }

    ~Impl() override
    {
        stopTimer();
        cancelPendingUpdate();

        for (auto* id : kRedetectParams)
            owner.apvts.removeParameterListener (id, this);

        owner.removeListener (this);
        owner.document.removeChangeListener (this);

        capturing.store (false);
        waitForCaptureIdle();

        worker.shutdown();
        aiThread.stopThread (60000);
        drainer.stopThread (5000);
    }

    //==========================================================================
    HumScribeProcessor& owner;
    juce::SharedResourcePointer<engine::UserSettings> settings;
    hs::Engine engine;
    hs::StemSeparator separator;   // analysis thread only (loaded on first use)
    juce::AudioFormatManager formats;

    std::atomic<float>* pMode = nullptr;
    std::atomic<float>* pAutoScale = nullptr;
    std::atomic<float>* pAutoStrength = nullptr;
    std::atomic<float>* pInstrument = nullptr;
    // Key found by the last detection (written on the message thread, read from anywhere).
    mutable std::atomic<int> detectedRoot { 0 }, detectedScale { 0 };
    mutable std::atomic<float> detectedConfidence { 0.0f };
    std::atomic<float>* pImportContent = nullptr;
    std::atomic<float>* pSensitivity = nullptr;
    std::atomic<float>* pMinNoteMs = nullptr;
    std::atomic<float>* pSmoothing = nullptr;
    std::atomic<float>* pSplitRepeated = nullptr;
    std::atomic<float>* pMonophonic = nullptr;
    std::atomic<float>* pQuantize = nullptr;
    std::atomic<float>* pQuantStrength = nullptr;
    std::atomic<float>* pScaleKey = nullptr;
    std::atomic<float>* pScaleType = nullptr;
    std::atomic<float>* pOctave = nullptr;
    std::atomic<float>* pTempoMode = nullptr;
    std::atomic<float>* pTempo = nullptr;
    std::atomic<float>* pMonitor = nullptr;
    std::atomic<float>* pPlayAudio = nullptr;
    std::atomic<float>* pPlayNotes = nullptr;
    std::atomic<float>* pPreviewLevel = nullptr;

    // Session (message thread unless atomic)
    std::atomic<int> state { (int) SessionState::Empty };
    juce::CriticalSection statusLock;
    StatusMessage status;
    juce::String sourceName;
    std::shared_ptr<const engine::AudioClip> clip;
    std::shared_ptr<const hs::Analysis> analysis;
    std::atomic<double> detectedTempo { 0.0 };
    std::atomic<double> audioLength { 0.0 };
    std::atomic<double> audioRate { 44100.0 };

    // Imported file, so layer separation can re-read it in stereo.
    juce::File sourceFile;
    juce::int64 sourceSkip = 0, sourceLength = 0;
    juce::String sourceFileName;

    // Layers (message thread)
    struct Layer
    {
        int stem = -1;                                   // hs::Stem, or -1 for the original song
        hs::Mode mode = hs::Mode::Instrument;
        juce::File audioFile;
        std::shared_ptr<const engine::AudioClip> clip;   // loaded when first shown
        std::shared_ptr<const hs::Analysis> analysis;
        NoteDocument::State notes;                       // held in the document while active
        juce::ValueTree savedNotes;                      // notes as a tree, for the plugin state
        bool silent = false;
        std::vector<float> peakMin, peakMax;             // per engine::kLayerPeakBlock samples at 44.1 kHz
        bool hearAudio = false, hearNotes = true;        // "All tracks" playback
    };
    bool allView = false;
    std::vector<Layer> layers;
    int activeLayer = -1;
    juce::File layersFolder;
    std::atomic<int> layerStage { -1 };                 // see engine::runLayerJob; -1 = not running
    std::mutex layersCacheMutex;
    juce::ValueTree layersCache;                         // for getStateInformation off the message thread

    // Capture
    juce::AbstractFifo captureFifo { kCaptureFifoSize };
    juce::HeapBlock<float> captureData;
    std::atomic<bool> capturing { false }, captureBusy { false };
    std::atomic<bool> autoStopped { false }, rateChangeStop { false }, captureOverflow { false };
    std::atomic<juce::int64> capturedSamples { 0 }, maxCaptureSamples { 0 };
    std::mutex takeMutex;
    engine::AudioClip take;

    // Metering
    std::atomic<float> inputLevel { 0.0f };
    std::atomic<bool> clipFlag { false }, sawSignal { false };
    std::atomic<juce::uint32> lastProcessMs { 0 };   // when the host last called processBlock
    std::atomic<juce::uint32> recordStartMs { 0 };

    // Host
    std::atomic<double> hostSampleRate { 44100.0 }, hostBpm { 0.0 };
    std::atomic<bool> hostHasTempo { false };

    // Playback (message -> audio)
    engine::RtHandoff<ClipRef> clipHandoff;
    engine::RtHandoff<engine::NoteList> notesHandoff;
    std::atomic<bool> playRequested { false }, releaseFlush { false }, endReached { false };
    std::atomic<int> seekSerial { 0 };
    std::atomic<double> seekSeconds { 0.0 }, playheadSeconds { 0.0 };
    juce::AbstractFifo auditionFifo { kAuditionCapacity };
    std::array<AuditionRequest, kAuditionCapacity> auditionSlots {};

    // Audio-thread state
    struct RtState
    {
        double sampleRate = 44100.0;
        bool playing = false;
        juce::int64 pos = 0;
        int lastSeekSerial = 0;
        float monitorGain = 1.0f;
        float clipGain = 1.0f;        // recording playback gain, ramped so muting never clicks
        bool notesWereAudible = true; // for releasing sounding notes when all notes are muted
        int fadeRemaining = 0, fadeLength = 1;
        juce::int64 fadePos = 0;
        engine::NotePlayer player;
        engine::PreviewSynth synth;
        engine::NoteEventBuffer events;
        int instrument = -1;   // last value passed to synth.setInstrument
        juce::SmoothedValue<float> previewGain;
        float limiterEnv = 0.0f;        // peak envelope of the preview sound (QA-210)
        float limiterRelease = 0.9998f; // per-sample envelope decay, set from the sample rate
        std::vector<float> mono, work, synthOut;
    } rt;

    static constexpr float kPreviewCeiling = 0.891f;   // -1 dBFS

    /** Peak limiter for the preview sound: instant attack, ~150 ms release, so big full-velocity
        chords never go over -1 dBFS while normal playing passes untouched. */
    void limitPreview (float* data, int n) noexcept
    {
        float env = rt.limiterEnv;
        for (int i = 0; i < n; ++i)
        {
            env = std::max (std::abs (data[i]), env * rt.limiterRelease);
            if (env > kPreviewCeiling)
                data[i] *= kPreviewCeiling / env;
        }
        rt.limiterEnv = env < 1.0e-6f ? 0.0f : env;   // no denormals in silence
    }

    // Analysis
    AnalysisWorker worker;
    int currentJobId = 0;

    // AI check
    LoopThread aiThread;
    juce::CriticalSection aiLock;
    AiStatus aiStatus;
    std::atomic<bool> aiResultReady { false };

    // Capture drain thread
    LoopThread drainer;

    // Re-detection
    std::atomic<bool> redetectPending { false };
    std::atomic<juce::uint32> lastParamChangeMs { 0 };
    std::atomic<int> paramGestures { 0 };
    bool liveOpen = false;

    // State persistence
    std::mutex notesCacheMutex;
    juce::ValueTree notesCache;
    struct PendingSession { juce::ValueTree notes; juce::ValueTree layers; double tempo = 0.0; };
    std::mutex pendingMutex;
    std::optional<PendingSession> pendingSession;

    //==========================================================================
    SessionState getState() const noexcept { return (SessionState) state.load(); }
    void setState (SessionState s) noexcept { state.store ((int) s); }

    void broadcast() { owner.sendChangeMessage(); }

    void setStatus (const juce::String& text, bool isError)
    {
        {
            const juce::ScopedLock sl (statusLock);
            if (status.text == text && status.isError == isError)
                return;
            status.text = text;
            status.isError = isError;
            ++status.serial;
        }
        broadcast();
    }

    StatusMessage getStatus() const
    {
        const juce::ScopedLock sl (statusLock);
        return status;
    }

    hs::Mode engineMode() const
    {
        switch ((InputMode) juce::roundToInt (pMode->load()))
        {
            case InputMode::Drums:      return hs::Mode::Drums;
            case InputMode::Instrument: return hs::Mode::Instrument;
            case InputMode::Import:
                switch ((ImportContent) juce::roundToInt (pImportContent->load()))
                {
                    case ImportContent::Melody: return hs::Mode::Voice;
                    case ImportContent::Drums:  return hs::Mode::Drums;
                    case ImportContent::Layers:
                    case ImportContent::Polyphonic: break;
                }
                return hs::Mode::Instrument;
            case InputMode::Voice: break;
        }
        return hs::Mode::Voice;
    }

    double effectiveTempo() const
    {
        double bpm = 0.0;
        if (juce::roundToInt (pTempoMode->load()) == (int) TempoMode::Manual)
            bpm = pTempo->load();
        else if (hostHasTempo.load())
            bpm = hostBpm.load();
        else if (detectedTempo.load() > 0.0)
            bpm = detectedTempo.load();

        return (std::isfinite (bpm) && bpm >= 20.0 && bpm <= 400.0) ? bpm : 120.0;
    }

    double timelineLength() const
    {
        double length = audioLength.load();
        for (const auto& n : owner.document.getNotes())
            length = std::max (length, n.end);
        return length;
    }

    //==========================================================================
    // Notes pipeline
    hs::Settings makeSettings() const
    {
        hs::Settings s;
        const float sensitivity = juce::jlimit (0.0f, 1.0f, pSensitivity->load());
        s.voice.sensitivity = s.drums.sensitivity = s.instrument.sensitivity = sensitivity;
        s.voice.minNoteMs = s.instrument.minNoteMs = pMinNoteMs->load();
        s.voice.smoothing = juce::jlimit (0.0f, 1.0f, pSmoothing->load());
        s.voice.splitRepeated = pSplitRepeated->load() > 0.5f;
        s.instrument.monophonic = pMonophonic->load() > 0.5f;
        return s;
    }

    void postProcess (std::vector<hs::Note>& notes, const hs::Analysis& source) const
    {
        const auto mode = source.mode;
        if (mode != hs::Mode::Drums)
        {
            // Key detection runs on the notes as detected, before any correction, so the display
            // always shows what was actually performed.
            const auto guess = hs::detectScale (notes);
            detectedRoot.store (guess.root);
            detectedScale.store ((int) guess.scale);
            detectedConfidence.store (guess.confidence);

            const int octave = juce::roundToInt (pOctave->load());
            if (octave != 0)
                hs::transpose (notes, octave * 12);

            const auto manualScale = (hs::Scale) juce::jlimit (0, (int) hs::Scale::Count - 1, juce::roundToInt (pScaleType->load()));
            if (mode == hs::Mode::Voice && pAutoScale->load() > 0.5f && manualScale == hs::Scale::Chromatic)
            {
                // Gentle: short slips only. Smart (default): also notes the singer audibly leaned toward
                // a key note, judged from the pitch track. Strong: every note into the key. Voice mode
                // only: on piano (Instrument mode) the errors are extra notes, not slips, and correction
                // lowered F1 (QA-201). Manual Key/Scale below stays strict and works in both modes.
                hs::KeyCorrectionOptions options;
                options.strength = (hs::CorrectionStrength) juce::jlimit (0, 2, juce::roundToInt (pAutoStrength->load()));
                hs::correctToKey (notes, guess, options, &source.voice);
            }
            else if (manualScale != hs::Scale::Chromatic)
            {
                // A key chosen by hand always wins over automatic correction.
                hs::snapToScale (notes, juce::jlimit (0, 11, juce::roundToInt (pScaleKey->load())), manualScale);
            }
        }
        else
        {
            detectedScale.store ((int) hs::Scale::Chromatic);
        }

        const auto q = quantizeChoiceFromIndex (juce::roundToInt (pQuantize->load()));
        if (q.division > 0)
        {
            hs::QuantizeOptions options;
            options.bpm = effectiveTempo();
            options.division = q.division;
            options.triplet = q.triplet;
            options.strength = juce::jlimit (0.0f, 1.0f, pQuantStrength->load());
            hs::quantize (notes, options);
        }
    }

    std::vector<hs::Note> buildNotes (const hs::Analysis& a) const
    {
        auto notes = hs::Engine::decode (a, makeSettings());
        postProcess (notes, a);
        return notes;
    }

    void publishNotes()
    {
        if (allView && ! layers.empty())
            notesHandoff.publish (combinedNoteList());
        else
            notesHandoff.publish (engine::NoteList::fromNotes (owner.document.getNotes(), owner.document.getKind()));
        auto tree = owner.document.toValueTree();
        {
            std::lock_guard<std::mutex> lock (notesCacheMutex);
            notesCache = tree;
        }
        updateLayersCache (tree);
    }

    //==========================================================================
    // Layers
    bool layersRequested() const
    {
        return (InputMode) juce::roundToInt (pMode->load()) == InputMode::Import
            && (ImportContent) juce::roundToInt (pImportContent->load()) == ImportContent::Layers;
    }

    /** The layers as a tree for the plugin state (the shown layer's notes come from `activeTree`). */
    void updateLayersCache (const juce::ValueTree& activeTree)
    {
        juce::ValueTree tree;
        if (! layers.empty())
        {
            tree = juce::ValueTree (kLayersType);
            tree.setProperty ("active", activeLayer, nullptr);
            for (int i = 0; i < (int) layers.size(); ++i)
            {
                const auto& l = layers[(size_t) i];
                juce::ValueTree child (kLayerType);
                child.setProperty ("stem", l.stem, nullptr);
                child.setProperty ("silent", l.silent, nullptr);
                const auto notes = i == activeLayer ? activeTree : l.savedNotes;
                if (notes.isValid())
                    child.appendChild (notes.createCopy(), nullptr);
                tree.appendChild (child, nullptr);
            }
        }
        std::lock_guard<std::mutex> lock (layersCacheMutex);
        layersCache = tree;
    }

    static juce::ValueTree notesTreeOf (const NoteDocument::State& state)
    {
        NoteDocument tmp;
        auto copy = state;
        tmp.restoreState (std::move (copy));
        return tmp.toValueTree();
    }

    void deleteLayersFolder()
    {
        if (layersFolder != juce::File() && layersFolder.isAChildOf (layersTempRoot()))
            layersFolder.deleteRecursively();
        layersFolder = juce::File();
    }

    void clearLayers()
    {
        layers.clear();
        activeLayer = -1;
        allView = false;
        deleteLayersFolder();
        updateLayersCache ({});
    }

    /** The original song's clip (what a new separation or analysis of "the song" uses). */
    std::shared_ptr<const engine::AudioClip> originalClip() const
    {
        for (const auto& l : layers)
            if (l.stem < 0)
                return l.clip;
        return clip;
    }

    void installSharedClip (std::shared_ptr<const engine::AudioClip> shared, const juce::String& name)
    {
        clip = shared;
        auto ref = std::make_unique<ClipRef>();
        ref->clip = shared;
        clipHandoff.publish (std::move (ref));
        audioRate.store (shared != nullptr ? shared->sampleRate : 44100.0);
        audioLength.store (shared != nullptr ? shared->lengthSeconds() : 0.0);
        sourceName = name;
    }

    void updateDetectedScaleFromDocument()
    {
        if (owner.document.getKind() == hs::Mode::Drums)
        {
            detectedScale.store ((int) hs::Scale::Chromatic);
            return;
        }
        const auto guess = hs::detectScale (owner.document.getNotes());
        detectedRoot.store (guess.root);
        detectedScale.store ((int) guess.scale);
        detectedConfidence.store (guess.confidence);
    }

    void activateLayer (int index)
    {
        if (index < 0 || index >= (int) layers.size() || (index == activeLayer && ! allView))
            return;
        if (index == activeLayer && allView)
        {
            allView = false;
            auto& same = layers[(size_t) index];
            if (same.clip == nullptr && same.audioFile.existsAsFile())
                same.clip = engine::loadLayerClip (same.audioFile);
            installSharedClip (same.clip, sourceFileName.isNotEmpty() ? sourceFileName + " - " + layerName (same.stem) : layerName (same.stem));
            publishNotes();
            broadcast();
            return;
        }
        allView = false;

        commitLiveRedetect();
        redetectPending.store (false);

        if (activeLayer >= 0)
        {
            auto& old = layers[(size_t) activeLayer];
            old.savedNotes = owner.document.toValueTree();
            old.notes = owner.document.takeState();
            old.analysis = analysis;
        }

        auto& l = layers[(size_t) index];
        if (l.clip == nullptr && l.audioFile.existsAsFile())
            l.clip = engine::loadLayerClip (l.audioFile);

        installSharedClip (l.clip, sourceFileName.isNotEmpty() ? sourceFileName + " - " + layerName (l.stem) : layerName (l.stem));
        // Only the shown layer's audio (and the original song) stay in memory.
        for (auto& other : layers)
            if (&other != &l && other.stem >= 0)
                other.clip.reset();
        analysis = l.analysis;
        owner.document.restoreState (std::move (l.notes));
        l.notes = {};
        activeLayer = index;

        updateDetectedScaleFromDocument();
        publishNotes();
        broadcast();
    }

    const std::vector<hs::Note>& layerNotesRef (int i) const
    {
        return i == activeLayer ? owner.document.getNotes() : layers[(size_t) i].notes.current.notes;
    }

    hs::Mode layerKind (int i) const
    {
        return i == activeLayer ? owner.document.getKind() : layers[(size_t) i].notes.current.kind;
    }

    std::unique_ptr<engine::NoteList> combinedNoteList() const
    {
        std::vector<engine::NoteList::Layer> parts;
        for (int i = 0; i < (int) layers.size(); ++i)
            if (layers[(size_t) i].hearNotes)
                parts.push_back ({ &layerNotesRef (i), layerKind (i) });
        return engine::NoteList::fromLayers (parts);
    }

    /** The audio of "All tracks": the original song and/or the chosen layers, mixed at 44.1 kHz. */
    std::shared_ptr<const engine::AudioClip> buildAllTracksClip() const
    {
        auto mixClip = std::make_shared<engine::AudioClip>();
        mixClip->sampleRate = hs::kSeparationSampleRate;
        auto add = [&mixClip] (const std::vector<float>& s)
        {
            if (mixClip->samples.size() < s.size())
                mixClip->samples.resize (s.size(), 0.0f);
            for (size_t i = 0; i < s.size(); ++i)
                mixClip->samples[i] += s[i];
        };
        try
        {
            for (const auto& l : layers)
            {
                if (! l.hearAudio)
                    continue;
                if (l.stem < 0)
                {
                    if (l.clip == nullptr || l.clip->samples.empty())
                        continue;
                    if (std::abs (l.clip->sampleRate - hs::kSeparationSampleRate) < 0.5)
                        add (l.clip->samples);
                    else
                        add (hs::resample (l.clip->samples.data(), l.clip->samples.size(), l.clip->sampleRate, hs::kSeparationSampleRate));
                }
                else if (auto c = l.clip != nullptr ? l.clip : engine::loadLayerClip (l.audioFile))
                {
                    add (c->samples);
                }
            }
        }
        catch (const std::bad_alloc&)
        {
            mixClip->samples.clear();
        }
        engine::rebuildPeaks (*mixClip);
        return mixClip;
    }

    void showAllTracks()
    {
        if (layers.empty())
            return;
        commitLiveRedetect();
        allView = true;
        installSharedClip (buildAllTracksClip(), sourceFileName.isNotEmpty() ? sourceFileName + " - All tracks" : juce::String ("All tracks"));
        publishNotes();
        broadcast();
    }

    std::shared_ptr<engine::LayerJobOutput> runLayerTask (const engine::LayerJobInput& input, const hs::RunContext& ctx)
    {
        return std::make_shared<engine::LayerJobOutput> (engine::runLayerJob (input, separator, engine, ctx, layerStage));
    }

    bool startLayerAnalysis()
    {
        auto mix = originalClip();
        if (mix == nullptr || mix->samples.empty())
            return false;

        engine::LayerJobInput input;
        input.sourceFile = sourceFile;
        input.sourceSkip = sourceSkip;
        input.sourceLength = sourceLength;
        input.monoClip = mix;
        input.runtimeLibrary = findAiRuntime();
        input.modelFile = findSeparationModel();
        input.outputFolder = layersTempRoot().getChildFile (juce::Uuid().toDashedString());

        commitLiveRedetect();
        ++currentJobId;
        layerStage.store (0);
        AnalysisWorker::Job job;
        job.clip = mix;
        job.mode = hs::Mode::Instrument;
        job.id = currentJobId;
        job.layerTask = [this, input] (const hs::RunContext& ctx) { return runLayerTask (input, ctx); };
        worker.post (std::move (job));
        setState (SessionState::Analyzing);
        setStatus ({}, false);
        broadcast();
        return true;
    }

    void applyLayerResult (std::shared_ptr<engine::LayerJobOutput> out)
    {
        layerStage.store (-1);
        const auto folder = out != nullptr && ! out->layers.empty() ? out->layers.front().audioFile.getParentDirectory() : juce::File();

        if (out == nullptr || ! out->ok)
        {
            if (folder != juce::File() && folder.isAChildOf (layersTempRoot()))
                folder.deleteRecursively();
            setState (stateAfterAnalysisEnds());
            const auto error = out != nullptr ? juce::String::fromUTF8 (out->error.c_str()) : juce::String();
            if (error == "cancelled")
                setStatus ("Analysis cancelled.", false);
            else
                setStatus (error.isNotEmpty() ? error : juce::String ("Layer separation failed. Try again."), true);
            broadcast();
            return;
        }

        commitLiveRedetect();
        redetectPending.store (false);

        // Keep the original song, drop the previous layers (and their files).
        auto mix = originalClip();
        const auto mixAnalysisLayer = std::find_if (layers.begin(), layers.end(), [] (const Layer& l) { return l.stem < 0; });
        std::shared_ptr<const hs::Analysis> mixAnalysis = mixAnalysisLayer != layers.end() ? mixAnalysisLayer->analysis : nullptr;
        if (activeLayer >= 0 && layers[(size_t) activeLayer].stem < 0)
            mixAnalysis = analysis;
        if (layers.empty())
            mixAnalysis = analysis;
        clearLayers();
        layersFolder = folder;

        // One tempo for every layer: the drums know it best.
        double bpm = 0.0;
        for (const auto& l : out->layers)
            if (l.stem == hs::Stem::Drums && l.analysis != nullptr && std::isfinite (l.analysis->bpm) && l.analysis->bpm > 0.0)
                bpm = l.analysis->bpm;
        for (const auto& l : out->layers)
            if (bpm <= 0.0 && l.analysis != nullptr && std::isfinite (l.analysis->bpm) && l.analysis->bpm > 0.0)
                bpm = l.analysis->bpm;
        if (bpm > 0.0)
            detectedTempo.store (bpm);

        std::vector<Layer> built;
        juce::StringArray summary;
        for (auto stem : kLayerOrder)
        {
            const auto& src = out->layers[(size_t) stem];
            Layer l;
            l.stem = (int) stem;
            l.mode = hs::stemMode (stem);
            l.audioFile = src.audioFile;
            l.analysis = src.analysis;
            l.silent = src.silent;
            l.peakMin = src.peakMin;
            l.peakMax = src.peakMax;
            l.hearNotes = ! src.silent;

            std::vector<hs::Note> notes;
            if (l.analysis != nullptr)
            {
                notes = hs::Engine::decode (*l.analysis, makeSettings());
                postProcess (notes, *l.analysis);
            }
            if (! notes.empty())
                summary.add (layerName (l.stem) + " " + juce::String ((int) notes.size()));

            owner.document.clear();
            owner.document.setNotes (std::move (notes), l.mode, "Detect notes");
            l.savedNotes = owner.document.toValueTree();
            l.notes = owner.document.takeState();
            built.push_back (std::move (l));
        }

        Layer original;
        original.stem = -1;
        original.mode = hs::Mode::Instrument;
        original.clip = mix;
        original.analysis = mixAnalysis;
        original.hearAudio = true;    // "All tracks" plays the original song with every layer's notes
        original.hearNotes = true;
        owner.document.clear();
        original.savedNotes = owner.document.toValueTree();
        original.notes = owner.document.takeState();
        built.push_back (std::move (original));

        layers = std::move (built);
        activeLayer = -1;
        analysis.reset();

        // Show the vocals when there is a melody to see, else the layer with the most notes.
        int show = 0, most = -1;
        for (int i = 0; i < (int) layers.size() - 1; ++i)
        {
            const int count = (int) layers[(size_t) i].notes.current.notes.size();
            if (count > most)
            {
                most = count;
                show = i;
            }
        }
        if (layers.front().stem == (int) hs::Stem::Vocals && layers.front().notes.current.notes.size() >= 8)
            show = 0;
        activateLayer (show);
        setState (SessionState::HasNotes);

        if (summary.isEmpty())
            setStatus ("The song was separated, but no notes were found in any layer.", false);
        else
            setStatus ("Separated into layers: " + summary.joinIntoString (", ") + " notes. Click a layer to see it.", false);
        broadcast();
    }

    void commitLiveRedetect()
    {
        if (! liveOpen)
            return;

        liveOpen = false;
        if (owner.document.isInGesture())
            owner.document.endGesture ("Detect notes");
    }

    void redetectNow()
    {
        if (analysis == nullptr)
            return;

        commitLiveRedetect();
        owner.document.setNotes (buildNotes (*analysis), analysis->mode, "Detect notes");
        publishNotes();
    }

    void liveRedetect()
    {
        // Several parameter changes in a row (a knob drag) become a single undo step: the first
        // opens a document gesture, later ones update it live, and it is committed once the
        // parameters have been quiet for a moment (or the host/UI gesture ended).
        if (owner.document.getKind() != analysis->mode)
        {
            redetectNow();
            return;
        }

        if (! liveOpen)
        {
            owner.document.beginGesture();
            liveOpen = true;
        }

        owner.document.setNotesLive (buildNotes (*analysis));
        publishNotes();
    }

    void handleRedetectTimer()
    {
        if (redetectPending.load())
        {
            if (analysis == nullptr)
            {
                redetectPending.store (false);
            }
            else if (getState() == SessionState::HasNotes
                     && ! (owner.document.isInGesture() && ! liveOpen))   // never hijack a UI drag
            {
                redetectPending.store (false);
                liveRedetect();
            }
        }

        if (liveOpen)
        {
            const auto quiet = juce::Time::getMillisecondCounter() - lastParamChangeMs.load();
            if ((paramGestures.load() <= 0 && quiet >= kLiveCommitQuietMs) || quiet >= kLiveCommitMaxQuietMs)
                commitLiveRedetect();
        }
    }

    //==========================================================================
    // Capture
    void allocateScratch (int size)
    {
        const auto n = (size_t) std::max (kMinScratch, size);
        if (rt.mono.size() < n)
        {
            rt.mono.assign (n, 0.0f);
            rt.work.assign (n, 0.0f);
            rt.synthOut.assign (n, 0.0f);
        }
    }

    void waitForCaptureIdle() const
    {
        // The audio thread holds captureBusy only while copying one block into the FIFO.
        while (captureBusy.load())
            juce::Thread::yield();
    }

    void drainLocked()
    {
        int start1, size1, start2, size2;
        captureFifo.prepareToRead (captureFifo.getNumReady(), start1, size1, start2, size2);
        const int total = size1 + size2;
        if (total <= 0)
            return;

        if (size1 > 0) engine::appendToClip (take, captureData.getData() + start1, (size_t) size1);
        if (size2 > 0) engine::appendToClip (take, captureData.getData() + start2, (size_t) size2);
        captureFifo.finishedRead (total);
        audioLength.store (take.lengthSeconds());
    }

    int drainLoop()
    {
        {
            std::lock_guard<std::mutex> lock (takeMutex);
            if (getState() == SessionState::Recording)
                drainLocked();
        }
        return getState() == SessionState::Recording ? 10 : 100;
    }

    void pushCapture (const float* data, int n) noexcept
    {
        int start1, size1, start2, size2;
        captureFifo.prepareToWrite (n, start1, size1, start2, size2);
        if (size1 > 0) std::copy (data, data + size1, captureData.getData() + start1);
        if (size2 > 0) std::copy (data + size1, data + size1 + size2, captureData.getData() + start2);
        captureFifo.finishedWrite (size1 + size2);
        if (size1 + size2 < n)
            captureOverflow.store (true);
    }

    void captureChunk (const float* mono, int n) noexcept
    {
        if (! capturing.load())
            return;

        captureBusy.store (true);
        if (capturing.load())   // re-check: stopRecording() may have just cleared it
        {
            const auto already = capturedSamples.load (std::memory_order_relaxed);
            const auto limit = maxCaptureSamples.load (std::memory_order_relaxed);
            const auto toWrite = (int) std::clamp<juce::int64> (limit - already, 0, n);

            if (toWrite > 0)
                pushCapture (mono, toWrite);

            capturedSamples.store (already + toWrite, std::memory_order_relaxed);

            if (already + toWrite >= limit)
            {
                capturing.store (false);
                autoStopped.store (true);
            }
        }
        captureBusy.store (false);
    }

    void installClip (engine::AudioClip&& newClip, const juce::String& name)
    {
        installSharedClip (std::make_shared<const engine::AudioClip> (std::move (newClip)), name);
    }

    /** Stops the take (if any) without keeping it. */
    void abandonRecording()
    {
        capturing.store (false);
        waitForCaptureIdle();
        std::lock_guard<std::mutex> lock (takeMutex);
        captureFifo.reset();
        take = engine::AudioClip {};
    }

    void stopPlaybackInternal()
    {
        playRequested.store (false);
    }

    void seekTo (double seconds)
    {
        seconds = std::isfinite (seconds) ? std::max (0.0, seconds) : 0.0;
        playheadSeconds.store (seconds);
        seekSeconds.store (seconds);
        seekSerial.fetch_add (1);
    }

    void cancelAnalysisInternal()
    {
        worker.cancel();
        ++currentJobId;   // any result still on its way is ignored
        layerStage.store (-1);
    }

    /** Back to Empty: no audio, analysis or notes. */
    void discardSession()
    {
        cancelAnalysisInternal();
        abandonRecording();
        stopPlaybackInternal();
        seekTo (0.0);

        clip.reset();
        clipHandoff.publish (std::make_unique<ClipRef>());
        analysis.reset();
        detectedTempo.store (0.0);
        audioLength.store (0.0);
        sourceName = {};
        liveOpen = false;
        redetectPending.store (false);

        clearLayers();
        sourceFile = juce::File();
        sourceSkip = sourceLength = 0;
        sourceFileName = {};

        owner.document.clear();
        publishNotes();
        setState (SessionState::Empty);
    }

    void startRecording()
    {
        if (getState() == SessionState::Recording)
            return;

        discardSession();

        const double rate = hostSampleRate.load();
        {
            std::lock_guard<std::mutex> lock (takeMutex);
            captureFifo.reset();
            take = engine::AudioClip {};
            take.sampleRate = rate;
        }

        autoStopped.store (false);
        rateChangeStop.store (false);
        captureOverflow.store (false);
        sawSignal.store (false);
        clipFlag.store (false);
        capturedSamples.store (0);
        recordStartMs.store (juce::Time::getMillisecondCounter());
        maxCaptureSamples.store ((juce::int64) std::ceil (testhooks::getMaxRecordSeconds (kMaxRecordSeconds) * rate));
        audioRate.store (rate);
        audioLength.store (0.0);
        sourceName = "Recording";

        setState (SessionState::Recording);
        capturing.store (true);
        setStatus ({}, false);
        broadcast();
    }

    void finishRecording (StopReason reason)
    {
        if (getState() != SessionState::Recording)
            return;

        capturing.store (false);
        waitForCaptureIdle();

        engine::AudioClip finished;
        {
            std::lock_guard<std::mutex> lock (takeMutex);
            drainLocked();
            finished = std::move (take);
            take = engine::AudioClip {};
            captureFifo.reset();
        }

        autoStopped.store (false);
        rateChangeStop.store (false);
        const bool overflow = captureOverflow.exchange (false);
        const bool heardSomething = sawSignal.load();

        if (finished.lengthSeconds() < kMinTakeSeconds)
        {
            setState (SessionState::Empty);
            audioLength.store (0.0);
            sourceName = {};
            juce::String why;
            if (finished.samples.empty() && ! owner.isStandalone())
                why = "No audio reached HumScribe: your DAW was not playing. Many DAWs only send audio to plugins "
                      "while they play. Press Record here, then press Play in your DAW, and press Stop when you're done.";
            else if (finished.samples.empty())
                why = "No audio arrived from the sound card. Choose your microphone with the ? button (setup guide), then record again.";
            else if (heardSomething)
                why = "That take was too short. Hold Record for at least a second, then press Stop.";
            else
                why = "Only silence arrived. Check that the microphone (or the track's input) is connected and not muted, then record again.";
            setStatus (why, true);
            broadcast();
            return;
        }

        const double length = finished.lengthSeconds();
        const bool silent = finished.absolutePeak() < (float) kSilentPeak;
        installClip (std::move (finished), "Recording");
        setState (SessionState::HasAudio);

        if (silent)
            setStatus ("The recording is silent. Check the input (arm the track or pick the right microphone) and record again.", true);
        else if (overflow)
            setStatus ("Some audio was lost because the computer was too busy. Consider recording again.", true);
        else if (reason == StopReason::Limit)
            setStatus ("Recording stopped at the " + formatDuration (testhooks::getMaxRecordSeconds (kMaxRecordSeconds))
                           + " limit. Press Analyze to find the notes.", false);
        else if (reason == StopReason::RateChange)
            setStatus ("Recording stopped because the audio sample rate changed. " + formatDuration (length) + " was kept.", false);
        else
            setStatus ({}, false);

        broadcast();
    }

    //==========================================================================
    // Import
    juce::Result loadFile (const juce::File& file)
    {
        const auto name = file.getFileName();

        auto fail = [this] (const juce::String& message)
        {
            setStatus (message, true);
            broadcast();
            return juce::Result::fail (message);
        };

        if (file == juce::File() || ! file.existsAsFile())
            return fail ("The file \"" + name + "\" could not be found.");

        if (file.getSize() == 0)
            return fail ("\"" + name + "\" is empty (0 bytes).");

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        // WAV files JUCE reports as empty: RF64 (64-bit) headers from some writers, and truncated
        // files whose data chunk claims more audio than is present. HumScribe's own WAV reader
        // understands ds64 and keeps whatever audio the file really holds.
        if ((reader == nullptr || reader->lengthInSamples <= 0) && isRiffOrRf64File (file))
            return loadWavFallback (file, name, fail);

        if (reader == nullptr)
            return fail ("\"" + name + "\" could not be opened. It may be damaged or in a format HumScribe cannot read. "
                         "Use WAV, AIFF, FLAC, OGG or MP3.");

        const double rate = reader->sampleRate;
        const auto numChannels = (int) reader->numChannels;
        auto length = reader->lengthInSamples;

        if (length <= 0 || numChannels <= 0 || ! (rate > 0.0))
            return fail ("\"" + name + "\" contains no audio.");

        if (numChannels > 64 || rate < 4000.0 || rate > 768000.0 || ! std::isfinite (rate))
            return fail ("\"" + name + "\" uses an unsupported audio format (" + juce::String (numChannels)
                         + " channels at " + juce::String (juce::roundToInt (rate)) + " Hz).");

        const double seconds = (double) length / rate;
        if (seconds > kMaxImportSeconds)
            return fail ("\"" + name + "\" is " + formatDuration (seconds) + " long. Files up to "
                         + formatDuration (kMaxImportSeconds) + " can be imported. Trim it and try again.");

        engine::AudioClip loaded;
        loaded.sampleRate = rate;

        // MP3: remove the encoder delay + decoder delay at the start and the padding at the end,
        // so notes line up with the original audio (otherwise everything is ~25 ms late).
        juce::int64 skip = 0;
        if (file.hasFileExtension ("mp3"))
        {
            const auto gapless = engine::readMp3Gapless (file);
            if (gapless.found)
            {
                skip = gapless.encoderDelay + engine::kMp3DecoderDelay;
                length = std::max<juce::int64> (0, length - skip - std::max (0, gapless.padding - engine::kMp3DecoderDelay));
                if (gapless.validSamples > 0)
                    length = std::min (length, gapless.validSamples);   // the reader's estimate can be too long
                if (length <= 0)
                    return fail ("\"" + name + "\" contains no audio.");
            }
        }

        bool truncated = false;

        try
        {
            loaded.samples.assign ((size_t) length, 0.0f);

            constexpr int kChunk = 65536;
            juce::AudioBuffer<float> chunk (numChannels, kChunk);
            const float gain = 1.0f / (float) numChannels;

            for (juce::int64 pos = 0; pos < length; pos += kChunk)
            {
                const int n = (int) std::min<juce::int64> (kChunk, length - pos);
                chunk.clear();
                if (! reader->read (chunk.getArrayOfWritePointers(), numChannels, skip + pos, n))
                {
                    // A damaged or cut-off file, or a reader that over-estimated the length (some MP3
                    // variants): read on in small steps and keep everything that decodes.
                    constexpr int kStep = 4096;
                    juce::int64 good = pos;
                    for (; good < length; good += kStep)
                    {
                        const int m = (int) std::min<juce::int64> (kStep, length - good);
                        chunk.clear();
                        if (! reader->read (chunk.getArrayOfWritePointers(), numChannels, skip + good, m))
                            break;
                        float* d = loaded.samples.data() + good;
                        for (int ch = 0; ch < numChannels; ++ch)
                        {
                            const float* src = chunk.getReadPointer (ch);
                            for (int i = 0; i < m; ++i)
                                d[i] += src[i] * gain;
                        }
                    }
                    pos = good;

                    if (pos < (juce::int64) (0.3 * rate))
                        return fail ("\"" + name + "\" could not be read. The file may be damaged, or it uses an MP3 "
                                     "variant HumScribe cannot decode. Convert it to WAV and try again.");
                    loaded.samples.resize ((size_t) pos);
                    truncated = true;
                    break;
                }

                float* dest = loaded.samples.data() + pos;
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const float* src = chunk.getReadPointer (ch);
                    for (int i = 0; i < n; ++i)
                        dest[i] += src[i] * gain;
                }
            }
        }
        catch (const std::bad_alloc&)
        {
            return fail ("There is not enough memory to load \"" + name + "\". Try a shorter file.");
        }

        const auto decodedLength = (juce::int64) loaded.samples.size();
        auto result = finishLoad (std::move (loaded), name, truncated);
        if (result.wasOk())
        {
            sourceFile = file;
            sourceSkip = skip;
            sourceLength = decodedLength;
            sourceFileName = name;
        }
        return result;
    }

    juce::Result finishLoad (engine::AudioClip loaded, const juce::String& name, bool truncated)
    {
        for (auto& s : loaded.samples)
            if (! std::isfinite (s))
                s = 0.0f;

        engine::rebuildPeaks (loaded);
        const bool silent = loaded.absolutePeak() < (float) kSilentPeak;
        const double seconds = loaded.lengthSeconds();

        discardSession();
        installClip (std::move (loaded), name);
        setState (SessionState::HasAudio);

        if (silent)
            setStatus ("\"" + name + "\" is silent, so there are no notes to find.", true);
        else if (truncated)
            setStatus ("\"" + name + "\" ends early (the file may be damaged); loaded the first "
                       + formatDuration (seconds) + ".", true);
        else
            setStatus ("Loaded \"" + name + "\" (" + formatDuration (seconds) + ").", false);

        broadcast();
        return juce::Result::ok();
    }

    static bool isRiffOrRf64File (const juce::File& file)
    {
        juce::FileInputStream in (file);
        char magic[4] = {};
        return in.openedOk() && in.read (magic, 4) == 4
            && (std::memcmp (magic, "RF64", 4) == 0 || std::memcmp (magic, "RIFF", 4) == 0);
    }

    template <typename FailFn>
    juce::Result loadWavFallback (const juce::File& file, const juce::String& name, FailFn& fail)
    {
        // Ten minutes of even 8-channel 192 kHz float audio is under 2 GB.
        if (file.getSize() > ((juce::int64) 1 << 31))
            return fail ("\"" + name + "\" is too large to import (over 2 GB). Export a shorter or "
                         "lower-resolution copy and try again.");

        juce::MemoryBlock data;
        if (! file.loadFileAsData (data))
            return fail ("\"" + name + "\" could not be read.");

        hs::WavData wav;
        std::string error;
        const auto* bytes = static_cast<const uint8_t*> (data.getData());
        if (! hs::readWavBytes (std::vector<uint8_t> (bytes, bytes + data.getSize()), wav, &error))
            return fail ("\"" + name + "\" could not be opened. It may be damaged or in a format HumScribe cannot read ("
                         + juce::String (error) + ").");
        if (wav.mono.empty())
            return fail ("\"" + name + "\" contains no audio.");

        if ((double) wav.mono.size() / wav.sampleRate > kMaxImportSeconds)
            return fail ("\"" + name + "\" is longer than " + formatDuration (kMaxImportSeconds) + ". Trim it and try again.");

        if (wav.truncated && (double) wav.mono.size() < 0.3 * wav.sampleRate)
            return fail ("\"" + name + "\" is damaged: it ends before any usable audio.");

        engine::AudioClip loaded;
        loaded.sampleRate = wav.sampleRate;
        loaded.samples = std::move (wav.mono);
        return finishLoad (std::move (loaded), name, wav.truncated);
    }

    //==========================================================================
    // Analysis
    bool separationMissing = false;

    bool startAnalysis()
    {
        const auto current = getState();

        if (current == SessionState::Recording)
        {
            setStatus ("Stop recording before analysing.", true);
            return false;
        }

        if ((clip == nullptr || clip->samples.empty()) && ! (layersRequested() && originalClip() != nullptr))
        {
            setStatus ("There is no audio yet. Record something or import a file, then press Analyze.", true);
            return false;
        }

        if (clip != nullptr && clip->absolutePeak() < (float) kSilentPeak && ! layersRequested())
        {
            setStatus ("The audio is silent, so there are no notes to find. Check your input and record again.", true);
            return false;
        }

        if (allView && ! layersRequested() && activeLayer >= 0)
            activateLayer (activeLayer);   // back to the shown layer's own audio

        if (layersRequested())
        {
            if (findSeparationModel().existsAsFile())
                return startLayerAnalysis();
            separationMissing = true;   // analysed as one layer; the result message says why
        }
        else
        {
            separationMissing = false;
        }

        commitLiveRedetect();
        ++currentJobId;
        worker.post ({ clip, engineMode(), currentJobId, {} });
        setState (SessionState::Analyzing);
        setStatus ({}, false);
        broadcast();
        return true;
    }

    SessionState stateAfterAnalysisEnds() const
    {
        return analysis != nullptr || ! layers.empty() ? SessionState::HasNotes
                                   : (clip != nullptr ? SessionState::HasAudio : SessionState::Empty);
    }

    void cancelAnalysis()
    {
        if (getState() != SessionState::Analyzing)
            return;

        cancelAnalysisInternal();
        setState (stateAfterAnalysisEnds());
        setStatus ("Analysis cancelled.", false);
        broadcast();
    }

    void applyAnalysisResult (AnalysisWorker::Result&& result)
    {
        if (result.id != currentJobId || getState() != SessionState::Analyzing)
        {
            // Stale: cancelled, or superseded by a newer job / recording / load.
            if (result.layers != nullptr && ! result.layers->layers.empty())
            {
                const auto folder = result.layers->layers.front().audioFile.getParentDirectory();
                if (folder.isAChildOf (layersTempRoot()) && folder != layersFolder)
                    folder.deleteRecursively();
            }
            return;
        }

        if (result.layers != nullptr)
        {
            applyLayerResult (std::move (result.layers));
            return;
        }

        auto& a = result.analysis;

        if (! a.ok)
        {
            setState (stateAfterAnalysisEnds());

            if (a.error == "cancelled")
            {
                setStatus ("Analysis cancelled.", false);
            }
            else
            {
                const auto message = a.error.empty() ? juce::String ("The analysis failed. Try again, or try another mode.")
                                                     : juce::String::fromUTF8 (a.error.c_str());
                setStatus (message, true);

                if (a.mode == hs::Mode::Instrument && message.containsIgnoreCase ("AI"))
                {
                    const juce::ScopedLock sl (aiLock);
                    aiStatus = { true, false, message };
                }
            }

            broadcast();
            return;
        }

        commitLiveRedetect();
        redetectPending.store (false);

        auto shared = std::make_shared<hs::Analysis> (std::move (a));
        auto notes = hs::Engine::decode (*shared, makeSettings());

        double bpm = shared->bpm;
        if (! (std::isfinite (bpm) && bpm > 0.0))
            bpm = hs::estimateTempoFromNotes (notes);
        detectedTempo.store ((std::isfinite (bpm) && bpm > 0.0) ? bpm : 0.0);

        analysis = shared;
        if (activeLayer >= 0)
        {
            layers[(size_t) activeLayer].analysis = shared;
            layers[(size_t) activeLayer].mode = shared->mode;
        }
        postProcess (notes, *shared);

        const auto count = notes.size();
        owner.document.setNotes (std::move (notes), shared->mode, "Detect notes");
        publishNotes();
        setState (SessionState::HasNotes);

        if (count == 0)
            setStatus (noNotesHint (shared->mode), false);
        else if (separationMissing)
            setStatus ("Found " + juce::String ((int) count) + (count == 1 ? " note" : " notes")
                       + ". Layer separation is not installed, so the song was analysed as one layer "
                         "(reinstall HumScribe with \"Layer separation\" ticked).", false);
        else
            setStatus ("Found " + juce::String ((int) count) + (count == 1 ? " note." : " notes."), false);
        separationMissing = false;

        broadcast();
    }

    int runAiCheck()
    {
        std::string why;
        const bool ok = engine.isAiAvailable (&why);
        {
            const juce::ScopedLock sl (aiLock);
            aiStatus.checked = true;
            aiStatus.available = ok;
            aiStatus.detail = ok ? juce::String() : juce::String::fromUTF8 (why.c_str());
        }
        aiResultReady.store (true);
        triggerAsyncUpdate();
        aiThread.signalThreadShouldExit();   // one check per start
        return 0;
    }

    //==========================================================================
    // State
    void applySession (const PendingSession& session)
    {
        discardSession();
        restoreLayers (session.layers);
        owner.document.fromValueTree (session.notes);
        detectedTempo.store (session.tempo);
        publishNotes();
        setState (owner.document.isEmpty() ? SessionState::Empty : SessionState::HasNotes);
        broadcast();
    }

    /** General MIDI program for a layer's track: the chosen note sound for vocals, other and the
        original song; acoustic piano for the piano layer; finger bass for the bass layer. */
    int layerProgram (int stem) const
    {
        if (stem == (int) hs::Stem::Piano) return 0;
        if (stem == (int) hs::Stem::Bass)  return 33;
        return instrumentGmProgram ((Instrument) juce::jlimit (0, kNumInstruments - 1, juce::roundToInt (pInstrument->load())));
    }

    /** Every layer with notes as its own track (format 1). Drums on channel 10, the others on
        channels 1, 2, 3... */
    juce::Result exportLayers (const juce::File& destination) const
    {
        auto fail = [this] (const juce::String& message)
        {
            const_cast<Impl*> (this)->setStatus (message, true);
            return juce::Result::fail (message);
        };

        std::vector<hs::MidiTrack> tracks;
        int nextChannel = 0;
        bool anyNotes = false, anyUnmuted = false;
        for (int i = 0; i < (int) layers.size(); ++i)
        {
            const auto& l = layers[(size_t) i];
            const auto& notes = i == activeLayer ? owner.document.getNotes() : l.notes.current.notes;
            const auto kind = i == activeLayer ? owner.document.getKind() : l.notes.current.kind;
            if (notes.empty())
                continue;
            anyNotes = true;
            if (std::none_of (notes.begin(), notes.end(), [] (const hs::Note& n) { return ! n.muted; }))
                continue;
            anyUnmuted = true;

            hs::MidiTrack t;
            t.name = layerName (l.stem).toStdString();
            t.notes = notes;
            if (kind == hs::Mode::Drums)
            {
                t.channel = 9;
            }
            else
            {
                t.channel = nextChannel++;
                if (t.channel >= 9)
                    t.channel = std::min (15, t.channel + 1);
                t.program = layerProgram (l.stem);
            }
            tracks.push_back (std::move (t));
        }

        if (! anyNotes)
            return fail ("There are no notes to export yet. Analyse some audio first.");
        if (! anyUnmuted)
            return fail ("Every note is muted, so there is nothing to export. Select some notes and press M to unmute them.");
        if (destination == juce::File() || destination.isDirectory())
            return fail ("Choose a file name to export the MIDI file to.");
        const auto folder = destination.getParentDirectory();
        if (! folder.isDirectory() && ! folder.createDirectory().wasOk())
            return fail ("The folder \"" + folder.getFullPathName() + "\" could not be created. Choose another location.");

        const auto bytes = hs::buildMultiTrackMidiFile (tracks, effectiveTempo());
        if (! hs::writeBytesToFile (destination.getFullPathName().toStdString(), bytes))
            return fail ("\"" + destination.getFileName() + "\" could not be written. The folder may be read-only "
                         "or the file open in another program. Choose another location.");
        return juce::Result::ok();
    }

    /** Rebuilds the layers saved with a project: notes only (their audio is not stored). The shown
        layer's notes are the main notes tree, loaded by the caller. */
    void restoreLayers (const juce::ValueTree& tree)
    {
        if (! tree.isValid() || ! tree.hasType (kLayersType) || tree.getNumChildren() == 0 || tree.getNumChildren() > 16)
            return;
        const int active = (int) tree.getProperty ("active", -1);
        if (active < 0 || active >= tree.getNumChildren())
            return;

        std::vector<Layer> restored;
        for (const auto& child : tree)
        {
            if (! child.hasType (kLayerType))
                return;
            Layer l;
            l.stem = juce::jlimit (-1, hs::kNumStems - 1, (int) child.getProperty ("stem", -1));
            l.mode = l.stem < 0 ? hs::Mode::Instrument : hs::stemMode ((hs::Stem) l.stem);
            l.silent = (bool) child.getProperty ("silent", false);
            NoteDocument tmp;
            tmp.fromValueTree (child.getChildWithName (kNotesType));
            l.savedNotes = tmp.toValueTree();
            l.notes = tmp.takeState();
            restored.push_back (std::move (l));
        }
        layers = std::move (restored);
        activeLayer = active;
        layers[(size_t) active].notes = {};
    }

    void applyPendingSession()
    {
        std::optional<PendingSession> session;
        {
            std::lock_guard<std::mutex> lock (pendingMutex);
            session = std::move (pendingSession);
            pendingSession.reset();
        }

        if (session.has_value())
            applySession (*session);
    }

    //==========================================================================
    // Audio thread
    void prepare (double sampleRate, int samplesPerBlock)
    {
        if (! (std::isfinite (sampleRate) && sampleRate > 0.0))
            sampleRate = 44100.0;

        // A take keeps one sample rate; if the host changes it mid-take, end the take there.
        if (capturing.load() && std::abs (hostSampleRate.load() - sampleRate) > 0.5)
        {
            capturing.store (false);
            waitForCaptureIdle();
            rateChangeStop.store (true);
        }

        hostSampleRate.store (sampleRate);

        const double oldRate = rt.sampleRate;
        rt.sampleRate = sampleRate;
        rt.pos = (juce::int64) std::llround ((double) rt.pos * sampleRate / oldRate);
        rt.fadeRemaining = 0;

        allocateScratch (samplesPerBlock);
        rt.synth.prepare (sampleRate);
        rt.player.prepare (sampleRate);
        rt.previewGain.reset (sampleRate, 0.02);
        rt.previewGain.setCurrentAndTargetValue (pPreviewLevel->load());
        rt.limiterEnv = 0.0f;
        rt.limiterRelease = (float) std::exp (-1.0 / (0.15 * sampleRate));
        rt.monitorGain = pMonitor->load() > 0.5f ? 1.0f : 0.0f;
    }

    void release()
    {
        // The host may not call processBlock again for a while: stop, and make the next block
        // send note-offs for anything that was still sounding on the MIDI output.
        playRequested.store (false);
        releaseFlush.store (true);
    }

    void readHostTempo() noexcept
    {
        if (auto* hostPlayHead = owner.getPlayHead())
        {
            if (const auto position = hostPlayHead->getPosition())
            {
                if (const auto bpm = position->getBpm())
                {
                    if (std::isfinite (*bpm) && *bpm >= 10.0 && *bpm <= 1000.0)
                    {
                        hostBpm.store (*bpm);
                        hostHasTempo.store (true);
                        return;
                    }
                }
            }
        }

        hostHasTempo.store (false);
    }

    void addToOutputs (juce::AudioBuffer<float>& buffer, int startSample, const float* source, int n) noexcept
    {
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            juce::FloatVectorOperations::add (buffer.getWritePointer (ch, startSample), source, n);
    }

    /** Clip samples for timeline positions [pos, pos + n) at the host rate, with a gain ramp. */
    void renderClip (juce::AudioBuffer<float>& buffer, int startSample, int n, const engine::AudioClip& c,
                     juce::int64 pos, float gainStart, float gainEnd) noexcept
    {
        float* out = rt.work.data();
        const auto total = (juce::int64) c.samples.size();
        const double ratio = c.sampleRate / rt.sampleRate;

        if (std::abs (ratio - 1.0) < 1.0e-9)
        {
            for (int i = 0; i < n; ++i)
            {
                const auto k = pos + i;
                out[i] = (k >= 0 && k < total) ? c.samples[(size_t) k] : 0.0f;
            }
        }
        else
        {
            // The clip keeps its own rate; resample on the fly if the host runs at another one.
            for (int i = 0; i < n; ++i)
                out[i] = engine::readInterpolated (c, (double) (pos + i) * ratio);
        }

        if (gainStart != 1.0f || gainEnd != 1.0f)
        {
            const float step = (gainEnd - gainStart) / (float) std::max (1, n);
            for (int i = 0; i < n; ++i)
                out[i] *= gainStart + step * (float) i;
        }

        addToOutputs (buffer, startSample, out, n);
    }

    /** Host bypass: input passes through untouched, nothing is captured, and anything still
        sounding is released now (on the MIDI output and in the preview synth) instead of
        hanging until processing resumes. */
    void processBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) noexcept
    {
        midi.clear();
        const int numSamples = buffer.getNumSamples();
        for (int ch = owner.getTotalNumInputChannels(); ch < buffer.getNumChannels(); ++ch)
            buffer.clear (ch, 0, numSamples);

        if (! rt.playing && ! playRequested.load())
            return;

        rt.events.clear();
        rt.player.allNotesOff (0, rt.events);
        for (int e = 0; e < rt.events.size(); ++e)
        {
            const auto& ev = rt.events[e];
            if (! ev.on)
                midi.addEvent (juce::MidiMessage::noteOff (ev.channel, ev.pitch), 0);
        }
        rt.events.clear();
        rt.synth.allNotesOff();
        rt.playing = false;
        rt.fadeRemaining = 0;
        playRequested.store (false);
    }

    void process (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) noexcept
    {
        juce::ScopedNoDenormals noDenormals;
        lastProcessMs.store (juce::Time::getMillisecondCounter(), std::memory_order_relaxed);
        midi.clear();

        const int numSamples = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        const int numInputs = std::min (owner.getTotalNumInputChannels(), numChannels);

        if (numSamples <= 0 || numChannels <= 0)
            return;

        readHostTempo();

        const int scratch = (int) rt.mono.size();

        //---------------------------------------------------------------- input
        float blockPeak = 0.0f;
        bool clipped = false;

        for (int offset = 0; offset < numSamples; offset += scratch)
        {
            const int n = std::min (scratch, numSamples - offset);
            float* mono = rt.mono.data();
            std::fill (mono, mono + n, 0.0f);

            for (int ch = 0; ch < numInputs; ++ch)
            {
                const float* in = buffer.getReadPointer (ch, offset);
                for (int i = 0; i < n; ++i)
                {
                    const float v = in[i];
                    if (! std::isfinite (v))
                        continue;
                    const float a = std::abs (v);
                    blockPeak = std::max (blockPeak, a);
                    clipped = clipped || a >= 0.999f;
                    mono[i] += v;
                }
            }

            if (numInputs > 1)
                juce::FloatVectorOperations::multiply (mono, 1.0f / (float) numInputs, n);

            captureChunk (mono, n);
        }

        const float decay = (float) std::exp (-(double) numSamples / (rt.sampleRate * 0.3));
        inputLevel.store (std::max (blockPeak, inputLevel.load (std::memory_order_relaxed) * decay));
        if (clipped)
            clipFlag.store (true);
        if (blockPeak > 0.003f)
            sawSignal.store (true);

        //---------------------------------------------------------------- monitor
        const float monitorTarget = pMonitor->load() > 0.5f ? 1.0f : 0.0f;
        const int numOutputs = std::min (owner.getTotalNumOutputChannels(), numChannels);
        if (numInputs == 2 && numOutputs == 1)
        {
            // Stereo in, mono out: monitor the mix rather than only the left channel.
            buffer.addFrom (0, 0, buffer, 1, 0, numSamples);
            buffer.applyGain (0, 0, numSamples, 0.5f);
        }
        for (int ch = 0; ch < numChannels; ++ch)
        {
            if (ch < numInputs)
                buffer.applyGainRamp (ch, 0, numSamples, rt.monitorGain, monitorTarget);
            else
                buffer.clear (ch, 0, numSamples);
        }
        if (numInputs == 1)
            for (int ch = 1; ch < numOutputs; ++ch)   // mono in, stereo out: same signal on both sides
                buffer.copyFrom (ch, 0, buffer, 0, 0, numSamples);
        rt.monitorGain = monitorTarget;

        //---------------------------------------------------------------- transport
        bool notesChanged = false;
        const auto* clipRef = clipHandoff.acquire();
        const auto* notes = notesHandoff.acquire (&notesChanged);
        if (notesChanged)
            rt.player.setList (notes);

        const engine::AudioClip* c = (clipRef != nullptr) ? clipRef->clip.get() : nullptr;
        rt.events.clear();

        if (releaseFlush.exchange (false))
        {
            rt.player.allNotesOff (0, rt.events);
            rt.synth.allNotesOff();
        }

        const int serial = seekSerial.load();
        if (serial != rt.lastSeekSerial)
        {
            rt.lastSeekSerial = serial;
            rt.player.allNotesOff (0, rt.events);
            rt.synth.allNotesOff();
            rt.pos = (juce::int64) std::llround (seekSeconds.load() * rt.sampleRate);
            rt.fadeRemaining = 0;
        }

        const bool wantPlay = playRequested.load() && ! capturing.load();

        if (rt.playing && ! wantPlay)
        {
            rt.player.allNotesOff (0, rt.events);
            rt.synth.allNotesOff();
            rt.playing = false;
            rt.fadeLength = rt.fadeRemaining = std::max (1, (int) (0.005 * rt.sampleRate));
            rt.fadePos = rt.pos;
        }
        else if (! rt.playing && wantPlay)
        {
            rt.playing = true;
            rt.fadeRemaining = 0;
        }

        const bool playAudio = pPlayAudio->load() > 0.5f;
        const bool playNotes = pPlayNotes->load() > 0.5f;
        rt.previewGain.setTargetValue (juce::jlimit (0.0f, 1.0f, pPreviewLevel->load()));
        {
            const int instrument = juce::jlimit (0, kNumInstruments - 1, juce::roundToInt (pInstrument->load()));
            if (instrument != rt.instrument)
            {
                rt.instrument = instrument;
                rt.synth.setInstrument (instrument);
            }
        }

        // Auditions start at the top of the block.
        {
            int start1, size1, start2, size2;
            auditionFifo.prepareToRead (auditionFifo.getNumReady(), start1, size1, start2, size2);
            const auto autoRelease = (int) (0.3 * rt.sampleRate);
            for (int i = 0; i < size1; ++i)
            {
                const auto& r = auditionSlots[(size_t) (start1 + i)];
                rt.synth.noteOn (0, r.pitch, r.velocity, r.drum, autoRelease);
            }
            for (int i = 0; i < size2; ++i)
            {
                const auto& r = auditionSlots[(size_t) (start2 + i)];
                rt.synth.noteOn (0, r.pitch, r.velocity, r.drum, autoRelease);
            }
            auditionFifo.finishedRead (size1 + size2);
        }

        // Muting all notes releases the ones already sounding (preview and the host's MIDI) at once.
        if (! playNotes && rt.notesWereAudible)
        {
            rt.player.allNotesOff (0, rt.events);
            rt.synth.allNotesOff();
        }
        rt.notesWereAudible = playNotes;

        //---------------------------------------------------------------- render
        for (int offset = 0; offset < numSamples; offset += scratch)
        {
            const int n = std::min (scratch, numSamples - offset);

            if (offset > 0)
                rt.events.clear();

            if (rt.playing)
            {
                const double lengthSeconds = std::max (c != nullptr ? c->lengthSeconds() : 0.0,
                                                       notes != nullptr ? notes->lastEnd : 0.0);
                const auto endSample = (juce::int64) std::ceil (lengthSeconds * rt.sampleRate);

                rt.player.process (rt.pos, n, rt.events);

                // Recording mute: a short (10 ms) ramp instead of an instant switch.
                const float target = playAudio ? 1.0f : 0.0f;
                const float step = (float) n / (float) juce::jmax (1.0, 0.01 * rt.sampleRate);
                const float g0 = rt.clipGain;
                const float g1 = target > g0 ? juce::jmin (target, g0 + step) : juce::jmax (target, g0 - step);
                if (c != nullptr && (g0 > 0.0f || g1 > 0.0f))
                    renderClip (buffer, offset, n, *c, rt.pos, g0, g1);
                rt.clipGain = g1;

                rt.pos += n;

                if (rt.pos >= endSample)
                {
                    rt.player.allNotesOff (n - 1, rt.events);
                    rt.playing = false;
                    rt.pos = 0;
                    playRequested.store (false);
                    endReached.store (true);
                }

                playheadSeconds.store ((double) rt.pos / rt.sampleRate);
            }
            else if (rt.fadeRemaining > 0)
            {
                const int m = std::min (n, rt.fadeRemaining);
                if (c != nullptr && rt.clipGain > 0.0f)
                {
                    const float g0 = rt.clipGain * (float) rt.fadeRemaining / (float) rt.fadeLength;
                    const float g1 = rt.clipGain * (float) (rt.fadeRemaining - m) / (float) rt.fadeLength;
                    renderClip (buffer, offset, m, *c, rt.fadePos, g0, g1);
                }
                rt.fadePos += m;
                rt.fadeRemaining -= m;
            }

            // MIDI out + preview synth, split at each event for sample accuracy.
            float* synthOut = rt.synthOut.data();
            std::fill (synthOut, synthOut + n, 0.0f);
            int cursor = 0;

            for (int e = 0; e < rt.events.size(); ++e)
            {
                const auto& ev = rt.events[e];
                const int at = juce::jlimit (0, n - 1, ev.offset);

                if (at > cursor)
                {
                    rt.synth.render (synthOut + cursor, at - cursor);
                    cursor = at;
                }

                if (ev.on)
                {
                    // "Mute all notes" silences both the preview and the MIDI sent to the host.
                    if (playNotes)
                    {
                        const auto velocity = (juce::uint8) juce::jlimit (1, 127, (int) std::lround (ev.velocity * 127.0f));
                        midi.addEvent (juce::MidiMessage::noteOn (ev.channel, ev.pitch, velocity), offset + at);
                        rt.synth.noteOn (ev.channel, ev.pitch, ev.velocity, ev.drum);
                    }
                }
                else
                {
                    midi.addEvent (juce::MidiMessage::noteOff (ev.channel, ev.pitch), offset + at);
                    rt.synth.noteOff (ev.channel, ev.pitch);
                }
            }

            rt.synth.render (synthOut + cursor, n - cursor);

            if (rt.previewGain.isSmoothing())
            {
                for (int i = 0; i < n; ++i)
                    synthOut[i] *= rt.previewGain.getNextValue();
            }
            else
            {
                juce::FloatVectorOperations::multiply (synthOut, rt.previewGain.getTargetValue(), n);
            }
            limitPreview (synthOut, n);

            addToOutputs (buffer, offset, synthOut, n);
        }
    }

    //==========================================================================
    // Callbacks
    void timerCallback() override
    {
        clipHandoff.collectGarbage();
        notesHandoff.collectGarbage();
        applyPendingSession();

        if (getState() == SessionState::Recording)
        {
            if (autoStopped.load())
                finishRecording (StopReason::Limit);
            else if (rateChangeStop.load())
                finishRecording (StopReason::RateChange);
        }

        if (endReached.exchange (false))
            broadcast();

        handleRedetectTimer();
    }

    void handleAsyncUpdate() override
    {
        if (auto result = worker.takeResult())
            applyAnalysisResult (std::move (*result));

        if (aiResultReady.exchange (false))
            broadcast();
    }

    void changeListenerCallback (juce::ChangeBroadcaster* source) override
    {
        if (source == &owner.document)
            publishNotes();
    }

    void parameterChanged (const juce::String&, float) override
    {
        // Any thread (host automation can arrive on the audio thread): only flag it.
        lastParamChangeMs.store (juce::Time::getMillisecondCounter());
        redetectPending.store (true);
    }

    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}

    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override
    {
        paramGestures.fetch_add (1);
    }

    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override
    {
        if (paramGestures.fetch_sub (1) <= 0)
            paramGestures.store (0);
        lastParamChangeMs.store (juce::Time::getMillisecondCounter());
    }

    JUCE_DECLARE_NON_COPYABLE (Impl)
};

//==============================================================================
HumScribeProcessor::HumScribeProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "HumScribe", createParameterLayout())
{
    impl = std::make_unique<Impl> (*this);

    // Standalone: the input is usually a microphone next to the speakers, so monitoring is off
    // by default to avoid feedback. Saved state (setStateInformation) still overrides this.
    if (wrapperType == wrapperType_Standalone)
        if (auto* p = apvts.getParameter (ParamID::monitor))
            p->setValueNotifyingHost (0.0f);
}

HumScribeProcessor::~HumScribeProcessor()
{
    impl.reset();
}

InputMode HumScribeProcessor::getInputMode() const
{
    return (InputMode) juce::jlimit (0, 3, juce::roundToInt (impl->pMode->load()));
}

void HumScribeProcessor::setInputMode (InputMode mode)
{
    if (auto* p = apvts.getParameter (ParamID::mode))
        p->setValueNotifyingHost (p->convertTo0to1 ((float) (int) mode));
}

hs::Mode HumScribeProcessor::getEngineMode() const { return impl->engineMode(); }

//==============================================================================
SessionState HumScribeProcessor::getSessionState() const { return impl->getState(); }
StatusMessage HumScribeProcessor::getStatusMessage() const { return impl->getStatus(); }
void HumScribeProcessor::clearStatusMessage() { impl->setStatus ({}, false); }

void HumScribeProcessor::clearSession()
{
    impl->discardSession();
    impl->setStatus ({}, false);
    impl->broadcast();
}

//==============================================================================
void HumScribeProcessor::startRecording() { impl->startRecording(); }
void HumScribeProcessor::stopRecording() { impl->finishRecording (StopReason::User); }
bool HumScribeProcessor::isRecording() const { return impl->getState() == SessionState::Recording; }
float HumScribeProcessor::getInputLevel() const { return impl->inputLevel.load(); }
bool HumScribeProcessor::consumeInputClipFlag() { return impl->clipFlag.exchange (false); }
bool HumScribeProcessor::hasInputSignal() const { return impl->sawSignal.load(); }

bool HumScribeProcessor::isWaitingForHostAudio() const
{
    if (isStandalone() || ! impl->capturing.load())
        return false;
    const auto now = juce::Time::getMillisecondCounter();
    const auto sinceStart = now - impl->recordStartMs.load();
    const auto sinceBlock = now - impl->lastProcessMs.load (std::memory_order_relaxed);
    return sinceStart > 700 && sinceBlock > 500;
}

//==============================================================================
bool HumScribeProcessor::hasAudio() const { return impl->clip != nullptr && ! impl->clip->samples.empty(); }
double HumScribeProcessor::getAudioLengthSeconds() const { return impl->audioLength.load(); }
double HumScribeProcessor::getAudioSampleRate() const { return impl->audioRate.load(); }
juce::String HumScribeProcessor::getAudioSourceName() const { return impl->sourceName; }

juce::Result HumScribeProcessor::loadAudioFile (const juce::File& file) { return impl->loadFile (file); }

juce::String HumScribeProcessor::getImportWildcard() { return "*.wav;*.wave;*.aif;*.aiff;*.aifc;*.flac;*.ogg;*.mp3"; }

bool HumScribeProcessor::isSupportedAudioFile (const juce::File& f)
{
    return f.hasFileExtension ("wav;wave;aif;aiff;aifc;flac;ogg;mp3");
}

void HumScribeProcessor::getWaveformPeaks (double startSeconds, double endSeconds, int numBins,
                                           std::vector<float>& mins, std::vector<float>& maxs) const
{
    if (impl->getState() == SessionState::Recording)
    {
        std::lock_guard<std::mutex> lock (impl->takeMutex);
        engine::computeWaveformPeaks (impl->take, startSeconds, endSeconds, numBins, mins, maxs);
        return;
    }

    if (impl->clip != nullptr)
    {
        engine::computeWaveformPeaks (*impl->clip, startSeconds, endSeconds, numBins, mins, maxs);
        return;
    }

    mins.assign ((size_t) juce::jmax (0, numBins), 0.0f);
    maxs.assign ((size_t) juce::jmax (0, numBins), 0.0f);
}

//==============================================================================
void HumScribeProcessor::startPlayback()
{
    if (isRecording())
        return;

    const double length = impl->timelineLength();
    if (length <= 0.0)
    {
        impl->setStatus ("There is nothing to play yet. Record or import some audio first.", false);
        return;
    }

    impl->publishNotes();   // make sure the latest edits are what plays

    if (impl->playheadSeconds.load() >= length - 1.0e-3)
        impl->seekTo (0.0);

    impl->playRequested.store (true);
    impl->broadcast();
}

void HumScribeProcessor::stopPlayback()
{
    impl->stopPlaybackInternal();
    impl->broadcast();
}

bool HumScribeProcessor::isPlaying() const { return impl->playRequested.load(); }
double HumScribeProcessor::getPlayheadSeconds() const { return impl->playheadSeconds.load(); }

void HumScribeProcessor::setPlayheadSeconds (double seconds)
{
    // The playhead may go a little past the end (the same room the piano roll shows), so a phrase
    // can be pasted after the last note (QA-205). Play from there starts again at the beginning.
    const double limit = std::max (8.0, impl->timelineLength() * 1.05 + 1.0);
    impl->seekTo (juce::jlimit (0.0, limit, std::isfinite (seconds) ? seconds : 0.0));
}

double HumScribeProcessor::getTimelineLengthSeconds() const { return impl->timelineLength(); }

void HumScribeProcessor::auditionNote (int midiPitch, float velocity)
{
    int start1, size1, start2, size2;
    impl->auditionFifo.prepareToWrite (1, start1, size1, start2, size2);
    if (size1 + size2 == 0)
        return;

    AuditionRequest r;
    r.pitch = juce::jlimit (0, 127, midiPitch);
    r.velocity = std::isfinite (velocity) ? juce::jlimit (0.0f, 1.0f, velocity) : 0.8f;
    r.drum = document.getKind() == hs::Mode::Drums;
    impl->auditionSlots[(size_t) (size1 > 0 ? start1 : start2)] = r;
    impl->auditionFifo.finishedWrite (1);
}

//==============================================================================
bool HumScribeProcessor::startAnalysis() { return impl->startAnalysis(); }
void HumScribeProcessor::cancelAnalysis() { impl->cancelAnalysis(); }
bool HumScribeProcessor::isAnalyzing() const { return impl->getState() == SessionState::Analyzing; }

float HumScribeProcessor::getAnalysisProgress() const
{
    if (impl->getState() == SessionState::Analyzing)
        return impl->worker.getProgress();
    return impl->analysis != nullptr ? 1.0f : 0.0f;
}

bool HumScribeProcessor::hasAnalysis() const { return impl->analysis != nullptr; }
double HumScribeProcessor::getDetectedTempo() const { return impl->detectedTempo.load(); }
double HumScribeProcessor::getEffectiveTempo() const { return impl->effectiveTempo(); }
bool HumScribeProcessor::hasHostTempo() const { return impl->hostHasTempo.load(); }

//==============================================================================
void HumScribeProcessor::redetectNotes()
{
    if (impl->analysis == nullptr)
    {
        impl->setStatus ("Analyse some audio first; then the notes can be detected again.", false);
        return;
    }

    impl->redetectPending.store (false);
    impl->redetectNow();
    if (impl->getState() == SessionState::HasAudio)
        impl->setState (SessionState::HasNotes);
    impl->broadcast();
}

void HumScribeProcessor::quantizeNotes (const std::vector<int>* noteIndices)
{
    auto notes = document.getNotes();
    if (notes.empty())
        return;

    const auto choice = quantizeChoiceFromIndex (juce::roundToInt (impl->pQuantize->load()));
    hs::QuantizeOptions options;
    options.bpm = impl->effectiveTempo();
    options.division = choice.division > 0 ? choice.division : 16;
    options.triplet = choice.division > 0 && choice.triplet;
    options.strength = juce::jlimit (0.0f, 1.0f, impl->pQuantStrength->load());

    if (noteIndices == nullptr)
    {
        hs::quantize (notes, options);
    }
    else
    {
        // One note at a time so indices stay valid (hs::quantize re-sorts its input).
        for (const int index : *noteIndices)
        {
            if (index < 0 || index >= (int) notes.size())
                continue;
            std::vector<hs::Note> single { notes[(size_t) index] };
            hs::quantize (single, options);
            if (! single.empty())
                notes[(size_t) index] = single.front();
        }
        hs::sortNotes (notes);
        hs::removeOverlaps (notes);
    }

    impl->commitLiveRedetect();
    document.setNotes (std::move (notes), "Quantize");
    impl->publishNotes();
}

double HumScribeProcessor::getGridSeconds() const
{
    const auto choice = quantizeChoiceFromIndex (juce::roundToInt (impl->pQuantize->load()));
    hs::QuantizeOptions options;
    options.bpm = impl->effectiveTempo();
    options.division = choice.division > 0 ? choice.division : 16;
    options.triplet = choice.division > 0 && choice.triplet;
    return hs::gridSeconds (options);
}

//==============================================================================
int HumScribeProcessor::getNumLayers() const { return (int) impl->layers.size(); }
int HumScribeProcessor::getActiveLayer() const { return impl->activeLayer; }
void HumScribeProcessor::setActiveLayer (int index)
{
    // Not while an analysis runs: its result belongs to the layer that was shown when it started.
    if (impl->getState() == SessionState::Analyzing || impl->getState() == SessionState::Recording)
        return;
    impl->activateLayer (index);
}
bool HumScribeProcessor::isSeparationAvailable() const { return findSeparationModel().existsAsFile(); }
bool HumScribeProcessor::isLayerSeparationSelected() const { return impl->layersRequested(); }

HumScribeProcessor::LayerInfo HumScribeProcessor::getLayer (int index) const
{
    LayerInfo info;
    if (index < 0 || index >= (int) impl->layers.size())
        return info;
    const auto& l = impl->layers[(size_t) index];
    info.name = layerName (l.stem);
    info.stem = l.stem;
    info.silent = l.silent;
    info.hasAudio = l.clip != nullptr || l.audioFile.existsAsFile();
    const auto& notes = index == impl->activeLayer ? document.getNotes() : l.notes.current.notes;
    info.mode = index == impl->activeLayer ? document.getKind() : l.notes.current.kind;
    for (const auto& n : notes)
        info.noteCount += n.muted ? 0 : 1;
    return info;
}

void HumScribeProcessor::showAllLayers()
{
    if (impl->getState() == SessionState::Analyzing || impl->getState() == SessionState::Recording)
        return;
    impl->showAllTracks();
}

bool HumScribeProcessor::isShowingAllLayers() const { return impl->allView && ! impl->layers.empty(); }

HumScribeProcessor::LayerPlayback HumScribeProcessor::getLayerPlayback (int index) const
{
    if (index < 0 || index >= (int) impl->layers.size())
        return {};
    const auto& l = impl->layers[(size_t) index];
    return { l.hearAudio, l.stem >= 0 && l.hearNotes };
}

void HumScribeProcessor::setLayerPlayback (int index, LayerPlayback playback)
{
    if (index < 0 || index >= (int) impl->layers.size())
        return;
    auto& l = impl->layers[(size_t) index];
    const bool notes = l.stem >= 0 && playback.notes;
    if (l.hearAudio == playback.audio && l.hearNotes == notes)
        return;
    const bool audioChanged = l.hearAudio != playback.audio;
    l.hearAudio = playback.audio;
    l.hearNotes = notes;
    if (impl->allView)
    {
        if (audioChanged)
            impl->installSharedClip (impl->buildAllTracksClip(), impl->sourceName);
        impl->publishNotes();
    }
    impl->broadcast();
}

std::vector<hs::Note> HumScribeProcessor::getLayerNotes (int index) const
{
    if (index < 0 || index >= (int) impl->layers.size())
        return {};
    return impl->layerNotesRef (index);
}

void HumScribeProcessor::getLayerWaveformPeaks (int index, double startSeconds, double endSeconds, int numBins,
                                                std::vector<float>& mins, std::vector<float>& maxs) const
{
    mins.assign ((size_t) juce::jmax (0, numBins), 0.0f);
    maxs.assign ((size_t) juce::jmax (0, numBins), 0.0f);
    if (index < 0 || index >= (int) impl->layers.size() || numBins <= 0 || ! (endSeconds > startSeconds))
        return;
    const auto& l = impl->layers[(size_t) index];
    if (l.stem < 0)
    {
        if (l.clip != nullptr)
            engine::computeWaveformPeaks (*l.clip, startSeconds, endSeconds, numBins, mins, maxs);
        return;
    }
    if (l.peakMin.empty())
        return;
    const double blocksPerSecond = hs::kSeparationSampleRate / (double) engine::kLayerPeakBlock;
    const double perBin = (endSeconds - startSeconds) * blocksPerSecond / numBins;
    for (int b = 0; b < numBins; ++b)
    {
        const auto first = (long long) std::floor ((startSeconds * blocksPerSecond) + b * perBin);
        const auto last = std::max (first, (long long) std::floor ((startSeconds * blocksPerSecond) + (b + 1) * perBin) - 1);
        float lo = 0.0f, hi = 0.0f;
        for (long long k = std::max (0LL, first); k <= last && k < (long long) l.peakMin.size(); ++k)
        {
            lo = std::min (lo, l.peakMin[(size_t) k]);
            hi = std::max (hi, l.peakMax[(size_t) k]);
        }
        mins[(size_t) b] = lo;
        maxs[(size_t) b] = hi;
    }
}

juce::File HumScribeProcessor::getLayerAudioFile (int index) const
{
    if (index < 0 || index >= (int) impl->layers.size())
        return {};
    const auto& f = impl->layers[(size_t) index].audioFile;
    return f.existsAsFile() ? f : juce::File();
}

juce::String HumScribeProcessor::getAnalysisStageText() const
{
    const int stage = impl->layerStage.load();
    if (stage < 0 || ! isAnalyzing())
        return {};
    if (stage == 0)
        return "Separating layers";
    if (stage > hs::kNumStems)
        return "Finding notes in every layer";
    return "Finding notes: " + layerName (stage - 1);
}

juce::File HumScribeProcessor::createTempMidiFileForLayer (int index) const
{
    if (index < 0 || index >= (int) impl->layers.size())
        return {};
    const auto& l = impl->layers[(size_t) index];
    const auto& notes = index == impl->activeLayer ? document.getNotes() : l.notes.current.notes;
    const auto kind = index == impl->activeLayer ? document.getKind() : l.notes.current.kind;
    if (std::none_of (notes.begin(), notes.end(), [] (const hs::Note& n) { return ! n.muted; }))
    {
        impl->setStatus ("The " + layerName (l.stem) + " layer has no notes to drag.", true);
        return {};
    }

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("HumScribe");
    if (! folder.isDirectory() && ! folder.createDirectory().wasOk())
    {
        impl->setStatus ("The temporary folder for MIDI files could not be created.", true);
        return {};
    }
    const auto name = juce::File::createLegalFileName (getSuggestedMidiName() + " - " + layerName (l.stem));
    auto target = folder.getChildFile (name + ".mid");
    if (target.exists() && ! target.deleteFile())
        target = folder.getNonexistentChildFile (name, ".mid", false);

    hs::MidiWriteOptions options;
    options.bpm = getEffectiveTempo();
    options.channel = kind == hs::Mode::Drums ? 9 : 0;
    options.trackName = (getSuggestedMidiName() + " - " + layerName (l.stem)).toStdString();
    if (kind != hs::Mode::Drums)
        options.program = impl->layerProgram (l.stem);
    if (! hs::writeMidiFile (target.getFullPathName().toStdString(), notes, options))
    {
        impl->setStatus ("The MIDI file for the " + layerName (l.stem) + " layer could not be written.", true);
        return {};
    }
    return target;
}

//==============================================================================
juce::Result HumScribeProcessor::exportMidi (const juce::File& destination) const
{
    auto fail = [this] (const juce::String& message)
    {
        impl->setStatus (message, true);
        return juce::Result::fail (message);
    };

    if (! impl->layers.empty())
        return impl->exportLayers (destination);

    const auto& notes = document.getNotes();
    if (notes.empty())
        return fail ("There are no notes to export yet. Analyse some audio first.");
    if (std::all_of (notes.begin(), notes.end(), [] (const hs::Note& n) { return n.muted; }))
        return fail ("Every note is muted, so there is nothing to export. Select some notes and press M to unmute them.");

    if (destination == juce::File() || destination.isDirectory())
        return fail ("Choose a file name to export the MIDI file to.");

    const auto folder = destination.getParentDirectory();
    if (! folder.isDirectory() && ! folder.createDirectory().wasOk())
        return fail ("The folder \"" + folder.getFullPathName() + "\" could not be created. Choose another location.");

    hs::MidiWriteOptions options;
    options.bpm = getEffectiveTempo();
    options.channel = document.getKind() == hs::Mode::Drums ? 9 : 0;
    options.trackName = getSuggestedMidiName().toStdString();
    if (document.getKind() != hs::Mode::Drums)
        options.program = instrumentGmProgram ((Instrument) juce::jlimit (0, kNumInstruments - 1,
                                                juce::roundToInt (impl->pInstrument->load())));

    if (! hs::writeMidiFile (destination.getFullPathName().toStdString(), notes, options))
        return fail ("\"" + destination.getFileName() + "\" could not be written. The folder may be read-only "
                     "or the file open in another program. Choose another location.");

    return juce::Result::ok();
}

juce::File HumScribeProcessor::createTempMidiFile() const
{
    if (document.isEmpty())
    {
        impl->setStatus ("There are no notes to drag yet. Analyse some audio first.", true);
        return {};
    }

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("HumScribe");
    if (! folder.isDirectory() && ! folder.createDirectory().wasOk())
    {
        impl->setStatus ("The temporary folder for MIDI files could not be created.", true);
        return {};
    }

    // Old drag files are removed after a day; recent ones may still be referenced by a host.
    const auto cutoff = juce::Time::getCurrentTime() - juce::RelativeTime::days (1.0);
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*.mid", juce::File::findFiles))
        if (entry.getModificationTime() < cutoff)
            entry.getFile().deleteFile();

    const auto name = getSuggestedMidiName();
    auto target = folder.getChildFile (name + ".mid");
    if (target.exists() && ! target.deleteFile())
        target = folder.getNonexistentChildFile (name, ".mid", false);

    if (exportMidi (target).failed())
        return {};

    return target;
}

juce::File HumScribeProcessor::createTempMidiFileForNotes (const std::vector<hs::Note>& notes, const juce::String& nameSuffix) const
{
    std::vector<hs::Note> chosen;
    for (const auto& n : notes)
        if (! n.muted && n.end > n.start)
            chosen.push_back (n);

    if (chosen.empty())
    {
        impl->setStatus ("Select some notes that are not muted first.", true);
        return {};
    }

    // Start the file at the bar that holds the first note, so a dropped selection keeps its place
    // in the bar (beat 3 stays beat 3).
    double first = chosen.front().start;
    for (const auto& n : chosen)
        first = std::min (first, n.start);
    const double bar = 240.0 / juce::jmax (1.0, getEffectiveTempo());
    const double offset = std::floor (first / bar + 1.0e-9) * bar;
    for (auto& n : chosen)
    {
        n.start -= offset;
        n.end -= offset;
    }

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("HumScribe");
    if (! folder.isDirectory() && ! folder.createDirectory().wasOk())
    {
        impl->setStatus ("The temporary folder for MIDI files could not be created.", true);
        return {};
    }

    const auto name = juce::File::createLegalFileName (getSuggestedMidiName() + " " + nameSuffix).trim();
    auto target = folder.getChildFile (name + ".mid");
    if (target.exists() && ! target.deleteFile())
        target = folder.getNonexistentChildFile (name, ".mid", false);

    hs::MidiWriteOptions options;
    options.bpm = getEffectiveTempo();
    options.channel = document.getKind() == hs::Mode::Drums ? 9 : 0;
    options.trackName = name.toStdString();
    if (document.getKind() != hs::Mode::Drums)
        options.program = instrumentGmProgram ((Instrument) juce::jlimit (0, kNumInstruments - 1,
                                                juce::roundToInt (impl->pInstrument->load())));

    if (! hs::writeMidiFile (target.getFullPathName().toStdString(), chosen, options))
    {
        impl->setStatus ("The MIDI file for the selection could not be written.", true);
        return {};
    }
    return target;
}

HumScribeProcessor::DetectedScale HumScribeProcessor::getDetectedScale() const
{
    DetectedScale d;
    d.scale = impl->detectedScale.load();
    d.valid = d.scale != (int) hs::Scale::Chromatic && hasAnalysis();
    d.root = impl->detectedRoot.load();
    d.confidence = impl->detectedConfidence.load();
    return d;
}

void HumScribeProcessor::applyDetectedScale()
{
    const auto d = getDetectedScale();
    if (! d.valid)
        return;
    auto set = [this] (const char* id, float plainValue)
    {
        if (auto* p = apvts.getParameter (id))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
            p->endChangeGesture();
        }
    };
    set (ParamID::autoScale, 0.0f);
    set (ParamID::scaleKey, (float) d.root);
    set (ParamID::scaleType, (float) d.scale);
}

juce::String HumScribeProcessor::getSuggestedMidiName() const
{
    const auto kind = kindNoun (document.getKind());
    const auto bpm = juce::String (juce::roundToInt (getEffectiveTempo())) + " BPM";
    const auto source = impl->sourceName;

    juce::String name;
    if (source.isEmpty() || source == "Recording")
        name = "HumScribe " + kind + " " + bpm;
    else
        name = juce::File::createFileWithoutCheckingPath (source).getFileNameWithoutExtension() + " " + kind + " " + bpm;

    name = juce::File::createLegalFileName (name).trim();
    return name.isEmpty() ? juce::String ("HumScribe") : name;
}

//==============================================================================
AiStatus HumScribeProcessor::getAiStatus() const
{
    const juce::ScopedLock sl (impl->aiLock);
    return impl->aiStatus;
}

void HumScribeProcessor::checkAiAsync()
{
    if (! impl->aiThread.isThreadRunning())
        impl->aiThread.startThread();
}

bool HumScribeProcessor::isFirstRun() const
{
    return ! (bool) impl->settings->get ("firstRunDone", false);
}

void HumScribeProcessor::markFirstRunDone()
{
    impl->settings->set ("firstRunDone", true);
}

juce::var HumScribeProcessor::getUiPreference (const juce::String& key, const juce::var& fallback) const
{
    return impl->settings->get ("ui." + key, fallback);
}

void HumScribeProcessor::setUiPreference (const juce::String& key, const juce::var& value)
{
    impl->settings->set ("ui." + key, value);
}

//==============================================================================
void HumScribeProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    impl->prepare (sampleRate, samplesPerBlock);
}

void HumScribeProcessor::releaseResources()
{
    impl->release();
}

bool HumScribeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Any mono/stereo pairing: hosts differ (a mono microphone track feeding a stereo bus is common).
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    auto ok = [] (const juce::AudioChannelSet& s) { return s == juce::AudioChannelSet::mono() || s == juce::AudioChannelSet::stereo(); };
    return ok (in) && ok (out);
}

void HumScribeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    impl->process (buffer, midi);
}

void HumScribeProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    impl->processBypassed (buffer, midi);
}

juce::AudioProcessorEditor* HumScribeProcessor::createEditor() { return createHumScribeEditor (*this); }

//==============================================================================
void HumScribeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree root (kStateType);
    root.setProperty ("version", kStateVersion, nullptr);
    root.setProperty ("pluginVersion", HS_VERSION_STRING, nullptr);
    root.setProperty ("detectedTempo", impl->detectedTempo.load(), nullptr);
    root.appendChild (apvts.copyState(), nullptr);

    juce::ValueTree notes;
    {
        std::lock_guard<std::mutex> lock (impl->pendingMutex);
        if (impl->pendingSession.has_value())
            notes = impl->pendingSession->notes.createCopy();
    }

    if (! notes.isValid())
    {
        if (juce::MessageManager::existsAndIsCurrentThread())
        {
            notes = document.toValueTree();
        }
        else
        {
            // Off the message thread the document may be changing: use the last published copy.
            std::lock_guard<std::mutex> lock (impl->notesCacheMutex);
            notes = impl->notesCache.createCopy();
        }
    }

    if (notes.isValid())
        root.appendChild (notes, nullptr);

    juce::ValueTree layerTree;
    {
        std::lock_guard<std::mutex> lock (impl->pendingMutex);
        if (impl->pendingSession.has_value())
            layerTree = impl->pendingSession->layers.createCopy();
    }
    if (! layerTree.isValid())
    {
        std::lock_guard<std::mutex> lock (impl->layersCacheMutex);
        layerTree = impl->layersCache.createCopy();
    }
    if (layerTree.isValid())
        root.appendChild (layerTree, nullptr);

    if (auto xml = root.createXml())
        copyXmlToBinary (*xml, destData);
}

void HumScribeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    // Garbage, truncated or foreign data fails one of these checks and leaves the state alone.
    const auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    const auto root = juce::ValueTree::fromXml (*xml);
    if (! root.isValid() || ! root.hasType (kStateType))
        return;

    // Newer versions only add fields; unknown children and properties are ignored.
    for (const auto& child : root)
    {
        if (child.hasType (kNotesType) || child.hasType (kLayersType))
            continue;

        for (const auto& param : child)
        {
            if (! param.hasProperty ("id") || ! param.hasProperty ("value"))
                continue;

            auto* p = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (param.getProperty ("id").toString()));
            if (p == nullptr)
                continue;

            const auto text = param.getProperty ("value").toString().trim();
            if (text.isEmpty() || ! text.containsOnly ("0123456789.-+eE"))
                continue;

            const double value = text.getDoubleValue();
            if (std::isfinite (value))
                p->setValueNotifyingHost (p->convertTo0to1 ((float) value));
        }
    }

    Impl::PendingSession session;
    session.notes = root.getChildWithName (kNotesType).createCopy();
    session.layers = root.getChildWithName (kLayersType).createCopy();
    const double tempo = (double) root.getProperty ("detectedTempo", 0.0);
    session.tempo = (std::isfinite (tempo) && tempo > 0.0 && tempo <= 1000.0) ? tempo : 0.0;

    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        impl->applySession (session);
    }
    else
    {
        // Notes belong to the message thread; the 30 ms timer applies them.
        std::lock_guard<std::mutex> lock (impl->pendingMutex);
        impl->pendingSession = std::move (session);
    }
}

} // namespace humscribe

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new humscribe::HumScribeProcessor();
}

// HumScribe audio processor - the contract between the audio/engine side and the UI.
//
// THREADING
//   Audio thread   : processBlock only. Never allocates, locks or waits.
//   Analysis thread: one background thread owned by the processor runs hs::Engine::analyze.
//   Message thread : every other public method below, unless marked "any thread".
//
// The UI observes the processor in two ways:
//   * ChangeListener (this class is a ChangeBroadcaster): session state changed, analysis
//     finished or failed, audio loaded/cleared, status message changed, AI status known.
//   * Polling at ~30 Hz from a Timer: levels, progress, playhead, recording length.
// Note edits are observed through getDocument() (also a ChangeBroadcaster).
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "NoteDocument.h"
#include "Parameters.h"

#include "hs/Analysis.h"
#include "hs/Settings.h"
#include "hs/Types.h"

#include <memory>

namespace humscribe
{

enum class SessionState
{
    Empty,      // nothing recorded or loaded
    Recording,  // capturing input
    HasAudio,   // audio captured / imported, not analysed yet
    Analyzing,  // background analysis running
    HasNotes    // analysis done; the document holds notes (possibly zero)
};

struct StatusMessage
{
    juce::String text;    // short, plain language; empty = nothing to show
    bool isError = false;
    int serial = 0;       // increments whenever the message changes
};

struct AiStatus
{
    bool checked = false;    // false until the first check has completed
    bool available = false;
    juce::String detail;     // why it is unavailable (for the troubleshooting text)
};

class HumScribeProcessor : public juce::AudioProcessor,
                           public juce::ChangeBroadcaster
{
public:
    HumScribeProcessor();
    ~HumScribeProcessor() override;

    //==========================================================================
    // Parameters (see Parameters.h for IDs). Public so the UI can attach controls.
    juce::AudioProcessorValueTreeState apvts;

    InputMode getInputMode() const;                 // any thread
    void setInputMode (InputMode mode);             // convenience wrapper around the parameter

    /** The engine the current mode maps to (Import mode follows the importContent parameter). */
    hs::Mode getEngineMode() const;

    //==========================================================================
    // Session
    SessionState getSessionState() const;           // any thread
    StatusMessage getStatusMessage() const;
    void clearStatusMessage();

    /** Discards audio, analysis and notes (undo history included). */
    void clearSession();

    //==========================================================================
    // Recording (from the plugin's audio input: the DAW track, or the sound card in Standalone)
    static constexpr double kMaxRecordSeconds = 300.0;

    /** Starts a new take. Any previous audio, analysis and notes are discarded. */
    void startRecording();
    /** Stops the take. If it is long enough the state becomes HasAudio. */
    void stopRecording();
    bool isRecording() const;                       // any thread

    /** Current input peak, 0..1 (can exceed 1 when clipping). Decays smoothly; any thread. */
    float getInputLevel() const;
    /** True if the input has clipped since the last call to this method. */
    bool consumeInputClipFlag();
    /** True once some non-silent input has been seen since the last startRecording()/reset. */
    bool hasInputSignal() const;
    /** True while recording in a DAW that is not sending audio to the plugin at all (many DAWs,
        SoundCraft among them, only process plugins while their transport plays). Any thread. */
    bool isWaitingForHostAudio() const;

    //==========================================================================
    // Audio clip (recorded or imported), mono, at getAudioSampleRate()
    bool hasAudio() const;
    double getAudioLengthSeconds() const;           // grows while recording; any thread
    double getAudioSampleRate() const;
    juce::String getAudioSourceName() const;        // "Recording" or the imported file name

    /** Loads an audio file (wav, aiff, flac, ogg, mp3 and whatever else the platform decodes).
        Blocking; files longer than kMaxImportSeconds are rejected with a clear message.
        Replaces the current session. Sets the status message on failure as well as returning it. */
    juce::Result loadAudioFile (const juce::File& file);
    static constexpr double kMaxImportSeconds = 600.0;
    static juce::String getImportWildcard();        // e.g. "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"
    static bool isSupportedAudioFile (const juce::File& file);

    /** Min/max peaks for drawing the waveform between two times. Vectors are resized to numBins.
        Safe to call while recording. */
    void getWaveformPeaks (double startSeconds, double endSeconds, int numBins,
                           std::vector<float>& mins, std::vector<float>& maxs) const;

    //==========================================================================
    // Playback of the clip and/or the detected notes (built-in preview synth + MIDI out to the host)
    void startPlayback();
    void stopPlayback();
    bool isPlaying() const;                         // any thread
    double getPlayheadSeconds() const;              // any thread
    void setPlayheadSeconds (double seconds);
    /** Total length shown in the timeline: the longer of the audio and the last note end. */
    double getTimelineLengthSeconds() const;

    /** Plays one short note through the preview synth (piano-roll click feedback). */
    void auditionNote (int midiPitch, float velocity);

    //==========================================================================
    // Analysis
    /** Analyses the current audio with the current mode in the background.
        Returns false (and sets a status message) if there is nothing to analyse. */
    bool startAnalysis();
    void cancelAnalysis();
    bool isAnalyzing() const;                       // any thread
    float getAnalysisProgress() const;              // 0..1; any thread
    bool hasAnalysis() const;

    /** Tempo found in the audio (0 if unknown). */
    double getDetectedTempo() const;
    /** Tempo used for the grid, quantize and MIDI export: manual value, else host tempo
        when a host provides one, else detected tempo, else 120. */
    double getEffectiveTempo() const;
    /** True when a DAW is supplying tempo. */
    bool hasHostTempo() const;

    //==========================================================================
    // Notes
    NoteDocument& getDocument() { return document; }

    /** Re-creates the notes from the stored analysis using the current parameters, as one
        undoable step. Called automatically (coalesced) when a detection parameter changes. */
    void redetectNotes();

    /** Applies the current quantize grid to the document (all notes, or only the given indices). */
    void quantizeNotes (const std::vector<int>* noteIndices = nullptr);

    /** Key and scale found in the current notes (before any correction). Any thread. */
    struct DetectedScale { bool valid = false; int root = 0; int scale = 0; float confidence = 0.0f; };
    DetectedScale getDetectedScale() const;

    /** Copies the detected key into the manual Key/Scale settings and turns Auto scale correction off. */
    void applyDetectedScale();

    /** Seconds per grid step for snapping in the piano roll (uses the quantize choice,
        or 1/16 when quantize is Off). */
    double getGridSeconds() const;

    //==========================================================================
    // Layers: Audio Import with "Full song: separate layers" splits the song into vocals, drums,
    // bass, piano and other (Spleeter), and finds the notes of each layer with the engine that
    // suits it. One layer is shown at a time: its audio plays and its notes are in getDocument().
    struct LayerInfo
    {
        juce::String name;              // "Vocals", "Drums", "Bass", "Piano", "Other" or "Original"
        int stem = -1;                  // hs::Stem index, -1 for the original song
        hs::Mode mode = hs::Mode::Instrument;
        int noteCount = 0;              // notes that are not muted
        bool silent = false;            // this layer is (almost) empty in the song
        bool hasAudio = false;          // false after reopening a project (audio is not stored)
    };

    int getNumLayers() const;           // 0 when the session is not separated
    LayerInfo getLayer (int index) const;
    int getActiveLayer() const;         // -1 when the session is not separated
    void setActiveLayer (int index);    // ignored while analysing or recording
    /** True when the separation model is installed. */
    bool isSeparationAvailable() const;
    /** True when Audio Import is set to separate layers. */
    bool isLayerSeparationSelected() const;
    /** The layer's notes as a temp .mid (absolute times) for drag-and-drop. Invalid File on failure. */
    juce::File createTempMidiFileForLayer (int index) const;
    /** The layer's separated audio (stereo WAV, 44.1 kHz) while the session lasts, else an invalid File. */
    juce::File getLayerAudioFile (int index) const;
    /** "Separating layers" or "Finding notes: Vocals" while a layer analysis runs, else empty. */
    juce::String getAnalysisStageText() const;

    /** "All tracks": the original song and every layer side by side. Playback plays the chosen audio
        (the original and/or layers) with the notes of the chosen layers. Choosing one layer with
        setActiveLayer() leaves this view. */
    void showAllLayers();
    bool isShowingAllLayers() const;
    /** What playback uses from a layer in "All tracks" (the original song has audio only). */
    struct LayerPlayback { bool audio = false, notes = false; };
    LayerPlayback getLayerPlayback (int index) const;
    void setLayerPlayback (int index, LayerPlayback playback);
    /** A layer's notes (copy), for drawing. */
    std::vector<hs::Note> getLayerNotes (int index) const;
    /** Min/max of a layer's audio between two times (mono), for drawing. Vectors are resized to numBins
        (zeros when the layer has no audio). */
    void getLayerWaveformPeaks (int index, double startSeconds, double endSeconds, int numBins,
                                std::vector<float>& mins, std::vector<float>& maxs) const;

    //==========================================================================
    // MIDI export
    /** Writes the document to a .mid file. Drums go to channel 10. A separated session writes one
        track per layer (format 1). */
    juce::Result exportMidi (const juce::File& destination) const;
    /** Writes a temp .mid for drag-and-drop into the DAW. Returns an invalid File on failure. */
    juce::File createTempMidiFile() const;
    juce::String getSuggestedMidiName() const;      // without extension

    /** Writes the given notes (e.g. the piano-roll selection) to a temp .mid for drag-and-drop or the
        clipboard. Times are shifted so the file starts at the bar holding the first note, so the
        rhythm lands on the grid where it is dropped. Muted notes are skipped. Invalid File on failure. */
    juce::File createTempMidiFileForNotes (const std::vector<hs::Note>& notes, const juce::String& nameSuffix) const;

    //==========================================================================
    // Environment
    bool isStandalone() const { return wrapperType == wrapperType_Standalone; }
    AiStatus getAiStatus() const;
    /** Loads the AI runtime in the background and broadcasts a change when the result is known. */
    void checkAiAsync();

    /** First-run setup guide flag, stored in the user's settings file (not in the project). */
    bool isFirstRun() const;
    void markFirstRunDone();

    /** Per-user UI preferences (window size, advanced panel open, ...) kept in the settings file. */
    juce::var getUiPreference (const juce::String& key, const juce::var& fallback) const;
    void setUiPreference (const juce::String& key, const juce::var& value);

    //==========================================================================
    // juce::AudioProcessor
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    /** Host bypass: dry pass-through, no capture, sounding notes released immediately. */
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "HumScribe"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }   // LV2 hosts list it as a preset (QA-208)
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

private:
    NoteDocument document;

    struct Impl;
    std::unique_ptr<Impl> impl;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HumScribeProcessor)
};

/** Implemented by the UI (PluginEditor.cpp). */
juce::AudioProcessorEditor* createHumScribeEditor (HumScribeProcessor& processor);

} // namespace humscribe

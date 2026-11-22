// HumScribeUiSnapshot: renders the editor headlessly to PNG files for design review, checks
// the piano roll's pure logic and the editor's state handling, and times a full-editor paint
// with 2,000 notes.
//
//   HumScribeUiSnapshot.exe [outputFolder]
//
// Most scenes drive the editor through the processor's public API and the NoteDocument. States
// that need a live microphone or a running analysis (recording, analysing, input level, first-run
// guide variations) are rendered through a SessionSource override. The final scene runs the real
// processor end to end: it imports a synthetic WAV, analyses it with the AI engine and renders
// the result. Exit code 0 = every check passed.
#include "PluginEditor.h"
#include "engine/TestHooks.h"
#include "ui/PianoRollModel.h"

#include <cmath>
#include <cstdio>
#include <random>

// JUCE_MODAL_LOOPS_PERMITTED is 0 in this build; this internal JUCE function dispatches one message.
namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }

#if JUCE_DEBUG && JUCE_WINDOWS
 #include <windows.h>
 #include <atomic>
 #include <string>

// In Debug builds JUCE reports jassert failures and leaked objects through OutputDebugString,
// which is invisible without a debugger. OutputDebugString raises a special exception first, so a
// vectored handler can echo every debug message to stderr and count assertion failures.
static std::atomic<int> debugAssertions { 0 };
static std::atomic<bool> debugCaptureWorks { false };

static LONG CALLBACK echoDebugOutput (EXCEPTION_POINTERS* info)
{
    static thread_local std::string last;
    const auto code = info->ExceptionRecord->ExceptionCode;
    std::string text;

    if (code == 0x4001000A /* DBG_PRINTEXCEPTION_WIDE_C */ && info->ExceptionRecord->NumberParameters >= 2)
        text = juce::String (reinterpret_cast<const wchar_t*> (info->ExceptionRecord->ExceptionInformation[1])).toStdString();
    else if (code == 0x40010006 /* DBG_PRINTEXCEPTION_C */ && info->ExceptionRecord->NumberParameters >= 2)
        text = reinterpret_cast<const char*> (info->ExceptionRecord->ExceptionInformation[1]);
    else
        return EXCEPTION_CONTINUE_SEARCH;

    if (text.find ("hs-capture-selftest") != std::string::npos)
    {
        debugCaptureWorks = true;
        return EXCEPTION_CONTINUE_SEARCH;
    }

    if (text != last)   // the wide and narrow variants of one message arrive back to back
    {
        last = text;
        std::fprintf (stderr, "[debug output] %s", text.c_str());
        if (text.find ("JUCE Assertion failure") != std::string::npos || text.find ("Leaked objects") != std::string::npos)
            ++debugAssertions;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

using namespace humscribe;
using namespace humscribe::ui;

namespace
{
int failures = 0, checks = 0;

void check (bool ok, const char* what)
{
    ++checks;
    if (! ok)
    {
        ++failures;
        std::printf ("  FAIL: %s\n", what);
    }
}

void pump (int ms = 0)
{
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + ms;
    do
    {
        for (int i = 0; i < 1000 && juce::detail::dispatchNextMessageOnSystemQueue (true); ++i) {}
        if (ms > 0)
            juce::Thread::sleep (2);
    }
    while (juce::Time::getMillisecondCounterHiRes() < deadline);
}

//==============================================================================
/** Substitutes live session values when `active`; otherwise forwards to the real processor. */
struct FakeSource : SessionSource
{
    using SessionSource::SessionSource;

    bool active = true;
    SessionState state = SessionState::Empty;
    StatusMessage message;
    bool recording = false, analyzing = false, signal = true, audio = false, playing = false;
    bool standaloneApp = false, firstRun = false;
    float level = 0.0f, progress = 0.0f;
    double audioLength = 0.0, playhead = 0.0, detectedTempo = 0.0;
    AiStatus ai { true, true, {} };
    juce::String sourceName, device;

    void reset()
    {
        state = SessionState::Empty;
        message = {};
        recording = analyzing = playing = false;
        signal = true;
        audio = false;
        level = progress = 0.0f;
        audioLength = playhead = detectedTempo = 0.0;
        sourceName.clear();
    }

    SessionState getSessionState() const override   { return active ? state : SessionSource::getSessionState(); }
    StatusMessage getStatusMessage() const override { return active ? message : SessionSource::getStatusMessage(); }
    bool isRecording() const override               { return active ? recording : SessionSource::isRecording(); }
    bool isAnalyzing() const override               { return active ? analyzing : SessionSource::isAnalyzing(); }
    float getAnalysisProgress() const override      { return active ? progress : SessionSource::getAnalysisProgress(); }
    float getInputLevel() const override            { return active ? level : SessionSource::getInputLevel(); }
    bool consumeInputClipFlag() override            { return active ? false : SessionSource::consumeInputClipFlag(); }
    bool hasInputSignal() const override            { return active ? signal : SessionSource::hasInputSignal(); }
    bool hasAudio() const override                  { return active ? audio : SessionSource::hasAudio(); }
    double getAudioLengthSeconds() const override   { return active ? audioLength : SessionSource::getAudioLengthSeconds(); }
    juce::String getAudioSourceName() const override { return active ? sourceName : SessionSource::getAudioSourceName(); }
    bool isPlaying() const override                 { return active ? playing : SessionSource::isPlaying(); }
    double getPlayheadSeconds() const override      { return active ? playhead : SessionSource::getPlayheadSeconds(); }
    double getDetectedTempo() const override        { return active ? detectedTempo : SessionSource::getDetectedTempo(); }
    AiStatus getAiStatus() const override           { return active ? ai : SessionSource::getAiStatus(); }
    bool isFirstRun() const override                { return active ? firstRun : SessionSource::isFirstRun(); }
    bool isStandalone() const override              { return active ? standaloneApp : SessionSource::isStandalone(); }
    juce::String getInputDeviceName() const override { return active ? device : SessionSource::getInputDeviceName(); }

    double getTimelineLengthSeconds() const override
    {
        if (! active)
            return SessionSource::getTimelineLengthSeconds();
        double end = audioLength;
        for (const auto& n : processor.getDocument().getNotes())
            end = juce::jmax (end, n.end);
        return end;
    }

    void getWaveformPeaks (double t0, double t1, int bins, std::vector<float>& mins, std::vector<float>& maxs) const override
    {
        if (! active)
            return SessionSource::getWaveformPeaks (t0, t1, bins, mins, maxs);

        // A plausible voice-like envelope: phrases of syllables with a little noise.
        mins.assign ((size_t) juce::jmax (0, bins), 0.0f);
        maxs.assign ((size_t) juce::jmax (0, bins), 0.0f);
        for (int i = 0; i < bins; ++i)
        {
            const double t = t0 + (t1 - t0) * (i + 0.5) / bins;
            if (t < 0.0 || t > audioLength)
                continue;
            const double syllable = std::pow (std::abs (std::sin (t * juce::MathConstants<double>::pi * 2.0)), 0.6);
            const double phrase = 0.55 + 0.45 * std::sin (t * 0.9);
            const double wobble = 0.85 + 0.15 * std::sin (t * 37.0);
            const auto a = (float) juce::jlimit (0.0, 1.0, syllable * phrase * wobble * 0.9);
            maxs[(size_t) i] = a;
            mins[(size_t) i] = -a * 0.92f;
        }
    }
};

//==============================================================================
std::vector<hs::Note> melody()
{
    // "Twinkle"-like phrase at 120 BPM with a held ending, as a hummed take might come out.
    const int pitches[] = { 60, 60, 67, 67, 69, 69, 67, 65, 65, 64, 64, 62, 62, 60,
                            67, 67, 65, 65, 64, 64, 62, 67, 67, 65, 65, 64, 64, 62 };
    const double lens[] = { 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 2 };
    std::vector<hs::Note> notes;
    double t = 0.25;
    for (size_t i = 0; i < std::size (pitches); ++i)
    {
        hs::Note n;
        n.start = t;
        n.end = t + lens[i] * 0.5 - 0.06;
        n.pitch = pitches[i];
        n.velocity = 0.45f + 0.5f * (float) ((i * 7) % 10) / 10.0f;
        notes.push_back (n);
        t += lens[i] * 0.5;
    }
    return notes;
}

std::vector<hs::Note> drumPattern()
{
    std::vector<hs::Note> notes;
    auto add = [&] (double beat, int pitch, float vel, float conf)
    {
        hs::Note n;
        n.start = 0.25 + beat * 0.5;
        n.end = n.start + 0.08;
        n.pitch = pitch;
        n.velocity = vel;
        n.confidence = conf;
        notes.push_back (n);
    };

    for (int bar = 0; bar < 4; ++bar)
    {
        const double b = bar * 4.0;
        add (b + 0.0, 36, 0.95f, 0.95f);
        add (b + 1.5, 36, 0.70f, bar == 2 ? 0.35f : 0.9f);
        add (b + 2.0, 36, 0.90f, 0.9f);
        add (b + 1.0, 38, 0.90f, 0.92f);
        add (b + 3.0, 38, 0.85f, bar == 1 ? 0.3f : 0.9f);
        for (int e = 0; e < 8; ++e)
            add (b + e * 0.5, 42, e % 2 == 0 ? 0.7f : 0.45f, (bar == 3 && e == 5) ? 0.25f : 0.85f);
        if (bar == 3)
        {
            add (b + 3.5, 46, 0.8f, 0.4f);
            add (b + 3.75, 45, 0.75f, 0.8f);
        }
    }
    add (16.0, 49, 1.0f, 0.9f);
    add (6.5, 51, 0.6f, 0.45f);   // a GM pitch outside the seven lanes
    return notes;
}

std::vector<hs::Note> denseNotes (int count, double seconds)
{
    std::mt19937 rng (1234);
    std::uniform_real_distribution<double> start (0.0, seconds), len (0.08, 0.6);
    std::uniform_int_distribution<int> pitch (36, 96);
    std::uniform_real_distribution<float> vel (0.2f, 1.0f);
    std::vector<hs::Note> notes ((size_t) count);
    for (auto& n : notes)
    {
        n.start = start (rng);
        n.end = n.start + len (rng);
        n.pitch = pitch (rng);
        n.velocity = vel (rng);
    }
    return notes;
}

//==============================================================================
void logicChecks()
{
    std::printf ("Logic checks\n");

    // time <-> x
    TimeAxis t;
    t.pixelsPerSecond = 80.0;
    t.startSeconds = 2.0;
    t.originX = 56.0f;
    check (std::abs (t.toX (2.0) - 56.0f) < 1.0e-4f, "time 2.0 maps to the grid origin");
    check (std::abs (t.toSeconds (t.toX (7.25)) - 7.25) < 1.0e-6, "time -> x -> time round trip");

    // pitch <-> row <-> y
    RowMap rows;
    RowAxis ra;
    ra.rowHeight = 12.0f;
    ra.scrollY = 300.0f;
    ra.originY = 76.0f;
    check (rows.rowForPitch (60) == 67 && rows.pitchForRow (67) == 60, "pitch 60 is row 67");
    check (ra.rowAt (ra.rowTop (67) + 1.0f) == 67 && ra.rowAt (ra.rowTop (67) + 11.0f) == 67, "row -> y -> row");
    check (rows.getRowName (rows.rowForPitch (60)) == "C4" && rows.isOctaveStartRow (67), "C4 label on the C row");
    check (rows.isBlackKeyRow (rows.rowForPitch (61)) && ! rows.isBlackKeyRow (rows.rowForPitch (64)), "black key rows");

    // snapping
    check (std::abs (snapToGrid (0.26, 0.125) - 0.25) < 1.0e-9, "snap to nearest grid line");
    check (std::abs (snappedDelta (0.1, 0.2, 0.125, true) - 0.15) < 1.0e-9, "snapped delta lands the anchor on the grid");
    check (std::abs (snappedDelta (0.1, 0.2, 0.125, false) - 0.2) < 1.0e-9, "Alt (no snap) keeps the raw delta");
    check (snapToGrid (0.3, 0.0) == 0.3, "grid 0 disables snapping");

    // hit-testing
    std::vector<hs::Note> notes (2);
    notes[0].start = 1.0; notes[0].end = 1.5; notes[0].pitch = 60;
    notes[1].start = 1.2; notes[1].end = 2.0; notes[1].pitch = 62;
    TimeAxis ht;
    ht.pixelsPerSecond = 100.0;
    RowAxis hr;
    const double maxLen = longestNote (notes);
    const float y60 = hr.rowTop (rows.rowForPitch (60)) + 6.0f;
    check (hitTest (notes, maxLen, ht, rows, hr, { 125.0f, y60 }).zone == HitZone::Body, "middle of a note is the body");
    check (hitTest (notes, maxLen, ht, rows, hr, { 101.0f, y60 }).zone == HitZone::LeftEdge, "left edge zone");
    check (hitTest (notes, maxLen, ht, rows, hr, { 149.0f, y60 }).zone == HitZone::RightEdge, "right edge zone");
    check (hitTest (notes, maxLen, ht, rows, hr, { 300.0f, y60 }).index == -1, "empty space hits nothing");
    check (hitTest (notes, maxLen, ht, rows, hr, { 150.0f, hr.rowTop (rows.rowForPitch (62)) + 6.0f }).index == 1, "second note found");
    check (notesInRect (notes, maxLen, ht, rows, hr, { 90.0f, 0.0f, 50.0f, 2000.0f }).size() == 2, "rubber band finds both notes");

    // drum lanes
    RowMap drums;
    std::vector<hs::Note> hits (2);
    hits[0].pitch = 36; hits[1].pitch = 51;
    drums.setDrums (hits);
    check (drums.getNumRows() == 8, "seven named lanes plus one extra pitch");
    check (drums.rowForPitch (38) == 1 && drums.getRowName (1) == "Snare", "snare lane");
    check (drums.pitchForRow (7) == 51 && drums.getRowName (7) == "Ride", "extra GM pitch gets a named lane");
    check (drums.rowForPitch (60) == -1, "pitch without a lane");
    hits[1].start = 0.5; hits[1].end = 0.52;
    check (hitTest (hits, 0.02, ht, drums, hr, { 55.0f, hr.rowTop (7) + 4.0f }).zone == HitZone::Body,
           "short drum hits are clickable and never resized");

    // selection re-mapping
    std::vector<hs::Note> doc = notes;
    std::vector<hs::Note> selected { doc[1] };
    doc[1].start = 0.5;   // moved before the other note; the document re-sorts
    doc[1].end = 1.3;
    std::vector<hs::Note> sorted { doc[1], doc[0] };
    check (remapSelection (sorted, { doc[1] }) == std::vector<int> { 0 }, "selection follows a moved note after sorting");
    check (remapSelection (sorted, selected).empty(), "replaced notes clear the selection");
}

//==============================================================================
struct Scene
{
    juce::String name;
    int width = 980, height = 640;
    float scale = 1.0f;
};

bool writePng (const juce::Image& img, const juce::File& file)
{
    file.deleteFile();
    juce::FileOutputStream out (file);
    return out.openedOk() && juce::PNGImageFormat().writeImageToStream (img, out);
}

void settle (HumScribeEditor& editor, HumScribeProcessor& p)
{
    p.getDocument().dispatchPendingMessages();
    p.dispatchPendingMessages();
    editor.refreshNow();
}

juce::File render (HumScribeEditor& editor, HumScribeProcessor& p, const juce::File& dir, const Scene& s)
{
    if (editor.getWidth() != s.width || editor.getHeight() != s.height)
        editor.setSize (s.width, s.height);
    settle (editor, p);
    const auto img = editor.createComponentSnapshot (editor.getLocalBounds(), true, s.scale);
    const auto file = dir.getChildFile (s.name + ".png");
    check (writePng (img, file), ("write " + s.name).toRawUTF8());
    std::printf ("  %s\n", file.getFullPathName().toRawUTF8());
    return file;
}

bool writeSyntheticWav (const juce::File& file)
{
    // Piano-like tones (harmonics with decay): an arpeggio, then a C major chord.
    const double sr = 44100.0;
    const int total = (int) (sr * 6.0);
    std::vector<float> data ((size_t) total, 0.0f);
    auto tone = [&] (double start, double len, int midi, float amp)
    {
        const double f0 = 440.0 * std::pow (2.0, (midi - 69) / 12.0);
        const int s0 = (int) (start * sr), s1 = juce::jmin (total, (int) ((start + len) * sr));
        for (int i = s0; i < s1; ++i)
        {
            const double t = (i - s0) / sr;
            const double env = std::exp (-t * 2.2) * juce::jmin (1.0, t * 200.0) * juce::jmin (1.0, (s1 - i) / (0.02 * sr));
            double v = 0.0;
            for (int h = 1; h <= 5; ++h)
                v += std::sin (2.0 * juce::MathConstants<double>::pi * f0 * h * t) / (h * h);
            data[(size_t) i] += (float) (amp * env * v);
        }
    };
    const int arp[] = { 60, 64, 67, 72, 67, 64, 62, 65 };
    for (int i = 0; i < 8; ++i)
        tone (0.2 + i * 0.45, 0.42, arp[i], 0.30f);
    for (int m : { 60, 64, 67 })
        tone (4.0, 1.6, m, 0.22f);

    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
    if (stream == nullptr)
        return false;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (1).withBitsPerSample (16));
    if (writer == nullptr)
        return false;
    const float* chans[] = { data.data() };
    return writer->writeFromFloatArrays (chans, 1, total);
}

} // namespace

//==============================================================================
int main (int argc, char** argv)
{
   #if JUCE_DEBUG && JUCE_WINDOWS
    AddVectoredExceptionHandler (1, echoDebugOutput);
    juce::Logger::outputDebugString ("hs-capture-selftest");
    check (debugCaptureWorks.load(), "Debug output capture works (so a clean run really means no assertions)");
   #endif
    juce::ScopedJuceInitialiser_GUI gui;

    const juce::File outDir = argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]))
                                       : juce::File (HS_TEST_OUTPUT_DIR).getChildFile ("ui");
    outDir.createDirectory();
    humscribe::testhooks::setUserSettingsDirectory (outDir.getChildFile ("settings"));

    logicChecks();

    auto processor = std::make_unique<HumScribeProcessor>();
    auto fakeOwner = std::make_unique<FakeSource> (*processor);
    auto& fake = *fakeOwner;
    auto editor = std::make_unique<HumScribeEditor> (*processor, std::move (fakeOwner));
    auto& doc = processor->getDocument();
    auto& roll = editor->getPianoRoll();

    auto setMode = [&] (InputMode m) { processor->setInputMode (m); };
    auto setParam = [&] (const char* id, float denormalised)
    {
        auto* param = processor->apvts.getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (denormalised));
    };

    std::printf ("Scenes -> %s\n", outDir.getFullPathName().toRawUTF8());

    // Empty states per mode
    const char* modeNames[] = { "voice", "drums", "instrument", "import" };
    for (int m = 0; m < 4; ++m)
    {
        setMode ((InputMode) m);
        render (*editor, *processor, outDir, { juce::String ("01_empty_") + modeNames[m] });
    }
    setMode (InputMode::Voice);
    settle (*editor, *processor);
    check (editor->getStepButton (0).isEmphasised() && ! editor->getStepButton (1).isEnabled(),
           "empty: Record is the emphasised step, Analyze disabled");

    // Recording
    fake.state = SessionState::Recording;
    fake.recording = fake.audio = true;
    fake.audioLength = 6.3;
    fake.level = 0.45f;
    render (*editor, *processor, outDir, { "02_recording" });

    fake.signal = false;
    fake.level = 0.0f;
    fake.audioLength = 3.2;
    render (*editor, *processor, outDir, { "03_recording_no_signal" });
    check (editor->getStatusText().containsIgnoreCase ("no sound"), "silent recording warns that no sound is arriving");

    // Audio captured
    fake.reset();
    fake.state = SessionState::HasAudio;
    fake.audio = true;
    fake.audioLength = 14.4;
    fake.sourceName = "Recording";
    render (*editor, *processor, outDir, { "04_has_audio" });
    check (editor->getStepButton (1).isEmphasised(), "audio captured: Analyze is emphasised");
    check (roll.getTimeAxis().toSeconds ((float) roll.getGridArea().getRight()) >= 14.4,
           "after recording stops the whole take is in view");

    fake.state = SessionState::Analyzing;
    fake.analyzing = true;
    fake.progress = 0.42f;
    render (*editor, *processor, outDir, { "05_analyzing" });

    // Pitched notes
    fake.reset();
    fake.state = SessionState::HasNotes;
    fake.audio = true;
    fake.audioLength = 14.4;
    fake.sourceName = "Recording";
    fake.playing = true;
    fake.playhead = 3.1;
    fake.message = { "Found 28 notes.", false, 1 };
    doc.setNotes (melody(), hs::Mode::Voice, "Detect notes");
    settle (*editor, *processor);
    roll.setSelection ({ 4, 5, 6 });
    render (*editor, *processor, outDir, { "06_notes_voice" });
    check (editor->getStepButton (2).isEmphasised(), "notes found: Export MIDI is emphasised");

    // Selection stability across document changes
    {
        roll.setSelection ({ 6 });
        const auto before = doc.getNotes()[6];
        roll.nudgeSelection (1, 0.0);
        settle (*editor, *processor);
        const auto& sel = roll.getSelection();
        check (sel.size() == 1 && doc.getNotes()[(size_t) sel[0]].pitch == before.pitch + 1
                   && doc.getNotes()[(size_t) sel[0]].start == before.start,
               "selection follows a transposed note");

        // A re-detect gesture left open by the processor is committed as its own undo step first.
        doc.beginGesture();
        auto live = doc.getNotes();
        live[0].velocity = 0.2f;
        doc.setNotesLive (live);
        roll.nudgeSelection (0, 0.25);
        settle (*editor, *processor);
        check (! doc.isInGesture() && doc.getUndoName() == "Nudge", "nudge after an open re-detect gesture is its own step");
        doc.undo();
        check (doc.getUndoName() == "Detect notes", "the re-detect stays a separate undo step");
        doc.undo();
        doc.undo();
        settle (*editor, *processor);

        doc.setNotes (denseNotes (12, 6.0), "Detect notes");
        settle (*editor, *processor);
        check (roll.getSelection().empty(), "replaced notes clear the selection");
        doc.undo();
        settle (*editor, *processor);
    }

    // Drums
    fake.message = {};
    fake.playing = false;
    fake.playhead = 0.0;
    fake.audioLength = 8.6;
    setMode (InputMode::Drums);
    doc.setNotes (drumPattern(), hs::Mode::Drums, "Detect notes");
    settle (*editor, *processor);
    check (roll.getRowMap().isDrums() && roll.getRowMap().getNumRows() == 8, "drum document shows named lanes (+ extra pitch)");
    {
        // Moving a hit to another lane corrects its class and marks it as checked.
        int idx = -1;
        for (size_t i = 0; i < doc.getNotes().size(); ++i)
            if (doc.getNotes()[i].pitch == 38 && doc.getNotes()[i].confidence < 0.5f)
                idx = (int) i;
        roll.setSelection ({ idx });
        roll.nudgeSelection (1, 0.0);   // up one lane: Snare -> Kick
        settle (*editor, *processor);
        const auto& n = doc.getNotes()[(size_t) roll.getSelection().front()];
        check (n.pitch == 36 && n.confidence == 1.0f, "lane move changes the drum class and clears 'unsure'");
        doc.undo();
        settle (*editor, *processor);
        roll.clearSelection();
    }
    render (*editor, *processor, outDir, { "07_drums" });

    // Advanced panel per mode
    editor->setAdvancedOpen (true);
    render (*editor, *processor, outDir, { "08_advanced_drums" });
    setMode (InputMode::Voice);
    doc.setNotes (melody(), hs::Mode::Voice, "Detect notes");
    settle (*editor, *processor);
    roll.setSelection ({ 2, 3 });
    render (*editor, *processor, outDir, { "09_advanced_voice" });
    setMode (InputMode::Import);
    roll.clearSelection();
    render (*editor, *processor, outDir, { "10_advanced_import" });
    setMode (InputMode::Voice);

    // Sizes and scaling
    render (*editor, *processor, outDir, { "11_min_size_advanced", 820, 540 });
    editor->setAdvancedOpen (false);
    render (*editor, *processor, outDir, { "12_min_size", 820, 540 });
    render (*editor, *processor, outDir, { "13_max_size", 1600, 1000 });
    render (*editor, *processor, outDir, { "14_scale_200", 980, 640, 2.0f });

    // Error status
    fake.message = { "That file could not be read. It may be damaged or in a format HumScribe does not support.", true, 7 };
    render (*editor, *processor, outDir, { "15_error_status" });
    fake.message = {};

    // Setup guide: all good (Standalone), then problems (plugin, no AI)
    fake.standaloneApp = true;
    fake.device = "Microphone (USB Audio Device)";
    fake.level = 0.3f;
    fake.signal = true;
    editor->setSetupGuideVisible (true);
    render (*editor, *processor, outDir, { "16_setup_guide" });
    fake.standaloneApp = false;
    fake.ai = { true, false, "The AI runtime (onnxruntime.dll) could not be loaded." };
    fake.signal = false;
    fake.level = 0.0f;
    render (*editor, *processor, outDir, { "17_setup_guide_problems" });
    editor->setSetupGuideVisible (false);
    editor->setSetupGuideVisible (true);   // restart: the input test is waiting for sound again
    render (*editor, *processor, outDir, { "17b_setup_guide_min_size", 820, 540 });
    editor->setSetupGuideVisible (false);
    editor->setSize (980, 640);
    fake.ai = { true, true, {} };

    // 2,000 notes over 10 minutes + paint timing
    doc.setNotes (denseNotes (2000, 600.0), hs::Mode::Instrument, "Detect notes");
    fake.audioLength = 600.0;
    settle (*editor, *processor);
    roll.zoomToFit();
    render (*editor, *processor, outDir, { "18_dense_2000_fit" });
    roll.setView (120.0, 60.0, 12.0f, roll.getRowAxis().scrollY * 12.0f / roll.getRowAxis().rowHeight);
    render (*editor, *processor, outDir, { "19_dense_2000_zoomed" });

    auto timePaint = [&] (const char* label)
    {
        const int runs = 40;
        juce::Image img (juce::Image::ARGB, editor->getWidth(), editor->getHeight(), true);
        double total = 0.0;
        for (int i = 0; i < runs + 3; ++i)
        {
            juce::Graphics g (img);
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            editor->paintEntireComponent (g, true);
            const double t1 = juce::Time::getMillisecondCounterHiRes();
            if (i >= 3)
                total += t1 - t0;   // skip warm-up runs (font and glyph caches)
        }
        std::printf ("  paint (%s, 2000 notes, %dx%d): %.2f ms average over %d runs\n",
                     label, editor->getWidth(), editor->getHeight(), total / runs, runs);
        return total / runs;
    };
    std::printf ("Paint timing\n");
    roll.zoomToFit();
    const double fitMs = timePaint ("all 10 minutes visible");
    roll.setView (120.0, 60.0, 12.0f, roll.getRowAxis().scrollY * 12.0f / roll.getRowAxis().rowHeight);
    timePaint ("zoomed in");
   #if ! JUCE_DEBUG   // the budget is for optimised builds; Debug is ~6x slower
    check (fitMs < 50.0, "full-editor paint with 2,000 notes under 50 ms");
   #else
    juce::ignoreUnused (fitMs);
   #endif

    // Real processor end to end: import a synthetic WAV, analyse it with the AI engine.
    std::printf ("Real processor (synthetic piano WAV, Audio Import mode)\n");
    doc.clear();
    fake.active = false;
    processor->setPlayConfigDetails (2, 2, 44100.0, 512);
    processor->prepareToPlay (44100.0, 512);
    setMode (InputMode::Import);
    setParam (ParamID::importContent, 0.0f);   // Chords & melody (AI)
    const auto wav = outDir.getChildFile ("synthetic_piano.wav");
    check (writeSyntheticWav (wav), "write synthetic WAV");
    const auto loaded = processor->loadAudioFile (wav);
    check (loaded.wasOk(), "real processor loads the WAV");
    settle (*editor, *processor);
    render (*editor, *processor, outDir, { "20_real_loaded" });
    check (editor->getStepButton (1).isEmphasised(), "real: Analyze emphasised after import");

    if (processor->startAnalysis())
    {
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + 60000.0;
        while (processor->getSessionState() == SessionState::Analyzing
               && juce::Time::getMillisecondCounterHiRes() < deadline)
        {
            pump (10);
            editor->refreshNow();
        }
    }
    pump (50);
    settle (*editor, *processor);
    std::printf ("  state=%d notes=%d status=\"%s\"\n", (int) processor->getSessionState(), (int) doc.getNotes().size(),
                 processor->getStatusMessage().text.toRawUTF8());
    check (processor->getSessionState() == SessionState::HasNotes, "real analysis finished");
    render (*editor, *processor, outDir, { "21_real_analyzed" });
    if (! doc.isEmpty())
    {
        check (editor->getStepButton (2).isEmphasised(), "real: Export emphasised after analysis");
        const auto midi = processor->createTempMidiFile();
        check (midi.existsAsFile() && midi.getSize() > 20, "drag-out MIDI file is created");
    }
    // Layers: the real 17 s mix of a singer, drums and piano, separated (needs the separation model
    // and tools/python/separation_reference.py output under HS_QA_DATA).
    {
        juce::String qa = juce::SystemStats::getEnvironmentVariable ("HS_QA_DATA", {});
        if (qa.isEmpty())
            qa = juce::File (__FILE__).getParentDirectory().getParentDirectory().getParentDirectory().getChildFile ("qa_data").getFullPathName();
        const auto mix = juce::File (qa).getChildFile ("generated/separation/mix.wav");
        if (mix.existsAsFile() && juce::File (HS_TEST_SEPARATION_MODEL).existsAsFile())
        {
            std::printf ("Layers (real mix, separation)\n");
           #ifdef _WIN32
            _putenv_s ("HUMSCRIBE_SEPARATION_MODEL", HS_TEST_SEPARATION_MODEL);
           #endif
            setParam (ParamID::importContent, 3.0f);   // Full song: separate layers
            check (processor->loadAudioFile (mix).wasOk(), "layers: mix loads");
            settle (*editor, *processor);
            render (*editor, *processor, outDir, { "22_layers_loaded" });
            bool renderedProgress = false;
            if (processor->startAnalysis())
            {
                const auto deadline = juce::Time::getMillisecondCounterHiRes() + 240000.0;
                while (processor->isAnalyzing() && juce::Time::getMillisecondCounterHiRes() < deadline)
                {
                    pump (10);
                    editor->refreshNow();
                    if (! renderedProgress && processor->getAnalysisStageText() == "Separating layers"
                        && processor->getAnalysisProgress() > 0.2f)
                    {
                        render (*editor, *processor, outDir, { "23_layers_separating" });
                        renderedProgress = true;
                    }
                }
            }
            pump (50);
            settle (*editor, *processor);
            check (processor->getNumLayers() == 6, "layers: six layers");
            render (*editor, *processor, outDir, { "24_layers_vocals" });
            auto& bar = editor->getLayersBar();
            check (bar.isVisible() && bar.getHeight() > 20, "layers: bar visible");
            bool inside = true;
            for (int i = 0; i < processor->getNumLayers(); ++i)
                inside = inside && bar.getLocalBounds().contains (bar.getChipBounds (i));
            check (inside, "layers: every chip inside the bar at 980 px");
            processor->setActiveLayer (1);   // Drums
            settle (*editor, *processor);
            render (*editor, *processor, outDir, { "25_layers_drums" });
            editor->setAdvancedOpen (true);
            render (*editor, *processor, outDir, { "26_layers_min_size_advanced", 820, 540 });
            inside = true;
            for (int i = 0; i < processor->getNumLayers(); ++i)
                inside = inside && bar.getLocalBounds().contains (bar.getChipBounds (i));
            check (inside, "layers: every chip inside the bar at the smallest size with Advanced open");
            editor->setAdvancedOpen (false);

            // All tracks: the original and every layer, one lane each.
            check (bar.getLocalBounds().contains (bar.getChipBounds (-1)), "layers: an All tracks chip");
            processor->showAllLayers();
            settle (*editor, *processor);
            render (*editor, *processor, outDir, { "27_layers_all_tracks" });
            auto& tracks = editor->getTracksView();
            check (tracks.isVisible() && ! editor->getPianoRoll().isVisible(), "all tracks: lanes replace the piano roll");
            bool lanesInside = true;
            for (int i = 0; i < processor->getNumLayers(); ++i)
                lanesInside = lanesInside && tracks.getLocalBounds().contains (tracks.getLaneBounds (i))
                              && ! tracks.getLaneBounds (i).isEmpty()
                              && tracks.getLocalBounds().contains (tracks.getAudioButtonBounds (i));
            check (lanesInside, "all tracks: six lanes with their buttons inside the view");
            // Turn the vocals' audio on with a click on its speaker.
            const auto speaker = tracks.getAudioButtonBounds (0).getCentre();
            tracks.mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), speaker.toFloat(),
                                                juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f,
                                                juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                                                juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY,
                                                &tracks, &tracks, juce::Time::getCurrentTime(), speaker.toFloat(),
                                                juce::Time::getCurrentTime(), 1, false));
            check (processor->getLayerPlayback (0).audio, "all tracks: speaker click turns a layer's audio on");
            render (*editor, *processor, outDir, { "28_layers_all_tracks_min_size", 820, 540 });
            processor->setActiveLayer (0);
            settle (*editor, *processor);
            check (! tracks.isVisible() && editor->getPianoRoll().isVisible(), "all tracks: choosing a layer opens it");

            processor->clearSession();
            settle (*editor, *processor);
            check (! editor->getLayersBar().isVisible(), "layers: bar hidden after a new session");
        }
        else
        {
            std::printf ("Layers: SKIPPED (no separation model or test mix)\n");
        }
    }

    processor->releaseResources();

    editor.reset();
    processor.reset();
    pump (20);

   #if JUCE_DEBUG && JUCE_WINDOWS
    std::printf ("Debug build: %d JUCE assertion / leak messages during the run\n", debugAssertions.load());
    check (debugAssertions.load() == 0, "no JUCE assertions in a Debug build");
   #endif

    std::printf ("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

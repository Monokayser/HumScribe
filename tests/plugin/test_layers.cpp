// "Full song: separate layers" end to end through the processor, on a real 17 s mix of a singer, a drum
// kit and a piano (tools/python/separation_reference.py builds it under HS_QA_DATA). Skips when the
// mix or the separation model is missing.
#include "PluginTestUtils.h"
#include "TestSignals.h"

#include "hs/MidiFile.h"

#include <cstdlib>
#include <fstream>
#include <set>

namespace
{
juce::File qaFile (const char* relative)
{
    juce::String root = juce::SystemStats::getEnvironmentVariable ("HS_QA_DATA", {});
    if (root.isEmpty())
        root = juce::File (__FILE__).getParentDirectory().getParentDirectory().getParentDirectory().getChildFile ("qa_data").getFullPathName();
    return juce::File (root).getChildFile (relative);
}

struct ModelEnv
{
    explicit ModelEnv (const char* path) { set (path); }
    ~ModelEnv() { set (""); }
    static void set (const char* path)
    {
       #ifdef _WIN32
        _putenv_s ("HUMSCRIBE_SEPARATION_MODEL", path);
       #else
        setenv ("HUMSCRIBE_SEPARATION_MODEL", path, 1);
       #endif
    }
};

int findLayer (humscribe::HumScribeProcessor& p, const char* name)
{
    for (int i = 0; i < p.getNumLayers(); ++i)
        if (p.getLayer (i).name == name)
            return i;
    return -1;
}

hs::ParsedMidi parse (const juce::File& f)
{
    juce::MemoryBlock data;
    f.loadFileAsData (data);
    hs::ParsedMidi parsed;
    hs::parseMidiFile (static_cast<const uint8_t*> (data.getData()), data.getSize(), parsed);
    return parsed;
}

/** CSD note labels (start, f0, duration), shifted by `offset` seconds and cut to [0, length). */
std::vector<hs_test::RefNote> csdReference (const juce::File& lab, double offset, double length)
{
    std::vector<hs_test::RefNote> notes;
    std::ifstream f (lab.getFullPathName().toStdString());
    double start, f0, dur;
    while (f >> start >> f0 >> dur)
    {
        if (f0 <= 0.0)
            continue;
        hs_test::RefNote n;
        n.start = start - offset;
        n.end = n.start + dur;
        n.pitch = (int) std::lround (69.0 + 12.0 * std::log2 (f0 / 440.0));
        if (n.start >= 0.0 && n.end <= length)
            notes.push_back (n);
    }
    return notes;
}
} // namespace

HS_TEST (layers_full_song_end_to_end)
{
    const auto mix = qaFile ("generated/separation/mix.wav");
    if (! mix.existsAsFile() || ! juce::File (HS_TEST_SEPARATION_MODEL).existsAsFile())
    {
        std::printf ("    SKIPPED (needs %s and the separation model)\n", mix.getFullPathName().toRawUTF8());
        return;
    }
    ModelEnv env (HS_TEST_SEPARATION_MODEL);

    pt::Rig rig;
    auto& p = *rig.p;
    p.setInputMode (humscribe::InputMode::Import);
    HS_CHECK (p.isLayerSeparationSelected());   // the default for Audio Import
    HS_CHECK (p.isSeparationAvailable());
    HS_REQUIRE (p.loadAudioFile (mix).wasOk());

    HS_REQUIRE (p.startAnalysis());
    bool sawSeparating = false, sawFinding = false;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    pt::pumpUntil ([&]
    {
        const auto stage = p.getAnalysisStageText();
        sawSeparating = sawSeparating || stage == "Separating layers";
        sawFinding = sawFinding || stage.startsWith ("Finding notes");
        return ! p.isAnalyzing();
    }, 240000);
    const double seconds = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
    std::printf ("    separate + analyse 17 s: %.1f s; status \"%s\"\n", seconds, p.getStatusMessage().text.toRawUTF8());
    HS_METRIC ("layers_17s_seconds", seconds);
    HS_CHECK (sawSeparating && sawFinding);
    HS_REQUIRE (p.getSessionState() == humscribe::SessionState::HasNotes);

    // Six layers in display order, the original song last.
    HS_REQUIRE (p.getNumLayers() == 6);
    const char* order[] = { "Vocals", "Drums", "Bass", "Piano", "Other", "Original" };
    for (int i = 0; i < 6; ++i)
    {
        const auto l = p.getLayer (i);
        std::printf ("    %-8s %4d notes%s%s\n", l.name.toRawUTF8(), l.noteCount, l.silent ? " (silent)" : "",
                     l.hasAudio ? "" : " (no audio)");
        HS_CHECK (l.name == order[i]);
        HS_CHECK (l.hasAudio);
    }
    const int vocals = findLayer (p, "Vocals"), drums = findLayer (p, "Drums"), piano = findLayer (p, "Piano");
    HS_CHECK (p.getActiveLayer() == vocals);                       // a melody was found, so it is shown first
    HS_CHECK (p.getLayer (vocals).noteCount >= 8);
    HS_CHECK (p.getLayer (drums).noteCount >= 20 && p.getLayer (drums).mode == hs::Mode::Drums);
    HS_CHECK (p.getLayer (piano).noteCount >= 10 && p.getLayer (piano).mode == hs::Mode::Instrument);
    HS_CHECK (p.getDocument().getKind() == hs::Mode::Voice);
    HS_CHECK (std::abs (p.getAudioLengthSeconds() - 17.0) < 0.1);

    // Melody accuracy: the vocal layer against the singer's annotations, versus Voice mode on the mix.
    const auto reference = csdReference (qaFile ("csd/ChoralSingingDataset/CSD_ND_soprano_notes.lab"), 4.0, 17.0);
    const double layered = hs_test::matchNotes (reference, p.getDocument().getNotes(), 0.05, 0).f1();

    // Switch to the drums: their notes and their audio.
    p.setActiveLayer (drums);
    HS_CHECK (p.getActiveLayer() == drums);
    HS_CHECK (p.getDocument().getKind() == hs::Mode::Drums);
    HS_CHECK ((int) p.getDocument().getNotes().size() == p.getLayer (drums).noteCount);

    // Edits stay with their layer, and undo works per layer.
    auto edited = p.getDocument().getNotes();
    edited.erase (edited.begin());
    p.getDocument().setNotes (edited, "Delete");
    const int drumsAfterEdit = (int) edited.size();
    p.setActiveLayer (vocals);
    p.setActiveLayer (drums);
    HS_CHECK ((int) p.getDocument().getNotes().size() == drumsAfterEdit);
    HS_CHECK (p.getDocument().undo());
    HS_CHECK ((int) p.getDocument().getNotes().size() == drumsAfterEdit + 1);

    // Export: one track per layer with notes, drums on channel 10.
    const auto out = pt::outputDir().getChildFile ("layers_export.mid");
    out.deleteFile();
    HS_REQUIRE (p.exportMidi (out).wasOk());
    const auto parsed = parse (out);
    std::printf ("    export: format %d, tracks", parsed.format);
    for (const auto& n : parsed.trackNames)
        std::printf (" [%s]", n.c_str());
    std::printf (", %zu notes\n", parsed.notes.size());
    HS_CHECK (parsed.format == 1);
    HS_CHECK (std::find (parsed.trackNames.begin(), parsed.trackNames.end(), "Vocals") != parsed.trackNames.end());
    HS_CHECK (std::find (parsed.trackNames.begin(), parsed.trackNames.end(), "Drums") != parsed.trackNames.end());
    int onTen = 0;
    for (int c : parsed.noteChannels)
        onTen += c == 9 ? 1 : 0;
    HS_CHECK (onTen == p.getLayer (drums).noteCount);

    // One layer's MIDI (drag a chip): only that layer.
    const auto vocalFile = p.createTempMidiFileForLayer (vocals);
    HS_REQUIRE (vocalFile.existsAsFile());
    HS_CHECK ((int) parse (vocalFile).notes.size() == p.getLayer (vocals).noteCount);
    HS_CHECK (p.getLayerAudioFile (vocals).existsAsFile());

    // The project keeps every layer's notes (not the audio).
    juce::MemoryBlock state;
    p.getStateInformation (state);
    pt::Rig other;
    other.p->setStateInformation (state.getData(), (int) state.getSize());
    pt::pump (100);
    HS_REQUIRE (other.p->getNumLayers() == 6);
    HS_CHECK (other.p->getActiveLayer() == drums);
    for (int i = 0; i < 6; ++i)
    {
        HS_CHECK (other.p->getLayer (i).noteCount == p.getLayer (i).noteCount);
        HS_CHECK (! other.p->getLayer (i).hasAudio);
    }
    other.p->setActiveLayer (vocals);
    HS_CHECK ((int) other.p->getDocument().getNotes().size() == p.getLayer (vocals).noteCount);

    // A new session removes the layers and their files.
    const auto folder = p.getLayerAudioFile (vocals).getParentDirectory();
    p.clearSession();
    HS_CHECK (p.getNumLayers() == 0 && p.getActiveLayer() == -1);
    HS_CHECK (! folder.exists());

    // The same mix through Voice mode as one layer, for comparison.
    p.setInputMode (humscribe::InputMode::Voice);
    HS_REQUIRE (p.loadAudioFile (mix).wasOk());
    HS_REQUIRE (p.startAnalysis());
    pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 120000);
    const double whole = hs_test::matchNotes (reference, p.getDocument().getNotes(), 0.05, 0).f1();
    std::printf ("    melody F1 against the singer's notes: vocal layer %.3f, Voice mode on the whole mix %.3f (%zu reference notes)\n",
                 layered, whole, reference.size());
    HS_METRIC ("layers_vocal_f1", layered);
    HS_METRIC ("layers_mix_voice_f1", whole);
    HS_CHECK (layered > whole + 0.1);
}

HS_TEST (layers_without_the_model_fall_back_to_one_layer)
{
    ModelEnv env ("none");   // ignore any installed model
    pt::Rig rig;
    auto& p = *rig.p;
    if (p.isSeparationAvailable())
    {
        std::printf ("    SKIPPED (a separation model is installed next to the AI runtime)\n");
        return;
    }
    p.checkAiAsync();
    HS_CHECK (pt::pumpUntil ([&] { return p.getAiStatus().checked; }, 30000));
    if (! p.getAiStatus().available)
    {
        std::printf ("    SKIPPED (AI runtime unavailable)\n");
        return;
    }
    p.setInputMode (humscribe::InputMode::Import);
    const auto file = pt::outputDir().getChildFile ("layers_fallback.wav");
    HS_REQUIRE (pt::writeWav (file, { hs_test::synthHum ({ { 0.2, 0.8, 60 }, { 0.9, 1.5, 64 }, { 1.6, 2.4, 67 } }, 44100.0, 2.8) }, 44100.0, 32));
    HS_REQUIRE (p.loadAudioFile (file).wasOk());
    HS_REQUIRE (p.startAnalysis());
    pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 60000);
    std::printf ("    status: %s\n", p.getStatusMessage().text.toRawUTF8());
    HS_CHECK (p.getSessionState() == humscribe::SessionState::HasNotes);
    HS_CHECK (p.getNumLayers() == 0);
    HS_CHECK (p.getStatusMessage().text.contains ("not installed"));
}

#ifdef _WIN32
 #include <windows.h>
 #include <psapi.h>
#endif

HS_TEST (layers_long_song_speed_and_memory_optin)
{
    // Opt-in: HS_LAYERS_LONG_FILE=<song>. Separate + analyse a song-length file and report time and memory.
    const auto path = juce::SystemStats::getEnvironmentVariable ("HS_LAYERS_LONG_FILE", {});
    if (path.isEmpty() || ! juce::File (path).existsAsFile() || ! juce::File (HS_TEST_SEPARATION_MODEL).existsAsFile())
    {
        std::printf ("    SKIPPED (set HS_LAYERS_LONG_FILE)\n");
        return;
    }
    ModelEnv env (HS_TEST_SEPARATION_MODEL);
    pt::Rig rig;
    auto& p = *rig.p;
    p.setInputMode (humscribe::InputMode::Import);
    HS_REQUIRE (p.loadAudioFile (juce::File (path)).wasOk());
    const double length = p.getAudioLengthSeconds();
   #ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX before {};
    K32GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &before, sizeof (before));
   #endif
    double separated = 0.0;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    HS_REQUIRE (p.startAnalysis());
    pt::pumpUntil ([&]
    {
        if (separated == 0.0 && p.getAnalysisStageText().startsWith ("Finding"))
            separated = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        return ! p.isAnalyzing();
    }, 900000);
    const double total = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
    HS_CHECK (p.getNumLayers() == 6);
   #ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX after {};
    K32GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &after, sizeof (after));
    std::printf ("    %.0f s song: separation %.1f s, separation + notes %.1f s (%.2fx real time); peak working set %.0f MB "
                 "(before %.0f MB), private after %.0f MB\n", length, separated, total, total / length,
                 after.PeakWorkingSetSize / 1048576.0, before.PeakWorkingSetSize / 1048576.0, after.PrivateUsage / 1048576.0);
   #endif
    std::int64_t onDisk = 0;
    for (int i = 0; i < p.getNumLayers(); ++i)
        onDisk += p.getLayerAudioFile (i).getSize();
    std::printf ("    separated audio on disk: %.0f MB\n", (double) onDisk / 1048576.0);
}

HS_TEST (layers_cannot_switch_while_analysing)
{
    const auto mix = qaFile ("generated/separation/mix.wav");
    if (! mix.existsAsFile() || ! juce::File (HS_TEST_SEPARATION_MODEL).existsAsFile())
    {
        std::printf ("    SKIPPED (needs the test mix and the separation model)\n");
        return;
    }
    ModelEnv env (HS_TEST_SEPARATION_MODEL);
    pt::Rig rig;
    auto& p = *rig.p;
    p.setInputMode (humscribe::InputMode::Import);
    HS_REQUIRE (p.loadAudioFile (mix).wasOk());
    HS_REQUIRE (p.startAnalysis());
    pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 240000);
    HS_REQUIRE (p.getNumLayers() == 6);
    const int shown = p.getActiveLayer();

    // Re-analyse only the shown layer as a single melody, and try to switch while it runs.
    pt::setParam (p, humscribe::ParamID::importContent, 1.0f);   // Single melody
    HS_REQUIRE (p.startAnalysis());
    p.setActiveLayer (shown == 0 ? 1 : 0);
    HS_CHECK (p.getActiveLayer() == shown);
    pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 120000);
    HS_CHECK (p.getActiveLayer() == shown);
    HS_CHECK (p.getNumLayers() == 6);   // the other layers are kept
    HS_CHECK (p.getDocument().getKind() == hs::Mode::Voice);
    p.setActiveLayer (shown == 0 ? 1 : 0);
    HS_CHECK (p.getActiveLayer() == (shown == 0 ? 1 : 0));
}

HS_TEST (layers_all_tracks_plays_every_layer_together)
{
    const auto mix = qaFile ("generated/separation/mix.wav");
    if (! mix.existsAsFile() || ! juce::File (HS_TEST_SEPARATION_MODEL).existsAsFile())
    {
        std::printf ("    SKIPPED (needs the test mix and the separation model)\n");
        return;
    }
    ModelEnv env (HS_TEST_SEPARATION_MODEL);
    pt::Rig rig (44100.0);
    auto& p = *rig.p;
    p.setInputMode (humscribe::InputMode::Import);
    HS_REQUIRE (p.loadAudioFile (mix).wasOk());
    HS_REQUIRE (p.startAnalysis());
    pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 240000);
    HS_REQUIRE (p.getNumLayers() == 6);
    const int drums = findLayer (p, "Drums"), vocals = findLayer (p, "Vocals"), original = findLayer (p, "Original");

    p.showAllLayers();
    pt::pump (50);
    HS_CHECK (p.isShowingAllLayers());
    HS_CHECK (std::abs (p.getAudioLengthSeconds() - 17.0) < 0.1);
    HS_CHECK (p.getLayerPlayback (original).audio && ! p.getLayerPlayback (vocals).audio);
    HS_CHECK (p.getLayerPlayback (vocals).notes && p.getLayerPlayback (drums).notes);

    // Waveform overviews for every layer.
    std::vector<float> mins, maxs;
    p.getLayerWaveformPeaks (drums, 0.0, 17.0, 200, mins, maxs);
    HS_CHECK (*std::max_element (maxs.begin(), maxs.end()) > 0.01f);
    p.getLayerWaveformPeaks (original, 0.0, 17.0, 200, mins, maxs);
    HS_CHECK (*std::max_element (maxs.begin(), maxs.end()) > 0.01f);

    // Play 6 s: the notes of several layers come out together (drums on channel 10, pitched layers on others).
    p.setPlayheadSeconds (0.0);
    p.startPlayback();
    std::vector<float> out;
    rig.midi.clear();
    rig.runFixed ((int) (6.0 * 44100.0), 512, nullptr, &out);
    p.stopPlayback();
    std::set<int> channels;
    for (const auto& ev : rig.midi)
        if (ev.on)
            channels.insert (ev.channel);
    std::printf ("    note-on channels while playing all tracks:");
    for (int c : channels)
        std::printf (" %d", c);
    std::printf ("\n");
    HS_CHECK (channels.count (10) == 1 && channels.size() >= 2);
    float peak = 0.0f;
    for (float v : out) peak = std::max (peak, std::abs (v));
    HS_CHECK (peak > 0.01f);   // the original song is heard

    // Mute the drums' notes: no more channel 10.
    p.setLayerPlayback (drums, { false, false });
    p.setPlayheadSeconds (0.0);
    p.startPlayback();
    rig.midi.clear();
    rig.runFixed ((int) (6.0 * 44100.0), 512);
    p.stopPlayback();
    bool drumNote = false;
    for (const auto& ev : rig.midi)
        drumNote = drumNote || (ev.on && ev.channel == 10);
    HS_CHECK (! drumNote);

    // Choosing a layer leaves the view; its audio and notes come back.
    p.setActiveLayer (vocals);
    HS_CHECK (! p.isShowingAllLayers() && p.getActiveLayer() == vocals);
    HS_CHECK (p.getDocument().getKind() == hs::Mode::Voice);
}

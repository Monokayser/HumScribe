// Independent QA: end-to-end workflow through the processor and defect reproductions.
//
//   qa_workflow_import_analyse_redetect_quantize_scale_export   full user path, checked at each step
//   qa_playback_dense_notes_never_leave_stuck_notes             event-buffer overflow (defect QA-005)
//   qa_state_hostile_huge_times_are_clamped                     restored note times (defect QA-006)
//   qa_destroy_during_long_instrument_analysis_is_prompt         host UI freeze on close (defect QA-002)
//   qa_repeated_analyse_cycles_do_not_grow_memory               leak check
//   qa_oversized_host_blocks_capture_and_playback                FL Studio style variable block sizes
#include "PluginTestUtils.h"

#include <windows.h>
#include <psapi.h>

using humscribe::SessionState;
namespace ParamID = humscribe::ParamID;

namespace
{
juce::File qaDir()
{
    auto d = pt::outputDir().getChildFile ("qa_workflow");
    d.createDirectory();
    return d;
}

juce::File writeMono (const char* name, const std::vector<float>& samples, double sr)
{
    const auto f = qaDir().getChildFile (name);
    if (! f.existsAsFile() || f.getSize() < (juce::int64) samples.size())
        pt::writeWav (f, { samples }, sr, 16);
    return f;
}

double privateMB()
{
    PROCESS_MEMORY_COUNTERS_EX pmc {};
    K32GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &pmc, sizeof (pmc));
    return (double) pmc.PrivateUsage / (1024.0 * 1024.0);
}

bool analyseNow (humscribe::HumScribeProcessor& p, int timeoutMs = 120000)
{
    if (! p.startAnalysis())
        return false;
    return pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, timeoutMs) && p.getSessionState() == SessionState::HasNotes;
}

/** Waits for the coalesced re-detect (30 ms timer) and the live-gesture commit (350 ms quiet). */
void settle() { pt::pump (500); }

const std::vector<hs_test::RefNote> kMelody = {
    { 0.30, 0.80, 57 }, { 0.95, 1.40, 60 }, { 1.55, 2.10, 62 }, { 2.25, 2.70, 64 },
    { 2.85, 3.50, 67 }, { 3.65, 4.10, 64 }, { 4.25, 4.80, 62 }, { 4.95, 5.70, 61 },   // last note off-scale (C#)
};
} // namespace

HS_TEST (qa_workflow_import_analyse_redetect_quantize_scale_export)
{
    pt::Rig rig (44100.0, 441, 2);   // odd block size on purpose
    auto& p = *rig.p;
    p.setInputMode (humscribe::InputMode::Voice);

    const auto file = writeMono ("melody.wav", hs_test::synthHum (kMelody, 44100.0, 6.0), 44100.0);
    HS_REQUIRE (p.loadAudioFile (file).wasOk());
    HS_REQUIRE (analyseNow (p));
    const auto first = p.getDocument().getNotes();
    std::printf ("    analysed: %zu notes, F1 %.3f\n", first.size(), hs_test::matchNotes (kMelody, first).f1());
    HS_CHECK (hs_test::matchNotes (kMelody, first).f1() >= 0.8);

    // Knob changes re-detect from the stored analysis: lowest sensitivity must not add notes,
    // and returning to the default must restore exactly the first result.
    pt::setParam (p, ParamID::sensitivity, 0.0f);
    settle();
    const auto low = p.getDocument().getNotes();
    pt::setParam (p, ParamID::sensitivity, 1.0f);
    settle();
    const auto high = p.getDocument().getNotes();
    pt::setParam (p, ParamID::sensitivity, 0.5f);
    settle();
    std::printf ("    sensitivity 0 / 0.5 / 1: %zu / %zu / %zu notes\n", low.size(), first.size(), high.size());
    HS_CHECK (low.size() <= high.size());
    HS_CHECK (p.getDocument().getNotes().size() == first.size());

    // Scale snap: C major, every pitch must be in the scale; the C# becomes C or D.
    pt::setParam (p, ParamID::scaleKey, 0.0f);
    pt::setParam (p, ParamID::scaleType, (float) (int) hs::Scale::Major);
    settle();
    for (const auto& n : p.getDocument().getNotes())
    {
        const int pc = n.pitch % 12;
        HS_CHECK_MSG (pc == 0 || pc == 2 || pc == 4 || pc == 5 || pc == 7 || pc == 9 || pc == 11,
                      "pitch " + std::to_string (n.pitch) + " not in C major after scale snap");
    }

    // Quantize 1/8 at a manual 120 BPM: starts on 0.25 s steps.
    pt::setParam (p, ParamID::tempoMode, 1.0f);
    pt::setParam (p, ParamID::tempo, 120.0f);
    pt::setParam (p, ParamID::quantize, 2.0f);   // 1/8
    settle();
    for (const auto& n : p.getDocument().getNotes())
    {
        const double steps = n.start / 0.25;
        HS_CHECK_MSG (std::abs (steps - std::round (steps)) < 1e-6, "start " + std::to_string (n.start) + " not on the 1/8 grid");
    }

    // Undo walks back through the re-detect steps without crashing; redo returns.
    int undos = 0;
    while (p.getDocument().canUndo() && undos < 50) { p.getDocument().undo(); ++undos; }
    std::printf ("    undo steps available after the knob session: %d\n", undos);
    HS_CHECK (undos >= 1);
    while (p.getDocument().redo()) {}

    // Export and parse back: same notes (to MIDI tick resolution), tempo 120, channel 1.
    const auto mid = qaDir().getChildFile ("workflow.mid");
    HS_REQUIRE (p.exportMidi (mid).wasOk());
    juce::MemoryBlock mb;
    HS_REQUIRE (mid.loadFileAsData (mb));
    hs::ParsedMidi parsed;
    HS_REQUIRE (hs::parseMidiFile ((const uint8_t*) mb.getData(), mb.getSize(), parsed));
    const auto& doc = p.getDocument().getNotes();
    HS_CHECK (parsed.notes.size() == doc.size());
    HS_CHECK_NEAR (parsed.bpm, 120.0, 1e-3);
    HS_CHECK (parsed.channel == 0);
    for (size_t i = 0; i < std::min (parsed.notes.size(), doc.size()); ++i)
    {
        HS_CHECK (parsed.notes[i].pitch == doc[i].pitch);
        HS_CHECK_NEAR (parsed.notes[i].start, doc[i].start, 1.0 / 960.0);
        HS_CHECK_NEAR (parsed.notes[i].end, doc[i].end, 1.0 / 960.0);
    }

    // The drag-and-drop temp file is a valid copy too.
    const auto temp = p.createTempMidiFile();
    HS_CHECK (temp.existsAsFile() && temp.getSize() == mid.getSize());
}

HS_TEST (qa_playback_dense_notes_never_leave_stuck_notes)
{
    // More than NoteEventBuffer::kCapacity (1024) events in one processing chunk: the player
    // drops a note-off when the buffer is full but still forgets the note (NotePlayer::process,
    // endsDue / retrigger path), so the host keeps that key held. Large blocks (FL Studio can send
    // up to its buffer size, and offline renders use large blocks) make this reachable.
    pt::Rig rig (48000.0, 8192, 2);
    auto& p = *rig.p;

    std::vector<hs::Note> notes;
    for (int i = 0; i < 1500; ++i)
    {
        hs::Note n;
        n.start = 0.01 + i * 0.0001;   // a 0.1 ms roll of re-struck keys
        n.end = n.start + 0.006;
        n.pitch = 60 + (i % 4);
        n.velocity = 0.8f;
        notes.push_back (n);
    }
    p.getDocument().setNotes (notes, hs::Mode::Instrument, "dense");
    pt::pump (50);

    p.startPlayback();
    rig.runFixed (48000, 8192);
    p.stopPlayback();
    rig.runFixed (8192, 8192);
    pt::pump (50);

    const int stuck = pt::countStuckNotes (rig.midi);
    std::printf ("    MIDI events emitted: %zu, keys left held: %d\n", rig.midi.size(), stuck);
    HS_CHECK_MSG (stuck == 0, std::to_string (stuck) + " note(s) left sounding on the MIDI output");
}

HS_TEST (qa_state_hostile_huge_times_are_clamped)
{
    // NoteDocument::sanitise accepts any finite start time. A project/preset with start = 1e12 s
    // makes the timeline 31 700 years long, overflows the int64 sample positions in NotePlayer
    // (llround of 4.8e16..) and the 32-bit MIDI tick counter in buildMidiFile.
    pt::Rig rig;
    auto& p = *rig.p;

    juce::ValueTree root ("HumScribeState");
    root.setProperty ("version", 1, nullptr);
    juce::ValueTree notes ("NOTES");
    notes.setProperty ("kind", 0, nullptr);
    notes.setProperty ("data", "0.5 1.0 60 0.8 1;1e12 1.0000000001e12 62 0.8 1;", nullptr);
    root.appendChild (notes, nullptr);
    juce::MemoryBlock mb;
    p.copyXmlToBinary (*root.createXml(), mb);
    p.setStateInformation (mb.getData(), (int) mb.getSize());
    pt::pump (100);

    std::printf ("    restored %zu notes, timeline %.3g s\n", p.getDocument().getNotes().size(), p.getTimelineLengthSeconds());
    HS_CHECK_MSG (p.getTimelineLengthSeconds() < 24.0 * 3600.0, "timeline length " + std::to_string (p.getTimelineLengthSeconds()) + " s");

    // Export must not silently wrap times: the 2nd note's tick does not fit in 32 bits.
    const auto mid = qaDir().getChildFile ("hostile.mid");
    const auto r = p.exportMidi (mid);
    if (r.wasOk())
    {
        juce::MemoryBlock data;
        mid.loadFileAsData (data);
        hs::ParsedMidi parsed;
        const bool ok = hs::parseMidiFile ((const uint8_t*) data.getData(), data.getSize(), parsed);
        HS_CHECK (ok);
        for (const auto& n : parsed.notes)
            std::printf ("    exported note pitch %d at %.6g s\n", n.pitch, n.start);
        bool wrapped = false;
        for (const auto& n : parsed.notes)
            if (n.pitch == 62 && n.start < 1.0e6)
                wrapped = true;
        HS_CHECK_MSG (! wrapped, "note at 1e12 s was exported at a wrapped (wrong) time");
    }

    // Playing must not hang or emit garbage.
    p.startPlayback();
    rig.runFixed (48000, 512);
    p.stopPlayback();
    rig.runFixed (1024, 512);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

HS_TEST (qa_destroy_during_long_instrument_analysis_is_prompt)
{
    // Closing the plugin (or the host project) during an Instrument analysis of a long file:
    // ~Impl -> AnalysisWorker::shutdown() waits for the engine to notice the cancel flag.
    // hs::resample (core/src/util) used by BasicPitchModel::analyze does not poll it, so the
    // message thread is blocked for seconds; past 20 s JUCE would kill the thread outright.
    const auto file = writeMono ("long_600s_48k.wav", [] {
        std::vector<float> x ((size_t) (600 * 48000));
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.3f * (float) std::sin (2.0 * 3.141592653589793 * 220.0 * (double) i / 48000.0) * ((i / 24000) % 2 ? 1.0f : 0.0f);
        return x;
    }(), 48000.0);

    double worstMs = 0.0;
    for (int delayMs : { 100, 1000 })
    {
        auto rig = std::make_unique<pt::Rig> (48000.0, 512, 2);
        auto& p = *rig->p;
        p.setInputMode (humscribe::InputMode::Instrument);
        HS_REQUIRE (p.loadAudioFile (file).wasOk());
        HS_REQUIRE (p.startAnalysis());
        pt::pump (delayMs);

        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        rig.reset();
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("    destroyed %d ms into the analysis of a 600 s / 48 kHz file: destructor took %.0f ms\n", delayMs, ms);
        worstMs = std::max (worstMs, ms);
    }
    HS_METRIC ("qa_destroy_mid_instrument_analysis_ms", worstMs);
    HS_CHECK_MSG (worstMs < 500.0, "closing the plugin blocked the message thread for " + std::to_string (worstMs) + " ms");
}

HS_TEST (qa_repeated_analyse_cycles_do_not_grow_memory)
{
    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;
    const auto file = writeMono ("cycle_30s.wav", hs_test::synthHum ([] {
        std::vector<hs_test::RefNote> v;
        for (int i = 0; i < 40; ++i) v.push_back ({ 0.2 + i * 0.7, 0.2 + i * 0.7 + 0.5, 55 + (i * 3) % 14 });
        return v; }(), 48000.0, 30.0), 48000.0);

    double after5 = 0.0;
    const int cycles = 40;
    const auto modes = { humscribe::InputMode::Voice, humscribe::InputMode::Drums, humscribe::InputMode::Instrument };
    for (int c = 0; c < cycles; ++c)
    {
        for (auto m : modes)
        {
            p.setInputMode (m);
            HS_REQUIRE (p.loadAudioFile (file).wasOk());
            HS_REQUIRE (analyseNow (p));
            pt::setParam (p, ParamID::sensitivity, (float) (c % 10) / 10.0f);
            settle();
        }
        if (c == 4)
            after5 = privateMB();
    }
    p.clearSession();
    pt::pump (100);
    const double after = privateMB();
    std::printf ("    private bytes after 5 cycles: %.1f MB, after %d cycles (x3 modes): %.1f MB\n", after5, cycles, after);
    HS_METRIC ("qa_private_mb_growth_35_cycles", after - after5);
    HS_CHECK_MSG (after - after5 < 30.0, "memory grew by " + std::to_string (after - after5) + " MB");
}

HS_TEST (qa_oversized_host_blocks_capture_and_playback)
{
    // FL Studio may deliver blocks larger than the size given to prepareToPlay and changes the
    // size between calls. Capture must stay sample-exact and playback must not stick notes.
    pt::Rig rig (44100.0, 256, 2);
    auto& p = *rig.p;
    juce::Random rnd (3);

    p.startRecording();
    juce::int64 fed = 0;
    rig.run (44100 * 3, [] (int, juce::int64 i) { return (float) ((i % 1000) - 500) / 1000.0f; },
             [&] { const int n = 1 + rnd.nextInt (20000); fed += n; return n; });
    p.stopRecording();
    pt::pump (50);
    HS_CHECK (p.getSessionState() == SessionState::HasAudio);
    HS_CHECK_NEAR (p.getAudioLengthSeconds(), 3.0, 1.0 / 44100.0);

    std::vector<float> mins, maxs;
    const int n = 44100 * 3;
    p.getWaveformPeaks (0.0, 3.0, n, mins, maxs);
    int mismatches = 0;
    for (int i = 0; i < n; ++i)
        if (std::abs (maxs[(size_t) i] - (float) ((i % 1000) - 500) / 1000.0f) > 1e-6f)
            ++mismatches;
    HS_CHECK_MSG (mismatches == 0, std::to_string (mismatches) + " captured samples differ from the input");

    p.getDocument().setNotes (pt::makeNotes (40, 0.07, 0.05, 48), hs::Mode::Instrument, "notes");
    pt::pump (50);
    p.startPlayback();
    rig.run (44100 * 4, nullptr, [&] { return 1 + rnd.nextInt (20000); });
    p.stopPlayback();
    rig.runFixed (2048, 512);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

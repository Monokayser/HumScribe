// Analysis: end-to-end per engine (skipped when the engine is a placeholder), start/cancel
// races, destroying the processor mid-analysis, instant re-detect as one undo step,
// AI status, and a stress test of random blocks while the message thread toggles everything.
#include "PluginTestUtils.h"

using humscribe::SessionState;
namespace ParamID = humscribe::ParamID;

namespace
{
    const std::vector<hs_test::RefNote> kPianoNotes = {
        { 0.20, 0.70, 60 }, { 0.80, 1.30, 64 }, { 1.40, 1.90, 67 }, { 2.00, 2.80, 72 },
        { 2.00, 2.80, 60 }, { 3.00, 3.50, 65 }, { 3.60, 4.10, 69 },
    };

    juce::File writeTestWav (const char* name, const std::vector<float>& mono, double sr)
    {
        const auto file = pt::outputDir().getChildFile (name);
        pt::writeWav (file, { mono }, sr, 32);
        return file;
    }

    juce::File pianoFile()
    {
        static const auto file = writeTestWav ("piano.wav", hs_test::synthPiano (kPianoNotes, 44100.0, 4.5), 44100.0);
        return file;
    }

    /** Loads the piano clip in Instrument mode and analyses it. False if the AI engine is unavailable. */
    bool analysePiano (humscribe::HumScribeProcessor& p)
    {
        p.setInputMode (humscribe::InputMode::Instrument);
        if (! p.loadAudioFile (pianoFile()).wasOk())
            return false;
        if (! p.startAnalysis())
            return false;
        pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 60000);
        return p.getSessionState() == SessionState::HasNotes;
    }
}

HS_TEST (analysis_end_to_end_instrument_with_real_ai_engine)
{
    pt::Rig rig;
    auto& p = *rig.p;

    p.checkAiAsync();
    HS_CHECK (pt::pumpUntil ([&] { return p.getAiStatus().checked; }, 30000));
    const auto ai = p.getAiStatus();
    std::printf ("    AI available: %s %s\n", ai.available ? "yes" : "no", ai.detail.toRawUTF8());

    p.setInputMode (humscribe::InputMode::Import);
    pt::setParam (p, ParamID::importContent, 0.0f);   // Polyphonic -> Instrument
    HS_CHECK (p.getEngineMode() == hs::Mode::Instrument);
    HS_REQUIRE (p.loadAudioFile (pianoFile()).wasOk());

    float lastProgress = 0.0f;
    bool monotonic = true;
    HS_REQUIRE (p.startAnalysis());
    HS_CHECK (p.isAnalyzing());
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    pt::pumpUntil ([&]
    {
        const float pr = p.getAnalysisProgress();
        monotonic = monotonic && pr + 1e-6f >= lastProgress;
        lastProgress = pr;
        return ! p.isAnalyzing();
    }, 60000);
    const double ms = juce::Time::getMillisecondCounterHiRes() - t0;

    if (! ai.available)
    {
        HS_CHECK (p.getSessionState() == SessionState::HasAudio);
        HS_CHECK (p.getStatusMessage().isError);
        std::printf ("    SKIPPED (placeholder engine): %s\n", p.getStatusMessage().text.toRawUTF8());
        return;
    }

    HS_CHECK (monotonic);
    HS_CHECK (p.getSessionState() == SessionState::HasNotes);
    HS_CHECK (p.hasAnalysis());
    HS_CHECK (p.getDocument().getKind() == hs::Mode::Instrument);
    const auto result = hs_test::matchNotes (kPianoNotes, p.getDocument().getNotes());
    HS_METRIC ("instrument_e2e_f1_synthetic_piano", result.f1());
    HS_METRIC ("instrument_e2e_analysis_ms_4_5s_clip", ms);
    std::printf ("    %d notes, status: %s\n", (int) p.getDocument().getNotes().size(), p.getStatusMessage().text.toRawUTF8());
    HS_CHECK (result.f1() >= 0.7);
    HS_CHECK (p.getDocument().getUndoName() == "Detect notes");

    // Octave shift and scale snap apply on re-detection.
    pt::setParam (p, ParamID::octave, 1.0f);
    HS_CHECK (pt::pumpUntil ([&] { return ! p.getDocument().getNotes().empty() && p.getDocument().getNotes().front().pitch >= 72; }, 2000));
}

HS_TEST (analysis_end_to_end_voice_and_drums_or_skipped)
{
    pt::Rig rig;
    auto& p = *rig.p;

    const std::vector<hs_test::RefNote> hum = { { 0.3, 0.8, 60 }, { 1.0, 1.5, 62 }, { 1.7, 2.3, 64 }, { 2.5, 3.2, 67 } };
    const auto humFile = writeTestWav ("hum.wav", hs_test::synthHum (hum, 44100.0, 3.6), 44100.0);
    p.setInputMode (humscribe::InputMode::Voice);
    HS_REQUIRE (p.loadAudioFile (humFile).wasOk());
    HS_REQUIRE (p.startAnalysis());
    HS_CHECK (pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 60000));
    HS_CHECK (p.getSessionState() == SessionState::HasNotes);   // even with zero notes

    if (pt::voiceEngineIsPlaceholder())
    {
        HS_CHECK (p.getDocument().isEmpty());
        HS_CHECK (p.getStatusMessage().text.containsIgnoreCase ("Sensitivity"));   // says what to try
        std::printf ("    voice: SKIPPED (placeholder engine)\n");
    }
    else
    {
        const auto r = hs_test::matchNotes (hum, p.getDocument().getNotes());
        HS_METRIC ("voice_e2e_f1_synthetic_hum", r.f1());
        HS_CHECK (r.f1() >= 0.7);
    }

    const std::vector<hs_test::RefHit> hits = { { 0.2, hs_test::DrumKind::Kick }, { 0.7, hs_test::DrumKind::Snare },
                                                { 1.2, hs_test::DrumKind::Kick }, { 1.7, hs_test::DrumKind::Snare } };
    const auto drumFile = writeTestWav ("drums.wav", hs_test::synthDrums (hits, 44100.0, 2.2), 44100.0);
    p.setInputMode (humscribe::InputMode::Drums);
    HS_REQUIRE (p.loadAudioFile (drumFile).wasOk());
    HS_REQUIRE (p.startAnalysis());
    HS_CHECK (pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 60000));
    HS_CHECK (p.getSessionState() == SessionState::HasNotes);
    HS_CHECK (p.getDocument().getKind() == hs::Mode::Drums);

    if (pt::drumEngineIsPlaceholder())
    {
        std::printf ("    drums: SKIPPED (placeholder engine)\n");
    }
    else
    {
        const auto r = hs_test::matchNotes (hs_test::hitsToRefNotes (hits), p.getDocument().getNotes());
        HS_METRIC ("drums_e2e_f1_synthetic", r.f1());
        HS_CHECK (r.f1() >= 0.7);
    }
}

HS_TEST (analysis_start_cancel_races_and_session_changes)
{
    pt::Rig rig;
    auto& p = *rig.p;
    p.setInputMode (humscribe::InputMode::Instrument);
    HS_REQUIRE (p.loadAudioFile (pianoFile()).wasOk());

    // Rapid start / cancel.
    for (int i = 0; i < 50; ++i)
    {
        HS_CHECK (p.startAnalysis());
        if (i % 3 == 0) pt::pump (1);
        p.cancelAnalysis();
        HS_CHECK (! p.isAnalyzing());
        HS_CHECK (p.getSessionState() == SessionState::HasAudio);
    }
    pt::pump (200);   // late results of cancelled jobs must be ignored
    HS_CHECK (p.getSessionState() == SessionState::HasAudio);
    HS_CHECK (p.getDocument().isEmpty());

    // Restarting while running replaces the job.
    for (int i = 0; i < 10; ++i)
        HS_CHECK (p.startAnalysis());
    HS_CHECK (pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 60000));
    HS_CHECK (p.getSessionState() == SessionState::HasNotes || p.getSessionState() == SessionState::HasAudio);

    // Recording during analysis.
    HS_CHECK (p.startAnalysis());
    p.startRecording();
    HS_CHECK (p.isRecording());
    rig.runFixed (24000, 512, [] (int, juce::int64 i) { return 0.2f * (float) std::sin (0.05 * (double) i); });
    pt::pump (100);
    HS_CHECK (p.isRecording());           // a stale analysis result did not change the state
    p.stopRecording();
    HS_CHECK (p.getSessionState() == SessionState::HasAudio);
    HS_CHECK (p.getAudioSourceName() == "Recording");

    // Loading and clearing during analysis.
    HS_CHECK (p.startAnalysis());
    HS_REQUIRE (p.loadAudioFile (pianoFile()).wasOk());
    HS_CHECK (p.getSessionState() == SessionState::HasAudio);
    HS_CHECK (p.startAnalysis());
    p.clearSession();
    pt::pump (300);
    HS_CHECK (p.getSessionState() == SessionState::Empty);
    HS_CHECK (! p.hasAudio() && ! p.hasAnalysis() && p.getDocument().isEmpty());

    // Cancel when nothing runs: no-op.
    p.cancelAnalysis();
    HS_CHECK (p.getSessionState() == SessionState::Empty);
}

HS_TEST (analysis_destroying_processor_mid_analysis_is_safe)
{
    for (int i = 0; i < 5; ++i)
    {
        pt::Rig rig;
        rig.p->setInputMode (humscribe::InputMode::Instrument);
        HS_REQUIRE (rig.p->loadAudioFile (pianoFile()).wasOk());
        rig.p->checkAiAsync();
        HS_CHECK (rig.p->startAnalysis());
        juce::Thread::sleep (i * 15);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        rig.p.reset();   // destructor cancels and joins the worker
        HS_METRIC ("destroy_mid_analysis_ms", juce::Time::getMillisecondCounterHiRes() - t0);
    }
    pt::pump (50);   // pending async updates of destroyed processors must not fire
}

HS_TEST (redetect_is_coalesced_into_one_undo_step)
{
    pt::Rig rig;
    auto& p = *rig.p;

    if (! analysePiano (p))
    {
        std::printf ("    SKIPPED (placeholder engine): %s\n", p.getStatusMessage().text.toRawUTF8());
        return;
    }

    const auto detected = p.getDocument().getNotes();
    HS_REQUIRE (! detected.empty());
    HS_CHECK (p.getDocument().getUndoName() == "Detect notes");

    int documentChanges = 0;
    struct Counter : juce::ChangeListener
    {
        int& n;
        explicit Counter (int& c) : n (c) {}
        void changeListenerCallback (juce::ChangeBroadcaster*) override { ++n; }
    } counter (documentChanges);
    p.getDocument().addChangeListener (&counter);

    // A knob drag: gesture + 40 value changes over ~400 ms, then release.
    auto* gestureParam = p.apvts.getParameter (ParamID::octave);
    gestureParam->beginChangeGesture();
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    for (int i = 0; i < 40; ++i)
    {
        pt::setParam (p, ParamID::octave, (float) ((i / 10) % 3 + 1));   // 1, 2, 3, 1
        pt::setParam (p, ParamID::sensitivity, 0.3f + 0.01f * (float) i);
        pt::pump (10);
    }
    gestureParam->endChangeGesture();
    const double dragMs = juce::Time::getMillisecondCounterHiRes() - t0;
    pt::pump (800);
    p.getDocument().removeChangeListener (&counter);

    const auto after = p.getDocument().getNotes();
    bool changed = after.size() != detected.size();
    for (size_t i = 0; ! changed && i < after.size(); ++i)
        changed = after[i].pitch != detected[i].pitch;
    HS_CHECK (changed);   // octave +1 (and the new sensitivity) applied
    HS_CHECK (! p.getDocument().isInGesture());
    HS_CHECK (p.getDocument().getUndoName() == "Detect notes");
    HS_METRIC ("redetect_document_updates_during_drag", documentChanges);
    HS_METRIC ("redetect_drag_ms", dragMs);
    HS_CHECK (documentChanges <= (int) (dragMs / 30.0) + 3);   // coalesced to ~one per 30 ms

    // Exactly one undo step back to the analysis result, and one more to the empty document.
    HS_REQUIRE (p.getDocument().undo());
    const auto undone = p.getDocument().getNotes();
    HS_CHECK (undone.size() == detected.size());
    bool same = undone.size() == detected.size();
    for (size_t i = 0; same && i < undone.size(); ++i)
        same = undone[i].pitch == detected[i].pitch && undone[i].start == detected[i].start;
    HS_CHECK (same);
    HS_REQUIRE (p.getDocument().undo());
    HS_CHECK (p.getDocument().isEmpty());
    HS_CHECK (! p.getDocument().canUndo());

    // redetectNotes() directly is also one undo step.
    HS_CHECK (p.getDocument().redo() && p.getDocument().redo());
    p.getDocument().setNotes ({}, "Delete all");
    p.redetectNotes();
    HS_CHECK (! p.getDocument().isEmpty());
    HS_CHECK (p.getDocument().undo() && p.getDocument().isEmpty());
}

HS_TEST (stress_random_blocks_while_message_thread_toggles_everything)
{
    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;
    p.setInputMode (humscribe::InputMode::Instrument);
    HS_REQUIRE (p.loadAudioFile (pianoFile()).wasOk());

    std::atomic<bool> stop { false };
    std::atomic<int> blocks { 0 }, nonFinite { 0 };
    std::vector<pt::MidiEv> midi;

    std::thread audio ([&]
    {
        std::mt19937 rng (11);
        std::uniform_int_distribution<int> sizes (1, 8192);
        juce::AudioBuffer<float> buffer (2, 8192);
        juce::MidiBuffer midiBuffer;
        midiBuffer.ensureSize (16384);
        juce::int64 position = 0;
        while (! stop.load() || blocks.load() < 4000)
        {
            const int n = sizes (rng) > 7000 ? sizes (rng) : (sizes (rng) % 1024) + 1;
            juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), 2, n);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                    block.setSample (ch, i, 0.2f * (float) std::sin (0.031 * (double) (position + i)));
            midiBuffer.clear();
            p.processBlock (block, midiBuffer);
            for (const auto meta : midiBuffer)
            {
                const auto m = meta.getMessage();
                if (m.isNoteOnOrOff())
                    midi.push_back ({ position + meta.samplePosition, m.isNoteOn(), m.getChannel(), m.getNoteNumber(), 0 });
            }
            for (int i = 0; i < n; ++i)
                if (! std::isfinite (block.getSample (0, i)))
                    nonFinite.fetch_add (1);
            position += n;
            blocks.fetch_add (1);
            std::this_thread::yield();
        }
    });

    std::mt19937 rng (5);
    const auto notes = pt::makeNotes (30, 0.05, 0.3, 40);
    int operations = 0;
    while (blocks.load() < 4000 || operations < 2000)
    {
        switch (rng() % 12)
        {
            case 0:  p.startRecording(); break;
            case 1:  p.stopRecording(); break;
            case 2:  p.startPlayback(); break;
            case 3:  p.stopPlayback(); break;
            case 4:  p.startAnalysis(); break;
            case 5:  p.cancelAnalysis(); break;
            case 6:  p.getDocument().setNotes (notes, hs::Mode::Voice, "stress"); break;
            case 7:  p.setPlayheadSeconds ((double) (rng() % 4000) / 1000.0); break;
            case 8:  p.auditionNote (40 + (int) (rng() % 40), 0.7f); break;
            case 9:  pt::setParam (p, ParamID::sensitivity, (float) (rng() % 100) / 100.0f); break;
            case 10: if (rng() % 8 == 0) p.loadAudioFile (pianoFile()); break;
            default: { std::vector<float> a, b; p.getWaveformPeaks (0.0, 2.0, 100, a, b); break; }
        }
        ++operations;
        pt::pump (1);
    }

    p.stopRecording();
    p.cancelAnalysis();
    p.stopPlayback();
    stop.store (true);
    audio.join();

    // One more block on this thread (audio thread finished) flushes any note-offs.
    rig.midi = midi;
    rig.runFixed (1024, 512);
    HS_METRIC ("stress_blocks", blocks.load());
    HS_METRIC ("stress_message_thread_operations", operations);
    HS_CHECK (nonFinite.load() == 0);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
    pt::pump (100);
}

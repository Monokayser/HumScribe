// Playback: sample-accurate MIDI output, preview synth, stop/seek/end/release note-offs,
// edits during playback, monitor on/off, audition, processBlock cost.
#include "PluginTestUtils.h"

using humscribe::SessionState;
namespace ParamID = humscribe::ParamID;

namespace
{
    double rms (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        to = std::min (to, v.size());
        for (size_t i = from; i < to; ++i)
            sum += (double) v[i] * v[i];
        return to > from ? std::sqrt (sum / (double) (to - from)) : 0.0;
    }

    bool allFinite (const std::vector<float>& v)
    {
        for (float x : v)
            if (! std::isfinite (x))
                return false;
        return true;
    }
}

HS_TEST (playback_emits_sample_accurate_ordered_midi_and_synth_audio)
{
    for (const auto kind : { hs::Mode::Voice, hs::Mode::Drums })
    {
        pt::Rig rig (48000.0, 512, 2);
        auto& p = *rig.p;
        pt::setParam (p, ParamID::monitor, 0.0f);

        auto notes = pt::makeNotes (16, 0.137, 0.21, kind == hs::Mode::Drums ? 35 : 52);
        notes.push_back ({ 1.0, 1.0004, 70, 0.5f, 1.0f });            // shorter than one block
        notes.push_back ({ 2.5, 2.6, 60, 0.6f, 1.0f });
        notes.push_back ({ 2.6, 2.7, 60, 0.7f, 1.0f });                // same pitch, back to back
        p.getDocument().setNotes (notes, kind, "test");
        const auto& doc = p.getDocument().getNotes();
        HS_CHECK_NEAR (p.getTimelineLengthSeconds(), 2.7, 1e-9);

        std::mt19937 rng (3);
        std::uniform_int_distribution<int> sizes (1, 1500);
        std::vector<float> out;
        p.startPlayback();
        HS_CHECK (p.isPlaying());
        rig.run ((juce::int64) (4.0 * 48000), nullptr, [&] { return sizes (rng); }, &out);
        HS_CHECK (! p.isPlaying());   // reached the end by itself
        pt::pump (50);

        const int channel = kind == hs::Mode::Drums ? 10 : 1;
        int ons = 0, offs = 0, wrongChannel = 0, wrongTime = 0, unordered = 0;
        juce::int64 last = -1;
        std::vector<pt::MidiEv> onsList;
        for (const auto& e : rig.midi)
        {
            (e.on ? ons : offs)++;
            wrongChannel += e.channel != channel ? 1 : 0;
            unordered += e.pos < last ? 1 : 0;
            last = e.pos;
            if (e.on) onsList.push_back (e);
        }

        HS_CHECK (ons == (int) doc.size());
        HS_CHECK (offs == ons);
        HS_CHECK (wrongChannel == 0);
        HS_CHECK (unordered == 0);
        HS_CHECK (pt::countStuckNotes (rig.midi) == 0);

        for (size_t i = 0; i < onsList.size() && i < doc.size(); ++i)
        {
            if (onsList[i].pos != (juce::int64) std::llround (doc[i].start * 48000.0) || onsList[i].pitch != doc[i].pitch
                || onsList[i].velocity != juce::jlimit (1, 127, (int) std::lround (doc[i].velocity * 127.0f)))
                ++wrongTime;
        }
        HS_CHECK_MSG (wrongTime == 0, std::to_string (wrongTime) + " note-ons at the wrong sample / pitch / velocity");

        // Every note-off is at its note's end (one sample later for the sub-block note is fine).
        int badOffs = 0;
        for (size_t i = 0; i < doc.size(); ++i)
        {
            const auto onPos = (juce::int64) std::llround (doc[i].start * 48000.0);
            const auto offPos = std::max (onPos + 1, (juce::int64) std::llround (doc[i].end * 48000.0));
            bool found = false;
            for (const auto& e : rig.midi)
                found = found || (! e.on && e.pitch == doc[i].pitch && e.pos == offPos);
            badOffs += found ? 0 : 1;
        }
        HS_CHECK_MSG (badOffs == 0, std::to_string (badOffs) + " note-offs not at the note end");

        // The preview synth is audible while notes play, silent afterwards, and click-free at a
        // note start (the first samples after a note-on are tiny).
        HS_CHECK (allFinite (out));
        HS_CHECK (rms (out, 4800, 4800 + 24000) > 0.005);
        // Pitched voices release (70 ms) after their note-off; synthesized cymbals ring for
        // seconds by design, so the silence check is for pitched notes only.
        if (kind != hs::Mode::Drums)
            HS_CHECK (rms (out, (size_t) (3.8 * 48000), out.size()) < 1e-4);
        const auto firstOn = (size_t) onsList.front().pos;
        HS_CHECK (std::abs (out[firstOn]) < 0.01f);
        float peak = 0.0f;
        for (float v : out) peak = std::max (peak, std::abs (v));
        HS_CHECK (peak < 1.0f);
        std::printf ("    %s: %d on/off pairs, synth peak %.3f\n", kind == hs::Mode::Drums ? "drums" : "pitched", ons, peak);
    }
}

HS_TEST (playback_stop_seek_release_and_edits_never_leave_stuck_notes)
{
    pt::Rig rig (44100.0, 256, 2);
    auto& p = *rig.p;
    pt::setParam (p, ParamID::monitor, 0.0f);

    // Long overlapping notes so something is always sounding.
    std::vector<hs::Note> notes;
    for (int i = 0; i < 20; ++i)
        notes.push_back ({ 0.05 + i * 0.25, 0.05 + i * 0.25 + 0.9, 48 + i, 0.8f, 1.0f });
    p.getDocument().setNotes (notes, hs::Mode::Instrument, "test");

    // Stop in the middle.
    p.startPlayback();
    rig.runFixed (44100, 256);
    p.stopPlayback();
    rig.runFixed (2048, 256);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
    HS_CHECK_NEAR (p.getPlayheadSeconds(), 1.0, 0.01);

    // Restart continues from the playhead; seek while playing.
    p.startPlayback();
    rig.runFixed (11025, 256);
    p.setPlayheadSeconds (3.0);
    rig.runFixed (256, 256);
    HS_CHECK (pt::countStuckNotes (rig.midi) <= 4);   // only the notes started after the seek
    HS_CHECK (p.getPlayheadSeconds() > 3.0 && p.getPlayheadSeconds() < 3.1);

    // Edit while playing: move all notes later, remove some; sounding notes that changed end.
    auto edited = notes;
    for (auto& n : edited) { n.start += 0.01; n.end += 0.01; }
    edited.erase (edited.begin() + 5, edited.begin() + 10);
    p.getDocument().setNotes (edited, "move");
    pt::pump (20);   // the processor hears about document changes through a change message
    rig.runFixed (22050, 256);

    // releaseResources while playing: the next block sends the note-offs.
    p.releaseResources();
    p.prepareToPlay (44100.0, 256);
    rig.runFixed (256, 256);
    HS_CHECK (! p.isPlaying());
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);

    // Live gesture edits (piano-roll drag) during playback.
    p.startPlayback();
    p.getDocument().beginGesture();
    for (int step = 0; step < 30; ++step)
    {
        auto dragged = edited;
        for (auto& n : dragged) n.pitch = juce::jlimit (0, 127, n.pitch + (step % 3) - 1);
        p.getDocument().setNotesLive (dragged);
        pt::pump (0);
        rig.runFixed (1024, 256);
    }
    p.getDocument().endGesture ("Drag");
    p.stopPlayback();
    rig.runFixed (512, 256);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);

    // No playback while recording.
    p.startRecording();
    p.startPlayback();
    HS_CHECK (! p.isPlaying());
    rig.runFixed (44100, 256, [] (int, juce::int64) { return 0.1f; });
    p.stopRecording();
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

HS_TEST (playback_nothing_to_play_and_empty_input_messages)
{
    pt::Rig rig;
    auto& p = *rig.p;

    p.startPlayback();
    HS_CHECK (! p.isPlaying());
    HS_CHECK (p.getStatusMessage().text.isNotEmpty());

    HS_CHECK (! p.startAnalysis());
    const auto status = p.getStatusMessage();
    HS_CHECK (status.isError);
    HS_CHECK (status.text.containsIgnoreCase ("record") || status.text.containsIgnoreCase ("import"));
    std::printf ("    empty-input message: %s\n", status.text.toRawUTF8());
    HS_CHECK (p.getSessionState() == SessionState::Empty);

    p.redetectNotes();   // nothing to re-detect: harmless
    HS_CHECK (p.getDocument().isEmpty());
    p.clearStatusMessage();
    HS_CHECK (p.getStatusMessage().text.isEmpty());
}

HS_TEST (monitor_on_passes_input_and_off_mutes_it)
{
    for (const int channels : { 1, 2 })
    {
        pt::Rig rig (48000.0, 512, channels);
        auto& p = *rig.p;
        HS_CHECK (pt::getParam (p, ParamID::monitor) > 0.5f);   // plugin default: on

        auto input = [] (int ch, juce::int64 i) { return (ch == 0 ? 0.4f : -0.3f) * (float) std::sin (0.02 * (double) i); };
        std::vector<float> outL, outR;
        rig.runFixed (4096, 512, input, &outL, &outR);
        int diff = 0;
        for (size_t i = 0; i < outL.size(); ++i)
        {
            diff += outL[i] != input (0, (juce::int64) i) ? 1 : 0;
            if (channels == 2) diff += outR[i] != input (1, (juce::int64) i) ? 1 : 0;
        }
        HS_CHECK (diff == 0);

        pt::setParam (p, ParamID::monitor, 0.0f);
        outL.clear();
        rig.runFixed (4096, 512, input, &outL);   // first block fades out, then silence
        HS_CHECK (rms (outL, 512, outL.size()) == 0.0);
        float firstBlockMax = 0.0f;
        for (size_t i = 0; i < 512; ++i)
            firstBlockMax = std::max (firstBlockMax, std::abs (outL[i]));
        HS_CHECK (firstBlockMax > 0.0f && firstBlockMax <= 0.4f);
    }
}

HS_TEST (audition_plays_immediately_through_the_preview_synth)
{
    pt::Rig rig;
    auto& p = *rig.p;
    pt::setParam (p, ParamID::monitor, 0.0f);

    p.auditionNote (64, 0.9f);
    std::vector<float> out;
    rig.runFixed (48000, 512, nullptr, &out);
    HS_CHECK (rms (out, 0, 4800) > 0.01);           // sounds in the first 100 ms
    HS_CHECK (rms (out, 40000, 48000) < 1e-4);       // released by itself
    HS_CHECK (rig.midi.empty());                     // audition is local, not sent to the host

    pt::setParam (p, ParamID::previewLevel, 0.0f);
    out.clear();
    p.auditionNote (64, 0.9f);
    rig.runFixed (24000, 512, nullptr, &out);
    HS_CHECK (rms (out, 4800, 24000) < 1e-5);        // level 0 after the 20 ms smoothing

    // Hostile values and FIFO overflow.
    for (int i = 0; i < 200; ++i)
        p.auditionNote (i * 7 - 300, i % 2 == 0 ? std::numeric_limits<float>::quiet_NaN() : 5.0f);
    out.clear();
    rig.runFixed (4800, 512, nullptr, &out);
    HS_CHECK (allFinite (out));
}

HS_TEST (processblock_cost_metrics)
{
    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;
    constexpr int kBlocks = 3000;
    auto input = [] (int, juce::int64 i) { return 0.3f * (float) std::sin (0.03 * (double) i); };

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    midi.ensureSize (4096);

    auto measure = [&] (bool feedInput)
    {
        double total = 0.0, worst = 0.0;
        for (int b = 0; b < kBlocks; ++b)
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                    buffer.setSample (ch, i, feedInput ? input (ch, (juce::int64) b * 512 + i) : 0.0f);
            const auto t0 = juce::Time::getHighResolutionTicks();
            p.processBlock (buffer, midi);
            const auto us = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1.0e6;
            total += us;
            worst = std::max (worst, us);
        }
        return std::make_pair (total / kBlocks, worst);
    };

    const auto idle = measure (true);
    HS_METRIC ("processBlock_us_per_512_idle_mean", idle.first);
    HS_METRIC ("processBlock_us_per_512_idle_max", idle.second);

    p.startRecording();
    const auto recording = measure (true);
    p.stopRecording();
    HS_METRIC ("processBlock_us_per_512_recording_mean", recording.first);
    HS_METRIC ("processBlock_us_per_512_recording_max", recording.second);

    // 16 overlapping notes sounding at once plus the clip.
    std::vector<hs::Note> notes;
    for (int i = 0; i < 16; ++i)
        notes.push_back ({ 0.0, 60.0, 48 + i * 2, 0.8f, 1.0f });
    p.getDocument().setNotes (notes, hs::Mode::Instrument, "test");
    pt::pump (10);
    p.startPlayback();
    const auto playing = measure (false);
    HS_METRIC ("processBlock_us_per_512_playing16_mean", playing.first);
    HS_METRIC ("processBlock_us_per_512_playing16_max", playing.second);
    HS_METRIC ("block_budget_us_at_48k", 512.0 / 48000.0 * 1.0e6);
    HS_CHECK (playing.first < 512.0 / 48000.0 * 1.0e6 * 0.25);   // well under a quarter of real time
    p.stopPlayback();
}

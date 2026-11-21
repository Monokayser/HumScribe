// Lead regression tests for QA pass 3 defects fixed in the processor (QA-203, QA-204).
#include "PluginTestUtils.h"

namespace ParamID = humscribe::ParamID;

HS_TEST (qa203_muting_all_notes_releases_sounding_notes_and_host_midi)
{
    pt::Rig rig;
    auto& p = *rig.p;
    p.getDocument().setNotes ({ { 0.0, 3.0, 60, 0.8f, 1.0f }, { 0.0, 3.0, 64, 0.8f, 1.0f }, { 1.5, 2.0, 67, 0.8f, 1.0f } },
                              hs::Mode::Instrument, "test");
    pt::pump (50);
    p.startPlayback();
    rig.runFixed (24000, 512);                  // 0.5 s: 60 and 64 are sounding
    const size_t before = rig.midi.size();
    pt::setParam (p, ParamID::playNotes, 0.0f); // mute all notes
    rig.runFixed (96000, 512);                  // 2 s more, past the start of 67
    p.stopPlayback();
    rig.runFixed (2048, 512);

    int offsAfterMute = 0, onsAfterMute = 0;
    for (size_t i = before; i < rig.midi.size(); ++i)
    {
        if (rig.midi[i].on) ++onsAfterMute;
        else ++offsAfterMute;
    }
    HS_CHECK (onsAfterMute == 0);               // 67 is not sent while muted
    HS_CHECK (offsAfterMute >= 2);              // 60 and 64 released at once
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

HS_TEST (qa204_muting_the_recording_fades_instead_of_clicking)
{
    pt::Rig rig (48000.0, 512, 1);
    auto& p = *rig.p;
    std::vector<float> tone (48000 * 3);
    for (size_t i = 0; i < tone.size(); ++i)
        tone[i] = 0.5f;                         // DC is the worst case for a click
    const auto file = pt::outputDir().getChildFile ("qa204.wav");
    HS_REQUIRE (pt::writeWav (file, { tone }, 48000.0, 32));
    HS_REQUIRE (p.loadAudioFile (file).wasOk());
    pt::setParam (p, ParamID::monitor, 0.0f);
    pt::setParam (p, ParamID::playNotes, 0.0f);

    p.startPlayback();
    juce::AudioBuffer<float> block (1, 512);
    juce::MidiBuffer midi;
    float previous = 0.0f, worstJump = 0.0f;
    for (int b = 0; b < 60; ++b)
    {
        if (b == 30)
            pt::setParam (p, ParamID::playAudio, 0.0f);   // mute the recording mid-playback
        block.clear();
        p.processBlock (block, midi);
        for (int i = 0; i < 512; ++i)
        {
            const float v = block.getSample (0, i);
            if (b > 2)
                worstJump = juce::jmax (worstJump, std::abs (v - previous));
            previous = v;
        }
    }
    p.stopPlayback();
    HS_METRIC ("qa204_worst_sample_step", worstJump);
    HS_CHECK (worstJump < 0.01f);               // a 10 ms ramp of 0.5 is ~0.001 per sample
    HS_CHECK (std::abs (previous) < 1.0e-4f);   // fully silent afterwards
}

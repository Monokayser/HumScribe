// Lead regression test: host bypass during playback must release notes at once.
#include "hs_test.h"

#include "PluginProcessor.h"

HS_TEST (bypass_during_playback_releases_notes_and_passes_audio)
{
    juce::ScopedJuceInitialiser_GUI gui;
    humscribe::HumScribeProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);

    p.getDocument().setNotes ({ { 0.0, 2.0, 60, 0.8f, 1.0f }, { 0.0, 2.0, 64, 0.8f, 1.0f } }, hs::Mode::Instrument, "test");
    p.startPlayback();

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    int ons = 0;
    for (int i = 0; i < 20; ++i)   // ~0.2 s: both notes are sounding
    {
        buffer.clear();
        p.processBlock (buffer, midi);
        for (const auto m : midi)
            ons += m.getMessage().isNoteOn() ? 1 : 0;
    }
    HS_REQUIRE (ons == 2);

    // Bypass: input passes unchanged and both notes get note-offs in the first bypassed block.
    for (int ch = 0; ch < 2; ++ch)
        for (int s = 0; s < 512; ++s)
            buffer.setSample (ch, s, 0.25f);
    p.processBlockBypassed (buffer, midi);

    int offs = 0;
    for (const auto m : midi)
        offs += m.getMessage().isNoteOff() ? 1 : 0;
    HS_CHECK (offs == 2);
    HS_CHECK (std::abs (buffer.getSample (0, 100) - 0.25f) < 1e-6f);
    HS_CHECK (! p.isPlaying());

    // Further bypassed blocks are silent on the MIDI output.
    p.processBlockBypassed (buffer, midi);
    HS_CHECK (midi.isEmpty());
    p.releaseResources();
}

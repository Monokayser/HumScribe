// Lead regression test (found in SoundCraft): a DAW that does not call processBlock while its
// transport is stopped must get a clear "press Play in your DAW" hint, not a generic failure.
#include "hs_test.h"

#include "PluginProcessor.h"

#include <thread>

HS_TEST (recording_while_host_sends_no_audio_explains_what_to_do)
{
    juce::ScopedJuceInitialiser_GUI gui;
    humscribe::HumScribeProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);

    p.startRecording();
    HS_CHECK (! p.isWaitingForHostAudio());           // no hint in the first moment
    std::this_thread::sleep_for (std::chrono::milliseconds (900));
    HS_CHECK (p.isWaitingForHostAudio());             // host has not processed anything

    p.stopRecording();
    HS_CHECK (! p.isWaitingForHostAudio());
    const auto status = p.getStatusMessage();
    HS_CHECK (status.isError);
    HS_CHECK_MSG (status.text.contains ("press Play in your DAW"), status.text.toStdString());
    HS_CHECK (p.getSessionState() == humscribe::SessionState::Empty);
    p.releaseResources();
}

HS_TEST (recording_while_host_processes_is_not_flagged)
{
    juce::ScopedJuceInitialiser_GUI gui;
    humscribe::HumScribeProcessor p;
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    p.startRecording();
    for (int i = 0; i < 100; ++i)   // ~1 s of blocks delivered in real time
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < 512; ++s)
                buffer.setSample (ch, s, 0.3f * std::sin (0.05f * (float) (i * 512 + s)));
        p.processBlock (buffer, midi);
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
    }
    HS_CHECK (! p.isWaitingForHostAudio());
    p.stopRecording();
    HS_CHECK (p.hasAudio());
    p.releaseResources();
}

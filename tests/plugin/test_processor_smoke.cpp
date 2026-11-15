// Smoke test: the processor can be constructed, prepared and run headlessly.
#include "hs_test.h"

#include "PluginProcessor.h"

HS_TEST (processor_constructs_and_processes_silence)
{
    juce::ScopedJuceInitialiser_GUI gui;
    humscribe::HumScribeProcessor processor;

    processor.setPlayConfigDetails (2, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 20; ++i)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
    }

    HS_CHECK (buffer.getMagnitude (0, 512) < 1.0e-6f);
    HS_CHECK (processor.getName() == "HumScribe");
    processor.releaseResources();
}

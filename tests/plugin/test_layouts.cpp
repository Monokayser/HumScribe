// Lead tests: every mono/stereo bus pairing is accepted and monitoring behaves sensibly.
#include "hs_test.h"

#include "PluginProcessor.h"

namespace
{
    juce::AudioProcessor::BusesLayout layout (const juce::AudioChannelSet& in, const juce::AudioChannelSet& out)
    {
        juce::AudioProcessor::BusesLayout l;
        l.inputBuses.add (in);
        l.outputBuses.add (out);
        return l;
    }

    /** Runs a block with `inputs` channels carrying `values` through a processor set to in/out. */
    juce::AudioBuffer<float> runMonitor (int inputs, int outputs, std::initializer_list<float> values)
    {
        humscribe::HumScribeProcessor p;
        const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
        HS_REQUIRE (p.setBusesLayout (layout (inputs == 1 ? mono : stereo, outputs == 1 ? mono : stereo)));
        p.setPlayConfigDetails (inputs, outputs, 48000.0, 256);
        if (auto* monitor = p.apvts.getParameter (humscribe::ParamID::monitor))
            monitor->setValueNotifyingHost (1.0f);
        p.prepareToPlay (48000.0, 256);

        juce::AudioBuffer<float> buffer (std::max (inputs, outputs), 256);
        juce::MidiBuffer midi;
        for (int block = 0; block < 4; ++block)   // let the monitor gain ramp settle
        {
            buffer.clear();
            int ch = 0;
            for (float v : values)
                juce::FloatVectorOperations::fill (buffer.getWritePointer (ch++), v, 256);
            p.processBlock (buffer, midi);
        }
        p.releaseResources();
        return buffer;
    }
}

HS_TEST (bus_layouts_accept_every_mono_stereo_pairing)
{
    juce::ScopedJuceInitialiser_GUI gui;
    humscribe::HumScribeProcessor p;
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    HS_CHECK (p.checkBusesLayoutSupported (layout (mono, mono)));
    HS_CHECK (p.checkBusesLayoutSupported (layout (stereo, stereo)));
    HS_CHECK (p.checkBusesLayoutSupported (layout (mono, stereo)));
    HS_CHECK (p.checkBusesLayoutSupported (layout (stereo, mono)));
    HS_CHECK (! p.checkBusesLayoutSupported (layout (juce::AudioChannelSet::create5point1(), stereo)));
}

HS_TEST (monitor_mono_in_stereo_out_reaches_both_sides)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto out = runMonitor (1, 2, { 0.5f });
    HS_CHECK_NEAR (out.getSample (0, 200), 0.5f, 1e-4);
    HS_CHECK_NEAR (out.getSample (1, 200), 0.5f, 1e-4);
}

HS_TEST (monitor_stereo_in_mono_out_is_the_mix)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto out = runMonitor (2, 1, { 0.6f, 0.2f });
    HS_CHECK_NEAR (out.getSample (0, 200), 0.4f, 1e-4);
}

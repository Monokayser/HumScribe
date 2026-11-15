// PLACEHOLDER editor so the project links. Replaced wholesale by the UI agent.
#include "PluginProcessor.h"

namespace humscribe
{

namespace
{
    class PlaceholderEditor : public juce::AudioProcessorEditor
    {
    public:
        explicit PlaceholderEditor (HumScribeProcessor& p) : AudioProcessorEditor (p) { setSize (900, 600); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xff15171c));
            g.setColour (juce::Colours::white);
            g.drawFittedText ("HumScribe", getLocalBounds(), juce::Justification::centred, 1);
        }
    };
}

juce::AudioProcessorEditor* createHumScribeEditor (HumScribeProcessor& processor)
{
    return new PlaceholderEditor (processor);
}

} // namespace humscribe

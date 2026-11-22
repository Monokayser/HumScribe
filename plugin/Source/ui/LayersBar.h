// The row of layer chips shown after "Full song: separate layers": Vocals, Drums, Bass, Piano,
// Other and the Original song. Click a chip to show that layer (its audio plays, its notes are in
// the piano roll); drag a chip into the DAW to drop that layer's MIDI; right-click for more.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"

namespace humscribe::ui
{

class LayersBar : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    explicit LayersBar (HumScribeProcessor& processor);

    /** Reads the layers from the processor; repaints only when something changed. */
    void refresh();
    bool hasLayers() const noexcept { return ! chips.empty(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    /** Colour used for a layer everywhere in the UI. */
    static juce::Colour layerColour (int stem);

    /** For tests: the chip bounds (in this component) of a processor layer index; -1 = "All tracks". */
    juce::Rectangle<int> getChipBounds (int layerIndex) const;

private:
    struct Chip
    {
        HumScribeProcessor::LayerInfo info;
        juce::Rectangle<int> bounds;
        int layer = -1;          // processor layer index; -1 for the "All tracks" chip
    };

    int chipAt (juce::Point<int>) const;
    void layoutChips();
    void showMenu (int index);
    void saveLayerMidi (int index);
    void saveLayerAudio (int index);

    HumScribeProcessor& processor;
    std::vector<Chip> chips;
    int active = -1, hover = -1, pressed = -1;
    bool dragStarted = false;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LayersBar)
};

} // namespace humscribe::ui

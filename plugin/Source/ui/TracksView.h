// "All tracks": the original song and every separated layer, one lane each, on one timeline.
// Each lane shows the layer's waveform with its notes drawn over it in the layer's colour. The two
// buttons in a lane's header choose what playback uses (its audio, its notes); clicking the name opens
// that layer in the piano roll for editing. Clicking a lane moves the playhead.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"

namespace humscribe::ui
{

class TracksView : public juce::Component
{
public:
    explicit TracksView (HumScribeProcessor& processor);

    /** Re-reads the layers (notes, waveforms, playback choices). Cheap when nothing changed. */
    void refresh();
    /** Playhead only (call often). */
    void updateLive();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    /** For tests: the lane rectangle of a layer index (processor numbering), or empty. */
    juce::Rectangle<int> getLaneBounds (int layerIndex) const;
    juce::Rectangle<int> getAudioButtonBounds (int layerIndex) const;
    juce::Rectangle<int> getNotesButtonBounds (int layerIndex) const;
    juce::Rectangle<int> getNameBounds (int layerIndex) const;

private:
    struct Row
    {
        int index = -1;                       // processor layer index
        HumScribeProcessor::LayerInfo info;
        HumScribeProcessor::LayerPlayback playback;
        std::vector<hs::Note> notes;
        int lowPitch = 0, highPitch = 127;
        std::vector<float> mins, maxs;        // one per lane pixel
        juce::Rectangle<int> bounds, header, lane, nameArea, audioButton, notesButton;
    };

    void layoutRows();
    void computeWaveforms();
    double secondsAtX (float x) const;
    float xAtSeconds (double seconds) const;

    HumScribeProcessor& processor;
    std::vector<Row> rows;
    juce::Rectangle<int> ruler, lanesArea;
    double duration = 1.0;
    double playhead = 0.0;
    juce::uint64 signature = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TracksView)
};

} // namespace humscribe::ui

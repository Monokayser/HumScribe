// Reusable controls styled for HumScribe: workflow step buttons, icon buttons,
// a segmented control bound to a choice parameter, the input meter and labelled
// parameter rows used by the Advanced panel.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "Icons.h"

namespace humscribe::ui
{

//==============================================================================
/** One of the three big workflow buttons (Record / Analyze / Export MIDI). */
class StepButton : public juce::Button
{
public:
    enum class Look { Normal, Recording };

    StepButton (int stepNumber, const juce::String& accessibleName);

    void setContent (Icon icon, const juce::String& title, const juce::String& subtitle);
    void setEmphasised (bool);                 // the next sensible step: accent fill
    void setLook (Look);
    void setProgress (float progress);         // < 0 = no progress bar
    void setShowsGrip (bool);                  // drag handle (Export)

    /** Called once per drag gesture when the user drags out of the button. */
    std::function<void()> onDragOut;
    /** True if the last mouse gesture was a drag (so the click should be ignored). */
    bool lastGestureWasDrag() const noexcept { return dragged; }

    bool isEmphasised() const noexcept { return emphasised; }
    const juce::String& getTitle() const noexcept { return title; }
    const juce::String& getSubtitle() const noexcept { return subtitle; }

    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

private:
    int number;
    Icon icon = Icon::Record;
    juce::String title, subtitle;
    bool emphasised = false, grip = false, dragged = false;
    Look look = Look::Normal;
    float progress = -1.0f;
};

//==============================================================================
/** Small square (or icon + text) toolbar button. */
class IconButton : public juce::Button
{
public:
    IconButton (const juce::String& name, Icon icon, const juce::String& text = {});

    void setIcon (Icon);
    void setIconColour (juce::Colour c) { iconColour = c; repaint(); }
    void setText (const juce::String& t) { text = t; repaint(); }
    /** Width this button wants for its icon and text. */
    int getIdealWidth (int height) const;

    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

    /** When set, dragging the button (more than a few pixels) calls this instead of clicking. */
    std::function<void()> onDragOut;
    bool lastGestureWasDrag() const noexcept { return dragged; }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

private:
    Icon icon;
    juce::String text;
    std::optional<juce::Colour> iconColour;
    bool dragged = false;
};

//==============================================================================
/** Radio-style segments bound to an AudioParameterChoice (any number of options). */
class SegmentedControl : public juce::Component
{
public:
    SegmentedControl (juce::RangedAudioParameter& choiceParameter, const juce::StringArray& labels,
                      std::vector<Icon> icons = {}, float fontHeight = 14.0f);
    ~SegmentedControl() override;

    void setSegmentTooltip (int index, const juce::String&);
    int getSelectedIndex() const noexcept { return selected; }
    /** Minimum width that shows every label in full. */
    int getIdealWidth() const;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    class Segment;
    void select (int index);

    juce::OwnedArray<Segment> segments;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    int selected = 0;
    float fontHeight;
};

//==============================================================================
/** Horizontal input meter (dB scaled) with a clip light. */
class LevelMeter : public juce::Component, public juce::SettableTooltipClient
{
public:
    LevelMeter();
    void setLevel (float linearPeak);
    void setClipped (bool);
    bool isClipped() const noexcept { return clipped; }
    std::function<void()> onClipLightClicked;

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    float level = 0.0f;
    bool clipped = false;
    juce::Rectangle<float> clipLightBounds() const;
};

//==============================================================================
/** "Label ........ value" over a horizontal slider; optionally attached to a parameter. */
class LabelledSlider : public juce::Component
{
public:
    LabelledSlider (const juce::String& label, const juce::String& tooltip);
    /** Attaches to a parameter (value text comes from the parameter). */
    void attach (juce::AudioProcessorValueTreeState&, const juce::String& parameterID);

    juce::Slider slider;
    void setValueTextOverride (const juce::String& s) { valueOverride = s; repaint(); }

    void resized() override;
    void paint (juce::Graphics&) override;
    static constexpr int kHeight = 50;

private:
    juce::String label, valueOverride;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

//==============================================================================
/** A caption over a ComboBox bound to a choice parameter. */
class LabelledCombo : public juce::Component
{
public:
    LabelledCombo (const juce::String& label, const juce::String& tooltip);
    void attach (juce::AudioProcessorValueTreeState&, const juce::String& parameterID, const juce::StringArray& items);

    juce::ComboBox combo;

    void resized() override;
    void paint (juce::Graphics&) override;
    static constexpr int kHeight = 54;

private:
    juce::String label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
};

//==============================================================================
/** Label with  [-] value [+]  bound to an integer parameter. */
class StepperRow : public juce::Component
{
public:
    StepperRow (const juce::String& label, const juce::String& tooltip, juce::RangedAudioParameter&);
    ~StepperRow() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    static constexpr int kHeight = 36;

private:
    juce::String label;
    juce::RangedAudioParameter& parameter;
    IconButton minus, plus;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    float value = 0.0f;
    void step (int delta);
};

} // namespace humscribe::ui

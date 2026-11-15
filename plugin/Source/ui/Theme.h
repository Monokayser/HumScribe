// Visual design tokens (colours, type, spacing) and the custom LookAndFeel.
// Everything visual is defined here so the whole editor stays consistent.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace humscribe::ui
{

namespace Colours
{
    // Surfaces, darkest to lightest.
    inline const juce::Colour background   { 0xff111318 };
    inline const juce::Colour surface      { 0xff171a20 };
    inline const juce::Colour raised       { 0xff1f232b };
    inline const juce::Colour raisedHover  { 0xff272c36 };
    inline const juce::Colour border       { 0xff2a2f39 };
    inline const juce::Colour borderStrong { 0xff3b414d };

    // Text. textFaint is only used for 12 px+ secondary labels (contrast >= 4.5:1 on background).
    inline const juce::Colour text         { 0xffe8ebf1 };
    inline const juce::Colour textDim      { 0xffa6aebb };
    inline const juce::Colour textFaint    { 0xff808897 };

    // The single accent colour that guides the eye along the workflow; notes use it too.
    inline const juce::Colour accent       { 0xff2ed3b7 };
    inline const juce::Colour accentHover  { 0xff4fe3ca };
    inline const juce::Colour accentDeep   { 0xff17695c };
    inline const juce::Colour onAccent     { 0xff06201b };

    // Semantic colours, used sparingly.
    inline const juce::Colour record       { 0xffff5a5f };
    inline const juce::Colour warning      { 0xffffb547 };
    inline const juce::Colour error        { 0xffff6b6b };
    inline const juce::Colour success      { 0xff5bd68a };

    // Piano roll.
    inline const juce::Colour rollWhiteRow { 0xff181b21 };
    inline const juce::Colour rollBlackRow { 0xff14161b };
    inline const juce::Colour rollOctave   { 0xff2b303a };
    inline const juce::Colour rollSubGrid  { 0xff1d2027 };
    inline const juce::Colour rollBeat     { 0xff252932 };
    inline const juce::Colour rollBar      { 0xff363c48 };
    inline const juce::Colour waveform     { 0xff6b7586 };
    inline const juce::Colour keyWhite     { 0xff2b2f37 };
    inline const juce::Colour keyBlack     { 0xff16181d };
}

namespace Metrics
{
    constexpr int gutter      = 16;   // outer margin and main spacing unit
    constexpr int gap         = 8;    // half unit between related controls
    constexpr int headerH     = 56;
    constexpr int workflowH   = 64;
    constexpr int statusH     = 30;
    constexpr int toolbarH    = 40;
    constexpr int panelW      = 300;
    constexpr float radius    = 8.0f; // cards and primary buttons
    constexpr float radiusSm  = 6.0f; // small controls
}

/** The editor's font. Sizes are in logical pixels; nothing below 12 is used. */
juce::Font font (float height, bool bold = false);
juce::Font monoFont (float height);

/** Width of a string in the given font (JUCE 9 moved this out of Font). */
float textWidth (const juce::Font& f, const juce::String& s);

class HumScribeLookAndFeel : public juce::LookAndFeel_V4
{
public:
    HumScribeLookAndFeel();

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool highlighted, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;

    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;

    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override { return 8; }

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area,
                            bool isSeparator, bool isActive, bool isHighlighted, bool isTicked, bool hasSubMenu,
                            const juce::String& text, const juce::String& shortcutKeyText,
                            const juce::Drawable* icon, const juce::Colour* textColour) override;
    juce::Font getPopupMenuFont() override;

    int getDefaultScrollbarWidth() override { return 10; }
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height,
                        bool isScrollbarVertical, int thumbStartPosition, int thumbSize,
                        bool isMouseOver, bool isMouseDown) override;

    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                           juce::Rectangle<int> parentArea) override;

    juce::Font getLabelFont (juce::Label&) override { return font (14.0f); }

    void drawCornerResizer (juce::Graphics&, int w, int h, bool isMouseOver, bool isMouseDragging) override;
};

/** Draws a 2 px accent focus ring just inside the given bounds. */
void drawFocusRing (juce::Graphics&, juce::Rectangle<float> bounds, float cornerRadius);

} // namespace humscribe::ui

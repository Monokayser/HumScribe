#include "Theme.h"

namespace humscribe::ui
{

static juce::String uiTypefaceName()
{
   #if JUCE_WINDOWS
    return "Segoe UI";   // the native Windows UI face; JUCE's default sans there is Verdana
   #else
    return juce::Font::getDefaultSansSerifFontName();
   #endif
}

juce::Font font (float height, bool bold)
{
    return juce::Font (juce::FontOptions()
                           .withName (uiTypefaceName())
                           .withHeight (height)
                           .withStyle (bold ? "Bold" : "Regular"));
}

juce::Font monoFont (float height)
{
   #if JUCE_WINDOWS
    const juce::String name ("Consolas");
   #else
    const auto name = juce::Font::getDefaultMonospacedFontName();
   #endif
    return juce::Font (juce::FontOptions().withName (name).withHeight (height));
}

float textWidth (const juce::Font& f, const juce::String& s)
{
    return juce::GlyphArrangement::getStringWidth (f, s);
}

void drawFocusRing (juce::Graphics& g, juce::Rectangle<float> bounds, float cornerRadius)
{
    g.setColour (Colours::accent);
    g.drawRoundedRectangle (bounds.reduced (1.0f), cornerRadius, 2.0f);
}

//==============================================================================
HumScribeLookAndFeel::HumScribeLookAndFeel()
{
    using namespace juce;

    auto scheme = getDarkColourScheme();
    scheme.setUIColour (ColourScheme::windowBackground, Colours::background);
    scheme.setUIColour (ColourScheme::widgetBackground, Colours::raised);
    scheme.setUIColour (ColourScheme::menuBackground, Colours::raised);
    scheme.setUIColour (ColourScheme::outline, Colours::border);
    scheme.setUIColour (ColourScheme::defaultText, Colours::text);
    scheme.setUIColour (ColourScheme::defaultFill, Colours::accent);
    scheme.setUIColour (ColourScheme::highlightedText, Colours::onAccent);
    scheme.setUIColour (ColourScheme::highlightedFill, Colours::accent);
    scheme.setUIColour (ColourScheme::menuText, Colours::text);
    setColourScheme (scheme);

    setColour (ResizableWindow::backgroundColourId, Colours::background);
    setColour (Label::textColourId, Colours::text);
    setColour (TextButton::buttonColourId, Colours::raised);
    setColour (TextButton::buttonOnColourId, Colours::accent);
    setColour (TextButton::textColourOffId, Colours::text);
    setColour (TextButton::textColourOnId, Colours::onAccent);
    setColour (ComboBox::backgroundColourId, Colours::raised);
    setColour (ComboBox::outlineColourId, Colours::border);
    setColour (ComboBox::textColourId, Colours::text);
    setColour (ComboBox::arrowColourId, Colours::textDim);
    setColour (ComboBox::focusedOutlineColourId, Colours::accent);
    setColour (PopupMenu::backgroundColourId, Colours::raised);
    setColour (PopupMenu::textColourId, Colours::text);
    setColour (PopupMenu::highlightedBackgroundColourId, Colours::accent.withAlpha (0.18f));
    setColour (PopupMenu::highlightedTextColourId, Colours::text);
    setColour (ScrollBar::thumbColourId, Colours::borderStrong);
    setColour (Slider::trackColourId, Colours::accent);
    setColour (Slider::backgroundColourId, Colours::border);
    setColour (Slider::thumbColourId, Colours::text);
    setColour (TooltipWindow::backgroundColourId, Colours::raised);
    setColour (TooltipWindow::textColourId, Colours::text);
    setColour (TooltipWindow::outlineColourId, Colours::borderStrong);
    setColour (ToggleButton::textColourId, Colours::text);
    setColour (ToggleButton::tickColourId, Colours::accent);
}

void HumScribeLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                                                 bool highlighted, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool primary = b.getToggleState() || b.getProperties()["primary"];

    juce::Colour fill = primary ? (highlighted ? Colours::accentHover : Colours::accent)
                                : (highlighted ? Colours::raisedHover : Colours::raised);
    if (down)
        fill = fill.darker (0.15f);
    if (! b.isEnabled())
        fill = fill.withMultipliedAlpha (0.45f);

    g.setColour (fill);
    g.fillRoundedRectangle (r, Metrics::radiusSm);

    if (! primary)
    {
        g.setColour (Colours::borderStrong.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
        g.drawRoundedRectangle (r, Metrics::radiusSm, 1.0f);
    }

    if (b.hasKeyboardFocus (false))
        drawFocusRing (g, r, Metrics::radiusSm);
}

juce::Font HumScribeLookAndFeel::getTextButtonFont (juce::TextButton&, int)
{
    return font (14.0f, true);
}

void HumScribeLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const bool primary = b.getToggleState() || b.getProperties()["primary"];
    auto c = primary ? Colours::onAccent : Colours::text;
    g.setColour (b.isEnabled() ? c : c.withMultipliedAlpha (0.5f));
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (10, 2), juce::Justification::centred, 1, 0.9f);
}

void HumScribeLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool highlighted, bool)
{
    // A switch on the right, label on the left: reads as a settings row.
    auto r = b.getLocalBounds().toFloat();
    const float alpha = b.isEnabled() ? 1.0f : 0.45f;
    const auto track = juce::Rectangle<float> (34.0f, 18.0f).withCentre ({ r.getRight() - 19.0f, r.getCentreY() });
    const bool on = b.getToggleState();

    g.setColour ((on ? Colours::accent : (highlighted ? Colours::borderStrong : Colours::border)).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (track, track.getHeight() * 0.5f);

    const float knob = track.getHeight() - 4.0f;
    const float kx = on ? track.getRight() - knob - 2.0f : track.getX() + 2.0f;
    g.setColour ((on ? Colours::onAccent : Colours::textDim).withMultipliedAlpha (alpha));
    g.fillEllipse (kx, track.getY() + 2.0f, knob, knob);

    if (b.hasKeyboardFocus (false))
        drawFocusRing (g, track.expanded (3.0f), track.getHeight() * 0.5f + 3.0f);

    g.setColour (Colours::text.withMultipliedAlpha (alpha));
    g.setFont (font (14.0f));
    g.drawFittedText (b.getButtonText(), r.withTrimmedRight (48.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.9f);
}

void HumScribeLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                                             float sliderPos, float, float, juce::Slider::SliderStyle, juce::Slider& s)
{
    const float alpha = s.isEnabled() ? 1.0f : 0.4f;
    const float cy = (float) y + (float) height * 0.5f;
    const float x0 = (float) x, x1 = (float) (x + width);
    const auto track = juce::Rectangle<float> (x0, cy - 2.0f, x1 - x0, 4.0f);

    g.setColour (Colours::border.withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (track, 2.0f);

    // Bipolar ranges (e.g. octave) fill from the centre, others from the left.
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float zeroX = bipolar ? (float) s.getPositionOfValue (0.0) : x0;
    const float a = juce::jmin (zeroX, sliderPos), bEnd = juce::jmax (zeroX, sliderPos);
    g.setColour (Colours::accent.withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (juce::Rectangle<float> (a, cy - 2.0f, bEnd - a, 4.0f), 2.0f);

    const float thumb = s.isMouseOverOrDragging() && s.isEnabled() ? 16.0f : 14.0f;
    const auto t = juce::Rectangle<float> (thumb, thumb).withCentre ({ sliderPos, cy });
    g.setColour (Colours::text.withMultipliedAlpha (alpha));
    g.fillEllipse (t);
    g.setColour (Colours::background.withAlpha (0.6f * alpha));
    g.drawEllipse (t, 1.0f);

    if (s.hasKeyboardFocus (false))
    {
        g.setColour (Colours::accent);
        g.drawEllipse (t.expanded (3.0f), 2.0f);
    }
}

void HumScribeLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown,
                                         int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
    const float alpha = box.isEnabled() ? 1.0f : 0.45f;
    const bool hot = box.isMouseOver (true) || isButtonDown;

    g.setColour ((hot ? Colours::raisedHover : Colours::raised).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (r, Metrics::radiusSm);
    g.setColour ((box.hasKeyboardFocus (true) ? Colours::accent : Colours::borderStrong).withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (r, Metrics::radiusSm, box.hasKeyboardFocus (true) ? 2.0f : 1.0f);

    // Chevron
    const float cx = (float) width - 16.0f, cy = (float) height * 0.5f;
    juce::Path p;
    p.startNewSubPath (cx - 4.0f, cy - 2.0f);
    p.lineTo (cx, cy + 2.5f);
    p.lineTo (cx + 4.0f, cy - 2.0f);
    g.setColour (Colours::textDim.withMultipliedAlpha (alpha));
    g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

juce::Font HumScribeLookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return font (14.0f);
}

void HumScribeLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (4, 1, box.getWidth() - 30, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

void HumScribeLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (Colours::raised);
    g.setColour (Colours::borderStrong);
    g.drawRect (0, 0, width, height, 1);
}

void HumScribeLookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area,
                                              bool isSeparator, bool isActive, bool isHighlighted, bool isTicked,
                                              bool hasSubMenu, const juce::String& text,
                                              const juce::String& shortcutKeyText, const juce::Drawable*,
                                              const juce::Colour*)
{
    if (isSeparator)
    {
        g.setColour (Colours::border);
        g.fillRect (area.reduced (8, 0).withHeight (1).withY (area.getCentreY()));
        return;
    }

    auto r = area.reduced (4, 1);
    if (isHighlighted && isActive)
    {
        g.setColour (Colours::accent.withAlpha (0.18f));
        g.fillRoundedRectangle (r.toFloat(), 4.0f);
    }

    const auto textColour = isActive ? Colours::text : Colours::textFaint;
    if (isTicked)
    {
        juce::Path tick;
        const float cx = (float) r.getX() + 12.0f, cy = (float) r.getCentreY();
        tick.startNewSubPath (cx - 4.5f, cy);
        tick.lineTo (cx - 1.0f, cy + 3.5f);
        tick.lineTo (cx + 5.0f, cy - 3.5f);
        g.setColour (Colours::accent);
        g.strokePath (tick, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    g.setColour (textColour);
    g.setFont (getPopupMenuFont());
    auto textArea = r.withTrimmedLeft (26).withTrimmedRight (12);
    g.drawFittedText (text, textArea, juce::Justification::centredLeft, 1);

    if (shortcutKeyText.isNotEmpty())
    {
        g.setColour (Colours::textFaint);
        g.setFont (font (13.0f));
        g.drawText (shortcutKeyText, textArea, juce::Justification::centredRight);
    }

    if (hasSubMenu)
    {
        g.setColour (Colours::textDim);
        const float cx = (float) r.getRight() - 10.0f, cy = (float) r.getCentreY();
        juce::Path p;
        p.startNewSubPath (cx - 2.0f, cy - 4.0f);
        p.lineTo (cx + 2.0f, cy);
        p.lineTo (cx - 2.0f, cy + 4.0f);
        g.strokePath (p, juce::PathStrokeType (1.5f));
    }
}

juce::Font HumScribeLookAndFeel::getPopupMenuFont()
{
    return font (14.0f);
}

void HumScribeLookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int width, int height,
                                          bool isScrollbarVertical, int thumbStartPosition, int thumbSize,
                                          bool isMouseOver, bool isMouseDown)
{
    juce::Rectangle<float> thumb;
    if (isScrollbarVertical)
        thumb = { (float) x + 2.0f, (float) thumbStartPosition, (float) width - 4.0f, (float) thumbSize };
    else
        thumb = { (float) thumbStartPosition, (float) y + 2.0f, (float) thumbSize, (float) height - 4.0f };

    juce::ignoreUnused (x, y, width, height);
    g.setColour (isMouseDown ? Colours::textFaint : (isMouseOver ? Colours::borderStrong.brighter (0.2f) : Colours::borderStrong));
    g.fillRoundedRectangle (thumb.reduced (isScrollbarVertical ? 0.0f : 1.0f, isScrollbarVertical ? 1.0f : 0.0f),
                            juce::jmin (thumb.getWidth(), thumb.getHeight()) * 0.5f);
}

juce::Rectangle<int> HumScribeLookAndFeel::getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                                             juce::Rectangle<int> parentArea)
{
    juce::AttributedString s;
    s.append (tipText, font (13.0f), Colours::text);
    juce::TextLayout tl;
    tl.createLayout (s, 320.0f);
    const int w = (int) std::ceil (tl.getWidth()) + 20;
    const int h = (int) std::ceil (tl.getHeight()) + 14;

    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6,
                                 w, h)
        .constrainedWithin (parentArea);
}

void HumScribeLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height);
    g.setColour (Colours::raised);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (Colours::borderStrong);
    g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);

    juce::AttributedString s;
    s.append (text, font (13.0f), Colours::text);
    juce::TextLayout tl;
    tl.createLayout (s, (float) width - 20.0f);
    tl.draw (g, r.reduced (10.0f, 7.0f));
}

void HumScribeLookAndFeel::drawCornerResizer (juce::Graphics& g, int w, int h, bool isMouseOver, bool isMouseDragging)
{
    g.setColour ((isMouseOver || isMouseDragging) ? Colours::textDim : Colours::textFaint.withAlpha (0.6f));
    for (int i = 1; i <= 3; ++i)
    {
        const float d = (float) i * 4.0f;
        g.fillEllipse ((float) w - d - 1.5f, (float) h - 4.0f, 2.5f, 2.5f);
        if (i >= 2)
            g.fillEllipse ((float) w - 4.0f, (float) h - d - 1.5f, 2.5f, 2.5f);
    }
    g.fillEllipse ((float) w - 8.5f, (float) h - 8.5f, 2.5f, 2.5f);
}

} // namespace humscribe::ui

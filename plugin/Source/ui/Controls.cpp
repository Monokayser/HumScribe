#include "Controls.h"

#include "Theme.h"

namespace humscribe::ui
{

//==============================================================================
StepButton::StepButton (int stepNumber, const juce::String& accessibleName)
    : juce::Button (accessibleName), number (stepNumber)
{
    setTitle (accessibleName);
    setMouseClickGrabsKeyboardFocus (false);   // focus ring only appears for keyboard users
    setWantsKeyboardFocus (true);
}

void StepButton::setContent (Icon newIcon, const juce::String& newTitle, const juce::String& newSubtitle)
{
    if (icon == newIcon && title == newTitle && subtitle == newSubtitle)
        return;
    icon = newIcon;
    title = newTitle;
    subtitle = newSubtitle;
    setTitle (newTitle);
    setDescription (newSubtitle);
    repaint();
}

void StepButton::setEmphasised (bool e)       { if (emphasised != e) { emphasised = e; repaint(); } }
void StepButton::setLook (Look l)             { if (look != l) { look = l; repaint(); } }
void StepButton::setShowsGrip (bool g)        { if (grip != g) { grip = g; repaint(); } }

void StepButton::setProgress (float p)
{
    if (std::abs (progress - p) > 0.001f)
    {
        progress = p;
        repaint();
    }
}

void StepButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    using namespace juce;
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool enabled = isEnabled();
    const bool hot = enabled && highlighted;

    if (! enabled)
        g.beginTransparencyLayer (0.55f);

    Colour fill, outline, titleColour, subColour, badgeFill, iconColour;

    if (look == Look::Recording)
    {
        fill = Colours::record.withAlpha (hot ? 0.24f : 0.16f);   // tint laid over the raised surface
        outline = Colours::record;
        titleColour = Colours::text;
        subColour = Colours::text.withAlpha (0.8f);
        badgeFill = Colours::record;
        iconColour = Colours::text;
    }
    else if (emphasised && enabled)
    {
        fill = hot ? Colours::accentHover : Colours::accent;
        outline = fill;
        titleColour = Colours::onAccent;
        subColour = Colours::onAccent.withAlpha (0.78f);
        badgeFill = Colours::onAccent.withAlpha (0.14f);
        iconColour = Colours::onAccent;
    }
    else
    {
        fill = hot ? Colours::raisedHover : Colours::raised;
        outline = Colours::borderStrong;
        titleColour = Colours::text;
        subColour = Colours::textDim;
        badgeFill = Colours::background;
        iconColour = Colours::accent;
    }

    if (down)
        fill = fill.darker (0.12f);

    g.setColour (look == Look::Recording ? Colours::raised : fill);
    g.fillRoundedRectangle (r, Metrics::radius);
    if (look == Look::Recording)
    {
        g.setColour (fill);
        g.fillRoundedRectangle (r, Metrics::radius);
    }
    g.setColour (outline);
    g.drawRoundedRectangle (r, Metrics::radius, 1.0f);

    // Analysis progress fills the button from the left, behind the text.
    if (progress >= 0.0f)
    {
        auto bar = r.reduced (1.0f).withWidth ((r.getWidth() - 2.0f) * jlimit (0.0f, 1.0f, progress));
        g.saveState();
        g.reduceClipRegion (bar.toNearestInt());
        // On the accent fill a darker band reads as progress; on a neutral button a tinted one.
        g.setColour (emphasised ? Colours::onAccent.withAlpha (0.16f) : Colours::accent.withAlpha (0.22f));
        g.fillRoundedRectangle (r.reduced (1.0f), Metrics::radius - 1.0f);
        g.restoreState();
    }

    auto content = r.reduced (12.0f, 0.0f);
    const float badge = jmin (36.0f, r.getHeight() - 20.0f);
    auto badgeArea = content.removeFromLeft (badge).withSizeKeepingCentre (badge, badge);
    g.setColour (badgeFill);
    g.fillEllipse (badgeArea);
    drawIcon (g, icon, badgeArea.reduced (badge * 0.22f), iconColour);
    content.removeFromLeft (12.0f);

    if (grip)
    {
        auto gripArea = content.removeFromRight (18.0f);
        drawIcon (g, Icon::Grip, gripArea.withSizeKeepingCentre (18.0f, 22.0f),
                  emphasised && enabled ? Colours::onAccent.withAlpha (0.65f) : Colours::textFaint);
        content.removeFromRight (6.0f);
    }

    // Step number + title on one line, subtitle beneath.
    const auto titleFont = font (16.0f, true);
    const auto subFont = font (13.0f);
    const float blockH = 20.0f + 17.0f;
    auto textArea = content.withSizeKeepingCentre (content.getWidth(), blockH);

    auto titleRow = textArea.removeFromTop (20.0f);
    const String numberText = String (number);
    g.setFont (font (12.0f, true));
    const float numW = textWidth (g.getCurrentFont(), numberText) + 10.0f;
    auto numArea = titleRow.removeFromLeft (numW).withSizeKeepingCentre (numW, 16.0f);
    g.setColour (titleColour.withAlpha (0.16f));
    g.fillRoundedRectangle (numArea, 8.0f);
    g.setColour (titleColour.withAlpha (0.9f));
    g.drawText (numberText, numArea, Justification::centred, false);
    titleRow.removeFromLeft (7.0f);

    g.setColour (titleColour);
    g.setFont (titleFont);
    g.drawFittedText (title, titleRow.toNearestInt(), Justification::centredLeft, 1, 0.85f);

    g.setColour (subColour);
    g.setFont (subFont);
    g.drawFittedText (subtitle, textArea.toNearestInt(), Justification::centredLeft, 1, 0.85f);

    if (! enabled)
        g.endTransparencyLayer();

    if (hasKeyboardFocus (false))
        drawFocusRing (g, r.expanded (0.5f), Metrics::radius);
}

void StepButton::mouseDown (const juce::MouseEvent& e)
{
    dragged = false;
    juce::Button::mouseDown (e);
}

void StepButton::mouseDrag (const juce::MouseEvent& e)
{
    juce::Button::mouseDrag (e);

    if (! dragged && onDragOut != nullptr && isEnabled() && e.getDistanceFromDragStart() > 6)
    {
        dragged = true;
        setState (juce::Button::buttonNormal);
        onDragOut();
    }
}

//==============================================================================
IconButton::IconButton (const juce::String& name, Icon i, const juce::String& t)
    : juce::Button (name), icon (i), text (t)
{
    setTitle (name);
    setMouseClickGrabsKeyboardFocus (false);
    setWantsKeyboardFocus (true);
}

void IconButton::mouseDown (const juce::MouseEvent& e)
{
    dragged = false;
    juce::Button::mouseDown (e);
}

void IconButton::mouseDrag (const juce::MouseEvent& e)
{
    juce::Button::mouseDrag (e);
    if (! dragged && onDragOut != nullptr && isEnabled() && e.getDistanceFromDragStart() > 6)
    {
        dragged = true;
        setState (juce::Button::buttonNormal);
        onDragOut();
    }
}

void IconButton::setIcon (Icon i)
{
    if (icon != i)
    {
        icon = i;
        repaint();
    }
}

int IconButton::getIdealWidth (int height) const
{
    if (text.isEmpty())
        return height;
    return height + (int) std::ceil (textWidth (font (14.0f, true), text)) + 8;
}

void IconButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool enabled = isEnabled();
    const bool on = getToggleState();

    if (on || (enabled && (highlighted || down)))
    {
        // A toggled-on tool is shown by its accent icon and a faint wash, not a heavy box.
        g.setColour (on ? Colours::accent.withAlpha (down ? 0.18f : (highlighted ? 0.14f : 0.08f))
                        : (down ? Colours::border : Colours::raisedHover));
        g.fillRoundedRectangle (r, Metrics::radiusSm);
    }

    auto base = on ? Colours::accent : iconColour.value_or (Colours::text);
    if (! enabled)
        base = Colours::textFaint.withAlpha (0.55f);

    const float iconSize = juce::jmin (20.0f, r.getHeight() - 10.0f);
    auto iconArea = r.removeFromLeft (r.getHeight()).withSizeKeepingCentre (iconSize, iconSize);
    if (text.isEmpty())
        iconArea = getLocalBounds().toFloat().withSizeKeepingCentre (iconSize, iconSize);

    drawIcon (g, icon, iconArea, base);

    if (text.isNotEmpty())
    {
        g.setColour (enabled ? (on ? Colours::accent : Colours::text) : Colours::textFaint);
        g.setFont (font (14.0f, true));
        g.drawFittedText (text, r.withTrimmedRight (8.0f).toNearestInt(), juce::Justification::centredLeft, 1);
    }

    if (hasKeyboardFocus (false))
        drawFocusRing (g, getLocalBounds().toFloat(), Metrics::radiusSm);
}

//==============================================================================
class SegmentedControl::Segment : public juce::Button
{
public:
    Segment (SegmentedControl& o, int i, const juce::String& label, std::optional<Icon> ic)
        : juce::Button (label), owner (o), index (i), icon (ic)
    {
        setTitle (label);
        setClickingTogglesState (false);
        setMouseClickGrabsKeyboardFocus (false);
        setWantsKeyboardFocus (true);
        setRadioGroupId (0);
        onClick = [this] { owner.select (index); };
    }

    int idealWidth() const
    {
        return (int) std::ceil (textWidth (font (owner.fontHeight, true), getName())) + (icon ? 34 : 0) + 24;
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (3.0f);
        const bool segOn = getToggleState();

        if (segOn)
        {
            g.setColour (juce::Colour (0xff2e3440));
            g.fillRoundedRectangle (r, Metrics::radiusSm - 1.0f);
            g.setColour (Colours::borderStrong.brighter (0.15f));
            g.drawRoundedRectangle (r, Metrics::radiusSm - 1.0f, 1.0f);
        }
        else if (highlighted || down)
        {
            g.setColour (Colours::raisedHover.withAlpha (0.7f));
            g.fillRoundedRectangle (r, Metrics::radiusSm - 1.0f);
        }

        const auto f = font (owner.fontHeight, segOn);
        const float tw = textWidth (f, getName());
        const float iconSize = icon ? 18.0f : 0.0f;
        const float gapW = icon ? 8.0f : 0.0f;
        const float total = juce::jmin (r.getWidth() - 12.0f, iconSize + gapW + tw);
        auto content = r.withSizeKeepingCentre (total, r.getHeight());

        if (icon)
        {
            drawIcon (g, *icon, content.removeFromLeft (iconSize).withSizeKeepingCentre (iconSize, iconSize),
                      segOn ? Colours::accent : Colours::textDim);
            content.removeFromLeft (gapW);
        }

        g.setColour (segOn ? Colours::text : (isEnabled() ? Colours::textDim : Colours::textFaint));
        g.setFont (f);
        g.drawFittedText (getName(), content.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);

        if (hasKeyboardFocus (false))
            drawFocusRing (g, r.expanded (2.0f), Metrics::radiusSm);
    }

private:
    SegmentedControl& owner;
    int index;
    std::optional<Icon> icon;
};

SegmentedControl::SegmentedControl (juce::RangedAudioParameter& param, const juce::StringArray& labels,
                                    std::vector<Icon> icons, float fh)
    : fontHeight (fh)
{
    setTitle (param.getName (64));
    setFocusContainerType (juce::Component::FocusContainerType::focusContainer);

    for (int i = 0; i < labels.size(); ++i)
    {
        std::optional<Icon> ic;
        if ((size_t) i < icons.size())
            ic = icons[(size_t) i];
        addAndMakeVisible (segments.add (new Segment (*this, i, labels[i], ic)));
    }

    attachment = std::make_unique<juce::ParameterAttachment> (param, [this] (float v)
    {
        selected = juce::jlimit (0, segments.size() - 1, juce::roundToInt (v));
        for (int i = 0; i < segments.size(); ++i)
            segments[i]->setToggleState (i == selected, juce::dontSendNotification);
        repaint();
    });
    attachment->sendInitialUpdate();
}

SegmentedControl::~SegmentedControl() = default;

void SegmentedControl::setSegmentTooltip (int index, const juce::String& tip)
{
    if (auto* s = segments[index])
        s->setTooltip (tip);
}

int SegmentedControl::getIdealWidth() const
{
    int w = 6;
    for (auto* s : segments)
        w += s->idealWidth();
    return w;
}

void SegmentedControl::select (int index)
{
    if (attachment != nullptr)
        attachment->setValueAsCompleteGesture ((float) index);
}

void SegmentedControl::resized()
{
    auto r = getLocalBounds().reduced (1);
    if (segments.isEmpty())
        return;

    // Share space in proportion to each label's natural width so long names never truncate first.
    int ideal = 0;
    for (auto* s : segments)
        ideal += s->idealWidth();

    const float scale = (float) r.getWidth() / (float) juce::jmax (1, ideal);
    float x = (float) r.getX();
    for (int i = 0; i < segments.size(); ++i)
    {
        const float w = (float) segments[i]->idealWidth() * scale;
        const int x0 = juce::roundToInt (x);
        const int x1 = i == segments.size() - 1 ? r.getRight() : juce::roundToInt (x + w);
        segments[i]->setBounds (x0, r.getY(), x1 - x0, r.getHeight());
        x += w;
    }
}

void SegmentedControl::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (Colours::background);
    g.fillRoundedRectangle (r, Metrics::radiusSm + 1.0f);
    g.setColour (Colours::border);
    g.drawRoundedRectangle (r, Metrics::radiusSm + 1.0f, 1.0f);
}

//==============================================================================
LevelMeter::LevelMeter()
{
    setTitle ("Input level");
    setTooltip ("Input level. Aim for the middle; the light on the right turns red if the input clips (click it to reset).");
}

void LevelMeter::setLevel (float l)
{
    l = std::isfinite (l) ? juce::jmax (0.0f, l) : 0.0f;
    if (std::abs (l - level) > 0.001f)
    {
        level = l;
        repaint();
    }
}

void LevelMeter::setClipped (bool c)
{
    if (c != clipped)
    {
        clipped = c;
        repaint();
    }
}

juce::Rectangle<float> LevelMeter::clipLightBounds() const
{
    auto r = getLocalBounds().toFloat();
    return r.removeFromRight (12.0f).withSizeKeepingCentre (10.0f, 10.0f);
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    r.removeFromRight (18.0f);
    auto bar = r.withSizeKeepingCentre (r.getWidth(), 8.0f);

    g.setColour (Colours::background);
    g.fillRoundedRectangle (bar, 4.0f);
    g.setColour (Colours::border);
    g.drawRoundedRectangle (bar.reduced (0.5f), 4.0f, 1.0f);

    auto toFrac = [] (float db) { return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f); };
    const float db = juce::Decibels::gainToDecibels (level, -60.0f);
    const float frac = toFrac (db);

    if (frac > 0.0f)
    {
        auto fillArea = bar.reduced (1.0f);
        const float w = fillArea.getWidth();
        const float warnX = fillArea.getX() + w * toFrac (-9.0f);
        const float hotX  = fillArea.getX() + w * toFrac (-2.0f);
        const float endX  = fillArea.getX() + w * frac;

        g.saveState();
        g.reduceClipRegion (fillArea.withRight (endX).toNearestInt());
        g.setColour (Colours::accent);
        g.fillRoundedRectangle (fillArea, 3.0f);
        g.setColour (Colours::warning);
        g.fillRect (fillArea.withLeft (warnX));
        g.setColour (Colours::record);
        g.fillRect (fillArea.withLeft (hotX));
        g.restoreState();
    }

    // -24 / -12 / -6 dB ticks help people aim for a healthy level.
    g.setColour (Colours::surface.withAlpha (0.9f));
    for (float tickDb : { -24.0f, -12.0f, -6.0f })
    {
        const float x = bar.getX() + bar.getWidth() * toFrac (tickDb);
        g.fillRect (x, bar.getY() + 1.0f, 1.0f, bar.getHeight() - 2.0f);
    }

    const auto light = clipLightBounds();
    g.setColour (clipped ? Colours::record : Colours::border);
    g.fillEllipse (light);
    if (clipped)
    {
        g.setColour (Colours::record.withAlpha (0.35f));
        g.drawEllipse (light.expanded (2.0f), 2.0f);
    }
}

void LevelMeter::mouseUp (const juce::MouseEvent& e)
{
    if (clipLightBounds().expanded (6.0f).contains (e.position) && onClipLightClicked)
        onClipLightClicked();
}

//==============================================================================
LabelledSlider::LabelledSlider (const juce::String& l, const juce::String& tooltip) : label (l)
{
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setTooltip (tooltip);
    slider.setTitle (l);
    slider.setMouseDragSensitivity (300);
    slider.setScrollWheelEnabled (false);   // the panel scrolls; avoid changing values by accident
    slider.onValueChange = [this] { repaint(); };
    addAndMakeVisible (slider);
}

void LabelledSlider::attach (juce::AudioProcessorValueTreeState& state, const juce::String& id)
{
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, slider);
    if (auto* p = state.getParameter (id))
        slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
}

void LabelledSlider::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (22);
    slider.setBounds (r.withSizeKeepingCentre (r.getWidth(), 24));
}

void LabelledSlider::paint (juce::Graphics& g)
{
    auto top = getLocalBounds().removeFromTop (22);
    const float alpha = isEnabled() ? 1.0f : 0.45f;
    const auto valueText = valueOverride.isNotEmpty() ? valueOverride : slider.getTextFromValue (slider.getValue());

    g.setFont (font (13.0f));
    const int vw = (int) std::ceil (textWidth (g.getCurrentFont(), valueText)) + 4;
    g.setColour (Colours::textDim.withMultipliedAlpha (alpha));
    g.drawText (valueText, top.removeFromRight (vw), juce::Justification::centredRight, false);

    g.setColour (Colours::text.withMultipliedAlpha (alpha));
    g.setFont (font (14.0f));
    g.drawFittedText (label, top.withTrimmedRight (6), juce::Justification::centredLeft, 1, 0.9f);
}

//==============================================================================
LabelledCombo::LabelledCombo (const juce::String& l, const juce::String& tooltip) : label (l)
{
    combo.setTooltip (tooltip);
    combo.setTitle (l);
    addAndMakeVisible (combo);
}

void LabelledCombo::attach (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::StringArray& items)
{
    combo.addItemList (items, 1);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, id, combo);
}

void LabelledCombo::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (22);
    combo.setBounds (r.removeFromTop (30));
}

void LabelledCombo::paint (juce::Graphics& g)
{
    g.setColour (Colours::text.withMultipliedAlpha (isEnabled() ? 1.0f : 0.45f));
    g.setFont (font (14.0f));
    g.drawFittedText (label, getLocalBounds().removeFromTop (22), juce::Justification::centredLeft, 1, 0.9f);
}

//==============================================================================
StepperRow::StepperRow (const juce::String& l, const juce::String& tooltip, juce::RangedAudioParameter& p)
    : label (l), parameter (p), minus ("Decrease " + l, Icon::Minus), plus ("Increase " + l, Icon::Plus)
{
    setTitle (l);
    minus.setTooltip (tooltip);
    plus.setTooltip (tooltip);
    minus.onClick = [this] { step (-1); };
    plus.onClick = [this] { step (1); };
    addAndMakeVisible (minus);
    addAndMakeVisible (plus);

    attachment = std::make_unique<juce::ParameterAttachment> (parameter, [this] (float v)
    {
        value = v;
        const auto range = parameter.getNormalisableRange();
        minus.setEnabled (v > range.start);
        plus.setEnabled (v < range.end);
        repaint();
    });
    attachment->sendInitialUpdate();
}

StepperRow::~StepperRow() = default;

void StepperRow::step (int delta)
{
    const auto range = parameter.getNormalisableRange();
    attachment->setValueAsCompleteGesture (juce::jlimit (range.start, range.end, value + (float) delta));
}

void StepperRow::resized()
{
    auto r = getLocalBounds();
    auto controls = r.removeFromRight (28 + 52 + 28).withSizeKeepingCentre (28 + 52 + 28, 28);
    minus.setBounds (controls.removeFromLeft (28));
    plus.setBounds (controls.removeFromRight (28));
}

void StepperRow::paint (juce::Graphics& g)
{
    auto r = getLocalBounds();
    auto controls = r.removeFromRight (28 + 52 + 28).withSizeKeepingCentre (28 + 52 + 28, 28);

    g.setColour (Colours::text);
    g.setFont (font (14.0f));
    g.drawFittedText (label, r, juce::Justification::centredLeft, 1, 0.9f);

    auto valueArea = controls.reduced (28, 0).toFloat();
    g.setColour (Colours::background);
    g.fillRoundedRectangle (valueArea, 4.0f);

    const int v = juce::roundToInt (value);
    const juce::String text = v == 0 ? juce::String ("0") : (v > 0 ? "+" + juce::String (v) : juce::String (v));
    g.setColour (v == 0 ? Colours::textDim : Colours::text);
    g.setFont (font (14.0f, true));
    g.drawText (text, valueArea, juce::Justification::centred, false);
}

} // namespace humscribe::ui

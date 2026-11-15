#include "SetupGuide.h"

#include "Theme.h"

namespace humscribe::ui
{

SetupGuide::SetupGuide (SessionSource& s) : source (s)
{
    setTitle ("Setup guide");
    setWantsKeyboardFocus (true);
    setFocusContainerType (juce::Component::FocusContainerType::focusContainer);

    audioSettings.setTooltip ("Choose your microphone and sound card");
    audioSettings.onClick = [] { standalone::showAudioSettings(); };
    addChildComponent (audioSettings);

    skip.setTooltip ("Close this guide. You can open it again with the ? button.");
    skip.onClick = [this] { finish(); };
    addAndMakeVisible (skip);

    start.getProperties().set ("primary", true);
    start.onClick = [this] { finish(); };
    addAndMakeVisible (start);

    addAndMakeVisible (meter);
    restart();
}

void SetupGuide::restart()
{
    loudestSeen = 0.0f;
    openedMs = juce::Time::getMillisecondCounterHiRes();
    if (! source.getAiStatus().checked)
        source.processor.checkAiAsync();
    updateLive();
}

void SetupGuide::finish()
{
    source.processor.markFirstRunDone();
    if (onFinished)
        onFinished();
}

bool SetupGuide::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        finish();
        return true;
    }
    return false;
}

void SetupGuide::setStep (int index, Status status, const juce::String& title, const juce::String& detail)
{
    auto& s = steps[(size_t) index];
    if (s.status != status || s.title != title || s.detail != detail)
    {
        s = { title, detail, status };
        repaint (stepRow (index));
    }
}

void SetupGuide::updateLive()
{
    // 1. System
    const bool is64 = sizeof (void*) == 8 && juce::SystemStats::isOperatingSystem64Bit();
    setStep (0, is64 ? Status::Ok : Status::Failed, "Computer",
             juce::SystemStats::getOperatingSystemName() + (is64 ? ", 64-bit." : ". HumScribe needs a 64-bit system."));

    // 2. AI engine
    const auto ai = source.getAiStatus();
    if (! ai.checked)
        setStep (1, Status::Pending, "AI engine", "Checking the AI engine...");
    else if (ai.available)
        setStep (1, Status::Ok, "AI engine", "Ready. Instrument and Audio Import modes use it for chords and melodies.");
    else
        setStep (1, Status::Warning, "AI engine",
                 "Not available" + (ai.detail.isNotEmpty() ? " (" + ai.detail.trimCharactersAtEnd (".") + ")" : juce::String())
                     + ". Voice & Humming and Drums still work. Reinstalling HumScribe usually fixes this.");

    // 3. Audio input
    const bool standaloneApp = source.isStandalone();
    audioSettings.setVisible (standaloneApp);
    if (standaloneApp)
    {
        const auto device = source.getInputDeviceName();
        if (device.isNotEmpty())
            setStep (2, Status::Ok, "Audio input",
                     "Listening to \"" + device + "\". If that is not your microphone, change it in Audio settings.");
        else
            setStep (2, Status::Failed, "Audio input",
                     "No input is selected. Click Audio settings and choose your microphone under Input.");
    }
    else
    {
        setStep (2, Status::Info, "Audio input",
                 "HumScribe listens to the track it is on. In FL Studio, load it on a Mixer insert and pick your "
                 "microphone in that insert's input menu (top right of the Mixer).");
    }

    // 4. Input test
    const float level = source.getInputLevel();
    loudestSeen = juce::jmax (loudestSeen, std::isfinite (level) ? level : 0.0f);
    meter.setLevel (level);
    const bool heard = source.hasInputSignal() || loudestSeen > 0.03f;
    const double elapsed = (juce::Time::getMillisecondCounterHiRes() - openedMs) / 1000.0;

    if (heard)
        setStep (3, Status::Ok, "Input test", "Sound is arriving. You're ready to record.");
    else if (elapsed < 10.0)
        setStep (3, Status::Pending, "Input test", "Hum or tap the microphone. The meter should move.");
    else if (standaloneApp)
        setStep (3, Status::Failed, "Input test",
                 "No sound yet. Check the microphone is plugged in and not muted. On Windows also allow access: "
                 "Settings > Privacy & security > Microphone > Let desktop apps access your microphone.");
    else
        setStep (3, Status::Failed, "Input test",
                 "No sound yet. Make sure audio reaches this track: pick your microphone as the insert's input, "
                 "and check the DAW's audio device settings.");

    const bool allGood = steps[0].status == Status::Ok && steps[2].status != Status::Failed && heard;
    start.setButtonText (allGood ? "Start" : "Start anyway");

    // Animate the "checking" spinners.
    spinnerPhase = (spinnerPhase + 1) % 1000;
    for (int i = 0; i < (int) steps.size(); ++i)
        if (steps[(size_t) i].status == Status::Pending)
            repaint (stepRow (i).withWidth (48));
}

juce::Rectangle<int> SetupGuide::stepRow (int index) const
{
    const int h = stepsArea.getHeight() / (int) steps.size();
    return { stepsArea.getX(), stepsArea.getY() + index * h, stepsArea.getWidth(), h };
}

void SetupGuide::resized()
{
    const int w = juce::jmin (640, getWidth() - 32);
    const int h = juce::jmin (540, getHeight() - 32);
    card = juce::Rectangle<int> (w, h).withCentre (getLocalBounds().getCentre());

    auto c = card.reduced (28, 24);
    c.removeFromTop (70);                       // title + subtitle
    auto footer = c.removeFromBottom (44);
    c.removeFromBottom (12);
    stepsArea = c;

    start.setBounds (footer.removeFromRight (150).withSizeKeepingCentre (150, 38));
    skip.setBounds (footer.removeFromLeft (120).withSizeKeepingCentre (120, 38));

    audioSettings.setBounds (stepRow (2).removeFromRight (150).withSizeKeepingCentre (150, 32));
    meter.setBounds (stepRow (3).removeFromRight (150).withSizeKeepingCentre (150, 16));
}

void SetupGuide::paint (juce::Graphics& g)
{
    g.fillAll (Colours::background.withAlpha (0.82f));

    auto cf = card.toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (cf.translated (0.0f, 6.0f).expanded (2.0f), 16.0f);
    g.setColour (Colours::surface);
    g.fillRoundedRectangle (cf, 14.0f);
    g.setColour (Colours::borderStrong);
    g.drawRoundedRectangle (cf.reduced (0.5f), 14.0f, 1.0f);

    auto c = card.reduced (28, 24);
    auto head = c.removeFromTop (70);
    g.setColour (Colours::text);
    g.setFont (font (22.0f, true));
    g.drawText ("Welcome to HumScribe", head.removeFromTop (34), juce::Justification::centredLeft, false);
    g.setColour (Colours::textDim);
    g.setFont (font (14.0f));
    g.drawText ("A quick check that everything works. It takes less than a minute.",
                head.removeFromTop (22), juce::Justification::centredLeft, false);

    for (int i = 0; i < (int) steps.size(); ++i)
    {
        const auto& step = steps[(size_t) i];
        auto row = stepRow (i);

        if (i > 0)
        {
            g.setColour (Colours::border);
            g.fillRect (row.getX(), row.getY(), row.getWidth(), 1);
        }

        auto iconArea = row.removeFromLeft (48).toFloat().withSizeKeepingCentre (30.0f, 30.0f);
        juce::Colour col;
        Icon icon = Icon::Info;
        switch (step.status)
        {
            case Status::Ok:      col = Colours::success; icon = Icon::Check; break;
            case Status::Warning: col = Colours::warning; icon = Icon::Warning; break;
            case Status::Failed:  col = Colours::error;   icon = Icon::Close; break;
            case Status::Info:    col = Colours::textDim; icon = Icon::Info; break;
            case Status::Pending: col = Colours::accent;  break;
        }

        g.setColour (col.withAlpha (0.14f));
        g.fillEllipse (iconArea);
        if (step.status == Status::Pending)
        {
            juce::Path arc;
            const float a = (float) spinnerPhase * 0.35f;
            arc.addCentredArc (iconArea.getCentreX(), iconArea.getCentreY(), 8.0f, 8.0f, 0.0f, a, a + 4.2f, true);
            g.setColour (col);
            g.strokePath (arc, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        else
        {
            drawIcon (g, icon, iconArea.reduced (7.0f), col);
        }

        const bool hasAction = (i == 2 && audioSettings.isVisible()) || i == 3;
        auto text = row.withTrimmedLeft (8).withTrimmedRight (hasAction ? 166 : 0);
        juce::AttributedString as;
        as.append (step.title + "\n", font (15.0f, true), Colours::text);
        as.append (step.detail, font (13.5f), Colours::textDim);
        as.setLineSpacing (2.0f);
        juce::TextLayout tl;
        tl.createLayout (as, (float) text.getWidth());
        const float th = juce::jmin ((float) text.getHeight(), tl.getHeight());
        tl.draw (g, text.toFloat().withSizeKeepingCentre ((float) text.getWidth(), th));
    }

    g.setColour (Colours::textFaint);
    g.setFont (font (13.0f));
    g.drawText ("Reopen any time with the ? button.", skip.getBounds().withX (skip.getRight() + 12).withWidth (260),
                juce::Justification::centredLeft, false);
}

} // namespace humscribe::ui

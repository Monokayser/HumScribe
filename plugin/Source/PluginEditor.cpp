#include "PluginEditor.h"

#include <algorithm>
#include "ui/StandaloneAccess.h"

namespace humscribe
{

using namespace ui;

namespace
{
    // The maximum is large enough for full screen on a 4K display at 100 % scaling.
    constexpr int kMinW = 820, kMinH = 540, kMaxW = 3840, kMaxH = 2160;
    constexpr int kDefaultW = 980, kDefaultH = 640;
    constexpr int kChevronW = 22;

    juce::String formatClock (double seconds, bool tenths = true)
    {
        seconds = juce::jmax (0.0, seconds);
        const int m = (int) (seconds / 60.0);
        const double s = seconds - m * 60.0;
        return juce::String (m) + ":" + (tenths ? juce::String (s, 1).paddedLeft ('0', 4)
                                                : juce::String ((int) s).paddedLeft ('0', 2));
    }

    juce::String gridName (int quantizeIndex)
    {
        // Snapping uses 1/16 when quantize is Off (see getGridSeconds()).
        return quantizeIndex <= 0 ? juce::String ("1/16") : quantizeNames()[quantizeIndex];
    }
}

//==============================================================================
HumScribeEditor::HumScribeEditor (HumScribeProcessor& p, std::unique_ptr<SessionSource> s)
    : juce::AudioProcessorEditor (p),
      processor (p),
      sourceHolder (s != nullptr ? std::move (s) : std::make_unique<SessionSource> (p)),
      source (*sourceHolder),
      modeSwitch (*p.apvts.getParameter (ParamID::mode), inputModeNames(),
                  { Icon::Mic, Icon::Drum, Icon::Piano, Icon::Folder }),
      pianoRoll (p, source),
      advancedPanel (source, pianoRoll),
      setupGuide (source)
{
    setLookAndFeel (&lookAndFeel);
    setTitle ("HumScribe");
    setWantsKeyboardFocus (true);

    // Header
    modeSwitch.setSegmentTooltip (0, "Hum, sing or whistle one melody line");
    modeSwitch.setSegmentTooltip (1, "Beatbox or tap rhythms; becomes General MIDI drums");
    modeSwitch.setSegmentTooltip (2, "Piano, guitar, synth and other pitched instruments, chords included (AI)");
    modeSwitch.setSegmentTooltip (3, "Turn an audio file into MIDI");
    addAndMakeVisible (modeSwitch);

    fullScreenButton.onClick = [this] { setFullScreen (! fullScreen); };
    addAndMakeVisible (fullScreenButton);
    updateFullScreenButton();

    helpButton.setTooltip ("Open the setup guide (audio input, AI engine, input test)");
    helpButton.onClick = [this] { setSetupGuideVisible (true); };
    addAndMakeVisible (helpButton);

    advancedButton.setTooltip ("Show or hide detection, timing, pitch and playback settings");
    advancedButton.onClick = [this] { setAdvancedOpen (! advancedOpen); };
    addAndMakeVisible (advancedButton);

    // Workflow
    recordButton.onClick = [this] { recordClicked(); };
    analyzeButton.onClick = [this] { analyzeClicked(); };
    exportButton.onClick = [this] { exportClicked(); };
    exportButton.onDragOut = [this] { exportDragged(); };
    exportButton.setShowsGrip (true);
    exportButton.setTooltip ("Drag this button into your DAW (playlist, piano roll or a track) to drop the notes there, "
                             "or click it to save a .mid file.");
    analyzeButton.setTooltip ("Find the notes in the audio. You can cancel while it runs.");
    for (auto* b : { &recordButton, &analyzeButton, &exportButton })
        addAndMakeVisible (b);

    dismissButton.setTooltip ("Dismiss this message");
    dismissButton.onClick = [this]
    {
        processor.clearStatusMessage();
        uiMessage.clear();
        updateStatus();
    };
    addChildComponent (dismissButton);

    // Toolbar
    playButton.setTooltip ("Play or stop (Space)");
    playButton.onClick = [this] { togglePlayback(); };
    undoButton.onClick = [this] { undo(); };
    redoButton.onClick = [this] { redo(); };
    fitButton.setTooltip ("Zoom to fit all notes (F)");
    fitButton.onClick = [this] { pianoRoll.zoomToFit(); };
    followButton.setTooltip ("Scroll with the playhead during playback");
    followButton.setClickingTogglesState (true);
    followButton.setToggleState (true, juce::dontSendNotification);
    followButton.onClick = [this] { pianoRoll.setFollowPlayhead (followButton.getToggleState()); };
    meter.onClipLightClicked = [this] { clipUntil = 0.0; meter.setClipped (false); };
    for (auto* c : std::initializer_list<juce::Component*> { &playButton, &undoButton, &redoButton, &fitButton, &followButton, &meter })
        addAndMakeVisible (c);

    soundBox.addItemList (instrumentNames(), 1);
    soundBox.setTooltip ("The sound HumScribe plays your notes with. Exported MIDI also asks for a matching General MIDI instrument.");
    soundBox.setTitle ("Note sound");
    soundAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (processor.apvts, ParamID::instrument, soundBox);
    addAndMakeVisible (soundBox);

    notesMuteButton.setTooltip ("Mute or unmute all notes during playback (the recording keeps playing). "
                                "To mute single notes, select them and press M.");
    notesMuteButton.onClick = [this]
    {
        if (auto* param = processor.apvts.getParameter (ParamID::playNotes))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->getValue() > 0.5f ? 0.0f : 1.0f);
            param->endChangeGesture();
        }
        updateToolbarToggles();
    };
    addAndMakeVisible (notesMuteButton);

    dragNotesButton.setTooltip ("Drag this into FL Studio's piano roll (or any DAW) to drop only the selected notes. "
                                "Click it to copy them instead (Ctrl+C), then Ctrl+V pastes inside HumScribe.");
    dragNotesButton.onDragOut = [this] { pianoRoll.dragSelectionOut (&dragNotesButton); };
    dragNotesButton.onClick = [this]
    {
        if (! dragNotesButton.lastGestureWasDrag())
            pianoRoll.copySelection (false);
    };
    addAndMakeVisible (dragNotesButton);

    pianoRoll.onSelectionChanged = [this]
    {
        advancedPanel.selectionChanged();
        updateToolbarToggles();
    };
    pianoRoll.onHint = [this] (const juce::String& text) { showUiMessage (text, StatusKind::Info, 2.5); };
    addAndMakeVisible (pianoRoll);

    addChildComponent (layersBar);
    addChildComponent (tracksView);

    advancedPanel.onClose = [this] { setAdvancedOpen (false); };
    addChildComponent (advancedPanel);

    setupGuide.onFinished = [this] { setSetupGuideVisible (false); };
    addChildComponent (setupGuide);

    processor.addChangeListener (this);
    processor.getDocument().addChangeListener (this);

    lastState = source.getSessionState();

    // Standalone app: JUCE mutes the microphone by default ("feedback loop" protection), which
    // would make Record capture silence. Our own Monitor input is off by default there.
    if (processor.isStandalone())
        standalone::unmuteInput();

    // Restore the user's window size and panel state.
    const int w = juce::jlimit (kMinW, kMaxW, (int) processor.getUiPreference ("windowWidth", kDefaultW));
    const int h = juce::jlimit (kMinH, kMaxH, (int) processor.getUiPreference ("windowHeight", kDefaultH));
    setResizable (true, true);
    setResizeLimits (kMinW, kMinH, kMaxW, kMaxH);
    setSize (w, h);
    setAdvancedOpen ((bool) processor.getUiPreference ("advancedOpen", false));

    if (source.isFirstRun())
        setSetupGuideVisible (true);

    refreshNow();
    pianoRoll.zoomToFit();
    startTimerHz (30);
}

HumScribeEditor::~HumScribeEditor()
{
    stopTimer();
    processor.removeChangeListener (this);
    processor.getDocument().removeChangeListener (this);
    setLookAndFeel (nullptr);
}

//==============================================================================
void HumScribeEditor::resized()
{
    using namespace Metrics;
    auto r = getLocalBounds();

    // Header: wordmark | mode switch | help + Advanced
    headerArea = r.removeFromTop (headerH);
    {
        auto h = headerArea.reduced (gutter, 0);
        h.removeFromLeft (150);   // wordmark
        const bool wide = getWidth() >= 940;
        advancedButton.setText (wide ? "Advanced" : juce::String());
        const int advW = advancedButton.getIdealWidth (36);
        advancedButton.setBounds (h.removeFromRight (advW).withSizeKeepingCentre (advW, 36));
        h.removeFromRight (gap);
        helpButton.setBounds (h.removeFromRight (36).withSizeKeepingCentre (36, 36));
        h.removeFromRight (4);
        fullScreenButton.setBounds (h.removeFromRight (36).withSizeKeepingCentre (36, 36));
        h.removeFromRight (gutter);
        const int modeW = juce::jmin (h.getWidth(), juce::jmax (modeSwitch.getIdealWidth(), 520));
        modeSwitch.setBounds (h.withSizeKeepingCentre (modeW, 40).withX (h.getX() + (h.getWidth() - modeW) / 2));
    }

    r.removeFromTop (12);
    workflowArea = r.removeFromTop (workflowH).reduced (gutter, 0);
    {
        auto w = workflowArea;
        const int bw = (w.getWidth() - 2 * kChevronW) / 3;
        recordButton.setBounds (w.removeFromLeft (bw));
        chevronAreas[0] = w.removeFromLeft (kChevronW);
        analyzeButton.setBounds (w.removeFromLeft (bw));
        chevronAreas[1] = w.removeFromLeft (kChevronW);
        exportButton.setBounds (w);
    }

    r.removeFromTop (6);
    statusArea = r.removeFromTop (statusH).reduced (gutter, 0);
    dismissButton.setBounds (statusArea.withLeft (statusArea.getRight() - 28).withSizeKeepingCentre (26, 26));
    r.removeFromTop (6);

    layersBar.setVisible (layersBar.hasLayers());
    if (layersBar.hasLayers())
    {
        layersArea = r.removeFromTop (34).reduced (gutter, 0);
        layersBar.setBounds (layersArea);
        r.removeFromTop (6);
    }
    else
    {
        layersArea = {};
    }

    // Content: piano-roll card, plus the Advanced panel on the right when open.
    contentArea = r.withTrimmedBottom (gutter).reduced (gutter, 0);
    auto content = contentArea;
    if (advancedOpen)
    {
        advancedPanel.setBounds (content.removeFromRight (panelW));
        content.removeFromRight (gap + 4);
    }
    contentArea = content;

    toolbarArea = content.removeFromTop (toolbarH).reduced (8, 0);
    {
        auto t = toolbarArea;
        playButton.setBounds (t.removeFromLeft (32).withSizeKeepingCentre (32, 32));
        t.removeFromLeft (8);
        timeArea = t.removeFromLeft (128);
        t.removeFromLeft (4);
        undoButton.setBounds (t.removeFromLeft (32).withSizeKeepingCentre (32, 32));
        redoButton.setBounds (t.removeFromLeft (32).withSizeKeepingCentre (32, 32));
        t.removeFromLeft (8);
        fitButton.setBounds (t.removeFromLeft (32).withSizeKeepingCentre (32, 32));
        followButton.setBounds (t.removeFromLeft (32).withSizeKeepingCentre (32, 32));
        t.removeFromLeft (12);

        // Sound picker, notes mute and drag-selection. When the toolbar is narrow (small window with
        // the Advanced panel open) the drag button loses its text, then the sound picker moves out of
        // the toolbar (it is also in Advanced > Playback), then the meter caption goes.
        const int meterMinW = 84, meterLabelW = 48;
        const bool roomy = t.getWidth() >= 560;
        dragNotesButton.setText (roomy ? "Drag notes" : juce::String());
        const int dragW = dragNotesButton.getIdealWidth (32);
        const int soundW = roomy ? 150 : 124;
        const int fixedRight = 32 + 4 + dragW + 12 + meterMinW + 12;
        const bool showSound = t.getWidth() >= fixedRight + meterLabelW + soundW + 4;
        const bool showMeterLabel = t.getWidth() >= fixedRight + meterLabelW + (showSound ? soundW + 4 : 0);

        soundBox.setVisible (showSound);
        if (showSound)
        {
            soundBox.setBounds (t.removeFromLeft (soundW).withSizeKeepingCentre (soundW, 30));
            t.removeFromLeft (4);
        }
        notesMuteButton.setBounds (t.removeFromLeft (32).withSizeKeepingCentre (32, 32));
        t.removeFromLeft (4);
        dragNotesButton.setBounds (t.removeFromLeft (dragW).withSizeKeepingCentre (dragW, 32));
        t.removeFromLeft (12);

        // The meter always stays; it shrinks first, then the info text gives way.
        // It never grows past the space left, so it cannot stick out of the panel (QA-209).
        const int meterW = juce::jmin (t.getWidth() >= 330 ? 130 : meterMinW, juce::jmax (0, t.getWidth()));
        meter.setBounds (t.removeFromRight (meterW).withSizeKeepingCentre (meterW, 16));
        meterLabelArea = showMeterLabel ? t.removeFromRight (meterLabelW) : juce::Rectangle<int>();
        t.removeFromRight (12);
        infoArea = t;
    }

    pianoRoll.setBounds (content.reduced (1, 0).withTrimmedBottom (1));
    tracksView.setBounds (pianoRoll.getBounds());
    setupGuide.setBounds (getLocalBounds());

    if ((sizeSaveCountdown >= 0 || isVisible()) && ! fullScreen)
        sizeSaveCountdown = 20;   // save the window size once resizing has settled (not the full-screen size)
}

void HumScribeEditor::paint (juce::Graphics& g)
{
    using namespace Metrics;
    g.fillAll (Colours::background);

    // Header bar
    g.setColour (Colours::surface);
    g.fillRect (headerArea);
    g.setColour (Colours::border);
    g.fillRect (headerArea.withTop (headerArea.getBottom() - 1));   // (copy: never mutate layout in paint)

    {
        auto logo = headerArea.reduced (gutter, 0).removeFromLeft (150);
        auto mark = logo.removeFromLeft (30).toFloat().withSizeKeepingCentre (30.0f, 30.0f);
        g.setColour (Colours::accent);
        g.fillRoundedRectangle (mark, 8.0f);
        drawIcon (g, Icon::Note, mark.reduced (6.0f), Colours::onAccent);
        logo.removeFromLeft (10);
        g.setColour (Colours::text);
        g.setFont (font (18.0f, true));
        g.drawText ("HumScribe", logo, juce::Justification::centredLeft, false);
    }

    // Chevrons between the workflow steps make the order obvious.
    for (int i = 0; i < 2; ++i)
    {
        const bool towardsNext = (i == 0 && analyzeButton.isEmphasised()) || (i == 1 && exportButton.isEmphasised());
        drawIcon (g, Icon::ChevronRight, chevronAreas[(size_t) i].toFloat().withSizeKeepingCentre (18.0f, 18.0f),
                  towardsNext ? Colours::accent : Colours::textFaint);
    }

    paintStatus (g);

    // Piano-roll card with its toolbar
    auto card = contentArea.toFloat();
    g.setColour (Colours::surface);
    g.fillRoundedRectangle (card, radius);
    g.setColour (Colours::border);
    g.drawRoundedRectangle (card.reduced (0.5f), radius, 1.0f);
    g.fillRect (contentArea.getX(), contentArea.getY() + toolbarH - 1, contentArea.getWidth(), 1);

    paintToolbar (g);
}

void HumScribeEditor::paintStatus (juce::Graphics& g)
{
    auto r = statusArea;
    Icon icon = Icon::Info;
    juce::Colour colour = Colours::accent;
    switch (status.kind)
    {
        case StatusKind::Info:    icon = Icon::Info;    colour = Colours::accent;  break;
        case StatusKind::Success: icon = Icon::Check;   colour = Colours::success; break;
        case StatusKind::Warning: icon = Icon::Warning; colour = Colours::warning; break;
        case StatusKind::Error:   icon = Icon::Warning; colour = Colours::error;   break;
    }

    if (status.kind == StatusKind::Warning || status.kind == StatusKind::Error)
    {
        g.setColour (colour.withAlpha (0.10f));
        g.fillRoundedRectangle (r.toFloat(), Metrics::radiusSm);
    }

    const bool banner = status.kind == StatusKind::Warning || status.kind == StatusKind::Error;
    r.removeFromLeft (banner ? 8 : 0);   // align the icon with the content edge unless it sits in a banner
    drawIcon (g, icon, r.removeFromLeft (20).toFloat().withSizeKeepingCentre (18.0f, 18.0f), colour);
    r.removeFromLeft (10);
    if (status.dismissible)
        r.removeFromRight (34);

    // Main message in full contrast, the next-step hint after it in a softer tone.
    juce::AttributedString as;
    as.setWordWrap (juce::AttributedString::none);
    as.append (status.text, font (14.0f, status.kind != StatusKind::Info), Colours::text);
    if (status.hint.isNotEmpty())
        as.append ("   " + status.hint, font (14.0f), Colours::textDim);
    juce::TextLayout tl;
    tl.createLayout (as, 10000.0f);

    if (tl.getWidth() <= (float) r.getWidth())
    {
        // TextLayout draws from the top, so centre it on the icon's line explicitly.
        tl.draw (g, r.toFloat().withSizeKeepingCentre ((float) r.getWidth(), tl.getHeight()));
    }
    else
    {
        // Too long for one line: keep the main message, shrink/ellipsise as needed.
        g.setColour (Colours::text);
        g.setFont (font (14.0f, status.kind != StatusKind::Info));
        g.drawFittedText (status.text + (status.hint.isNotEmpty() ? "  " + status.hint : juce::String()),
                          r, juce::Justification::centredLeft, 1, 0.9f);
    }
}

void HumScribeEditor::updateToolbarToggles()
{
    const bool notesOn = processor.apvts.getRawParameterValue (ParamID::playNotes)->load() > 0.5f;
    notesMuteButton.setIcon (notesOn ? ui::Icon::Speaker : ui::Icon::SpeakerOff);
    notesMuteButton.setIconColour (notesOn ? Colours::textDim : Colours::warning);
    notesMuteButton.setTitle (notesOn ? "Mute the notes" : "Unmute the notes");

    const auto selected = pianoRoll.getSelectedNotes();
    dragNotesButton.setEnabled (std::any_of (selected.begin(), selected.end(), [] (const hs::Note& n) { return ! n.muted; }));
    soundBox.setEnabled (processor.getDocument().getKind() != hs::Mode::Drums || processor.getDocument().isEmpty());
}

void HumScribeEditor::paintToolbar (juce::Graphics& g)
{
    g.setColour (Colours::text);
    g.setFont (monoFont (14.0f));
    g.drawText (timeText, timeArea, juce::Justification::centredLeft, false);

    g.setColour (Colours::textDim);
    g.setFont (font (13.0f));
    auto info = infoArea;
    if (legendText.isNotEmpty())
    {
        const int lw = (int) std::ceil (textWidth (font (13.0f), legendText)) + 30;
        if (info.getWidth() > lw + 160)
        {
            auto legend = info.removeFromRight (lw);
            auto sw = legend.removeFromLeft (22).toFloat().withSizeKeepingCentre (16.0f, 12.0f);
            juce::Path outline, dashed;
            outline.addRoundedRectangle (sw, 2.0f);
            const float dashes[] = { 3.0f, 2.0f };
            juce::PathStrokeType (1.5f).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (Colours::warning);
            g.fillPath (dashed);
            legend.removeFromLeft (6);
            g.setColour (Colours::textDim);
            g.drawText (legendText, legend, juce::Justification::centredLeft, false);
            info.removeFromRight (12);
        }
    }
    // Drop the least important parts (take, then tempo) rather than truncating mid-word.
    const juce::String separator (juce::CharPointer_UTF8 ("  \xc2\xb7  "));
    juce::StringArray parts;
    for (auto rest = infoText; rest.isNotEmpty();)
    {
        parts.add (rest.upToFirstOccurrenceOf (separator, false, false));
        rest = rest.fromFirstOccurrenceOf (separator, false, false);
    }
    const auto f = font (13.0f);
    g.setColour (Colours::textDim);
    g.setFont (f);
    while (! parts.isEmpty())
    {
        const auto line = parts.joinIntoString (separator);
        if (textWidth (f, line) <= (float) info.getWidth())
        {
            g.drawText (line, info, juce::Justification::centredRight, false);
            break;
        }
        parts.remove (0);
    }

    g.setColour (Colours::textFaint);
    g.setFont (font (12.0f));
    g.drawText ("Input", meterLabelArea.withTrimmedRight (8), juce::Justification::centredRight, false);
}

void HumScribeEditor::paintOverChildren (juce::Graphics& g)
{
    if (! fileDragOver)
        return;

    auto r = getLocalBounds().toFloat().reduced (8.0f);
    g.setColour (Colours::background.withAlpha (0.78f));
    g.fillRoundedRectangle (r, 12.0f);

    juce::Path outline, dashed;
    outline.addRoundedRectangle (r, 12.0f);
    const float dashes[] = { 8.0f, 6.0f };
    juce::PathStrokeType (2.0f).createDashedStroke (dashed, outline, dashes, 2);
    g.setColour (Colours::accent);
    g.fillPath (dashed);

    auto c = r.withSizeKeepingCentre (420.0f, 120.0f);
    drawIcon (g, Icon::Folder, c.removeFromTop (48.0f).withSizeKeepingCentre (44.0f, 44.0f), Colours::accent);
    g.setColour (Colours::text);
    g.setFont (font (20.0f, true));
    g.drawText ("Drop to import this audio file", c.removeFromTop (34.0f), juce::Justification::centred, false);
    g.setColour (Colours::textDim);
    g.setFont (font (14.0f));
    g.drawText ("It replaces the current recording and notes.", c, juce::Justification::centredTop, false);
}

//==============================================================================
void HumScribeEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refreshNow();
}

void HumScribeEditor::timerCallback()
{
    refreshNow();

    if (fullScreen)
        sizeSaveCountdown = -1;
    if (sizeSaveCountdown > 0 && --sizeSaveCountdown == 0)
    {
        processor.setUiPreference ("windowWidth", getWidth());
        processor.setUiPreference ("windowHeight", getHeight());
        sizeSaveCountdown = -1;
    }
}

void HumScribeEditor::refreshNow()
{
    const auto state = source.getSessionState();

    // Clip light: latch for a few seconds so a short clip is not missed.
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (source.consumeInputClipFlag())
        clipUntil = now + 3000.0;
    meter.setLevel (source.getInputLevel());
    meter.setClipped (now < clipUntil);

    pianoRoll.updateLive();   // first, so a fit below sees the current audio length
    updateToolbarToggles();

    const bool hadLayers = layersBar.hasLayers();
    layersBar.refresh();
    if (layersBar.hasLayers() != hadLayers)
        resized();

    // "All tracks" replaces the piano roll with one lane per track.
    const bool allTracks = processor.isShowingAllLayers();
    if (tracksView.isVisible() != allTracks)
    {
        tracksView.setVisible (allTracks);
        pianoRoll.setVisible (! allTracks);
    }
    if (allTracks)
    {
        tracksView.refresh();
        tracksView.updateLive();
    }

    if (state != lastState)
    {
        if ((lastState == SessionState::Analyzing && state == SessionState::HasNotes)
            || (lastState == SessionState::Recording && state == SessionState::HasAudio))
            pianoRoll.zoomToFit();   // show the whole take / all new notes
        lastState = state;
    }

    updateWorkflow();
    updateToolbar();
    updateEmptyState();
    updateStatus();

    if (advancedOpen)
        advancedPanel.updateLive();
    if (setupGuide.isVisible())
        setupGuide.updateLive();
}

void HumScribeEditor::updateWorkflow()
{
    const auto state = source.getSessionState();
    const auto mode = processor.getInputMode();
    const bool recording = state == SessionState::Recording;
    const bool analyzing = state == SessionState::Analyzing;
    const bool hasAudio = source.hasAudio();
    const bool hasNotes = ! processor.getDocument().isEmpty();
    const bool import = mode == InputMode::Import;

    // 1. Record / Open file
    if (recording)
    {
        recordButton.setContent (Icon::Stop, "Stop", "Recording  " + formatClock (source.getAudioLengthSeconds()));
        recordButton.setLook (StepButton::Look::Recording);
        recordButton.setTooltip ("Stop recording");
    }
    else if (import)
    {
        recordButton.setContent (Icon::Folder, "Open file...", "or drop audio anywhere");
        recordButton.setLook (StepButton::Look::Normal);
        recordButton.setTooltip ("Choose an audio file (WAV, AIFF, FLAC, OGG, MP3)");
    }
    else
    {
        static const char* subtitles[] = { "Hum, sing or whistle", "Beatbox or tap a beat", "Play your instrument", "" };
        recordButton.setContent (Icon::Record, hasAudio ? "Record again" : "Record", subtitles[(int) mode]);
        recordButton.setLook (StepButton::Look::Normal);
        recordButton.setTooltip (processor.isStandalone() ? "Record from your microphone"
                                                          : "Record the audio arriving on this track");
    }
    recordButton.setEnabled (! analyzing);
    recordButton.setEmphasised (! recording && ! analyzing && ! hasAudio && ! hasNotes);

    // 2. Analyze
    if (analyzing)
    {
        const float progress = source.getAnalysisProgress();
        const auto stage = processor.getAnalysisStageText();
        analyzeButton.setContent (Icon::Cancel, (stage.startsWith ("Separating") ? "Separating " : "Analyzing ")
                                                    + juce::String (juce::roundToInt (progress * 100.0f)) + " %",
                                  stage.isNotEmpty() ? stage + " - click to cancel" : juce::String ("Click to cancel"));
        analyzeButton.setProgress (progress);
        analyzeButton.setTooltip ("Cancel the analysis");
    }
    else
    {
        const bool layered = processor.isLayerSeparationSelected() && processor.isSeparationAvailable();
        analyzeButton.setContent (Icon::Analyze, state == SessionState::HasNotes ? "Analyze again" : "Analyze",
                                  ! hasAudio ? "Record or open audio first"
                                             : (layered ? "Split into layers, find notes" : "Turn audio into notes"));
        analyzeButton.setProgress (-1.0f);
        analyzeButton.setTooltip ("Find the notes in the audio. You can cancel while it runs.");
    }
    analyzeButton.setEnabled (analyzing || (hasAudio && ! recording));
    analyzeButton.setEmphasised (analyzing || (state == SessionState::HasAudio));

    // 3. Export MIDI
    exportButton.setContent (Icon::Export, "Export MIDI", hasNotes ? "Drag to DAW, click to save" : "Notes appear here first");
    exportButton.setEnabled (hasNotes && ! recording && ! analyzing);
    exportButton.setEmphasised (hasNotes && ! recording && ! analyzing && state != SessionState::HasAudio);

    modeSwitch.setEnabled (! recording && ! analyzing);
    repaint (chevronAreas[0]);
    repaint (chevronAreas[1]);
}

void HumScribeEditor::updateToolbar()
{
    auto& doc = processor.getDocument();
    const bool playing = source.isPlaying();
    const bool canPlay = source.hasAudio() || ! doc.isEmpty();

    playButton.setIcon (playing ? Icon::Stop : Icon::Play);
    playButton.setTitle (playing ? "Stop" : "Play");
    playButton.setEnabled (canPlay && ! source.isRecording());

    undoButton.setEnabled (doc.canUndo());
    redoButton.setEnabled (doc.canRedo());
    undoButton.setTooltip (doc.canUndo() ? "Undo " + doc.getUndoName() + " (Ctrl+Z)" : juce::String ("Nothing to undo"));
    redoButton.setTooltip (doc.canRedo() ? "Redo " + doc.getRedoName() + " (Ctrl+Y)" : juce::String ("Nothing to redo"));
    fitButton.setEnabled (canPlay || source.isRecording());

    const double length = source.getAudioLengthSeconds();
    const double total = juce::jmax (length, source.getTimelineLengthSeconds());
    const auto newTime = formatClock (source.getPlayheadSeconds()) + " / " + formatClock (total);

    const int q = juce::roundToInt (processor.apvts.getRawParameterValue (ParamID::quantize)->load());
    const double bpm = source.getEffectiveTempo();
    const juce::String separator (juce::CharPointer_UTF8 ("  \xc2\xb7  "));   // middle dot
    juce::String newInfo;
    if (source.hasAudio())
    {
        const auto name = source.getAudioSourceName();
        // Recordings say "Take", imports show the file name.
        const bool recorded = name.isEmpty() || name == "Recording";
        newInfo << (recorded ? juce::String ("Take") : name) << " " << formatClock (length) << separator;
    }
    newInfo << juce::String (bpm, bpm == std::round (bpm) ? 0 : 1) << " BPM" << separator << "Grid " << gridName (q);

    const auto newLegend = doc.getKind() == hs::Mode::Drums && ! doc.isEmpty() ? juce::String ("Unsure hit: please check")
                                                                                 : juce::String();

    if (newTime != timeText || newInfo != infoText || newLegend != legendText)
    {
        timeText = newTime;
        infoText = newInfo;
        legendText = newLegend;
        repaint (toolbarArea);
    }
}

void HumScribeEditor::updateEmptyState()
{
    const auto state = source.getSessionState();
    const auto mode = processor.getInputMode();

    if (state == SessionState::Recording)
        pianoRoll.setEmptyState (Icon::Record, "Recording...", "Your take appears in the waveform above. Press Stop when you're done.",
                                 Colours::record);
    else if (state == SessionState::Analyzing)
    {
        const auto stage = processor.getAnalysisStageText();
        if (stage.isNotEmpty())
            pianoRoll.setEmptyState (Icon::Analyze, stage + "...",
                                     "Splitting the song into vocals, drums, bass, piano and other, then finding the notes of each. "
                                     "This takes about a minute for a 3-minute song. You can cancel.");
        else
            pianoRoll.setEmptyState (Icon::Analyze, "Finding notes...", "This usually takes a few seconds. You can keep this window open or cancel.");
    }
    else if (state == SessionState::HasAudio)
        pianoRoll.setEmptyState (Icon::Analyze, "Ready to analyze",
                                 "Press Analyze to turn your " + formatClock (source.getAudioLengthSeconds(), false)
                                     + " of audio into notes.");
    else if (state == SessionState::HasNotes)
        pianoRoll.setEmptyState (Icon::Info, "No notes found",
                                 mode == InputMode::Drums ? "Try raising Sensitivity in Advanced, or record again with sharper, louder hits."
                                                          : "Try raising Sensitivity in Advanced, or record again a little louder and closer to the mic.");
    else
    {
        switch (mode)
        {
            case InputMode::Voice:
                pianoRoll.setEmptyState (Icon::Mic, "Hum, sing or whistle a melody",
                                         "Press Record, perform your idea, then press Stop. HumScribe turns it into notes "
                                         "you can edit and drag into your DAW.");
                break;
            case InputMode::Drums:
                pianoRoll.setEmptyState (Icon::Drum, "Beatbox or tap a rhythm",
                                         "Press Record and make kick, snare and hi-hat sounds with your mouth or on a table. "
                                         "Hits HumScribe is unsure about get a dashed outline so you can check them.");
                break;
            case InputMode::Instrument:
                pianoRoll.setEmptyState (Icon::Piano, "Play an instrument",
                                         "Record piano, guitar, bass or synth - chords work too. The AI engine finds the notes.");
                break;
            case InputMode::Import:
                pianoRoll.setEmptyState (Icon::Folder, "Bring in an audio file",
                                         "Click Open file... or drop a WAV, AIFF, FLAC, OGG or MP3 anywhere in this window. "
                                         "Tell HumScribe what the file contains under Advanced > Import content.");
                break;
        }
    }
}

HumScribeEditor::Status HumScribeEditor::computeStatus() const
{
    Status s;
    const auto state = source.getSessionState();
    const auto mode = processor.getInputMode();
    const auto& doc = processor.getDocument();
    const auto msg = source.getStatusMessage();

    // The hint always names the next step.
    switch (state)
    {
        case SessionState::Empty:
            if (! doc.isEmpty())
                s.hint = "Drag Export MIDI into your DAW, or click it to save a .mid file.";
            else if (mode == InputMode::Import)
                s.hint = "Step 1: click Open file... or drop an audio file anywhere in this window.";
            else if (mode == InputMode::Drums)
                s.hint = "Step 1: press Record and beatbox or tap a rhythm.";
            else if (mode == InputMode::Instrument)
                s.hint = "Step 1: press Record and play your instrument.";
            else
                s.hint = "Step 1: press Record and hum, sing or whistle your melody.";
            break;
        case SessionState::Recording:
            s.hint = "Recording - press Stop when you're done.";
            break;
        case SessionState::HasAudio:
            s.hint = "Step 2: press Analyze to turn the audio into notes.";
            break;
        case SessionState::Analyzing:
        {
            const auto stage = processor.getAnalysisStageText();
            s.hint = (stage.isNotEmpty() ? stage : juce::String ("Finding notes")) + " ("
                     + juce::String (juce::roundToInt (source.getAnalysisProgress() * 100.0f))
                     + " %). Click the button again to cancel.";
        }
            break;
        case SessionState::HasNotes:
            s.hint = doc.isEmpty() ? "No notes were found. Raise Sensitivity under Advanced, or record again."
                                   : "Step 3: drag Export MIDI into your DAW, or click it to save. Edit notes first if you like.";
            break;
    }

    // Recording in a DAW that is not processing plugins (transport stopped): say exactly what to do.
    if (state == SessionState::Recording && source.isWaitingForHostAudio())
    {
        s.kind = StatusKind::Warning;
        s.text = "Waiting for audio from your DAW.";
        s.hint = "Press Play in your DAW now: it only sends audio to HumScribe while it plays. "
                 "For a live microphone, arm the track or turn on its input monitoring.";
        return s;
    }

    // While recording, warn early when nothing is arriving.
    if (state == SessionState::Recording && ! source.hasInputSignal()
        && source.getAudioLengthSeconds() >= 2.0)
    {
        s.kind = StatusKind::Warning;
        s.text = "No sound is arriving.";
        s.hint = source.isStandalone()
                   ? "Check that your microphone is plugged in, not muted, and selected in the setup guide (? button)."
                   : "Check that this track receives your microphone (mixer insert input) and is not muted.";
        return s;
    }

    const double now = juce::Time::getMillisecondCounterHiRes();
    if (uiMessage.isNotEmpty() && now < uiMessageUntil)
    {
        s.text = uiMessage;
        s.kind = uiMessageKind;
        s.dismissible = true;
        if (uiMessageKind == StatusKind::Error || uiMessageKind == StatusKind::Warning)
            s.hint.clear();
        return s;
    }

    if (msg.text.isNotEmpty())
    {
        s.text = msg.text;
        s.kind = msg.isError ? StatusKind::Error : StatusKind::Info;
        s.dismissible = true;
        if (msg.isError)
            s.hint.clear();   // the message already says what to do
        return s;
    }

    s.text = s.hint;
    s.hint.clear();
    return s;
}

void HumScribeEditor::updateStatus()
{
    const auto s = computeStatus();
    if (s != status)
    {
        status = s;
        dismissButton.setVisible (status.dismissible);
        repaint (statusArea.expanded (2));
    }
}

void HumScribeEditor::showUiMessage (const juce::String& text, StatusKind kind, double seconds)
{
    uiMessage = text;
    uiMessageKind = kind;
    uiMessageUntil = juce::Time::getMillisecondCounterHiRes() + seconds * 1000.0;
    updateStatus();
}

//==============================================================================
void HumScribeEditor::recordClicked()
{
    if (processor.getInputMode() == InputMode::Import && ! source.isRecording())
    {
        openFileChooser();
        return;
    }

    if (source.isRecording())
    {
        processor.stopRecording();
    }
    else
    {
        if (source.isPlaying())
            processor.stopPlayback();
        processor.startRecording();
    }
    refreshNow();
}

void HumScribeEditor::analyzeClicked()
{
    if (source.isAnalyzing())
        processor.cancelAnalysis();
    else
        processor.startAnalysis();
    refreshNow();
}

void HumScribeEditor::exportClicked()
{
    if (exportButton.lastGestureWasDrag() || processor.getDocument().isEmpty())
        return;

    const auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                           .getChildFile (processor.getSuggestedMidiName() + ".mid");
    fileChooser = std::make_unique<juce::FileChooser> ("Save MIDI file", start, "*.mid");
    juce::Component::SafePointer<HumScribeEditor> safe (this);
    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe] (const juce::FileChooser& fc)
    {
        if (safe == nullptr)
            return;
        auto file = fc.getResult();
        if (file == juce::File())
            return;
        if (! file.hasFileExtension ("mid;midi"))
            file = file.withFileExtension ("mid");

        const auto result = safe->processor.exportMidi (file);
        if (result.wasOk())
            safe->showUiMessage ("Saved " + file.getFileName() + ".", StatusKind::Success);
        else
            safe->showUiMessage ("Could not save the MIDI file: " + result.getErrorMessage(), StatusKind::Error, 8.0);
    });
}

void HumScribeEditor::exportDragged()
{
    const auto file = processor.createTempMidiFile();
    if (! file.existsAsFile())
    {
        refreshNow();   // the processor's status message explains why
        return;
    }

    juce::Component::SafePointer<HumScribeEditor> safe (this);
    const bool started = juce::DragAndDropContainer::performExternalDragDropOfFiles (
        { file.getFullPathName() }, false, &exportButton,
        [safe] { if (safe) safe->showUiMessage ("MIDI dragged out. Look for the notes in your DAW.", StatusKind::Success, 4.0); });

    if (! started)
        showUiMessage ("Dragging is not available here. Click Export MIDI to save a file instead.", StatusKind::Warning);
}

void HumScribeEditor::openFileChooser()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Open an audio file",
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       HumScribeProcessor::getImportWildcard());
    juce::Component::SafePointer<HumScribeEditor> safe (this);
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
    {
        if (safe != nullptr && fc.getResult().existsAsFile())
            safe->importFile (fc.getResult());
    });
}

void HumScribeEditor::importFile (const juce::File& file)
{
    if (source.isRecording())
        processor.stopRecording();
    processor.loadAudioFile (file);   // sets the status message on failure
    refreshNow();
    pianoRoll.zoomToFit();
}

void HumScribeEditor::togglePlayback()
{
    if (source.isPlaying())
        processor.stopPlayback();
    else if (! source.isRecording())
        processor.startPlayback();
    refreshNow();
}

void HumScribeEditor::undo()
{
    if (processor.getDocument().undo())
        refreshNow();
}

void HumScribeEditor::redo()
{
    if (processor.getDocument().redo())
        refreshNow();
}

//==============================================================================
void HumScribeEditor::setFullScreen (bool shouldBeFullScreen)
{
    if (shouldBeFullScreen == fullScreen)
        return;

    auto& desktop = juce::Desktop::getInstance();
    auto* top = getTopLevelComponent();

    if (processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone && top != nullptr && top != this)
    {
        // The app window covers the whole monitor, taskbar included; Esc or F11 leaves.
        desktop.setKioskModeComponent (shouldBeFullScreen ? top : nullptr, false);
        fullScreen = desktop.getKioskModeComponent() == top;
    }
    else
    {
        // Inside a DAW the host owns the window frame, so the editor grows to fill the screen it is
        // on (leaving room for the host's title bar) and goes back to its previous size after.
        if (shouldBeFullScreen)
        {
            sizeBeforeFullScreen = getLocalBounds();
            const auto* display = desktop.getDisplays().getDisplayForRect (getScreenBounds());
            const auto area = display != nullptr ? display->userBounds.toNearestInt() : juce::Rectangle<int> (0, 0, 1920, 1040);
            setSize (juce::jlimit (kMinW, kMaxW, area.getWidth() - 16), juce::jlimit (kMinH, kMaxH, area.getHeight() - 64));
        }
        else if (! sizeBeforeFullScreen.isEmpty())
        {
            setSize (sizeBeforeFullScreen.getWidth(), sizeBeforeFullScreen.getHeight());
        }
        fullScreen = shouldBeFullScreen;
    }

    updateFullScreenButton();
    grabKeyboardFocus();   // so Esc and F11 work straight away
}

void HumScribeEditor::updateFullScreenButton()
{
    fullScreenButton.setIcon (fullScreen ? ui::Icon::ExitFullScreen : ui::Icon::FullScreen);
    fullScreenButton.setTooltip (fullScreen ? "Exit full screen (F11 or Esc)" : "Full screen (F11)");
    fullScreenButton.setTitle (fullScreen ? "Exit full screen" : "Full screen");
}

//==============================================================================
bool HumScribeEditor::keyPressed (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();

    if (code == juce::KeyPress::F11Key && ! mods.isAnyModifierKeyDown())
    {
        setFullScreen (! fullScreen);
        return true;
    }

    if (setupGuide.isVisible())
        return setupGuide.keyPressed (key);

    if (code == juce::KeyPress::escapeKey && fullScreen)
    {
        setFullScreen (false);
        return true;
    }

    if (code == juce::KeyPress::spaceKey && ! mods.isAnyModifierKeyDown())
    {
        togglePlayback();
        return true;
    }

    if (mods.isCommandDown() && (code == 'Z' || code == 'z'))
    {
        if (mods.isShiftDown())
            redo();
        else
            undo();
        return true;
    }

    if (mods.isCommandDown() && (code == 'Y' || code == 'y'))
    {
        redo();
        return true;
    }

    // Editing keys work even when the piano roll does not have focus.
    if (! pianoRoll.hasKeyboardFocus (true))
        return pianoRoll.keyPressed (key);

    return false;
}

//==============================================================================
bool HumScribeEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (HumScribeProcessor::isSupportedAudioFile (juce::File (f)))
            return true;
    return false;
}

void HumScribeEditor::fileDragEnter (const juce::StringArray&, int, int)
{
    fileDragOver = true;
    repaint();
}

void HumScribeEditor::fileDragExit (const juce::StringArray&)
{
    fileDragOver = false;
    repaint();
}

void HumScribeEditor::filesDropped (const juce::StringArray& files, int, int)
{
    fileDragOver = false;
    repaint();

    for (const auto& f : files)
    {
        const juce::File file (f);
        if (HumScribeProcessor::isSupportedAudioFile (file))
        {
            importFile (file);
            return;
        }
    }
}

//==============================================================================
void HumScribeEditor::setAdvancedOpen (bool shouldBeOpen)
{
    advancedOpen = shouldBeOpen;
    advancedPanel.setVisible (advancedOpen);
    advancedButton.setToggleState (advancedOpen, juce::dontSendNotification);
    if ((bool) processor.getUiPreference ("advancedOpen", false) != advancedOpen)
        processor.setUiPreference ("advancedOpen", advancedOpen);   // only write the settings file on a real change
    resized();
    if (advancedOpen)
        advancedPanel.updateLive();
    repaint();
}

void HumScribeEditor::setSetupGuideVisible (bool shouldShow)
{
    if (shouldShow)
    {
        setupGuide.restart();
        setupGuide.setVisible (true);
        setupGuide.toFront (false);
        if (isShowing())
            setupGuide.grabKeyboardFocus();
    }
    else
    {
        setupGuide.setVisible (false);
    }
}

const StepButton& HumScribeEditor::getStepButton (int index) const
{
    return index == 0 ? recordButton : (index == 1 ? analyzeButton : exportButton);
}

//==============================================================================
juce::AudioProcessorEditor* createHumScribeEditor (HumScribeProcessor& processor)
{
    return new HumScribeEditor (processor);
}

} // namespace humscribe

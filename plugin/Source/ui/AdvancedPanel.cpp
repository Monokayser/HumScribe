#include "AdvancedPanel.h"

#include "Theme.h"

namespace humscribe::ui
{

namespace
{
    constexpr int kPad = 16;
    constexpr int kRowGap = 8;
    constexpr int kSectionGap = 14;
    constexpr int kSectionH = 30;
    constexpr int kToggleH = 30;
}

//==============================================================================
class AdvancedPanel::Content : public juce::Component
{
public:
    Content (SessionSource& s, PianoRoll& r)
        : source (s), roll (r), processor (s.processor), state (s.processor.apvts),
          tempoMode (*state.getParameter (ParamID::tempoMode), juce::StringArray { "Auto", "Manual" }, {}, 13.0f),
          octave ("Octave shift", "Moves every note up or down by whole octaves.", *state.getParameter (ParamID::octave))
    {
        sensitivity.attach (state, ParamID::sensitivity);
        importContent.attach (state, ParamID::importContent, importContentNames());
        minNote.attach (state, ParamID::minNoteMs);
        smoothing.attach (state, ParamID::smoothing);
        quantize.attach (state, ParamID::quantize, quantizeNames());
        quantizeStrength.attach (state, ParamID::quantizeStrength);
        tempo.attach (state, ParamID::tempo);
        key.attach (state, ParamID::scaleKey, keyNames());
        scale.attach (state, ParamID::scaleType, scaleNames());
        previewLevel.attach (state, ParamID::previewLevel);
        noteSound.attach (state, ParamID::instrument, instrumentNames());
        correction.attach (state, ParamID::autoScaleStrength, correctionStrengthNames());

        setupToggle (splitRepeated, ParamID::splitRepeated, "Split repeated notes",
                     "Starts a new note when you re-attack the same pitch (\"da-da-da\"). Turn off to join them.");
        setupToggle (monophonic, ParamID::monophonic, "One note at a time",
                     "Keeps only the strongest note at any moment. Use it for bass lines and solo melodies.");
        setupToggle (monitor, ParamID::monitor, "Monitor input",
                     "Lets you hear the input while recording. Turn off if you hear an echo or feedback.");
        setupToggle (playAudio, ParamID::playAudio, "Play recording", "Plays your recording when you press Play.");
        setupToggle (playNotes, ParamID::playNotes, "Play notes",
                     "Plays the detected notes with the chosen sound when you press Play.");
        setupToggle (autoScale, ParamID::autoScale, "Auto scale correction",
                     "Finds the key of your melody after Analyze and fixes notes that are off the key, as chosen under "
                     "Correction. A Key and Scale you choose yourself always take priority (set Scale to Off to go back "
                     "to automatic). Turn it off to keep every note as sung.");

        useDetected.setTooltip ("Copies the detected key into Key and Scale, so you can adjust it by hand.");
        useDetected.onClick = [this] { processor.applyDetectedScale(); };
        addAndMakeVisible (useDetected);

        quantizeNow.setTooltip ("Moves notes onto the grid using the grid and strength above. Undo with Ctrl+Z.");
        quantizeNow.onClick = [this]
        {
            const auto& sel = roll.getSelection();
            if (sel.empty())
                processor.quantizeNotes (nullptr);
            else
            {
                auto idx = sel;
                processor.quantizeNotes (&idx);
            }
        };
        addAndMakeVisible (quantizeNow);

        tempoMode.setSegmentTooltip (0, "Follows your DAW's tempo, or the tempo found in the audio.");
        tempoMode.setSegmentTooltip (1, "Use the tempo you set below.");
        addAndMakeVisible (tempoMode);
        addAndMakeVisible (octave);

        velocity.slider.setRange (1.0, 127.0, 1.0);
        velocity.slider.onDragStart = [this] { roll.beginVelocityEdit(); };
        velocity.slider.onDragEnd = [this] { roll.endVelocityEdit(); };
        velocity.slider.onValueChange = [this]
        {
            velocity.repaint();
            if (! updatingVelocity)
                roll.setSelectedVelocityLive ((float) velocity.slider.getValue() / 127.0f);
        };

        for (auto* c : std::initializer_list<juce::Component*> { &sensitivity, &importContent, &minNote, &smoothing,
                                                                 &quantize, &quantizeStrength, &tempo, &key, &scale,
                                                                 &previewLevel, &velocity, &noteSound, &correction })
            addAndMakeVisible (c);

        setSize (Metrics::panelW - 10, 10);
        refreshMode (true);
        updateLive();
        selectionChanged();
    }

    void setupToggle (juce::ToggleButton& b, const char* id, const juce::String& text, const juce::String& tip)
    {
        b.setButtonText (text);
        b.setTooltip (tip);
        b.setTitle (text);
        addAndMakeVisible (b);
        toggleAttachments.add (new juce::AudioProcessorValueTreeState::ButtonAttachment (state, id, b));
    }

    void refreshMode (bool force)
    {
        const auto input = processor.getInputMode();
        const auto engine = processor.getEngineMode();
        if (! force && input == shownInput && engine == shownEngine)
            return;

        shownInput = input;
        shownEngine = engine;

        importContent.setVisible (input == InputMode::Import);
        minNote.setVisible (engine != hs::Mode::Drums);
        smoothing.setVisible (engine == hs::Mode::Voice);
        splitRepeated.setVisible (engine == hs::Mode::Voice);
        monophonic.setVisible (engine == hs::Mode::Instrument);

        const bool pitched = engine != hs::Mode::Drums;
        key.setVisible (pitched);
        scale.setVisible (pitched);
        octave.setVisible (pitched);
        autoScale.setVisible (engine == hs::Mode::Voice);   // measured to help on singing only (QA-201)
        correction.setVisible (engine == hs::Mode::Voice);
        useDetected.setVisible (pitched);
        noteSound.setVisible (pitched);

        layout();
    }

    void updateLive()
    {
        refreshMode (false);

        const bool manual = processor.apvts.getRawParameterValue (ParamID::tempoMode)->load() > 0.5f;
        tempo.setEnabled (manual);

        juce::String info;
        if (manual)
            info = "Grid, quantize and MIDI export use this tempo.";
        else if (source.hasHostTempo())
            info = "Auto: following your DAW (" + juce::String (source.getEffectiveTempo(), 1) + " BPM).";
        else if (source.getDetectedTempo() > 0.0)
            info = "Auto: tempo found in the audio (" + juce::String (source.getDetectedTempo(), 1) + " BPM).";
        else
            info = "Auto: no tempo found yet, so 120 BPM is used.";

        if (info != tempoInfo)
        {
            tempoInfo = info;
            repaint (tempoInfoArea);
        }

        // Auto scale correction (Voice mode): show what was detected; manual Key/Scale apply when it
        // is off, and always in Instrument mode.
        const bool manualScale = juce::roundToInt (processor.apvts.getRawParameterValue (ParamID::scaleType)->load()) != 0;
        const bool autoOn = shownEngine == hs::Mode::Voice && ! manualScale
                            && processor.apvts.getRawParameterValue (ParamID::autoScale)->load() > 0.5f;
        const auto detected = processor.getDetectedScale();
        juce::String scaleText;
        if (detected.valid)
        {
            scaleText = "Detected key: " + keyNames()[detected.root] + " " + scaleNames()[detected.scale].toLowerCase()
                      + " (" + juce::String (juce::roundToInt (detected.confidence * 100.0f)) + " % sure)";
            if (autoOn)
            {
                const int strength = juce::roundToInt (processor.apvts.getRawParameterValue (ParamID::autoScaleStrength)->load());
                scaleText += strength == 0 ? ". Quick off-key slips are corrected."
                           : strength == 2 ? ". Every note is moved into this key."
                                           : ". Notes sung out of tune are corrected.";
            }
            else
            {
                scaleText += ".";
            }
        }
        else
        {
            scaleText = processor.hasAnalysis() ? "Not enough different notes to detect a key yet."
                                                : "The key is detected after Analyze.";
        }
        useDetected.setEnabled (detected.valid);   // copies the key into Key/Scale (which then take priority)
        correction.setEnabled (shownEngine == hs::Mode::Voice && ! manualScale
                               && processor.apvts.getRawParameterValue (ParamID::autoScale)->load() > 0.5f);
        if (scaleText != scaleInfo)
        {
            scaleInfo = scaleText;
            repaint (scaleInfoArea);
        }

        const auto quantizeText = roll.getSelection().empty() ? juce::String ("Quantize all notes")
                                                              : juce::String ("Quantize selected notes");
        if (quantizeNow.getButtonText() != quantizeText)
            quantizeNow.setButtonText (quantizeText);
        quantizeNow.setEnabled (! processor.getDocument().isEmpty());
    }

    void selectionChanged()
    {
        const float v = roll.getSelectedVelocity();
        const bool has = v >= 0.0f;
        velocity.setEnabled (has);

        if (! velocity.slider.isMouseButtonDown())
        {
            const juce::ScopedValueSetter<bool> svs (updatingVelocity, true);
            velocity.slider.setValue (has ? juce::jlimit (1.0, 127.0, std::round (v * 127.0)) : 100.0, juce::dontSendNotification);
        }

        const auto n = roll.getSelection().size();
        velocity.setValueTextOverride (has ? juce::String (juce::roundToInt (velocity.slider.getValue()))
                                               + (n > 1 ? "  (" + juce::String ((int) n) + " notes)" : juce::String())
                                           : juce::String ("Select notes first"));
        updateLive();
    }

    int layout()
    {
        const int w = getWidth() - kPad * 2;
        int y = 4;
        sections.clear();

        auto section = [&] (const juce::String& title)
        {
            if (! sections.isEmpty())
                y += kSectionGap;
            sections.add ({ title, y });
            y += kSectionH;
        };
        auto place = [&] (juce::Component& c, int h)
        {
            if (! c.isVisible())
                return;
            c.setBounds (kPad, y, w, h);
            y += h + kRowGap;
        };

        section ("Detection");
        place (sensitivity, LabelledSlider::kHeight);
        place (importContent, LabelledCombo::kHeight);
        place (minNote, LabelledSlider::kHeight);
        place (smoothing, LabelledSlider::kHeight);
        place (splitRepeated, kToggleH);
        place (monophonic, kToggleH);

        section ("Timing");
        place (quantize, LabelledCombo::kHeight);
        place (quantizeStrength, LabelledSlider::kHeight);
        place (quantizeNow, 32);
        y += 6;
        tempoCaptionY = y;
        y += 22;
        place (tempoMode, 32);
        tempoInfoArea = { kPad, y - 4, w, 36 };
        y += 34;
        place (tempo, LabelledSlider::kHeight);

        if (key.isVisible())
        {
            section ("Pitch");
            place (autoScale, kToggleH);
            if (correction.isVisible())
                place (correction, LabelledCombo::kHeight);
            scaleInfoArea = { kPad, y - 4, w, 36 };
            y += 34;
            place (useDetected, 30);
            const int half = (w - kRowGap) / 2;
            key.setBounds (kPad, y, half, LabelledCombo::kHeight);
            scale.setBounds (kPad + half + kRowGap, y, w - half - kRowGap, LabelledCombo::kHeight);
            y += LabelledCombo::kHeight + kRowGap;
            place (octave, StepperRow::kHeight);
        }

        section ("Playback");
        place (noteSound, LabelledCombo::kHeight);
        place (monitor, kToggleH);
        place (playAudio, kToggleH);
        place (playNotes, kToggleH);
        place (previewLevel, LabelledSlider::kHeight);

        section ("Selected notes");
        velocityCaption = y;
        place (velocity, LabelledSlider::kHeight);

        const int total = y + kPad;
        if (getHeight() != total)
            setSize (getWidth(), total);
        repaint();
        return total;
    }

    void resized() override { layout(); }

    void paint (juce::Graphics& g) override
    {
        for (const auto& s : sections)
        {
            auto r = juce::Rectangle<int> (kPad, s.y, getWidth() - kPad * 2, kSectionH);
            if (s.y > 4)
            {
                g.setColour (Colours::border);
                g.fillRect (r.getX(), r.getY() - kSectionGap / 2, r.getWidth(), 1);
            }
            g.setColour (Colours::textFaint);
            g.setFont (font (12.0f, true));
            g.drawText (s.title.toUpperCase(), r, juce::Justification::centredLeft, false);
        }

        g.setColour (Colours::text);
        g.setFont (font (14.0f));
        g.drawText ("Tempo", juce::Rectangle<int> (kPad, tempoCaptionY, getWidth() - kPad * 2, 22),
                    juce::Justification::centredLeft, false);

        g.setColour (Colours::textDim);
        g.setFont (font (13.0f));
        g.drawFittedText (tempoInfo, tempoInfoArea, juce::Justification::centredLeft, 2, 0.95f);
        if (key.isVisible())
            g.drawFittedText (scaleInfo, scaleInfoArea, juce::Justification::centredLeft, 2, 0.95f);
    }

private:
    struct Section { juce::String title; int y; };

    SessionSource& source;
    PianoRoll& roll;
    HumScribeProcessor& processor;
    juce::AudioProcessorValueTreeState& state;

    LabelledSlider sensitivity { "Sensitivity", "How easily sounds become notes. Raise it if notes are missing; lower it if you get extra notes." };
    LabelledCombo importContent { "Import content", "What the imported file contains. This decides which detector is used." };
    LabelledSlider minNote { "Shortest note", "Notes shorter than this are ignored. Raise it to remove little blips." };
    LabelledSlider smoothing { "Pitch smoothing", "Evens out wobbly pitch (vibrato, slides) so a sung note stays one note." };
    juce::ToggleButton splitRepeated, monophonic, monitor, playAudio, playNotes, autoScale;
    juce::TextButton useDetected { "Use detected key" };
    LabelledCombo noteSound { "Note sound", "The instrument HumScribe plays your notes with (also in the toolbar)." };
    LabelledCombo correction { "Correction",
                               "Gentle fixes only quick slips. Smart (recommended) also fixes notes you sang out of tune, using "
                               "how far off they were. Strong moves every note into the key, accidentals included." };
    juce::String scaleInfo;
    juce::Rectangle<int> scaleInfoArea;
    LabelledCombo quantize { "Quantize grid", "The grid notes snap to when you quantize; also the piano-roll snap." };
    LabelledSlider quantizeStrength { "Quantize strength", "100 % moves notes exactly onto the grid; lower keeps some of your timing feel." };
    juce::TextButton quantizeNow { "Quantize all notes" };
    SegmentedControl tempoMode;
    LabelledSlider tempo { "Manual tempo", "The tempo used when Tempo is set to Manual." };
    LabelledCombo key { "Key", "Root note of the scale used to correct pitches." };
    LabelledCombo scale { "Scale", "Moves every note into this scale. Chromatic means no correction." };
    StepperRow octave;
    LabelledSlider previewLevel { "Note preview level", "Volume of the built-in sound that plays notes." };
    LabelledSlider velocity { "Velocity", "How hard the selected notes play (1-127). Ctrl+drag a note does the same." };

    juce::OwnedArray<juce::AudioProcessorValueTreeState::ButtonAttachment> toggleAttachments;
    juce::Array<Section> sections;
    juce::String tempoInfo;
    juce::Rectangle<int> tempoInfoArea;
    int tempoCaptionY = 0, velocityCaption = 0;
    bool updatingVelocity = false;
    InputMode shownInput = InputMode::Voice;
    hs::Mode shownEngine = hs::Mode::Voice;
};

//==============================================================================
AdvancedPanel::AdvancedPanel (SessionSource& s, PianoRoll& roll) : source (s)
{
    setTitle ("Advanced settings");
    setFocusContainerType (juce::Component::FocusContainerType::focusContainer);

    content = std::make_unique<Content> (s, roll);
    viewport.setViewedComponent (content.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (10);
    addAndMakeVisible (viewport);

    closeButton.setTooltip ("Hide the Advanced panel");
    closeButton.onClick = [this] { if (onClose) onClose(); };
    addAndMakeVisible (closeButton);
}

AdvancedPanel::~AdvancedPanel() = default;

void AdvancedPanel::updateLive()       { content->updateLive(); }
void AdvancedPanel::selectionChanged() { content->selectionChanged(); }

void AdvancedPanel::resized()
{
    auto r = getLocalBounds();
    auto header = r.removeFromTop (48);
    closeButton.setBounds (header.removeFromRight (44).withSizeKeepingCentre (30, 30));
    viewport.setBounds (r);
    // Always reserve the scroll bar's width so the layout does not jump when it appears.
    content->setSize (viewport.getWidth() - 10, juce::jmax (1, content->getHeight()));
}

void AdvancedPanel::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (Colours::surface);
    g.fillRoundedRectangle (r, Metrics::radius);
    g.setColour (Colours::border);
    g.drawRoundedRectangle (r.reduced (0.5f), Metrics::radius, 1.0f);

    auto header = getLocalBounds().removeFromTop (48).reduced (kPad, 0);
    drawIcon (g, Icon::Sliders, header.removeFromLeft (20).toFloat().withSizeKeepingCentre (20.0f, 20.0f), Colours::accent);
    header.removeFromLeft (10);
    g.setColour (Colours::text);
    g.setFont (font (16.0f, true));
    g.drawText ("Advanced", header, juce::Justification::centredLeft, false);

    g.setColour (Colours::border);
    g.fillRect (0, 47, getWidth(), 1);
}

} // namespace humscribe::ui

// HumScribe editor: header with the mode switch, the three-step workflow
// (Record / Analyze / Export MIDI), a status line that always says what to do next,
// the piano roll with its toolbar, the collapsible Advanced panel and the setup guide.
#pragma once

#include "PluginProcessor.h"

#include "ui/AdvancedPanel.h"
#include "ui/Controls.h"
#include "ui/LayersBar.h"
#include "ui/TracksView.h"
#include "ui/PianoRoll.h"
#include "ui/SessionSource.h"
#include "ui/SetupGuide.h"
#include "ui/Theme.h"

namespace humscribe
{

class HumScribeEditor : public juce::AudioProcessorEditor,
                        public juce::FileDragAndDropTarget,
                        private juce::ChangeListener,
                        private juce::Timer
{
public:
    /** `source` lets the snapshot tool substitute live values; null = read the processor. */
    explicit HumScribeEditor (HumScribeProcessor&, std::unique_ptr<ui::SessionSource> source = nullptr);
    ~HumScribeEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

    //==========================================================================
    // Used by the headless snapshot tool
    void refreshNow();
    ui::PianoRoll& getPianoRoll() noexcept { return pianoRoll; }
    ui::LayersBar& getLayersBar() noexcept { return layersBar; }
    ui::TracksView& getTracksView() noexcept { return tracksView; }
    void setAdvancedOpen (bool shouldBeOpen);

    /** Full-screen mode. The standalone app covers the whole monitor; inside a DAW the plugin
        window grows to fill the screen it is on (the host owns the window frame). */
    void setFullScreen (bool shouldBeFullScreen);
    bool isFullScreen() const noexcept { return fullScreen; }
    bool isAdvancedOpen() const noexcept { return advancedOpen; }
    void setSetupGuideVisible (bool shouldShow);
    juce::String getStatusText() const { return status.text; }
    const ui::StepButton& getStepButton (int index) const;

private:
    enum class StatusKind { Info, Success, Warning, Error };

    struct Status
    {
        juce::String text, hint;
        StatusKind kind = StatusKind::Info;
        bool dismissible = false;
        bool operator!= (const Status& o) const
        {
            return text != o.text || hint != o.hint || kind != o.kind || dismissible != o.dismissible;
        }
    };

    HumScribeProcessor& processor;
    std::unique_ptr<ui::SessionSource> sourceHolder;
    ui::SessionSource& source;
    ui::HumScribeLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 700 };

    // Header
    ui::SegmentedControl modeSwitch;
    ui::IconButton helpButton { "Setup guide and help", ui::Icon::Help };
    ui::IconButton fullScreenButton { "Full screen", ui::Icon::FullScreen };
    bool fullScreen = false;
    juce::Rectangle<int> sizeBeforeFullScreen;   // plugin mode: the size to go back to
    void updateFullScreenButton();
    ui::IconButton advancedButton { "Advanced settings", ui::Icon::Sliders, "Advanced" };

    // Workflow
    ui::StepButton recordButton { 1, "Record" }, analyzeButton { 2, "Analyze" }, exportButton { 3, "Export MIDI" };

    // Status line
    ui::IconButton dismissButton { "Dismiss message", ui::Icon::Close };

    // Toolbar
    ui::IconButton playButton { "Play", ui::Icon::Play };
    ui::IconButton undoButton { "Undo", ui::Icon::Undo }, redoButton { "Redo", ui::Icon::Redo };
    ui::IconButton fitButton { "Zoom to fit", ui::Icon::FitView }, followButton { "Follow playhead", ui::Icon::Follow };
    ui::LevelMeter meter;
    // Sound of the notes, mute for all notes, and dragging the selected notes out.
    juce::ComboBox soundBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> soundAttachment;
    ui::IconButton notesMuteButton { "Mute the notes", ui::Icon::Speaker };
    ui::IconButton dragNotesButton { "Drag selected notes", ui::Icon::DragOut, "Drag notes" };
    void updateToolbarToggles();

    ui::PianoRoll pianoRoll;
    ui::LayersBar layersBar { processor };
    ui::TracksView tracksView { processor };
    juce::Rectangle<int> layersArea;
    ui::AdvancedPanel advancedPanel;
    ui::SetupGuide setupGuide;

    std::unique_ptr<juce::FileChooser> fileChooser;

    // Layout
    juce::Rectangle<int> headerArea, workflowArea, statusArea, contentArea, toolbarArea, timeArea, infoArea, meterLabelArea;
    std::array<juce::Rectangle<int>, 2> chevronAreas;

    // State
    bool advancedOpen = false;
    bool fileDragOver = false;
    Status status;
    SessionState lastState = SessionState::Empty;
    juce::String uiMessage;
    StatusKind uiMessageKind = StatusKind::Info;
    double uiMessageUntil = 0.0;
    double clipUntil = 0.0;
    juce::String timeText, infoText, legendText;
    int sizeSaveCountdown = -1;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    void updateWorkflow();
    void updateToolbar();
    void updateStatus();
    void updateEmptyState();
    Status computeStatus() const;
    void showUiMessage (const juce::String& text, StatusKind kind, double seconds = 5.0);

    void recordClicked();
    void analyzeClicked();
    void exportClicked();
    void exportDragged();
    void openFileChooser();
    void importFile (const juce::File&);
    void togglePlayback();
    void undo();
    void redo();

    void paintStatus (juce::Graphics&);
    void paintToolbar (juce::Graphics&);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HumScribeEditor)
};

} // namespace humscribe

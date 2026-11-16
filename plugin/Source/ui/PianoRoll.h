// The piano roll: time ruler, waveform strip, keyboard (or drum-lane) strip and the
// editable note grid, all on one shared time axis.
#pragma once

#include "Controls.h"

#include "Icons.h"
#include "PianoRollModel.h"
#include "SessionSource.h"

namespace humscribe::ui
{

class PianoRoll : public juce::Component,
                  private juce::ChangeListener,
                  private juce::ScrollBar::Listener
{
public:
    PianoRoll (HumScribeProcessor&, SessionSource&);
    ~PianoRoll() override;

    /** Called by the editor about 30 times a second: playhead, live recording, follow. */
    void updateLive();

    /** Card shown in the grid while there are no notes. An empty title hides it. */
    void setEmptyState (Icon icon, const juce::String& title, const juce::String& body,
                        std::optional<juce::Colour> iconColour = {});

    void zoomToFit();
    void setFollowPlayhead (bool shouldFollow) { followPlayhead = shouldFollow; }
    bool isFollowingPlayhead() const noexcept { return followPlayhead; }

    //==========================================================================
    // Selection and edits (also used by the Advanced panel and keyboard shortcuts)
    /** Always valid indices into the document: re-syncs first if the document changed since the
        last (asynchronous) change message. Message thread only. */
    const std::vector<int>& getSelection() const
    {
        const_cast<PianoRoll*> (this)->syncSelection();
        return selection;
    }
    void setSelection (std::vector<int> indices);
    void selectAll();
    void clearSelection();
    void deleteSelected();
    /** Moves the selection by semitones (lanes in drum mode) and/or grid steps, as one undo step. */
    void nudgeSelection (int semitones, double seconds);
    /** Marks the selected drum hits as checked (confidence 1). */
    void markSelectionChecked();

    /** Mutes the selection (or unmutes it when every selected note is already muted). Undoable. */
    void toggleMuteSelection();
    /** Copies the selection to HumScribe's clipboard and, as a MIDI file, to the system clipboard. */
    void copySelection (bool cut);
    /** Pastes HumScribe's clipboard at the playhead (snapped to the grid); the pasted notes are selected. */
    void paste();
    bool canPaste() const;
    /** Starts an external drag of the selected notes as a MIDI file (call from a mouse-drag callback). */
    void dragSelectionOut (juce::Component* dragSource);
    std::vector<hs::Note> getSelectedNotes() const;

    /** Average velocity of the selection, or -1 when nothing is selected. */
    float getSelectedVelocity() const;
    void beginVelocityEdit();
    void setSelectedVelocityLive (float velocity);
    void endVelocityEdit();

    std::function<void()> onSelectionChanged;
    /** Lets the editor show an explanation (e.g. "Click Analyze first"). */
    std::function<void (const juce::String&)> onHint;

    //==========================================================================
    // Geometry, exposed for the headless checks
    const TimeAxis& getTimeAxis() const noexcept { return timeAxis; }
    const RowAxis& getRowAxis() const noexcept { return rowAxis; }
    const RowMap& getRowMap() const noexcept { return rows; }
    juce::Rectangle<int> getGridArea() const noexcept { return gridArea; }
    void setView (double startSeconds, double pixelsPerSecond, float rowHeight, float scrollY);

    static constexpr float kUncertainBelow = 0.5f;   // drum hits under this confidence are flagged

    //==========================================================================
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusGained (FocusChangeType) override { repaint(); }
    void focusLost (FocusChangeType) override { repaint(); }

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class DragMode { None, Move, ResizeLeft, ResizeRight, Velocity, RubberBand, Seek, Audition, VelocitySlider };

    struct Drag
    {
        DragMode mode = DragMode::None;
        std::vector<hs::Note> original;
        std::vector<int> indices;          // selected indices into `original`
        int anchor = -1;                   // index into `original`
        juce::Point<float> downPos;
        double downTime = 0.0;
        int downRow = 0;
        bool changed = false;
        bool clickedSelected = false;      // mouse-down on an already selected note
        int lastAuditionPitch = -1;
        std::vector<int> baseSelection;    // rubber band with Shift adds to this
        juce::Rectangle<float> band;
    };

    HumScribeProcessor& processor;
    SessionSource& source;
    IconButton audioMute { "Mute the recording", Icon::Speaker };
    float waveScale = 1.0f;
    NoteDocument& document;

    TimeAxis timeAxis;
    RowAxis rowAxis;
    RowMap rows;
    juce::ScrollBar hScroll { false }, vScroll { true };

    juce::Rectangle<int> keyboardArea, rulerArea, waveArea, gridArea, cornerArea;

    std::vector<int> selection;
    juce::uint64 syncedRevision = ~(juce::uint64) 0;
    std::vector<hs::Note> selectedValues;
    double maxNoteLength = 0.0;
    bool wasEmpty = true;
    hs::Mode lastKind = hs::Mode::Voice;
    Drag drag;
    double newNoteLength = 0.0;            // remembered from the last resize / add
    int hoverRow = -1;
    bool followPlayhead = true;
    bool autoFit = true;   // view was fitted and not changed by the user: refit on resize

    // Live values cached from the session (so repaints are cheap and only happen on change)
    double playhead = 0.0, audioLength = 0.0, timelineLength = 0.0, tempo = 120.0, grid = 0.125;
    bool playing = false, recording = false;

    // Waveform peak cache
    struct PeakCache { double t0 = -1, t1 = -1, length = -1; int bins = 0; std::vector<float> mins, maxs; };
    mutable PeakCache peaks;

    Icon emptyIcon = Icon::Mic;
    juce::String emptyTitle, emptyBody;
    std::optional<juce::Colour> emptyColour;

    // Geometry helpers
    bool isDrums() const noexcept { return rows.isDrums(); }
    double contentEndSeconds() const;
    double visibleSeconds() const;
    void clampView();
    void updateScrollBars();
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void zoomTimeAround (float x, double factor);
    void zoomRowsAround (float y, float factor);
    float minRowHeight() const noexcept { return isDrums() ? 16.0f : 5.0f; }
    float maxRowHeight() const noexcept { return isDrums() ? 44.0f : 32.0f; }

    // Document sync
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void documentChanged();
    void commitSelectionValues();
    void settleDocument();
    void selectionChanged();
    /** Re-syncs with the document if it changed since the last documentChanged() (its change
        message is asynchronous) and drops out-of-range indices. Returns true if a selection remains. */
    bool syncSelection();
    void updateAudioMuteButton();
    bool waveformMuted = false;
    void applyEdit (std::vector<hs::Note> notes, const std::vector<int>& selectedIdx, const juce::String& action);
    void applyLive (std::vector<hs::Note> notes, const std::vector<int>& selectedIdx);

    // Interaction
    void startNoteDrag (const juce::MouseEvent&, Hit hit);
    void updateNoteDrag (const juce::MouseEvent&);
    void addNoteAt (juce::Point<float>);
    void showContextMenu (const juce::MouseEvent&, Hit hit);
    void audition (int pitch, float velocity);
    void seekTo (float x);
    void updateCursor (juce::Point<float>);

    // Painting
    void paintGrid (juce::Graphics&);
    void paintRowsBackground (juce::Graphics&, int firstRow, int lastRow);
    void paintTimeLines (juce::Graphics&, juce::Rectangle<int> area, bool forRuler);
    void paintNotes (juce::Graphics&);
    void paintRuler (juce::Graphics&);
    void paintWaveform (juce::Graphics&);
    void paintKeyboard (juce::Graphics&);
    void paintEmptyState (juce::Graphics&);
    void paintPlayhead (juce::Graphics&);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRoll)
};

} // namespace humscribe::ui

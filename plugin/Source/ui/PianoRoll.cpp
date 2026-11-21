#include "PianoRoll.h"
#include "FileClipboard.h"

#include "Theme.h"

#include <algorithm>
#include <cmath>

namespace humscribe::ui
{

namespace
{
    struct NoteClipboard
    {
        std::vector<hs::Note> notes;   // times relative to the earliest copied note
        hs::Mode kind = hs::Mode::Voice;
    };

    NoteClipboard& noteClipboard()
    {
        static NoteClipboard clipboard;
        return clipboard;
    }
}

namespace
{
    constexpr int kRulerH = 24;
    constexpr int kWaveH = 52;
    constexpr int kScrollW = 10;
    constexpr int kKeyboardPitched = 56;
    constexpr int kKeyboardDrums = 118;
    constexpr double kMinNoteSeconds = 0.02;
    constexpr double kMaxPixelsPerSecond = 1500.0;

    juce::String formatTime (double seconds)
    {
        seconds = juce::jmax (0.0, seconds);
        const int m = (int) (seconds / 60.0);
        return juce::String (m) + ":" + juce::String (seconds - m * 60.0, 1).paddedLeft ('0', 4);
    }
}

//==============================================================================
PianoRoll::PianoRoll (HumScribeProcessor& p, SessionSource& s)
    : processor (p), source (s), document (p.getDocument())
{
    audioMute.setTooltip ("Mute or unmute the recording during playback (the notes keep playing).");
    audioMute.setClickingTogglesState (false);
    audioMute.onClick = [this]
    {
        if (auto* param = processor.apvts.getParameter (ParamID::playAudio))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->getValue() > 0.5f ? 0.0f : 1.0f);
            param->endChangeGesture();
        }
        updateAudioMuteButton();
    };
    addAndMakeVisible (audioMute);

    setTitle ("Piano roll");
    setDescription ("Notes over time. Click to select, drag to move, drag edges to resize, double-click to add, "
                    "Delete removes, arrow keys nudge, Ctrl+wheel zooms.");
    setWantsKeyboardFocus (true);
    setOpaque (true);

    for (auto* sb : { &hScroll, &vScroll })
    {
        sb->setAutoHide (false);
        sb->addListener (this);
        addAndMakeVisible (sb);
    }

    document.addChangeListener (this);
    lastKind = document.getKind();
    if (lastKind == hs::Mode::Drums)
        rows.setDrums (document.getNotes());
    maxNoteLength = longestNote (document.getNotes());
    wasEmpty = document.isEmpty();

    tempo = juce::jmax (1.0, source.getEffectiveTempo());
    grid = source.getGridSeconds();
    audioLength = source.getAudioLengthSeconds();
    timelineLength = source.getTimelineLengthSeconds();
}

PianoRoll::~PianoRoll()
{
    document.removeChangeListener (this);
    if (document.isInGesture())
        document.endGesture ("Edit");
}

//==============================================================================
void PianoRoll::resized()
{
    auto r = getLocalBounds();
    const int kbW = isDrums() ? kKeyboardDrums : kKeyboardPitched;

    auto bottom = r.removeFromBottom (kScrollW);
    auto right = r.removeFromRight (kScrollW);
    juce::ignoreUnused (right);

    auto top = r.removeFromTop (kRulerH + kWaveH);
    cornerArea = top.removeFromLeft (kbW);
    rulerArea = top.removeFromTop (kRulerH);
    waveArea = top;

    keyboardArea = r.removeFromLeft (kbW);
    gridArea = r;

    {
        // "Audio" caption on top, the recording's mute button under it (the corner is narrow).
        auto audioCorner = cornerArea.withTrimmedTop (kRulerH);
        audioCorner.removeFromTop (juce::jmin (20, audioCorner.getHeight() / 2));
        audioMute.setBounds (audioCorner.withSizeKeepingCentre (26, juce::jmin (26, audioCorner.getHeight())));
    }
    updateAudioMuteButton();

    hScroll.setBounds (gridArea.getX(), bottom.getY(), gridArea.getWidth(), kScrollW);
    vScroll.setBounds (gridArea.getRight(), gridArea.getY(), kScrollW, gridArea.getHeight());

    timeAxis.originX = (float) gridArea.getX();
    rowAxis.originY = (float) gridArea.getY();

    if (autoFit)
        zoomToFit();
    else
    {
        clampView();
        updateScrollBars();
    }
}

double PianoRoll::contentEndSeconds() const
{
    double end = juce::jmax (audioLength, timelineLength);
    const auto& notes = document.getNotes();
    if (! notes.empty())
    {
        // Notes are sorted by start; the last end is within maxNoteLength of the last start.
        for (auto it = notes.rbegin(); it != notes.rend(); ++it)
        {
            end = juce::jmax (end, it->end);
            if (it->start + maxNoteLength < end)
                break;
        }
    }
    return end;
}

double PianoRoll::visibleSeconds() const
{
    return timeAxis.secondsForWidth ((float) juce::jmax (1, gridArea.getWidth()));
}

void PianoRoll::clampView()
{
    if (gridArea.isEmpty())
        return;

    const double content = juce::jmax (8.0, contentEndSeconds() * 1.05 + 1.0);
    const double minPps = juce::jmax (0.5, (double) gridArea.getWidth() / juce::jmax (content, 600.0 * 1.05 + 1.0) * 0.98);
    timeAxis.pixelsPerSecond = juce::jlimit (minPps, kMaxPixelsPerSecond, timeAxis.pixelsPerSecond);
    const double maxStart = juce::jmax (0.0, content - visibleSeconds());
    timeAxis.startSeconds = juce::jlimit (0.0, maxStart, timeAxis.startSeconds);

    rowAxis.rowHeight = juce::jlimit (minRowHeight(), maxRowHeight(), rowAxis.rowHeight);
    const float contentH = (float) rows.getNumRows() * rowAxis.rowHeight;
    rowAxis.scrollY = juce::jlimit (0.0f, juce::jmax (0.0f, contentH - (float) gridArea.getHeight()), rowAxis.scrollY);
}

void PianoRoll::updateScrollBars()
{
    const double content = juce::jmax (8.0, contentEndSeconds() * 1.05 + 1.0);
    hScroll.setRangeLimits (0.0, juce::jmax (content, timeAxis.startSeconds + visibleSeconds()), juce::dontSendNotification);
    hScroll.setCurrentRange (timeAxis.startSeconds, visibleSeconds(), juce::dontSendNotification);

    const double contentH = (double) rows.getNumRows() * rowAxis.rowHeight;
    vScroll.setRangeLimits (0.0, juce::jmax (contentH, (double) gridArea.getHeight()), juce::dontSendNotification);
    vScroll.setCurrentRange (rowAxis.scrollY, (double) gridArea.getHeight(), juce::dontSendNotification);
}

void PianoRoll::scrollBarMoved (juce::ScrollBar* bar, double newRangeStart)
{
    autoFit = false;
    if (bar == &hScroll)
        timeAxis.startSeconds = newRangeStart;
    else
        rowAxis.scrollY = (float) newRangeStart;

    clampView();
    repaint();
}

void PianoRoll::setView (double startSeconds, double pixelsPerSecond, float rowHeight, float scrollY)
{
    autoFit = false;
    timeAxis.startSeconds = startSeconds;
    timeAxis.pixelsPerSecond = pixelsPerSecond;
    rowAxis.rowHeight = rowHeight;
    rowAxis.scrollY = scrollY;
    clampView();
    updateScrollBars();
    repaint();
}

void PianoRoll::zoomTimeAround (float x, double factor)
{
    autoFit = false;
    const double t = timeAxis.toSeconds (x);
    timeAxis.pixelsPerSecond *= factor;
    clampView();
    timeAxis.startSeconds = t - (double) (x - timeAxis.originX) / timeAxis.pixelsPerSecond;
    clampView();
    updateScrollBars();
    repaint();
}

void PianoRoll::zoomRowsAround (float y, float factor)
{
    autoFit = false;
    const float contentY = y - rowAxis.originY + rowAxis.scrollY;
    const float row = contentY / rowAxis.rowHeight;
    rowAxis.rowHeight *= factor;
    clampView();
    rowAxis.scrollY = row * rowAxis.rowHeight - (y - rowAxis.originY);
    clampView();
    updateScrollBars();
    repaint();
}

void PianoRoll::zoomToFit()
{
    if (gridArea.isEmpty())
        return;

    autoFit = true;
    const double span = juce::jmax (4.0, contentEndSeconds());
    timeAxis.pixelsPerSecond = (double) gridArea.getWidth() / (span * 1.04);
    timeAxis.startSeconds = 0.0;

    const auto& notes = document.getNotes();
    const float h = (float) gridArea.getHeight();

    if (isDrums())
    {
        rowAxis.rowHeight = h / (float) juce::jmax (1, rows.getNumRows());
        rowAxis.scrollY = 0.0f;
    }
    else
    {
        int lo = 48, hi = 84;   // C3..C6 when there is nothing to fit
        if (! notes.empty())
        {
            lo = 127; hi = 0;
            for (const auto& n : notes)
            {
                lo = juce::jmin (lo, n.pitch);
                hi = juce::jmax (hi, n.pitch);
            }
            lo -= 3;
            hi += 3;
            if (hi - lo < 24)
            {
                const int mid = (lo + hi) / 2;
                lo = mid - 12;
                hi = mid + 12;
            }
        }

        const int span12 = hi - lo + 1;
        rowAxis.rowHeight = juce::jlimit (minRowHeight(), maxRowHeight(), h / (float) span12);
        const float centreRow = (float) rows.rowForPitch (juce::jlimit (0, 127, (lo + hi) / 2)) + 0.5f;
        rowAxis.scrollY = centreRow * rowAxis.rowHeight - h * 0.5f;
    }

    clampView();
    updateScrollBars();
    repaint();
}

//==============================================================================
void PianoRoll::updateLive()
{
    updateAudioMuteButton();

    const double newPlayhead = source.getPlayheadSeconds();
    const bool newPlaying = source.isPlaying();
    const bool newRecording = source.isRecording();
    const double newAudio = source.getAudioLengthSeconds();
    const double newTimeline = source.getTimelineLengthSeconds();
    const double newTempo = juce::jmax (1.0, source.getEffectiveTempo());
    const double newGrid = source.getGridSeconds();

    bool fullRepaint = false;

    if (newTempo != tempo || newGrid != grid)
    {
        tempo = newTempo;
        grid = newGrid;
        fullRepaint = true;
    }

    const bool audioAppeared = audioLength <= 0.0 && newAudio > 0.0 && ! newRecording;
    if (newAudio != audioLength || newTimeline != timelineLength)
    {
        audioLength = newAudio;
        timelineLength = newTimeline;
        if (audioAppeared && document.isEmpty())
            zoomToFit();
        updateScrollBars();
        repaint (waveArea);
    }

    if (newRecording)
    {
        // Keep the whole take in view while it grows.
        const double wanted = juce::jmax (10.0, audioLength * 1.25);
        if (timeAxis.startSeconds > 0.0 || audioLength > timeAxis.toSeconds ((float) gridArea.getRight()) - 0.5)
        {
            timeAxis.startSeconds = 0.0;
            timeAxis.pixelsPerSecond = (double) gridArea.getWidth() / wanted;
            clampView();
            updateScrollBars();
            fullRepaint = true;
        }
        repaint (waveArea);
    }
    recording = newRecording;

    if (newPlayhead != playhead || newPlaying != playing)
    {
        const float oldX = timeAxis.toX (playhead);
        playhead = newPlayhead;
        playing = newPlaying;

        if (playing && followPlayhead && ! gridArea.isEmpty())
        {
            const double vis = visibleSeconds();
            if (playhead < timeAxis.startSeconds || playhead > timeAxis.startSeconds + vis * 0.92)
            {
                timeAxis.startSeconds = playhead - vis * 0.08;
                clampView();
                updateScrollBars();
                fullRepaint = true;
            }
        }

        if (! fullRepaint)
        {
            const float newX = timeAxis.toX (playhead);
            repaint (juce::Rectangle<float> (oldX - 7.0f, 0.0f, 14.0f, (float) getHeight()).toNearestInt());
            repaint (juce::Rectangle<float> (newX - 7.0f, 0.0f, 14.0f, (float) getHeight()).toNearestInt());
        }
    }

    if (fullRepaint)
        repaint();
}

void PianoRoll::setEmptyState (Icon icon, const juce::String& title, const juce::String& body,
                               std::optional<juce::Colour> iconColour)
{
    if (icon == emptyIcon && title == emptyTitle && body == emptyBody && iconColour == emptyColour)
        return;
    emptyColour = iconColour;
    emptyIcon = icon;
    emptyTitle = title;
    emptyBody = body;
    if (document.isEmpty())
        repaint (gridArea);
}

//==============================================================================
// Document sync

void PianoRoll::changeListenerCallback (juce::ChangeBroadcaster*)
{
    documentChanged();
}

void PianoRoll::documentChanged()
{
    const auto& notes = document.getNotes();
    const auto kind = document.getKind();
    syncedRevision = document.getRevision();

    if (kind != lastKind)
    {
        lastKind = kind;
        selection.clear();
        selectedValues.clear();
        if (kind == hs::Mode::Drums)
            rows.setDrums (notes);
        else
            rows.setPitched();
        resized();   // keyboard strip width differs for drum lanes
        maxNoteLength = longestNote (notes);
        wasEmpty = notes.empty();
        zoomToFit();
        selectionChanged();
        return;
    }

    if (isDrums() && drag.mode == DragMode::None)
    {
        const int before = rows.getNumRows();
        rows.setDrums (notes);
        if (rows.getNumRows() != before)
            clampView();
    }

    maxNoteLength = longestNote (notes);
    const auto previous = selection;
    selection = remapSelection (notes, selectedValues);
    commitSelectionValues();

    if (wasEmpty && ! notes.empty())
        zoomToFit();
    wasEmpty = notes.empty();

    updateScrollBars();
    repaint();

    if (previous != selection)
        selectionChanged();
}

bool PianoRoll::syncSelection()
{
    if (document.getRevision() != syncedRevision)
        documentChanged();

    const int size = (int) document.getNotes().size();
    const auto end = std::remove_if (selection.begin(), selection.end(), [size] (int i) { return i < 0 || i >= size; });
    if (end != selection.end())
    {
        selection.erase (end, selection.end());
        commitSelectionValues();
        selectionChanged();
    }
    return ! selection.empty();
}

void PianoRoll::commitSelectionValues()
{
    const auto& notes = document.getNotes();
    selectedValues.clear();
    selectedValues.reserve (selection.size());
    for (int i : selection)
        if (i >= 0 && i < (int) notes.size())
            selectedValues.push_back (notes[(size_t) i]);
}

void PianoRoll::selectionChanged()
{
    repaint();
    if (onSelectionChanged)
        onSelectionChanged();
}

void PianoRoll::setSelection (std::vector<int> indices)
{
    const int n = (int) document.getNotes().size();
    indices.erase (std::remove_if (indices.begin(), indices.end(), [n] (int i) { return i < 0 || i >= n; }), indices.end());
    std::sort (indices.begin(), indices.end());
    indices.erase (std::unique (indices.begin(), indices.end()), indices.end());

    if (indices == selection)
        return;
    selection = std::move (indices);
    commitSelectionValues();
    selectionChanged();
}

void PianoRoll::selectAll()
{
    std::vector<int> all (document.getNotes().size());
    for (size_t i = 0; i < all.size(); ++i)
        all[i] = (int) i;
    setSelection (std::move (all));
}

void PianoRoll::clearSelection()
{
    setSelection ({});
}

void PianoRoll::settleDocument()
{
    // The processor opens a document gesture while a detection knob moves (instant re-detect).
    // Commit it as its own undo step before a discrete edit, so undo stays one action per step.
    if (document.isInGesture() && drag.mode == DragMode::None)
        document.endGesture ("Detect notes");
}

void PianoRoll::applyEdit (std::vector<hs::Note> notes, const std::vector<int>& selectedIdx, const juce::String& action)
{
    settleDocument();
    selectedValues.clear();
    for (int i : selectedIdx)
        if (i >= 0 && i < (int) notes.size())
            selectedValues.push_back (notes[(size_t) i] = sanitisedNote (notes[(size_t) i]));
    document.setNotes (std::move (notes), action);
    documentChanged();   // re-map the selection now rather than when the async change message arrives
}

void PianoRoll::applyLive (std::vector<hs::Note> notes, const std::vector<int>& selectedIdx)
{
    selectedValues.clear();
    for (int i : selectedIdx)
        if (i >= 0 && i < (int) notes.size())
            selectedValues.push_back (notes[(size_t) i] = sanitisedNote (notes[(size_t) i]));
    document.setNotesLive (std::move (notes));
    documentChanged();
}

void PianoRoll::deleteSelected()
{
    if (! syncSelection())
        return;

    auto notes = document.getNotes();
    std::vector<bool> remove (notes.size(), false);
    for (int i : selection)
        remove[(size_t) i] = true;

    std::vector<hs::Note> kept;
    kept.reserve (notes.size() - selection.size());
    for (size_t i = 0; i < notes.size(); ++i)
        if (! remove[i])
            kept.push_back (notes[i]);

    const auto count = selection.size();
    settleDocument();
    selection.clear();
    selectedValues.clear();
    document.setNotes (std::move (kept), count == 1 ? "Delete note" : "Delete notes");
    selectionChanged();
}

void PianoRoll::nudgeSelection (int semitones, double seconds)
{
    if (! syncSelection())
        return;

    auto notes = document.getNotes();

    // Clamp the whole group so relative positions are kept.
    double minStart = 1.0e9;
    int minPitch = 127, maxPitch = 0, minRow = 1 << 20, maxRow = -1;
    for (int i : selection)
    {
        const auto& n = notes[(size_t) i];
        minStart = juce::jmin (minStart, n.start);
        minPitch = juce::jmin (minPitch, n.pitch);
        maxPitch = juce::jmax (maxPitch, n.pitch);
        const int r = rows.rowForPitch (n.pitch);
        minRow = juce::jmin (minRow, r);
        maxRow = juce::jmax (maxRow, r);
    }

    seconds = juce::jmax (seconds, -minStart);

    for (int i : selection)
    {
        auto& n = notes[(size_t) i];
        n.start += seconds;
        n.end += seconds;

        if (semitones != 0)
        {
            if (isDrums())
            {
                // Up = previous lane. Moving to another lane corrects the drum class.
                const int dRow = juce::jlimit (-minRow, rows.getNumRows() - 1 - maxRow, -semitones);
                const int newPitch = rows.pitchForRow (rows.rowForPitch (n.pitch) + dRow);
                if (newPitch >= 0 && newPitch != n.pitch)
                {
                    n.pitch = newPitch;
                    n.confidence = 1.0f;
                }
            }
            else
            {
                n.pitch += juce::jlimit (-minPitch, 127 - maxPitch, semitones);
            }
        }
    }

    applyEdit (std::move (notes), selection, semitones != 0 ? (isDrums() ? "Change drum" : "Transpose") : "Nudge");

    if (semitones != 0 && selection.size() == 1 && selection.front() < (int) document.getNotes().size())
    {
        const auto& n = document.getNotes()[(size_t) selection.front()];
        audition (n.pitch, n.velocity);
    }
}

void PianoRoll::markSelectionChecked()
{
    if (! syncSelection())
        return;
    auto notes = document.getNotes();
    for (int i : selection)
        notes[(size_t) i].confidence = 1.0f;
    applyEdit (std::move (notes), selection, "Mark as checked");
}

float PianoRoll::getSelectedVelocity() const
{
    if (selection.empty())
        return -1.0f;
    const auto& notes = document.getNotes();
    double sum = 0.0;
    int count = 0;
    for (int i : selection)
        if (i >= 0 && i < (int) notes.size())
        {
            sum += notes[(size_t) i].velocity;
            ++count;
        }
    return count > 0 ? (float) (sum / (double) count) : -1.0f;
}

void PianoRoll::beginVelocityEdit()
{
    if (! syncSelection())
        return;
    settleDocument();
    drag = {};
    drag.mode = DragMode::VelocitySlider;
    drag.original = document.getNotes();
    drag.indices = selection;
    document.beginGesture();
}

void PianoRoll::setSelectedVelocityLive (float velocity)
{
    if (drag.mode != DragMode::VelocitySlider && ! syncSelection())
        return;
    if (drag.mode == DragMode::VelocitySlider && drag.indices.empty())
        return;

    if (drag.mode != DragMode::VelocitySlider)
    {
        // Keyboard or click change on the slider: a single undo step.
        auto notes = document.getNotes();
        for (int i : selection)
            notes[(size_t) i].velocity = velocity;
        applyEdit (std::move (notes), selection, "Change velocity");
        return;
    }

    auto notes = drag.original;
    for (int i : drag.indices)
        notes[(size_t) i].velocity = velocity;
    applyLive (std::move (notes), drag.indices);
}

void PianoRoll::endVelocityEdit()
{
    if (drag.mode == DragMode::VelocitySlider)
    {
        drag = {};
        document.endGesture ("Change velocity");
    }
}

//==============================================================================
// Mouse

void PianoRoll::audition (int pitch, float velocity)
{
    if (pitch >= 0 && pitch <= 127)
        processor.auditionNote (pitch, velocity);
}

void PianoRoll::seekTo (float x)
{
    const double t = juce::jmax (0.0, timeAxis.toSeconds (x));
    processor.setPlayheadSeconds (t);
    const float oldX = timeAxis.toX (playhead);
    playhead = processor.getPlayheadSeconds();   // the processor may limit it
    const float newX = timeAxis.toX (playhead);
    repaint (juce::Rectangle<float> (oldX - 7.0f, 0.0f, 14.0f, (float) getHeight()).toNearestInt());
    repaint (juce::Rectangle<float> (newX - 7.0f, 0.0f, 14.0f, (float) getHeight()).toNearestInt());
}

void PianoRoll::updateCursor (juce::Point<float> p)
{
    auto newCursor = juce::MouseCursor::NormalCursor;

    if (gridArea.toFloat().contains (p))
    {
        const auto hit = ui::hitTest (document.getNotes(), maxNoteLength, timeAxis, rows, rowAxis, p);
        if (hit.zone == HitZone::LeftEdge || hit.zone == HitZone::RightEdge)
            newCursor = juce::MouseCursor::LeftRightResizeCursor;
        else if (hit.zone == HitZone::Body)
            newCursor = juce::MouseCursor::DraggingHandCursor;
        else
            newCursor = juce::MouseCursor::CrosshairCursor;
    }
    else if (rulerArea.toFloat().contains (p) || waveArea.toFloat().contains (p))
    {
        newCursor = juce::MouseCursor::IBeamCursor;
    }
    else if (keyboardArea.toFloat().contains (p))
    {
        newCursor = juce::MouseCursor::PointingHandCursor;
    }

    setMouseCursor (newCursor);
}

void PianoRoll::mouseMove (const juce::MouseEvent& e)
{
    updateCursor (e.position);

    const int row = (gridArea.toFloat().contains (e.position) || keyboardArea.toFloat().contains (e.position))
                        ? rowAxis.rowAt (e.position.y) : -1;
    if (row != hoverRow)
    {
        hoverRow = row;
        repaint (keyboardArea);
    }
}

void PianoRoll::mouseExit (const juce::MouseEvent&)
{
    if (hoverRow != -1)
    {
        hoverRow = -1;
        repaint (keyboardArea);
    }
}

void PianoRoll::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    syncSelection();   // a re-detect may have replaced the notes since the last change message
    drag = {};
    drag.downPos = e.position;
    drag.downTime = timeAxis.toSeconds (e.position.x);
    drag.downRow = rowAxis.rowAt (e.position.y);

    if (rulerArea.toFloat().contains (e.position) || waveArea.toFloat().contains (e.position))
    {
        drag.mode = DragMode::Seek;
        seekTo (e.position.x);
        return;
    }

    if (keyboardArea.toFloat().contains (e.position))
    {
        drag.mode = DragMode::Audition;
        drag.lastAuditionPitch = rows.pitchForRow (drag.downRow);
        audition (drag.lastAuditionPitch, 0.8f);
        return;
    }

    if (! gridArea.toFloat().contains (e.position))
        return;

    const auto hit = ui::hitTest (document.getNotes(), maxNoteLength, timeAxis, rows, rowAxis, e.position);

    if (e.mods.isPopupMenu())
    {
        showContextMenu (e, hit);
        return;
    }

    if (hit.index >= 0)
    {
        startNoteDrag (e, hit);
        return;
    }

    // Empty space: rubber band (Shift adds to the selection).
    drag.mode = DragMode::RubberBand;
    if (e.mods.isShiftDown())
        drag.baseSelection = selection;
    else
        clearSelection();
}

void PianoRoll::startNoteDrag (const juce::MouseEvent& e, Hit hit)
{
    const auto& notes = document.getNotes();
    const bool isSelected = std::binary_search (selection.begin(), selection.end(), hit.index);

    if (e.mods.isShiftDown())
    {
        auto sel = selection;
        if (isSelected)
        {
            sel.erase (std::find (sel.begin(), sel.end(), hit.index));
            setSelection (sel);
            return;   // removed from the selection: nothing to drag
        }
        sel.push_back (hit.index);
        setSelection (sel);
    }
    else if (! isSelected)
    {
        setSelection ({ hit.index });
    }

    if (document.isInGesture())
    {
        // Notes are being re-detected right now; starting a drag would merge both into one undo step.
        if (onHint)
            onHint ("Updating notes from the new setting - try again in a moment.");
        drag.mode = DragMode::None;
        return;
    }

    drag.clickedSelected = isSelected && ! e.mods.isShiftDown();
    drag.original = notes;
    drag.indices = selection;
    drag.anchor = hit.index;

    if (e.mods.isCommandDown())
        drag.mode = DragMode::Velocity;
    else if (hit.zone == HitZone::LeftEdge)
        drag.mode = DragMode::ResizeLeft;
    else if (hit.zone == HitZone::RightEdge)
        drag.mode = DragMode::ResizeRight;
    else
        drag.mode = DragMode::Move;

    const auto& anchor = notes[(size_t) hit.index];
    drag.lastAuditionPitch = anchor.pitch;
    audition (anchor.pitch, anchor.velocity);
    document.beginGesture();
}

void PianoRoll::updateNoteDrag (const juce::MouseEvent& e)
{
    if (drag.anchor < 0 || drag.indices.empty())
        return;

    const bool snap = ! e.mods.isAltDown();
    const double rawDt = timeAxis.toSeconds (e.position.x) - drag.downTime;
    const auto& anchor = drag.original[(size_t) drag.anchor];
    auto notes = drag.original;

    double minStart = 1.0e9;
    int minPitch = 127, maxPitch = 0, minRow = 1 << 20, maxRow = -1;
    for (int i : drag.indices)
    {
        const auto& n = drag.original[(size_t) i];
        minStart = juce::jmin (minStart, n.start);
        minPitch = juce::jmin (minPitch, n.pitch);
        maxPitch = juce::jmax (maxPitch, n.pitch);
        const int r = rows.rowForPitch (n.pitch);
        minRow = juce::jmin (minRow, r);
        maxRow = juce::jmax (maxRow, r);
    }

    switch (drag.mode)
    {
        case DragMode::Move:
        {
            // A few pixels of slop so a click does not nudge the note.
            const bool movedEnough = e.getDistanceFromDragStart() > 3;
            double dt = movedEnough ? snappedDelta (anchor.start, rawDt, grid, snap) : 0.0;
            dt = juce::jmax (dt, -minStart);
            const int dRowRaw = movedEnough ? rowAxis.rowAt (e.position.y) - drag.downRow : 0;
            const int dRow = juce::jlimit (-minRow, rows.getNumRows() - 1 - maxRow, dRowRaw);

            for (int i : drag.indices)
            {
                auto& n = notes[(size_t) i];
                n.start += dt;
                n.end += dt;
                if (dRow != 0)
                {
                    if (isDrums())
                    {
                        n.pitch = rows.pitchForRow (rows.rowForPitch (n.pitch) + dRow);
                        n.confidence = 1.0f;   // the user has decided the class
                    }
                    else
                    {
                        n.pitch -= dRow;   // dRow is already clamped so the group stays inside 0..127
                    }
                }
            }

            const int anchorPitch = notes[(size_t) drag.anchor].pitch;
            if (anchorPitch != drag.lastAuditionPitch)
            {
                drag.lastAuditionPitch = anchorPitch;
                audition (anchorPitch, anchor.velocity);
            }
            break;
        }

        case DragMode::ResizeRight:
        {
            const double de = snappedDelta (anchor.end, rawDt, grid, snap);
            for (int i : drag.indices)
            {
                auto& n = notes[(size_t) i];
                n.end = juce::jmax (n.start + kMinNoteSeconds, n.end + de);
            }
            newNoteLength = notes[(size_t) drag.anchor].length();
            break;
        }

        case DragMode::ResizeLeft:
        {
            const double ds = snappedDelta (anchor.start, rawDt, grid, snap);
            for (int i : drag.indices)
            {
                auto& n = notes[(size_t) i];
                n.start = juce::jlimit (0.0, n.end - kMinNoteSeconds, n.start + ds);
            }
            newNoteLength = notes[(size_t) drag.anchor].length();
            break;
        }

        case DragMode::Velocity:
        {
            const float dv = -(e.position.y - drag.downPos.y) / 150.0f;
            for (int i : drag.indices)
            {
                auto& n = notes[(size_t) i];
                n.velocity = juce::jlimit (1.0f / 127.0f, 1.0f, drag.original[(size_t) i].velocity + dv);
            }
            if (onHint)
                onHint ("Velocity " + juce::String (juce::roundToInt (notes[(size_t) drag.anchor].velocity * 127.0f)));
            break;
        }

        case DragMode::None:
        case DragMode::RubberBand:
        case DragMode::Seek:
        case DragMode::Audition:
        case DragMode::VelocitySlider:
            return;
    }

    drag.changed = true;
    applyLive (std::move (notes), drag.indices);
}

void PianoRoll::mouseDrag (const juce::MouseEvent& e)
{
    switch (drag.mode)
    {
        case DragMode::Seek:
            seekTo (juce::jlimit ((float) gridArea.getX(), (float) gridArea.getRight(), e.position.x));
            break;

        case DragMode::Audition:
        {
            const int pitch = rows.pitchForRow (rowAxis.rowAt (e.position.y));
            if (pitch >= 0 && pitch != drag.lastAuditionPitch)
            {
                drag.lastAuditionPitch = pitch;
                audition (pitch, 0.8f);
            }
            break;
        }

        case DragMode::RubberBand:
        {
            drag.band = juce::Rectangle<float> (drag.downPos, e.position);
            auto sel = drag.baseSelection;
            const auto inside = notesInRect (document.getNotes(), maxNoteLength, timeAxis, rows, rowAxis, drag.band);
            sel.insert (sel.end(), inside.begin(), inside.end());
            setSelection (sel);
            repaint (gridArea);
            break;
        }

        case DragMode::Move:
        case DragMode::ResizeLeft:
        case DragMode::ResizeRight:
        case DragMode::Velocity:
            updateNoteDrag (e);
            break;

        case DragMode::None:
        case DragMode::VelocitySlider:
            break;
    }
}

void PianoRoll::mouseUp (const juce::MouseEvent& e)
{
    const auto mode = drag.mode;

    if (mode == DragMode::Move || mode == DragMode::ResizeLeft || mode == DragMode::ResizeRight || mode == DragMode::Velocity)
    {
        const juce::String name = mode == DragMode::Move ? (drag.indices.size() == 1 ? "Move note" : "Move notes")
                                : mode == DragMode::Velocity ? "Change velocity" : "Resize";
        document.endGesture (name);

        // Clicking (without dragging) one note of a group selects just that note.
        if (! drag.changed && drag.clickedSelected && selection.size() > 1 && ! e.mods.isAnyModifierKeyDown())
        {
            const auto& notes = document.getNotes();
            const auto& target = drag.original[(size_t) drag.anchor];
            for (size_t i = 0; i < notes.size(); ++i)
                if (notes[i].start == target.start && notes[i].pitch == target.pitch && notes[i].end == target.end)
                {
                    setSelection ({ (int) i });
                    break;
                }
        }
    }

    if (mode == DragMode::RubberBand)
        repaint (gridArea);

    drag = {};
    updateCursor (e.position);
}

void PianoRoll::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! gridArea.toFloat().contains (e.position) || e.mods.isPopupMenu())
        return;

    const auto hit = ui::hitTest (document.getNotes(), maxNoteLength, timeAxis, rows, rowAxis, e.position);
    if (hit.index < 0)
        addNoteAt (e.position);
}

void PianoRoll::addNoteAt (juce::Point<float> p)
{
    const int pitch = rows.pitchForRow (rowAxis.rowAt (p.y));
    if (pitch < 0)
        return;

    const double t = juce::jmax (0.0, timeAxis.toSeconds (p.x));
    const bool hasGrid = grid > 0.0;
    const double start = hasGrid ? std::floor (t / grid) * grid : t;
    const double length = isDrums() ? juce::jmax (0.05, juce::jmin (0.1, hasGrid ? grid : 0.1))
                                    : (newNoteLength > 0.0 ? newNoteLength : (hasGrid ? grid * 2.0 : 0.25));

    hs::Note n;
    n.start = start;
    n.end = start + length;
    n.pitch = pitch;
    n.velocity = 0.8f;
    n.confidence = 1.0f;
    n = sanitisedNote (n);

    settleDocument();
    auto notes = document.getNotes();
    notes.push_back (n);
    selectedValues = { n };
    document.setNotes (std::move (notes), "Add note");
    selection = remapSelection (document.getNotes(), selectedValues);
    commitSelectionValues();
    selectionChanged();
    audition (pitch, n.velocity);
}

void PianoRoll::updateAudioMuteButton()
{
    const bool audioOn = processor.apvts.getRawParameterValue (ParamID::playAudio)->load() > 0.5f;
    audioMute.setIcon (audioOn ? Icon::Speaker : Icon::SpeakerOff);
    audioMute.setIconColour (audioOn ? Colours::textDim : Colours::warning);
    audioMute.setTitle (audioOn ? "Mute the recording" : "Unmute the recording");
    waveformMuted = ! audioOn;
}

std::vector<hs::Note> PianoRoll::getSelectedNotes() const
{
    std::vector<hs::Note> out;
    const auto& notes = document.getNotes();
    for (int i : getSelection())
        if (i >= 0 && i < (int) notes.size())
            out.push_back (notes[(size_t) i]);
    return out;
}

void PianoRoll::toggleMuteSelection()
{
    if (! syncSelection())
        return;
    auto notes = document.getNotes();
    bool allMuted = true;
    for (int i : selection)
        allMuted = allMuted && notes[(size_t) i].muted;
    for (int i : selection)
        notes[(size_t) i].muted = ! allMuted;
    const auto n = selection.size();
    applyEdit (std::move (notes), selection, allMuted ? (n == 1 ? "Unmute note" : "Unmute notes")
                                                      : (n == 1 ? "Mute note" : "Mute notes"));
    if (onHint)
        onHint (allMuted ? "Unmuted. These notes play and export again."
                         : "Muted. Muted notes stay visible but are not played, exported or dragged. Press M again to unmute.");
}

void PianoRoll::copySelection (bool cut)
{
    if (! syncSelection())
        return;

    auto chosen = getSelectedNotes();
    double first = chosen.front().start;
    for (const auto& n : chosen)
        first = juce::jmin (first, n.start);
    auto& clip = noteClipboard();
    clip.kind = document.getKind();
    clip.notes.clear();
    for (auto n : chosen)
    {
        n.start -= first;
        n.end -= first;
        clip.notes.push_back (n);
    }

    // Also offer the audible notes to other programs as a MIDI file on the system clipboard.
    // Muted notes are copied inside HumScribe (and stay muted when pasted) but never leave it.
    const bool anyAudible = std::any_of (chosen.begin(), chosen.end(), [] (const hs::Note& n) { return ! n.muted; });
    bool systemCopy = false;
    if (anyAudible)
    {
        const auto file = processor.createTempMidiFileForNotes (chosen, "copied notes");
        juce::MemoryBlock smf;
        if (file.existsAsFile() && file.loadFileAsData (smf) && smf.getSize() > 0)
        {
            const auto* bytes = static_cast<const uint8_t*> (smf.getData());
            systemCopy = copyMidiToSystemClipboard (file.getFullPathName().toWideCharPointer(),
                                                    std::vector<uint8_t> (bytes, bytes + smf.getSize()));
        }
    }

    const auto count = (int) chosen.size();
    if (cut)
        deleteSelected();

    juce::String text = juce::String (count) + (count == 1 ? " note " : " notes ") + (cut ? "cut. " : "copied. ")
                      + "Ctrl+V pastes them at the playhead";
    if (! anyAudible)
        text += ". They are muted, so they are not offered to other programs.";
    else
        text += systemCopy ? ". In FL Studio's piano roll use Shift+Ctrl+V (Paste from MIDI clipboard), or drag Drag notes into it."
                           : ".";
    if (onHint)
        onHint (text);
}

bool PianoRoll::canPaste() const
{
    return ! noteClipboard().notes.empty();
}

void PianoRoll::paste()
{
    const auto& clip = noteClipboard();
    if (clip.notes.empty())
        return;

    // Drum hits and pitched notes use the same numbers for different things (36 is a kick drum or
    // a low C), so they are only pasted into a take of the same kind.
    const bool clipDrums = clip.kind == hs::Mode::Drums;
    if (! document.isEmpty() && clipDrums != isDrums())
    {
        if (onHint)
            onHint (clipDrums ? "These are drum hits. Paste them into a Drums take, not into a melody."
                              : "These are melody notes. Paste them into a melody take, not into Drums.");
        return;
    }

    // Paste at the playhead, on the grid.
    double at = juce::jmax (0.0, processor.getPlayheadSeconds());
    const double step = processor.getGridSeconds();
    if (step > 0.0)
        at = std::round (at / step) * step;

    settleDocument();
    const auto kind = document.isEmpty() ? clip.kind : document.getKind();   // an empty take adopts the clipboard's kind
    auto notes = document.getNotes();
    const size_t firstNew = notes.size();
    for (auto n : clip.notes)
    {
        n.start += at;
        n.end += at;
        notes.push_back (n);
    }

    // Remember what was pasted so it can be selected after the document sorts the notes.
    std::vector<hs::Note> pasted (notes.begin() + (std::ptrdiff_t) firstNew, notes.end());
    document.setNotes (std::move (notes), kind, clip.notes.size() == 1 ? "Paste note" : "Paste notes");
    documentChanged();

    selectedValues = pasted;
    selection = remapSelection (document.getNotes(), selectedValues);
    commitSelectionValues();
    selectionChanged();
}

void PianoRoll::dragSelectionOut (juce::Component* dragSource)
{
    if (! syncSelection())
    {
        if (onHint)
            onHint ("Select the notes you want to drag first (click, Shift+click or drag a box).");
        return;
    }

    const auto chosen = getSelectedNotes();
    const auto file = processor.createTempMidiFileForNotes (chosen, "selection");
    if (! file.existsAsFile())
        return;

    juce::Component::SafePointer<PianoRoll> safe (this);
    const bool started = juce::DragAndDropContainer::performExternalDragDropOfFiles (
        { file.getFullPathName() }, false, dragSource != nullptr ? dragSource : this,
        [safe, n = (int) chosen.size()]
        {
            if (safe && safe->onHint)
                safe->onHint (juce::String (n) + (n == 1 ? " note dragged out." : " notes dragged out.") + " Look for them in your DAW.");
        });

    if (! started && onHint)
        onHint ("Dragging is not available here. Use Ctrl+C and paste, or Export MIDI.");
}

void PianoRoll::showContextMenu (const juce::MouseEvent& e, Hit hit)
{
    if (hit.index >= 0 && ! std::binary_search (selection.begin(), selection.end(), hit.index))
        setSelection ({ hit.index });

    const bool hasSel = ! selection.empty();
    bool anyUncertain = false;
    if (isDrums())
        for (int i : selection)
            anyUncertain = anyUncertain || (i < (int) document.getNotes().size() && document.getNotes()[(size_t) i].confidence < kUncertainBelow);

    juce::PopupMenu m;
    const auto pos = e.position;
    juce::Component::SafePointer<PianoRoll> safe (this);

    if (hasSel)
    {
        m.addItem ("Delete", [safe] { if (safe) safe->deleteSelected(); });
        m.addItem ("Quantize to grid", [safe]
        {
            if (safe)
            {
                auto idx = safe->selection;
                safe->processor.quantizeNotes (&idx);
            }
        });
        if (anyUncertain)
            m.addItem ("Mark as checked", [safe] { if (safe) safe->markSelectionChecked(); });

        bool allMuted = true;
        for (int i : selection)
            allMuted = allMuted && i < (int) document.getNotes().size() && document.getNotes()[(size_t) i].muted;
        m.addItem (allMuted ? "Unmute  (M)" : "Mute  (M)", [safe] { if (safe) safe->toggleMuteSelection(); });
        m.addSeparator();
        m.addItem ("Copy  (Ctrl+C)", [safe] { if (safe) safe->copySelection (false); });
        m.addItem ("Cut  (Ctrl+X)", [safe] { if (safe) safe->copySelection (true); });
    }
    else
    {
        m.addItem (isDrums() ? "Add hit here" : "Add note here", [safe, pos] { if (safe) safe->addNoteAt (pos); });
    }
    m.addItem ("Paste at playhead  (Ctrl+V)", canPaste(), false, [safe] { if (safe) safe->paste(); });

    m.addSeparator();
    m.addItem ("Select all", ! document.isEmpty(), false, [safe] { if (safe) safe->selectAll(); });
    m.addItem ("Zoom to fit", [safe] { if (safe) safe->zoomToFit(); });

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                               .withTargetScreenArea ({ e.getScreenX(), e.getScreenY(), 1, 1 }));
}

void PianoRoll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown())
    {
        zoomTimeAround (juce::jlimit ((float) gridArea.getX(), (float) gridArea.getRight(), e.position.x),
                        std::pow (2.0, (double) (w.deltaY != 0.0f ? w.deltaY : w.deltaX) * 2.5));
        return;
    }

    if (e.mods.isAltDown())
    {
        zoomRowsAround (e.position.y, std::pow (2.0f, w.deltaY * 2.0f));
        return;
    }

    const float dx = e.mods.isShiftDown() ? (w.deltaY != 0.0f ? w.deltaY : w.deltaX) : w.deltaX;
    const float dy = e.mods.isShiftDown() ? 0.0f : w.deltaY;
    const float sign = w.isReversed ? -1.0f : 1.0f;

    autoFit = false;
    if (dx != 0.0f)
        timeAxis.startSeconds -= (double) (dx * sign) * visibleSeconds() * 0.4;
    if (dy != 0.0f)
        rowAxis.scrollY -= dy * sign * (float) gridArea.getHeight() * 0.5f;

    clampView();
    updateScrollBars();
    repaint();
}

bool PianoRoll::keyPressed (const juce::KeyPress& key)
{
    syncSelection();
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();

    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
    {
        deleteSelected();
        return true;
    }

    if (mods.isCommandDown() && (code == 'A' || code == 'a'))
    {
        selectAll();
        return true;
    }

    if (mods.isCommandDown() && (code == 'C' || code == 'c'))
    {
        copySelection (false);
        return true;
    }

    if (mods.isCommandDown() && (code == 'X' || code == 'x'))
    {
        copySelection (true);
        return true;
    }

    if (mods.isCommandDown() && (code == 'V' || code == 'v'))
    {
        paste();
        return true;
    }

    if ((code == 'M' || code == 'm') && ! mods.isAnyModifierKeyDown() && ! selection.empty())
    {
        toggleMuteSelection();
        return true;
    }

    if (code == juce::KeyPress::escapeKey && ! selection.empty())
    {
        clearSelection();
        return true;
    }

    if (code == 'F' || code == 'f')
    {
        if (! mods.isAnyModifierKeyDown())
        {
            zoomToFit();
            return true;
        }
    }

    if (selection.empty() || mods.isCommandDown())
        return false;

    if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
    {
        const int dir = code == juce::KeyPress::upKey ? 1 : -1;
        nudgeSelection (dir * (mods.isShiftDown() && ! isDrums() ? 12 : 1), 0.0);
        return true;
    }

    if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
    {
        const double step = mods.isAltDown() || grid <= 0.0 ? 0.01 : grid;
        nudgeSelection (0, code == juce::KeyPress::leftKey ? -step : step);
        return true;
    }

    return false;
}

//==============================================================================
// Painting

void PianoRoll::paint (juce::Graphics& g)
{
    g.fillAll (Colours::surface);

    paintGrid (g);
    paintRuler (g);
    paintWaveform (g);
    paintKeyboard (g);
    paintPlayhead (g);

    // Corner captions and separators
    g.setColour (Colours::textFaint);
    g.setFont (font (12.0f));
    g.drawText ("Bar", cornerArea.withHeight (kRulerH).reduced (8, 0), juce::Justification::centredLeft, false);
    {
        auto audioCorner = cornerArea.withTrimmedTop (kRulerH);
        g.drawText ("Audio", audioCorner.removeFromTop (juce::jmin (20, audioCorner.getHeight() / 2)).withTrimmedTop (3),
                    juce::Justification::centred, false);
    }

    g.setColour (Colours::border);
    g.fillRect (cornerArea.getX(), rulerArea.getBottom(), getWidth() - kScrollW, 1);
    g.fillRect (cornerArea.getX(), waveArea.getBottom() - 1, getWidth() - kScrollW, 1);
    g.fillRect (keyboardArea.getRight() - 1, 0, 1, gridArea.getBottom());

    // Bottom-left and bottom-right corners behind the scroll bars
    g.setColour (Colours::surface);
    g.fillRect (0, gridArea.getBottom(), keyboardArea.getWidth(), kScrollW);

    if (hasKeyboardFocus (true))
    {
        g.setColour (Colours::accent.withAlpha (0.7f));
        g.drawRect (gridArea.expanded (1, 0).withTrimmedTop (-1), 1);
    }
}

void PianoRoll::paintRowsBackground (juce::Graphics& g, int firstRow, int lastRow)
{
    const float x = (float) gridArea.getX();
    const float w = (float) gridArea.getWidth();
    const bool lines = rowAxis.rowHeight >= 8.0f;

    for (int row = firstRow; row <= lastRow; ++row)
    {
        const float y = rowAxis.rowTop (row);
        if (isDrums())
            g.setColour ((row % 2 == 0) ? Colours::rollWhiteRow : Colours::rollBlackRow);
        else
            g.setColour (rows.isBlackKeyRow (row) ? Colours::rollBlackRow : Colours::rollWhiteRow);
        g.fillRect (x, y, w, rowAxis.rowHeight);

        if (isDrums())
        {
            g.setColour (row + 1 == RowMap::kNumNamedDrumLanes ? Colours::rollBar : Colours::rollSubGrid);
            g.fillRect (x, y + rowAxis.rowHeight - 1.0f, w, 1.0f);
        }
        else if (rows.isOctaveStartRow (row))
        {
            g.setColour (Colours::rollOctave);
            g.fillRect (x, y + rowAxis.rowHeight - 1.0f, w, 1.0f);
        }
        else if (lines)
        {
            g.setColour (Colours::rollSubGrid);
            g.fillRect (x, y + rowAxis.rowHeight - 1.0f, w, 1.0f);
        }
    }
}

void PianoRoll::paintTimeLines (juce::Graphics& g, juce::Rectangle<int> area, bool forRuler)
{
    const double beat = 60.0 / tempo;
    const double bar = beat * 4.0;
    const double pps = timeAxis.pixelsPerSecond;
    const double t0 = timeAxis.toSeconds ((float) area.getX());
    const double t1 = timeAxis.toSeconds ((float) area.getRight());
    const float top = (float) area.getY();
    const float h = (float) area.getHeight();

    // Bars: thin out so labels and lines never crowd (every 1, 2, 4, 8 ... bars).
    int barStep = 1;
    while (bar * barStep * pps < (forRuler ? 44.0 : 10.0) && barStep < 4096)
        barStep *= 2;

    if (! forRuler)
    {
        if (grid > 0.0 && grid * pps >= 8.0 && grid < beat - 1.0e-9)
        {
            g.setColour (Colours::rollSubGrid);
            for (auto k = (long long) std::floor (t0 / grid); k * grid <= t1; ++k)
                g.fillRect (timeAxis.toX ((double) k * grid), top, 1.0f, h);
        }

        if (beat * pps >= 6.0)
        {
            g.setColour (Colours::rollBeat);
            for (auto k = (long long) std::floor (t0 / beat); k * beat <= t1; ++k)
                g.fillRect (timeAxis.toX ((double) k * beat), top, 1.0f, h);
        }

        g.setColour (Colours::rollBar);
        const double step = bar * barStep;
        for (auto k = (long long) std::floor (t0 / step); k * step <= t1; ++k)
            g.fillRect (timeAxis.toX ((double) k * step), top, 1.0f, h);
        return;
    }

    // Ruler: beat ticks, bar ticks and bar numbers.
    if (beat * pps >= 8.0)
    {
        g.setColour (Colours::border);
        for (auto k = (long long) std::floor (t0 / beat); k * beat <= t1; ++k)
            g.fillRect (timeAxis.toX ((double) k * beat), top + h - 5.0f, 1.0f, 5.0f);
    }

    g.setFont (font (12.0f));
    const double step = bar * barStep;
    for (auto k = (long long) std::floor (t0 / step); k * step <= t1 + step; ++k)
    {
        const float x = timeAxis.toX ((double) k * step);
        g.setColour (Colours::borderStrong);
        g.fillRect (x, top + 6.0f, 1.0f, h - 6.0f);
        g.setColour (Colours::textDim);
        g.drawText (juce::String (k * barStep + 1), juce::Rectangle<float> (x + 4.0f, top, 60.0f, h),
                    juce::Justification::centredLeft, false);
    }
}

void PianoRoll::paintGrid (juce::Graphics& g)
{
    g.saveState();
    g.reduceClipRegion (gridArea);

    g.setColour (Colours::background);
    g.fillRect (gridArea);

    const int firstRow = juce::jmax (0, rowAxis.rowAt ((float) gridArea.getY()));
    const int lastRow = juce::jmin (rows.getNumRows() - 1, rowAxis.rowAt ((float) gridArea.getBottom()));
    paintRowsBackground (g, firstRow, lastRow);
    paintTimeLines (g, gridArea, false);

    // Dim the area after the end of the audio so the useful region reads at a glance.
    const double end = contentEndSeconds();
    if (end > 0.0)
    {
        const float x = timeAxis.toX (end);
        if (x < (float) gridArea.getRight())
        {
            g.setColour (Colours::background.withAlpha (0.45f));
            g.fillRect (juce::Rectangle<float> (x, (float) gridArea.getY(), (float) gridArea.getRight() - x, (float) gridArea.getHeight()));
        }
    }

    paintNotes (g);

    if (drag.mode == DragMode::RubberBand && ! drag.band.isEmpty())
    {
        g.setColour (Colours::accent.withAlpha (0.10f));
        g.fillRect (drag.band);
        g.setColour (Colours::accent.withAlpha (0.8f));
        g.drawRect (drag.band, 1.0f);
    }

    if (document.isEmpty())
        paintEmptyState (g);

    g.restoreState();
}

void PianoRoll::paintNotes (juce::Graphics& g)
{
    const auto& notes = document.getNotes();
    if (notes.empty())
        return;

    const bool drums = isDrums();
    const double t0 = timeAxis.toSeconds ((float) gridArea.getX()) - timeAxis.secondsForWidth (minimumNoteWidth (drums));
    const double t1 = timeAxis.toSeconds ((float) gridArea.getRight());
    const float yTop = (float) gridArea.getY() - rowAxis.rowHeight;
    const float yBottom = (float) gridArea.getBottom();
    const bool showNames = ! drums && rowAxis.rowHeight >= 13.0f;
    const auto labelFont = font (12.0f, true);
    g.setFont (labelFont);

    size_t selCursor = 0;   // selection is sorted, so walk it alongside the notes
    const int first = firstPossiblyVisible (notes, t0, maxNoteLength);
    while (selCursor < selection.size() && selection[selCursor] < first)
        ++selCursor;

    for (int i = first; i < (int) notes.size(); ++i)
    {
        const auto& n = notes[(size_t) i];
        if (n.start > t1)
            break;

        bool selected = false;
        while (selCursor < selection.size() && selection[selCursor] < i)
            ++selCursor;
        if (selCursor < selection.size() && selection[selCursor] == i)
            selected = true;

        auto r = noteBounds (n, timeAxis, rows, rowAxis, drums);
        if (r.isEmpty() || r.getBottom() < yTop || r.getY() > yBottom || r.getRight() < (float) gridArea.getX())
            continue;

        const float radius = juce::jmin (3.0f, r.getHeight() * 0.3f);
        const float v = juce::jlimit (0.0f, 1.0f, n.velocity);
        auto colour = Colours::accentDeep.interpolatedWith (Colours::accent, 0.3f + 0.7f * v);
        const bool uncertain = drums && n.confidence < kUncertainBelow;

        if (selected)
            colour = colour.brighter (0.35f);

        if (n.muted)
        {
            // Muted: hollow and grey, so it is obvious the note will not play.
            g.setColour (Colours::textFaint.withAlpha (selected ? 0.30f : 0.16f));
            g.fillRoundedRectangle (r, radius);
            g.setColour (selected ? Colours::text : Colours::textFaint);
            g.drawRoundedRectangle (r.reduced (0.75f), radius, 1.2f);
            if (r.getWidth() >= 14.0f && r.getHeight() >= 10.0f)
                drawIcon (g, Icon::SpeakerOff, r.withSizeKeepingCentre (juce::jmin (r.getHeight() - 2.0f, 12.0f),
                                                                       juce::jmin (r.getHeight() - 2.0f, 12.0f))
                                                   .withX (r.getX() + 3.0f), Colours::textFaint);
            continue;
        }

        if (uncertain)
        {
            g.setColour (colour.withAlpha (selected ? 0.5f : 0.28f));
            g.fillRoundedRectangle (r, radius);

            juce::Path outline;
            outline.addRoundedRectangle (r.reduced (0.75f), radius);
            juce::Path dashed;
            const float dashes[] = { 3.0f, 2.5f };
            juce::PathStrokeType (1.5f).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (Colours::warning);
            g.fillPath (dashed);

            if (r.getWidth() >= 14.0f && r.getHeight() >= 12.0f)
            {
                g.setColour (Colours::warning);
                g.drawText ("?", r, juce::Justification::centred, false);
            }
        }
        else
        {
            g.setColour (colour);
            g.fillRoundedRectangle (r, radius);
            if (r.getHeight() >= 6.0f)
            {
                g.setColour (juce::Colours::white.withAlpha (0.18f));
                g.fillRect (r.getX() + radius, r.getY(), r.getWidth() - radius * 2.0f, 1.0f);
            }
        }

        if (selected)
        {
            g.setColour (Colours::text);
            g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.5f);
        }

        if (showNames && r.getWidth() >= 30.0f && ! uncertain)
        {
            g.setColour (Colours::onAccent.withAlpha (0.85f));
            g.drawText (pitchName (n.pitch), r.reduced (5.0f, 0.0f), juce::Justification::centredLeft, false);
        }
    }
}

void PianoRoll::paintRuler (juce::Graphics& g)
{
    g.saveState();
    g.reduceClipRegion (rulerArea);
    g.setColour (Colours::surface);
    g.fillRect (rulerArea);
    paintTimeLines (g, rulerArea, true);
    g.restoreState();
}

void PianoRoll::paintWaveform (juce::Graphics& g)
{
    g.saveState();
    g.reduceClipRegion (waveArea);
    g.setColour (Colours::background);
    g.fillRect (waveArea);

    const float midY = (float) waveArea.getCentreY();
    const float halfH = (float) waveArea.getHeight() * 0.5f - 5.0f;

    if (audioLength > 0.0)
    {
        const int bins = gridArea.getWidth();
        const double t0 = timeAxis.toSeconds ((float) gridArea.getX());
        const double t1 = timeAxis.toSeconds ((float) gridArea.getRight());

        if (bins > 0 && (peaks.t0 != t0 || peaks.t1 != t1 || peaks.bins != bins || peaks.length != audioLength))
        {
            source.getWaveformPeaks (t0, t1, bins, peaks.mins, peaks.maxs);
            peaks.t0 = t0;
            peaks.t1 = t1;
            peaks.bins = bins;
            peaks.length = audioLength;
        }

        const float endX = timeAxis.toX (audioLength);
        g.setColour (recording ? Colours::record.withAlpha (0.85f)
                               : (waveformMuted ? Colours::waveform.withAlpha (0.35f) : Colours::waveform));

        const int count = juce::jmin (bins, (int) peaks.mins.size(), (int) peaks.maxs.size());

        // Quiet recordings are scaled up (up to 12x) so the shape is always readable.
        float loudest = 0.0f;
        for (int i = 0; i < count; ++i)
            loudest = juce::jmax (loudest, std::abs (peaks.mins[(size_t) i]), std::abs (peaks.maxs[(size_t) i]));
        waveScale = loudest > 1.0e-4f ? juce::jlimit (1.0f, 12.0f, 0.92f / loudest) : 1.0f;
        for (int i = 0; i < count; ++i)
        {
            const float x = (float) (gridArea.getX() + i);
            if (x > endX)
                break;
            const float lo = juce::jlimit (-1.0f, 1.0f, peaks.mins[(size_t) i] * waveScale);
            const float hi = juce::jlimit (-1.0f, 1.0f, peaks.maxs[(size_t) i] * waveScale);
            const float y0 = midY - hi * halfH;
            const float y1 = midY - lo * halfH;
            g.fillRect (x, y0, 1.0f, juce::jmax (1.0f, y1 - y0));
        }

        g.setColour (Colours::border);
        g.fillRect ((float) gridArea.getX(), midY, juce::jmax (0.0f, juce::jmin (endX, (float) gridArea.getRight()) - (float) gridArea.getX()), 1.0f);
    }
    else
    {
        g.setColour (Colours::border);
        g.fillRect ((float) gridArea.getX(), midY, (float) gridArea.getWidth(), 1.0f);
        g.setColour (Colours::textFaint);
        g.setFont (font (12.0f));
        g.drawText ("Your audio appears here", waveArea.withTrimmedLeft (12).withHeight (waveArea.getHeight() / 2),
                    juce::Justification::centredLeft, false);
    }

    g.restoreState();
}

void PianoRoll::paintKeyboard (juce::Graphics& g)
{
    g.saveState();
    g.reduceClipRegion (keyboardArea);
    g.setColour (Colours::surface);
    g.fillRect (keyboardArea);

    const int firstRow = juce::jmax (0, rowAxis.rowAt ((float) keyboardArea.getY()));
    const int lastRow = juce::jmin (rows.getNumRows() - 1, rowAxis.rowAt ((float) keyboardArea.getBottom()));
    const float x = (float) keyboardArea.getX();
    const float w = (float) keyboardArea.getWidth() - 1.0f;
    const float rh = rowAxis.rowHeight;

    if (isDrums())
    {
        // Count uncertain hits per lane so the strip says where to look.
        std::vector<int> unsure ((size_t) rows.getNumRows(), 0);
        for (const auto& n : document.getNotes())
            if (n.confidence < kUncertainBelow)
            {
                const int r = rows.rowForPitch (n.pitch);
                if (r >= 0)
                    ++unsure[(size_t) r];
            }

        for (int row = firstRow; row <= lastRow; ++row)
        {
            const float y = rowAxis.rowTop (row);
            auto lane = juce::Rectangle<float> (x, y, w, rh);
            g.setColour (row == hoverRow ? Colours::raisedHover : ((row % 2 == 0) ? Colours::raised : Colours::surface));
            g.fillRect (lane);
            g.setColour (Colours::border);
            g.fillRect (x, y + rh - 1.0f, w, 1.0f);

            auto text = lane.reduced (10.0f, 0.0f);
            if (unsure[(size_t) row] > 0)
            {
                auto badge = text.removeFromRight (22.0f).withSizeKeepingCentre (22.0f, juce::jmin (16.0f, rh - 2.0f));
                g.setColour (Colours::warning.withAlpha (0.18f));
                g.fillRoundedRectangle (badge, 4.0f);
                g.setColour (Colours::warning);
                g.setFont (font (12.0f, true));
                g.drawText (juce::String (unsure[(size_t) row]) + "?", badge, juce::Justification::centred, false);
                text.removeFromRight (4.0f);
            }

            g.setColour (row < RowMap::kNumNamedDrumLanes ? Colours::text : Colours::textDim);
            g.setFont (font (rh >= 18.0f ? 13.0f : 12.0f, row < RowMap::kNumNamedDrumLanes));
            g.drawFittedText (rows.getRowName (row), text.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        }
    }
    else
    {
        const float blackW = w * 0.6f;
        for (int row = firstRow; row <= lastRow; ++row)
        {
            const float y = rowAxis.rowTop (row);
            const bool black = rows.isBlackKeyRow (row);
            const int pitch = rows.pitchForRow (row);

            g.setColour (row == hoverRow ? Colours::accent.withAlpha (0.35f) : Colours::keyWhite);
            g.fillRect (x, y, w, rh);

            if (black)
            {
                g.setColour (row == hoverRow ? Colours::accentDeep : Colours::keyBlack);
                g.fillRect (x, y, blackW, rh);
            }

            // Boundary lines between neighbouring white keys (B|C and E|F) and every octave.
            const int pc = pitch % 12;
            if (pc == 0 || pc == 5)
            {
                g.setColour (pc == 0 ? Colours::borderStrong : Colours::background.withAlpha (0.6f));
                g.fillRect (x, y + rh - 1.0f, w, 1.0f);
            }

            if (pc == 0)
            {
                g.setColour (Colours::textDim);
                g.setFont (font (12.0f, pitch == 60));
                g.drawText (pitchName (pitch), juce::Rectangle<float> (x, y + rh * 0.5f - 8.0f, w - 6.0f, 16.0f),
                            juce::Justification::centredRight, false);
            }
        }
    }

    g.restoreState();
}

void PianoRoll::paintPlayhead (juce::Graphics& g)
{
    const float x = timeAxis.toX (playhead);
    if (x < (float) gridArea.getX() || x > (float) gridArea.getRight())
        return;

    if (playhead <= 0.0 && ! playing)
        return;   // nothing useful to show at zero before anything plays

    g.setColour (Colours::text.withAlpha (playing ? 0.9f : 0.55f));
    g.fillRect (x - 0.5f, (float) rulerArea.getY() + 6.0f, 1.5f, (float) (gridArea.getBottom() - rulerArea.getY() - 6));

    juce::Path head;
    head.addTriangle (x - 6.0f, (float) rulerArea.getY() + 4.0f, x + 6.0f, (float) rulerArea.getY() + 4.0f,
                      x, (float) rulerArea.getY() + 12.0f);
    g.fillPath (head);
}

void PianoRoll::paintEmptyState (juce::Graphics& g)
{
    if (emptyTitle.isEmpty())
        return;

    auto area = gridArea.toFloat();
    const float cardW = juce::jmin (440.0f, area.getWidth() - 32.0f);

    juce::AttributedString body;
    body.append (emptyBody, font (14.0f), Colours::textDim);
    body.setJustification (juce::Justification::centredTop);
    body.setLineSpacing (3.0f);
    juce::TextLayout layout;
    layout.createLayout (body, cardW - 48.0f);

    const float cardH = 24.0f + 44.0f + 14.0f + 22.0f + 8.0f + layout.getHeight() + 26.0f;
    auto card = juce::Rectangle<float> (cardW, cardH).withCentre (area.getCentre());

    g.setColour (Colours::surface.withAlpha (0.94f));
    g.fillRoundedRectangle (card, Metrics::radius + 4.0f);
    g.setColour (Colours::border);
    g.drawRoundedRectangle (card.reduced (0.5f), Metrics::radius + 4.0f, 1.0f);

    auto c = card.reduced (24.0f, 24.0f);
    auto iconArea = c.removeFromTop (44.0f).withSizeKeepingCentre (44.0f, 44.0f);
    const auto iconColour = emptyColour.value_or (Colours::accent);
    g.setColour (iconColour.withAlpha (0.12f));
    g.fillEllipse (iconArea);
    drawIcon (g, emptyIcon, iconArea.reduced (11.0f), iconColour);
    c.removeFromTop (14.0f);

    g.setColour (Colours::text);
    g.setFont (font (17.0f, true));
    g.drawFittedText (emptyTitle, c.removeFromTop (22.0f).toNearestInt(), juce::Justification::centred, 1);
    c.removeFromTop (8.0f);
    layout.draw (g, c);
}

} // namespace humscribe::ui

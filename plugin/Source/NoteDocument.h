// The editable list of notes shown in the piano roll, with snapshot-based undo/redo.
// Message thread only. Listeners get a change message after every modification.
#pragma once

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include "hs/Types.h"

#include <vector>

namespace humscribe
{

class NoteDocument : public juce::ChangeBroadcaster
{
public:
    NoteDocument() = default;

    const std::vector<hs::Note>& getNotes() const noexcept { return current.notes; }

    /** Which engine produced the notes. Drums means pitches are General MIDI drum notes
        and the piano roll should show named drum lanes. */
    hs::Mode getKind() const noexcept { return current.kind; }

    bool isEmpty() const noexcept { return current.notes.empty(); }

    /** Increments on every change, before the (asynchronous) change message is sent, so a
        listener can tell synchronously that indices it holds may be stale. */
    juce::uint64 getRevision() const noexcept { return revision; }

    /** Replaces the notes as one undoable step (used by edits such as delete, add, quantize). */
    void setNotes (std::vector<hs::Note> notes, const juce::String& actionName);

    /** Replaces notes and kind as one undoable step (used when analysis or re-detection finishes). */
    void setNotes (std::vector<hs::Note> notes, hs::Mode kind, const juce::String& actionName);

    /** Mouse drags: call beginGesture() on mouse down, setNotesLive() while dragging
        (no history), then endGesture() on mouse up to commit a single undo step.
        endGesture() does nothing if the notes did not change. */
    void beginGesture();
    void setNotesLive (std::vector<hs::Note> notes);
    void endGesture (const juce::String& actionName);
    bool isInGesture() const noexcept { return inGesture; }

    bool canUndo() const noexcept { return ! undoStack.empty(); }
    bool canRedo() const noexcept { return ! redoStack.empty(); }
    juce::String getUndoName() const { return undoStack.empty() ? juce::String() : undoStack.back().name; }
    juce::String getRedoName() const { return redoStack.empty() ? juce::String() : redoStack.back().name; }
    bool undo();
    bool redo();

    /** Removes all notes and forgets the history (new recording / new file). */
    void clear();

    /** Everything the document holds (notes, kind and undo/redo history), so several documents
        can share one NoteDocument: layers swap their state in and out when the user switches. */
    struct State;
    State takeState();                 // leaves this document empty (with notification)
    void restoreState (State&& state); // replaces everything (with notification)

    /** Persistence for the plugin state. History is not saved. */
    juce::ValueTree toValueTree() const;
    void fromValueTree (const juce::ValueTree& tree);

    static constexpr int kMaxUndoSteps = 100;

private:
    struct Snapshot
    {
        std::vector<hs::Note> notes;
        hs::Mode kind = hs::Mode::Voice;
    };

    struct HistoryEntry
    {
        Snapshot snapshot;   // the state to return to
        juce::String name;
    };

    void pushUndo (const juce::String& name);
    static void sanitise (std::vector<hs::Note>& notes);
    static bool sameNotes (const std::vector<hs::Note>& a, const std::vector<hs::Note>& b);

    void notifyChanged() { ++revision; sendChangeMessage(); }

    Snapshot current;
    Snapshot gestureStart;
    bool inGesture = false;
    juce::uint64 revision = 0;
    std::vector<HistoryEntry> undoStack, redoStack;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteDocument)

public:
    struct State
    {
        Snapshot current;
        std::vector<HistoryEntry> undoStack, redoStack;
    };
};

} // namespace humscribe

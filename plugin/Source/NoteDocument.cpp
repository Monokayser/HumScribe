#include "NoteDocument.h"

#include <algorithm>
#include <cmath>

namespace humscribe
{

void NoteDocument::sanitise (std::vector<hs::Note>& notes)
{
    // Nothing HumScribe records or imports is longer than ten minutes. Notes from damaged or
    // hostile project data that start beyond an hour are dropped; longer ones are clipped, so
    // timeline, playback positions and MIDI ticks stay in range.
    static constexpr double kMaxSeconds = 3600.0;
    notes.erase (std::remove_if (notes.begin(), notes.end(),
                                 [] (const hs::Note& n) { return ! std::isfinite (n.start) || n.start >= kMaxSeconds; }),
                 notes.end());

    for (auto& n : notes)
    {
        if (std::isfinite (n.end) && n.end > kMaxSeconds) n.end = kMaxSeconds;
        if (! std::isfinite (n.start) || n.start < 0.0) n.start = 0.0;
        if (! std::isfinite (n.end) || n.end < n.start + 0.005) n.end = n.start + 0.005;
        n.pitch = juce::jlimit (0, 127, n.pitch);
        n.velocity = juce::jlimit (1.0f / 127.0f, 1.0f, std::isfinite (n.velocity) ? n.velocity : 0.8f);
        n.confidence = juce::jlimit (0.0f, 1.0f, std::isfinite (n.confidence) ? n.confidence : 1.0f);
    }

    std::stable_sort (notes.begin(), notes.end(), [] (const hs::Note& a, const hs::Note& b)
    {
        return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    });
}

bool NoteDocument::sameNotes (const std::vector<hs::Note>& a, const std::vector<hs::Note>& b)
{
    if (a.size() != b.size())
        return false;

    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].start != b[i].start || a[i].end != b[i].end || a[i].pitch != b[i].pitch
            || a[i].velocity != b[i].velocity || a[i].confidence != b[i].confidence || a[i].muted != b[i].muted)
            return false;

    return true;
}

void NoteDocument::pushUndo (const juce::String& name)
{
    undoStack.push_back ({ current, name });
    if ((int) undoStack.size() > kMaxUndoSteps)
        undoStack.erase (undoStack.begin());
    redoStack.clear();
}

void NoteDocument::setNotes (std::vector<hs::Note> notes, const juce::String& actionName)
{
    setNotes (std::move (notes), current.kind, actionName);
}

void NoteDocument::setNotes (std::vector<hs::Note> notes, hs::Mode kind, const juce::String& actionName)
{
    sanitise (notes);
    inGesture = false;

    if (kind == current.kind && sameNotes (notes, current.notes))
        return;

    pushUndo (actionName);
    current.notes = std::move (notes);
    current.kind = kind;
    notifyChanged();
}

void NoteDocument::beginGesture()
{
    gestureStart = current;
    inGesture = true;
}

void NoteDocument::setNotesLive (std::vector<hs::Note> notes)
{
    if (! inGesture)
        beginGesture();

    sanitise (notes);
    current.notes = std::move (notes);
    notifyChanged();
}

void NoteDocument::endGesture (const juce::String& actionName)
{
    if (! inGesture)
        return;

    inGesture = false;

    if (sameNotes (gestureStart.notes, current.notes))
        return;

    undoStack.push_back ({ std::move (gestureStart), actionName });
    if ((int) undoStack.size() > kMaxUndoSteps)
        undoStack.erase (undoStack.begin());
    redoStack.clear();
    gestureStart = {};
    notifyChanged();
}

bool NoteDocument::undo()
{
    if (inGesture)
        endGesture ("Edit");

    if (undoStack.empty())
        return false;

    auto entry = std::move (undoStack.back());
    undoStack.pop_back();
    redoStack.push_back ({ std::move (current), entry.name });
    current = std::move (entry.snapshot);
    notifyChanged();
    return true;
}

bool NoteDocument::redo()
{
    if (inGesture)
        endGesture ("Edit");

    if (redoStack.empty())
        return false;

    auto entry = std::move (redoStack.back());
    redoStack.pop_back();
    undoStack.push_back ({ std::move (current), entry.name });
    current = std::move (entry.snapshot);
    notifyChanged();
    return true;
}

void NoteDocument::clear()
{
    inGesture = false;
    const bool changed = ! current.notes.empty() || ! undoStack.empty() || ! redoStack.empty();
    current.notes.clear();
    undoStack.clear();
    redoStack.clear();
    if (changed)
        notifyChanged();
}

NoteDocument::State NoteDocument::takeState()
{
    if (inGesture)
        endGesture ("Edit");
    State state { std::move (current), std::move (undoStack), std::move (redoStack) };
    current = Snapshot {};
    undoStack.clear();
    redoStack.clear();
    notifyChanged();
    return state;
}

void NoteDocument::restoreState (State&& state)
{
    inGesture = false;
    current = std::move (state.current);
    sanitise (current.notes);
    undoStack = std::move (state.undoStack);
    redoStack = std::move (state.redoStack);
    notifyChanged();
}

juce::ValueTree NoteDocument::toValueTree() const
{
    juce::ValueTree tree ("NOTES");
    tree.setProperty ("kind", (int) current.kind, nullptr);

    // Compact text form: "start end pitch velocity confidence muted;" per note (older files have no muted field).
    juce::String text;
    text.preallocateBytes (current.notes.size() * 40);
    for (const auto& n : current.notes)
        text << juce::String (n.start, 5) << ' ' << juce::String (n.end, 5) << ' ' << n.pitch << ' '
             << juce::String (n.velocity, 3) << ' ' << juce::String (n.confidence, 2) << ' ' << (n.muted ? 1 : 0) << ';';
    tree.setProperty ("data", text, nullptr);
    return tree;
}

void NoteDocument::fromValueTree (const juce::ValueTree& tree)
{
    Snapshot loaded;

    if (tree.isValid() && tree.hasType ("NOTES"))
    {
        loaded.kind = (hs::Mode) juce::jlimit (0, 2, (int) tree.getProperty ("kind", 0));

        juce::StringArray entries;
        entries.addTokens (tree.getProperty ("data").toString(), ";", "");
        loaded.notes.reserve ((size_t) entries.size());

        for (const auto& entry : entries)
        {
            juce::StringArray fields;
            fields.addTokens (entry, " ", "");
            if (fields.size() < 4)
                continue;

            hs::Note n;
            n.start = fields[0].getDoubleValue();
            n.end = fields[1].getDoubleValue();
            n.pitch = fields[2].getIntValue();
            n.velocity = fields[3].getFloatValue();
            n.confidence = fields.size() > 4 ? fields[4].getFloatValue() : 1.0f;
            n.muted = fields.size() > 5 && fields[5].getIntValue() != 0;
            loaded.notes.push_back (n);
        }
    }

    sanitise (loaded.notes);
    inGesture = false;
    current = std::move (loaded);
    undoStack.clear();
    redoStack.clear();
    notifyChanged();
}

} // namespace humscribe

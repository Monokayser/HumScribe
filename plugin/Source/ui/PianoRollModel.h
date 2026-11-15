// Pure piano-roll logic with no Component dependency, so it can be unit-checked headlessly:
// time <-> x, row <-> y, pitch <-> row (including named drum lanes), snapping, hit-testing,
// visible-range lookup and selection re-mapping after document changes.
#pragma once

#include <juce_graphics/juce_graphics.h>

#include "hs/Types.h"

#include <array>
#include <vector>

namespace humscribe::ui
{

/** Horizontal mapping. originX is the screen x of startSeconds. */
struct TimeAxis
{
    double pixelsPerSecond = 100.0;
    double startSeconds = 0.0;
    float originX = 0.0f;

    float toX (double seconds) const noexcept { return originX + (float) ((seconds - startSeconds) * pixelsPerSecond); }
    double toSeconds (float x) const noexcept { return startSeconds + (double) (x - originX) / pixelsPerSecond; }
    double secondsForWidth (float width) const noexcept { return (double) width / pixelsPerSecond; }
};

/** Which pitch each row shows, top to bottom. Pitched: 127 at the top down to 0.
    Drums: the seven named lanes (Kick ... Perc) followed by any other pitch present. */
class RowMap
{
public:
    RowMap() { setPitched(); }

    void setPitched();
    void setDrums (const std::vector<hs::Note>& notes);

    bool isDrums() const noexcept { return drums; }
    int getNumRows() const noexcept { return (int) rowPitches.size(); }
    int pitchForRow (int row) const noexcept;
    /** -1 if the pitch has no row (only possible in drum mode). */
    int rowForPitch (int pitch) const noexcept;
    juce::String getRowName (int row) const;
    bool isBlackKeyRow (int row) const noexcept;
    bool isOctaveStartRow (int row) const noexcept;   // a C in pitched mode

    /** Number of named lanes (the first rows) in drum mode. */
    static constexpr int kNumNamedDrumLanes = hs::kNumDrumClasses;

private:
    bool drums = false;
    std::vector<int> rowPitches;
    std::array<int, 128> pitchToRow {};
};

/** Vertical mapping in pixels. scrollY is the content offset (0 = first row at the top). */
struct RowAxis
{
    float rowHeight = 12.0f;
    float scrollY = 0.0f;
    float originY = 0.0f;

    float rowTop (int row) const noexcept { return originY + (float) row * rowHeight - scrollY; }
    int rowAt (float y) const noexcept { return (int) std::floor ((y - originY + scrollY) / rowHeight); }
};

/** Snaps to the nearest multiple of gridSeconds (from time 0). gridSeconds <= 0 disables it. */
double snapToGrid (double seconds, double gridSeconds) noexcept;

/** Delta that moves `anchor + rawDelta` onto the grid, so a group keeps its internal spacing. */
double snappedDelta (double anchor, double rawDelta, double gridSeconds, bool snapEnabled) noexcept;

enum class HitZone { None, Body, LeftEdge, RightEdge };

struct Hit
{
    int index = -1;
    HitZone zone = HitZone::None;
};

/** Minimum drawn width of a note in pixels (drum hits are short, so they get a wider minimum). */
float minimumNoteWidth (bool drums) noexcept;

/** Screen rectangle of a note. */
juce::Rectangle<float> noteBounds (const hs::Note&, const TimeAxis&, const RowMap&, const RowAxis&, bool drums);

/** Index of the first note that could be visible at startSeconds, given the longest note length.
    Relies on the notes being sorted by start time (NoteDocument guarantees this). */
int firstPossiblyVisible (const std::vector<hs::Note>& notes, double startSeconds, double maxNoteLength);

/** Finds the top-most note under a point. Edge zones are edgePixels wide (narrower on tiny notes). */
Hit hitTest (const std::vector<hs::Note>& notes, double maxNoteLength, const TimeAxis&, const RowMap&,
             const RowAxis&, juce::Point<float> p, float edgePixels = 6.0f);

/** Indices of notes intersecting a screen rectangle. */
std::vector<int> notesInRect (const std::vector<hs::Note>& notes, double maxNoteLength, const TimeAxis&,
                              const RowMap&, const RowAxis&, juce::Rectangle<float> r);

/** Re-finds previously selected notes (by value) in a changed note list. Values that no longer
    exist are dropped, which is how replaced notes (re-detection, undo) clear the selection. */
std::vector<int> remapSelection (const std::vector<hs::Note>& notes, std::vector<hs::Note> selectedValues);

double longestNote (const std::vector<hs::Note>& notes) noexcept;

/** "C4" style name (MIDI 60 = C4). */
juce::String pitchName (int midiPitch);

/** General MIDI percussion name for a pitch, or "Note N" outside the GM range. */
juce::String gmDrumName (int midiPitch);

/** The same clean-up the document applies, so values match exactly after a round trip. */
hs::Note sanitisedNote (hs::Note);

} // namespace humscribe::ui

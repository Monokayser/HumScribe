// HumScribe engine - musical post-processing applied to a list of notes.
#pragma once

#include "Types.h"

namespace hs
{

enum class Scale : int
{
    Chromatic = 0,   // no correction
    Major,
    Minor,
    MajorPentatonic,
    MinorPentatonic,
    Dorian,
    Mixolydian,
    HarmonicMinor,
    Blues,
    Count
};

const char* scaleName (Scale s);

struct QuantizeOptions
{
    double bpm = 120.0;
    int division = 16;       // grid steps per whole note: 4, 8, 16 or 32
    bool triplet = false;    // 2/3-length grid steps
    float strength = 1.0f;   // 0..1, how far each start moves toward the grid
    bool quantizeEnds = true; // also snap note ends (length stays at least one grid step)
};

/** Length of one grid step in seconds. */
double gridSeconds (const QuantizeOptions& options);

/** Sorts by start time, then pitch. */
void sortNotes (std::vector<Note>& notes);

/** Moves note starts (and optionally ends) toward the tempo grid. */
void quantize (std::vector<Note>& notes, const QuantizeOptions& options);

/** Result of automatic key detection. */
struct ScaleGuess
{
    int root = 0;                     // pitch class 0..11 (0 = C)
    Scale scale = Scale::Chromatic;   // Major or Minor; Chromatic when there is too little material
    float confidence = 0.0f;          // 0..1: how clearly this key beats the next best one
};

/** Detects the key of a melody or chord progression (Krumhansl–Kessler key profiles correlated with
    a duration- and velocity-weighted pitch-class histogram; major and natural minor). Muted notes
    are ignored. Returns Scale::Chromatic when fewer than 4 notes or 3 pitch classes are present. */
ScaleGuess detectScale (const std::vector<Note>& notes);

/** Moves every pitch to the nearest pitch of the scale (ties resolve downward). */
void snapToScale (std::vector<Note>& notes, int rootPitchClass, Scale scale);

/** Tuning of correctStrayNotes. */
struct StrayNoteOptions
{
    float minConfidence = 0.5f;  // below this the key is too uncertain to correct anything
    double keepShare = 0.08;     // out-of-key pitch classes with at least this share of the
                                 // (duration x velocity weighted) performance are intentional
    double maxSeconds = 0.2;     // only notes shorter than this are slips; a held note is meant
};

/** Auto scale correction: moves only stray out-of-key notes (short slips) to the nearest pitch of
    the detected key. Held notes and pitch classes the performance uses often are kept, a minor key
    also accepts its raised 6th and 7th (melodic and harmonic minor), nothing changes when the key
    is not confident, and muted notes are left alone. Returns the number of notes moved.
    Measured on real singing (QA-201): strict snapping to the right key lowered note F1 from 0.69
    to 0.63, because almost every out-of-key note was really sung; slips under 0.2 s were the
    notes it fixed. */
int correctStrayNotes (std::vector<Note>& notes, const ScaleGuess& key, const StrayNoteOptions& options = {});

/** Shifts pitches, clamping to 0..127. */
void transpose (std::vector<Note>& notes, int semitones);

/** Joins same-pitch notes whose gap is at most maxGapSeconds. */
void mergeAdjacent (std::vector<Note>& notes, double maxGapSeconds);

/** Trims or removes same-pitch overlaps so the result is valid MIDI. */
void removeOverlaps (std::vector<Note>& notes);

/** Drops notes shorter than minSeconds. */
void removeShort (std::vector<Note>& notes, double minSeconds);

/** Estimates tempo from note start times (inter-onset histogram). Returns 0 if unknown. */
double estimateTempoFromNotes (const std::vector<Note>& notes);

} // namespace hs

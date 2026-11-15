// HumScribe engine - user-facing detection settings.
//
// Every engine is split into two stages:
//   analyze*()  expensive, runs once per recording, takes no user settings
//   decode*()   cheap (milliseconds), turns the stored analysis into notes
// so moving a knob re-decodes instantly without re-analysing the audio.
#pragma once

namespace hs
{

struct VoiceSettings
{
    float sensitivity = 0.5f;   // 0..1. Higher accepts quieter / breathier / less clearly pitched sound.
    float minNoteMs = 90.0f;    // shorter notes are merged into a neighbour or dropped
    float smoothing = 0.5f;     // 0..1. Higher tolerates more vibrato / drift before starting a new note.
    bool splitRepeated = true;  // split a held pitch when it is re-articulated ("da-da-da")
    float mergeGapMs = 60.0f;   // same-pitch notes closer than this are joined
};

struct DrumSettings
{
    float sensitivity = 0.5f;   // 0..1. Higher keeps weaker hits (ghost notes); lower keeps only strong ones.
    float minGapMs = 40.0f;     // hits of the same class closer than this are treated as one
};

struct InstrumentSettings
{
    float sensitivity = 0.5f;   // 0..1. 0.5 corresponds to Basic Pitch defaults (note 0.3, onset 0.5).
    float minNoteMs = 110.0f;   // Basic Pitch default is ~128 ms
    bool monophonic = false;    // keep only the strongest note at any time
    int minPitch = 21;          // A0
    int maxPitch = 108;         // C8
};

struct Settings
{
    VoiceSettings voice;
    DrumSettings drums;
    InstrumentSettings instrument;
};

} // namespace hs

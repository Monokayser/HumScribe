// HumScribe engine - results of the expensive analysis stage.
// These are plain data so they can be kept by the plugin and re-decoded at will.
#pragma once

#include "Types.h"

#include <array>

namespace hs
{

/** Frame-wise pitch track of a monophonic source. All vectors have the same length. */
struct VoiceAnalysis
{
    double frameRate = 0.0;            // frames per second
    std::vector<float> midiPitch;      // fractional MIDI pitch of the best candidate; 0 when there is none
    std::vector<float> voicedProb;     // 0..1 probability that the frame is pitched
    std::vector<float> levelDb;        // RMS level in dBFS (floor about -100)
    std::vector<float> onsetStrength;  // >= 0, normalised so a clear note attack is about 1

    size_t numFrames() const { return midiPitch.size(); }
};

/** One detected percussive event. */
struct DrumHit
{
    double time = 0.0;                           // seconds
    float strength = 0.0f;                       // 0..1 detection strength relative to the loudest hit
    float velocity = 0.8f;                       // 0..1 suggested MIDI velocity
    DrumClass cls = DrumClass::Perc;             // most likely class
    float confidence = 0.0f;                     // 0..1 certainty of `cls`
    std::array<float, kNumDrumClasses> scores {}; // per-class scores, sum to 1
};

struct DrumAnalysis
{
    std::vector<DrumHit> hits;  // sorted by time; simultaneous hits of different classes are separate entries
};

/** Basic Pitch posteriorgrams. Row-major [frame][pitch], 88 pitches starting at MIDI 21 (A0). */
struct PolyAnalysis
{
    static constexpr int kNumPitches = 88;
    static constexpr int kLowestMidi = 21;

    double frameRate = 22050.0 / 256.0;  // ~86.13 frames per second
    int numFrames = 0;
    std::vector<float> note;   // numFrames * 88, probability the pitch is sounding
    std::vector<float> onset;  // numFrames * 88, probability the pitch starts here
};

/** Everything the engine learned about one clip. Only the member matching `mode` is filled. */
struct Analysis
{
    bool ok = false;
    std::string error;       // human readable, set when !ok
    Mode mode = Mode::Voice;
    double duration = 0.0;   // seconds of audio analysed
    double bpm = 0.0;        // estimated tempo, 0 when no confident estimate

    VoiceAnalysis voice;
    DrumAnalysis drums;
    PolyAnalysis poly;
};

} // namespace hs

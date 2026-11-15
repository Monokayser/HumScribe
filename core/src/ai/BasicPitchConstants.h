// Constants of Spotify's Basic Pitch model (ICASSP 2022, "nmp"), taken from
// basic_pitch/constants.py, inference.py and note_creation.py (Apache-2.0,
// https://github.com/spotify/basic-pitch).
#pragma once

namespace hs
{
namespace bp
{
    constexpr double kSampleRate = 22050.0;
    constexpr int kFftHop = 256;
    constexpr int kWindowSamples = 43844;            // AUDIO_N_SAMPLES = 2 s * 22050 - 256
    constexpr int kWindowFrames = 172;               // ANNOT_N_FRAMES  = 2 s * (22050 // 256)
    constexpr int kNumPitches = 88;
    constexpr int kLowestMidi = 21;                  // MIDI_OFFSET

    constexpr int kOverlapFrames = 30;               // DEFAULT_OVERLAPPING_FRAMES
    constexpr int kOverlapSamples = kOverlapFrames * kFftHop;         // 7680
    constexpr int kHopSamples = kWindowSamples - kOverlapSamples;     // 36164
    constexpr int kLeadInSamples = kOverlapSamples / 2;               // zeros prepended to the audio
    constexpr int kTrimFrames = kOverlapFrames / 2;                   // dropped from each side of a window
    constexpr int kFramesPerWindow = kWindowFrames - kOverlapFrames;  // 142 frames kept per window

    constexpr int kEnergyTolerance = 11;             // energy_tol
    constexpr double kMagicAlignmentOffset = 0.0018; // MAGIC_ALIGNMENT_OFFSET (seconds)

    constexpr const char* kInputName = "serving_default_input_2:0";
    constexpr const char* kNoteOutputName = "StatefulPartitionedCall:1";
    constexpr const char* kOnsetOutputName = "StatefulPartitionedCall:2";
}
}

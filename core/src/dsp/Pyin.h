// HumScribe engine - probabilistic YIN (Mauch & Dixon 2014) pitch tracker.
#pragma once

#include "hs/Types.h"

#include <vector>

namespace hs
{
namespace dsp
{

struct PyinConfig
{
    double sampleRate = 22050.0;
    int hop = 256;              // ~11.6 ms at 22.05 kHz
    int window = 1024;          // YIN integration window
    double minMidi = 35.0;      // ~62 Hz, below low male humming
    double maxMidi = 96.0;      // ~2.1 kHz, high whistling
    double binsPerSemitone = 5.0;
    double maxSemitonesPerSecond = 430.0;  // pitch HMM transition width (librosa's 35.9 octaves/s)
    double switchProb = 0.01;   // voiced <-> unvoiced transition probability
};

struct PyinResult
{
    std::vector<float> midi;        // fractional MIDI, 0 when no pitch is available
    std::vector<float> voicedProb;  // 0..1
};

/** Runs pYIN on `x` (already at config.sampleRate). Frame f is centred on sample f * hop.
    Returns false when cancelled. Progress is reported within [p0, p1]. */
bool runPyin (const std::vector<float>& x, const PyinConfig& config, PyinResult& result,
              const RunContext& ctx, float p0, float p1);

} // namespace dsp
} // namespace hs

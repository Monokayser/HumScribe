// HumScribe engine - internal view of the drum analyser, for evaluation tools and tests.
// Not part of the public contract (core/include/hs); analyzeDrums() is the public entry point.
#pragma once

#include "hs/Analysis.h"

#include <array>

namespace hs
{
namespace dsp
{

constexpr int kDrumBands = 14;
constexpr double kDrumBandEdges[kDrumBands + 1] = { 30, 60, 100, 150, 250, 400, 600, 1000, 1600, 2500, 4000, 6000, 8000, 11000, 16000 };

/** Per-onset measurements the classifier works from. Energies are linear band powers of a
    23 ms Hann-windowed FFT: `pre` ends 3 ms before the onset, `post` starts 2 ms before it,
    `late1` starts 25 ms and `late2` 70 ms after it. */
struct DrumOnsetInfo
{
    double time = 0.0;
    float salience = 0.0f;   // onset-function peak relative to its adaptive threshold (>= 1 when picked)
    float highDecayDbPerSec = -1.0f;  // > 5 kHz decay rate up to the next onset, -1 when unknown
    std::array<float, 3> prob {};     // detector outputs: low drum, snare, hat family
    std::array<float, kDrumBands> pre {}, post {}, late1 {}, late2 {};
};

/** Writes the classifier features of one onset (order documented in DrumModel.h; must stay
    in step with core/src/dsp/tools/train_drum_model.py). `out` holds kDrumModelFeatures values. */
void drumModelFeatures (const DrumOnsetInfo& onset, double* out);

/** Probabilities of a low drum (kick / tom), a snare and a hat-family hit (closed / open hat,
    cymbal) at this onset. Returns false (all zero) when the onset carries no energy. */
bool drumDetectorProbabilities (const DrumOnsetInfo& onset, std::array<float, 3>& prob);

/** analyzeDrums() plus the per-onset measurements (one entry per candidate onset). */
DrumAnalysis analyzeDrumsDetailed (AudioView audio, const RunContext& ctx, std::vector<DrumOnsetInfo>* onsets);

} // namespace dsp
} // namespace hs

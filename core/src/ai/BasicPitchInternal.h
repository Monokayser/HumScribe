// HumScribe engine - Basic Pitch helpers shared by the model, the decoder and tests/ai.
// Not part of the public contract.
#pragma once

#include "BasicPitchConstants.h"

#include <cmath>
#include <cstddef>

namespace hs
{
namespace bp
{

/** ONNX Runtime session settings. The defaults are the measured choices (tests/ai/
    test_performance.cpp, Ryzen 5 2400G, 30 s clip); tests may change them to compare.
      batch 1: 688 ms, batch 4: 633 ms, batch 8: 614 ms. Batch 1 is kept: one window is
               ~45 ms, which honours the ~50 ms cancel/progress rule; batch 4 would not.
      arena off: ~14-17 MB private idle after analysis; on: ~29 MB, for ~6 % speed.
      spinning on: no gain (832 vs 688 ms at batch 1) and it burns CPU next to the DAW. */
struct RuntimeTuning
{
    int batchSize = 1;          // windows per Run() call
    bool cpuArena = false;      // ORT's CPU memory arena keeps its peak allocation after a run
    int intraOpThreads = 0;     // 0 = automatic (half the logical cores, 1..4)
    bool allowSpinning = false; // spinning worker threads burn CPU between runs: bad inside a DAW
};

RuntimeTuning& runtimeTuning();

/** Number of stitched frames Basic Pitch keeps for `numSamples` of 22.05 kHz audio:
    int(len / hop * 142), evaluated in double exactly like the Python reference. */
inline int expectedFrames (size_t numSamples)
{
    return (int) ((double) numSamples / (double) kHopSamples * (double) kFramesPerWindow);
}

/** basic_pitch.note_creation.model_frames_to_time for a single frame. Note that Basic Pitch
    divides by 172 (not the 142 frames actually kept per window); together with its
    alignment constant this keeps the average slope right and is reproduced verbatim. */
inline double frameToSeconds (int frame)
{
    const double originalTime = (double) frame * kFftHop / kSampleRate;
    const double windowNumber = std::floor ((double) frame / (double) kWindowFrames);
    const double windowOffset = ((double) kFftHop / kSampleRate) * ((double) kWindowFrames - ((double) kWindowSamples / kFftHop))
                              + kMagicAlignmentOffset;
    return originalTime - windowOffset * windowNumber;
}

/** Sensitivity (0..1) -> thresholds. Piecewise linear, both monotonically decreasing, and
    exactly Basic Pitch's defaults (onset 0.5, frame 0.3) at 0.5:
        onset = 0.5 + (0.5 - s) * 0.7                    0.85 .. 0.15
        frame = 0.3 + (0.5 - s) * 0.5   (s <= 0.5)       0.55 .. 0.30
                0.3 - (s - 0.5) * 0.3   (s >  0.5)       0.30 .. 0.15
    The floor of 0.15 keeps the top of the knob usable: at 0.1/0.1 a busy 30 s piece
    decodes into thousands of fragments. Mirrored in tools/python/make_reference.py
    (thresholds_for_sensitivity). */
inline double clampSensitivity (float sensitivity)
{
    if (! std::isfinite (sensitivity))
        return 0.5;
    return sensitivity < 0.0f ? 0.0 : (sensitivity > 1.0f ? 1.0 : (double) sensitivity);
}

inline double onsetThreshold (float sensitivity)
{
    const double s = clampSensitivity (sensitivity);
    return 0.5 + (0.5 - s) * 0.7;
}

inline double frameThreshold (float sensitivity)
{
    const double s = clampSensitivity (sensitivity);
    return s <= 0.5 ? 0.3 + (0.5 - s) * 0.5 : 0.3 - (s - 0.5) * 0.3;
}

/** Minimum note length in frames: np.round(ms / 1000 * (22050 / 256)), round-half-even. */
inline int minNoteFrames (float minNoteMs)
{
    if (! std::isfinite (minNoteMs) || minNoteMs <= 0.0f)
        return 0;
    const double ms = minNoteMs > 60000.0f ? 60000.0 : (double) minNoteMs;
    return (int) std::nearbyint (ms / 1000.0 * (kSampleRate / kFftHop));
}

} // namespace bp
} // namespace hs

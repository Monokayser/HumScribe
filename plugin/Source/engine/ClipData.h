// Mono audio clip (recorded take or imported file) with a min/max peak summary for drawing.
#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace humscribe::engine
{

/** Samples per entry of the peak summary. */
constexpr int kPeakBlock = 256;

struct AudioClip
{
    std::vector<float> samples;
    double sampleRate = 44100.0;
    std::vector<float> peakMin, peakMax;   // one entry per kPeakBlock samples (last may be partial)

    double lengthSeconds() const noexcept
    {
        return sampleRate > 0.0 ? (double) samples.size() / sampleRate : 0.0;
    }

    /** Largest absolute sample value (from the peak summary). */
    float absolutePeak() const noexcept;
};

/** Appends samples and keeps the peak summary current. Grows storage in large steps so the
    cost stays proportional to the take length without reallocating on every call. */
void appendToClip (AudioClip& clip, const float* data, size_t numSamples);

/** Recomputes the whole peak summary (after a bulk load). */
void rebuildPeaks (AudioClip& clip);

/** Min/max per bin between two times. Bins narrower than a few peak blocks are computed from
    the raw samples, so a fully zoomed-in view (or a test) sees the exact sample values. */
void computeWaveformPeaks (const AudioClip& clip, double startSeconds, double endSeconds, int numBins,
                           std::vector<float>& mins, std::vector<float>& maxs);

/** 4-point Hermite interpolation at a fractional sample position; 0 outside the clip. */
float readInterpolated (const AudioClip& clip, double position) noexcept;

} // namespace humscribe::engine

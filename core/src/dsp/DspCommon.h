// HumScribe engine - small DSP toolkit shared by the voice, drum and tempo engines.
#pragma once

#include "hs/Types.h"

#include <cmath>
#include <vector>

namespace hs
{
namespace dsp
{

constexpr double kPi = 3.14159265358979323846;

/** In-place iterative radix-2 complex FFT on split real / imaginary arrays (unnormalised). */
class Fft
{
public:
    explicit Fft (int size);

    int size() const { return n; }
    void transform (float* re, float* im, bool inverse) const;

    /** Separates the spectra of two real signals that were transformed together as
        re = a, im = b. Writes bins 0..n/2 of each spectrum (n/2 + 1 values). */
    void splitTwoReal (const float* re, const float* im,
                       float* aRe, float* aIm, float* bRe, float* bIm) const;

private:
    int n = 0;
    std::vector<float> cosTable, sinTable;
    std::vector<int> bitReverse;
};

/** Periodic Hann window. */
std::vector<float> hannWindow (int size);

/** Copies the view with NaN / Inf replaced by silence and extreme values clamped, so every
    later stage can trust its input. Returns empty for an empty view, an unusable rate, or
    when ctx is cancelled (polled every ~1 M samples, so long high-rate clips stay cancellable). */
std::vector<float> sanitize (AudioView audio, const RunContext& ctx = {});

/** Removes DC and sub-sonic rumble (second-order Butterworth high-pass, applied in place). */
void highPass (std::vector<float>& x, double sampleRate, double cutoffHz);

/** Kaiser-windowed sinc resampler that polls cancellation and reports progress in
    [progressStart, progressEnd]. Returns false when cancelled. */
bool resample (const std::vector<float>& in, double inRate, double outRate, std::vector<float>& out,
               const RunContext& ctx, float progressStart, float progressEnd);

/** q-quantile (0..1) by partial sort of a copy. Returns 0 for an empty input. */
float quantile (std::vector<float> values, float q);

inline bool usableSampleRate (double sr) { return std::isfinite (sr) && sr >= 1000.0 && sr <= 1.0e6; }

inline float clamp01 (float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

} // namespace dsp
} // namespace hs

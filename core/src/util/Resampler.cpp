#include "hs/Resampler.h"

#include <algorithm>
#include <cmath>

namespace hs
{
namespace
{
    constexpr int kZeroCrossings = 16;     // filter half-width in (cutoff-scaled) samples
    constexpr int kTableResolution = 512;  // table entries per zero crossing
    constexpr double kKaiserBeta = 8.6;    // about -85 dB stop band
    constexpr double kPi = 3.14159265358979323846;

    double besselI0 (double x)
    {
        double sum = 1.0, term = 1.0;
        const double half = x * 0.5;
        for (int k = 1; k < 40; ++k)
        {
            term *= (half / k) * (half / k);
            sum += term;
            if (term < 1e-12 * sum)
                break;
        }
        return sum;
    }

    /** Kaiser-windowed sinc sampled on [0, kZeroCrossings]; symmetric, so only one side is stored. */
    const std::vector<float>& kernelTable()
    {
        static const std::vector<float> table = []
        {
            const int n = kZeroCrossings * kTableResolution;
            std::vector<float> t ((size_t) n + 2);
            const double i0Beta = besselI0 (kKaiserBeta);
            for (int i = 0; i <= n; ++i)
            {
                const double x = (double) i / kTableResolution;
                const double sinc = x == 0.0 ? 1.0 : std::sin (kPi * x) / (kPi * x);
                const double r = x / kZeroCrossings;
                const double window = besselI0 (kKaiserBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0Beta;
                t[(size_t) i] = (float) (sinc * window);
            }
            t[(size_t) n + 1] = 0.0f;
            return t;
        }();
        return table;
    }
}

std::vector<float> resample (const float* input, size_t numSamples, double inputRate, double outputRate)
{
    if (input == nullptr || numSamples == 0 || inputRate <= 0.0 || outputRate <= 0.0)
        return {};

    if (std::abs (inputRate - outputRate) < 1e-6)
        return std::vector<float> (input, input + numSamples);

    const double ratio = outputRate / inputRate;
    // Cut-off relative to the input Nyquist; a little below the lower Nyquist to keep the
    // transition band out of the pass band.
    const double cutoff = std::min (1.0, ratio) * 0.94;
    const double halfWidth = kZeroCrossings / cutoff;  // in input samples
    const size_t outputSize = (size_t) std::max (1.0, std::floor ((double) numSamples * ratio + 0.5));
    const auto& table = kernelTable();
    const double tableScale = cutoff * kTableResolution;
    const long long last = (long long) numSamples - 1;

    std::vector<float> output (outputSize);

    for (size_t i = 0; i < outputSize; ++i)
    {
        const double centre = (double) i / ratio;
        long long left = (long long) std::ceil (centre - halfWidth);
        long long right = (long long) std::floor (centre + halfWidth);
        left = std::max (left, 0LL);
        right = std::min (right, last);

        double sum = 0.0;
        for (long long j = left; j <= right; ++j)
        {
            const double pos = std::abs (centre - (double) j) * tableScale;
            const size_t index = (size_t) pos;
            const double frac = pos - (double) index;
            const double k = table[index] + (table[index + 1] - table[index]) * frac;
            sum += input[(size_t) j] * k;
        }
        output[i] = (float) (sum * cutoff);
    }

    return output;
}

} // namespace hs

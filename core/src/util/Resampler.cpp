#include "hs/Resampler.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace hs
{
namespace
{
    constexpr int kZeroCrossings = 16;     // filter half-width in (cutoff-scaled) samples
    constexpr int kTableResolution = 512;  // table entries per zero crossing (generic path)
    constexpr double kKaiserBeta = 8.6;    // about -85 dB stop band
    constexpr double kPi = 3.14159265358979323846;
    constexpr int64_t kMaxPhases = 8192;   // largest reduced output step handled by the polyphase path
    constexpr size_t kPollEvery = 8192;    // outputs between cancellation checks (~1-3 ms of work)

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

    /** Kaiser-windowed sinc evaluated at x zero crossings from the centre. */
    double kernel (double x)
    {
        x = std::abs (x);
        if (x >= kZeroCrossings)
            return 0.0;
        static const double i0Beta = besselI0 (kKaiserBeta);
        const double sinc = x < 1e-12 ? 1.0 : std::sin (kPi * x) / (kPi * x);
        const double r = x / kZeroCrossings;
        return sinc * besselI0 (kKaiserBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0Beta;
    }

    /** One side of the kernel sampled on [0, kZeroCrossings], for the generic (irrational ratio) path. */
    const std::vector<float>& kernelTable()
    {
        static const std::vector<float> table = []
        {
            const int n = kZeroCrossings * kTableResolution;
            std::vector<float> t ((size_t) n + 2);
            for (int i = 0; i <= n; ++i)
                t[(size_t) i] = (float) kernel ((double) i / kTableResolution);
            t[(size_t) n + 1] = 0.0f;
            return t;
        }();
        return table;
    }

    int64_t gcd64 (int64_t a, int64_t b)
    {
        while (b != 0) { const int64_t t = a % b; a = b; b = t; }
        return a;
    }

    struct Progress
    {
        const RunContext& ctx;
        float start, end;
        size_t total;

        /** Returns false when cancelled. */
        bool tick (size_t done) const
        {
            if (ctx.cancelled())
                return false;
            if (end > start && total > 0)
                ctx.report (start + (end - start) * (float) ((double) done / (double) total));
            return true;
        }
    };

    /** Rational ratio P/Q (reduced): one precomputed kernel per output phase, so every output
        sample is a plain dot product. Exact kernel values, no table interpolation. */
    bool resamplePolyphase (const float* input, size_t numSamples, int64_t P, int64_t Q, double cutoff,
                            std::vector<float>& output, const Progress& progress)
    {
        const double halfWidth = kZeroCrossings / cutoff;          // input samples
        const int L = (int) std::ceil (halfWidth) + 1;
        const int K = 2 * L + 1;                                    // taps d = -L .. L around floor(centre)
        std::vector<float> bank ((size_t) (P * K));

        for (int64_t phase = 0; phase < P; ++phase)
        {
            const double frac = (double) phase / (double) P;
            float* k = &bank[(size_t) (phase * K)];
            for (int d = -L; d <= L; ++d)
                k[d + L] = (float) (cutoff * kernel ((frac - d) * cutoff));
        }

        const size_t outSize = output.size();
        const long long last = (long long) numSamples - 1;

        for (size_t i = 0; i < outSize; ++i)
        {
            if (i % kPollEvery == 0 && ! progress.tick (i))
                return false;

            const auto pos = (int64_t) i * Q;
            const auto base = (long long) (pos / P);
            const float* k = &bank[(size_t) ((pos % P) * K)];
            const long long first = base - L;

            double sum = 0.0;
            if (first >= 0 && base + L <= last)
            {
                const float* x = input + first;
                for (int t = 0; t < K; ++t)
                    sum += (double) x[t] * k[t];
            }
            else
            {
                for (int t = 0; t < K; ++t)
                {
                    const long long j = first + t;
                    if (j >= 0 && j <= last)
                        sum += (double) input[(size_t) j] * k[t];
                }
            }
            output[i] = (float) sum;
        }
        return true;
    }

    bool resampleGeneric (const float* input, size_t numSamples, double ratio, double cutoff,
                          std::vector<float>& output, const Progress& progress)
    {
        const double halfWidth = kZeroCrossings / cutoff;
        const auto& table = kernelTable();
        const double tableScale = cutoff * kTableResolution;
        const long long last = (long long) numSamples - 1;

        for (size_t i = 0; i < output.size(); ++i)
        {
            if (i % kPollEvery == 0 && ! progress.tick (i))
                return false;

            const double centre = (double) i / ratio;
            const long long left = std::max ((long long) std::ceil (centre - halfWidth), 0LL);
            const long long right = std::min ((long long) std::floor (centre + halfWidth), last);

            double sum = 0.0;
            for (long long j = left; j <= right; ++j)
            {
                const double pos = std::abs (centre - (double) j) * tableScale;
                const size_t index = (size_t) pos;
                const double frac = pos - (double) index;
                sum += input[(size_t) j] * (table[index] + (table[index + 1] - table[index]) * frac);
            }
            output[i] = (float) (sum * cutoff);
        }
        return true;
    }
}

bool resample (const float* input, size_t numSamples, double inputRate, double outputRate,
               std::vector<float>& output, const RunContext& ctx, float progressStart, float progressEnd)
{
    output.clear();
    if (input == nullptr || numSamples == 0 || ! (inputRate > 0.0) || ! (outputRate > 0.0)
        || ! std::isfinite (inputRate) || ! std::isfinite (outputRate))
        return false;

    if (std::abs (inputRate - outputRate) < 1e-6)
    {
        output.assign (input, input + numSamples);
        return ! ctx.cancelled();
    }

    const double ratio = outputRate / inputRate;
    // Cut-off relative to the input Nyquist, a little below the lower Nyquist so the
    // transition band stays out of the pass band.
    const double cutoff = std::min (1.0, ratio) * 0.94;
    const size_t outputSize = (size_t) std::max (1.0, std::floor ((double) numSamples * ratio + 0.5));
    output.assign (outputSize, 0.0f);

    const Progress progress { ctx, progressStart, progressEnd, outputSize };
    bool ok;

    const double inR = std::round (inputRate), outR = std::round (outputRate);
    if (std::abs (inR - inputRate) < 1e-9 && std::abs (outR - outputRate) < 1e-9 && inR < 1e9 && outR < 1e9)
    {
        const auto g = gcd64 ((int64_t) outR, (int64_t) inR);
        const int64_t P = (int64_t) outR / g, Q = (int64_t) inR / g;
        ok = P <= kMaxPhases ? resamplePolyphase (input, numSamples, P, Q, cutoff, output, progress)
                             : resampleGeneric (input, numSamples, ratio, cutoff, output, progress);
    }
    else
    {
        ok = resampleGeneric (input, numSamples, ratio, cutoff, output, progress);
    }

    if (! ok)
    {
        output.clear();
        output.shrink_to_fit();
        return false;
    }

    if (progressEnd > progressStart)
        ctx.report (progressEnd);
    return true;
}

std::vector<float> resample (const float* input, size_t numSamples, double inputRate, double outputRate)
{
    std::vector<float> output;
    resample (input, numSamples, inputRate, outputRate, output, RunContext {});
    return output;
}

} // namespace hs

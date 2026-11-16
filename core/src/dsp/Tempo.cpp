// Tempo estimation: autocorrelation of a spectral-flux onset envelope.
//
// The score of a candidate tempo sums the normalised autocorrelation at 1, 2, 3 and 4
// beat periods (linearly interpolated, so precision is far finer than one frame) and is
// weighted by a broad log-Gaussian prior around 120 BPM. A clip whose best score does not
// stand out from the rest of the tempo range (free-time humming, noise) returns 0.
#include "hs/Tempo.h"

#include "DspCommon.h"

#include <algorithm>
#include <numeric>

namespace hs
{
namespace
{
    constexpr double kRate = 22050.0;
    constexpr int kN = 1024;
    constexpr int kHop = 128;
    constexpr double kFps = kRate / kHop;  // ~172 frames per second
    constexpr double kMinBpm = 60.0, kMaxBpm = 200.0;

    bool onsetEnvelope (const std::vector<float>& y, std::vector<float>& odf, const RunContext& ctx)
    {
        const dsp::Fft fft (kN);
        const auto window = dsp::hannWindow (kN);
        const size_t numFrames = y.size() / kHop + 1;
        const int k0 = std::max (1, (int) (30.0 * kN / kRate)), k1 = (int) (8000.0 * kN / kRate);
        std::vector<float> re (kN), im (kN), aRe (kN / 2 + 1), aIm (kN / 2 + 1), bRe (kN / 2 + 1), bIm (kN / 2 + 1);
        std::vector<float> prev2 ((size_t) kN / 2 + 1, 0.0f), prev1 ((size_t) kN / 2 + 1, 0.0f), cur ((size_t) kN / 2 + 1, 0.0f);
        odf.assign (numFrames, 0.0f);

        auto sample = [&] (size_t f, int j) -> float
        {
            const long long idx = (long long) f * kHop - kN / 2 + j;
            return (f < numFrames && idx >= 0 && idx < (long long) y.size()) ? y[(size_t) idx] * window[(size_t) j] : 0.0f;
        };
        auto consume = [&] (size_t f, const float* xr, const float* xi)
        {
            float sum = 0.0f;
            for (int k = k0; k <= k1; ++k)
            {
                cur[(size_t) k] = std::log1p (1000.0f * std::sqrt (xr[k] * xr[k] + xi[k] * xi[k]) / (kN / 4));
                sum += std::max (0.0f, cur[(size_t) k] - prev2[(size_t) k]);
            }
            odf[f] = f >= 2 ? sum : 0.0f;
            std::swap (prev2, prev1);
            std::swap (prev1, cur);
        };

        for (size_t f = 0; f < numFrames; f += 2)
        {
            if ((f & 255) == 0 && ctx.cancelled())
                return false;
            for (int j = 0; j < kN; ++j)
            {
                re[(size_t) j] = sample (f, j);
                im[(size_t) j] = sample (f + 1, j);
            }
            fft.transform (re.data(), im.data(), false);
            fft.splitTwoReal (re.data(), im.data(), aRe.data(), aIm.data(), bRe.data(), bIm.data());
            consume (f, aRe.data(), aIm.data());
            if (f + 1 < numFrames)
                consume (f + 1, bRe.data(), bIm.data());
        }

        // Remove the slowly varying part (sustained loudness changes) and keep only rises.
        const int radius = (int) std::lround (0.25 * kFps);
        std::vector<double> prefix (numFrames + 1, 0.0);
        for (size_t f = 0; f < numFrames; ++f)
            prefix[f + 1] = prefix[f] + odf[f];
        std::vector<float> out (numFrames);
        for (size_t f = 0; f < numFrames; ++f)
        {
            const size_t a = f > (size_t) radius ? f - (size_t) radius : 0, b = std::min (numFrames, f + (size_t) radius + 1);
            const double mean = (prefix[b] - prefix[a]) / (double) (b - a);
            out[f] = (float) std::max (0.0, odf[f] - mean);
        }
        odf = std::move (out);
        return true;
    }
}

double estimateTempo (AudioView audio, const RunContext& ctx)
{
    auto x = dsp::sanitize (audio, ctx);
    if (x.empty() || audio.duration() < 3.0 || ctx.cancelled())
        return 0.0;

    std::vector<float> y;
    if (! dsp::resample (x, audio.sampleRate, kRate, y, ctx, 0.0f, 0.5f))
        return 0.0;
    x = {};
    dsp::highPass (y, kRate, 30.0);

    std::vector<float> odf;
    if (! onsetEnvelope (y, odf, ctx))
        return 0.0;
    ctx.report (0.8f);

    // Autocorrelation up to four periods of the slowest tempo.
    const size_t n = odf.size();
    const int maxLag = (int) std::ceil (4.0 * 60.0 * kFps / kMinBpm) + 2;
    if ((int) n < 2 * maxLag / 4)
        return 0.0;
    std::vector<double> r ((size_t) maxLag + 1, 0.0);
    for (int lag = 0; lag <= maxLag; ++lag)
    {
        if ((lag & 63) == 0 && ctx.cancelled())
            return 0.0;
        double sum = 0.0;
        for (size_t i = (size_t) lag; i < n; ++i)
            sum += (double) odf[i] * odf[i - (size_t) lag];
        // Unbiased: compensate for the shrinking overlap at long lags.
        r[(size_t) lag] = n > (size_t) lag ? sum / (double) (n - (size_t) lag) : 0.0;
    }
    if (! (r[0] > 1e-12))
        return 0.0;
    for (auto& v : r)
        v /= r[0];
    r[0] = 1.0;

    auto at = [&] (double lag)
    {
        if (lag < 0.0 || lag >= (double) maxLag)
            return 0.0;
        const size_t i = (size_t) lag;
        const double frac = lag - (double) i;
        return r[i] + (r[i + 1] - r[i]) * frac;
    };

    std::vector<double> scores;
    double bestScore = -1.0, bestBpm = 0.0;
    for (double bpm = kMinBpm; bpm <= kMaxBpm + 1e-9; bpm += 0.05)
    {
        const double lag = 60.0 * kFps / bpm;
        const double periodic = at (lag) + 0.5 * at (2.0 * lag) + 0.25 * at (3.0 * lag) + 0.25 * at (4.0 * lag);
        const double octaves = std::log2 (bpm / 120.0);
        const double prior = std::exp (-0.5 * octaves * octaves / (0.9 * 0.9));
        const double score = std::max (0.0, periodic) * prior;
        scores.push_back (score);
        if (score > bestScore)
        {
            bestScore = score;
            bestBpm = bpm;
        }
    }

    // Confidence: the winning tempo must clearly beat the typical score, and the beat
    // period itself must be a real autocorrelation peak.
    std::vector<float> scoreCopy;
    scoreCopy.reserve (scores.size());
    for (double v : scores)
        scoreCopy.push_back ((float) v);
    const float median = dsp::quantile (std::move (scoreCopy), 0.5f);
    const double beatCorr = at (60.0 * kFps / bestBpm);
    ctx.report (1.0f);
    if (! (bestScore > 2.0 * median) || beatCorr < 0.2)
        return 0.0;
    return bestBpm;
}

} // namespace hs

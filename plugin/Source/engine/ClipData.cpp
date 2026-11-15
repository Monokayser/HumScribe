#include "ClipData.h"

#include <algorithm>
#include <cmath>

namespace humscribe::engine
{

float AudioClip::absolutePeak() const noexcept
{
    float peak = 0.0f;
    for (size_t i = 0; i < peakMin.size(); ++i)
        peak = std::max (peak, std::max (std::abs (peakMin[i]), std::abs (peakMax[i])));
    return peak;
}

void appendToClip (AudioClip& clip, const float* data, size_t numSamples)
{
    if (data == nullptr || numSamples == 0)
        return;

    auto& s = clip.samples;
    const size_t oldSize = s.size();

    if (s.capacity() < oldSize + numSamples)
    {
        // Grow by at least ten seconds or half the current size: few reallocations, and the
        // memory used stays within about 1.5x of the take length.
        const auto tenSeconds = (size_t) std::max (1.0, clip.sampleRate * 10.0);
        s.reserve (std::max (oldSize + numSamples, s.capacity() + std::max (tenSeconds, s.capacity() / 2)));
    }

    s.insert (s.end(), data, data + numSamples);

    for (size_t i = oldSize; i < s.size(); ++i)
    {
        const float v = s[i];
        const size_t block = i / (size_t) kPeakBlock;

        if (block >= clip.peakMin.size())
        {
            clip.peakMin.push_back (v);
            clip.peakMax.push_back (v);
        }
        else
        {
            clip.peakMin[block] = std::min (clip.peakMin[block], v);
            clip.peakMax[block] = std::max (clip.peakMax[block], v);
        }
    }
}

void rebuildPeaks (AudioClip& clip)
{
    const size_t numBlocks = (clip.samples.size() + (size_t) kPeakBlock - 1) / (size_t) kPeakBlock;
    clip.peakMin.assign (numBlocks, 0.0f);
    clip.peakMax.assign (numBlocks, 0.0f);

    for (size_t b = 0; b < numBlocks; ++b)
    {
        const size_t s0 = b * (size_t) kPeakBlock;
        const size_t s1 = std::min (clip.samples.size(), s0 + (size_t) kPeakBlock);
        const auto range = std::minmax_element (clip.samples.begin() + (std::ptrdiff_t) s0,
                                                clip.samples.begin() + (std::ptrdiff_t) s1);
        clip.peakMin[b] = *range.first;
        clip.peakMax[b] = *range.second;
    }
}

void computeWaveformPeaks (const AudioClip& clip, double startSeconds, double endSeconds, int numBins,
                           std::vector<float>& mins, std::vector<float>& maxs)
{
    const auto bins = (size_t) std::max (0, numBins);
    mins.assign (bins, 0.0f);
    maxs.assign (bins, 0.0f);

    const auto total = (int64_t) clip.samples.size();
    if (bins == 0 || total == 0 || clip.sampleRate <= 0.0
        || ! std::isfinite (startSeconds) || ! std::isfinite (endSeconds) || endSeconds <= startSeconds)
        return;

    const double span = endSeconds - startSeconds;

    for (size_t b = 0; b < bins; ++b)
    {
        const double t0 = startSeconds + span * (double) b / (double) bins;
        const double t1 = startSeconds + span * (double) (b + 1) / (double) bins;

        // The small epsilon keeps exact sample boundaries from rounding down a whole sample.
        auto s0 = (int64_t) std::floor (t0 * clip.sampleRate + 1.0e-6);
        auto s1 = (int64_t) std::floor (t1 * clip.sampleRate + 1.0e-6);
        s1 = std::max (s1, s0 + 1);
        s0 = std::max<int64_t> (0, s0);
        s1 = std::min (s1, total);

        if (s0 >= s1)
            continue;

        float lo, hi;

        if (s1 - s0 <= 2 * kPeakBlock)
        {
            lo = hi = clip.samples[(size_t) s0];
            for (auto i = s0 + 1; i < s1; ++i)
            {
                lo = std::min (lo, clip.samples[(size_t) i]);
                hi = std::max (hi, clip.samples[(size_t) i]);
            }
        }
        else
        {
            const auto b0 = (size_t) (s0 / kPeakBlock);
            const auto b1 = std::min (clip.peakMin.size(), (size_t) ((s1 - 1) / kPeakBlock) + 1);
            if (b0 >= b1)
                continue;

            lo = clip.peakMin[b0];
            hi = clip.peakMax[b0];
            for (auto i = b0 + 1; i < b1; ++i)
            {
                lo = std::min (lo, clip.peakMin[i]);
                hi = std::max (hi, clip.peakMax[i]);
            }
        }

        mins[b] = lo;
        maxs[b] = hi;
    }
}

float readInterpolated (const AudioClip& clip, double position) noexcept
{
    const auto total = (int64_t) clip.samples.size();
    if (total == 0 || ! (position > -1.0) || position >= (double) total)
        return 0.0f;

    const auto i = (int64_t) std::floor (position);
    const auto frac = (float) (position - (double) i);
    const float* d = clip.samples.data();

    auto at = [d, total] (int64_t k) { return (k >= 0 && k < total) ? d[k] : 0.0f; };

    if (frac == 0.0f)
        return at (i);

    const float xm1 = at (i - 1), x0 = at (i), x1 = at (i + 1), x2 = at (i + 2);
    const float c = (x1 - xm1) * 0.5f;
    const float v = x0 - x1;
    const float w = c + v;
    const float a = w + v + (x2 - x0) * 0.5f;
    const float bNeg = w + a;
    return ((((a * frac) - bNeg) * frac + c) * frac + x0);
}

} // namespace humscribe::engine

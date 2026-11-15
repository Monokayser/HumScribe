#include "DspCommon.h"

#include <algorithm>
#include <utility>

namespace hs
{
namespace dsp
{

Fft::Fft (int size) : n (size)
{
    int levels = 0;
    while ((1 << levels) < n)
        ++levels;

    cosTable.resize ((size_t) n / 2);
    sinTable.resize ((size_t) n / 2);
    for (int i = 0; i < n / 2; ++i)
    {
        cosTable[(size_t) i] = (float) std::cos (2.0 * kPi * i / n);
        sinTable[(size_t) i] = (float) std::sin (2.0 * kPi * i / n);
    }

    bitReverse.resize ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        int r = 0;
        for (int b = 0; b < levels; ++b)
            if (i & (1 << b))
                r |= 1 << (levels - 1 - b);
        bitReverse[(size_t) i] = r;
    }
}

void Fft::transform (float* re, float* im, bool inverse) const
{
    for (int i = 0; i < n; ++i)
    {
        const int j = bitReverse[(size_t) i];
        if (j > i)
        {
            std::swap (re[i], re[j]);
            std::swap (im[i], im[j]);
        }
    }

    const float sign = inverse ? 1.0f : -1.0f;
    for (int len = 2; len <= n; len <<= 1)
    {
        const int half = len >> 1;
        const int step = n / len;
        for (int i = 0; i < n; i += len)
        {
            for (int j = 0, k = 0; j < half; ++j, k += step)
            {
                const float wr = cosTable[(size_t) k];
                const float wi = sign * sinTable[(size_t) k];
                const int a = i + j, b = a + half;
                const float tr = re[b] * wr - im[b] * wi;
                const float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }
}

void Fft::splitTwoReal (const float* re, const float* im, float* aRe, float* aIm, float* bRe, float* bIm) const
{
    for (int k = 0; k <= n / 2; ++k)
    {
        const int m = (n - k) & (n - 1);
        aRe[k] = 0.5f * (re[k] + re[m]);
        aIm[k] = 0.5f * (im[k] - im[m]);
        bRe[k] = 0.5f * (im[k] + im[m]);
        bIm[k] = -0.5f * (re[k] - re[m]);
    }
}

std::vector<float> hannWindow (int size)
{
    std::vector<float> w ((size_t) size);
    for (int i = 0; i < size; ++i)
        w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * i / size));
    return w;
}

std::vector<float> sanitize (AudioView audio)
{
    if (audio.empty() || ! usableSampleRate (audio.sampleRate))
        return {};

    std::vector<float> out (audio.data, audio.data + audio.size);
    for (auto& s : out)
    {
        if (! std::isfinite (s))
            s = 0.0f;
        // Anything far beyond full scale is a broken stream, not music.
        s = std::max (-4.0f, std::min (4.0f, s));
    }
    return out;
}

void highPass (std::vector<float>& x, double sampleRate, double cutoffHz)
{
    if (x.empty() || cutoffHz <= 0.0 || cutoffHz >= 0.45 * sampleRate)
        return;

    // RBJ biquad, Q = 1/sqrt(2).
    const double w0 = 2.0 * kPi * cutoffHz / sampleRate;
    const double alpha = std::sin (w0) / (2.0 * 0.7071067811865476);
    const double c = std::cos (w0);
    const double a0 = 1.0 + alpha;
    const double b0 = (1.0 + c) / 2.0 / a0, b1 = -(1.0 + c) / a0, b2 = b0;
    const double a1 = -2.0 * c / a0, a2 = (1.0 - alpha) / a0;

    // Start from the first sample's value so a DC offset does not produce a start-up thump.
    double x1 = x[0], x2 = x[0], y1 = 0.0, y2 = 0.0;
    for (auto& s : x)
    {
        const double in = s;
        const double y = b0 * in + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = in;
        y2 = y1; y1 = y;
        s = (float) y;
    }
}

namespace
{
    constexpr int kZeroCrossings = 12;
    constexpr int kTableResolution = 256;
    constexpr double kKaiserBeta = 7.5;

    double besselI0 (double x)
    {
        double sum = 1.0, term = 1.0;
        const double half = x * 0.5;
        for (int k = 1; k < 50; ++k)
        {
            term *= (half / k) * (half / k);
            sum += term;
            if (term < 1e-12 * sum)
                break;
        }
        return sum;
    }

    const std::vector<float>& kernelTable()
    {
        static const std::vector<float> table = []
        {
            const int n = kZeroCrossings * kTableResolution;
            std::vector<float> t ((size_t) n + 2, 0.0f);
            const double i0Beta = besselI0 (kKaiserBeta);
            for (int i = 0; i <= n; ++i)
            {
                const double x = (double) i / kTableResolution;
                const double sinc = x == 0.0 ? 1.0 : std::sin (kPi * x) / (kPi * x);
                const double r = x / kZeroCrossings;
                t[(size_t) i] = (float) (sinc * besselI0 (kKaiserBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0Beta);
            }
            return t;
        }();
        return table;
    }
}

bool resample (const std::vector<float>& in, double inRate, double outRate, std::vector<float>& out,
               const RunContext& ctx, float progressStart, float progressEnd)
{
    out.clear();
    if (in.empty())
        return ! ctx.cancelled();

    if (std::abs (inRate - outRate) < 1e-6)
    {
        out = in;
        return ! ctx.cancelled();
    }

    const double ratio = outRate / inRate;
    const double cutoff = std::min (1.0, ratio) * 0.92;
    const double halfWidth = kZeroCrossings / cutoff;
    const size_t outSize = (size_t) std::max (1.0, std::floor ((double) in.size() * ratio + 0.5));
    const auto& table = kernelTable();
    const double tableScale = cutoff * kTableResolution;
    const long long last = (long long) in.size() - 1;
    out.resize (outSize);

    constexpr size_t kBlock = 8192;
    for (size_t blockStart = 0; blockStart < outSize; blockStart += kBlock)
    {
        if (ctx.cancelled())
        {
            out.clear();
            return false;
        }
        ctx.report (progressStart + (progressEnd - progressStart) * (float) blockStart / (float) outSize);

        const size_t blockEnd = std::min (outSize, blockStart + kBlock);
        for (size_t i = blockStart; i < blockEnd; ++i)
        {
            const double centre = (double) i / ratio;
            const long long left = std::max (0LL, (long long) std::ceil (centre - halfWidth));
            const long long right = std::min (last, (long long) std::floor (centre + halfWidth));
            double sum = 0.0;
            for (long long j = left; j <= right; ++j)
            {
                const double pos = std::abs (centre - (double) j) * tableScale;
                const size_t index = (size_t) pos;
                const float frac = (float) (pos - (double) index);
                sum += in[(size_t) j] * (table[index] + (table[index + 1] - table[index]) * frac);
            }
            out[i] = (float) (sum * cutoff);
        }
    }

    ctx.report (progressEnd);
    return true;
}

float quantile (std::vector<float> values, float q)
{
    if (values.empty())
        return 0.0f;
    const size_t k = (size_t) std::min ((double) values.size() - 1.0, std::max (0.0, (double) q * (double) (values.size() - 1) + 0.5));
    std::nth_element (values.begin(), values.begin() + (long long) k, values.end());
    return values[k];
}

} // namespace dsp
} // namespace hs

// Drum transcription.
//
// analyzeDrums:
//  1. resample to 44.1 kHz, STFT (2048 / hop 128 = 2.9 ms) -> energy in seven bands;
//  2. onset function = sum over low / mid / high band groups of log-compressed spectral
//     flux, each group normalised to its own clip maximum so quiet hats count as much as
//     loud kicks; adaptive-threshold peak picking; onset time refined on a 1 ms envelope;
//  3. each onset is decomposed into components that can sound together:
//       low   (energy increase below 250 Hz, not explained by a snare)  -> Kick / Tom
//       snare (broadband noise in 0.5-5 kHz about as dense as above 5 kHz) -> Snare
//       high  (energy above 5 kHz in excess of a flat noise spectrum)   -> hats / cymbal
//     Sub-classes come from ratios (low-band centroid split, high-band decay), not
//     absolute levels, so a different kit shifts scores rather than breaking them.
// decodeDrums: GM notes, ~100 ms long, filtered by sensitivity and a per-class minimum gap.
#include "hs/Drums.h"

#include "DrumFeatures.h"
#include "DspCommon.h"

#include <algorithm>
#include <array>
#include <functional>

namespace hs
{
namespace
{
    constexpr double kRate = 44100.0;
    constexpr int kN = 2048;
    constexpr int kHop = 128;
    constexpr double kFrameRate = kRate / kHop;

    enum Band { Sub = 0, Low, LowMid, Mid, HighMid, High, Air, NumBands };
    constexpr double kBandEdges[NumBands + 1] = { 30.0, 105.0, 250.0, 500.0, 2000.0, 5000.0, 10000.0, 20000.0 };

    int frameOf (double seconds) { return (int) std::lround (seconds * kFrameRate); }

    // Candidate onsets are picked down to this fraction of the adaptive threshold; the weaker
    // ones (ghost notes, soft hats) only survive at high sensitivity.
    constexpr float kMinSalience = 0.6f;

    struct Spectrogram
    {
        size_t numFrames = 0;
        std::vector<std::array<float, NumBands>> band;  // energy per band per frame
        std::vector<float> odf;                          // onset detection function
    };

    bool analyseSpectrum (const std::vector<float>& y, Spectrogram& s, const RunContext& ctx, float p0, float p1)
    {
        const dsp::Fft fft (kN);
        const auto window = dsp::hannWindow (kN);
        double wsum = 0.0;
        for (float w : window)
            wsum += w;
        const float scale = (float) (2.0 / wsum);

        s.numFrames = y.size() / kHop + 1;
        s.band.assign (s.numFrames, {});
        const int maxBin = kN / 2;
        std::array<int, NumBands + 1> edge {};
        for (int b = 0; b <= NumBands; ++b)
            edge[(size_t) b] = std::min (maxBin + 1, (int) std::lround (kBandEdges[b] * kN / kRate));

        // Three band groups for the onset function: < 250 Hz, 250 Hz - 5 kHz, > 5 kHz.
        const int groupEdge[4] = { edge[Sub], edge[LowMid], edge[High], edge[NumBands] };
        const int lag = 4;  // 11.6 ms
        std::vector<std::vector<float>> logMag ((size_t) lag + 1, std::vector<float> ((size_t) maxBin + 1, 0.0f));
        std::array<std::vector<float>, 3> flux;
        for (auto& f : flux)
            f.assign (s.numFrames, 0.0f);

        std::vector<float> re (kN), im (kN), aRe (kN / 2 + 1), aIm (kN / 2 + 1), bRe (kN / 2 + 1), bIm (kN / 2 + 1);
        auto sample = [&] (size_t f, int j) -> float
        {
            const long long idx = (long long) f * kHop - kN / 2 + j;
            return (f < s.numFrames && idx >= 0 && idx < (long long) y.size()) ? y[(size_t) idx] * window[(size_t) j] : 0.0f;
        };

        auto consume = [&] (size_t f, const float* xr, const float* xi)
        {
            auto& cur = logMag[f % (size_t) (lag + 1)];
            const auto& old = logMag[(f + 1) % (size_t) (lag + 1)];  // frame f - lag
            std::array<float, NumBands> e {};
            for (int k = 1; k <= maxBin; ++k)
            {
                const float p = (xr[k] * xr[k] + xi[k] * xi[k]) * scale * scale;
                cur[(size_t) k] = std::log1p (1000.0f * std::sqrt (p));
                for (int b = 0; b < NumBands; ++b)
                    if (k >= edge[(size_t) b] && k < edge[(size_t) b + 1])
                        e[(size_t) b] += p;
            }
            s.band[f] = e;
            if (f < (size_t) lag)
                return;
            for (int g = 0; g < 3; ++g)
            {
                float sum = 0.0f;
                for (int k = groupEdge[g]; k < groupEdge[g + 1]; ++k)
                    sum += std::max (0.0f, cur[(size_t) k] - old[(size_t) k]);
                flux[(size_t) g][f] = sum / (float) std::max (1, groupEdge[g + 1] - groupEdge[g]);
            }
        };

        for (size_t f = 0; f < s.numFrames; f += 2)
        {
            if ((f & 127) == 0)
            {
                if (ctx.cancelled())
                    return false;
                ctx.report (p0 + (p1 - p0) * (float) f / (float) s.numFrames);
            }
            for (int j = 0; j < kN; ++j)
            {
                re[(size_t) j] = sample (f, j);
                im[(size_t) j] = sample (f + 1, j);
            }
            fft.transform (re.data(), im.data(), false);
            fft.splitTwoReal (re.data(), im.data(), aRe.data(), aIm.data(), bRe.data(), bIm.data());
            consume (f, aRe.data(), aIm.data());
            if (f + 1 < s.numFrames)
                consume (f + 1, bRe.data(), bIm.data());
        }

        // Each group normalised to its loud events; the floor stops noise being amplified
        // in a group that has no real hits.
        s.odf.assign (s.numFrames, 0.0f);
        for (int g = 0; g < 3; ++g)
        {
            const float ref = std::max (0.01f, dsp::quantile (flux[(size_t) g], 0.995f));
            for (size_t f = 0; f < s.numFrames; ++f)
                s.odf[f] += std::min (1.5f, flux[(size_t) g][f] / ref);
        }
        ctx.report (p1);
        return true;
    }

    struct Peak { int frame; float salience; };

    std::vector<Peak> pickPeaks (const std::vector<float>& odf)
    {
        const int n = (int) odf.size();
        const int localRadius = (int) std::lround (0.025 * kFrameRate);
        const int medianRadius = (int) std::lround (0.12 * kFrameRate);
        std::vector<Peak> peaks;
        std::vector<float> win;
        for (int f = 1; f + 1 < n; ++f)
        {
            const float v = odf[(size_t) f];
            if (v < 0.12f * kMinSalience)
                continue;
            bool isMax = true;
            for (int g = std::max (0, f - localRadius); g <= std::min (n - 1, f + localRadius) && isMax; ++g)
                isMax = odf[(size_t) g] < v || (odf[(size_t) g] == v && g >= f);
            if (! isMax)
                continue;
            win.assign (odf.begin() + std::max (0, f - medianRadius), odf.begin() + std::min (n, f + medianRadius + 1));
            const float med = dsp::quantile (win, 0.5f);
            const float threshold = std::max (0.12f, med * 1.3f + 0.1f);
            if (v >= kMinSalience * threshold)
                peaks.push_back ({ f, v / threshold });
        }
        return peaks;
    }

    /** Mean band energy over STFT frames [a, b] and the level just before the onset. */
    struct Increase { double post = 0.0, pre = 0.0; double gain() const { return std::max (0.0, post - pre); } };

    Increase bandIncrease (const Spectrogram& s, int onset, int a, int b, std::initializer_list<int> bands)
    {
        const int n = (int) s.numFrames;
        const int preFrame = onset - (int) std::lround (0.03 * kFrameRate);  // window ends ~7 ms before the hit
        Increase r;
        if (preFrame >= 0)
            for (int bd : bands)
                r.pre += s.band[(size_t) preFrame][(size_t) bd];
        int count = 0;
        for (int f = std::max (0, a); f <= std::min (n - 1, b); ++f, ++count)
            for (int bd : bands)
                r.post += s.band[(size_t) f][(size_t) bd];
        if (count > 0)
            r.post /= count;
        return r;
    }

    //==========================================================================
    // Fine-time (0.5 ms) power envelopes of the mid (0.5-5 kHz) and high (> 5 kHz) bands:
    // the STFT smears +-23 ms, too coarse to separate a 4 ms beater click from a hat.
    constexpr int kEnvBlock = 22;
    constexpr double kMidBandwidth = 4500.0, kHighBandwidth = 17000.0;

    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;

        static Biquad make (bool highPass, double hz)
        {
            const double w0 = 2.0 * dsp::kPi * hz / kRate, alpha = std::sin (w0) / (2.0 * 0.7071067811865476), c = std::cos (w0);
            const double a0 = 1.0 + alpha;
            Biquad q;
            if (highPass) { q.b0 = (1.0 + c) / 2.0 / a0; q.b1 = -(1.0 + c) / a0; }
            else          { q.b0 = (1.0 - c) / 2.0 / a0; q.b1 = (1.0 - c) / a0; }
            q.b2 = q.b0;
            q.a1 = -2.0 * c / a0;
            q.a2 = (1.0 - alpha) / a0;
            return q;
        }
        double process (double x)
        {
            const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            return y;
        }
    };

    struct Envelopes { std::vector<float> mid, high; };

    Envelopes makeEnvelopes (const std::vector<float>& y)
    {
        Envelopes env;
        const size_t blocks = y.size() / kEnvBlock + 1;
        env.mid.assign (blocks, 0.0f);
        env.high.assign (blocks, 0.0f);
        // 4th-order high-pass at 500 Hz: a loud kick tone must not leak into the mid band.
        auto midHp = Biquad::make (true, 500.0), midHp2 = Biquad::make (true, 500.0), midLp = Biquad::make (false, 5000.0);
        auto hp1 = Biquad::make (true, 5000.0), hp2 = Biquad::make (true, 5000.0);
        for (size_t i = 0; i < y.size(); ++i)
        {
            const double m = midLp.process (midHp2.process (midHp.process (y[i])));
            const double h = hp2.process (hp1.process (y[i]));
            env.mid[i / kEnvBlock] += (float) (m * m / kEnvBlock);
            env.high[i / kEnvBlock] += (float) (h * h / kEnvBlock);
        }
        return env;
    }

    double meanOver (const std::vector<float>& e, long long a, long long b)
    {
        double sum = 0.0;
        long long count = 0;
        for (long long j = std::max (0LL, a); j < std::min ((long long) e.size(), b); ++j, ++count)
            sum += e[(size_t) j];
        return count > 0 ? sum / (double) count : 0.0;
    }

    /** Decay rate (dB/s) of the > 5 kHz power after an onset at `t`: the lowest 10 ms slice
        between 100 ms and min(250 ms, next onset - 5 ms) against the first 12 ms. Raw powers:
        subtracting the level before the hit fails under a decaying cymbal, which then looks
        like a fast decay. Returns -1 when there is not enough free time before the next onset
        or the hit does not rise well above what was sounding (`pre`). */
    double highDecayRate (const Envelopes& env, double t, double gapSec, double pre)
    {
        const long long j0 = (long long) std::lround (t * kRate / kEnvBlock);
        const auto blocks = [] (double m) { return (long long) std::lround (m * 0.001 * kRate / kEnvBlock); };
        const double end = std::min (250.0, gapSec * 1000.0 - 5.0);
        if (end < 110.0)
            return -1.0;
        const double e0 = meanOver (env.high, j0, j0 + blocks (12));
        if (! (e0 > 4.0 * pre) || ! (e0 > 0.0))
            return -1.0;
        double lowest = 1e30, at = 0.0;
        for (double m = 100.0; m + 10.0 <= end; m += 10.0)
        {
            const double p = meanOver (env.high, j0 + blocks (m), j0 + blocks (m + 10.0));
            if (p < lowest)
            {
                lowest = p;
                at = m + 5.0;
            }
        }
        const double dropDb = 10.0 * std::log10 (std::max (lowest, e0 * 1e-6) / e0);
        return -dropDb / (at * 0.001);
    }

    struct Features
    {
        // STFT (energy):
        double lowPre = 0, lowEarly = 0;   // 30-250 Hz before / 10-30 ms after the onset
        double lowSub = 0, lowHigh = 0;    // 30-105 Hz and 105-250 Hz, 40-90 ms after
        double lowMid = 0, midStft = 0;    // 250-500 Hz and 0.5-5 kHz increase, early
        // Time-domain envelopes (mean power, background removed):
        double midPre = 0, highPre = 0;
        double midA = 0, midB = 0;         // 0-6 ms and 6-25 ms after the onset
        double highA = 0, highB = 0, highE = 0, highLate = 0;  // E = 0-12 ms, late = 45-65 ms
        double highLong = 0;                                    // 120-250 ms (minimum slice)
        double midE = 0, midLong = 0;      // 0-12 ms, 0-50 ms (level for velocity)
    };

    Features measure (const Spectrogram& s, const Envelopes& env, int onsetFrame, double onsetTime)
    {
        const auto ms = [] (double m) { return (int) std::lround (m * 0.001 * kFrameRate); };
        Features ft;
        // STFT frames are centred and see +-23 ms, so "early" frames are centred 10-30 ms
        // after the onset (window starting at the hit).
        const auto early = bandIncrease (s, onsetFrame, onsetFrame + ms (10), onsetFrame + ms (30), { Sub, Low });
        ft.lowPre = early.pre;
        ft.lowEarly = early.gain();
        // Pitched drums glide down after the strike, so judge kick vs tom a little later.
        ft.lowSub = bandIncrease (s, onsetFrame, onsetFrame + ms (40), onsetFrame + ms (90), { Sub }).gain();
        ft.lowHigh = bandIncrease (s, onsetFrame, onsetFrame + ms (40), onsetFrame + ms (90), { Low }).gain();
        ft.lowMid = bandIncrease (s, onsetFrame, onsetFrame + ms (10), onsetFrame + ms (25), { LowMid }).gain();
        ft.midStft = bandIncrease (s, onsetFrame, onsetFrame + ms (10), onsetFrame + ms (25), { Mid, HighMid }).gain();

        const long long j0 = (long long) std::lround (onsetTime * kRate / kEnvBlock);
        const auto blocks = [] (double m) { return (long long) std::lround (m * 0.001 * kRate / kEnvBlock); };
        ft.midPre = meanOver (env.mid, j0 - blocks (12), j0 - blocks (2));
        ft.highPre = meanOver (env.high, j0 - blocks (12), j0 - blocks (2));
        auto gain = [] (double post, double pre) { return std::max (0.0, post - pre); };
        ft.midA = gain (meanOver (env.mid, j0, j0 + blocks (6)), ft.midPre);
        ft.midB = gain (meanOver (env.mid, j0 + blocks (6), j0 + blocks (25)), ft.midPre);
        ft.midE = gain (meanOver (env.mid, j0, j0 + blocks (12)), ft.midPre);
        ft.midLong = gain (meanOver (env.mid, j0, j0 + blocks (50)), ft.midPre);
        ft.highA = gain (meanOver (env.high, j0, j0 + blocks (6)), ft.highPre);
        ft.highB = gain (meanOver (env.high, j0 + blocks (6), j0 + blocks (25)), ft.highPre);
        ft.highE = gain (meanOver (env.high, j0, j0 + blocks (12)), ft.highPre);
        ft.highLate = gain (meanOver (env.high, j0 + blocks (45), j0 + blocks (65)), ft.highPre);
        // Minimum over 10 ms slices: later hits only raise some slices, the ring of a
        // cymbal raises all of them.
        double minLong = 1e30;
        for (double m = 120.0; m < 250.0; m += 10.0)
            minLong = std::min (minLong, meanOver (env.high, j0 + blocks (m), j0 + blocks (m + 10.0)));
        ft.highLong = gain (minLong, ft.highPre);
        return ft;
    }

    float smoothStep (double x, double lo, double hi)
    {
        const double t = std::max (0.0, std::min (1.0, (x - lo) / (hi - lo)));
        return (float) (t * t * (3.0 - 2.0 * t));
    }

    struct Component
    {
        double time;
        double energy;   // linear energy increase in the component's bands
        float prob;      // detector probability
        float salience;  // onset-function peak / adaptive threshold
        std::array<float, kNumDrumClasses> scores {};
    };

    /** Block (0.5 ms) of steepest energy rise within +-25 ms of `centreBlock`, and the rise
        in log10 units. `energyOf` gives the energy of a block. */
    template <typename EnergyFn>
    std::pair<long long, double> steepestRise (long long centreBlock, long long numBlocks, EnergyFn energyOf)
    {
        const long long radius = (long long) std::lround (0.025 * kRate / kEnvBlock);
        const long long from = std::max (0LL, centreBlock - radius), to = std::min (numBlocks - 1, centreBlock + radius);
        double peak = 0.0;
        for (long long j = from; j <= to; ++j)
            peak = std::max (peak, energyOf (j));
        const double floor = 1e-3 * peak + 1e-12;
        double bestRise = 0.0;
        long long best = centreBlock;
        for (long long j = from + 6; j <= to; ++j)
        {
            double before = 0.0;
            for (long long h = j - 6; h < j; ++h)
                before = std::max (before, energyOf (h));
            const double rise = std::log10 (energyOf (j) + floor) - std::log10 (before + floor);
            if (rise > bestRise)
            {
                bestRise = rise;
                best = j;
            }
        }
        return { best, bestRise };
    }

    /** Refines an onset frame to ~1 ms. The > 500 Hz envelope carries the sharp attack of
        hats, snares and beater clicks even under a decaying kick; a click-less sine kick
        falls back to the broadband envelope. */
    double refineTime (const std::vector<float>& y, const Envelopes& env, int frame)
    {
        const long long numBlocks = (long long) env.mid.size();
        const long long centre = (long long) frame * kHop / kEnvBlock;
        const auto bright = steepestRise (centre, numBlocks, [&] (long long j) { return (double) env.mid[(size_t) j] + env.high[(size_t) j]; });
        if (bright.second >= 0.5)  // >= 5 dB rise
            return (double) (bright.first * kEnvBlock) / kRate;

        const auto broad = steepestRise (centre, numBlocks, [&] (long long j)
        {
            double e = 0.0;
            for (long long i = j * kEnvBlock; i < std::min ((long long) y.size(), (j + 1) * kEnvBlock); ++i)
                e += (double) y[(size_t) i] * y[(size_t) i];
            return e;
        });
        return (double) (broad.first * kEnvBlock) / kRate;
    }
}

//==============================================================================
namespace
{
    constexpr int kBandFft = 1024;  // 23 ms: short enough to separate a hat from the next hit

    struct BandMeter
    {
        dsp::Fft fft { kBandFft };
        std::vector<float> window = dsp::hannWindow (kBandFft);
        std::array<int, dsp::kDrumBands + 1> edge {};
        std::vector<float> re = std::vector<float> (kBandFft), im = std::vector<float> (kBandFft);
        float scale = 1.0f;

        BandMeter()
        {
            double wsum = 0.0;
            for (float w : window)
                wsum += w;
            scale = (float) (2.0 / wsum);
            for (int b = 0; b <= dsp::kDrumBands; ++b)
                edge[(size_t) b] = std::min (kBandFft / 2 + 1, (int) std::lround (dsp::kDrumBandEdges[b] * kBandFft / kRate));
        }

        /** Band powers of the windows starting at sample a (into ea) and b (into eb). */
        void measure (const std::vector<float>& y, long long a, long long b, std::array<float, dsp::kDrumBands>& ea,
                      std::array<float, dsp::kDrumBands>& eb)
        {
            for (int j = 0; j < kBandFft; ++j)
            {
                const long long ia = a + j, ib = b + j;
                re[(size_t) j] = (ia >= 0 && ia < (long long) y.size()) ? y[(size_t) ia] * window[(size_t) j] : 0.0f;
                im[(size_t) j] = (ib >= 0 && ib < (long long) y.size()) ? y[(size_t) ib] * window[(size_t) j] : 0.0f;
            }
            fft.transform (re.data(), im.data(), false);
            ea.fill (0.0f);
            eb.fill (0.0f);
            for (int bd = 0; bd < dsp::kDrumBands; ++bd)
                for (int k = edge[(size_t) bd]; k < edge[(size_t) bd + 1]; ++k)
                {
                    // Two real signals in one complex FFT (X = A + iB): separate the spectra.
                    const int m = (kBandFft - k) % kBandFft;
                    const float ar = 0.5f * (re[(size_t) k] + re[(size_t) m]), ai = 0.5f * (im[(size_t) k] - im[(size_t) m]);
                    const float br = 0.5f * (im[(size_t) k] + im[(size_t) m]), bi = -0.5f * (re[(size_t) k] - re[(size_t) m]);
                    ea[(size_t) bd] += (ar * ar + ai * ai) * scale * scale;
                    eb[(size_t) bd] += (br * br + bi * bi) * scale * scale;
                }
        }
    };

    void measureOnsetBands (BandMeter& meter, const std::vector<float>& y, dsp::DrumOnsetInfo& info)
    {
        const auto at = [&] (double ms) { return (long long) std::lround ((info.time + ms * 0.001) * kRate); };
        meter.measure (y, at (-3.0) - kBandFft, at (-2.0), info.pre, info.post);
        meter.measure (y, at (25.0), at (70.0), info.late1, info.late2);
    }

    // Detector outputs below this probability are not kept at all (strength 0.1 = sensitivity 1).
    constexpr float kMinComponentProb = 0.18f;

    struct Detection
    {
        std::array<float, 3> prob {};     // low drum, snare, hat family
        std::array<double, 3> energy {};  // energy increase in each component's bands
    };

    Detection detectComponents (const dsp::DrumOnsetInfo& o)
    {
        Detection d;
        if (dsp::drumDetectorProbabilities (o, d.prob))
        {
            const auto incSum = [&] (int a, int b)
            {
                double e = 0.0;
                for (int k = a; k < b; ++k)
                    e += std::max (0.0f, o.post[(size_t) k] - o.pre[(size_t) k]);
                return e;
            };
            d.energy = { incSum (0, 3), incSum (3, 10), incSum (10, dsp::kDrumBands) };
        }
        return d;
    }
}

DrumAnalysis analyzeDrums (AudioView audio, const RunContext& ctx)
{
    return dsp::analyzeDrumsDetailed (audio, ctx, nullptr);
}

DrumAnalysis dsp::analyzeDrumsDetailed (AudioView audio, const RunContext& ctx, std::vector<DrumOnsetInfo>* onsetsOut)
{
    DrumAnalysis out;
    auto x = dsp::sanitize (audio, ctx);
    if (x.empty() || ctx.cancelled())
        return out;
    ctx.report (0.0f);

    std::vector<float> y;
    if (! dsp::resample (x, audio.sampleRate, kRate, y, ctx, 0.0f, 0.25f))
        return {};
    x = {};
    dsp::highPass (y, kRate, 25.0);

    Spectrogram s;
    if (! analyseSpectrum (y, s, ctx, 0.25f, 0.85f))
        return {};
    if (ctx.cancelled())
        return {};
    const Envelopes env = makeEnvelopes (y);
    if (ctx.cancelled())
        return {};
    ctx.report (0.92f);

    const auto peaks = pickPeaks (s.odf);
    std::vector<Features> feats;
    std::vector<double> times;
    BandMeter meter;
    std::vector<dsp::DrumOnsetInfo> onsets;
    for (const auto& pk : peaks)
    {
        const int p = pk.frame;
        const double t = refineTime (y, env, p);
        feats.push_back (measure (s, env, p, t));
        times.push_back (t);
        dsp::DrumOnsetInfo info;
        info.time = t;
        info.salience = pk.salience;
        measureOnsetBands (meter, y, info);
        onsets.push_back (info);
    }
    if (ctx.cancelled())
        return {};

    // Clip noise floor per band group (quiet 20 % of STFT frames): a component must stand
    // well clear of it, so steady noise never produces hits at any sensitivity.
    std::array<std::vector<float>, 3> floorFrames;
    for (auto& v : floorFrames)
        v.resize (s.numFrames);
    for (size_t f = 0; f < s.numFrames; ++f)
    {
        floorFrames[0][f] = s.band[f][Sub] + s.band[f][Low];
        floorFrames[1][f] = s.band[f][LowMid] + s.band[f][Mid] + s.band[f][HighMid];
        floorFrames[2][f] = s.band[f][High] + s.band[f][Air];
    }
    std::array<double, 3> noiseFloor {};
    for (size_t g = 0; g < 3; ++g)
        noiseFloor[g] = dsp::quantile (floorFrames[g], 0.2f) + 1e-12;

    // Component decomposition per onset: three independent detectors (low drum, snare, hat
    // family) on the onset's spectral shape, rise and decay (DrumModel.h), so a kick and a hat
    // struck together give two hits. Sub-classes come from ratios of the same hit: low-band
    // centroid for kick / tom, high-band decay for closed / open hat / cymbal.
    std::vector<Component> comps;
    const double tiny = 1e-12;
    std::vector<Detection> detections;
    for (const auto& o : onsets)
        detections.push_back (detectComponents (o));
    std::vector<double> nextOnset (times.size(), 1e9);
    {
        // Only clear hits end the free decay time: weak or unclassifiable candidates are often
        // the ring itself.
        std::vector<double> sorted;
        for (size_t i = 0; i < times.size(); ++i)
            if (onsets[i].salience >= 1.0f && *std::max_element (detections[i].prob.begin(), detections[i].prob.end()) >= 0.5f)
                sorted.push_back (times[i]);
        std::sort (sorted.begin(), sorted.end());
        for (size_t i = 0; i < times.size(); ++i)
        {
            const auto it = std::upper_bound (sorted.begin(), sorted.end(), times[i] + 0.02);
            if (it != sorted.end())
                nextOnset[i] = *it;
        }
    }
    for (size_t i = 0; i < feats.size(); ++i)
    {
        const auto& ft = feats[i];
        const auto& det = detections[i];
        onsets[i].prob = det.prob;
        const double floorFactor = 6.0;

        if (det.energy[0] > floorFactor * noiseFloor[0] && det.prob[0] >= kMinComponentProb)
        {
            Component c { times[i], det.energy[0], det.prob[0], onsets[i].salience, {} };
            // Kick vs tom: ring below 100 Hz against 100-250 Hz, 25-93 ms after the strike (after
            // the beater click and the pitch glide). Real kicks carry a lot of shell / room energy
            // at 100-250 Hz, so only a clearly higher-pitched body counts as a tom.
            const auto& o = onsets[i];
            const double sub = std::log10 ((o.late1[0] + o.late1[1] + tiny) / (o.late1[2] + o.late1[3] + tiny))
                             + std::log10 ((o.late2[0] + o.late2[1] + tiny) / (o.late2[2] + o.late2[3] + tiny));
            const float kick = smoothStep (sub, -4.2, -3.0);
            c.scores[(size_t) DrumClass::Kick] = kick;
            c.scores[(size_t) DrumClass::Tom] = 1.0f - kick;
            c.scores[(size_t) DrumClass::Perc] = 0.05f;
            comps.push_back (c);
        }
        if (det.energy[1] > floorFactor * noiseFloor[1] && det.prob[1] >= kMinComponentProb)
        {
            Component c { times[i], det.energy[1], det.prob[1], onsets[i].salience, {} };
            c.scores[(size_t) DrumClass::Snare] = 1.0f;
            c.scores[(size_t) DrumClass::Perc] = 0.1f;
            comps.push_back (c);
        }
        if (det.energy[2] > floorFactor * noiseFloor[2] && det.prob[2] >= kMinComponentProb)
        {
            Component c { times[i], det.energy[2], det.prob[2], onsets[i].salience, {} };
            // Closed / open hat / cymbal from the decay rate above 5 kHz, measured up to the
            // next onset. Real closed hats with room sound still lose ~120 dB/s; open hats and
            // cymbals ring far longer. Too little free time to tell -> closed (the common case).
            const double rate = highDecayRate (env, times[i], nextOnset[i] - times[i], ft.highPre);
            onsets[i].highDecayDbPerSec = (float) rate;
            const float sustained = rate < 0.0 ? 0.0f : smoothStep (rate, 95.0, 65.0);
            const float washy = rate < 0.0 ? 0.0f : smoothStep (rate, 40.0, 25.0);
            c.scores[(size_t) DrumClass::ClosedHat] = 1.0f - sustained;
            c.scores[(size_t) DrumClass::OpenHat] = sustained * (1.0f - washy);
            c.scores[(size_t) DrumClass::Cymbal] = sustained * washy;
            c.scores[(size_t) DrumClass::Perc] = 0.05f;
            comps.push_back (c);
        }
    }

    // Level relative to the loudest hit of the same class.
    std::array<double, kNumDrumClasses> loudest {};
    for (auto& c : comps)
    {
        float total = 0.0f;
        for (float v : c.scores)
            total += v;
        for (auto& v : c.scores)
            v /= std::max (1e-6f, total);
        const auto cls = (size_t) (std::max_element (c.scores.begin(), c.scores.end()) - c.scores.begin());
        loudest[cls] = std::max (loudest[cls], c.energy);
    }

    for (size_t i = 0; i < comps.size(); ++i)
    {
        const auto& c = comps[i];
        auto order = c.scores;
        std::sort (order.begin(), order.end(), std::greater<float>());
        const auto cls = (size_t) (std::max_element (c.scores.begin(), c.scores.end()) - c.scores.begin());
        const double relDb = 10.0 * std::log10 (std::max (1e-20, c.energy) / std::max (1e-20, loudest[cls]));

        // Strength is the weakest of three cues, each mapped so 0.5 is the default operating
        // point: detector probability (0.5), level against the loudest hit of the class
        // (-30 dB) and onset salience (the adaptive peak-picking threshold). Sensitivity is a
        // single threshold on it, so the hit count is monotonic in the knob.
        const float probTerm = dsp::clamp01 ((c.prob - 0.1f) / 0.8f);
        const float levelTerm = dsp::clamp01 ((float) (1.0 + relDb / 60.0));
        const float salTerm = dsp::clamp01 ((c.salience - kMinSalience) / (2.0f * (1.0f - kMinSalience)));
        const float strength = std::min (probTerm, std::min (levelTerm, salTerm));
        if (strength <= 0.0f)
            continue;

        DrumHit h;
        h.time = c.time;
        h.cls = (DrumClass) cls;
        h.scores = c.scores;
        h.confidence = dsp::clamp01 (std::min (order[0] - order[1], 2.0f * std::abs (c.prob - 0.5f)));
        h.strength = strength;
        h.velocity = std::max (0.1f, std::min (1.0f, (float) (0.95 + 0.022 * relDb)));
        out.hits.push_back (h);
    }

    std::stable_sort (out.hits.begin(), out.hits.end(), [] (const DrumHit& a, const DrumHit& b) { return a.time < b.time; });
    if (onsetsOut != nullptr)
        *onsetsOut = std::move (onsets);
    ctx.report (1.0f);
    return out;
}

std::vector<Note> decodeDrums (const DrumAnalysis& analysis, const DrumSettings& settings)
{
    const float sens = dsp::clamp01 (std::isfinite (settings.sensitivity) ? settings.sensitivity : 0.5f);
    const double minGap = std::max (0.0, std::isfinite (settings.minGapMs) ? (double) settings.minGapMs : 40.0) * 0.001;
    // Strength 0.5 is the default operating point (see analyzeDrums); sensitivity 1 keeps every
    // stored hit, 0 keeps only near-certain hits close to the loudest of their class.
    const float minStrength = 0.8f - 0.8f * sens;

    std::array<std::vector<const DrumHit*>, kNumDrumClasses> perClass;
    for (const auto& h : analysis.hits)
    {
        if (! std::isfinite (h.time) || h.time < 0.0 || ! (h.strength >= minStrength))
            continue;
        const int c = std::max (0, std::min (kNumDrumClasses - 1, (int) h.cls));
        auto& list = perClass[(size_t) c];
        if (! list.empty() && h.time - list.back()->time < minGap)
        {
            if (h.strength > list.back()->strength)
                list.back() = &h;
            continue;
        }
        list.push_back (&h);
    }

    std::vector<Note> notes;
    for (int c = 0; c < kNumDrumClasses; ++c)
    {
        const auto& list = perClass[(size_t) c];
        for (size_t i = 0; i < list.size(); ++i)
        {
            Note n;
            n.start = list[i]->time;
            double len = 0.1;
            if (i + 1 < list.size())
                len = std::min (len, list[i + 1]->time - n.start - 0.002);
            n.end = n.start + std::max (0.01, len);
            n.pitch = drumClassToMidi ((DrumClass) c);
            n.velocity = dsp::clamp01 (list[i]->velocity);
            n.confidence = dsp::clamp01 (list[i]->confidence);
            notes.push_back (n);
        }
    }
    std::sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b) { return a.start < b.start || (a.start == b.start && a.pitch < b.pitch); });
    return notes;
}

} // namespace hs

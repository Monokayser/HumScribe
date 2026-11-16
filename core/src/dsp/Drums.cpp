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

    std::vector<int> pickPeaks (const std::vector<float>& odf)
    {
        const int n = (int) odf.size();
        const int localRadius = (int) std::lround (0.025 * kFrameRate);
        const int medianRadius = (int) std::lround (0.12 * kFrameRate);
        std::vector<int> peaks;
        std::vector<float> win;
        for (int f = 1; f + 1 < n; ++f)
        {
            const float v = odf[(size_t) f];
            if (v < 0.12f)
                continue;
            bool isMax = true;
            for (int g = std::max (0, f - localRadius); g <= std::min (n - 1, f + localRadius) && isMax; ++g)
                isMax = odf[(size_t) g] < v || (odf[(size_t) g] == v && g >= f);
            if (! isMax)
                continue;
            win.assign (odf.begin() + std::max (0, f - medianRadius), odf.begin() + std::min (n, f + medianRadius + 1));
            const float med = dsp::quantile (win, 0.5f);
            if (v >= med * 1.3f + 0.1f)
                peaks.push_back (f);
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
        double energy;  // linear energy of the component's bands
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
DrumAnalysis analyzeDrums (AudioView audio, const RunContext& ctx)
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
    double maxLow = 0.0, maxMid = 0.0, maxHigh = 0.0;
    for (int p : peaks)
    {
        const double t = refineTime (y, env, p);
        feats.push_back (measure (s, env, p, t));
        times.push_back (t);
        const auto& ft = feats.back();
        maxLow = std::max (maxLow, ft.lowSub + ft.lowHigh);
        maxMid = std::max (maxMid, ft.midB);
        maxHigh = std::max (maxHigh, ft.highE);
    }
    if (ctx.cancelled())
        return {};

    std::vector<float> lowFrames (s.numFrames);
    for (size_t f = 0; f < s.numFrames; ++f)
        lowFrames[f] = s.band[f][Sub] + s.band[f][Low];
    const double floorLow = dsp::quantile (lowFrames, 0.2f);
    const double floorMid = dsp::quantile (env.mid, 0.2f);
    const double floorHigh = dsp::quantile (env.high, 0.2f);

    // Component decomposition per onset. Every test is a ratio: against the background
    // just before the hit (rise), against the clip's strongest hit of that kind
    // (significance), or between bands of the same hit (spectral shape).
    std::vector<Component> comps;
    const double tiny = 1e-12;
    for (size_t i = 0; i < feats.size(); ++i)
    {
        const auto& ft = feats[i];
        const double lowTotal = ft.lowSub + ft.lowHigh;
        const double midToLow = ft.midStft / std::max (tiny, ft.lowEarly + ft.lowMid);
        // Flat (white-ish) noise has equal power density in the mid and high bands; hats and
        // cymbals put far more above 5 kHz. Measured after the first 6 ms in B so a beater
        // click does not count, and over 0-12 ms in E for a hat under a snare.
        const double flatB = (ft.highB / kHighBandwidth) / std::max (tiny, ft.midB / kMidBandwidth);
        const double flatE = (ft.highE / kHighBandwidth) / std::max (tiny, ft.midE / kMidBandwidth);
        const double midSustain = ft.midB / std::max (tiny, ft.midA);
        const double highSustain = ft.highB / std::max (tiny, ft.highA);

        // Background: a component must stand well clear of the clip's own noise floor.
        const double floorFactor = 6.0;
        const bool snare = ft.midB > 1e-3 * maxMid && ft.midB > floorFactor * floorMid && ft.midB > 1.0 * ft.midPre
                           && midSustain > 0.25 && midToLow > 0.03 && flatB < 2.5;
        // High-band energy not explained by flat noise from the snare.
        const double highExcess = snare ? ft.highE - 1.5 * ft.midE * (kHighBandwidth / kMidBandwidth) : ft.highE;
        const bool high = highExcess > 3e-4 * maxHigh && ft.highE > floorFactor * floorHigh && ft.highE > 1.0 * ft.highPre
                          && highSustain > 0.06 && (snare ? flatE > 1.5 : flatB > 1.5);
        const bool low = lowTotal > 1e-3 * maxLow && lowTotal > floorFactor * floorLow && ft.lowEarly > 2.0 * ft.lowPre
                         && (! snare || ft.lowSub > 2.0 * ft.lowHigh);

        if (low)
        {
            Component c { times[i], lowTotal, {} };
            const double subShare = ft.lowSub / std::max (tiny, lowTotal);
            const float kick = smoothStep (subShare, 0.25, 0.6);
            const float noisy = smoothStep (midToLow, 0.02, 0.15);
            c.scores[(size_t) DrumClass::Kick] = kick;
            c.scores[(size_t) DrumClass::Tom] = (1.0f - kick) * (1.0f - noisy);
            c.scores[(size_t) DrumClass::Snare] = (1.0f - kick) * noisy * 0.7f;
            c.scores[(size_t) DrumClass::Perc] = 0.05f;
            comps.push_back (c);
        }
        if (snare)
        {
            Component c { times[i], ft.midLong, {} };
            c.scores[(size_t) DrumClass::Snare] = 1.0f;
            c.scores[(size_t) DrumClass::Tom] = 0.25f * smoothStep (midToLow, 0.5, 0.05);  // body-heavy snare
            c.scores[(size_t) DrumClass::ClosedHat] = 0.3f * smoothStep (flatB, 2.0, 6.0);
            c.scores[(size_t) DrumClass::Perc] = 0.1f;
            comps.push_back (c);
        }
        if (high)
        {
            Component c { times[i], std::max (highExcess, tiny), {} };
            const double decay = ft.highLate / std::max (tiny, ft.highE);
            const double decayLong = ft.highLong / std::max (tiny, ft.highE);
            const float sustained = smoothStep (decay, 0.04, 0.15);
            const float washy = smoothStep (decayLong, 0.1, 0.25);  // still ringing after 120-250 ms
            c.scores[(size_t) DrumClass::ClosedHat] = 1.0f - sustained;
            c.scores[(size_t) DrumClass::OpenHat] = sustained * (1.0f - washy);
            c.scores[(size_t) DrumClass::Cymbal] = sustained * washy;
            c.scores[(size_t) DrumClass::Perc] = 0.05f;
            comps.push_back (c);
        }
    }

    // Strength / velocity relative to the loudest hit of the same class; drop components
    // far below it (decay ripples of a louder hit, bleed).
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
        if (relDb < -45.0)
            continue;

        DrumHit h;
        h.time = c.time;
        h.cls = (DrumClass) cls;
        h.scores = c.scores;
        h.confidence = dsp::clamp01 (order[0] - order[1]);
        h.strength = dsp::clamp01 ((float) (1.0 + relDb / 45.0));
        h.velocity = std::max (0.1f, std::min (1.0f, (float) (0.95 + 0.022 * relDb)));
        out.hits.push_back (h);
    }

    std::stable_sort (out.hits.begin(), out.hits.end(), [] (const DrumHit& a, const DrumHit& b) { return a.time < b.time; });
    ctx.report (1.0f);
    return out;
}

std::vector<Note> decodeDrums (const DrumAnalysis& analysis, const DrumSettings& settings)
{
    const float sens = dsp::clamp01 (std::isfinite (settings.sensitivity) ? settings.sensitivity : 0.5f);
    const double minGap = std::max (0.0, std::isfinite (settings.minGapMs) ? (double) settings.minGapMs : 40.0) * 0.001;
    // sensitivity 0.5 keeps hits within ~25 dB of the loudest of their class; 1.0 keeps all.
    const float minStrength = 0.75f - 0.75f * sens;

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

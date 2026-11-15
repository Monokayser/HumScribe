// pYIN in two stages:
//  1. per frame, YIN's cumulative-mean-normalised difference d'(tau) is evaluated against
//     100 thresholds weighted by a Beta(2, 18) prior; each threshold votes for the first
//     trough below it, giving pitch candidates with probabilities;
//  2. an HMM over (pitch bin x voiced/unvoiced) picks a smooth, octave-consistent path
//     with Viterbi.
// The difference function is computed with an FFT cross-correlation so analysis runs
// far faster than real time.
#include "Pyin.h"

#include "DspCommon.h"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace hs
{
namespace dsp
{
namespace
{
    struct Candidate
    {
        float midi;
        float prob;
        int bin;
    };

    constexpr int kNumThresholds = 100;
    constexpr float kAbsoluteMinWeight = 0.01f;  // pYIN's weight for "no trough below threshold"

    /** Cumulative Beta(2, 18) prior over the thresholds 0.01 .. 1.00. cdf[i] = P(s <= (i+1)/100). */
    std::vector<double> thresholdCdf()
    {
        std::vector<double> pdf (kNumThresholds), cdf (kNumThresholds);
        double total = 0.0;
        for (int i = 0; i < kNumThresholds; ++i)
        {
            const double s = (i + 1) / 100.0;
            pdf[(size_t) i] = s * std::pow (std::max (0.0, 1.0 - s), 17.0);
            total += pdf[(size_t) i];
        }
        double run = 0.0;
        for (int i = 0; i < kNumThresholds; ++i)
        {
            run += pdf[(size_t) i] / total;
            cdf[(size_t) i] = run;
        }
        return cdf;
    }

    /** Prior mass of thresholds s with s <= x. */
    double massBelow (const std::vector<double>& cdf, double x)
    {
        const int idx = (int) std::floor (x * 100.0 + 1e-9) - 1;  // largest i with (i+1)/100 <= x
        if (idx < 0)
            return 0.0;
        return cdf[(size_t) std::min (idx, kNumThresholds - 1)];
    }
}

bool runPyin (const std::vector<float>& x, const PyinConfig& cfg, PyinResult& result,
              const RunContext& ctx, float p0, float p1)
{
    result.midi.clear();
    result.voicedProb.clear();

    const double sr = cfg.sampleRate;
    const int hop = cfg.hop;
    const int W = cfg.window;
    const auto midiToHz = [] (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); };
    const int tauMax = (int) std::ceil (sr / midiToHz (cfg.minMidi)) + 2;
    const int tauMin = std::max (2, (int) std::floor (sr / midiToHz (cfg.maxMidi)));
    const int span = W + tauMax + 1;
    int N = 1;
    while (N < span)
        N <<= 1;

    const size_t numFrames = x.size() / (size_t) hop + 1;
    const int numBins = (int) std::floor ((cfg.maxMidi - cfg.minMidi) * cfg.binsPerSemitone) + 1;

    const Fft fft (N);
    const auto cdf = thresholdCdf();

    std::vector<float> re ((size_t) N), im ((size_t) N), seg ((size_t) span);
    std::vector<float> aRe ((size_t) N / 2 + 1), aIm ((size_t) N / 2 + 1), bRe ((size_t) N / 2 + 1), bIm ((size_t) N / 2 + 1);
    std::vector<double> prefix ((size_t) span + 1);
    std::vector<double> d ((size_t) tauMax + 2), dn ((size_t) tauMax + 2);

    std::vector<Candidate> candidates;
    std::vector<size_t> candStart (numFrames + 1, 0);
    std::vector<float> voicedMass (numFrames, 0.0f);
    candidates.reserve (numFrames * 4);

    const float yinShare = 0.8f;
    for (size_t f = 0; f < numFrames; ++f)
    {
        if ((f & 31) == 0)
        {
            if (ctx.cancelled())
                return false;
            ctx.report (p0 + (p1 - p0) * yinShare * (float) f / (float) numFrames);
        }

        candStart[f] = candidates.size();

        const long long start = (long long) f * hop - span / 2;
        for (int j = 0; j < span; ++j)
        {
            const long long idx = start + j;
            seg[(size_t) j] = (idx >= 0 && idx < (long long) x.size()) ? x[(size_t) idx] : 0.0f;
        }

        prefix[0] = 0.0;
        for (int j = 0; j < span; ++j)
            prefix[(size_t) j + 1] = prefix[(size_t) j] + (double) seg[(size_t) j] * seg[(size_t) j];

        const double e0 = prefix[(size_t) W];
        if (e0 < 1e-10 * W)  // about -100 dBFS: nothing to track
            continue;

        // r(tau) = sum_j a_j b_(j+tau), with a = first W samples, b = whole segment.
        std::fill (re.begin(), re.end(), 0.0f);
        std::fill (im.begin(), im.end(), 0.0f);
        std::copy (seg.begin(), seg.begin() + W, re.begin());
        std::copy (seg.begin(), seg.end(), im.begin());
        fft.transform (re.data(), im.data(), false);
        fft.splitTwoReal (re.data(), im.data(), aRe.data(), aIm.data(), bRe.data(), bIm.data());
        for (int k = 0; k <= N / 2; ++k)
        {
            // conj(A) * B
            const float pr = aRe[(size_t) k] * bRe[(size_t) k] + aIm[(size_t) k] * bIm[(size_t) k];
            const float pi = aRe[(size_t) k] * bIm[(size_t) k] - aIm[(size_t) k] * bRe[(size_t) k];
            re[(size_t) k] = pr;
            im[(size_t) k] = pi;
            if (k > 0 && k < N / 2)
            {
                re[(size_t) (N - k)] = pr;
                im[(size_t) (N - k)] = -pi;
            }
        }
        fft.transform (re.data(), im.data(), true);
        const double invN = 1.0 / N;

        for (int tau = 0; tau <= tauMax; ++tau)
        {
            const double eTau = prefix[(size_t) (tau + W)] - prefix[(size_t) tau];
            d[(size_t) tau] = std::max (0.0, e0 + eTau - 2.0 * re[(size_t) tau] * invN);
        }

        dn[0] = 1.0;
        double running = 0.0;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            running += d[(size_t) tau];
            dn[(size_t) tau] = running > 0.0 ? d[(size_t) tau] * tau / running : 1.0;
        }

        // Troughs of d' in increasing lag; each one collects the thresholds for which it
        // is the first trough below the threshold.
        double runningMin = 2.0;
        int globalTau = -1;
        double globalMin = std::numeric_limits<double>::max();
        double total = 0.0;
        for (int tau = tauMin; tau < tauMax; ++tau)
        {
            const double v = dn[(size_t) tau];
            if (! (v < dn[(size_t) tau - 1] && v <= dn[(size_t) tau + 1]))
                continue;

            if (v < globalMin)
            {
                globalMin = v;
                globalTau = tau;
            }

            double mass = 0.0;
            if (v < runningMin)
            {
                mass = massBelow (cdf, runningMin) - massBelow (cdf, v);
                runningMin = v;
            }

            if (mass <= 1e-6)
                continue;

            candidates.push_back ({ (float) tau, (float) mass, 0 });
            total += mass;
        }

        if (globalTau >= 0)
        {
            const double leftover = massBelow (cdf, globalMin) * kAbsoluteMinWeight;
            if (leftover > 1e-6)
            {
                bool merged = false;
                for (size_t c = candStart[f]; c < candidates.size(); ++c)
                    if ((int) candidates[c].midi == globalTau)
                    {
                        candidates[c].prob += (float) leftover;
                        merged = true;
                    }
                if (! merged)
                    candidates.push_back ({ (float) globalTau, (float) leftover, 0 });
                total += leftover;
            }
        }

        // Convert lags to pitch with parabolic interpolation on the raw difference function.
        size_t write = candStart[f];
        for (size_t c = candStart[f]; c < candidates.size(); ++c)
        {
            const int tau = (int) candidates[c].midi;
            const double y0 = d[(size_t) tau - 1], y1 = d[(size_t) tau], y2 = d[(size_t) tau + 1];
            const double denom = y0 - 2.0 * y1 + y2;
            double shift = denom > 0.0 ? 0.5 * (y0 - y2) / denom : 0.0;
            shift = std::max (-1.0, std::min (1.0, shift));
            const double hz = sr / (tau + shift);
            const double midi = 69.0 + 12.0 * std::log2 (hz / 440.0);
            const int bin = (int) std::lround ((midi - cfg.minMidi) * cfg.binsPerSemitone);
            if (bin < 0 || bin >= numBins)
            {
                total -= candidates[c].prob;
                continue;
            }
            candidates[write++] = { (float) midi, candidates[c].prob, bin };
        }
        candidates.resize (write);
        voicedMass[f] = (float) std::max (0.0, std::min (1.0, total));
    }
    candStart[numFrames] = candidates.size();

    //==========================================================================
    // HMM decoding. States: [0, numBins) voiced, [numBins, 2 * numBins) unvoiced; both
    // carry a pitch bin so the pitch path stays continuous across short unvoiced gaps.
    const int maxStep = std::max (1, (int) std::lround (cfg.maxSemitonesPerSecond * cfg.binsPerSemitone * hop / sr));
    std::vector<float> logTri ((size_t) (2 * maxStep + 1));
    for (int s = -maxStep; s <= maxStep; ++s)
        logTri[(size_t) (s + maxStep)] = (float) std::log ((double) (maxStep + 1 - std::abs (s)));
    std::vector<float> logRowNorm ((size_t) numBins);
    for (int b = 0; b < numBins; ++b)
    {
        double sum = 0.0;
        for (int s = -maxStep; s <= maxStep; ++s)
            if (b + s >= 0 && b + s < numBins)
                sum += maxStep + 1 - std::abs (s);
        logRowNorm[(size_t) b] = (float) std::log (sum);
    }
    const float logStay = (float) std::log (1.0 - cfg.switchProb);
    const float logSwitch = (float) std::log (cfg.switchProb);
    const float logFloor = (float) std::log (1e-12);

    const int numStates = 2 * numBins;
    std::vector<float> delta ((size_t) numStates), next ((size_t) numStates), obsVoiced ((size_t) numBins);
    std::vector<float> src ((size_t) numStates);
    std::vector<uint8_t> back (numFrames * (size_t) numStates);  // (source offset + maxStep) * 2 + source voicing

    auto observe = [&] (size_t f)
    {
        std::fill (obsVoiced.begin(), obsVoiced.end(), 0.0f);
        for (size_t c = candStart[f]; c < candStart[f + 1]; ++c)
            obsVoiced[(size_t) candidates[c].bin] += candidates[c].prob;
        for (auto& o : obsVoiced)
            o = o > 1e-12f ? std::log (o) : logFloor;
        return (float) std::log (std::max (1e-12, (1.0 - voicedMass[f]) / numBins));
    };

    {
        const float logUnvoiced = observe (0);
        for (int b = 0; b < numBins; ++b)
        {
            delta[(size_t) b] = obsVoiced[(size_t) b];
            delta[(size_t) (numBins + b)] = logUnvoiced;
        }
    }

    for (size_t f = 1; f < numFrames; ++f)
    {
        if ((f & 255) == 0)
        {
            if (ctx.cancelled())
                return false;
            ctx.report (p0 + (p1 - p0) * (yinShare + (1.0f - yinShare) * (float) f / (float) numFrames));
        }

        for (int s = 0; s < numStates; ++s)
            src[(size_t) s] = delta[(size_t) s] - logRowNorm[(size_t) (s % numBins)];

        const float logUnvoiced = observe (f);
        uint8_t* bp = back.data() + f * (size_t) numStates;
        float best = -std::numeric_limits<float>::max();

        for (int b = 0; b < numBins; ++b)
        {
            const int lo = std::max (-maxStep, -b), hi = std::min (maxStep, numBins - 1 - b);
            float mv = -std::numeric_limits<float>::max(), mu = mv;
            int av = 0, au = 0;
            for (int s = lo; s <= hi; ++s)
            {
                const float t = logTri[(size_t) (s + maxStep)];
                const float cv = src[(size_t) (b + s)] + t;
                const float cu = src[(size_t) (numBins + b + s)] + t;
                if (cv > mv) { mv = cv; av = s; }
                if (cu > mu) { mu = cu; au = s; }
            }

            // Target voiced.
            {
                const float fromV = mv + logStay, fromU = mu + logSwitch;
                const bool v = fromV >= fromU;
                const float val = (v ? fromV : fromU) + obsVoiced[(size_t) b];
                next[(size_t) b] = val;
                bp[b] = (uint8_t) (((v ? av : au) + maxStep) * 2 + (v ? 0 : 1));
                best = std::max (best, val);
            }
            // Target unvoiced.
            {
                const float fromV = mv + logSwitch, fromU = mu + logStay;
                const bool v = fromV > fromU;
                const float val = (v ? fromV : fromU) + logUnvoiced;
                next[(size_t) (numBins + b)] = val;
                bp[numBins + b] = (uint8_t) (((v ? av : au) + maxStep) * 2 + (v ? 0 : 1));
                best = std::max (best, val);
            }
        }

        for (int s = 0; s < numStates; ++s)
            delta[(size_t) s] = next[(size_t) s] - best;
    }

    // Backtrack.
    std::vector<int> path (numFrames);
    path[numFrames - 1] = (int) (std::max_element (delta.begin(), delta.end()) - delta.begin());
    for (size_t f = numFrames - 1; f > 0; --f)
    {
        const int s = path[f];
        const uint8_t code = back[f * (size_t) numStates + (size_t) s];
        const int offset = code / 2 - maxStep;
        const int srcVoicing = code & 1;
        path[f - 1] = srcVoicing * numBins + (s % numBins) + offset;
    }

    result.midi.assign (numFrames, 0.0f);
    result.voicedProb.assign (numFrames, 0.0f);
    const int nearBins = (int) std::lround (cfg.binsPerSemitone);
    for (size_t f = 0; f < numFrames; ++f)
    {
        const bool voiced = path[f] < numBins;
        const int bin = path[f] % numBins;

        int bestDist = nearBins + 1;
        float midi = 0.0f;
        for (size_t c = candStart[f]; c < candStart[f + 1]; ++c)
        {
            const int dist = std::abs (candidates[c].bin - bin);
            if (dist < bestDist)
            {
                bestDist = dist;
                midi = candidates[c].midi;
            }
        }
        if (midi == 0.0f && voiced)
            midi = (float) (cfg.minMidi + bin / cfg.binsPerSemitone);

        result.midi[f] = midi;
        // Keep the raw evidence so the decoder's sensitivity can act on it, but discount
        // frames the HMM judged unvoiced.
        result.voicedProb[f] = voiced ? voicedMass[f] : 0.5f * voicedMass[f];
    }

    ctx.report (p1);
    return true;
}

} // namespace dsp
} // namespace hs

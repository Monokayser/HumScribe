// Voice / humming transcription.
//
// analyzeVoice: resample to 22.05 kHz, high-pass, pYIN pitch track, RMS level and a
// spectral-flux onset strength, all on one ~11.6 ms frame grid.
//
// decodeVoice: voicing gate (sensitivity; pYIN probability or a steady pitch track) ->
// global tuning offset (circular mean of the fractional pitch) -> per voiced region, a
// minimum-cost integer-note path whose switch penalty grows with `smoothing` (vibrato and
// scoops never pay for two switches, real steps do) -> re-articulation splits on clear level
// dips / onsets -> note pitch from the median of the stable part -> gap merging,
// short-fragment absorption, scoop / sag absorption and intonation-drift rejoining.
#include "hs/Voice.h"

#include "DspCommon.h"
#include "Pyin.h"

#include <algorithm>
#include <limits>

namespace hs
{
namespace
{
    constexpr double kAnalysisRate = 22050.0;
    constexpr int kHop = 256;
    constexpr int kLevelWindow = 512;  // 23 ms: short enough to see the dip between "da-da"
    constexpr int kFluxWindow = 1024;

    void computeLevel (const std::vector<float>& y, size_t numFrames, std::vector<float>& level)
    {
        std::vector<double> prefix (y.size() + 1, 0.0);
        for (size_t i = 0; i < y.size(); ++i)
            prefix[i + 1] = prefix[i] + (double) y[i] * y[i];

        level.assign (numFrames, -100.0f);
        for (size_t f = 0; f < numFrames; ++f)
        {
            const long long c = (long long) f * kHop;
            const long long a = std::max (0LL, c - kLevelWindow / 2);
            const long long b = std::min ((long long) y.size(), c + kLevelWindow / 2);
            if (b <= a)
                continue;
            const double ms = (prefix[(size_t) b] - prefix[(size_t) a]) / kLevelWindow;
            level[f] = (float) std::max (-100.0, 10.0 * std::log10 (ms + 1e-10));
        }
    }

    /** Log-compressed, half-wave-rectified spectral flux (lag of two hops, 64 Hz - 5 kHz). */
    bool computeOnsetStrength (const std::vector<float>& y, size_t numFrames, std::vector<float>& onset,
                               const RunContext& ctx, float p0, float p1)
    {
        const int N = kFluxWindow;
        const dsp::Fft fft (N);
        const auto window = dsp::hannWindow (N);
        double windowSum = 0.0;
        for (float w : window)
            windowSum += w;
        const float scale = (float) (2.0 / windowSum);
        const int k0 = 3, k1 = (int) (5000.0 * N / kAnalysisRate);
        const int numBins = k1 - k0 + 1;

        std::vector<float> re ((size_t) N), im ((size_t) N);
        std::vector<float> aRe ((size_t) N / 2 + 1), aIm ((size_t) N / 2 + 1), bRe ((size_t) N / 2 + 1), bIm ((size_t) N / 2 + 1);
        std::vector<float> logMag (numFrames * (size_t) numBins);

        auto frameSample = [&] (size_t f, int j) -> float
        {
            const long long idx = (long long) f * kHop - N / 2 + j;
            return (f < numFrames && idx >= 0 && idx < (long long) y.size()) ? y[(size_t) idx] * window[(size_t) j] : 0.0f;
        };

        for (size_t f = 0; f < numFrames; f += 2)
        {
            if ((f & 63) == 0)
            {
                if (ctx.cancelled())
                    return false;
                ctx.report (p0 + (p1 - p0) * 0.9f * (float) f / (float) numFrames);
            }
            for (int j = 0; j < N; ++j)
            {
                re[(size_t) j] = frameSample (f, j);
                im[(size_t) j] = frameSample (f + 1, j);
            }
            fft.transform (re.data(), im.data(), false);
            fft.splitTwoReal (re.data(), im.data(), aRe.data(), aIm.data(), bRe.data(), bIm.data());
            for (int k = k0; k <= k1; ++k)
            {
                const float ma = scale * std::sqrt (aRe[(size_t) k] * aRe[(size_t) k] + aIm[(size_t) k] * aIm[(size_t) k]);
                logMag[f * (size_t) numBins + (size_t) (k - k0)] = std::log1p (100.0f * ma);
                if (f + 1 < numFrames)
                {
                    const float mb = scale * std::sqrt (bRe[(size_t) k] * bRe[(size_t) k] + bIm[(size_t) k] * bIm[(size_t) k]);
                    logMag[(f + 1) * (size_t) numBins + (size_t) (k - k0)] = std::log1p (100.0f * mb);
                }
            }
        }

        std::vector<float> flux (numFrames, 0.0f);
        for (size_t f = 2; f < numFrames; ++f)
        {
            const float* cur = &logMag[f * (size_t) numBins];
            const float* prev = &logMag[(f - 2) * (size_t) numBins];
            float sum = 0.0f;
            for (int k = 0; k < numBins; ++k)
                sum += std::max (0.0f, cur[k] - prev[k]);
            flux[f] = sum / (float) numBins;
        }

        // Normalise to the clip's clear attacks, but never amplify a near-silent clip:
        // the floor is roughly the flux of a soft (-40 dBFS) note attack.
        constexpr float kFluxFloor = 0.02f;
        const float ref = std::max (kFluxFloor, dsp::quantile (flux, 0.98f));
        onset.resize (numFrames);
        for (size_t f = 0; f < numFrames; ++f)
            onset[f] = std::min (3.0f, flux[f] / ref);
        ctx.report (p1);
        return true;
    }

    //==========================================================================
    struct Seg
    {
        int s = 0, e = 0;   // inclusive frame range
        int pitch = 0;
        bool articulated = false;  // the boundary before this note shows a re-attack
    };

    float medianOf (std::vector<float> v) { return dsp::quantile (std::move (v), 0.5f); }
}

//==============================================================================
VoiceAnalysis analyzeVoice (AudioView audio, const RunContext& ctx)
{
    VoiceAnalysis out;
    auto x = dsp::sanitize (audio, ctx);
    if (x.empty() || ctx.cancelled())
        return out;
    ctx.report (0.0f);

    std::vector<float> y;
    if (! dsp::resample (x, audio.sampleRate, kAnalysisRate, y, ctx, 0.0f, 0.12f))
        return {};
    x = {};
    dsp::highPass (y, kAnalysisRate, 45.0);

    dsp::PyinConfig cfg;
    cfg.sampleRate = kAnalysisRate;
    cfg.hop = kHop;
    dsp::PyinResult pitch;
    if (! dsp::runPyin (y, cfg, pitch, ctx, 0.12f, 0.88f))
        return {};

    const size_t n = pitch.midi.size();
    std::vector<float> level, onset;
    computeLevel (y, n, level);
    if (! computeOnsetStrength (y, n, onset, ctx, 0.88f, 1.0f))
        return {};

    out.frameRate = kAnalysisRate / kHop;
    out.midiPitch = std::move (pitch.midi);
    out.voicedProb = std::move (pitch.voicedProb);
    out.levelDb = std::move (level);
    out.onsetStrength = std::move (onset);
    ctx.report (1.0f);
    return out;
}

//==============================================================================
std::vector<Note> decodeVoice (const VoiceAnalysis& a, const VoiceSettings& settings)
{
    const size_t n = a.numFrames();
    if (n == 0 || ! (a.frameRate > 0.0) || ! std::isfinite (a.frameRate)
        || a.voicedProb.size() != n || a.levelDb.size() != n || a.onsetStrength.size() != n)
        return {};

    const float sens = dsp::clamp01 (std::isfinite (settings.sensitivity) ? settings.sensitivity : 0.5f);
    const float smooth = dsp::clamp01 (std::isfinite (settings.smoothing) ? settings.smoothing : 0.5f);
    const double fr = a.frameRate;
    const double hop = 1.0 / fr;
    const double minNoteSec = std::max (0.0, std::isfinite (settings.minNoteMs) ? (double) settings.minNoteMs : 90.0) * 0.001;
    const double mergeGapSec = std::max (0.0, std::isfinite (settings.mergeGapMs) ? (double) settings.mergeGapMs : 60.0) * 0.001;

    auto pitchAt = [&] (size_t f) { const float p = a.midiPitch[f]; return std::isfinite (p) && p > 0.0f ? p : 0.0f; };
    auto levelAt = [&] (size_t f) { const float l = a.levelDb[f]; return std::isfinite (l) ? std::max (-100.0f, l) : -100.0f; };
    auto probAt = [&] (size_t f) { const float v = a.voicedProb[f]; return std::isfinite (v) ? dsp::clamp01 (v) : 0.0f; };
    auto onsetAt = [&] (size_t f) { const float o = a.onsetStrength[f]; return std::isfinite (o) ? std::max (0.0f, o) : 0.0f; };

    // Reference level: the loud, clearly pitched part of the take.
    std::vector<float> pitchedLevels;
    for (size_t f = 0; f < n; ++f)
        if (pitchAt (f) > 0.0f && probAt (f) > 0.5f)
            pitchedLevels.push_back (levelAt (f));
    if (pitchedLevels.empty())
        for (size_t f = 0; f < n; ++f)
            if (pitchAt (f) > 0.0f && probAt (f) > 0.1f)
                pitchedLevels.push_back (levelAt (f));
    if (pitchedLevels.empty())
        return {};
    const float refDb = dsp::quantile (pitchedLevels, 0.95f);

    const float probThreshold = 0.55f - 0.4f * sens;
    const float floorDb = std::max (refDb - (22.0f + 26.0f * sens), -55.0f - 25.0f * sens);

    std::vector<char> voiced (n, 0);
    for (size_t f = 0; f < n; ++f)
        voiced[f] = pitchAt (f) > 0.0f && probAt (f) >= probThreshold && levelAt (f) >= floorDb;

    // Pitch-stability voicing. pYIN's voicing probability collapses on some real voices (low
    // male voices, breathy or reverberant takes) while its pitch track stays steady, so a frame
    // also counts as pitched when the track moves smoothly for ~70 ms around it and the level
    // is well above the take's floor. Noise and breath give a wandering track.
    {
        const int r = std::max (2, (int) std::lround (0.035 * fr));
        const float stableFloorDb = std::max (refDb - (16.0f + 20.0f * sens), -50.0f - 20.0f * sens);
        std::vector<char> extra (n, 0);
        for (size_t f = (size_t) r; f + (size_t) r < n; ++f)
        {
            if (voiced[f] || pitchAt (f) <= 0.0f || levelAt (f) < stableFloorDb)
                continue;
            bool steady = true;
            for (size_t g = f - (size_t) r + 1; g <= f + (size_t) r && steady; ++g)
                steady = pitchAt (g) > 0.0f && pitchAt (g - 1) > 0.0f && std::abs (pitchAt (g) - pitchAt (g - 1)) < 0.5f;
            extra[f] = steady;
        }
        for (size_t f = 0; f < n; ++f)
            voiced[f] = voiced[f] || extra[f];
    }

    // Runs shorter than ~35 ms are clicks or glitches, not notes.
    const int minRun = std::max (2, (int) std::lround (0.035 * fr));
    for (size_t f = 0; f < n;)
    {
        if (! voiced[f]) { ++f; continue; }
        size_t g = f;
        while (g < n && voiced[g])
            ++g;
        if ((int) (g - f) < minRun)
            std::fill (voiced.begin() + (long long) f, voiced.begin() + (long long) g, (char) 0);
        f = g;
    }

    // Global tuning: circular mean of the fractional pitch over steady frames, so a take
    // that is 40 cents sharp still rounds to the intended notes. Scoops (fast-moving
    // frames) are excluded; vibrato is symmetric and averages out.
    double sx = 0.0, sy = 0.0;
    for (size_t f = 1; f + 1 < n; ++f)
    {
        if (! voiced[f] || ! voiced[f - 1] || ! voiced[f + 1])
            continue;
        const float slope = std::abs (pitchAt (f + 1) - pitchAt (f - 1));
        if (slope > 0.3f)
            continue;
        const double w = probAt (f);
        const double phase = 2.0 * dsp::kPi * pitchAt (f);
        sx += w * std::cos (phase);
        sy += w * std::sin (phase);
    }
    const double tuning = (sx != 0.0 || sy != 0.0) ? std::atan2 (sy, sx) / (2.0 * dsp::kPi) : 0.0;

    std::vector<float> q (n, 0.0f);
    for (size_t f = 0; f < n; ++f)
        q[f] = pitchAt (f) > 0.0f ? (float) (pitchAt (f) - tuning) : 0.0f;

    // Re-articulation of one pitch needs a clear level dip: real singing (vibrato, vowel
    // colour, choir room) moves the level by several dB inside one note. Measured on CSD
    // (tuning split): 12 dB at sensitivity 0 (9 dB at the default), or 6 dB with an onset.
    const float dipThreshold = 12.0f - 6.0f * sens;  // dB
    const float onsetDipMin = 6.0f, onsetMin = 0.6f;
    const int dipWindow = std::max (2, (int) std::lround (0.12 * fr));
    const double switchPenalty = (0.014 + 0.035 * smooth) * fr;  // in "semitone-frames"

    auto boundaryDip = [&] (int endPrev, int startNext)
    {
        float left = -100.0f, right = -100.0f, middle = 1000.0f;
        for (int f = std::max (0, endPrev - dipWindow); f <= endPrev; ++f)
            left = std::max (left, levelAt ((size_t) f));
        for (int f = startNext; f <= std::min ((int) n - 1, startNext + dipWindow); ++f)
            right = std::max (right, levelAt ((size_t) f));
        for (int f = std::max (0, endPrev - 1); f <= std::min ((int) n - 1, startNext + 1); ++f)
            middle = std::min (middle, levelAt ((size_t) f));
        return std::min (left, right) - middle;
    };
    auto onsetNear = [&] (int f)
    {
        float m = 0.0f;
        for (int g = std::max (0, f - 2); g <= std::min ((int) n - 1, f + 3); ++g)
            m = std::max (m, onsetAt ((size_t) g));
        return m;
    };
    auto isArticulated = [&] (int endPrev, int startNext)
    {
        const float dip = boundaryDip (endPrev, startNext);
        return dip >= dipThreshold || (dip >= onsetDipMin && onsetNear (startNext) >= onsetMin);
    };

    std::vector<Seg> segs;
    for (size_t f = 0; f < n;)
    {
        if (! voiced[f]) { ++f; continue; }
        const int r0 = (int) f;
        while (f < n && voiced[f])
            ++f;
        const int r1 = (int) f - 1;
        const int len = r1 - r0 + 1;

        float regionMax = -100.0f, lo = 1000.0f, hi = -1000.0f;
        for (int g = r0; g <= r1; ++g)
        {
            regionMax = std::max (regionMax, levelAt ((size_t) g));
            lo = std::min (lo, q[(size_t) g]);
            hi = std::max (hi, q[(size_t) g]);
        }
        const int base = (int) std::floor (lo) - 1;
        const int numStates = std::min (128, (int) std::ceil (hi) + 1 - base + 1);

        // Minimum-cost integer-note path: L1 distance (capped, so octave glitches are cheap
        // to ignore) weighted by frame reliability, plus a fixed cost per note change.
        std::vector<double> cost ((size_t) numStates), nextCost ((size_t) numStates);
        std::vector<int16_t> from ((size_t) len * (size_t) numStates);
        for (int g = 0; g < len; ++g)
        {
            const size_t fi = (size_t) (r0 + g);
            const double w = std::max (0.2f, probAt (fi)) * std::min (1.0f, std::max (0.1f, (levelAt (fi) - (regionMax - 30.0f)) / 15.0f));
            int bestPrev = 0;
            for (int s = 1; s < numStates; ++s)
                if (cost[(size_t) s] < cost[(size_t) bestPrev])
                    bestPrev = s;
            for (int s = 0; s < numStates; ++s)
            {
                const double local = w * std::min (1.5, (double) std::abs (q[fi] - (float) (base + s)));
                if (g == 0)
                {
                    nextCost[(size_t) s] = local;
                    from[(size_t) s] = (int16_t) s;
                    continue;
                }
                const double stay = cost[(size_t) s];
                const double jump = cost[(size_t) bestPrev] + switchPenalty;
                const bool stays = stay <= jump;
                nextCost[(size_t) s] = (stays ? stay : jump) + local;
                from[(size_t) g * (size_t) numStates + (size_t) s] = (int16_t) (stays ? s : bestPrev);
            }
            std::swap (cost, nextCost);
        }
        std::vector<int> label ((size_t) len);
        int state = (int) (std::min_element (cost.begin(), cost.end()) - cost.begin());
        for (int g = len - 1; g >= 0; --g)
        {
            label[(size_t) g] = state;
            state = from[(size_t) g * (size_t) numStates + (size_t) state];
        }

        // Pitch segments of this region.
        std::vector<Seg> regionSegs;
        for (int g = 0; g < len;)
        {
            int h = g;
            while (h < len && label[(size_t) h] == label[(size_t) g])
                ++h;
            Seg sg;
            sg.s = r0 + g;
            sg.e = r0 + h - 1;
            regionSegs.push_back (sg);
            g = h;
        }

        // Re-articulations of one pitch: split at deep level dips.
        if (settings.splitRepeated)
        {
            std::vector<Seg> split;
            const int margin = std::max (3, (int) std::lround (0.05 * fr));
            for (const auto& sg : regionSegs)
            {
                std::vector<std::pair<float, int>> dips;
                for (int g = sg.s + margin; g <= sg.e - margin; ++g)
                {
                    const float l = levelAt ((size_t) g);
                    if (! (l <= levelAt ((size_t) g - 1) && l <= levelAt ((size_t) g + 1)))
                        continue;
                    float left = -100.0f, right = -100.0f;
                    for (int k = std::max (sg.s, g - dipWindow); k <= g; ++k) left = std::max (left, levelAt ((size_t) k));
                    for (int k = g; k <= std::min (sg.e, g + dipWindow); ++k) right = std::max (right, levelAt ((size_t) k));
                    const float dip = std::min (left, right) - l;
                    if (dip >= dipThreshold || (dip >= onsetDipMin && onsetNear (g) >= onsetMin))
                        dips.push_back ({ dip, g });
                }
                std::sort (dips.begin(), dips.end(), [] (auto x, auto y) { return x.first > y.first; });
                std::vector<int> cuts;
                for (const auto& d : dips)
                {
                    bool farEnough = true;
                    for (int c : cuts)
                        farEnough = farEnough && std::abs (c - d.second) >= margin;
                    if (farEnough)
                        cuts.push_back (d.second);
                }
                std::sort (cuts.begin(), cuts.end());
                int s0 = sg.s;
                for (int c : cuts)
                {
                    Seg part;
                    part.s = s0;
                    part.e = c;
                    split.push_back (part);
                    s0 = c + 1;
                }
                Seg last;
                last.s = s0;
                last.e = sg.e;
                split.push_back (last);
            }
            regionSegs = std::move (split);
        }

        for (auto& sg : regionSegs)
            segs.push_back (sg);
    }

    if (segs.empty())
        return {};

    // Note pitch from the stable part: skip the scoop at the start.
    auto stablePitch = [&] (const Seg& sg)
    {
        const int len = sg.e - sg.s + 1;
        const int skip = std::min (len / 3, (int) std::lround (0.07 * fr));
        std::vector<float> v;
        for (int g = sg.s + skip; g <= sg.e; ++g)
            v.push_back (q[(size_t) g]);
        return (int) std::lround (medianOf (std::move (v)));
    };
    for (size_t i = 0; i < segs.size(); ++i)
    {
        segs[i].pitch = stablePitch (segs[i]);
        segs[i].articulated = i == 0 || segs[i].s > segs[i - 1].e + 1 || isArticulated (segs[i - 1].e, segs[i].s);
        if (i > 0 && segs[i].s > segs[i - 1].e + 1)
        {
            // A voicing gap counts as a re-attack only if the level really dipped or a
            // new onset follows; otherwise it is a dropout inside one sung note.
            segs[i].articulated = isArticulated (segs[i - 1].e, segs[i].s);
        }
    }

    auto mergeInto = [&] (std::vector<Seg>& v, size_t keep, size_t drop)
    {
        v[keep].s = std::min (v[keep].s, v[drop].s);
        v[keep].e = std::max (v[keep].e, v[drop].e);
        if (drop < keep)
            v[keep].articulated = v[drop].articulated;
        v.erase (v.begin() + (long long) drop);
    };

    // Join same-pitch neighbours that are not re-articulated.
    for (size_t i = 1; i < segs.size();)
    {
        const double gap = (segs[i].s - segs[i - 1].e - 1) * hop;
        const bool samePitch = segs[i].pitch == segs[i - 1].pitch;
        const bool separate = settings.splitRepeated && segs[i].articulated;
        if (samePitch && gap <= mergeGapSec && ! separate)
            mergeInto (segs, i - 1, i);
        else
            ++i;
    }

    // Absorb fragments shorter than minNoteMs into a touching neighbour (prefer one
    // not separated by a re-attack, then the closer pitch); drop isolated ones.
    const int touchFrames = 2;
    for (;;)
    {
        int shortest = -1;
        int shortestLen = std::numeric_limits<int>::max();
        for (size_t i = 0; i < segs.size(); ++i)
        {
            const int len = segs[i].e - segs[i].s + 1;
            if (len * hop < minNoteSec && len < shortestLen)
            {
                shortest = (int) i;
                shortestLen = len;
            }
        }
        if (shortest < 0)
            break;

        const size_t i = (size_t) shortest;
        const bool hasPrev = i > 0 && segs[i].s - segs[i - 1].e - 1 <= touchFrames;
        const bool hasNext = i + 1 < segs.size() && segs[i + 1].s - segs[i].e - 1 <= touchFrames;
        if (! hasPrev && ! hasNext)
        {
            segs.erase (segs.begin() + (long long) i);
            continue;
        }

        bool toNext = hasNext;
        if (hasPrev && hasNext)
        {
            const bool prevSoft = ! segs[i].articulated;
            const bool nextSoft = ! segs[i + 1].articulated;
            if (prevSoft != nextSoft)
                toNext = nextSoft;
            else
                toNext = std::abs (segs[i + 1].pitch - segs[i].pitch) <= std::abs (segs[i - 1].pitch - segs[i].pitch);
        }
        if (toNext)
            mergeInto (segs, i + 1, i);
        else
            mergeInto (segs, i - 1, i);
    }

    if (segs.empty())
        return {};

    // Scoops and sags: real singers often attack a note from a neighbouring semitone or let
    // it droop at the end. A short segment attached (no re-attack) to a much longer one a
    // semitone or two away, whose pitch is gliding rather than resting on its own semitone,
    // belongs to the longer note.
    {
        const int maxGlide = (int) std::lround ((0.12 + 0.16 * smooth) * fr);
        auto isPlateau = [&] (const Seg& sg)
        {
            const int len = sg.e - sg.s + 1;
            int near = 0;
            for (int g = sg.s; g <= sg.e; ++g)
                near += std::abs (q[(size_t) g] - (float) sg.pitch) < 0.35f;
            const int third = std::max (1, len / 3);
            std::vector<float> head, tail;
            for (int g = sg.s; g < sg.s + third; ++g) head.push_back (q[(size_t) g]);
            for (int g = sg.e - third + 1; g <= sg.e; ++g) tail.push_back (q[(size_t) g]);
            const float slope = medianOf (tail) - medianOf (head);
            return near >= (int) std::ceil (0.6 * len) && std::abs (slope) < 0.5f;
        };
        auto attached = [&] (size_t a, size_t b)  // b directly follows a without a re-attack
        { return segs[b].s - segs[a].e - 1 <= touchFrames && ! segs[b].articulated && std::abs (segs[a].pitch - segs[b].pitch) <= 2; };
        for (bool changed = true; changed;)
        {
            changed = false;
            for (size_t i = 0; i < segs.size() && ! changed; ++i)
            {
                const int len = segs[i].e - segs[i].s + 1;
                if (len > maxGlide || isPlateau (segs[i]))
                    continue;
                const bool intoNext = i + 1 < segs.size() && attached (i, i + 1) && segs[i + 1].e - segs[i + 1].s + 1 >= 2 * len;
                const bool intoPrev = i > 0 && attached (i - 1, i) && segs[i - 1].e - segs[i - 1].s + 1 >= 2 * len;
                if (intoNext)
                    mergeInto (segs, i + 1, i);
                else if (intoPrev)
                    mergeInto (segs, i - 1, i);
                changed = intoNext || intoPrev;
            }
        }
    }

    // Intonation drift: a held note whose pitch wanders across a semitone boundary is cut in
    // two by the integer path, with the two parts' median pitches well under a semitone apart.
    // A real legato step sits on two plateaus about a semitone apart. Rejoin drift and give the
    // note the median of all its frames.
    {
        const float maxDrift = 0.7f;
        auto medianQ = [&] (int s, int e)
        {
            std::vector<float> v;
            for (int g = s; g <= e; ++g)
                if (q[(size_t) g] > 0.0f)
                    v.push_back (q[(size_t) g]);
            return v.empty() ? 0.0f : medianOf (std::move (v));
        };
        for (size_t i = 1; i < segs.size();)
        {
            const Seg first = segs[i - 1], second = segs[i];
            const bool attachedPair = second.s - first.e - 1 <= touchFrames && ! second.articulated && std::abs (first.pitch - second.pitch) == 1;
            if (attachedPair && std::abs (medianQ (first.s, first.e) - medianQ (second.s, second.e)) < maxDrift)
            {
                const int s = first.s, e = second.e;
                const bool keepFirst = first.e - first.s >= second.e - second.s;
                mergeInto (segs, keepFirst ? i - 1 : i, keepFirst ? i : i - 1);
                auto& m = segs[i - 1];
                m.s = s;
                m.e = e;
                m.pitch = (int) std::lround (medianQ (s, e));
                continue;  // the merged note may drift into the next one too
            }
            ++i;
        }
    }

    // Legato pitch changes: the minimum-cost path switches near the middle of the glide
    // (and a fast leap may leave a few unvoiced frames). The note really starts where
    // the pitch begins to leave the old note, so move the boundary back to there.
    const int maxLegatoGap = (int) std::lround (0.08 * fr);
    const int maxBack = (int) std::lround (0.06 * fr);
    for (size_t i = 1; i < segs.size(); ++i)
    {
        auto& prev = segs[i - 1];
        auto& cur = segs[i];
        const int gap = cur.s - prev.e - 1;
        if (cur.pitch == prev.pitch || cur.articulated || gap > maxLegatoGap)
            continue;
        const float dir = cur.pitch > prev.pitch ? 1.0f : -1.0f;
        int b = prev.e + 1;
        const int limit = std::max (prev.s + 2, b - maxBack);
        while (b - 1 >= limit && q[(size_t) b - 1] > 0.0f && (q[(size_t) b - 1] - (float) prev.pitch) * dir > 0.45f)
            --b;
        prev.e = b - 1;
        cur.s = b;
    }

    // Velocity relative to the loudest note; confidence from voicing probability.
    std::vector<float> noteLevel (segs.size());
    float loudest = -100.0f;
    for (size_t i = 0; i < segs.size(); ++i)
    {
        std::vector<float> lv;
        for (int g = segs[i].s; g <= segs[i].e; ++g)
            lv.push_back (levelAt ((size_t) g));
        noteLevel[i] = dsp::quantile (lv, 0.8f);
        loudest = std::max (loudest, noteLevel[i]);
    }

    std::vector<Note> notes;
    notes.reserve (segs.size());
    for (size_t i = 0; i < segs.size(); ++i)
    {
        const auto& sg = segs[i];
        double prob = 0.0;
        for (int g = sg.s; g <= sg.e; ++g)
            prob += probAt ((size_t) g);
        Note note;
        note.start = sg.s * hop;
        note.end = (sg.e + 1) * hop;
        note.pitch = std::max (0, std::min (127, sg.pitch));
        note.velocity = std::max (0.15f, std::min (1.0f, 0.85f + 0.02f * (noteLevel[i] - loudest)));
        note.confidence = dsp::clamp01 ((float) (prob / (sg.e - sg.s + 1)));
        notes.push_back (note);
    }
    return notes;
}

} // namespace hs

// Synthetic test audio with known ground truth, plus note-matching metrics.
// Header-only; shared by every test executable.
//
// These signals are deliberately imperfect (vibrato, pitch scoops, breath noise,
// level changes) but they are still synthetic: passing here is necessary, not
// sufficient, evidence of real-world accuracy.
#pragma once

#include "hs/Types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace hs_test
{

constexpr double kPi = 3.14159265358979323846;

inline double midiToHz (double midi) { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); }

struct RefNote
{
    double start = 0.0, end = 0.0;
    int pitch = 60;
    float velocity = 0.8f;
};

//==============================================================================
struct HumOptions
{
    double vibratoCents = 35.0;   // peak deviation
    double vibratoHz = 5.5;
    double scoopCents = 120.0;    // each note starts this flat and glides up
    double scoopMs = 60.0;
    double detuneCents = 0.0;     // whole performance sharp/flat
    std::vector<double> noteCents;  // optional extra error per note (same order as the notes), cents
    double noiseDb = -45.0;       // broadband noise floor (dBFS RMS)
    double breathDb = -32.0;      // noise that follows the voice envelope
    double attackMs = 25.0;
    double releaseMs = 60.0;
    uint32_t seed = 1;
};

/** A hummed / sung monophonic line: glottal-like harmonic source through two formants. */
inline std::vector<float> synthHum (const std::vector<RefNote>& notes, double sampleRate, double lengthSeconds,
                                    const HumOptions& o = {})
{
    const size_t n = (size_t) (lengthSeconds * sampleRate);
    std::vector<float> out (n, 0.0f);
    std::mt19937 rng (o.seed);
    std::normal_distribution<float> gauss (0.0f, 1.0f);

    for (size_t noteIndex = 0; noteIndex < notes.size(); ++noteIndex)
    {
        const auto& note = notes[noteIndex];
        const double noteError = noteIndex < o.noteCents.size() ? o.noteCents[noteIndex] : 0.0;
        const size_t s0 = (size_t) std::max (0.0, note.start * sampleRate);
        const size_t s1 = std::min (n, (size_t) (note.end * sampleRate));
        if (s1 <= s0)
            continue;

        const double f0 = midiToHz (note.pitch + (o.detuneCents + noteError) / 100.0);
        const double attack = o.attackMs * 0.001 * sampleRate;
        const double release = o.releaseMs * 0.001 * sampleRate;
        const double scoop = o.scoopMs * 0.001 * sampleRate;
        const int numHarmonics = std::max (1, std::min (24, (int) (0.45 * sampleRate / f0)));
        double phase = 0.0;
        const double vibratoPhase0 = (double) (rng() % 1000) / 1000.0 * 2.0 * kPi;

        for (size_t i = s0; i < s1; ++i)
        {
            const double t = (double) (i - s0);
            const double remaining = (double) (s1 - i);
            double env = std::min (1.0, t / std::max (1.0, attack));
            env = std::min (env, remaining / std::max (1.0, release));

            // Vibrato fades in after 150 ms, like a real voice.
            const double vibratoDepth = o.vibratoCents * std::min (1.0, std::max (0.0, (t / sampleRate - 0.15) / 0.2));
            double cents = vibratoDepth * std::sin (vibratoPhase0 + 2.0 * kPi * o.vibratoHz * t / sampleRate);
            if (t < scoop)
                cents -= o.scoopCents * (1.0 - t / scoop);

            const double f = f0 * std::pow (2.0, cents / 1200.0);
            phase += 2.0 * kPi * f / sampleRate;
            if (phase > 2.0 * kPi)
                phase -= 2.0 * kPi;

            double v = 0.0;
            for (int h = 1; h <= numHarmonics; ++h)
            {
                const double fh = f * h;
                // -12 dB/oct source tilt shaped by two "oo/mm" formants.
                double gain = 1.0 / (h * h * 0.35 + 0.65);
                gain *= 1.0 + 2.5 * std::exp (-0.5 * std::pow ((fh - 350.0) / 180.0, 2.0))
                            + 1.0 * std::exp (-0.5 * std::pow ((fh - 1100.0) / 300.0, 2.0));
                v += gain * std::sin (h * phase);
            }

            const double breath = std::pow (10.0, o.breathDb / 20.0) * gauss (rng);
            out[i] += (float) (env * note.velocity * (0.22 * v + breath));
        }
    }

    const float noise = (float) std::pow (10.0, o.noiseDb / 20.0);
    for (auto& s : out)
        s += noise * gauss (rng);

    return out;
}

//==============================================================================
/** Polyphonic plucked / piano-like tones: decaying, slightly inharmonic partials. */
inline std::vector<float> synthPiano (const std::vector<RefNote>& notes, double sampleRate, double lengthSeconds,
                                      double noiseDb = -60.0, uint32_t seed = 3)
{
    const size_t n = (size_t) (lengthSeconds * sampleRate);
    std::vector<float> out (n, 0.0f);

    for (const auto& note : notes)
    {
        const size_t s0 = (size_t) std::max (0.0, note.start * sampleRate);
        const size_t s1 = std::min (n, (size_t) ((note.end + 0.08) * sampleRate));
        const size_t noteOff = std::min (n, (size_t) (note.end * sampleRate));
        const double f0 = midiToHz (note.pitch);
        const int numPartials = std::max (1, std::min (12, (int) (0.45 * sampleRate / f0)));

        for (size_t i = s0; i < s1; ++i)
        {
            const double t = (double) (i - s0) / sampleRate;
            double env = std::min (1.0, t / 0.004);
            if (i > noteOff)
                env *= std::max (0.0, 1.0 - (double) (i - noteOff) / (0.08 * sampleRate));

            double v = 0.0;
            for (int h = 1; h <= numPartials; ++h)
            {
                const double fh = f0 * h * std::sqrt (1.0 + 0.0004 * h * h);
                const double decay = std::exp (-t * (1.2 + 0.9 * h));
                v += decay / h * std::sin (2.0 * kPi * fh * t);
            }
            out[i] += (float) (0.25 * env * note.velocity * v);
        }
    }

    std::mt19937 rng (seed);
    std::normal_distribution<float> gauss (0.0f, 1.0f);
    const float noise = (float) std::pow (10.0, noiseDb / 20.0);
    for (auto& s : out)
        s += noise * gauss (rng);

    return out;
}

//==============================================================================
enum class DrumKind { Kick, Snare, ClosedHat, OpenHat, Tom, Crash };

struct RefHit
{
    double time = 0.0;
    DrumKind kind = DrumKind::Kick;
    float velocity = 0.9f;
};

inline hs::DrumClass toDrumClass (DrumKind k)
{
    switch (k)
    {
        case DrumKind::Kick:      return hs::DrumClass::Kick;
        case DrumKind::Snare:     return hs::DrumClass::Snare;
        case DrumKind::ClosedHat: return hs::DrumClass::ClosedHat;
        case DrumKind::OpenHat:   return hs::DrumClass::OpenHat;
        case DrumKind::Tom:       return hs::DrumClass::Tom;
        case DrumKind::Crash:     return hs::DrumClass::Cymbal;
    }
    return hs::DrumClass::Perc;
}

/** Simple synthesised drum kit (808/909-like). */
inline std::vector<float> synthDrums (const std::vector<RefHit>& hits, double sampleRate, double lengthSeconds,
                                      double noiseDb = -60.0, uint32_t seed = 7)
{
    const size_t n = (size_t) (lengthSeconds * sampleRate);
    std::vector<float> out (n, 0.0f);
    std::mt19937 rng (seed);
    std::normal_distribution<float> gauss (0.0f, 1.0f);

    for (const auto& hit : hits)
    {
        const size_t s0 = (size_t) std::max (0.0, hit.time * sampleRate);
        double lengthSec = 0.3;
        switch (hit.kind)
        {
            case DrumKind::Kick:      lengthSec = 0.35; break;
            case DrumKind::Snare:     lengthSec = 0.25; break;
            case DrumKind::ClosedHat: lengthSec = 0.06; break;
            case DrumKind::OpenHat:   lengthSec = 0.45; break;
            case DrumKind::Tom:       lengthSec = 0.40; break;
            case DrumKind::Crash:     lengthSec = 1.40; break;
        }

        const size_t len = (size_t) (lengthSec * sampleRate);
        double phase = 0.0;
        float hp1 = 0.0f, hpPrev = 0.0f, hp2 = 0.0f, hpPrev2 = 0.0f;  // two cascaded one-pole high-passes

        for (size_t k = 0; k < len && s0 + k < n; ++k)
        {
            const double t = (double) k / sampleRate;
            const float white = gauss (rng);
            double v = 0.0;

            switch (hit.kind)
            {
                case DrumKind::Kick:
                {
                    const double f = 48.0 + 110.0 * std::exp (-t / 0.035);
                    phase += 2.0 * kPi * f / sampleRate;
                    v = std::sin (phase) * std::exp (-t / 0.11) + 0.25 * white * std::exp (-t / 0.004);
                    break;
                }
                case DrumKind::Snare:
                {
                    phase += 2.0 * kPi * (185.0 + 60.0 * std::exp (-t / 0.02)) / sampleRate;
                    v = 0.45 * std::sin (phase) * std::exp (-t / 0.06) + 0.6 * white * std::exp (-t / 0.075);
                    break;
                }
                case DrumKind::Tom:
                {
                    const double f = 110.0 + 50.0 * std::exp (-t / 0.05);
                    phase += 2.0 * kPi * f / sampleRate;
                    v = std::sin (phase) * std::exp (-t / 0.14) + 0.1 * white * std::exp (-t / 0.006);
                    break;
                }
                case DrumKind::ClosedHat:
                case DrumKind::OpenHat:
                case DrumKind::Crash:
                {
                    // High-passed noise (about 6 kHz corner, 12 dB/oct).
                    const float a = (float) std::exp (-2.0 * kPi * 6000.0 / sampleRate);
                    hp1 = a * (hp1 + white - hpPrev);  hpPrev = white;
                    hp2 = a * (hp2 + hp1 - hpPrev2);   hpPrev2 = hp1;
                    const double tau = hit.kind == DrumKind::ClosedHat ? 0.012 : (hit.kind == DrumKind::OpenHat ? 0.12 : 0.40);
                    v = 0.9 * hp2 * std::exp (-t / tau);
                    if (hit.kind == DrumKind::Crash)
                        v += 0.25 * white * std::exp (-t / 0.25);  // wider-band wash
                    break;
                }
            }

            const double attack = std::min (1.0, t / 0.0008);
            out[s0 + k] += (float) (0.7 * hit.velocity * attack * v);
        }
    }

    const float noise = (float) std::pow (10.0, noiseDb / 20.0);
    for (auto& s : out)
        s += noise * gauss (rng);

    for (auto& s : out)
        s = std::max (-1.0f, std::min (1.0f, s));

    return out;
}

//==============================================================================
struct MatchResult
{
    int truePositives = 0, falsePositives = 0, falseNegatives = 0;
    double meanOnsetErrorMs = 0.0;

    double precision() const { const int d = truePositives + falsePositives; return d > 0 ? (double) truePositives / d : 0.0; }
    double recall() const { const int d = truePositives + falseNegatives; return d > 0 ? (double) truePositives / d : 0.0; }
    double f1() const { const double p = precision(), r = recall(); return p + r > 0.0 ? 2.0 * p * r / (p + r) : 0.0; }
};

/** Onset + pitch matching in the style of mir_eval's note-level metric (offsets ignored):
    an estimated note matches a reference note when the pitches are equal (within
    pitchTolerance semitones) and the starts are within onsetToleranceSec. Each note matches once. */
inline MatchResult matchNotes (const std::vector<RefNote>& reference, const std::vector<hs::Note>& estimated,
                               double onsetToleranceSec = 0.05, int pitchTolerance = 0)
{
    MatchResult result;
    std::vector<bool> used (estimated.size(), false);
    double errorSum = 0.0;

    for (const auto& ref : reference)
    {
        int best = -1;
        double bestError = onsetToleranceSec;
        for (size_t j = 0; j < estimated.size(); ++j)
        {
            if (used[j] || std::abs (estimated[j].pitch - ref.pitch) > pitchTolerance)
                continue;
            const double error = std::abs (estimated[j].start - ref.start);
            if (error <= bestError) { bestError = error; best = (int) j; }
        }

        if (best >= 0)
        {
            used[(size_t) best] = true;
            ++result.truePositives;
            errorSum += bestError;
        }
        else
        {
            ++result.falseNegatives;
        }
    }

    for (bool u : used)
        if (! u)
            ++result.falsePositives;

    if (result.truePositives > 0)
        result.meanOnsetErrorMs = 1000.0 * errorSum / result.truePositives;
    return result;
}

/** Convenience: drum hits as reference notes using the General MIDI mapping. */
inline std::vector<RefNote> hitsToRefNotes (const std::vector<RefHit>& hits)
{
    std::vector<RefNote> notes;
    for (const auto& h : hits)
        notes.push_back ({ h.time, h.time + 0.1, hs::drumClassToMidi (toDrumClass (h.kind)), h.velocity });
    return notes;
}

} // namespace hs_test

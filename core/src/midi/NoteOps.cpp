#include "hs/NoteOps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace hs
{
namespace
{
    // 12-bit masks, bit i set = pitch class i semitones above the root belongs to the scale.
    constexpr std::array<uint16_t, (size_t) Scale::Count> kScaleMasks = {
        (uint16_t) 0b111111111111,  // Chromatic
        (uint16_t) 0b101010110101,  // Major            0 2 4 5 7 9 11
        (uint16_t) 0b010110101101,  // Minor            0 2 3 5 7 8 10
        (uint16_t) 0b001010010101,  // Major pentatonic 0 2 4 7 9
        (uint16_t) 0b010010101001,  // Minor pentatonic 0 3 5 7 10
        (uint16_t) 0b011010101101,  // Dorian           0 2 3 5 7 9 10
        (uint16_t) 0b011010110101,  // Mixolydian       0 2 4 5 7 9 10
        (uint16_t) 0b100110101101,  // Harmonic minor   0 2 3 5 7 8 11
        (uint16_t) 0b010011101001   // Blues            0 3 5 6 7 10
    };

    bool inScale (int pitch, int root, Scale scale)
    {
        const int pc = ((pitch - root) % 12 + 12) % 12;
        return (kScaleMasks[(size_t) scale] >> pc) & 1u;
    }

    /** How much a note says about the key: long, loud notes count most; very long ones are capped
        so a single drone cannot decide it alone. Muted and empty notes count nothing. */
    double keyWeight (const Note& n)
    {
        if (n.muted || ! (n.end > n.start))
            return 0.0;
        return std::min (n.end - n.start, 2.0) * (0.3 + std::clamp ((double) n.velocity, 0.0, 1.0));
    }
}

const char* scaleName (Scale s)
{
    switch (s)
    {
        case Scale::Chromatic:       return "Off";
        case Scale::Major:           return "Major";
        case Scale::Minor:           return "Minor";
        case Scale::MajorPentatonic: return "Major Pentatonic";
        case Scale::MinorPentatonic: return "Minor Pentatonic";
        case Scale::Dorian:          return "Dorian";
        case Scale::Mixolydian:      return "Mixolydian";
        case Scale::HarmonicMinor:   return "Harmonic Minor";
        case Scale::Blues:           return "Blues";
        case Scale::Count:           break;
    }
    return "Off";
}

double gridSeconds (const QuantizeOptions& o)
{
    const double bpm = o.bpm > 0.0 ? o.bpm : 120.0;
    const int division = o.division > 0 ? o.division : 16;
    double step = (60.0 / bpm) * 4.0 / division;  // a whole note is four beats
    if (o.triplet)
        step *= 2.0 / 3.0;
    return step;
}

void sortNotes (std::vector<Note>& notes)
{
    std::stable_sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b)
    {
        return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    });
}

void quantize (std::vector<Note>& notes, const QuantizeOptions& options)
{
    const double step = gridSeconds (options);
    if (step <= 0.0)
        return;

    const double strength = std::clamp ((double) options.strength, 0.0, 1.0);

    for (auto& n : notes)
    {
        const double length = n.end - n.start;
        const double snappedStart = std::round (n.start / step) * step;
        const double newStart = std::max (0.0, n.start + (snappedStart - n.start) * strength);

        if (options.quantizeEnds)
        {
            const double snappedLength = std::max (step, std::round (length / step) * step);
            const double newLength = length + (snappedLength - length) * strength;
            n.end = newStart + std::max (newLength, 1e-3);
        }
        else
        {
            n.end = newStart + length;
        }
        n.start = newStart;
    }

    sortNotes (notes);
    removeOverlaps (notes);
}

ScaleGuess detectScale (const std::vector<Note>& notes)
{
    // Krumhansl & Kessler (1982) probe-tone profiles.
    static constexpr double kMajor[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static constexpr double kMinor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

    double histogram[12] = {};
    int count = 0, classes = 0;
    for (const auto& n : notes)
    {
        const double weight = keyWeight (n);
        if (! (weight > 0.0))
            continue;
        histogram[((n.pitch % 12) + 12) % 12] += weight;
        ++count;
    }
    for (double h : histogram)
        classes += h > 0.0 ? 1 : 0;

    ScaleGuess guess;
    if (count < 4 || classes < 3)
        return guess;

    auto correlate = [&histogram] (const double* profile, int root)
    {
        double mx = 0.0, my = 0.0;
        for (int i = 0; i < 12; ++i) { mx += histogram[i]; my += profile[i]; }
        mx /= 12.0; my /= 12.0;
        double sxy = 0.0, sxx = 0.0, syy = 0.0;
        for (int i = 0; i < 12; ++i)
        {
            const double x = histogram[(i + root) % 12] - mx, y = profile[i] - my;
            sxy += x * y; sxx += x * x; syy += y * y;
        }
        return sxx > 0.0 && syy > 0.0 ? sxy / std::sqrt (sxx * syy) : 0.0;
    };

    double best = -2.0, second = -2.0;
    for (int root = 0; root < 12; ++root)
    {
        for (int m = 0; m < 2; ++m)
        {
            const double r = correlate (m == 0 ? kMajor : kMinor, root);
            if (r > best)
            {
                second = best;
                best = r;
                guess.root = root;
                guess.scale = m == 0 ? Scale::Major : Scale::Minor;
            }
            else if (r > second)
            {
                second = r;
            }
        }
    }

    // Confidence: correlation strength, scaled down when the runner-up (often the relative
    // major/minor) is nearly as good.
    const double margin = std::clamp ((best - second) / 0.15, 0.0, 1.0);
    guess.confidence = (float) std::clamp (best, 0.0, 1.0) * (float) (0.5 + 0.5 * margin);
    return guess;
}

void snapToScale (std::vector<Note>& notes, int rootPitchClass, Scale scale)
{
    if (scale == Scale::Chromatic || scale == Scale::Count)
        return;

    for (auto& n : notes)
    {
        if (inScale (n.pitch, rootPitchClass, scale))
            continue;

        for (int d = 1; d < 12; ++d)
        {
            if (n.pitch - d >= 0 && inScale (n.pitch - d, rootPitchClass, scale)) { n.pitch -= d; break; }
            if (n.pitch + d <= 127 && inScale (n.pitch + d, rootPitchClass, scale)) { n.pitch += d; break; }
        }
    }

    sortNotes (notes);
    removeOverlaps (notes);
}

int correctStrayNotes (std::vector<Note>& notes, const ScaleGuess& key, const StrayNoteOptions& options)
{
    if (key.scale == Scale::Chromatic || key.scale == Scale::Count || key.root < 0 || key.root > 11
        || ! (key.confidence >= options.minConfidence))
        return 0;

    // Share of each pitch class in the performance. An accidental the melody keeps coming back to
    // is part of the music (a raised leading tone, a blue note, a borrowed chord), not an error.
    double share[12] = {}, total = 0.0;
    for (const auto& n : notes)
    {
        const double w = keyWeight (n);
        if (w > 0.0)
        {
            share[((n.pitch % 12) + 12) % 12] += w;
            total += w;
        }
    }
    if (! (total > 0.0))
        return 0;
    for (double& s : share)
        s /= total;

    auto inKey = [&key] (int pitch)
    {
        if (inScale (pitch, key.root, key.scale))
            return true;
        const int degree = ((pitch - key.root) % 12 + 12) % 12;
        return key.scale == Scale::Minor && (degree == 9 || degree == 11);   // raised 6th and 7th
    };

    int moved = 0;
    for (auto& n : notes)
    {
        const int pc = ((n.pitch % 12) + 12) % 12;
        if (n.muted || inKey (n.pitch) || share[pc] >= options.keepShare || ! (n.end - n.start < options.maxSeconds))
            continue;

        // Nearest scale tone; when both neighbours are equally near, the one the melody uses more.
        int best = n.pitch;
        for (int d = 1; d < 12 && best == n.pitch; ++d)
        {
            const bool down = n.pitch - d >= 0 && inKey (n.pitch - d);
            const bool up = n.pitch + d <= 127 && inKey (n.pitch + d);
            if (down && up)
                best = share[((n.pitch + d) % 12 + 12) % 12] > share[((n.pitch - d) % 12 + 12) % 12] ? n.pitch + d : n.pitch - d;
            else if (down)
                best = n.pitch - d;
            else if (up)
                best = n.pitch + d;
        }
        if (best != n.pitch)
        {
            n.pitch = best;
            ++moved;
        }
    }

    if (moved > 0)
    {
        sortNotes (notes);
        removeOverlaps (notes);
    }
    return moved;
}

namespace
{
    /** Overall tuning of a take in semitones (-0.5..0.5): circular mean of the fractional pitch over
        steady voiced frames, as the voice engine computes it. */
    double trackTuning (const VoiceAnalysis& v)
    {
        double sx = 0.0, sy = 0.0;
        const size_t n = v.numFrames();
        for (size_t f = 1; f + 1 < n; ++f)
        {
            const float p = v.midiPitch[f];
            if (! (p > 0.0f) || ! (v.midiPitch[f - 1] > 0.0f) || ! (v.midiPitch[f + 1] > 0.0f)
                || ! (f < v.voicedProb.size() && v.voicedProb[f] >= 0.5f))
                continue;
            if (std::abs (v.midiPitch[f + 1] - v.midiPitch[f - 1]) > 0.3f)
                continue;
            const double phase = 2.0 * 3.14159265358979323846 * p;
            sx += std::cos (phase);
            sy += std::sin (phase);
        }
        return (sx != 0.0 || sy != 0.0) ? std::atan2 (sy, sx) / (2.0 * 3.14159265358979323846) : 0.0;
    }

    /** Where a note was sung relative to its pitch, in semitones (tuning removed, octave ignored):
        the median over its steady middle (the first and last fifth hold scoops and releases).
        Returns NaN when the note has too little pitched audio or was moved by more than a semitone
        (an edit), so the evidence no longer belongs to it. */
    double sungDeviation (const Note& n, const VoiceAnalysis& v, double tuning)
    {
        if (! (v.frameRate > 0.0) || ! (n.end > n.start))
            return std::nan ("");
        const double len = n.end - n.start;
        const auto first = (long long) std::ceil ((n.start + 0.2 * len) * v.frameRate);
        const auto last = (long long) std::floor ((n.end - 0.2 * len) * v.frameRate);
        std::vector<double> d;
        for (long long f = std::max (0LL, first); f <= last && f < (long long) v.numFrames(); ++f)
        {
            const float p = v.midiPitch[(size_t) f];
            if (! (p > 0.0f) || ! ((size_t) f < v.voicedProb.size() && v.voicedProb[(size_t) f] >= 0.5f))
                continue;
            double x = std::fmod ((double) p - tuning - (double) n.pitch, 12.0);
            if (x > 6.0) x -= 12.0;
            if (x < -6.0) x += 12.0;
            d.push_back (x);
        }
        if (d.size() < 3)
            return std::nan ("");
        std::nth_element (d.begin(), d.begin() + (std::ptrdiff_t) (d.size() / 2), d.end());
        const double median = d[d.size() / 2];
        return std::abs (median) <= 1.0 ? median : std::nan ("");
    }
}

int correctToKey (std::vector<Note>& notes, const ScaleGuess& key, const KeyCorrectionOptions& options,
                  const VoiceAnalysis* pitchTrack)
{
    if (key.scale == Scale::Chromatic || key.scale == Scale::Count || key.root < 0 || key.root > 11)
        return 0;

    if (options.strength == CorrectionStrength::Strong)
    {
        if (! (key.confidence >= options.strongMinConfidence))
            return 0;
        const double tuning = pitchTrack != nullptr ? trackTuning (*pitchTrack) : 0.0;
        int moved = 0;
        for (auto& n : notes)
        {
            if (n.muted || inScale (n.pitch, key.root, key.scale))
                continue;
            const bool down = n.pitch - 1 >= 0 && inScale (n.pitch - 1, key.root, key.scale);
            const bool up = n.pitch + 1 <= 127 && inScale (n.pitch + 1, key.root, key.scale);
            int target = n.pitch;
            if (down && up)
            {
                // Between two key notes: go the way it was clearly sung (more than 10 cents off,
                // beyond the tuning estimate's noise), else down (as manual Key/Scale).
                const double d = pitchTrack != nullptr ? sungDeviation (n, *pitchTrack, tuning) : std::nan ("");
                target = std::isfinite (d) && d > 0.1 ? n.pitch + 1 : n.pitch - 1;
            }
            else if (down)
                target = n.pitch - 1;
            else if (up)
                target = n.pitch + 1;
            else
            {
                std::vector<Note> one { n };
                snapToScale (one, key.root, key.scale);
                target = one.front().pitch;
            }
            if (target != n.pitch)
            {
                n.pitch = target;
                ++moved;
            }
        }
        if (moved > 0)
        {
            sortNotes (notes);
            removeOverlaps (notes);
        }
        return moved;
    }

    auto stray = options.stray;
    if (options.strength == CorrectionStrength::Smart)
        stray.minConfidence = options.smartMinConfidence;
    int moved = correctStrayNotes (notes, key, stray);
    if (options.strength != CorrectionStrength::Smart || pitchTrack == nullptr || pitchTrack->numFrames() == 0
        || ! (key.confidence >= options.smartMinConfidence))
        return moved;

    // Smart: off-key notes the singer leaned toward a key note (sung out of tune, not on purpose).
    const double tuning = trackTuning (*pitchTrack);
    int leaned = 0;
    for (auto& n : notes)
    {
        if (n.muted || inScale (n.pitch, key.root, key.scale))
            continue;
        if (key.scale == Scale::Minor)
        {
            const int degree = ((n.pitch - key.root) % 12 + 12) % 12;
            if (degree == 9 || degree == 11)
                continue;   // raised 6th and 7th belong to minor keys
        }
        const double d = sungDeviation (n, *pitchTrack, tuning);
        if (! std::isfinite (d))
            continue;
        if (d <= -options.leanSemitones && n.pitch - 1 >= 0 && inScale (n.pitch - 1, key.root, key.scale))
        {
            --n.pitch;
            ++leaned;
        }
        else if (d >= options.leanSemitones && n.pitch + 1 <= 127 && inScale (n.pitch + 1, key.root, key.scale))
        {
            ++n.pitch;
            ++leaned;
        }
    }
    if (leaned > 0)
    {
        sortNotes (notes);
        removeOverlaps (notes);
    }
    return moved + leaned;
}

void transpose (std::vector<Note>& notes, int semitones)
{
    for (auto& n : notes)
        n.pitch = std::clamp (n.pitch + semitones, 0, 127);
}

void mergeAdjacent (std::vector<Note>& notes, double maxGapSeconds)
{
    sortNotes (notes);
    std::vector<Note> merged;
    merged.reserve (notes.size());

    for (const auto& n : notes)
    {
        Note* previous = nullptr;
        for (auto it = merged.rbegin(); it != merged.rend(); ++it)
            if (it->pitch == n.pitch) { previous = &*it; break; }

        if (previous != nullptr && n.start - previous->end <= maxGapSeconds)
        {
            previous->end = std::max (previous->end, n.end);
            previous->velocity = std::max (previous->velocity, n.velocity);
            previous->confidence = std::max (previous->confidence, n.confidence);
        }
        else
        {
            merged.push_back (n);
        }
    }

    notes.swap (merged);
}

void removeOverlaps (std::vector<Note>& notes)
{
    sortNotes (notes);
    std::array<int, 128> lastIndex;
    lastIndex.fill (-1);
    std::vector<bool> drop (notes.size(), false);

    for (size_t i = 0; i < notes.size(); ++i)
    {
        auto& n = notes[i];
        const int pitch = std::clamp (n.pitch, 0, 127);
        const int prev = lastIndex[(size_t) pitch];

        if (prev >= 0)
        {
            auto& p = notes[(size_t) prev];
            if (p.end > n.start)
            {
                if (n.start - p.start < 1e-4)
                {
                    // Same start: keep the longer one.
                    if (n.end > p.end) { p.end = n.end; p.velocity = std::max (p.velocity, n.velocity); }
                    drop[i] = true;
                    continue;
                }
                p.end = n.start;
            }
        }
        lastIndex[(size_t) pitch] = (int) i;
    }

    size_t w = 0;
    for (size_t i = 0; i < notes.size(); ++i)
        if (! drop[i] && notes[i].end - notes[i].start > 1e-4)
            notes[w++] = notes[i];
    notes.resize (w);
}

void removeShort (std::vector<Note>& notes, double minSeconds)
{
    notes.erase (std::remove_if (notes.begin(), notes.end(),
                                 [minSeconds] (const Note& n) { return n.end - n.start < minSeconds; }),
                 notes.end());
}

double estimateTempoFromNotes (const std::vector<Note>& notes)
{
    if (notes.size() < 6)
        return 0.0;

    const double pi2 = 6.283185307179586;
    double bestBpm = 0.0, bestScore = 0.0;

    for (double bpm = 60.0; bpm <= 200.0; bpm += 0.25)
    {
        // How well do the starts line up with a grid of sixteenths, eighths and quarters?
        double score = 0.0;
        const double beat = 60.0 / bpm;
        const double weights[3] = { 0.5, 0.3, 0.2 };
        const double periods[3] = { beat / 4.0, beat / 2.0, beat };

        for (int k = 0; k < 3; ++k)
        {
            std::complex<double> sum (0.0, 0.0);
            double total = 0.0;
            for (const auto& n : notes)
            {
                const double w = 0.25 + n.velocity;
                sum += w * std::exp (std::complex<double> (0.0, pi2 * n.start / periods[k]));
                total += w;
            }
            score += weights[k] * std::abs (sum) / total;
        }

        // Eighths at 90 BPM and quarters at 180 BPM are the same onsets, so the grid fit alone
        // cannot choose between them. A log-normal preference centred on common tempi does;
        // genuinely fast material may therefore be reported at half time.
        const double prior = std::exp (-0.5 * std::pow (std::log2 (bpm / 115.0) / 0.6, 2.0));
        score *= prior;

        if (score > bestScore) { bestScore = score; bestBpm = bpm; }
    }

    return bestScore > 0.45 ? bestBpm : 0.0;
}

} // namespace hs

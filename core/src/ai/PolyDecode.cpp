// Posteriorgram -> notes. A port of basic_pitch.note_creation.output_to_notes_polyphonic
// (Apache-2.0) with inferred onsets and the backward/forward "melodia trick", followed by
// HumScribe's pitch range, monophonic and velocity handling.
//
// The Python transliteration in tools/python/make_reference.py is the reference; with the
// full pitch range and monophonic off the note set is identical (tests/ai/test_parity.cpp).
#include "hs/BasicPitch.h"

#include "BasicPitchInternal.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <queue>

namespace hs
{
namespace
{
    constexpr int P = bp::kNumPitches;

    struct RawNote
    {
        int startFrame = 0, endFrame = 0;  // end exclusive, as in Basic Pitch
        int pitchIndex = 0;                // 0..87
        double amplitude = 0.0;            // mean note activation over the note
    };

    double meanActivation (const std::vector<float>& frames, int start, int end, int p)
    {
        if (end <= start)
            return 0.0;
        double sum = 0.0;
        for (int t = start; t < end; ++t)
            sum += frames[(size_t) t * P + (size_t) p];
        return sum / (end - start);
    }

    /** max(onsets, scaled positive frame difference): get_infered_onsets with n_diff = 2. */
    std::vector<double> inferOnsets (const std::vector<float>& onsets, const std::vector<float>& frames, int numFrames)
    {
        const size_t cells = (size_t) numFrames * P;
        std::vector<double> diff (cells, 0.0);
        double maxDiff = 0.0;
        float maxOnset = 0.0f;

        for (size_t c = 0; c < cells; ++c)
            maxOnset = std::max (maxOnset, onsets[c]);

        for (int t = 2; t < numFrames; ++t)  // the first n_diff rows are zeroed by Basic Pitch
        {
            const float* now = frames.data() + (size_t) t * P;
            const float* prev1 = now - P;
            const float* prev2 = now - 2 * P;
            double* d = diff.data() + (size_t) t * P;
            for (int p = 0; p < P; ++p)
            {
                const double v = std::min ((double) now[p] - (double) prev1[p], (double) now[p] - (double) prev2[p]);
                d[p] = v > 0.0 ? v : 0.0;
                maxDiff = std::max (maxDiff, d[p]);
            }
        }

        std::vector<double> result (cells);
        if (maxDiff > 0.0)
        {
            for (size_t c = 0; c < cells; ++c)
                result[c] = std::max ((double) onsets[c], (double) maxOnset * diff[c] / maxDiff);
        }
        else
        {
            // Basic Pitch divides 0 by 0 here and ends up with no onsets at all; using the
            // predicted onsets as they are is the sensible reading of a flat note track.
            for (size_t c = 0; c < cells; ++c)
                result[c] = onsets[c];
        }
        return result;
    }

    std::vector<RawNote> outputToNotesPolyphonic (const std::vector<float>& frames, const std::vector<float>& onsetsIn,
                                                  int numFrames, double onsetThresh, double frameThresh, int minNoteLen)
    {
        constexpr int energyTol = bp::kEnergyTolerance;
        const int n = numFrames;
        const std::vector<double> onsets = inferOnsets (onsetsIn, frames, n);
        std::vector<float> remaining (frames);
        std::vector<RawNote> notes;

        auto clearAround = [&] (int t, int p)
        {
            float* row = remaining.data() + (size_t) t * P;
            row[p] = 0.0f;
            if (p < P - 1) row[p + 1] = 0.0f;
            if (p > 0)     row[p - 1] = 0.0f;
        };
        auto energy = [&] (int t, int p) { return (double) remaining[(size_t) t * P + (size_t) p]; };

        // Onset-driven notes, latest onset first (np.where order reversed: time desc, pitch desc).
        for (int t = n - 2; t >= 1; --t)
        {
            for (int p = P - 1; p >= 0; --p)
            {
                const double v = onsets[(size_t) t * P + (size_t) p];
                if (! (v > onsets[(size_t) (t - 1) * P + (size_t) p] && v > onsets[(size_t) (t + 1) * P + (size_t) p]))
                    continue;  // argrelmax: strict local maximum in time
                if (! (v >= onsetThresh))
                    continue;

                int i = t + 1;
                int k = 0;
                while (i < n - 1 && k < energyTol)
                {
                    if (energy (i, p) < frameThresh) ++k; else k = 0;
                    ++i;
                }
                i -= k;

                if (i - t <= minNoteLen)
                    continue;

                for (int f = t; f < i; ++f)
                    clearAround (f, p);

                notes.push_back ({ t, i, p, meanActivation (frames, t, i, p) });
            }
        }

        // Melodia trick: repeatedly take the strongest remaining cell and grow a note both
        // ways. A lazy max-heap replaces Basic Pitch's full argmax per note; cells only ever
        // drop to zero, so an entry is current iff its stored value still matches. Ties go
        // to the lowest row-major index, like np.argmax.
        struct Cell { float value; int index; };
        auto lower = [] (const Cell& a, const Cell& b) { return a.value < b.value || (a.value == b.value && a.index > b.index); };
        std::vector<Cell> heapStore;
        for (int c = 0; c < n * P; ++c)
            if ((double) remaining[(size_t) c] > frameThresh)
                heapStore.push_back ({ remaining[(size_t) c], c });
        std::priority_queue<Cell, std::vector<Cell>, decltype (lower)> heap (lower, std::move (heapStore));

        while (! heap.empty())
        {
            const Cell top = heap.top();
            heap.pop();
            if (remaining[(size_t) top.index] != top.value)
                continue;

            const int iMid = top.index / P;
            const int p = top.index % P;
            remaining[(size_t) top.index] = 0.0f;

            int i = iMid + 1;
            int k = 0;
            while (i < n - 1 && k < energyTol)
            {
                if (energy (i, p) < frameThresh) ++k; else k = 0;
                clearAround (i, p);
                ++i;
            }
            const int iEnd = i - 1 - k;

            i = iMid - 1;
            k = 0;
            while (i > 0 && k < energyTol)
            {
                if (energy (i, p) < frameThresh) ++k; else k = 0;
                clearAround (i, p);
                --i;
            }
            const int iStart = i + 1 + k;

            if (iEnd - iStart <= minNoteLen)
                continue;

            notes.push_back ({ iStart, iEnd, p, meanActivation (frames, iStart, iEnd, p) });
        }

        return notes;
    }

    /** Strongest note wins; weaker ones are cut back to their longest free stretch. */
    std::vector<RawNote> makeMonophonic (std::vector<RawNote> notes, const std::vector<float>& frames, int minNoteLen)
    {
        std::stable_sort (notes.begin(), notes.end(), [] (const RawNote& a, const RawNote& b) { return a.amplitude > b.amplitude; });

        std::vector<RawNote> accepted;  // kept sorted by start, non-overlapping
        for (const auto& note : notes)
        {
            int bestStart = 0, bestEnd = 0;
            int cursor = note.startFrame;
            for (const auto& a : accepted)
            {
                if (a.endFrame <= cursor)
                    continue;
                if (a.startFrame >= note.endFrame)
                    break;
                const int segEnd = std::min (a.startFrame, note.endFrame);
                if (segEnd - cursor > bestEnd - bestStart) { bestStart = cursor; bestEnd = segEnd; }
                cursor = std::max (cursor, a.endFrame);
            }
            if (note.endFrame - cursor > bestEnd - bestStart) { bestStart = cursor; bestEnd = note.endFrame; }

            const int length = bestEnd - bestStart;
            if (length <= 0 || length <= minNoteLen)
                continue;

            RawNote kept = note;
            kept.startFrame = bestStart;
            kept.endFrame = bestEnd;
            kept.amplitude = meanActivation (frames, bestStart, bestEnd, note.pitchIndex);
            const auto pos = std::lower_bound (accepted.begin(), accepted.end(), kept,
                                               [] (const RawNote& a, const RawNote& b) { return a.startFrame < b.startFrame; });
            accepted.insert (pos, kept);
        }
        return accepted;
    }
}

std::vector<Note> decodePoly (const PolyAnalysis& analysis, const InstrumentSettings& settings)
{
    try
    {
        const int numFrames = analysis.numFrames;
        const size_t cells = numFrames > 0 ? (size_t) numFrames * P : 0;
        if (numFrames < 3 || analysis.note.size() < cells || analysis.onset.size() < cells)
            return {};

        const int lowIndex = std::max (0, std::min (P - 1, settings.minPitch - bp::kLowestMidi));
        const int highIndex = std::max (0, std::min (P - 1, settings.maxPitch - bp::kLowestMidi));
        if (settings.minPitch > settings.maxPitch || settings.maxPitch < bp::kLowestMidi
            || settings.minPitch > bp::kLowestMidi + P - 1)
            return {};

        // Basic Pitch's constrain_frequency: pitches outside the range are zeroed before
        // decoding, so they can neither start notes nor absorb neighbouring energy.
        std::vector<float> frames (cells), onsets (cells);
        for (size_t c = 0; c < cells; ++c)
        {
            const int p = (int) (c % P);
            const bool inRange = p >= lowIndex && p <= highIndex;
            const float nv = analysis.note[c], ov = analysis.onset[c];
            frames[c] = inRange && std::isfinite (nv) ? nv : 0.0f;
            onsets[c] = inRange && std::isfinite (ov) ? ov : 0.0f;
        }

        const int minLen = bp::minNoteFrames (settings.minNoteMs);
        std::vector<RawNote> raw = outputToNotesPolyphonic (frames, onsets, numFrames, bp::onsetThreshold (settings.sensitivity),
                                                            bp::frameThreshold (settings.sensitivity), minLen);
        if (settings.monophonic)
            raw = makeMonophonic (std::move (raw), frames, minLen);

        std::vector<Note> notes;
        notes.reserve (raw.size());
        for (const auto& r : raw)
        {
            Note note;
            note.start = bp::frameToSeconds (r.startFrame);
            note.end = bp::frameToSeconds (r.endFrame);
            if (! (note.end > note.start))
                continue;
            note.pitch = r.pitchIndex + bp::kLowestMidi;

            // Mean activation of a real note is ~0.3..0.9; map it to velocity ~0.45..0.97
            // (MIDI ~58..123) so quiet detections stay audible.
            const double amp = std::max (0.0, std::min (1.0, r.amplitude));
            note.velocity = (float) std::min (1.0, 0.2 + 0.85 * amp);

            // Confidence: half sustained activation, half the clearest onset near the start.
            float onsetPeak = 0.0f;
            for (int t = std::max (0, r.startFrame - 2); t <= std::min (numFrames - 1, r.startFrame + 2); ++t)
                onsetPeak = std::max (onsetPeak, onsets[(size_t) t * P + (size_t) r.pitchIndex]);
            note.confidence = (float) std::max (0.0, std::min (1.0, 0.5 * amp + 0.5 * onsetPeak));
            notes.push_back (note);
        }

        std::sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b)
                   { return a.start < b.start || (a.start == b.start && a.pitch < b.pitch); });
        return notes;
    }
    catch (...)
    {
        return {};
    }
}

} // namespace hs

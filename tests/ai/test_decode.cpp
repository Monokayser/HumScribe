// decodePoly behaviour: sensitivity, minimum length, pitch range, monophonic, robustness.
#include "AiTestSupport.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace hs;
using namespace hs_ai_test;

namespace
{
    /** Posteriorgrams of the busy 30 s piece (computed once). */
    const PolyAnalysis& busyAnalysis()
    {
        static PolyAnalysis analysis = []
        {
            PolyAnalysis a;
            auto& model = sharedModel();
            if (model.isLoaded())
            {
                const auto audio = busyAudio (44100.0);
                std::string error;
                model.analyze ({ audio.data(), audio.size(), 44100.0 }, a, error);
            }
            return a;
        }();
        return analysis;
    }

    PolyAnalysis referencePosteriorgrams()
    {
        const auto file = reference::load();
        PolyAnalysis a;
        a.numFrames = file.numFrames;
        a.note = file.note;
        a.onset = file.onset;
        return a;
    }
}

HS_TEST (decode_sensitivity_mapping_is_monotonic_and_default_is_basic_pitch)
{
    HS_CHECK_NEAR (bp::onsetThreshold (0.5f), 0.5, 1e-12);
    HS_CHECK_NEAR (bp::frameThreshold (0.5f), 0.3, 1e-12);
    HS_CHECK_NEAR (bp::onsetThreshold (0.0f), 0.85, 1e-9);
    HS_CHECK_NEAR (bp::frameThreshold (0.0f), 0.55, 1e-9);
    HS_CHECK_NEAR (bp::onsetThreshold (1.0f), 0.15, 1e-9);
    HS_CHECK_NEAR (bp::frameThreshold (1.0f), 0.15, 1e-9);
    HS_CHECK (bp::minNoteFrames (127.7f) == 11);  // Basic Pitch's default minimum_note_length
    HS_CHECK (bp::minNoteFrames (110.0f) == 9);

    for (int i = 1; i <= 100; ++i)
    {
        const float a = (i - 1) / 100.0f, b = i / 100.0f;
        HS_CHECK (bp::onsetThreshold (b) < bp::onsetThreshold (a));
        HS_CHECK (bp::frameThreshold (b) < bp::frameThreshold (a));
    }
    // Out-of-range / NaN input is clamped, never propagated.
    HS_CHECK_NEAR (bp::onsetThreshold (-3.0f), 0.85, 1e-9);
    HS_CHECK_NEAR (bp::onsetThreshold (7.0f), 0.15, 1e-9);
    HS_CHECK_NEAR (bp::onsetThreshold (std::numeric_limits<float>::quiet_NaN()), 0.5, 1e-12);
}

HS_TEST (decode_note_count_grows_with_sensitivity)
{
    const PolyAnalysis* sources[2] = { &busyAnalysis(), nullptr };
    const PolyAnalysis ref = referencePosteriorgrams();
    sources[1] = &ref;
    HS_REQUIRE (sources[0]->numFrames > 0 && sources[1]->numFrames > 0);

    // Both thresholds fall strictly with sensitivity, but the note COUNT is not strictly
    // monotonic: a lower frame threshold can bridge a gap and merge two notes into one.
    // Measured dips are a single note; the check allows dips of at most 2 % of the running
    // maximum and requires a clear overall increase.
    for (const auto* analysis : sources)
    {
        std::string counts;
        size_t runningMax = 0, first = 0, last = 0;
        int dips = 0;
        bool dipTooLarge = false;
        for (int i = 0; i <= 20; ++i)
        {
            InstrumentSettings s;
            s.sensitivity = i / 20.0f;
            const size_t n = decodePoly (*analysis, s).size();
            counts += " " + std::to_string (n);
            if (n < runningMax)
            {
                ++dips;
                dipTooLarge = dipTooLarge || (double) (runningMax - n) > std::max (1.0, 0.02 * (double) runningMax);
            }
            runningMax = std::max (runningMax, n);
            if (i == 0) first = n;
            last = n;
        }
        std::printf ("    notes for sensitivity 0, 0.05 .. 1:%s  (%d dips)\n", counts.c_str(), dips);
        HS_CHECK (! dipTooLarge);
        HS_CHECK (last >= first * 2);
    }
}

HS_TEST (decode_min_note_length_is_respected)
{
    const auto& analysis = busyAnalysis();
    HS_REQUIRE (analysis.numFrames > 0);

    size_t previous = std::numeric_limits<size_t>::max();
    for (float ms : { 0.0f, 60.0f, 110.0f, 250.0f, 600.0f })
    {
        InstrumentSettings s;
        s.minNoteMs = ms;
        s.sensitivity = 0.7f;
        const auto notes = decodePoly (analysis, s);
        double shortest = 1e9;
        for (const auto& n : notes)
            shortest = std::min (shortest, n.length());
        std::printf ("    minNoteMs %5.0f: %3zu notes, shortest %.1f ms\n", ms, notes.size(), notes.empty() ? 0.0 : shortest * 1000.0);
        // Lengths are whole frames (11.6 ms) and Basic Pitch's time map can shave 10 ms at a window seam.
        if (! notes.empty())
            HS_CHECK (shortest >= ms / 1000.0 - 0.0225);
        HS_CHECK (notes.size() <= previous);
        previous = notes.size();
        for (const auto& n : notes)
            HS_CHECK (n.end > n.start);
    }
}

HS_TEST (decode_pitch_range_is_respected)
{
    const auto& analysis = busyAnalysis();
    HS_REQUIRE (analysis.numFrames > 0);

    InstrumentSettings full;
    const auto all = decodePoly (analysis, full);

    InstrumentSettings s;
    s.minPitch = 60;
    s.maxPitch = 76;
    const auto ranged = decodePoly (analysis, s);
    HS_CHECK (! ranged.empty());
    for (const auto& n : ranged)
        HS_CHECK (n.pitch >= 60 && n.pitch <= 76);

    // Every in-range note of the full decode survives (pitches outside cannot absorb energy any more).
    size_t inRangeFull = 0, found = 0;
    for (const auto& a : all)
    {
        if (a.pitch < 60 || a.pitch > 76)
            continue;
        ++inRangeFull;
        for (const auto& r : ranged)
            if (r.pitch == a.pitch && std::abs (r.start - a.start) < 0.03)
            {
                ++found;
                break;
            }
    }
    std::printf ("    full range %zu notes (%zu in 60..76), restricted %zu notes, %zu of the in-range ones kept\n",
                 all.size(), inRangeFull, ranged.size(), found);
    HS_CHECK (found >= inRangeFull * 9 / 10);

    s.minPitch = 80;
    s.maxPitch = 70;
    HS_CHECK (decodePoly (analysis, s).empty());
    s.minPitch = 0;
    s.maxPitch = 127;
    HS_CHECK (decodePoly (analysis, s).size() == all.size());
}

HS_TEST (decode_monophonic_gives_clean_single_line)
{
    const auto& analysis = busyAnalysis();
    HS_REQUIRE (analysis.numFrames > 0);

    InstrumentSettings s;
    s.monophonic = true;
    const auto mono = decodePoly (analysis, s);
    s.monophonic = false;
    const auto poly = decodePoly (analysis, s);
    std::printf ("    polyphonic %zu notes, monophonic %zu notes\n", poly.size(), mono.size());
    HS_CHECK (! mono.empty());
    HS_CHECK (mono.size() < poly.size());

    const double minLength = bp::minNoteFrames (s.minNoteMs) * bp::kFftHop / bp::kSampleRate;
    for (size_t i = 0; i < mono.size(); ++i)
    {
        HS_CHECK (mono[i].end > mono[i].start);
        HS_CHECK (mono[i].length() >= minLength - 0.011);
        if (i > 0)
            HS_CHECK (mono[i].start >= mono[i - 1].end - 1e-9);
    }

    // On a clean melody, monophonic mode must not lose notes.
    auto& model = sharedModel();
    std::vector<hs_test::RefNote> melody;
    for (int k = 0; k < 12; ++k)
        melody.push_back ({ 0.3 + k * 0.4, 0.3 + k * 0.4 + 0.35, 60 + (k * 5) % 12, 0.8f });
    s.monophonic = true;
    const auto audio = hs_test::synthPiano (melody, 44100.0, 5.6);
    const auto notes = transcribe (model, audio, 44100.0, s);
    const auto m = hs_test::matchNotes (melody, notes);
    std::printf ("    monophonic melody F1 %.3f (%zu notes)\n", m.f1(), notes.size());
    HS_CHECK (m.f1() >= 0.9);
}

HS_TEST (decode_velocity_and_confidence_in_range)
{
    const auto& analysis = busyAnalysis();
    HS_REQUIRE (analysis.numFrames > 0);
    for (float sens : { 0.0f, 0.5f, 1.0f })
    {
        InstrumentSettings s;
        s.sensitivity = sens;
        float vMin = 1.0f, vMax = 0.0f;
        for (const auto& n : decodePoly (analysis, s))
        {
            HS_CHECK (n.velocity > 0.0f && n.velocity <= 1.0f);
            HS_CHECK (n.confidence >= 0.0f && n.confidence <= 1.0f);
            HS_CHECK (n.pitch >= 21 && n.pitch <= 108);
            vMin = std::min (vMin, n.velocity);
            vMax = std::max (vMax, n.velocity);
        }
        std::printf ("    sensitivity %.1f: velocity %.2f .. %.2f\n", sens, vMin, vMax);
    }
}

HS_TEST (decode_hostile_analysis_is_safe)
{
    InstrumentSettings s;
    PolyAnalysis empty;
    HS_CHECK (decodePoly (empty, s).empty());

    PolyAnalysis inconsistent;
    inconsistent.numFrames = 100;
    inconsistent.note.assign (50 * 88, 0.5f);
    inconsistent.onset.assign (50 * 88, 0.5f);
    HS_CHECK (decodePoly (inconsistent, s).empty());

    PolyAnalysis flat;  // constant activation: no frame differences at all
    flat.numFrames = 200;
    flat.note.assign (200 * 88, 0.0f);
    flat.onset.assign (200 * 88, 0.0f);
    HS_CHECK (decodePoly (flat, s).empty());

    PolyAnalysis noisy = referencePosteriorgrams();
    HS_REQUIRE (noisy.numFrames > 0);
    for (size_t i = 0; i < noisy.note.size(); i += 7)
        noisy.note[i] = std::numeric_limits<float>::quiet_NaN();
    for (size_t i = 3; i < noisy.onset.size(); i += 11)
        noisy.onset[i] = std::numeric_limits<float>::infinity();
    for (const auto& n : decodePoly (noisy, s))
    {
        HS_CHECK (std::isfinite (n.start) && std::isfinite (n.end) && n.end > n.start);
        HS_CHECK (std::isfinite (n.velocity) && std::isfinite (n.confidence));
    }

    s.minNoteMs = std::numeric_limits<float>::quiet_NaN();
    s.sensitivity = std::numeric_limits<float>::infinity();
    (void) decodePoly (referencePosteriorgrams(), s);
}

HS_TEST (decode_busy_piece_accuracy)
{
    const auto& analysis = busyAnalysis();
    HS_REQUIRE (analysis.numFrames > 0);
    const auto notes = decodePoly (analysis, {});
    const auto m = hs_test::matchNotes (busyReference(), notes);
    std::printf ("    busy 30 s piece: ref %zu est %zu  P %.3f R %.3f F1 %.3f\n", busyReference().size(), notes.size(),
                 m.precision(), m.recall(), m.f1());
    HS_METRIC ("f1_busy_30s", m.f1());
}

HS_TEST (decode_speed_30s)
{
    const auto& analysis = busyAnalysis();
    HS_REQUIRE (analysis.numFrames > 0);

    for (float sens : { 0.5f, 1.0f })
    {
        InstrumentSettings s;
        s.sensitivity = sens;
        std::vector<double> times;
        size_t count = 0;
        for (int run = 0; run < 15; ++run)
        {
            const double t0 = nowMs();
            count = decodePoly (analysis, s).size();
            times.push_back (nowMs() - t0);
        }
        std::sort (times.begin(), times.end());
        std::printf ("    sensitivity %.1f: %zu notes, median %.2f ms, max %.2f ms (%d frames)\n", sens, count,
                     times[times.size() / 2], times.back(), analysis.numFrames);
        HS_METRIC (sens == 0.5f ? "decode_ms_30s_default" : "decode_ms_30s_sensitivity1", times[times.size() / 2]);
        // The fastest of 15 runs measures the decoder, not the machine: a median can be pushed over
        // the limit by other work on the CPU (a parallel build), which made this test flaky.
        HS_CHECK_MSG (times.front() < 10.0, "best of 15 decodes took " + std::to_string (times.front()) + " ms");
    }
}

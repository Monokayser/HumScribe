// Drum engine tests on the synthetic 808/909-like kit (TestSignals.h). Not real-world proof.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Drums.h"

#include <array>
#include <chrono>
#include <map>
#include <string>

using namespace hs_test;

namespace
{
    using K = DrumKind;

    /** Adds `kind` on every step (16ths) where pattern[step % size] == 'x' (or 'a' = accent). */
    void addSteps (std::vector<RefHit>& hits, K kind, const std::string& pattern, double bpm, int bars,
                   double start = 0.25, float velocity = 0.9f)
    {
        const double step = 60.0 / bpm / 4.0;
        const int steps = bars * 16;
        for (int i = 0; i < steps; ++i)
        {
            const char c = pattern[(size_t) i % pattern.size()];
            if (c == 'x' || c == 'a')
                hits.push_back ({ start + i * step, kind, c == 'a' ? 1.0f : velocity });
        }
    }

    double lengthOf (const std::vector<RefHit>& hits) { double t = 0; for (auto& h : hits) t = std::max (t, h.time); return t + 1.6; }

    int classIndex (int midi)
    {
        for (int c = 0; c < hs::kNumDrumClasses; ++c)
            if (hs::drumClassToMidi ((hs::DrumClass) c) == midi)
                return c;
        return (int) hs::DrumClass::Perc;
    }

    struct DrumRun
    {
        MatchResult match;
        std::vector<hs::Note> notes;
        hs::DrumAnalysis analysis;
    };

    // confusion[ref class][est class or kNumDrumClasses = missed]
    using Confusion = std::array<std::array<int, hs::kNumDrumClasses + 1>, hs::kNumDrumClasses>;

    void addConfusion (Confusion& conf, const std::vector<RefHit>& ref, const std::vector<hs::Note>& est)
    {
        for (const auto& r : ref)
        {
            const int rc = (int) toDrumClass (r.kind);
            int found = hs::kNumDrumClasses;
            for (const auto& e : est)
            {
                if (std::abs (e.start - r.time) > 0.03)
                    continue;
                const int ec = classIndex (e.pitch);
                if (ec == rc) { found = ec; break; }
                bool explainedByOtherRef = false;
                for (const auto& r2 : ref)
                    if (&r2 != &r && std::abs (r2.time - e.start) <= 0.03 && (int) toDrumClass (r2.kind) == ec)
                        explainedByOtherRef = true;
                if (! explainedByOtherRef)
                    found = ec;
            }
            ++conf[(size_t) rc][(size_t) found];
        }
    }

    void printConfusion (const Confusion& conf)
    {
        std::printf ("      ref \\ est   Kick Snar CHat OHat  Tom Cymb Perc  miss\n");
        for (int r = 0; r < hs::kNumDrumClasses; ++r)
        {
            int total = 0;
            for (int v : conf[(size_t) r]) total += v;
            if (total == 0) continue;
            std::printf ("      %-11s", hs::drumClassName ((hs::DrumClass) r));
            for (int e = 0; e <= hs::kNumDrumClasses; ++e)
                std::printf (" %4d", conf[(size_t) r][(size_t) e]);
            std::printf ("\n");
        }
    }

    DrumRun runDrums (const char* name, const std::vector<RefHit>& ref, double sr = 44100.0, Confusion* conf = nullptr,
                      const hs::DrumSettings& settings = {})
    {
        const auto audio = synthDrums (ref, sr, lengthOf (ref));
        DrumRun run;
        run.analysis = hs::analyzeDrums ({ audio.data(), audio.size(), sr });
        run.notes = hs::decodeDrums (run.analysis, settings);
        run.match = matchNotes (hitsToRefNotes (ref), run.notes, 0.03);
        std::printf ("    %-26s ref %3zu est %3zu  TP %3d FP %3d FN %3d  F1 %.3f  onset err %.1f ms\n", name, ref.size(),
                     run.notes.size(), run.match.truePositives, run.match.falsePositives, run.match.falseNegatives,
                     run.match.f1(), run.match.meanOnsetErrorMs);
        HS_METRIC ((std::string ("drums_f1_") + name).c_str(), run.match.f1());
        Confusion local {};
        addConfusion (local, ref, run.notes);
        if (run.match.f1() < 0.999)
            printConfusion (local);
        if (conf != nullptr)
            for (size_t r = 0; r < local.size(); ++r)
                for (size_t e = 0; e < local[r].size(); ++e)
                    (*conf)[r][e] += local[r][e];
        return run;
    }

    std::vector<RefHit> rockBeat (double bpm = 100.0, int bars = 4)
    {
        std::vector<RefHit> h;
        addSteps (h, K::Kick,      "x.......x.x.....", bpm, bars);
        addSteps (h, K::Snare,     "....x.......x...", bpm, bars);
        addSteps (h, K::ClosedHat, "x.x.x.x.x.x.x.x.", bpm, bars, 0.25, 0.6f);
        return h;
    }

    std::vector<RefHit> fourOnTheFloor (double bpm = 124.0, int bars = 4)
    {
        std::vector<RefHit> h;
        addSteps (h, K::Kick,      "x...x...x...x...", bpm, bars);
        addSteps (h, K::ClosedHat, "..x...x...x...x.", bpm, bars, 0.25, 0.7f);
        addSteps (h, K::Snare,     "....x.......x...", bpm, bars, 0.25, 0.8f);
        return h;
    }

    std::vector<RefHit> sixteenthHats (double bpm = 140.0, int bars = 4)
    {
        std::vector<RefHit> h;
        addSteps (h, K::Kick,      "x.....x...x.....", bpm, bars);
        addSteps (h, K::Snare,     "....x.......x...", bpm, bars);
        addSteps (h, K::ClosedHat, "axxxaxxxaxxxaxxx", bpm, bars, 0.25, 0.55f);
        return h;
    }

    std::vector<RefHit> openHatsAndCrash (double bpm = 110.0)
    {
        std::vector<RefHit> h;
        addSteps (h, K::Kick,      "x.......x.......", bpm, 4);
        addSteps (h, K::Snare,     "....x.......x...", bpm, 4);
        addSteps (h, K::OpenHat,   "..x...x...x...x.", bpm, 4, 0.25, 0.6f);
        // Crash on the first beat of bars 1 and 3.
        const double bar = 4 * 60.0 / bpm;
        h.push_back ({ 0.25, K::Crash, 0.9f });
        h.push_back ({ 0.25 + 2 * bar, K::Crash, 0.9f });
        return h;
    }

    std::vector<RefHit> tomFill (double bpm = 100.0)
    {
        std::vector<RefHit> h;
        addSteps (h, K::Kick,      "x.......x.......", bpm, 2);
        addSteps (h, K::Snare,     "....x.......x...", bpm, 2);
        addSteps (h, K::ClosedHat, "x.x.x.x.x.x.x.x.", bpm, 2, 0.25, 0.6f);
        const double step = 60.0 / bpm / 4.0;
        const double fillStart = 0.25 + 32 * step;
        for (int i = 0; i < 8; ++i)
            h.push_back ({ fillStart + i * step, K::Tom, 0.9f });
        h.push_back ({ fillStart + 8 * step, K::Crash, 0.9f });
        h.push_back ({ fillStart + 8 * step, K::Kick, 0.9f });
        return h;
    }
}

HS_TEST (drums_kick_snare_hat_patterns_f1)
{
    Confusion conf {};
    MatchResult total;
    double worst = 1.0;
    struct P { const char* name; std::vector<RefHit> hits; double sr; };
    const std::vector<P> patterns = {
        { "rock_100bpm", rockBeat(), 44100.0 },
        { "four_on_floor_124bpm", fourOnTheFloor(), 44100.0 },
        { "sixteenth_hats_140bpm", sixteenthHats(), 44100.0 },
        { "rock_100bpm_48k", rockBeat(), 48000.0 },
        { "four_on_floor_48k", fourOnTheFloor(), 48000.0 },
    };
    for (const auto& p : patterns)
    {
        const auto run = runDrums (p.name, p.hits, p.sr, &conf);
        total.truePositives += run.match.truePositives;
        total.falsePositives += run.match.falsePositives;
        total.falseNegatives += run.match.falseNegatives;
        worst = std::min (worst, run.match.f1());
    }
    std::printf ("    confusion over kick/snare/closed-hat patterns:\n");
    printConfusion (conf);
    HS_METRIC ("drums_f1_kick_snare_hat_total", total.f1());
    HS_CHECK (total.f1() >= 0.90);
    HS_CHECK (worst >= 0.85);
}

HS_TEST (drums_open_hat_tom_cymbal_confusion_reported)
{
    Confusion conf {};
    const auto a = runDrums ("open_hats_and_crash", openHatsAndCrash(), 44100.0, &conf);
    const auto b = runDrums ("tom_fill", tomFill(), 44100.0, &conf);
    std::printf ("    confusion over open-hat / tom / crash patterns:\n");
    printConfusion (conf);
    auto rate = [&] (hs::DrumClass c)
    {
        int total = 0;
        for (int v : conf[(size_t) c]) total += v;
        return total > 0 ? (double) conf[(size_t) c][(size_t) c] / total : 0.0;
    };
    HS_METRIC ("drums_open_hat_accuracy", rate (hs::DrumClass::OpenHat));
    HS_METRIC ("drums_tom_accuracy", rate (hs::DrumClass::Tom));
    HS_METRIC ("drums_cymbal_accuracy", rate (hs::DrumClass::Cymbal));
    // Reported, with a loose floor: these classes are the hardest for a heuristic classifier.
    HS_CHECK (a.match.f1() >= 0.75);
    HS_CHECK (b.match.f1() >= 0.75);
}

HS_TEST (drums_velocity_ramp_is_monotonic)
{
    std::vector<RefHit> ref;
    for (int i = 0; i < 10; ++i)
        ref.push_back ({ 0.25 + 0.4 * i, K::Snare, 0.1f + 0.09f * i });
    hs::DrumSettings all;
    all.sensitivity = 1.0f;
    const auto run = runDrums ("velocity_ramp_snare", ref, 44100.0, nullptr, all);
    // Only the snare notes are checked. This synthetic snare is full-band white noise up to
    // 22 kHz, which is spectrally the same as a real snare plus a closed hat (real snare wires
    // roll off above ~5 kHz), so at sensitivity 1.0 the engine may add a hat on top. Every
    // snare must still be found once, with rising velocity.
    std::vector<hs::Note> snares;
    for (const auto& n : run.notes)
        if (n.pitch == hs::drumClassToMidi (hs::DrumClass::Snare))
            snares.push_back (n);
    HS_REQUIRE (snares.size() == ref.size());
    std::printf ("      velocities:");
    for (const auto& n : snares)
        std::printf (" %.2f", n.velocity);
    std::printf ("\n");
    for (size_t i = 1; i < snares.size(); ++i)
        HS_CHECK (snares[i].velocity > snares[i - 1].velocity);
    HS_CHECK (snares.back().velocity - snares.front().velocity > 0.4f);
}

HS_TEST (drums_sensitivity_monotonic_and_scores_valid)
{
    std::vector<RefHit> ref = rockBeat();
    for (size_t i = 0; i < ref.size(); i += 3)
        ref[i].velocity *= 0.15f;  // ghost notes
    const auto audio = synthDrums (ref, 44100.0, lengthOf (ref));
    const auto a = hs::analyzeDrums ({ audio.data(), audio.size(), 44100.0 });
    size_t previous = 0;
    for (float s : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
    {
        hs::DrumSettings ds;
        ds.sensitivity = s;
        const auto notes = hs::decodeDrums (a, ds);
        std::printf ("    sensitivity %.2f -> %zu hits\n", s, notes.size());
        HS_CHECK (notes.size() >= previous);
        previous = notes.size();
    }
    for (const auto& h : a.hits)
    {
        float sum = 0.0f;
        for (float v : h.scores) sum += v;
        HS_CHECK_NEAR (sum, 1.0, 1e-3);
        HS_CHECK (h.confidence >= 0.0f && h.confidence <= 1.0f);
        HS_CHECK (h.strength >= 0.0f && h.strength <= 1.0f);
    }
    for (size_t i = 1; i < a.hits.size(); ++i)
        HS_CHECK (a.hits[i].time >= a.hits[i - 1].time);
}

HS_TEST (drums_no_hits_on_silence_or_steady_noise)
{
    std::vector<float> silence (44100 * 3, 0.0f);
    HS_CHECK (hs::analyzeDrums ({ silence.data(), silence.size(), 44100.0 }).hits.empty());
    const auto noise = synthDrums ({}, 44100.0, 3.0, -40.0);
    const auto a = hs::analyzeDrums ({ noise.data(), noise.size(), 44100.0 });
    hs::DrumSettings all;
    all.sensitivity = 1.0f;
    std::printf ("    steady noise: %zu analysed hits, %zu notes at max sensitivity\n", a.hits.size(), hs::decodeDrums (a, all).size());
    HS_CHECK (hs::decodeDrums (a, {}).empty());
}

HS_TEST (drums_speed_30s)
{
    std::vector<RefHit> ref = rockBeat (120.0, 15);
    const auto audio = synthDrums (ref, 44100.0, 30.0);
    const auto t0 = std::chrono::steady_clock::now();
    const auto a = hs::analyzeDrums ({ audio.data(), audio.size(), 44100.0 });
    const auto t1 = std::chrono::steady_clock::now();
    std::vector<hs::Note> notes;
    for (int r = 0; r < 20; ++r)
        notes = hs::decodeDrums (a, {});
    const auto t2 = std::chrono::steady_clock::now();
    HS_METRIC ("analyzeDrums_x_realtime_30s", 30.0 / std::chrono::duration<double> (t1 - t0).count());
    const double decodeMs = std::chrono::duration<double, std::milli> (t2 - t1).count() / 20.0;
    HS_METRIC ("decodeDrums_ms_30s", decodeMs);
    HS_METRIC ("drums_f1_30s_clip", matchNotes (hitsToRefNotes (ref), notes, 0.03).f1());
    HS_CHECK (decodeMs < 5.0);
}

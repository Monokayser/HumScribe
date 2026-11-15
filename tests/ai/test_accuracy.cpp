// Note-level accuracy on synthetic piano-like audio (TestSignals.h synthPiano).
// Synthetic audio is necessary, not sufficient, evidence: real recordings have room sound,
// pedalling, real piano inharmonicity and mixing that these signals lack.
#include "AiTestSupport.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

using namespace hs;
using namespace hs_ai_test;
using hs_test::RefNote;

namespace
{
    /** Consecutive notes: (pitch, duration) pairs separated by `gap` seconds. */
    std::vector<RefNote> line (double start, std::initializer_list<std::pair<int, double>> notes, double gap = 0.03, float velocity = 0.8f)
    {
        std::vector<RefNote> out;
        double t = start;
        for (const auto& n : notes)
        {
            out.push_back ({ t, t + n.second, n.first, velocity });
            t += n.second + gap;
        }
        return out;
    }

    void append (std::vector<RefNote>& a, const std::vector<RefNote>& b) { a.insert (a.end(), b.begin(), b.end()); }

    double endOf (const std::vector<RefNote>& notes)
    {
        double e = 0.0;
        for (const auto& n : notes)
            e = std::max (e, n.end);
        return e + 0.6;
    }

    std::vector<RefNote> melody()
    {
        return line (0.3, { { 60, 0.30 }, { 62, 0.30 }, { 64, 0.45 }, { 65, 0.30 }, { 67, 0.60 }, { 67, 0.30 }, { 69, 0.30 },
                            { 67, 0.45 }, { 65, 0.30 }, { 64, 0.30 }, { 62, 0.60 }, { 60, 0.30 }, { 64, 0.30 }, { 67, 0.45 },
                            { 72, 0.30 }, { 71, 0.30 }, { 72, 0.80 } });
    }

    std::vector<RefNote> counterpoint()
    {
        auto notes = line (0.3, { { 48, 0.8 }, { 52, 0.8 }, { 55, 0.8 }, { 53, 0.8 }, { 52, 0.8 }, { 50, 0.8 }, { 48, 1.2 } }, 0.05, 0.75f);
        append (notes, line (0.3, { { 72, 0.4 }, { 74, 0.4 }, { 76, 0.4 }, { 77, 0.4 }, { 79, 0.4 }, { 77, 0.4 }, { 76, 0.4 },
                                    { 74, 0.4 }, { 72, 0.4 }, { 71, 0.4 }, { 72, 0.4 }, { 74, 0.4 }, { 76, 0.4 }, { 74, 0.4 } }, 0.025, 0.8f));
        return notes;
    }

    std::vector<RefNote> triads()
    {
        const int chords[8][3] = { { 60, 64, 67 }, { 60, 65, 69 }, { 59, 62, 67 }, { 60, 64, 67 },
                                   { 57, 60, 64 }, { 53, 57, 60 }, { 55, 59, 62 }, { 64, 67, 72 } };
        std::vector<RefNote> notes;
        for (int c = 0; c < 8; ++c)
            for (int v = 0; v < 3; ++v)
                notes.push_back ({ 0.3 + c * 1.0, 0.3 + c * 1.0 + 0.9, chords[c][v], 0.75f });
        return notes;
    }

    std::vector<RefNote> arpeggio()
    {
        const int pattern[4][4] = { { 48, 55, 60, 64 }, { 45, 52, 57, 60 }, { 41, 48, 53, 57 }, { 43, 50, 55, 59 } };
        std::vector<RefNote> notes;
        double t = 0.3;
        for (int bar = 0; bar < 4; ++bar)
            for (int rep = 0; rep < 2; ++rep)
                for (int k = 0; k < 4; ++k)
                {
                    notes.push_back ({ t, t + 0.25, pattern[bar][k], 0.8f });  // 16ths at 120 bpm, each rings for an 8th
                    t += 0.125;
                }
        return notes;
    }

    std::vector<RefNote> lowRegister()
    {
        return line (0.3, { { 28, 0.6 }, { 31, 0.6 }, { 33, 0.6 }, { 36, 0.6 }, { 38, 0.6 }, { 40, 0.6 }, { 43, 0.6 }, { 45, 0.6 } }, 0.05, 0.9f);
    }

    std::vector<RefNote> highRegister()
    {
        return line (0.3, { { 84, 0.4 }, { 86, 0.4 }, { 88, 0.4 }, { 89, 0.4 }, { 91, 0.4 }, { 93, 0.4 }, { 96, 0.4 }, { 98, 0.4 } }, 0.05, 0.8f);
    }

    void reportMisses (const std::vector<RefNote>& reference, const std::vector<Note>& estimated)
    {
        std::vector<bool> used (estimated.size(), false);
        std::string missed, extra;
        for (const auto& r : reference)
        {
            int best = -1;
            double bestError = 0.05;
            for (size_t j = 0; j < estimated.size(); ++j)
                if (! used[j] && estimated[j].pitch == r.pitch && std::abs (estimated[j].start - r.start) <= bestError)
                {
                    bestError = std::abs (estimated[j].start - r.start);
                    best = (int) j;
                }
            if (best >= 0) used[(size_t) best] = true;
            else missed += " " + std::to_string (r.pitch) + "@" + std::to_string (r.start).substr (0, 5);
        }
        for (size_t j = 0; j < estimated.size(); ++j)
            if (! used[j])
            {
                char buffer[96];
                std::snprintf (buffer, sizeof (buffer), " %d@%.3f-%.3f(c%.2f)", estimated[j].pitch, estimated[j].start,
                               estimated[j].end, estimated[j].confidence);
                extra += buffer;
            }
        if (! missed.empty()) std::printf ("    missed:%s\n", missed.c_str());
        if (! extra.empty())  std::printf ("    extra: %s\n", extra.c_str());
    }

    hs_test::MatchResult evaluate (const char* name, const std::vector<RefNote>& reference, double sampleRate = 44100.0,
                                   const InstrumentSettings& settings = {})
    {
        auto& model = sharedModel();
        const auto audio = hs_test::synthPiano (reference, sampleRate, endOf (reference));
        const auto notes = transcribe (model, audio, sampleRate, settings);
        const auto m = hs_test::matchNotes (reference, notes, 0.05, 0);
        std::printf ("    %-14s ref %2zu est %2zu  TP %2d FP %2d FN %2d  P %.3f R %.3f F1 %.3f  onset err %.1f ms\n", name,
                     reference.size(), notes.size(), m.truePositives, m.falsePositives, m.falseNegatives, m.precision(),
                     m.recall(), m.f1(), m.meanOnsetErrorMs);
        reportMisses (reference, notes);
        HS_METRIC ((std::string ("f1_") + name).c_str(), m.f1());
        return m;
    }
}

HS_TEST (accuracy_monophonic_melody)
{
    HS_REQUIRE (sharedModel().isLoaded());
    HS_CHECK (evaluate ("melody", melody()).f1() >= 0.90);
}

HS_TEST (accuracy_two_voice_counterpoint)
{
    HS_REQUIRE (sharedModel().isLoaded());
    HS_CHECK (evaluate ("counterpoint", counterpoint()).f1() >= 0.75);
}

HS_TEST (accuracy_block_triads)
{
    HS_REQUIRE (sharedModel().isLoaded());
    HS_CHECK (evaluate ("triads", triads()).f1() >= 0.75);
}

// Known weakness, not a target: at the default sensitivity every later arpeggio tone that
// shares harmonics with an earlier one (55/60/64 contain the 2nd-4th partials of 48) makes
// Basic Pitch keep the earlier pitch alive and re-trigger it at each new attack, so precision
// collapses while recall stays perfect. The Python reference decoder behaves identically
// (decoder parity is exact). Lowering the sensitivity removes most of it; both facts are
// checked so a regression in either shows.
HS_TEST (accuracy_fast_arpeggio)
{
    HS_REQUIRE (sharedModel().isLoaded());
    const auto atDefault = evaluate ("arpeggio", arpeggio());
    HS_CHECK (atDefault.recall() >= 0.95);

    InstrumentSettings stricter;
    stricter.sensitivity = 0.25f;
    HS_CHECK (evaluate ("arpeggio_s025", arpeggio(), 44100.0, stricter).f1() >= 0.85);
}

// Known weakness: in the lowest octaves Basic Pitch adds the upper octave (sometimes the
// twelfth) of the played note as a second, weaker note (octave ghosts).
HS_TEST (accuracy_low_register)
{
    HS_REQUIRE (sharedModel().isLoaded());
    const auto atDefault = evaluate ("low_register", lowRegister());
    HS_CHECK (atDefault.recall() >= 0.95);

    InstrumentSettings stricter;
    stricter.sensitivity = 0.25f;
    HS_CHECK (evaluate ("low_register_s025", lowRegister(), 44100.0, stricter).f1() >= 0.85);
}

HS_TEST (accuracy_high_register)
{
    HS_REQUIRE (sharedModel().isLoaded());
    HS_CHECK (evaluate ("high_register", highRegister()).f1() >= 0.75);
}

HS_TEST (accuracy_consistent_across_sample_rates)
{
    auto& model = sharedModel();
    HS_REQUIRE (model.isLoaded());

    auto reference = melody();
    for (auto n : triads())
    {
        n.start += 9.0;
        n.end += 9.0;
        reference.push_back (n);
    }
    const double length = endOf (reference);

    const auto baseAudio = hs_test::synthPiano (reference, 44100.0, length);
    const auto base = transcribe (model, baseAudio, 44100.0);
    HS_REQUIRE (! base.empty());

    std::vector<RefNote> baseAsReference;
    for (const auto& n : base)
        baseAsReference.push_back ({ n.start, n.end, n.pitch, n.velocity });

    for (double rate : { 8000.0, 44100.0, 48000.0, 96000.0 })
    {
        const auto audio = hs_test::synthPiano (reference, rate, length);
        const auto notes = transcribe (model, audio, rate);
        const auto vsTruth = hs_test::matchNotes (reference, notes, 0.05, 0);
        const auto vs441 = hs_test::matchNotes (baseAsReference, notes, 0.03, 0);
        std::printf ("    %6.0f Hz: %zu notes, F1 vs truth %.3f, F1 vs 44.1 kHz result (30 ms) %.3f\n", rate, notes.size(),
                     vsTruth.f1(), vs441.f1());
        const std::string name = "f1_vs_44k_at_" + std::to_string ((int) rate);
        HS_METRIC (name.c_str(), vs441.f1());
        HS_CHECK (vs441.f1() >= 0.9);
        HS_CHECK (vsTruth.f1() >= 0.85);
    }
}

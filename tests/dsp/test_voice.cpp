// Accuracy tests for the voice / humming engine on synthetic hums (see TestSignals.h).
// Synthetic audio is necessary, not sufficient, evidence of real-world accuracy.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Voice.h"

#include <chrono>
#include <string>

using namespace hs_test;

namespace
{
    /** Builds a melody from (pitch, beats) pairs with a gap (seconds) between notes. */
    std::vector<RefNote> melody (const std::vector<std::pair<int, double>>& pb, double secondsPerBeat,
                                 double gap, double start = 0.3)
    {
        std::vector<RefNote> notes;
        double t = start;
        for (const auto& [pitch, beats] : pb)
        {
            const double dur = beats * secondsPerBeat;
            notes.push_back ({ t, t + dur - gap, pitch, 0.8f });
            t += dur;
        }
        return notes;
    }

    double endOf (const std::vector<RefNote>& notes) { return notes.back().end + 0.4; }

    int countOctaveErrors (const std::vector<RefNote>& ref, const std::vector<hs::Note>& est)
    {
        int errors = 0;
        for (const auto& r : ref)
        {
            bool exact = false, octave = false;
            for (const auto& e : est)
            {
                if (std::abs (e.start - r.start) > 0.05)
                    continue;
                exact = exact || e.pitch == r.pitch;
                octave = octave || std::abs (e.pitch - r.pitch) == 12 || std::abs (e.pitch - r.pitch) == 24;
            }
            if (octave && ! exact)
                ++errors;
        }
        return errors;
    }

    struct VoiceRun
    {
        MatchResult match;
        int octaveErrors = 0;
        std::vector<hs::Note> notes;
    };

    VoiceRun runVoice (const char* name, const std::vector<RefNote>& ref, double sr = 44100.0,
                       const HumOptions& opts = {}, const hs::VoiceSettings& settings = {})
    {
        const auto audio = synthHum (ref, sr, endOf (ref), opts);
        const auto analysis = hs::analyzeVoice ({ audio.data(), audio.size(), sr });
        VoiceRun run;
        run.notes = hs::decodeVoice (analysis, settings);
        run.match = matchNotes (ref, run.notes);
        run.octaveErrors = countOctaveErrors (ref, run.notes);
        std::printf ("    %-28s ref %2zu est %2zu  TP %2d FP %2d FN %2d  F1 %.3f  onset err %.1f ms  octave err %d\n",
                     name, ref.size(), run.notes.size(), run.match.truePositives, run.match.falsePositives,
                     run.match.falseNegatives, run.match.f1(), run.match.meanOnsetErrorMs, run.octaveErrors);
        if (run.match.f1() < 0.999)
        {
            std::printf ("      est:");
            for (const auto& n : run.notes)
                std::printf (" %d@%.3f-%.3f", n.pitch, n.start, n.end);
            std::printf ("\n      ref:");
            for (const auto& n : ref)
                std::printf (" %d@%.3f", n.pitch, n.start);
            std::printf ("\n");
        }
        HS_METRIC ((std::string ("voice_f1_") + name).c_str(), run.match.f1());
        return run;
    }

    // Default melody set ------------------------------------------------------
    std::vector<RefNote> stepwise()  { return melody ({ {60,1},{62,1},{64,1},{65,1},{67,1},{65,1},{64,1},{62,1},{60,2} }, 0.4, 0.06); }
    std::vector<RefNote> leaps()     { return melody ({ {60,1},{67,1},{72,1},{64,1},{57,1},{69,1},{60,1},{72,2},{60,2} }, 0.45, 0.06); }
    std::vector<RefNote> repeated()  { return melody ({ {62,1},{62,1},{62,1},{64,1},{64,1},{62,1},{62,0.5},{62,0.5},{60,2} }, 0.4, 0.05); }
    std::vector<RefNote> legato()    { return melody ({ {64,1},{65,1},{67,1},{69,1},{67,1},{65,1},{64,1},{62,1},{60,2} }, 0.4, 0.0); }
    std::vector<RefNote> sixteenths(){ return melody ({ {60,1},{62,1},{64,1},{65,1},{67,1},{65,1},{64,1},{62,1},{60,1},{64,1},{67,1},{72,1},{67,1},{64,1},{60,2} }, 0.125, 0.0); }
    std::vector<RefNote> lowRange()  { return melody ({ {45,1},{47,1},{48,1},{50,1},{52,1},{53,1},{55,1},{57,1},{52,1},{48,1},{45,2} }, 0.4, 0.06); }
    std::vector<RefNote> highRange() { return melody ({ {72,1},{74,1},{76,1},{77,1},{79,1},{81,1},{83,1},{84,1},{79,1},{76,1},{72,2} }, 0.4, 0.06); }

    std::vector<std::pair<const char*, std::vector<RefNote>>> defaultSet()
    {
        return { { "stepwise", stepwise() }, { "leaps", leaps() }, { "repeated", repeated() }, { "legato", legato() },
                 { "sixteenths_120bpm", sixteenths() }, { "low_range", lowRange() }, { "high_range", highRange() } };
    }

    MatchResult accumulate (MatchResult total, const MatchResult& m)
    {
        total.truePositives += m.truePositives;
        total.falsePositives += m.falsePositives;
        total.falseNegatives += m.falseNegatives;
        return total;
    }
}

HS_TEST (voice_default_melodies_f1_and_no_octave_errors)
{
    MatchResult total;
    int octave = 0;
    double worst = 1.0;
    for (const auto& [name, ref] : defaultSet())
    {
        const auto run = runVoice (name, ref);
        total = accumulate (total, run.match);
        octave += run.octaveErrors;
        worst = std::min (worst, run.match.f1());
    }
    HS_METRIC ("voice_default_set_f1", total.f1());
    HS_METRIC ("voice_default_set_worst_f1", worst);
    HS_METRIC ("voice_default_set_octave_errors", octave);
    HS_CHECK (total.f1() >= 0.90);
    HS_CHECK (worst >= 0.80);
    HS_CHECK (octave == 0);
}

HS_TEST (voice_stress_variants)
{
    struct Variant { const char* name; HumOptions opts; double sr; };
    std::vector<Variant> variants;
    { HumOptions o; o.vibratoCents = 60.0; variants.push_back ({ "vibrato60", o, 44100.0 }); }
    { HumOptions o; o.detuneCents = 40.0; variants.push_back ({ "detune+40", o, 44100.0 }); }
    { HumOptions o; o.detuneCents = -40.0; variants.push_back ({ "detune-40", o, 44100.0 }); }
    { HumOptions o; o.noiseDb = -30.0; variants.push_back ({ "noise-30dB", o, 44100.0 }); }
    { HumOptions o; o.scoopCents = 200.0; variants.push_back ({ "scoop200", o, 44100.0 }); }
    variants.push_back ({ "sr16k", HumOptions(), 16000.0 });
    variants.push_back ({ "sr48k", HumOptions(), 48000.0 });
    variants.push_back ({ "sr96k", HumOptions(), 96000.0 });

    const std::vector<std::pair<const char*, std::vector<RefNote>>> melodies = {
        { "stepwise", stepwise() }, { "leaps", leaps() }, { "repeated", repeated() }, { "legato", legato() } };

    for (const auto& v : variants)
    {
        MatchResult total;
        for (const auto& [mname, ref] : melodies)
        {
            const std::string label = std::string (v.name) + "_" + mname;
            total = accumulate (total, runVoice (label.c_str(), ref, v.sr, v.opts).match);
        }
        HS_METRIC ((std::string ("voice_stress_f1_") + v.name).c_str(), total.f1());
        HS_CHECK_MSG (total.f1() >= 0.80, v.name);
    }
}

HS_TEST (voice_vibrato_does_not_split_a_held_note)
{
    HumOptions o;
    o.vibratoCents = 50.0;
    const std::vector<RefNote> ref = { { 0.3, 2.8, 64, 0.8f } };
    const auto run = runVoice ("held_note_vibrato50", ref, 44100.0, o);
    HS_CHECK (run.notes.size() == 1);
    HS_CHECK (run.match.truePositives == 1);
}

HS_TEST (voice_silence_and_noise_give_no_notes)
{
    const double sr = 44100.0;
    std::vector<float> silence ((size_t) (3.0 * sr), 0.0f);
    auto a = hs::analyzeVoice ({ silence.data(), silence.size(), sr });
    HS_CHECK (hs::decodeVoice (a, {}).empty());

    hs::VoiceSettings sensitive;
    sensitive.sensitivity = 1.0f;
    for (double noiseDb : { -60.0, -30.0, -12.0 })
    {
        HumOptions o;
        o.noiseDb = noiseDb;
        const auto noise = synthHum ({}, sr, 4.0, o);
        a = hs::analyzeVoice ({ noise.data(), noise.size(), sr });
        const auto notes = hs::decodeVoice (a, {});
        const auto notesSensitive = hs::decodeVoice (a, sensitive);
        std::printf ("    white noise %.0f dB: %zu notes (default), %zu (max sensitivity)\n", noiseDb, notes.size(), notesSensitive.size());
        HS_CHECK (notes.empty());
        HS_CHECK (notesSensitive.empty());
    }

    // Breath-only: noise bursts with a voice-like envelope but no pitch.
    std::mt19937 rng (5);
    std::normal_distribution<float> g (0.0f, 1.0f);
    std::vector<float> breath ((size_t) (4.0 * sr), 0.0f);
    for (int burst = 0; burst < 6; ++burst)
    {
        const size_t s0 = (size_t) ((0.3 + 0.6 * burst) * sr);
        for (size_t i = 0; i < (size_t) (0.35 * sr); ++i)
        {
            const double t = (double) i / (0.35 * sr);
            breath[s0 + i] = (float) (0.1 * std::sin (kPi * t) * g (rng));
        }
    }
    // A few clicks too.
    for (int c = 0; c < 5; ++c)
        breath[(size_t) ((0.5 + 0.7 * c) * sr)] = 0.9f;
    a = hs::analyzeVoice ({ breath.data(), breath.size(), sr });
    const auto breathNotes = hs::decodeVoice (a, {});
    std::printf ("    breath + clicks: %zu notes\n", breathNotes.size());
    HS_CHECK (breathNotes.empty());
}

HS_TEST (voice_sensitivity_is_monotonic)
{
    // Notes at falling levels: higher sensitivity must keep at least as many.
    std::vector<RefNote> ref;
    for (int i = 0; i < 8; ++i)
        ref.push_back ({ 0.3 + 0.5 * i, 0.7 + 0.5 * i, 60 + (i % 3) * 2, (float) std::pow (10.0, -i * 6.0 / 20.0) });
    const auto audio = synthHum (ref, 44100.0, endOf (ref));
    const auto a = hs::analyzeVoice ({ audio.data(), audio.size(), 44100.0 });
    size_t previous = 0;
    for (float s : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
    {
        hs::VoiceSettings vs;
        vs.sensitivity = s;
        const auto notes = hs::decodeVoice (a, vs);
        std::printf ("    sensitivity %.2f -> %zu notes\n", s, notes.size());
        HS_CHECK (notes.size() >= previous);
        previous = notes.size();
    }
    HS_CHECK (previous >= 6);
}

HS_TEST (voice_velocity_follows_level_and_confidence_is_sane)
{
    const std::vector<RefNote> ref = { { 0.3, 0.8, 60, 1.0f }, { 0.9, 1.4, 62, 0.5f }, { 1.5, 2.0, 64, 0.25f } };
    const auto run = runVoice ("velocity_levels", ref);
    HS_REQUIRE (run.notes.size() == 3);
    HS_CHECK (run.notes[0].velocity > run.notes[1].velocity);
    HS_CHECK (run.notes[1].velocity > run.notes[2].velocity);
    HS_CHECK (run.notes[2].velocity >= 0.3f);
    for (const auto& n : run.notes)
        HS_CHECK (n.confidence > 0.5f && n.confidence <= 1.0f);
}

HS_TEST (voice_split_repeated_and_merge_settings)
{
    const auto ref = repeated();
    const auto audio = synthHum (ref, 44100.0, endOf (ref));
    const auto a = hs::analyzeVoice ({ audio.data(), audio.size(), 44100.0 });
    hs::VoiceSettings joined;
    joined.splitRepeated = false;
    joined.mergeGapMs = 200.0f;
    const auto split = hs::decodeVoice (a, {});
    const auto merged = hs::decodeVoice (a, joined);
    std::printf ("    splitRepeated on: %zu notes, off + 200 ms merge gap: %zu notes\n", split.size(), merged.size());
    HS_CHECK (split.size() == ref.size());
    HS_CHECK (merged.size() < split.size());
}

namespace
{
    /** One continuous voice: pitch glides between notes over glideMs with constant loudness,
        except an optional level dip (dB) at the start of notes flagged as re-articulated.
        Harder than synthHum's "legato", which always fades to silence between notes. */
    std::vector<float> synthTrueLegato (const std::vector<RefNote>& notes, const std::vector<bool>& rearticulate,
                                        double dipDb, double sr, double glideMs, double vibratoCents)
    {
        const double length = notes.back().end + 0.3;
        std::vector<float> out ((size_t) (length * sr), 0.0f);
        std::mt19937 rng (11);
        std::normal_distribution<float> gauss (0.0f, 1.0f);
        double phase = 0.0;
        const double t0 = notes.front().start, t1 = notes.back().end;
        for (size_t i = 0; i < out.size(); ++i)
        {
            const double t = (double) i / sr;
            if (t < t0 || t > t1)
            {
                out[i] = 0.0003f * gauss (rng);
                continue;
            }
            size_t k = 0;
            while (k + 1 < notes.size() && t >= notes[k + 1].start)
                ++k;
            double pitch = notes[k].pitch;
            const double sinceStart = t - notes[k].start;
            if (k > 0 && sinceStart < glideMs * 0.001)
                pitch = notes[k - 1].pitch + (notes[k].pitch - notes[k - 1].pitch) * sinceStart / (glideMs * 0.001);
            pitch += vibratoCents / 100.0 * std::sin (2.0 * kPi * 5.5 * t);
            double env = std::min (1.0, (t - t0) / 0.03) * std::min (1.0, (t1 - t) / 0.06);
            if (k > 0 && rearticulate[k])
            {
                // Dip shaped over +-40 ms around the note start.
                const double d = std::abs (sinceStart - 0.0) / 0.04;
                if (d < 1.0)
                    env *= std::pow (10.0, -dipDb * (1.0 - d) / 20.0);
            }
            if (k + 1 < notes.size() && rearticulate[k + 1])
            {
                const double d = (notes[k + 1].start - t) / 0.04;
                if (d < 1.0)
                    env *= std::pow (10.0, -dipDb * (1.0 - d) / 20.0);
            }
            const double f = midiToHz (pitch);
            phase += 2.0 * kPi * f / sr;
            double v = 0.0;
            for (int h = 1; h <= 12 && f * h < 0.45 * sr; ++h)
                v += std::sin (h * phase) / (h * h * 0.35 + 0.65);
            out[i] = (float) (0.2 * env * v + 0.002 * gauss (rng));
        }
        return out;
    }
}

namespace
{
    void printNotes (const std::vector<RefNote>& ref, const std::vector<hs::Note>& est)
    {
        std::printf ("      est:");
        for (const auto& n : est)
            std::printf (" %d@%.3f-%.3f", n.pitch, n.start, n.end);
        std::printf ("\n      ref:");
        for (const auto& n : ref)
            std::printf (" %d@%.3f", n.pitch, n.start);
        std::printf ("\n");
    }
}

HS_TEST (voice_true_legato_and_partial_dip_rearticulation)
{
    const double sr = 44100.0;
    // Stepwise and leaping legato line, 300 ms notes, 40 ms glides, no level change.
    const auto ref = melody ({ {60,1},{62,1},{64,1},{65,1},{67,1},{72,1},{69,1},{65,1},{62,1},{60,1},{59,1},{60,2} }, 0.3, 0.0);
    for (double vib : { 0.0, 40.0 })
    {
        const auto audio = synthTrueLegato (ref, std::vector<bool> (ref.size(), false), 0.0, sr, 40.0, vib);
        const auto notes = hs::decodeVoice (hs::analyzeVoice ({ audio.data(), audio.size(), sr }), {});
        const auto m = matchNotes (ref, notes);
        std::printf ("    true legato, vibrato %2.0f c: est %zu  TP %d FP %d FN %d  F1 %.3f  onset err %.1f ms\n",
                     vib, notes.size(), m.truePositives, m.falsePositives, m.falseNegatives, m.f1(), m.meanOnsetErrorMs);
        if (m.f1() < 0.999) printNotes (ref, notes);
        HS_METRIC (vib > 0.0 ? "voice_f1_true_legato_vibrato40" : "voice_f1_true_legato", m.f1());
        HS_CHECK (m.f1() >= 0.90);
    }

    // Repeated pitch re-articulated with only a partial level dip, as in "da-da-da" sung legato.
    const auto rep = melody ({ {64,1},{64,1},{64,1},{67,1},{67,1},{64,2} }, 0.35, 0.0);
    const std::vector<bool> flags = { false, true, true, false, true, false };
    for (double dip : { 12.0, 20.0 })
    {
        const auto audio = synthTrueLegato (rep, flags, dip, sr, 40.0, 25.0);
        const auto a = hs::analyzeVoice ({ audio.data(), audio.size(), sr });
        const auto notes = hs::decodeVoice (a, {});
        const auto m = matchNotes (rep, notes);
        std::printf ("    re-articulation dip %2.0f dB: est %zu  TP %d FP %d FN %d  F1 %.3f\n",
                     dip, notes.size(), m.truePositives, m.falsePositives, m.falseNegatives, m.f1());
        if (m.f1() < 0.999) printNotes (rep, notes);
        HS_METRIC (dip > 15.0 ? "voice_f1_rearticulation_dip20" : "voice_f1_rearticulation_dip12", m.f1());
        HS_CHECK (m.f1() >= 0.90);
    }
}

HS_TEST (voice_decode_is_fast_and_deterministic)
{
    std::vector<RefNote> ref;
    for (int i = 0; i < 60; ++i)
        ref.push_back ({ 0.2 + 0.5 * i, 0.6 + 0.5 * i, 55 + (i * 7) % 17, 0.8f });
    const auto audio = synthHum (ref, 44100.0, 30.0);
    const auto t0 = std::chrono::steady_clock::now();
    const auto a = hs::analyzeVoice ({ audio.data(), audio.size(), 44100.0 });
    const auto t1 = std::chrono::steady_clock::now();
    std::vector<hs::Note> notes;
    const int reps = 20;
    for (int r = 0; r < reps; ++r)
        notes = hs::decodeVoice (a, {});
    const auto t2 = std::chrono::steady_clock::now();
    const double analyzeSec = std::chrono::duration<double> (t1 - t0).count();
    const double decodeMs = std::chrono::duration<double, std::milli> (t2 - t1).count() / reps;
    HS_METRIC ("analyzeVoice_x_realtime_30s", 30.0 / analyzeSec);
    HS_METRIC ("decodeVoice_ms_30s", decodeMs);
    HS_METRIC ("voice_f1_30s_clip", matchNotes (ref, notes).f1());
    HS_CHECK (decodeMs < 5.0);

    const auto again = hs::analyzeVoice ({ audio.data(), audio.size(), 44100.0 });
    HS_CHECK (again.midiPitch == a.midiPitch && again.voicedProb == a.voicedProb && again.onsetStrength == a.onsetStrength);
}

// Independent QA, pass 2: does the trained drum classifier (core/src/dsp/DrumModel.h) generalise
// beyond the material it was tuned on?
//
// The model was trained on IDMT-SMT-Drums WaveDrum, RealDrum01_00..06 and the harness's synthetic
// kit (tests/harness/TestSignals.h). Every RealDrum file is the SAME acoustic kit (RealDrum01), so
// the authors' "validation" files 07..13 share kit, room and microphones with the training files.
// These tests use material the model has not seen:
//   * qa_drums_independent_synthetic_kit: a kit synthesised here with different recipes from the
//     harness generator (no shared code), at two tempos, two noise floors and three rates.
//   * qa_drums_real_degraded_variants: the held-out RealDrum01_07..13 files after ffmpeg gain,
//     noise, reverb, MP3 and sample-rate changes, compared with the clean files.
// Metric: hs_test::matchNotes, onset +-50 ms, exact GM pitch, open hat counted as hi-hat
// ("hat-merged", as in pass 1), F1 averaged over files. Without the data / ffmpeg the real-data
// test prints SKIP and passes.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Drums.h"
#include "hs/WavIO.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>

namespace fs = std::filesystem;
using hs_test::RefNote;

namespace
{
fs::path qaData()
{
    if (const char* env = std::getenv ("HS_QA_DATA"))
        return fs::path (env);
    return fs::path (__FILE__).parent_path().parent_path().parent_path() / "qa_data";
}

std::vector<RefNote> readIdmt (const fs::path& p)
{
    std::ifstream f (p);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string xml = ss.str();
    std::vector<RefNote> notes;
    size_t pos = 0;
    while ((pos = xml.find ("<event>", pos)) != std::string::npos)
    {
        const auto end = xml.find ("</event>", pos);
        const std::string ev = xml.substr (pos, end - pos);
        pos = end;
        auto field = [&] (const char* tag) -> std::string
        {
            const std::string o = std::string ("<") + tag + ">", c = std::string ("</") + tag + ">";
            const auto a = ev.find (o), b = ev.find (c);
            return (a == std::string::npos || b == std::string::npos) ? std::string() : ev.substr (a + o.size(), b - a - o.size());
        };
        const std::string inst = field ("instrument");
        RefNote n;
        n.start = std::atof (field ("onsetSec").c_str());
        n.end = n.start + 0.1;
        n.pitch = inst == "KD" ? 36 : inst == "SD" ? 38 : inst == "HH" ? 42 : -1;
        if (n.pitch >= 0)
            notes.push_back (n);
    }
    std::sort (notes.begin(), notes.end(), [] (const RefNote& a, const RefNote& b) { return a.start < b.start; });
    return notes;
}

struct KitScore
{
    double f1 = 0.0;                 // hat-merged, all classes
    std::map<int, hs_test::MatchResult> perClass;
    int extraNotes = 0;              // notes outside 36/38/42/46
};

KitScore scoreKit (const std::vector<RefNote>& ref, std::vector<hs::Note> est)
{
    KitScore s;
    std::vector<hs::Note> kept;
    for (auto& n : est)
    {
        if (n.pitch == 46) n.pitch = 42;
        if (n.pitch == 36 || n.pitch == 38 || n.pitch == 42) kept.push_back (n);
        else ++s.extraNotes;
    }
    s.f1 = hs_test::matchNotes (ref, est, 0.05, 0).f1();
    for (int p : { 36, 38, 42 })
    {
        std::vector<RefNote> r;
        std::vector<hs::Note> e;
        for (const auto& n : ref) if (n.pitch == p) r.push_back (n);
        for (const auto& n : kept) if (n.pitch == p) e.push_back (n);
        s.perClass[p] = hs_test::matchNotes (r, e, 0.05, 0);
    }
    return s;
}

std::vector<hs::Note> transcribe (const std::vector<float>& x, double sr, float sens = 0.5f)
{
    hs::DrumSettings ds;
    ds.sensitivity = sens;
    return hs::decodeDrums (hs::analyzeDrums ({ x.data(), x.size(), sr }, {}), ds);
}

//------------------------------------------------------------------------------
// QA's own synthetic kit. Deliberately different recipes from hs_test::synthDrums.
struct OnePole
{
    float a = 0.0f, z = 0.0f;
    OnePole (double cutoff, double sr) : a ((float) std::exp (-2.0 * 3.14159265358979 * cutoff / sr)) {}
    float lp (float x) { z = (1.0f - a) * x + a * z; return z; }
    float hp (float x) { return x - lp (x); }
};

void addKick (std::vector<float>& y, double sr, double t, float vel)
{
    const size_t s0 = (size_t) std::lround (t * sr);
    double phase = 0.0;
    for (size_t i = 0; i < (size_t) (0.45 * sr) && s0 + i < y.size(); ++i)
    {
        const double tt = (double) i / sr;
        const double f = 48.0 + 92.0 * std::exp (-tt / 0.03);   // 140 -> 48 Hz glide
        phase += 2.0 * 3.14159265358979 * f / sr;
        const double env = std::exp (-tt / 0.18);
        const double click = tt < 0.003 ? 0.4 * (1.0 - tt / 0.003) : 0.0;
        y[s0 + i] += (float) (vel * (0.9 * std::sin (phase) * env + click));
    }
}

void addSnare (std::vector<float>& y, double sr, double t, float vel, std::mt19937& rng)
{
    std::normal_distribution<float> g (0.0f, 1.0f);
    OnePole lp (6000.0, sr), hp (900.0, sr);
    const size_t s0 = (size_t) std::lround (t * sr);
    for (size_t i = 0; i < (size_t) (0.3 * sr) && s0 + i < y.size(); ++i)
    {
        const double tt = (double) i / sr;
        const double body = 0.55 * std::sin (2.0 * 3.14159265358979 * 185.0 * tt) * std::exp (-tt / 0.05)
                          + 0.25 * std::sin (2.0 * 3.14159265358979 * 330.0 * tt) * std::exp (-tt / 0.035);
        const float wires = hp.hp (lp.lp (g (rng))) * (float) std::exp (-tt / 0.09);
        y[s0 + i] += vel * (float) (body + 0.9 * wires);
    }
}

void addHat (std::vector<float>& y, double sr, double t, float vel, double decay, std::mt19937& rng)
{
    // Metallic: six detuned square partials (the classic 808-style recipe is NOT used by the
    // harness, which uses filtered noise) plus high-passed noise.
    static const double partials[] = { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };
    std::normal_distribution<float> g (0.0f, 1.0f);
    OnePole h1 (7000.0, sr), h2 (7000.0, sr);
    const size_t s0 = (size_t) std::lround (t * sr);
    for (size_t i = 0; i < (size_t) (6.0 * decay * sr) && s0 + i < y.size(); ++i)
    {
        const double tt = (double) i / sr;
        double metal = 0.0;
        for (double p : partials)
            metal += std::sin (2.0 * 3.14159265358979 * p * 8.0 * tt) > 0.0 ? 1.0 : -1.0;
        const float x = (float) (metal / 6.0) * 0.5f + 0.5f * g (rng);
        y[s0 + i] += vel * 0.6f * h2.hp (h1.hp (x)) * (float) std::exp (-tt / decay);
    }
}

std::vector<float> renderGroove (double sr, double bpm, double noiseDb, std::vector<RefNote>& ref, uint32_t seed)
{
    std::mt19937 rng (seed);
    const double step = 60.0 / bpm / 2.0;   // eighth notes
    const int steps = 64;
    std::vector<float> y ((size_t) ((0.5 + steps * step + 1.0) * sr), 0.0f);
    std::uniform_real_distribution<float> vj (0.8f, 1.0f);
    auto push = [&] (double t, int p) { ref.push_back ({ t, t + 0.1, p, 1.0f }); };
    for (int i = 0; i < steps; ++i)
    {
        const double t = 0.5 + i * step;
        const int s = i % 8;
        if (i % 16 == 15) { addHat (y, sr, t, 0.5f * vj (rng), 0.25, rng); push (t, 42); }      // open hat at bar end
        else { addHat (y, sr, t, (s % 2 == 0 ? 0.45f : 0.3f) * vj (rng), 0.035, rng); push (t, 42); }
        if (s == 0 || s == 5) { addKick (y, sr, t, 0.9f * vj (rng)); push (t, 36); }
        if (s == 2 || s == 6) { addSnare (y, sr, t, 0.7f * vj (rng), rng); push (t, 38); }
    }
    std::normal_distribution<float> g (0.0f, 1.0f);
    const float noise = (float) std::pow (10.0, noiseDb / 20.0);
    float peak = 0.0f;
    for (auto& v : y) { v += noise * g (rng); peak = std::max (peak, std::abs (v)); }
    for (auto& v : y) v *= 0.8f / peak;
    std::sort (ref.begin(), ref.end(), [] (const RefNote& a, const RefNote& b) { return a.start < b.start; });
    return y;
}

bool runFfmpeg (const std::string& args)
{
    const std::string cmd = "ffmpeg -hide_banner -loglevel error -y " + args + " >NUL 2>&1";
    return std::system (cmd.c_str()) == 0;
}
} // namespace

HS_TEST (qa_drums_independent_synthetic_kit)
{
    double sum = 0.0;
    int n = 0;
    std::map<int, hs_test::MatchResult> total;
    std::printf ("      rate    bpm  noise   F1(hat-merged)  kick R  snare R  hat R   extra\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (double bpm : { 96.0, 128.0 })
            for (double noiseDb : { -70.0, -45.0 })
            {
                std::vector<RefNote> ref;
                const auto y = renderGroove (sr, bpm, noiseDb, ref, 1234u + (uint32_t) n);
                const auto s = scoreKit (ref, transcribe (y, sr));
                std::printf ("      %6.0f %5.0f %6.0f   %.3f           %.2f    %.2f     %.2f    %d\n", sr, bpm, noiseDb, s.f1,
                             s.perClass.at (36).recall(), s.perClass.at (38).recall(), s.perClass.at (42).recall(), s.extraNotes);
                sum += s.f1;
                ++n;
                for (const auto& [p, m] : s.perClass)
                {
                    total[p].truePositives += m.truePositives;
                    total[p].falsePositives += m.falsePositives;
                    total[p].falseNegatives += m.falseNegatives;
                }
            }
    const double mean = sum / n;
    std::printf ("    mean F1 %.3f | kick P/R %.2f/%.2f  snare P/R %.2f/%.2f  hat P/R %.2f/%.2f\n", mean,
                 total[36].precision(), total[36].recall(), total[38].precision(), total[38].recall(),
                 total[42].precision(), total[42].recall());
    HS_METRIC ("qa_synth_kit_f1", mean);
    // Same bar as the DSP brief's real-kit target (kit-class F1 >= 0.80), fixed before running.
    HS_CHECK_MSG (mean >= 0.80, "independent synthetic kit F1 " + std::to_string (mean));
}

HS_TEST (qa_drums_real_degraded_variants)
{
    const auto dir = qaData() / "idmt_smt_drums";
    if (! fs::exists (dir))
    {
        std::printf ("    SKIP: %s not found\n", dir.string().c_str());
        return;
    }
    if (std::system ("ffmpeg -version >NUL 2>&1") != 0)
    {
        std::printf ("    SKIP: ffmpeg not on PATH\n");
        return;
    }
    const fs::path work = fs::path (HS_TEST_OUTPUT_DIR) / "qa_drum_variants";
    fs::create_directories (work);

    struct Variant { const char* name; const char* args; };   // args between "-i in" and "out.wav"
    const Variant variants[] = {
        { "clean", "" },
        { "gain-18dB", "-af volume=-18dB" },
        { "gain+6dB-clip", "-af volume=6dB" },
        { "noise-40dB", "-filter_complex \"anoisesrc=color=pink:amplitude=0.01:seed=7[n];[0:a][n]amix=inputs=2:duration=first:normalize=0\"" },
        { "reverb-aecho", "-af \"aecho=0.8:0.6:23|47|71:0.4|0.3|0.2\"" },
        { "mp3-128k", "MP3" },
        { "rate-8k", "-ar 8000" },
        { "rate-22k", "-ar 22050" },
        { "rate-96k", "-ar 96000" },
    };

    std::vector<std::pair<fs::path, std::vector<RefNote>>> files;
    for (int k = 7; k <= 13; ++k)
    {
        char stem[64];
        std::snprintf (stem, sizeof (stem), "RealDrum01_%02d#MIX", k);
        const auto wav = dir / "audio" / (std::string (stem) + ".wav");
        const auto xml = dir / "annotation_xml" / (std::string (stem) + ".xml");
        if (fs::exists (wav) && fs::exists (xml))
            files.push_back ({ wav, readIdmt (xml) });
    }
    HS_REQUIRE (! files.empty());

    double cleanF1 = 0.0;
    std::printf ("      variant          F1(hat-merged)  kick R  snare R  hat R  hat P\n");
    for (const auto& v : variants)
    {
        double sum = 0.0;
        std::map<int, hs_test::MatchResult> total;
        int count = 0;
        for (size_t i = 0; i < files.size(); ++i)
        {
            const auto& [src, ref] = files[i];
            fs::path out = work / (std::string (v.name) + "_" + std::to_string (i) + ".wav");
            const std::string in = "\"" + src.string() + "\"";
            bool ok = true;
            if (std::string (v.args).empty())
                out = src;
            else if (std::string (v.args) == "MP3")
            {
                const auto mp3 = work / ("mp3_" + std::to_string (i) + ".mp3");
                ok = runFfmpeg ("-i " + in + " -c:a libmp3lame -b:a 128k \"" + mp3.string() + "\"")
                  && runFfmpeg ("-i \"" + mp3.string() + "\" \"" + out.string() + "\"");
            }
            else
                ok = runFfmpeg ("-i " + in + " " + v.args + " -c:a pcm_f32le \"" + out.string() + "\"");
            HS_CHECK_MSG (ok, std::string ("ffmpeg failed for ") + v.name);
            hs::WavData wav;
            if (! ok || ! hs::readWavFile (out.string(), wav))
                continue;
            // MP3 decode delay: shift references by the measured encoder+decoder delay is not
            // done; ffmpeg's decoder honours the LAME gapless tag, so the timing is unchanged.
            const auto s = scoreKit (ref, transcribe (wav.mono, wav.sampleRate));
            sum += s.f1;
            ++count;
            for (const auto& [p, m] : s.perClass)
            {
                total[p].truePositives += m.truePositives;
                total[p].falsePositives += m.falsePositives;
                total[p].falseNegatives += m.falseNegatives;
            }
        }
        const double mean = count > 0 ? sum / count : 0.0;
        if (std::string (v.name) == "clean")
            cleanF1 = mean;
        std::printf ("      %-16s %.3f           %.2f    %.2f     %.2f   %.2f\n", v.name, mean, total[36].recall(), total[38].recall(),
                     total[42].recall(), total[42].precision());
        HS_METRIC ((std::string ("qa_variant_f1_") + v.name).c_str(), mean);
        // 8 kHz removes everything above 4 kHz (where hats live): reported, not judged.
        // Everything else is a normal-use degradation; a drop of more than 0.15 F1 against the
        // clean files is a robustness failure. Threshold fixed before running.
        if (std::string (v.name) != "rate-8k" && std::string (v.name) != "clean")
            HS_CHECK_MSG (mean >= cleanF1 - 0.15, std::string (v.name) + " F1 " + std::to_string (mean) + " vs clean " + std::to_string (cleanF1));
    }
}

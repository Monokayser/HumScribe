// DSP-owned evaluation on real recordings with a tuning / validation split (docs/briefs/dsp-fix1.md).
//
// Drums (IDMT-SMT-Drums): tune on WaveDrum + RealDrum01_00..06, validate on RealDrum01_07..13.
// Voice (CSD):            tune on El Rossinyol (ER), validate on Nino Dios (ND).
// The loaders and metric follow tests/qa/qa_real_recordings.cpp (QA's file, which is frozen):
// hs_test::matchNotes, onset +-50 ms, exact pitch, offsets ignored, F1 averaged over files.
// Without the data (HS_QA_DATA or <checkout>/qa_data) every test prints SKIP and passes.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Drums.h"
#include "hs/Voice.h"
#include "hs/WavIO.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;
using hs_test::RefNote;

namespace
{
fs::path dataDir()
{
    if (const char* env = std::getenv ("HS_QA_DATA"))
        return fs::path (env);
    return fs::path (__FILE__).parent_path().parent_path().parent_path() / "qa_data";
}

bool haveData (const fs::path& p)
{
    if (fs::exists (p))
        return true;
    std::printf ("    SKIP: %s not found\n", p.string().c_str());
    return false;
}

std::vector<RefNote> readCsdLab (const fs::path& p)
{
    std::vector<RefNote> notes;
    std::ifstream f (p);
    double start, f0, dur;
    while (f >> start >> f0 >> dur)
    {
        if (f0 <= 0.0)
            continue;
        RefNote n;
        n.start = start;
        n.end = start + dur;
        n.pitch = (int) std::lround (69.0 + 12.0 * std::log2 (f0 / 440.0));
        notes.push_back (n);
    }
    return notes;
}

std::vector<RefNote> readIdmtXml (const fs::path& p)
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
            const std::string open = std::string ("<") + tag + ">", close = std::string ("</") + tag + ">";
            const auto a = ev.find (open), b = ev.find (close);
            return (a == std::string::npos || b == std::string::npos) ? std::string() : ev.substr (a + open.size(), b - a - open.size());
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

double meanOf (const std::vector<double>& v)
{
    double s = 0.0;
    for (double x : v) s += x;
    return v.empty() ? 0.0 : s / (double) v.size();
}

//==============================================================================
// Drums
struct DrumFile
{
    std::string name;
    std::string split;   // "real_tune", "real_val", "wave_tune"
    std::vector<RefNote> ref;
    hs::DrumAnalysis analysis;
};

std::vector<DrumFile> loadDrums()
{
    std::vector<DrumFile> files;
    const auto dir = dataDir() / "idmt_smt_drums";
    if (! haveData (dir))
        return files;
    for (const auto& entry : fs::directory_iterator (dir / "audio"))
    {
        const auto stem = entry.path().stem().string();
        const auto xml = dir / "annotation_xml" / (stem + ".xml");
        if (! fs::exists (xml))
            continue;
        DrumFile f;
        f.name = stem;
        if (stem.rfind ("RealDrum01_", 0) == 0)
            f.split = std::atoi (stem.substr (11, 2).c_str()) <= 6 ? "real_tune" : "real_val";
        else if (stem.rfind ("WaveDrum", 0) == 0)
            f.split = "wave_tune";
        else
            continue;
        f.ref = readIdmtXml (xml);
        hs::WavData wav;
        if (! hs::readWavFile (entry.path().string(), wav))
            continue;
        f.analysis = hs::analyzeDrums ({ wav.mono.data(), wav.mono.size(), wav.sampleRate });
        files.push_back (std::move (f));
    }
    return files;
}

std::vector<hs::Note> hatMerged (std::vector<hs::Note> notes)
{
    for (auto& n : notes)
        if (n.pitch == 46) n.pitch = 42;
    return notes;
}

struct DrumScore
{
    std::vector<double> strictF1, mergedF1;
    std::map<int, hs_test::MatchResult> perClass;   // pooled, hat-merged
    int hats = 0, hatsFound = 0;
    size_t hits = 0;
};

void addDrumScore (DrumScore& s, const DrumFile& f, const std::vector<hs::Note>& est)
{
    s.strictF1.push_back (hs_test::matchNotes (f.ref, est).f1());
    const auto merged = hatMerged (est);
    s.mergedF1.push_back (hs_test::matchNotes (f.ref, merged).f1());
    s.hits += est.size();
    for (int p : { 36, 38, 42 })
    {
        std::vector<RefNote> r;
        std::vector<hs::Note> e;
        for (const auto& n : f.ref) if (n.pitch == p) r.push_back (n);
        for (const auto& n : merged) if (n.pitch == p) e.push_back (n);
        const auto m = hs_test::matchNotes (r, e);
        auto& acc = s.perClass[p];
        acc.truePositives += m.truePositives;
        acc.falsePositives += m.falsePositives;
        acc.falseNegatives += m.falseNegatives;
        if (p == 42) { s.hats += (int) r.size(); s.hatsFound += m.truePositives; }
    }
}
} // namespace

HS_TEST (dsp_real_drums_split)
{
    const auto files = loadDrums();
    if (files.empty())
        return;

    const float sensList[] = { 0.0f, 0.2f, 0.35f, 0.5f, 0.65f, 0.8f, 0.95f, 1.0f };
    for (const char* split : { "real_tune", "real_val", "wave_tune" })
    {
        std::printf ("    --- %s\n", split);
        std::printf ("      sens   hits  F1strict F1hatmerged  hatRecall | kick P/R   snare P/R   hat P/R\n");
        for (float sens : sensList)
        {
            DrumScore s;
            hs::DrumSettings ds;
            ds.sensitivity = sens;
            for (const auto& f : files)
                if (f.split == split)
                    addDrumScore (s, f, hs::decodeDrums (f.analysis, ds));
            auto pr = [&] (int p) { return std::make_pair (s.perClass[p].precision(), s.perClass[p].recall()); };
            const auto k = pr (36), sn = pr (38), h = pr (42);
            std::printf ("      %.2f %6zu    %.3f      %.3f      %.3f   | %.2f/%.2f   %.2f/%.2f   %.2f/%.2f%s\n", sens, s.hits,
                         meanOf (s.strictF1), meanOf (s.mergedF1), s.hats > 0 ? (double) s.hatsFound / s.hats : 0.0,
                         k.first, k.second, sn.first, sn.second, h.first, h.second, sens == 0.5f ? "  <- default" : "");
            if (sens == 0.5f)
            {
                const std::string base = std::string ("dsp_drums_") + split;
                HS_METRIC ((base + "_f1_strict").c_str(), meanOf (s.strictF1));
                HS_METRIC ((base + "_f1_hatmerged").c_str(), meanOf (s.mergedF1));
                HS_METRIC ((base + "_hat_recall").c_str(), s.hats > 0 ? (double) s.hatsFound / s.hats : 0.0);
            }
        }
    }
}

//==============================================================================
// Voice
namespace
{
struct VoiceFile
{
    std::string name;
    bool tune = false;
    std::vector<RefNote> ref;
    hs::VoiceAnalysis analysis;
};

std::vector<VoiceFile> loadVoice()
{
    std::vector<VoiceFile> files;
    const auto dir = dataDir() / "csd" / "ChoralSingingDataset";
    if (! haveData (dir))
        return files;
    for (const char* piece : { "ER", "ND" })
        for (const char* section : { "soprano", "alto", "tenor", "bass" })
        {
            const auto wavPath = dir / (std::string ("CSD_") + piece + "_" + section + "_1.wav");
            const auto lab = dir / (std::string ("CSD_") + piece + "_" + section + "_notes.lab");
            if (! fs::exists (wavPath) || ! fs::exists (lab))
                continue;
            hs::WavData wav;
            if (! hs::readWavFile (wavPath.string(), wav))
                continue;
            VoiceFile f;
            f.name = std::string (piece) + "_" + section;
            f.tune = std::string (piece) == "ER";
            f.ref = readCsdLab (lab);
            f.analysis = hs::analyzeVoice ({ wav.mono.data(), wav.mono.size(), wav.sampleRate });
            files.push_back (std::move (f));
        }
    return files;
}

struct VoiceErrors
{
    int fnMerged = 0, fnPitch = 0, fnOther = 0;     // missed references
    int fpTiming = 0, fpFragment = 0, fpSemitone = 0, fpOctave = 0, fpOther = 0;
};

/** Coarse error classes in the spirit of QA's failure_modes.py (not identical). */
void classifyVoiceErrors (const std::vector<RefNote>& ref, const std::vector<hs::Note>& est, VoiceErrors& e)
{
    std::vector<bool> refHit (ref.size(), false), estHit (est.size(), false);
    // Same greedy matching as matchNotes.
    for (size_t i = 0; i < ref.size(); ++i)
    {
        int best = -1;
        double bestErr = 0.05;
        for (size_t j = 0; j < est.size(); ++j)
        {
            if (estHit[j] || est[j].pitch != ref[i].pitch) continue;
            const double err = std::abs (est[j].start - ref[i].start);
            if (err <= bestErr) { bestErr = err; best = (int) j; }
        }
        if (best >= 0) { refHit[i] = true; estHit[(size_t) best] = true; }
    }
    for (size_t i = 0; i < ref.size(); ++i)
    {
        if (refHit[i]) continue;
        bool nearOnset = false, covered = false;
        for (const auto& n : est)
        {
            if (std::abs (n.start - ref[i].start) <= 0.05) nearOnset = true;
            if (n.start < ref[i].start - 0.05 && n.end > ref[i].start + 0.05) covered = true;
        }
        if (nearOnset) ++e.fnPitch;
        else if (covered) ++e.fnMerged;
        else ++e.fnOther;
    }
    for (size_t j = 0; j < est.size(); ++j)
    {
        if (estHit[j]) continue;
        const auto& n = est[j];
        bool timing = false, semi = false, octave = false, fragment = false;
        for (const auto& r : ref)
        {
            const double d = std::abs (n.start - r.start);
            const int dp = std::abs (n.pitch - r.pitch);
            if (d <= 0.05 && dp == 1) semi = true;
            if (d <= 0.05 && (dp == 12 || dp == 24)) octave = true;
            if (d > 0.05 && d <= 0.15 && dp == 0) timing = true;
            if (dp == 0 && n.start > r.start + 0.05 && n.start < r.end) fragment = true;
        }
        if (octave) ++e.fpOctave;
        else if (semi) ++e.fpSemitone;
        else if (timing) ++e.fpTiming;
        else if (fragment) ++e.fpFragment;
        else ++e.fpOther;
    }
}

struct VoiceRow
{
    double f1 = 0, f100 = 0, fp1 = 0, p = 0, r = 0;
    int octave = 0;
};

VoiceRow scoreVoice (const std::vector<VoiceFile>& files, bool tune, const hs::VoiceSettings& vs, VoiceErrors* errors = nullptr,
                     bool perFile = false)
{
    VoiceRow row;
    int n = 0;
    for (const auto& f : files)
    {
        if (f.tune != tune) continue;
        const auto est = hs::decodeVoice (f.analysis, vs);
        const auto m = hs_test::matchNotes (f.ref, est, 0.05, 0);
        const auto m100 = hs_test::matchNotes (f.ref, est, 0.10, 0);
        const auto mp1 = hs_test::matchNotes (f.ref, est, 0.05, 1);
        row.f1 += m.f1(); row.f100 += m100.f1(); row.fp1 += mp1.f1(); row.p += m.precision(); row.r += m.recall();
        ++n;
        VoiceErrors local;
        classifyVoiceErrors (f.ref, est, local);
        row.octave += local.fpOctave;
        if (errors != nullptr)
        {
            errors->fnMerged += local.fnMerged; errors->fnPitch += local.fnPitch; errors->fnOther += local.fnOther;
            errors->fpTiming += local.fpTiming; errors->fpFragment += local.fpFragment; errors->fpSemitone += local.fpSemitone;
            errors->fpOctave += local.fpOctave; errors->fpOther += local.fpOther;
        }
        if (perFile)
            std::printf ("      %-12s ref %4zu est %4zu  P %.3f R %.3f F1 %.3f  F1@100 %.3f  F1+-1 %.3f\n", f.name.c_str(), f.ref.size(),
                         est.size(), m.precision(), m.recall(), m.f1(), m100.f1(), mp1.f1());
    }
    if (n > 0)
    {
        row.f1 /= n; row.f100 /= n; row.fp1 /= n; row.p /= n; row.r /= n;
    }
    return row;
}
} // namespace

HS_TEST (dsp_real_voice_split)
{
    const auto t0 = std::chrono::steady_clock::now();
    const auto files = loadVoice();
    if (files.empty())
        return;
    std::printf ("    analysed %zu files in %.1f s\n", files.size(),
                 std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count());

    for (bool tune : { true, false })
    {
        std::printf ("    --- %s (%s), default settings\n", tune ? "tune" : "validation", tune ? "ER" : "ND");
        VoiceErrors e;
        const auto row = scoreVoice (files, tune, {}, &e, true);
        std::printf ("      mean F1 %.3f  F1@100 %.3f  F1+-1 %.3f  P %.3f  R %.3f  octaveFP %d\n", row.f1, row.f100, row.fp1, row.p, row.r,
                     row.octave);
        std::printf ("      missed: merged %d, wrong pitch %d, no onset %d | false: timing %d, fragment %d, +-1 st %d, octave %d, other %d\n",
                     e.fnMerged, e.fnPitch, e.fnOther, e.fpTiming, e.fpFragment, e.fpSemitone, e.fpOctave, e.fpOther);
        const std::string base = std::string ("dsp_voice_") + (tune ? "tune" : "val");
        HS_METRIC ((base + "_f1").c_str(), row.f1);
        HS_METRIC ((base + "_f1_100ms").c_str(), row.f100);
    }

    // Settings grid: choose the best on the tuning split, report it on validation.
    struct Cand { hs::VoiceSettings vs; VoiceRow tune, val; };
    std::vector<Cand> cands;
    for (float sens : { 0.35f, 0.5f, 0.65f })
        for (float minMs : { 60.0f, 90.0f, 120.0f, 150.0f })
            for (float smooth : { 0.25f, 0.5f, 0.75f })
            {
                Cand c;
                c.vs.sensitivity = sens;
                c.vs.minNoteMs = minMs;
                c.vs.smoothing = smooth;
                c.tune = scoreVoice (files, true, c.vs);
                c.val = scoreVoice (files, false, c.vs);
                cands.push_back (c);
            }
    std::sort (cands.begin(), cands.end(), [] (const Cand& a, const Cand& b) { return a.tune.f1 > b.tune.f1; });
    std::printf ("    top settings by tuning F1:  sens  min  smooth | tune F1 F1@100 | val F1 F1@100\n");
    for (size_t i = 0; i < std::min<size_t> (6, cands.size()); ++i)
        std::printf ("      %.2f %4.0f  %.2f | %.3f %.3f | %.3f %.3f\n", cands[i].vs.sensitivity, cands[i].vs.minNoteMs, cands[i].vs.smoothing,
                     cands[i].tune.f1, cands[i].tune.f100, cands[i].val.f1, cands[i].val.f100);
}

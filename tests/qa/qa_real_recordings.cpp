// Independent QA: accuracy on real recordings with note-level ground truth.
//
// The audio is NOT in git. It is downloaded into <checkout>/qa_data (git-ignored) from the
// official dataset sources listed in docs/qa/QA-Report-pass1.md, or HS_QA_DATA points to it.
// Without the data these tests print a skip line and pass, so the suite stays usable in CI.
//
// Metric: the authors' own hs_test::matchNotes (onset +-50 ms, exact pitch, offsets ignored),
// plus +-100 ms and pitch +-1 semitone for context, and an octave-error rate. Each file is
// analysed once; the settings sweep only re-decodes, exactly as the plugin does on a knob move.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Engine.h"
#include "hs/MidiFile.h"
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
fs::path qaDataDir()
{
    if (const char* env = std::getenv ("HS_QA_DATA"))
        return fs::path (env);
    // tests/qa/<this file> -> <checkout>/qa_data
    return fs::path (__FILE__).parent_path().parent_path().parent_path() / "qa_data";
}

std::vector<uint8_t> readBytes (const fs::path& p)
{
    std::ifstream f (p, std::ios::binary);
    return std::vector<uint8_t> ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
}

struct Scores
{
    hs_test::MatchResult strict, loose100, pitchTol1;
    int octaveErrors = 0;   // reference notes missed at exact pitch but hit an octave away (+-50 ms)
    int numRef = 0;
};

Scores score (const std::vector<RefNote>& ref, const std::vector<hs::Note>& est)
{
    Scores s;
    s.numRef = (int) ref.size();
    s.strict = hs_test::matchNotes (ref, est, 0.05, 0);
    s.loose100 = hs_test::matchNotes (ref, est, 0.10, 0);
    s.pitchTol1 = hs_test::matchNotes (ref, est, 0.05, 1);

    for (const auto& r : ref)
    {
        bool exact = false, octave = false;
        for (const auto& e : est)
        {
            if (std::abs (e.start - r.start) > 0.05)
                continue;
            if (e.pitch == r.pitch) { exact = true; break; }
            if (std::abs (e.pitch - r.pitch) == 12 || std::abs (e.pitch - r.pitch) == 24) octave = true;
        }
        if (! exact && octave)
            ++s.octaveErrors;
    }
    return s;
}

std::string fmt (double v, int decimals = 3)
{
    char b[64];
    std::snprintf (b, sizeof (b), "%.*f", decimals, v);
    return b;
}

struct SettingRow
{
    std::string label;
    hs::Settings settings;
    bool isDefault = false;
};

struct FileResult
{
    std::string name;
    double seconds = 0.0, analysisMs = 0.0;
    std::vector<Scores> perSetting;
};

/** Runs one dataset: analyse every file once, decode it with every setting, write a CSV and
    print per-file default results and the mean per setting. Returns the per-file results. */
std::vector<FileResult> runDataset (const char* datasetName, hs::Mode mode,
                                    const std::vector<std::pair<fs::path, std::vector<RefNote>>>& files,
                                    const std::vector<SettingRow>& rows,
                                    std::vector<hs::Note> (*postDecode) (std::vector<hs::Note>) = nullptr)
{
    hs::Engine engine;
    std::vector<uint8_t> model;
    if (mode == hs::Mode::Instrument)
    {
        model = readBytes (HS_TEST_MODEL_FILE);
        engine.configureAi (HS_TEST_ORT_LIBRARY, model.data(), model.size());
    }

    std::vector<FileResult> results;
    for (const auto& [path, ref] : files)
    {
        hs::WavData wav;
        std::string error;
        if (! hs::readWavFile (path.string(), wav, &error))
        {
            std::printf ("    could not read %s: %s\n", path.string().c_str(), error.c_str());
            HS_CHECK (false);
            continue;
        }

        FileResult fr;
        fr.name = path.filename().string();
        fr.seconds = (double) wav.mono.size() / wav.sampleRate;

        const auto t0 = std::chrono::steady_clock::now();
        const auto analysis = engine.analyze ({ wav.mono.data(), wav.mono.size(), wav.sampleRate }, mode);
        fr.analysisMs = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        HS_CHECK_MSG (analysis.ok, analysis.error);
        if (! analysis.ok)
            continue;

        for (const auto& row : rows)
        {
            auto notes = hs::Engine::decode (analysis, row.settings);
            if (postDecode != nullptr)
                notes = postDecode (std::move (notes));
            fr.perSetting.push_back (score (ref, notes));
        }
        results.push_back (std::move (fr));
    }

    // CSV with every file x setting.
    const fs::path out = fs::path (HS_TEST_OUTPUT_DIR) / (std::string ("qa_real_") + datasetName + ".csv");
    std::ofstream csv (out);
    csv << "file,seconds,analysis_ms,setting,n_ref,tp,fp,fn,precision,recall,f1,f1_100ms,f1_pitch1,octave_err_rate,mean_onset_err_ms\n";
    for (const auto& fr : results)
        for (size_t i = 0; i < rows.size() && i < fr.perSetting.size(); ++i)
        {
            const auto& s = fr.perSetting[i];
            csv << fr.name << ',' << fmt (fr.seconds, 2) << ',' << fmt (fr.analysisMs, 0) << ',' << rows[i].label << ','
                << s.numRef << ',' << s.strict.truePositives << ',' << s.strict.falsePositives << ',' << s.strict.falseNegatives << ','
                << fmt (s.strict.precision()) << ',' << fmt (s.strict.recall()) << ',' << fmt (s.strict.f1()) << ','
                << fmt (s.loose100.f1()) << ',' << fmt (s.pitchTol1.f1()) << ','
                << fmt (s.numRef > 0 ? (double) s.octaveErrors / s.numRef : 0.0) << ',' << fmt (s.strict.meanOnsetErrorMs, 1) << '\n';
        }

    // Per-file at default settings.
    size_t defaultIndex = 0;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].isDefault) defaultIndex = i;

    std::printf ("    %s: %zu files, default = %s\n", datasetName, results.size(), rows[defaultIndex].label.c_str());
    std::printf ("    %-48s %7s %6s %6s %6s %6s %7s %7s %6s\n", "file", "sec", "nRef", "P", "R", "F1", "F1@100", "F1+-1", "oct%");
    for (const auto& fr : results)
    {
        const auto& s = fr.perSetting[defaultIndex];
        std::printf ("    %-48s %7.1f %6d %6.3f %6.3f %6.3f %7.3f %7.3f %6.1f\n", fr.name.substr (0, 48).c_str(), fr.seconds, s.numRef,
                     s.strict.precision(), s.strict.recall(), s.strict.f1(), s.loose100.f1(), s.pitchTol1.f1(),
                     s.numRef > 0 ? 100.0 * s.octaveErrors / s.numRef : 0.0);
    }

    // Mean (over files) per setting; find the best single setting by mean strict F1.
    size_t best = 0;
    double bestF1 = -1.0;
    std::printf ("    mean over files per setting: F1 | F1@100ms | F1 pitch+-1 | P | R | octave-error rate\n");
    for (size_t i = 0; i < rows.size(); ++i)
    {
        double f1 = 0, f100 = 0, fp1 = 0, p = 0, r = 0, oct = 0;
        for (const auto& fr : results)
        {
            const auto& s = fr.perSetting[i];
            f1 += s.strict.f1(); f100 += s.loose100.f1(); fp1 += s.pitchTol1.f1();
            p += s.strict.precision(); r += s.strict.recall();
            oct += s.numRef > 0 ? (double) s.octaveErrors / s.numRef : 0.0;
        }
        const double n = (double) std::max<size_t> (1, results.size());
        std::printf ("      %-40s %6.3f %6.3f %6.3f %6.3f %6.3f %6.3f%s\n", rows[i].label.c_str(), f1 / n, f100 / n, fp1 / n, p / n, r / n,
                     oct / n, rows[i].isDefault ? "  <- default" : "");
        if (f1 / n > bestF1) { bestF1 = f1 / n; best = i; }
    }
    std::printf ("    best single setting: %s (mean F1 %.3f)\n", rows[best].label.c_str(), bestF1);
    std::printf ("    csv: %s\n", out.string().c_str());
    return results;
}

//==============================================================================
// Choral Singing Dataset (Cuesta et al. 2018): individual singers, section note annotations
// [start, mean f0 Hz, duration] made with Tony and corrected by hand.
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

// IDMT-SMT-Drums (Dittmar & Gaertner 2014): <event><onsetSec>..</onsetSec><instrument>KD|SD|HH</instrument>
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

std::vector<RefNote> readMidiRef (const fs::path& p)
{
    const auto bytes = readBytes (p);
    hs::ParsedMidi parsed;
    std::vector<RefNote> notes;
    if (! hs::parseMidiFile (bytes.data(), bytes.size(), parsed))
        return notes;
    for (const auto& n : parsed.notes)
        notes.push_back ({ n.start, n.end, n.pitch, n.velocity });
    std::sort (notes.begin(), notes.end(), [] (const RefNote& a, const RefNote& b) { return a.start < b.start; });
    return notes;
}

// Drum views of the output: the reference only has kick / snare / hi-hat.
std::vector<hs::Note> mergeHats (std::vector<hs::Note> notes)
{
    for (auto& n : notes)
        if (n.pitch == 46) n.pitch = 42;   // open hat counts as hi-hat
    return notes;
}

std::vector<hs::Note> onsetOnly (std::vector<hs::Note> notes)
{
    for (auto& n : notes) n.pitch = 0;
    return notes;
}

std::vector<RefNote> onsetOnlyRef (std::vector<RefNote> notes)
{
    // Simultaneous hits (kick + hat) are one onset for an onset-only score.
    for (auto& n : notes) n.pitch = 0;
    std::vector<RefNote> out;
    for (const auto& n : notes)
        if (out.empty() || n.start - out.back().start > 0.03)
            out.push_back (n);
    return out;
}

std::vector<hs::Note> dedupeOnsets (std::vector<hs::Note> notes)
{
    notes = onsetOnly (std::move (notes));
    std::sort (notes.begin(), notes.end(), [] (const hs::Note& a, const hs::Note& b) { return a.start < b.start; });
    std::vector<hs::Note> out;
    for (const auto& n : notes)
        if (out.empty() || n.start - out.back().start > 0.03)
            out.push_back (n);
    return out;
}

bool haveData (const fs::path& p)
{
    if (fs::exists (p))
        return true;
    std::printf ("    SKIP: %s not found (download per docs/qa/QA-Report-pass1.md)\n", p.string().c_str());
    return false;
}
} // namespace

//==============================================================================
HS_TEST (qa_real_voice_csd)
{
    const auto dir = qaDataDir() / "csd" / "ChoralSingingDataset";
    if (! haveData (dir))
        return;

    std::vector<std::pair<fs::path, std::vector<RefNote>>> files;
    for (const char* piece : { "ER", "ND" })
        for (const char* section : { "soprano", "alto", "tenor", "bass" })
        {
            const auto wav = dir / (std::string ("CSD_") + piece + "_" + section + "_1.wav");
            const auto lab = dir / (std::string ("CSD_") + piece + "_" + section + "_notes.lab");
            if (fs::exists (wav) && fs::exists (lab))
                files.push_back ({ wav, readCsdLab (lab) });
        }
    HS_REQUIRE (! files.empty());

    std::vector<SettingRow> rows;
    for (float sens : { 0.2f, 0.35f, 0.5f, 0.65f, 0.8f, 0.95f })
        for (float minMs : { 60.0f, 90.0f, 150.0f })
            for (float smooth : { 0.25f, 0.5f, 0.75f })
            {
                SettingRow r;
                r.settings.voice.sensitivity = sens;
                r.settings.voice.minNoteMs = minMs;
                r.settings.voice.smoothing = smooth;
                r.label = "sens " + fmt (sens, 2) + " min " + fmt (minMs, 0) + " smooth " + fmt (smooth, 2);
                r.isDefault = sens == 0.5f && minMs == 90.0f && smooth == 0.5f;
                rows.push_back (r);
            }

    runDataset ("voice_csd", hs::Mode::Voice, files, rows);
}

HS_TEST (qa_real_voice_csd_instrument_mode)
{
    // The same singing through the polyphonic model in single-melody mode, for comparison.
    const auto dir = qaDataDir() / "csd" / "ChoralSingingDataset";
    if (! haveData (dir))
        return;

    std::vector<std::pair<fs::path, std::vector<RefNote>>> files;
    for (const char* piece : { "ER", "ND" })
        for (const char* section : { "soprano", "alto", "tenor", "bass" })
        {
            const auto wav = dir / (std::string ("CSD_") + piece + "_" + section + "_1.wav");
            const auto lab = dir / (std::string ("CSD_") + piece + "_" + section + "_notes.lab");
            if (fs::exists (wav) && fs::exists (lab))
                files.push_back ({ wav, readCsdLab (lab) });
        }
    HS_REQUIRE (! files.empty());

    std::vector<SettingRow> rows;
    for (float sens : { 0.3f, 0.5f, 0.7f })
        for (bool mono : { true, false })
        {
            SettingRow r;
            r.settings.instrument.sensitivity = sens;
            r.settings.instrument.monophonic = mono;
            r.settings.instrument.minNoteMs = 90.0f;   // the plugin's shared "Shortest note" default
            r.label = "sens " + fmt (sens, 2) + (mono ? " mono" : " poly") + " min 90";
            r.isDefault = sens == 0.5f && ! mono;      // plugin defaults: monophonic off
            rows.push_back (r);
        }

    runDataset ("voice_csd_instrument", hs::Mode::Instrument, files, rows);
}

HS_TEST (qa_real_drums_idmt)
{
    const auto dir = qaDataDir() / "idmt_smt_drums";
    if (! haveData (dir))
        return;

    std::vector<std::pair<fs::path, std::vector<RefNote>>> real, wave, realOnset, waveOnset;
    for (const auto& entry : fs::directory_iterator (dir / "audio"))
    {
        const auto stem = entry.path().stem().string();   // e.g. RealDrum01_00#MIX
        const auto xml = dir / "annotation_xml" / (stem + ".xml");
        if (! fs::exists (xml))
            continue;
        auto ref = readIdmtXml (xml);
        auto& list = stem.rfind ("RealDrum", 0) == 0 ? real : wave;
        auto& listOnset = stem.rfind ("RealDrum", 0) == 0 ? realOnset : waveOnset;
        list.push_back ({ entry.path(), ref });
        listOnset.push_back ({ entry.path(), onsetOnlyRef (ref) });
    }
    HS_REQUIRE (! real.empty());

    std::vector<SettingRow> rows;
    for (float sens : { 0.2f, 0.35f, 0.5f, 0.65f, 0.8f, 0.95f })
    {
        SettingRow r;
        r.settings.drums.sensitivity = sens;
        r.label = "sens " + fmt (sens, 2);
        r.isDefault = sens == 0.5f;
        rows.push_back (r);
    }

    std::printf ("    --- strict GM classes (kick 36, snare 38, closed hat 42)\n");
    runDataset ("drums_idmt_real_strict", hs::Mode::Drums, real, rows);
    std::printf ("    --- open hat (46) counted as hi-hat\n");
    runDataset ("drums_idmt_real_hatmerged", hs::Mode::Drums, real, rows, mergeHats);
    std::printf ("    --- onset only (class ignored)\n");
    runDataset ("drums_idmt_real_onset", hs::Mode::Drums, realOnset, rows, dedupeOnsets);
    std::printf ("    --- WaveDrum (sampled kits), hat-merged\n");
    runDataset ("drums_idmt_wave_hatmerged", hs::Mode::Drums, wave, rows, mergeHats);

    // Confusion at default settings on the real kits: for each reference hit, which GM notes
    // the engine produced within +-50 ms (several per hit possible; "none" if nothing).
    hs::Engine engine;
    const int outPitches[] = { 36, 38, 42, 46, 45, 49, 39 };
    std::map<int, std::map<int, int>> confusion;
    std::map<int, int> refCount, estCount;
    for (const auto& [path, ref] : real)
    {
        hs::WavData wav;
        if (! hs::readWavFile (path.string(), wav))
            continue;
        const auto a = engine.analyze ({ wav.mono.data(), wav.mono.size(), wav.sampleRate }, hs::Mode::Drums);
        const auto est = hs::Engine::decode (a, {});
        for (const auto& e : est)
            ++estCount[e.pitch];
        for (const auto& r : ref)
        {
            ++refCount[r.pitch];
            bool any = false;
            for (int p : outPitches)
            {
                bool hit = false;
                for (const auto& e : est)
                    if (e.pitch == p && std::abs (e.start - r.start) <= 0.05) { hit = true; break; }
                if (hit) { ++confusion[r.pitch][p]; any = true; }
            }
            if (! any)
                ++confusion[r.pitch][-1];
        }
    }
    std::printf ("    confusion (real kits, default): rows = reference, columns = engine output within 50 ms\n");
    std::printf ("      ref    n   kick36 snare38 chh42 ohh46 tom45 cym49 perc39  none\n");
    for (int rp : { 36, 38, 42 })
    {
        std::printf ("      %3d %5d", rp, refCount[rp]);
        for (int p : outPitches)
            std::printf (" %6d", confusion[rp][p]);
        std::printf (" %6d\n", confusion[rp][-1]);
    }
    std::printf ("      engine output totals:");
    for (int p : outPitches)
        std::printf (" %d:%d", p, estCount[p]);
    std::printf ("\n");
}

HS_TEST (qa_real_piano_maestro)
{
    const auto dir = qaDataDir() / "maestro" / "maestro-v3.0.0";
    if (! haveData (dir))
        return;

    std::vector<std::pair<fs::path, std::vector<RefNote>>> files;
    for (const auto& year : fs::directory_iterator (dir))
    {
        if (! year.is_directory())
            continue;
        for (const auto& entry : fs::directory_iterator (year.path()))
        {
            if (entry.path().extension() != ".wav")
                continue;
            auto midi = entry.path();
            midi.replace_extension (".midi");
            if (fs::exists (midi))
                files.push_back ({ entry.path(), readMidiRef (midi) });
        }
    }
    HS_REQUIRE (! files.empty());
    for (const auto& f : files)
        HS_CHECK_MSG (f.second.size() > 50, "MIDI reference parsed with too few notes: " + f.first.string());

    std::vector<SettingRow> rows;
    for (float sens : { 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f })
        for (float minMs : { 50.0f, 90.0f, 110.0f })
        {
            SettingRow r;
            r.settings.instrument.sensitivity = sens;
            r.settings.instrument.minNoteMs = minMs;
            r.label = "sens " + fmt (sens, 2) + " min " + fmt (minMs, 0);
            // Plugin default: the shared "Shortest note" parameter defaults to 90 ms (Parameters.cpp),
            // which overrides InstrumentSettings::minNoteMs (110 ms, the engine/CLI default).
            r.isDefault = sens == 0.5f && minMs == 90.0f;
            rows.push_back (r);
        }

    runDataset ("piano_maestro", hs::Mode::Instrument, files, rows);
}

//==============================================================================
// Regression test for QA-001: on real acoustic kits the closed hi-hat is almost always
// classified as snare. Gate: hi-hat recall (GM 42 or 46 within +-50 ms of an annotated hat)
// of at least 50 %, and hat-merged mean F1 of at least 0.6, on the 14 IDMT RealDrum loops.
HS_TEST (qa_drums_real_hihat_classification)
{
    const auto dir = qaDataDir() / "idmt_smt_drums";
    if (! haveData (dir))
        return;

    hs::Engine engine;
    int hats = 0, hatsFound = 0, files = 0;
    double f1Sum = 0.0;
    for (const auto& entry : fs::directory_iterator (dir / "audio"))
    {
        const auto stem = entry.path().stem().string();
        if (stem.rfind ("RealDrum", 0) != 0)
            continue;
        const auto ref = readIdmtXml (dir / "annotation_xml" / (stem + ".xml"));
        hs::WavData wav;
        HS_REQUIRE (hs::readWavFile (entry.path().string(), wav));
        const auto a = engine.analyze ({ wav.mono.data(), wav.mono.size(), wav.sampleRate }, hs::Mode::Drums);
        HS_REQUIRE (a.ok);
        const auto est = mergeHats (hs::Engine::decode (a, {}));
        for (const auto& r : ref)
        {
            if (r.pitch != 42)
                continue;
            ++hats;
            for (const auto& e : est)
                if (e.pitch == 42 && std::abs (e.start - r.start) <= 0.05) { ++hatsFound; break; }
        }
        f1Sum += hs_test::matchNotes (ref, est).f1();
        ++files;
    }
    HS_REQUIRE (files > 0);
    const double recall = hats > 0 ? (double) hatsFound / hats : 0.0;
    HS_METRIC ("qa_idmt_real_hihat_recall", recall);
    HS_METRIC ("qa_idmt_real_hatmerged_mean_f1", f1Sum / files);
    HS_CHECK_MSG (recall >= 0.5, "hi-hat recall " + std::to_string (recall));
    HS_CHECK_MSG (f1Sum / files >= 0.6, "hat-merged mean F1 " + std::to_string (f1Sum / files));
}

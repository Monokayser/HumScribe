// Independent QA pass 3: automatic key detection (hs::detectScale) and auto scale correction.
//
// 1. Synthetic, hand-checked melodies: known keys, edge cases (too few notes, muted notes).
// 2. Real singing (Choral Singing Dataset, 8 single-singer takes, HS_QA_DATA) and real piano
//    (MAESTRO, Instrument mode): does auto correction help or hurt note F1? Decoding uses the
//    plugin's defaults; "auto" applies exactly what the processor does when autoScale is on
//    (detectScale on the decoded notes, then correctStrayNotes; before the QA-201 fix this was
//    snapToScale whenever a key was found).
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Engine.h"
#include "hs/MidiFile.h"
#include "hs/NoteOps.h"
#include "hs/WavIO.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <tuple>

namespace fs = std::filesystem;
using hs_test::RefNote;

namespace
{
const char* kKeyNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

std::string keyText (const hs::ScaleGuess& g)
{
    if (g.scale == hs::Scale::Chromatic)
        return "none";
    return std::string (kKeyNames[g.root]) + (g.scale == hs::Scale::Major ? " major" : " minor");
}

std::vector<hs::Note> melody (const std::vector<int>& pitches, double step = 0.4)
{
    std::vector<hs::Note> notes;
    double t = 0.0;
    for (int p : pitches)
    {
        hs::Note n;
        n.start = t;
        n.end = t + step * 0.9;
        n.pitch = p;
        n.velocity = 0.7f;
        notes.push_back (n);
        t += step;
    }
    return notes;
}

fs::path qaDataDir()
{
    if (const char* env = std::getenv ("HS_QA_DATA"))
        return fs::path (env);
    return fs::path (__FILE__).parent_path().parent_path().parent_path() / "qa_data";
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

std::vector<RefNote> readMidiRef (const fs::path& p)
{
    std::ifstream f (p, std::ios::binary);
    std::vector<uint8_t> bytes ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    hs::ParsedMidi parsed;
    std::vector<RefNote> notes;
    if (! hs::parseMidiFile (bytes.data(), bytes.size(), parsed))
        return notes;
    for (const auto& n : parsed.notes)
        notes.push_back ({ n.start, n.end, n.pitch, n.velocity });
    std::sort (notes.begin(), notes.end(), [] (const RefNote& a, const RefNote& b) { return a.start < b.start; });
    return notes;
}

std::vector<hs::Note> toNotes (const std::vector<RefNote>& ref)
{
    std::vector<hs::Note> out;
    for (const auto& r : ref)
    {
        hs::Note n;
        n.start = r.start; n.end = r.end; n.pitch = r.pitch; n.velocity = r.velocity;
        out.push_back (n);
    }
    return out;
}

struct Row
{
    std::string name;
    std::string refKey, estKey;
    float conf = 0.0f;
    double f1Raw = 0, f1Auto = 0, f1Oracle = 0, f1Smart = 0, f1Strong = 0;
    int changed = 0, fixed = 0, broken = 0;   // notes moved by auto; of those matching a ref note after/before
};

/** True if note n (onset +-50 ms, exact pitch) matches some reference note. */
bool hits (const hs::Note& n, const std::vector<RefNote>& ref)
{
    for (const auto& r : ref)
        if (std::abs (r.start - n.start) <= 0.05 && r.pitch == n.pitch)
            return true;
    return false;
}

std::tuple<double, double, double> evaluate (const char* label, hs::Mode mode, const std::vector<std::pair<fs::path, std::vector<RefNote>>>& files)
{
    hs::Engine engine;
    std::vector<uint8_t> model;
    if (mode == hs::Mode::Instrument)
    {
        std::ifstream f (HS_TEST_MODEL_FILE, std::ios::binary);
        model.assign ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
        HS_REQUIRE (! model.empty());
        engine.configureAi (HS_TEST_ORT_LIBRARY, model.data(), model.size());
    }

    hs::Settings settings;   // plugin defaults: Shortest note 90 ms in every mode
    settings.voice.minNoteMs = 90.0f;
    settings.instrument.minNoteMs = 90.0f;

    std::vector<Row> rows;
    for (const auto& [path, ref] : files)
    {
        hs::WavData wav;
        std::string error;
        if (! hs::readWavFile (path.string(), wav, &error))
        {
            HS_CHECK_MSG (false, "could not read " + path.string() + ": " + error);
            continue;
        }
        const auto analysis = engine.analyze ({ wav.mono.data(), wav.mono.size(), wav.sampleRate }, mode);
        HS_CHECK_MSG (analysis.ok, analysis.error);
        if (! analysis.ok)
            continue;

        const auto raw = hs::Engine::decode (analysis, settings);
        const auto guess = hs::detectScale (raw);
        const auto refGuess = hs::detectScale (toNotes (ref));

        auto autoNotes = raw;
        hs::correctStrayNotes (autoNotes, guess);   // what the processor does since the QA-201 fix
        auto oracle = raw;
        if (refGuess.scale != hs::Scale::Chromatic)
            hs::snapToScale (oracle, refGuess.root, refGuess.scale);

        Row r;
        r.name = path.filename().string();
        r.refKey = keyText (refGuess);
        r.estKey = keyText (guess);
        r.conf = guess.confidence;
        r.f1Raw = hs_test::matchNotes (ref, raw, 0.05, 0).f1();
        r.f1Auto = hs_test::matchNotes (ref, autoNotes, 0.05, 0).f1();
        r.f1Oracle = hs_test::matchNotes (ref, oracle, 0.05, 0).f1();

        // Smart and Strong correction (what the plugin does for those choices).
        hs::KeyCorrectionOptions smartOptions;
        if (const char* e = std::getenv ("HS_TUNE_LEAN"))   // tuning aid, not set in normal runs
            smartOptions.leanSemitones = std::atof (e);
        if (const char* e = std::getenv ("HS_TUNE_CONF"))
            smartOptions.stray.minConfidence = (float) std::atof (e);
        const auto* track = mode == hs::Mode::Voice ? &analysis.voice : nullptr;
        auto smart = raw;
        hs::correctToKey (smart, guess, smartOptions, track);
        r.f1Smart = hs_test::matchNotes (ref, smart, 0.05, 0).f1();
        hs::KeyCorrectionOptions strongOptions;
        strongOptions.strength = hs::CorrectionStrength::Strong;
        auto strong = raw;
        hs::correctToKey (strong, guess, strongOptions, track);
        r.f1Strong = hs_test::matchNotes (ref, strong, 0.05, 0).f1();
        // Correction keeps order and count unless an overlap is removed; notes pair up by index.
        if (autoNotes.size() == raw.size())
            for (size_t i = 0; i < raw.size(); ++i)
                if (raw[i].pitch != autoNotes[i].pitch)
                {
                    ++r.changed;
                    const bool before = hits (raw[i], ref), after = hits (autoNotes[i], ref);
                    if (after && ! before) ++r.fixed;
                    if (before && ! after) ++r.broken;
                }
        rows.push_back (r);
    }

    std::printf ("    %s: %zu files (onset +-50 ms, exact pitch)\n", label, rows.size());
    std::printf ("    %-34s %-10s %-10s %5s %6s %6s %6s %6s %6s %5s %5s %5s\n", "file", "ref key", "detected", "conf",
                 "F1raw", "Gentle", "Smart", "Strong", "F1orcl", "moved", "fixed", "broke");
    double sRaw = 0, sAuto = 0, sOracle = 0, sSmart = 0, sStrong = 0;
    int agree = 0;
    for (const auto& r : rows)
    {
        std::printf ("    %-34s %-10s %-10s %5.2f %6.3f %6.3f %6.3f %6.3f %6.3f %5d %5d %5d\n", r.name.substr (0, 34).c_str(),
                     r.refKey.c_str(), r.estKey.c_str(), r.conf, r.f1Raw, r.f1Auto, r.f1Smart, r.f1Strong, r.f1Oracle,
                     r.changed, r.fixed, r.broken);
        sRaw += r.f1Raw; sAuto += r.f1Auto; sOracle += r.f1Oracle; sSmart += r.f1Smart; sStrong += r.f1Strong;
        agree += r.refKey == r.estKey ? 1 : 0;
    }
    const double n = (double) std::max<size_t> (1, rows.size());
    std::printf ("    mean F1: raw %.3f, auto scale %.3f (%+.3f), oracle key %.3f; detected key = reference key in %d/%zu\n",
                 sRaw / n, sAuto / n, (sAuto - sRaw) / n, sOracle / n, agree, rows.size());
    HS_METRIC ((std::string (label) + "_f1_raw").c_str(), sRaw / n);
    HS_METRIC ((std::string (label) + "_f1_auto").c_str(), sAuto / n);
    std::printf ("    mean F1 by correction strength: off %.3f, Gentle %.3f, Smart %.3f, Strong %.3f\n",
                 sRaw / n, sAuto / n, sSmart / n, sStrong / n);
    HS_METRIC ((std::string (label) + "_f1_smart").c_str(), sSmart / n);
    HS_METRIC ((std::string (label) + "_f1_strong").c_str(), sStrong / n);
    return { sRaw / n, sAuto / n, sSmart / n };
}
} // namespace

//==============================================================================
HS_TEST (qa3_detect_scale_known_keys)
{
    // C major scale up and down with a long tonic.
    auto cMajor = melody ({ 60, 62, 64, 65, 67, 69, 71, 72, 71, 69, 67, 65, 64, 62, 60 });
    cMajor.back().end += 1.0;
    auto g = hs::detectScale (cMajor);
    std::printf ("    C major scale -> %s (%.2f)\n", keyText (g).c_str(), g.confidence);
    HS_CHECK (g.scale == hs::Scale::Major && g.root == 0);

    // A harmonic-minor phrase (with G#) resolving to A.
    auto aMinor = melody ({ 69, 71, 72, 74, 76, 77, 80, 81, 76, 72, 69, 64, 69 });
    aMinor.back().end += 1.0;
    g = hs::detectScale (aMinor);
    std::printf ("    A minor phrase -> %s (%.2f)\n", keyText (g).c_str(), g.confidence);
    HS_CHECK (g.scale == hs::Scale::Minor && g.root == 9);

    // "Twinkle twinkle" in G major (transposition invariance).
    auto twinkle = melody ({ 67, 67, 74, 74, 76, 76, 74, 72, 72, 71, 71, 69, 69, 67 });
    g = hs::detectScale (twinkle);
    std::printf ("    Twinkle in G -> %s (%.2f)\n", keyText (g).c_str(), g.confidence);
    HS_CHECK (g.scale == hs::Scale::Major && g.root == 7);

    // Same melody an octave down and with negative-safe pitches near 0.
    for (auto& n : twinkle) n.pitch -= 60;
    g = hs::detectScale (twinkle);
    HS_CHECK (g.scale == hs::Scale::Major && g.root == 7);
}

HS_TEST (qa3_detect_scale_edge_cases)
{
    HS_CHECK (hs::detectScale ({}).scale == hs::Scale::Chromatic);
    HS_CHECK (hs::detectScale (melody ({ 60, 64, 67 })).scale == hs::Scale::Chromatic);        // < 4 notes
    HS_CHECK (hs::detectScale (melody ({ 60, 60, 60, 60, 60 })).scale == hs::Scale::Chromatic); // 1 class
    HS_CHECK (hs::detectScale (melody ({ 60, 67, 60, 67, 60 })).scale == hs::Scale::Chromatic); // 2 classes

    // Muted notes are ignored: a C major melody with muted F# notes still reads as C major, and an
    // all-muted melody has no key.
    auto notes = melody ({ 60, 62, 64, 65, 67, 69, 71, 72, 66, 66, 66, 66, 66, 66 });
    for (auto& n : notes)
        if (n.pitch == 66) n.muted = true;
    HS_CHECK (hs::detectScale (notes).scale == hs::Scale::Major && hs::detectScale (notes).root == 0);
    for (auto& n : notes) n.muted = true;
    HS_CHECK (hs::detectScale (notes).scale == hs::Scale::Chromatic);

    // Hostile values: zero-length, reversed and NaN-timed notes must not crash or poison the result.
    auto hostile = melody ({ 60, 62, 64, 65, 67 });
    hs::Note bad;
    bad.start = 1.0; bad.end = 1.0; hostile.push_back (bad);
    bad.start = 2.0; bad.end = 1.0; hostile.push_back (bad);
    bad.start = std::nan (""); bad.end = std::nan (""); hostile.push_back (bad);
    bad.start = 0.0; bad.end = 1.0e9; bad.pitch = 61; hostile.push_back (bad);   // capped at 2 s weight
    const auto g = hs::detectScale (hostile);
    HS_CHECK (std::isfinite (g.confidence) && g.confidence >= 0.0f && g.confidence <= 1.0f);

    // Confidence stays in 0..1 and is finite for a chromatic cluster.
    std::vector<int> chromatic;
    for (int i = 0; i < 24; ++i) chromatic.push_back (60 + i % 12);
    const auto c = hs::detectScale (melody (chromatic));
    std::printf ("    chromatic cluster -> %s (%.2f)\n", keyText (c).c_str(), c.confidence);
    HS_CHECK (std::isfinite (c.confidence) && c.confidence >= 0.0f && c.confidence <= 1.0f);
}

HS_TEST (qa3_autoscale_real_singing_csd)
{
    const auto dir = qaDataDir() / "csd" / "ChoralSingingDataset";
    if (! fs::exists (dir))
    {
        std::printf ("    SKIP: %s not found (set HS_QA_DATA)\n", dir.string().c_str());
        return;
    }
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
    const auto [raw, autoF1, smartF1] = evaluate ("csd_voice", hs::Mode::Voice, files);
    HS_CHECK_MSG (autoF1 >= raw - 0.005, "QA-201: auto scale correction lowers note F1 on real singing (" + std::to_string (raw) + " -> " + std::to_string (autoF1) + ")");
    HS_CHECK_MSG (smartF1 >= raw - 0.005, "Smart correction lowers note F1 on real singing");
}

HS_TEST (qa3_autoscale_real_piano_maestro)
{
    const auto dir = qaDataDir() / "maestro" / "maestro-v3.0.0";
    if (! fs::exists (dir))
    {
        std::printf ("    SKIP: %s not found (set HS_QA_DATA)\n", dir.string().c_str());
        return;
    }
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
    // Informational: since the QA-201 fix the processor applies auto correction in Voice mode only,
    // because on piano it still lowered F1 (0.724 -> 0.698 with stray-note correction).
    evaluate ("maestro_instrument", hs::Mode::Instrument, files);
}

//==============================================================================
// Out-of-tune singing: does automatic correction recover the melody the singer meant?
// The intended melodies are the real CSD note annotations (first 30 s of each of the 8 takes, with
// their accidentals). They are hummed with HumScribe's test synthesizer like an untrained singer:
// every note off by a random amount (sd 30 cents), one note in five clearly missed (50-95 cents,
// up or down), the whole take 20 cents flat, with the usual vibrato and scoops. Partly synthetic:
// the melodies and their accidentals are real, the voice and its errors are generated.
HS_TEST (qa_scale_correction_recovers_out_of_tune_singing)
{
    const auto dir = qaDataDir() / "csd" / "ChoralSingingDataset";
    if (! fs::exists (dir))
    {
        std::printf ("    SKIP: %s not found (set HS_QA_DATA)\n", dir.string().c_str());
        return;
    }

    hs::Engine engine;
    hs::Settings settings;
    settings.voice.minNoteMs = 90.0f;

    double sum[4] = {};
    int files = 0;
    std::printf ("    %-28s %5s %6s %6s %6s %6s %6s\n", "melody", "notes", "key", "Off", "Gentle", "Smart", "Strong");
    for (const char* piece : { "ER", "ND" })
        for (const char* section : { "soprano", "alto", "tenor", "bass" })
        {
            const auto lab = dir / (std::string ("CSD_") + piece + "_" + section + "_notes.lab");
            if (! fs::exists (lab))
                continue;
            std::vector<RefNote> intended;
            for (auto n : readCsdLab (lab))
                if (n.end <= 30.0)
                    intended.push_back (n);
            if (intended.size() < 8)
                continue;
            // Bass lines move up an octave so they suit a hummed range.
            if (std::string (section) == "bass" || std::string (section) == "tenor")
                for (auto& n : intended)
                    n.pitch += 12;

            hs_test::HumOptions o;
            o.seed = 7u + (uint32_t) files;
            o.detuneCents = -20.0;
            std::mt19937 rng (1000u + (uint32_t) files);
            std::normal_distribution<double> small (0.0, 30.0);
            std::uniform_real_distribution<double> unit (0.0, 1.0);
            for (size_t i = 0; i < intended.size(); ++i)
            {
                double c = std::clamp (small (rng), -45.0, 45.0);
                if (unit (rng) < 0.2)
                    c = (unit (rng) < 0.5 ? -1.0 : 1.0) * (50.0 + 45.0 * unit (rng));
                o.noteCents.push_back (c);
            }
            const double length = intended.back().end + 0.5;
            const auto audio = hs_test::synthHum (intended, 44100.0, length, o);
            const auto analysis = engine.analyze ({ audio.data(), audio.size(), 44100.0 }, hs::Mode::Voice);
            HS_CHECK (analysis.ok);
            if (! analysis.ok)
                continue;

            const auto raw = hs::Engine::decode (analysis, settings);
            const auto key = hs::detectScale (raw);
            double f1[4];
            f1[0] = hs_test::matchNotes (intended, raw, 0.05, 0).f1();
            for (int k = 0; k < 3; ++k)
            {
                hs::KeyCorrectionOptions opt;
                opt.strength = (hs::CorrectionStrength) k;
                if (const char* e = std::getenv ("HS_TUNE_LEAN"))
                    opt.leanSemitones = std::atof (e);
                if (const char* e = std::getenv ("HS_TUNE_CONF"))
                    opt.stray.minConfidence = (float) std::atof (e);
                auto notes = raw;
                hs::correctToKey (notes, key, opt, &analysis.voice);
                f1[k + 1] = hs_test::matchNotes (intended, notes, 0.05, 0).f1();
            }
            // How many decoded notes are off-key, and how many of those are wrong (no intended note
            // with that pitch at that time) but have an intended note a semitone away.
            int offKey = 0, offKeyWrong = 0, fixable = 0;
            for (const auto& n : raw)
            {
                const int degree = ((n.pitch - key.root) % 12 + 12) % 12;
                static const int major[12] = { 1,0,1,0,1,1,0,1,0,1,0,1 }, minor[12] = { 1,0,1,1,0,1,0,1,1,0,1,0 };
                const bool in = key.scale == hs::Scale::Major ? major[degree] : minor[degree];
                if (in || key.scale == hs::Scale::Chromatic)
                    continue;
                ++offKey;
                bool exact = false, near = false;
                for (const auto& r : intended)
                    if (std::abs (r.start - n.start) <= 0.05)
                    {
                        exact = exact || r.pitch == n.pitch;
                        near = near || std::abs (r.pitch - n.pitch) == 1;
                    }
                offKeyWrong += exact ? 0 : 1;
                fixable += (! exact && near) ? 1 : 0;
            }
            std::printf ("    %-28s %5zu %6s %6.3f %6.3f %6.3f %6.3f   conf %.2f, off-key %d (wrong %d, a semitone off %d)\n",
                         (std::string (piece) + " " + section).c_str(), intended.size(), keyText (key).c_str(),
                         f1[0], f1[1], f1[2], f1[3], key.confidence, offKey, offKeyWrong, fixable);
            for (int k = 0; k < 4; ++k)
                sum[k] += f1[k];
            ++files;
        }

    HS_REQUIRE (files > 0);
    std::printf ("    mean F1 against the intended melody: Off %.3f, Gentle %.3f, Smart %.3f, Strong %.3f (%d melodies)\n",
                 sum[0] / files, sum[1] / files, sum[2] / files, sum[3] / files, files);
    HS_METRIC ("offkey_f1_off", sum[0] / files);
    HS_METRIC ("offkey_f1_gentle", sum[1] / files);
    HS_METRIC ("offkey_f1_smart", sum[2] / files);
    HS_METRIC ("offkey_f1_strong", sum[3] / files);
    // Smart must recover part of the misses without the env tuning knobs set.
    if (std::getenv ("HS_TUNE_LEAN") == nullptr && std::getenv ("HS_TUNE_CONF") == nullptr)
        HS_CHECK_MSG (sum[2] > sum[0] + 0.02 * files, "Smart correction should improve out-of-tune singing");
}

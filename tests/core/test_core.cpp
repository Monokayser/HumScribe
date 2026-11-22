// Lead-owned tests: MIDI file round trip, note post-processing, resampler.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/MidiFile.h"
#include "hs/NoteOps.h"
#include "hs/Resampler.h"

using namespace hs;

static std::vector<Note> sampleNotes()
{
    return {
        { 0.000, 0.480, 60, 0.80f, 1.0f },
        { 0.500, 0.730, 62, 0.50f, 1.0f },
        { 0.750, 1.500, 64, 1.00f, 1.0f },
        { 0.750, 1.500, 67, 0.25f, 1.0f },
        { 2.000, 2.125, 72, 0.01f, 1.0f },
    };
}

HS_TEST (midi_round_trip_preserves_timing_pitch_velocity)
{
    const auto notes = sampleNotes();
    for (double bpm : { 60.0, 97.5, 120.0, 174.0 })
    {
        MidiWriteOptions options;
        options.bpm = bpm;
        const auto bytes = buildMidiFile (notes, options);

        ParsedMidi parsed;
        HS_REQUIRE (parseMidiFile (bytes.data(), bytes.size(), parsed));
        HS_CHECK (parsed.format == 0);
        HS_CHECK (parsed.ppq == 480);
        HS_CHECK_NEAR (parsed.bpm, bpm, 0.01);
        HS_REQUIRE (parsed.notes.size() == notes.size());

        // One tick at this tempo is the best possible timing resolution.
        const double tick = 60.0 / bpm / 480.0;
        for (size_t i = 0; i < notes.size(); ++i)
        {
            HS_CHECK (parsed.notes[i].pitch == notes[i].pitch);
            HS_CHECK_NEAR (parsed.notes[i].start, notes[i].start, tick);
            HS_CHECK_NEAR (parsed.notes[i].end, notes[i].end, tick);
            HS_CHECK_NEAR (parsed.notes[i].velocity, std::max (1.0f / 127.0f, notes[i].velocity), 0.5 / 127.0 + 1e-6);
        }
    }
}

HS_TEST (midi_header_is_valid_smf)
{
    const auto bytes = buildMidiFile (sampleNotes(), {});
    HS_REQUIRE (bytes.size() > 22);
    HS_CHECK (std::string (bytes.begin(), bytes.begin() + 4) == "MThd");
    HS_CHECK (std::string (bytes.begin() + 14, bytes.begin() + 18) == "MTrk");
    const uint32_t trackLength = ((uint32_t) bytes[18] << 24) | ((uint32_t) bytes[19] << 16) | ((uint32_t) bytes[20] << 8) | bytes[21];
    HS_CHECK (trackLength == bytes.size() - 22);
    // Ends with End-Of-Track.
    HS_CHECK (bytes[bytes.size() - 3] == 0xff && bytes[bytes.size() - 2] == 0x2f && bytes[bytes.size() - 1] == 0x00);
}

HS_TEST (midi_drum_channel_and_empty_input)
{
    MidiWriteOptions options;
    options.channel = 9;
    const auto bytes = buildMidiFile ({ { 0.0, 0.1, 36, 1.0f, 1.0f } }, options);
    ParsedMidi parsed;
    HS_REQUIRE (parseMidiFile (bytes.data(), bytes.size(), parsed));
    HS_CHECK (parsed.channel == 9);

    const auto empty = buildMidiFile ({}, {});
    HS_REQUIRE (parseMidiFile (empty.data(), empty.size(), parsed));
    HS_CHECK (parsed.notes.empty());

    HS_CHECK (! parseMidiFile (nullptr, 0, parsed));
    const uint8_t junk[20] = { 'n', 'o', 'p', 'e' };
    HS_CHECK (! parseMidiFile (junk, sizeof (junk), parsed));
}

HS_TEST (midi_same_pitch_back_to_back_notes_stay_separate)
{
    // Note-off must be written before the note-on that shares its tick.
    const std::vector<Note> notes = { { 0.0, 0.5, 60, 0.8f, 1.0f }, { 0.5, 1.0, 60, 0.8f, 1.0f } };
    const auto bytes = buildMidiFile (notes, {});
    ParsedMidi parsed;
    HS_REQUIRE (parseMidiFile (bytes.data(), bytes.size(), parsed));
    HS_REQUIRE (parsed.notes.size() == 2);
    HS_CHECK_NEAR (parsed.notes[0].end, 0.5, 0.002);
    HS_CHECK_NEAR (parsed.notes[1].start, 0.5, 0.002);
}

HS_TEST (quantize_snaps_to_grid_and_respects_strength)
{
    QuantizeOptions q;
    q.bpm = 120.0;   // sixteenth = 0.125 s
    q.division = 16;
    HS_CHECK_NEAR (gridSeconds (q), 0.125, 1e-9);

    std::vector<Note> notes = { { 0.03, 0.27, 60, 0.8f, 1.0f }, { 0.49, 0.70, 62, 0.8f, 1.0f } };
    auto full = notes;
    quantize (full, q);
    HS_CHECK_NEAR (full[0].start, 0.0, 1e-9);
    HS_CHECK_NEAR (full[0].end, 0.25, 1e-9);
    HS_CHECK_NEAR (full[1].start, 0.5, 1e-9);

    auto half = notes;
    q.strength = 0.5f;
    q.quantizeEnds = false;
    quantize (half, q);
    HS_CHECK_NEAR (half[0].start, 0.015, 1e-9);
    HS_CHECK_NEAR (half[0].end - half[0].start, 0.24, 1e-9);

    q.triplet = true;
    q.division = 8;
    HS_CHECK_NEAR (gridSeconds (q), 0.25 * 2.0 / 3.0, 1e-9);
}

HS_TEST (snap_to_scale_and_transpose)
{
    std::vector<Note> notes = { { 0.0, 0.2, 61, 0.8f, 1.0f }, { 0.3, 0.5, 64, 0.8f, 1.0f }, { 0.6, 0.8, 66, 0.8f, 1.0f } };
    snapToScale (notes, 0, Scale::Major);   // C major: C#->C, E stays, F#->F
    HS_CHECK (notes[0].pitch == 60);
    HS_CHECK (notes[1].pitch == 64);
    HS_CHECK (notes[2].pitch == 65);

    auto untouched = notes;
    snapToScale (untouched, 0, Scale::Chromatic);
    HS_CHECK (untouched[0].pitch == 60);

    transpose (notes, 12);
    HS_CHECK (notes[0].pitch == 72);
    transpose (notes, 100);
    HS_CHECK (notes[0].pitch == 127);
}

HS_TEST (merge_overlap_and_short_note_cleanup)
{
    std::vector<Note> notes = {
        { 0.00, 0.20, 60, 0.6f, 1.0f },
        { 0.23, 0.50, 60, 0.9f, 1.0f },   // 30 ms gap: merged
        { 0.80, 1.00, 60, 0.7f, 1.0f },   // 300 ms gap: kept separate
        { 0.10, 0.40, 64, 0.7f, 1.0f },
    };
    mergeAdjacent (notes, 0.05);
    HS_REQUIRE (notes.size() == 3);
    HS_CHECK_NEAR (notes[0].end, 0.5, 1e-9);
    HS_CHECK_NEAR (notes[0].velocity, 0.9, 1e-6);

    std::vector<Note> overlapping = { { 0.0, 1.0, 60, 0.8f, 1.0f }, { 0.5, 1.5, 60, 0.8f, 1.0f }, { 0.5, 0.9, 62, 0.8f, 1.0f } };
    removeOverlaps (overlapping);
    HS_REQUIRE (overlapping.size() == 3);
    HS_CHECK_NEAR (overlapping[0].end, 0.5, 1e-9);

    removeShort (overlapping, 0.45);
    HS_CHECK (overlapping.size() == 2);
}

HS_TEST (tempo_from_notes_recovers_grid_tempo)
{
    for (double bpm : { 90.0, 120.0, 140.0 })
    {
        std::vector<Note> notes;
        const double sixteenth = 60.0 / bpm / 4.0;
        const int pattern[] = { 0, 2, 4, 6, 8, 10, 12, 14, 16, 19, 20, 22, 24, 28, 30, 32 };
        for (int step : pattern)
            notes.push_back ({ step * sixteenth, step * sixteenth + 0.1, 60, 0.8f, 1.0f });
        const double estimate = estimateTempoFromNotes (notes);
        HS_CHECK_MSG (std::abs (estimate - bpm) < 1.5, "bpm " + std::to_string (bpm) + " estimated as " + std::to_string (estimate));
    }
    HS_CHECK (estimateTempoFromNotes ({}) == 0.0);
}

HS_TEST (resampler_preserves_tone_frequency_and_level)
{
    const double inRate = 48000.0, outRate = 22050.0, freq = 1000.0;
    std::vector<float> in ((size_t) inRate);
    for (size_t i = 0; i < in.size(); ++i)
        in[i] = 0.5f * (float) std::sin (2.0 * hs_test::kPi * freq * (double) i / inRate);

    const auto out = resample (in.data(), in.size(), inRate, outRate);
    HS_CHECK (std::abs ((long long) out.size() - 22050) <= 1);

    // Compare against the ideal tone away from the edges.
    double maxError = 0.0;
    for (size_t i = 1000; i + 1000 < out.size(); ++i)
        maxError = std::max (maxError, std::abs (out[i] - 0.5 * std::sin (2.0 * hs_test::kPi * freq * (double) i / outRate)));
    HS_METRIC ("resampler_max_error_1k", maxError);
    HS_CHECK (maxError < 0.005);
}

HS_TEST (resampler_rejects_aliasing_and_handles_edge_cases)
{
    // 15 kHz is above the 11.025 kHz output Nyquist and must be removed, not folded back.
    const double inRate = 44100.0;
    std::vector<float> in ((size_t) inRate);
    for (size_t i = 0; i < in.size(); ++i)
        in[i] = 0.5f * (float) std::sin (2.0 * hs_test::kPi * 15000.0 * (double) i / inRate);
    const auto out = resample (in.data(), in.size(), inRate, 22050.0);
    double peak = 0.0;
    for (size_t i = 500; i + 500 < out.size(); ++i)
        peak = std::max (peak, (double) std::abs (out[i]));
    HS_METRIC ("resampler_alias_peak", peak);
    HS_CHECK (peak < 0.002);

    HS_CHECK (resample (nullptr, 0, 44100.0, 22050.0).empty());
    HS_CHECK (resample (in.data(), in.size(), 44100.0, 44100.0).size() == in.size());
    HS_CHECK (resample (in.data(), 100, 22050.0, 44100.0).size() == 200);
}

static std::vector<Note> melodyFromPitches (std::initializer_list<int> pitches, double length = 0.4)
{
    std::vector<Note> notes;
    double t = 0.0;
    for (int p : pitches) { notes.push_back ({ t, t + length, p, 0.8f, 1.0f }); t += length; }
    return notes;
}

HS_TEST (detect_scale_finds_major_and_minor_keys)
{
    // C major: scale run plus a cadence that stresses C, E, G.
    auto c = melodyFromPitches ({ 60, 62, 64, 65, 67, 69, 71, 72, 67, 64, 60, 67, 60 });
    auto g = detectScale (c);
    HS_CHECK (g.root == 0 && g.scale == Scale::Major);
    HS_CHECK (g.confidence > 0.4f);

    // A natural minor: stresses A, C, E with G natural.
    auto a = melodyFromPitches ({ 57, 59, 60, 62, 64, 65, 67, 69, 64, 60, 57, 64, 57 });
    g = detectScale (a);
    HS_CHECK (g.root == 9 && g.scale == Scale::Minor);

    // Transposition invariance: the C major melody moved up to F# major.
    auto fs = c;
    transpose (fs, 6);
    g = detectScale (fs);
    HS_CHECK (g.root == 6 && g.scale == Scale::Major);
}

HS_TEST (detect_scale_needs_enough_material_and_ignores_muted_notes)
{
    HS_CHECK (detectScale ({}).scale == Scale::Chromatic);
    HS_CHECK (detectScale (melodyFromPitches ({ 60, 60, 60, 60, 60 })).scale == Scale::Chromatic);

    auto c = melodyFromPitches ({ 60, 62, 64, 65, 67, 69, 71, 72, 67, 64, 60, 67, 60 });
    for (auto& n : c) n.muted = true;
    HS_CHECK (detectScale (c).scale == Scale::Chromatic);
}

HS_TEST (stray_note_correction_keeps_intentional_accidentals)
{
    // C major with one short stray C# (a slip): it is corrected (to C or D, whichever the melody
    // uses more). The same C# held for 0.4 s is meant, and is kept.
    auto stray = melodyFromPitches ({ 60, 62, 64, 65, 67, 69, 71, 72, 67, 64, 60, 67, 60, 61, 64, 62, 60, 67, 64, 60 });
    const auto key = detectScale (stray);
    HS_REQUIRE (key.root == 0 && key.scale == Scale::Major && key.confidence >= 0.5f);
    auto held = stray;
    HS_CHECK (correctStrayNotes (held, key) == 0 && held[13].pitch == 61);
    stray[13].end = stray[13].start + 0.12;
    HS_CHECK (correctStrayNotes (stray, key) == 1);
    for (const auto& n : stray)
        HS_CHECK (n.pitch != 61);

    // A minor keeps short raised 6ths and 7ths (F#, G#: melodic and harmonic minor).
    auto minor = melodyFromPitches ({ 57, 59, 60, 62, 64, 65, 67, 69, 64, 60, 57, 64, 57, 66, 68, 69, 64, 60, 57 });
    const auto keyA = detectScale (minor);
    if (keyA.root == 9 && keyA.scale == Scale::Minor)
    {
        minor[13].end = minor[13].start + 0.12;
        minor[14].end = minor[14].start + 0.12;
        HS_CHECK (correctStrayNotes (minor, keyA) == 0 && minor[13].pitch == 66 && minor[14].pitch == 68);
    }

    // A melody that keeps using F# (a quarter of the notes) keeps every F#.
    auto lydian = melodyFromPitches ({ 60, 62, 64, 66, 67, 66, 64, 62, 60, 66, 67, 72, 66, 67, 64, 60 });
    const auto key2 = detectScale (lydian);
    const auto before = lydian;
    correctStrayNotes (lydian, key2);
    int sharpsBefore = 0, sharpsAfter = 0;
    for (const auto& n : before) sharpsBefore += n.pitch == 66;
    for (const auto& n : lydian) sharpsAfter += n.pitch == 66;
    HS_CHECK (sharpsBefore == 4 && sharpsAfter == sharpsBefore);

    // An unclear key changes nothing; muted notes are never moved.
    auto unsure = stray;
    unsure[3].pitch = 61;
    unsure[3].end = unsure[3].start + 0.12;
    ScaleGuess weak = key;
    weak.confidence = 0.3f;
    HS_CHECK (correctStrayNotes (unsure, weak) == 0);
    unsure[3].muted = true;
    HS_CHECK (correctStrayNotes (unsure, key) == 0 && unsure[3].pitch == 61);
    ScaleGuess none;
    HS_CHECK (correctStrayNotes (unsure, none) == 0);
}

HS_TEST (smart_correction_uses_where_the_note_was_sung)
{
    // C major melody; note 6 (index 5) was meant as F but sung 0.4 semitone sharp of F# (so it was
    // rounded to F#), note 12 is an F# sung squarely on pitch (meant). The pitch track says so.
    auto notes = melodyFromPitches ({ 60, 62, 64, 65, 67, 66, 67, 69, 71, 72, 67, 66, 67, 64, 62, 60 });
    VoiceAnalysis track;
    track.frameRate = 100.0;
    const size_t frames = (size_t) (notes.back().end * track.frameRate) + 10;
    track.midiPitch.assign (frames, 0.0f);
    track.voicedProb.assign (frames, 0.0f);
    for (size_t i = 0; i < notes.size(); ++i)
    {
        const double sung = notes[i].pitch + (i == 5 ? -0.4 : 0.0);
        for (size_t f = (size_t) (notes[i].start * 100.0) + 1; f < (size_t) (notes[i].end * 100.0); ++f)
        {
            track.midiPitch[f] = (float) sung;
            track.voicedProb[f] = 0.95f;
        }
    }
    ScaleGuess key;   // C major, as if detected with fair confidence
    key.root = 0;
    key.scale = Scale::Major;
    key.confidence = 0.6f;

    auto smart = notes;
    KeyCorrectionOptions o;   // Smart
    HS_CHECK (correctToKey (smart, key, o, &track) == 1);
    HS_CHECK (smart[5].pitch == 65 && smart[11].pitch == 66);

    // Without the pitch track Smart cannot tell, and does nothing to held notes.
    auto blind = notes;
    HS_CHECK (correctToKey (blind, key, o, nullptr) == 0);

    // Strong moves both; Gentle neither (they are held, not slips).
    auto strong = notes;
    o.strength = CorrectionStrength::Strong;
    HS_CHECK (correctToKey (strong, key, o, &track) == 2);
    HS_CHECK (strong[5].pitch == 65 && strong[11].pitch == 65);
    auto gentle = notes;
    o.strength = CorrectionStrength::Gentle;
    HS_CHECK (correctToKey (gentle, key, o, &track) == 0);

    // An octave shift after analysis does not confuse the evidence.
    auto shifted = notes;
    transpose (shifted, 12);
    o.strength = CorrectionStrength::Smart;
    HS_CHECK (correctToKey (shifted, key, o, &track) == 1 && shifted[5].pitch == 77);
}

HS_TEST (midi_export_skips_muted_notes_and_writes_program)
{
    std::vector<Note> notes = { { 0.0, 0.5, 60, 0.8f, 1.0f }, { 0.5, 1.0, 62, 0.8f, 1.0f, true } };
    MidiWriteOptions o;
    o.program = 73;
    const auto bytes = buildMidiFile (notes, o);
    ParsedMidi parsed;
    HS_REQUIRE (parseMidiFile (bytes.data(), bytes.size(), parsed));
    HS_REQUIRE (parsed.notes.size() == 1);
    HS_CHECK (parsed.notes[0].pitch == 60);
    bool hasProgram = false;
    for (size_t i = 0; i + 1 < bytes.size(); ++i)
        if (bytes[i] == 0xc0 && bytes[i + 1] == 73) hasProgram = true;
    HS_CHECK (hasProgram);
}

// Lead tests for the second feature round: note mute, selection MIDI files, instrument program,
// auto scale correction.
#include "PluginTestUtils.h"

#include "engine/Instruments.h"

using humscribe::SessionState;
namespace ParamID = humscribe::ParamID;

namespace
{
    hs::ParsedMidi parseFile (const juce::File& f)
    {
        juce::MemoryBlock data;
        f.loadFileAsData (data);
        hs::ParsedMidi parsed;
        parseMidiFile (static_cast<const uint8_t*> (data.getData()), data.getSize(), parsed);
        return parsed;
    }

    int programIn (const juce::File& f)
    {
        juce::MemoryBlock data;
        f.loadFileAsData (data);
        const auto* b = static_cast<const uint8_t*> (data.getData());
        for (size_t i = 0; i + 1 < data.getSize(); ++i)
            if ((b[i] & 0xf0) == 0xc0 && b[i - 1] == 0x00)
                return b[i + 1];
        return -1;
    }
}

HS_TEST (muted_notes_are_not_played)
{
    pt::Rig rig;
    auto& p = *rig.p;
    auto notes = pt::makeNotes (4, 0.25, 0.2, 60);
    notes[1].muted = true;
    notes[3].muted = true;
    p.getDocument().setNotes (notes, hs::Mode::Instrument, "test");
    pt::pump (50);
    p.startPlayback();
    rig.runFixed (48000 * 2, 512);
    p.stopPlayback();
    rig.runFixed (2048, 512);

    int ons = 0;
    for (const auto& e : rig.midi)
        if (e.on)
        {
            ++ons;
            HS_CHECK (e.pitch == notes[0].pitch || e.pitch == notes[2].pitch);
        }
    HS_CHECK (ons == 2);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

HS_TEST (muted_notes_survive_state_and_are_not_exported)
{
    pt::Rig rig;
    auto& p = *rig.p;
    auto notes = pt::makeNotes (3, 0.5, 0.4, 64);
    notes[2].muted = true;
    p.getDocument().setNotes (notes, hs::Mode::Instrument, "test");

    juce::MemoryBlock state;
    p.getStateInformation (state);
    pt::Rig other;
    other.p->setStateInformation (state.getData(), (int) state.getSize());
    pt::pump (100);
    HS_REQUIRE (other.p->getDocument().getNotes().size() == 3);
    HS_CHECK (other.p->getDocument().getNotes()[2].muted);
    HS_CHECK (! other.p->getDocument().getNotes()[0].muted);

    const auto out = pt::outputDir().getChildFile ("muted_export.mid");
    HS_REQUIRE (p.exportMidi (out).wasOk());
    HS_CHECK (parseFile (out).notes.size() == 2);
}

HS_TEST (export_carries_the_chosen_instrument_program)
{
    pt::Rig rig;
    auto& p = *rig.p;
    p.getDocument().setNotes (pt::makeNotes (3, 0.5, 0.4, 64), hs::Mode::Instrument, "test");
    for (int i = 0; i < humscribe::kNumInstruments; ++i)
    {
        pt::setParam (p, ParamID::instrument, (float) i);
        const auto out = pt::outputDir().getChildFile ("program_" + juce::String (i) + ".mid");
        HS_REQUIRE (p.exportMidi (out).wasOk());
        HS_CHECK_MSG (programIn (out) == humscribe::instrumentGmProgram ((humscribe::Instrument) i),
                      "instrument " + std::to_string (i));
    }

    // Drums never get a program change (channel 10 is the drum kit).
    p.getDocument().setNotes ({ { 0.0, 0.1, 36, 1.0f, 1.0f } }, hs::Mode::Drums, "drums");
    const auto drums = pt::outputDir().getChildFile ("program_drums.mid");
    HS_REQUIRE (p.exportMidi (drums).wasOk());
    HS_CHECK (programIn (drums) == -1);
}

HS_TEST (selection_midi_file_starts_at_its_bar_and_skips_muted)
{
    pt::Rig rig;
    auto& p = *rig.p;
    pt::setParam (p, ParamID::tempoMode, 1.0f);   // Manual
    pt::setParam (p, ParamID::tempo, 120.0f);     // bar = 2 s

    std::vector<hs::Note> chosen = { { 5.5, 6.0, 60, 0.8f, 1.0f }, { 6.0, 6.5, 62, 0.8f, 1.0f }, { 6.5, 7.0, 64, 0.8f, 1.0f, true } };
    const auto file = p.createTempMidiFileForNotes (chosen, "selection");
    HS_REQUIRE (file.existsAsFile());
    const auto parsed = parseFile (file);
    HS_REQUIRE (parsed.notes.size() == 2);
    // 5.5 s is beat 4 of bar 3 (bar starts at 4.0 s), so it lands 1.5 s into the file.
    HS_CHECK_NEAR (parsed.notes[0].start, 1.5, 0.002);
    HS_CHECK_NEAR (parsed.notes[1].start, 2.0, 0.002);

    std::vector<hs::Note> allMuted = { { 1.0, 1.5, 60, 0.8f, 1.0f, true } };
    HS_CHECK (! p.createTempMidiFileForNotes (allMuted, "x").existsAsFile());
    HS_CHECK (! p.createTempMidiFileForNotes ({}, "x").existsAsFile());
}

HS_TEST (auto_scale_detects_the_key_and_corrects_notes)
{
    if (pt::voiceEngineIsPlaceholder())
    {
        std::printf ("    SKIPPED (placeholder engine)\n");
        return;
    }

    pt::Rig rig;
    auto& p = *rig.p;
    // A C major melody with a held out-of-key note (F#4 = 66, meant) and a short slip (D#4 = 63).
    const std::vector<hs_test::RefNote> hum = {
        { 0.2, 0.6, 60 }, { 0.7, 1.1, 62 }, { 1.2, 1.6, 64 }, { 1.7, 2.1, 65 }, { 2.2, 2.6, 67 },
        { 2.7, 3.1, 69 }, { 3.2, 3.6, 71 }, { 3.7, 4.3, 72 }, { 4.4, 4.8, 66 }, { 4.9, 5.5, 67 },
        { 5.6, 6.0, 64 }, { 6.1, 6.25, 63 }, { 6.35, 7.1, 60 } };
    const auto file = pt::outputDir().getChildFile ("auto_scale.wav");
    HS_REQUIRE (pt::writeWav (file, { hs_test::synthHum (hum, 44100.0, 7.5) }, 44100.0, 32));
    p.setInputMode (humscribe::InputMode::Voice);
    pt::setParam (p, ParamID::autoScale, 0.0f);          // on by default; start from the notes as sung
    pt::setParam (p, ParamID::autoScaleStrength, 0.0f);  // Gentle: only the slip
    HS_REQUIRE (p.loadAudioFile (file).wasOk());
    HS_REQUIRE (p.startAnalysis());
    HS_REQUIRE (pt::pumpUntil ([&] { return ! p.isAnalyzing(); }, 60000));
    pt::pump (100);

    const auto detected = p.getDetectedScale();
    HS_REQUIRE (detected.valid);
    HS_CHECK (detected.root == 0 && detected.scale == (int) hs::Scale::Major);
    std::printf ("    detected root %d scale %d confidence %.2f\n", detected.root, detected.scale, detected.confidence);

    auto hasPitch = [&] (int pitch)
    {
        for (const auto& n : p.getDocument().getNotes())
            if (n.pitch == pitch)
                return true;
        return false;
    };
    HS_CHECK (hasPitch (66));            // off: both are kept as performed
    HS_CHECK (hasPitch (63));

    pt::setParam (p, ParamID::autoScale, 1.0f);
    HS_CHECK (pt::pumpUntil ([&] { return ! hasPitch (63); }, 3000));   // on: the slip moves into C major
    HS_CHECK (hasPitch (66));                                           // the held F# is meant and stays

    // Smart keeps it too (it is sung squarely on F#); Strong moves every note into the key.
    pt::setParam (p, ParamID::autoScaleStrength, 1.0f);
    pt::pump (300);
    HS_CHECK (hasPitch (66) && ! hasPitch (63));
    pt::setParam (p, ParamID::autoScaleStrength, 2.0f);
    HS_CHECK (pt::pumpUntil ([&] { return ! hasPitch (66); }, 3000));
    pt::setParam (p, ParamID::autoScaleStrength, 1.0f);
    HS_CHECK (pt::pumpUntil ([&] { return hasPitch (66); }, 3000));

    // "Use detected key" copies C major into the manual settings and turns auto off.
    p.applyDetectedScale();
    pt::pump (100);
    HS_CHECK (pt::getParam (p, ParamID::autoScale) < 0.5f);
    HS_CHECK (juce::roundToInt (pt::getParam (p, ParamID::scaleKey)) == 0);
    HS_CHECK (juce::roundToInt (pt::getParam (p, ParamID::scaleType)) == (int) hs::Scale::Major);
    HS_CHECK (pt::pumpUntil ([&] { return ! hasPitch (66); }, 3000));   // manual C major also corrects it
}

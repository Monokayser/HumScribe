// Import (formats, Unicode names, rejections), MIDI export / temp files, state persistence
// (round trip and hostile data), per-user settings, tempo and grid.
#include "PluginTestUtils.h"

using humscribe::SessionState;
namespace ParamID = humscribe::ParamID;

namespace
{
    std::vector<float> sine (int n, double sr, double hz, float amp)
    {
        std::vector<float> v ((size_t) n);
        for (int i = 0; i < n; ++i)
            v[(size_t) i] = amp * (float) std::sin (2.0 * 3.141592653589793 * hz * i / sr);
        return v;
    }

    juce::File importDir()
    {
        auto d = pt::outputDir().getChildFile ("import");
        d.createDirectory();
        return d;
    }

    bool readFileBytes (const juce::File& f, std::vector<uint8_t>& bytes)
    {
        juce::MemoryBlock mb;
        if (! f.loadFileAsData (mb))
            return false;
        bytes.assign ((const uint8_t*) mb.getData(), (const uint8_t*) mb.getData() + mb.getSize());
        return true;
    }
}

HS_TEST (import_wav_formats_rates_and_unicode_names)
{
    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;

    struct Case { const char* name; int channels; int bits; double sr; double tolerance; };
    const Case cases[] = {
        { "mono16_44k.wav", 1, 16, 44100.0, 1.0 / 32768.0 + 1e-6 },
        { "stereo_float_96k.wav", 2, 32, 96000.0, 1e-7 },
        { "stereo24_48k.wav", 2, 24, 48000.0, 1.0 / 8388608.0 + 1e-6 },
    };

    for (const auto& c : cases)
    {
        const int n = (int) (c.sr * 1.25);
        std::vector<std::vector<float>> data;
        data.push_back (sine (n, c.sr, 440.0, 0.5f));
        if (c.channels == 2)
            data.push_back (sine (n, c.sr, 660.0, 0.25f));

        const auto file = importDir().getChildFile (c.name);
        HS_REQUIRE (pt::writeWav (file, data, c.sr, c.bits));

        const auto result = p.loadAudioFile (file);
        HS_CHECK_MSG (result.wasOk(), result.getErrorMessage().toStdString());
        HS_CHECK (p.getSessionState() == SessionState::HasAudio);
        HS_CHECK (p.getAudioSourceName() == c.name);
        HS_CHECK_NEAR (p.getAudioSampleRate(), c.sr, 1e-9);
        HS_CHECK_NEAR (p.getAudioLengthSeconds(), 1.25, 1e-9);
        HS_CHECK (! p.getStatusMessage().isError);

        std::vector<float> mins, maxs;
        p.getWaveformPeaks (0.0, (double) n / c.sr, n, mins, maxs);
        double worst = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const float expected = c.channels == 1 ? data[0][(size_t) i] : (data[0][(size_t) i] + data[1][(size_t) i]) * 0.5f;
            worst = std::max (worst, (double) std::abs (maxs[(size_t) i] - expected));
        }
        HS_CHECK_MSG (worst <= c.tolerance, std::string (c.name) + " worst error " + std::to_string (worst));
    }

    // Unicode file name (German, Japanese, emoji).
    const auto unicodeName = juce::String (juce::CharPointer_UTF8 ("Gr\xc3\xbc\xc3\x9f" "e \xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88 \xf0\x9f\x8e\xb5.wav"));
    const auto unicodeFile = importDir().getChildFile (unicodeName);
    HS_REQUIRE (pt::writeWav (unicodeFile, { sine (22050, 22050.0, 300.0, 0.4f) }, 22050.0, 16));
    const auto result = p.loadAudioFile (unicodeFile);
    HS_CHECK_MSG (result.wasOk(), result.getErrorMessage().toStdString());
    HS_CHECK (p.getAudioSourceName() == unicodeName);
    HS_CHECK_NEAR (p.getAudioLengthSeconds(), 1.0, 1e-9);
    HS_CHECK (p.getSuggestedMidiName().startsWith (juce::String (juce::CharPointer_UTF8 ("Gr\xc3\xbc\xc3\x9f" "e"))));

    HS_CHECK (humscribe::HumScribeProcessor::isSupportedAudioFile (juce::File ("C:\\x\\song.WAV")));
    HS_CHECK (humscribe::HumScribeProcessor::isSupportedAudioFile (juce::File ("C:\\x\\a.mp3")));
    HS_CHECK (! humscribe::HumScribeProcessor::isSupportedAudioFile (juce::File ("C:\\x\\a.txt")));
    HS_CHECK (humscribe::HumScribeProcessor::getImportWildcard().contains ("*.flac"));
}

HS_TEST (import_rejections_have_plain_messages_and_keep_the_session)
{
    pt::Rig rig (48000.0, 512, 2);
    auto& p = *rig.p;

    const auto good = importDir().getChildFile ("keep.wav");
    HS_REQUIRE (pt::writeWav (good, { sine (24000, 48000.0, 440.0, 0.5f) }, 48000.0, 16));
    HS_REQUIRE (p.loadAudioFile (good).wasOk());

    auto expectFailure = [&] (const juce::File& f, const char* mustContain)
    {
        const int serial = p.getStatusMessage().serial;
        const auto r = p.loadAudioFile (f);
        HS_CHECK (r.failed());
        HS_CHECK_MSG (r.getErrorMessage().containsIgnoreCase (mustContain), r.getErrorMessage().toStdString());
        const auto status = p.getStatusMessage();
        HS_CHECK (status.isError && status.text == r.getErrorMessage() && status.serial > serial);
        HS_CHECK (p.getSessionState() == SessionState::HasAudio);   // previous audio kept
        HS_CHECK (p.getAudioSourceName() == "keep.wav");
        std::printf ("    rejected: %s\n", r.getErrorMessage().toRawUTF8());
    };

    expectFailure (importDir().getChildFile ("does_not_exist.wav"), "could not be found");
    expectFailure (juce::File(), "could not be found");

    const auto garbage = importDir().getChildFile ("garbage.wav");
    {
        juce::MemoryBlock mb;
        juce::Random r (42);
        for (int i = 0; i < 5000; ++i)
            mb.append (&i, 1);
        r.fillBitsRandomly (mb.getData(), mb.getSize());
        garbage.replaceWithData (mb.getData(), mb.getSize());
    }
    expectFailure (garbage, "could not be opened");

    const auto empty = importDir().getChildFile ("empty.wav");
    HS_REQUIRE (pt::writeWav (empty, { std::vector<float>() }, 44100.0, 16));
    expectFailure (empty, "no audio");

    const auto zeroBytes = importDir().getChildFile ("zero_bytes.wav");
    zeroBytes.replaceWithText ({});
    expectFailure (zeroBytes, "is empty");   // specific message since the QA-007 fix

    // 601 s at 8 kHz mono 16-bit (about 9.6 MB): over the 10-minute limit.
    const auto longFile = importDir().getChildFile ("too_long.wav");
    if (! longFile.existsAsFile() || longFile.getSize() < 9000000)
        HS_REQUIRE (pt::writeWav (longFile, { std::vector<float> ((size_t) (601 * 8000), 0.1f) }, 8000.0, 16));
    expectFailure (longFile, "10 min");
}

HS_TEST (export_midi_round_trip_pitched_and_drums)
{
    pt::Rig rig;
    auto& p = *rig.p;
    pt::setParam (p, ParamID::tempoMode, 1.0f);   // Manual
    pt::setParam (p, ParamID::tempo, 100.0f);
    HS_CHECK_NEAR (p.getEffectiveTempo(), 100.0, 1e-3);

    // No notes: a clear failure.
    const auto out = pt::outputDir().getChildFile (juce::String (juce::CharPointer_UTF8 ("export \xc3\xbc.mid")));
    auto r = p.exportMidi (out);
    HS_CHECK (r.failed() && r.getErrorMessage().containsIgnoreCase ("no notes"));
    HS_CHECK (! p.createTempMidiFile().exists());

    for (const auto kind : { hs::Mode::Voice, hs::Mode::Drums })
    {
        auto notes = pt::makeNotes (40, 0.123, 0.0917, kind == hs::Mode::Drums ? 36 : 48);
        if (kind == hs::Mode::Drums)
            for (auto& n : notes) n.pitch = (n.pitch % 2 == 0) ? 36 : 42;
        p.getDocument().setNotes (notes, kind, "test");
        const auto& docNotes = p.getDocument().getNotes();

        r = p.exportMidi (out);
        HS_REQUIRE (r.wasOk());

        std::vector<uint8_t> bytes;
        HS_REQUIRE (readFileBytes (out, bytes));
        hs::ParsedMidi parsed;
        HS_REQUIRE (hs::parseMidiFile (bytes.data(), bytes.size(), parsed));
        HS_CHECK_NEAR (parsed.bpm, 100.0, 0.01);
        HS_CHECK (parsed.channel == (kind == hs::Mode::Drums ? 9 : 0));
        HS_REQUIRE (parsed.notes.size() == docNotes.size());

        const double tick = 60.0 / (100.0 * parsed.ppq);
        int bad = 0;
        for (size_t i = 0; i < docNotes.size(); ++i)
        {
            const auto& a = docNotes[i];
            const auto& b = parsed.notes[i];
            const int expectedVelocity = juce::jlimit (1, 127, (int) std::lround (a.velocity * 127.0f));
            const int gotVelocity = (int) std::lround (b.velocity * 127.0f);
            if (a.pitch != b.pitch || std::abs (a.start - b.start) > tick || std::abs (a.end - b.end) > tick
                || expectedVelocity != gotVelocity)
                ++bad;
        }
        HS_CHECK_MSG (bad == 0, std::to_string (bad) + " notes differ");

        const auto temp = p.createTempMidiFile();
        HS_REQUIRE (temp.existsAsFile());
        HS_CHECK (temp.getParentDirectory().getFileName() == "HumScribe");
        HS_CHECK (temp.getParentDirectory().getParentDirectory() == juce::File::getSpecialLocation (juce::File::tempDirectory));
        HS_CHECK (temp.getFileName().contains (kind == hs::Mode::Drums ? "Drums" : "Melody"));
        HS_CHECK (temp.getFileName().contains ("100 BPM"));
        std::printf ("    temp file: %s\n", temp.getFileName().toRawUTF8());
        std::vector<uint8_t> tempBytes;
        HS_REQUIRE (readFileBytes (temp, tempBytes));
        hs::ParsedMidi tempParsed;
        HS_CHECK (hs::parseMidiFile (tempBytes.data(), tempBytes.size(), tempParsed) && tempParsed.notes.size() == docNotes.size());
    }

    // Destination not writable: its "folder" is a file.
    const auto blocker = pt::outputDir().getChildFile ("blocker.txt");
    blocker.replaceWithText ("x");
    r = p.exportMidi (blocker.getChildFile ("sub").getChildFile ("x.mid"));
    HS_CHECK (r.failed());
    HS_CHECK (p.getStatusMessage().isError);
    std::printf ("    unwritable: %s\n", r.getErrorMessage().toRawUTF8());
}

HS_TEST (state_round_trip_parameters_notes_kind_and_tempo)
{
    pt::Rig a;
    auto& p = *a.p;
    pt::setParam (p, ParamID::mode, 3.0f);
    pt::setParam (p, ParamID::importContent, 2.0f);
    pt::setParam (p, ParamID::sensitivity, 0.83f);
    pt::setParam (p, ParamID::minNoteMs, 150.0f);
    pt::setParam (p, ParamID::quantize, 4.0f);
    pt::setParam (p, ParamID::octave, -2.0f);
    pt::setParam (p, ParamID::tempo, 97.5f);
    pt::setParam (p, ParamID::monitor, 0.0f);
    pt::setParam (p, ParamID::previewLevel, 0.25f);

    const auto notes = pt::makeNotes (25, 0.2, 0.15, 36);
    p.getDocument().setNotes (notes, hs::Mode::Drums, "test");

    juce::MemoryBlock state;
    p.getStateInformation (state);
    HS_CHECK (state.getSize() > 100);

    pt::Rig b;
    auto& q = *b.p;
    q.setStateInformation (state.getData(), (int) state.getSize());

    for (const char* id : { ParamID::mode, ParamID::importContent, ParamID::sensitivity, ParamID::minNoteMs,
                            ParamID::quantize, ParamID::octave, ParamID::tempo, ParamID::monitor, ParamID::previewLevel })
        HS_CHECK_MSG (std::abs (pt::getParam (p, id) - pt::getParam (q, id)) < 1e-4, id);

    HS_CHECK (q.getEngineMode() == hs::Mode::Drums);
    HS_CHECK (q.getSessionState() == SessionState::HasNotes);
    HS_CHECK (q.getDocument().getKind() == hs::Mode::Drums);
    const auto& restored = q.getDocument().getNotes();
    HS_REQUIRE (restored.size() == notes.size());
    for (size_t i = 0; i < notes.size(); ++i)
    {
        HS_CHECK_NEAR (restored[i].start, notes[i].start, 1e-5);
        HS_CHECK_NEAR (restored[i].end, notes[i].end, 1e-5);
        HS_CHECK (restored[i].pitch == notes[i].pitch);
        HS_CHECK_NEAR (restored[i].velocity, notes[i].velocity, 1e-3);
    }
    HS_CHECK (! q.getDocument().canUndo());

    // State fetched from another thread (some hosts do this) is identical.
    juce::MemoryBlock fromThread;
    pt::pump (50);   // let the document change message refresh the off-thread copy
    std::thread t ([&] { q.getStateInformation (fromThread); });
    t.join();
    juce::MemoryBlock onMessage;
    q.getStateInformation (onMessage);
    HS_CHECK (fromThread == onMessage);
}

HS_TEST (state_tolerates_hostile_data)
{
    pt::Rig rig;
    auto& p = *rig.p;
    p.getDocument().setNotes (pt::makeNotes (5, 0.3, 0.2, 60), hs::Mode::Voice, "test");

    juce::MemoryBlock good;
    p.getStateInformation (good);

    auto expectUnchanged = [&] (const void* data, int size, const char* what)
    {
        p.setStateInformation (data, size);
        HS_CHECK_MSG (p.getDocument().getNotes().size() == 5, what);
        HS_CHECK_MSG (std::isfinite (pt::getParam (p, ParamID::sensitivity)), what);
    };

    expectUnchanged (nullptr, 100, "null");
    expectUnchanged (good.getData(), 0, "zero size");
    expectUnchanged (good.getData(), -5, "negative size");
    expectUnchanged (good.getData(), (int) good.getSize() / 2, "truncated");
    expectUnchanged (good.getData(), 7, "header only");

    juce::Random random (99);
    for (int i = 0; i < 200; ++i)
    {
        juce::MemoryBlock junk ((size_t) random.nextInt ({ 1, 4096 }));
        random.fillBitsRandomly (junk.getData(), junk.getSize());
        if (i % 2 == 0 && junk.getSize() > 8)
        {
            // Valid magic number with a lying length field.
            const juce::uint32 magic = 0x21324356;
            std::memcpy (junk.getData(), &magic, 4);
        }
        expectUnchanged (junk.getData(), (int) junk.getSize(), "random");
    }

    juce::MemoryBlock foreign;
    juce::AudioProcessor::copyXmlToBinary (juce::XmlElement ("SomethingElse"), foreign);
    expectUnchanged (foreign.getData(), (int) foreign.getSize(), "foreign tag");

    // A future version with junk values and unknown fields: valid values load, bad ones are ignored.
    auto xml = juce::parseXML (
        "<HumScribeState version=\"99\" detectedTempo=\"1e999\" newThing=\"x\">"
        "<HumScribe><PARAM id=\"sensitivity\" value=\"0.9\"/><PARAM id=\"minNoteMs\" value=\"abc\"/>"
        "<PARAM id=\"octave\" value=\"nan\"/><PARAM id=\"tempo\" value=\"1e999\"/><PARAM id=\"quantize\" value=\"99\"/>"
        "<PARAM id=\"unknown\" value=\"1\"/><PARAM value=\"1\"/></HumScribe>"
        "<NOTES kind=\"7\" data=\"0.5 0.1 200 9 9;x y z;1 2 60 0.5 1;-1 nan 64 0.5;\"/><EXTRA/></HumScribeState>");
    HS_REQUIRE (xml != nullptr);
    const float minNoteBefore = pt::getParam (p, ParamID::minNoteMs);
    juce::MemoryBlock future;
    juce::AudioProcessor::copyXmlToBinary (*xml, future);
    p.setStateInformation (future.getData(), (int) future.getSize());

    HS_CHECK_NEAR (pt::getParam (p, ParamID::sensitivity), 0.9, 1e-3);
    HS_CHECK_NEAR (pt::getParam (p, ParamID::minNoteMs), minNoteBefore, 1e-4);
    HS_CHECK (std::isfinite (pt::getParam (p, ParamID::octave)));
    HS_CHECK (pt::getParam (p, ParamID::tempo) <= 240.0f);
    HS_CHECK (pt::getParam (p, ParamID::quantize) <= 6.0f);
    HS_CHECK (p.getDetectedTempo() == 0.0);
    for (const auto& n : p.getDocument().getNotes())
        HS_CHECK (n.pitch >= 0 && n.pitch <= 127 && n.end > n.start && std::isfinite (n.start));
    HS_CHECK (p.getSessionState() == (p.getDocument().isEmpty() ? SessionState::Empty : SessionState::HasNotes));

    // A state without notes gives an empty session.
    auto noNotes = juce::parseXML ("<HumScribeState version=\"1\"/>");
    juce::MemoryBlock nn;
    juce::AudioProcessor::copyXmlToBinary (*noNotes, nn);
    p.setStateInformation (nn.getData(), (int) nn.getSize());
    HS_CHECK (p.getSessionState() == SessionState::Empty);
}

HS_TEST (state_restored_off_the_message_thread_is_applied_by_the_timer)
{
    pt::Rig a;
    a.p->getDocument().setNotes (pt::makeNotes (8, 0.25, 0.2, 60), hs::Mode::Voice, "test");
    juce::MemoryBlock state;
    a.p->getStateInformation (state);

    pt::Rig b;
    std::thread t ([&] { b.p->setStateInformation (state.getData(), (int) state.getSize()); });
    t.join();
    HS_CHECK (pt::pumpUntil ([&] { return b.p->getDocument().getNotes().size() == 8; }, 2000));
    HS_CHECK (b.p->getSessionState() == SessionState::HasNotes);
}

HS_TEST (user_settings_first_run_and_ui_preferences)
{
    const auto dir = pt::outputDir().getChildFile ("settings");
    dir.getChildFile ("HumScribe.settings").deleteFile();

    {
        pt::Rig a;
        pt::Rig b;   // a second instance shares the same settings
        HS_CHECK (a.p->isFirstRun());
        a.p->markFirstRunDone();
        HS_CHECK (! a.p->isFirstRun());
        HS_CHECK (! b.p->isFirstRun());

        a.p->setUiPreference ("advancedOpen", true);
        a.p->setUiPreference ("width", 1123);
        a.p->setUiPreference ("zoom", 1.5);
        a.p->setUiPreference ("name", juce::String (juce::CharPointer_UTF8 ("caf\xc3\xa9")));
        HS_CHECK ((bool) b.p->getUiPreference ("advancedOpen", false));
        HS_CHECK ((int) b.p->getUiPreference ("width", 0) == 1123);
        HS_CHECK_NEAR ((double) b.p->getUiPreference ("zoom", 0.0), 1.5, 1e-9);
        HS_CHECK (b.p->getUiPreference ("missing", 42).equals (42));
        HS_CHECK (b.p->getUiPreference ("name", "").toString() == juce::String (juce::CharPointer_UTF8 ("caf\xc3\xa9")));
    }

    // Survives all instances being destroyed (written to disk), and lives outside the project state.
    HS_CHECK (dir.getChildFile ("HumScribe.settings").existsAsFile());
    pt::Rig c;
    HS_CHECK (! c.p->isFirstRun());
    HS_CHECK ((int) c.p->getUiPreference ("width", 0) == 1123);
    juce::MemoryBlock state;
    c.p->getStateInformation (state);
    HS_CHECK (! state.toString().contains ("advancedOpen"));
}

HS_TEST (tempo_effective_host_manual_detected_and_grid)
{
    struct FakePlayHead : juce::AudioPlayHead
    {
        double bpm = 133.0;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setBpm (bpm);
            return info;
        }
    };

    pt::Rig rig;
    auto& p = *rig.p;
    HS_CHECK (! p.hasHostTempo());
    HS_CHECK_NEAR (p.getEffectiveTempo(), 120.0, 1e-9);   // nothing known yet
    HS_CHECK_NEAR (p.getGridSeconds(), 0.125, 1e-9);      // Off -> 1/16 at 120

    FakePlayHead head;
    p.setPlayHead (&head);
    rig.runFixed (512, 512);
    HS_CHECK (p.hasHostTempo());
    HS_CHECK_NEAR (p.getEffectiveTempo(), 133.0, 1e-9);

    pt::setParam (p, ParamID::quantize, 2.0f);   // 1/8
    HS_CHECK_NEAR (p.getGridSeconds(), 60.0 / 133.0 / 2.0, 1e-9);
    pt::setParam (p, ParamID::quantize, 3.0f);   // 1/8 triplet
    HS_CHECK_NEAR (p.getGridSeconds(), 60.0 / 133.0 / 3.0, 1e-9);

    pt::setParam (p, ParamID::tempoMode, 1.0f);
    pt::setParam (p, ParamID::tempo, 90.0f);
    HS_CHECK_NEAR (p.getEffectiveTempo(), 90.0, 1e-3);

    p.setPlayHead (nullptr);
    rig.runFixed (512, 512);
    HS_CHECK (! p.hasHostTempo());

    // quantizeNotes on a subset moves only those notes onto the grid.
    pt::setParam (p, ParamID::quantize, 4.0f);   // 1/16 at 90 BPM
    pt::setParam (p, ParamID::quantizeStrength, 1.0f);
    std::vector<hs::Note> notes { { 0.11, 0.4, 60, 0.8f, 1.0f }, { 1.03, 1.3, 62, 0.8f, 1.0f } };
    p.getDocument().setNotes (notes, hs::Mode::Voice, "test");
    const std::vector<int> onlySecond { 1 };
    p.quantizeNotes (&onlySecond);
    const double grid = 60.0 / 90.0 / 4.0;
    const auto& q = p.getDocument().getNotes();
    HS_CHECK_NEAR (q[0].start, 0.11, 1e-9);
    HS_CHECK_NEAR (std::fmod (q[1].start + 1e-9, grid), 0.0, 1e-6);
    HS_CHECK (p.getDocument().getUndoName() == "Quantize");
    p.quantizeNotes();
    HS_CHECK_NEAR (std::fmod (p.getDocument().getNotes()[0].start + 1e-9, grid), 0.0, 1e-6);
}

// Independent QA pass 3 (feature round 2): mute, preview instruments, selected notes out
// (copy / cut / paste / Windows clipboard / selection MIDI file), auto scale, the host-audio hint,
// bus pairings, and the editor at its smallest size. Uses the REAL processor and editor headlessly;
// keyboard and mouse input is synthetic and goes straight to the components (no OS, no host).
//
// NOTE: qa3_clipboard_* write to the real Windows clipboard of the machine running the tests.
#include "PluginTestUtils.h"
#include "PluginEditor.h"

#include "engine/Instruments.h"

#include <cstdlib>
#include <filesystem>
#include <string>

using namespace humscribe;

namespace qa3
{
struct ClipboardFiles
{
    bool opened = false;
    bool hasDrop = false;
    std::vector<std::wstring> files;
    int preferredEffect = -1;
};
ClipboardFiles readClipboardFiles();
bool putClipboardText (const std::wstring& text);
}

namespace
{
juce::File qa3Out()
{
    auto d = pt::outputDir().getChildFile ("qa3");
    d.createDirectory();
    return d;
}

/** Same JUCE shutdown ordering workaround as tests/plugin/qa_ui.cpp (editor statics, QA-103). */
void editorInit()
{
    pt::initJuce();
    static const bool registered = []
    {
        {
            HumScribeProcessor warm;
            std::unique_ptr<juce::AudioProcessorEditor> ed (warm.createEditor());
            const auto img = ed->createComponentSnapshot (ed->getLocalBounds());
            juce::ignoreUnused (img);
        }
        pt::pump (20);
        if (std::getenv ("HS_QA_NO_ATEXIT_SHUTDOWN") == nullptr)
            std::atexit ([] { juce::shutdownJuce_GUI(); });
        return true;
    }();
    juce::ignoreUnused (registered);
}

struct EditorRig
{
    HumScribeProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> base;
    HumScribeEditor* ed = nullptr;

    explicit EditorRig (double sr = 48000.0)
    {
        editorInit();
        p.setRateAndBufferSizeDetails (sr, 512);
        p.prepareToPlay (sr, 512);
        base.reset (p.createEditor());
        ed = dynamic_cast<HumScribeEditor*> (base.get());
        HS_REQUIRE (ed != nullptr);
        ed->setSetupGuideVisible (false);
        ed->setSize (1200, 720);
        settle();
    }

    ~EditorRig()
    {
        base.reset();
        p.releaseResources();
        pt::pump (0);
    }

    void settle()
    {
        pt::pump (30);
        p.getDocument().dispatchPendingMessages();
        p.dispatchPendingMessages();
        ed->refreshNow();
    }

    ui::PianoRoll& roll() { return ed->getPianoRoll(); }
    const std::vector<hs::Note>& notes() { return p.getDocument().getNotes(); }

    bool key (int code, int mods = 0)
    {
        const bool used = roll().keyPressed (juce::KeyPress (code, juce::ModifierKeys (mods), 0));
        settle();
        return used;
    }
    bool ctrl (char c) { return key (c, juce::ModifierKeys::commandModifier); }
};

hs::Note note (double s, double e, int pitch, float vel = 0.8f, bool muted = false)
{
    hs::Note n;
    n.start = s; n.end = e; n.pitch = pitch; n.velocity = vel; n.muted = muted;
    return n;
}

bool sameNotes (const std::vector<hs::Note>& a, const std::vector<hs::Note>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::abs (a[i].start - b[i].start) > 1e-9 || std::abs (a[i].end - b[i].end) > 1e-9 || a[i].pitch != b[i].pitch
            || a[i].muted != b[i].muted)
            return false;
    return true;
}

hs::ParsedMidi parseFile (const juce::File& f)
{
    juce::MemoryBlock data;
    f.loadFileAsData (data);
    hs::ParsedMidi parsed;
    hs::parseMidiFile (static_cast<const uint8_t*> (data.getData()), data.getSize(), parsed);
    return parsed;
}

int programIn (const juce::File& f)
{
    juce::MemoryBlock data;
    f.loadFileAsData (data);
    const auto* b = static_cast<const uint8_t*> (data.getData());
    for (size_t i = 1; i + 1 < data.getSize(); ++i)
        if ((b[i] & 0xf0) == 0xc0 && b[i - 1] == 0x00)
            return b[i + 1];
    return -1;
}

int channelOfFirstNoteOn (const juce::File& f)
{
    juce::MemoryBlock data;
    f.loadFileAsData (data);
    const auto* b = static_cast<const uint8_t*> (data.getData());
    for (size_t i = 1; i + 2 < data.getSize(); ++i)
        if ((b[i] & 0xf0) == 0x90 && b[i + 2] > 0 && b[i + 1] < 128)
            return (b[i] & 0x0f) + 1;
    return -1;
}

double rms (const std::vector<float>& x, size_t from, size_t to)
{
    to = std::min (to, x.size());
    if (to <= from) return 0.0;
    double s = 0.0;
    for (size_t i = from; i < to; ++i) s += (double) x[i] * x[i];
    return std::sqrt (s / (double) (to - from));
}

bool writePng (juce::Component& c, const juce::String& name)
{
    const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    const auto f = qa3Out().getChildFile (name + ".png");
    f.deleteFile();
    juce::FileOutputStream out (f);
    return out.openedOk() && juce::PNGImageFormat().writeImageToStream (img, out);
}

bool analyseSyntheticHum (HumScribeProcessor& p, const juce::String& name)
{
    // C major line with one long F#; the same material the authors use, generated independently.
    const std::vector<hs_test::RefNote> hum = {
        { 0.2, 0.6, 60 }, { 0.7, 1.1, 62 }, { 1.2, 1.6, 64 }, { 1.7, 2.1, 65 }, { 2.2, 2.6, 67 },
        { 2.7, 3.1, 69 }, { 3.2, 3.6, 71 }, { 3.7, 4.3, 72 }, { 4.4, 4.8, 66 }, { 4.9, 5.5, 67 },
        { 5.6, 6.0, 64 }, { 6.1, 6.9, 60 } };
    const auto file = qa3Out().getChildFile (name + ".wav");
    if (! pt::writeWav (file, { hs_test::synthHum (hum, 44100.0, 7.3) }, 44100.0, 32))
        return false;
    p.setInputMode (InputMode::Voice);
    if (! p.loadAudioFile (file).wasOk() || ! p.startAnalysis())
        return false;
    return pt::pumpUntil ([&] { return ! p.isAnalyzing() && p.getSessionState() == SessionState::HasNotes; }, 60000);
}
} // namespace

//==============================================================================
// Mute
//==============================================================================
HS_TEST (qa3_mute_key_m_toggles_and_is_undoable)
{
    EditorRig r;
    r.p.getDocument().setNotes ({ note (1.0, 1.4, 60), note (1.5, 1.9, 62), note (2.0, 2.4, 64), note (2.5, 2.9, 65) },
                                hs::Mode::Voice, "test");
    r.settle();

    r.roll().setSelection ({ 0, 1 });
    HS_CHECK (r.key ('M'));
    HS_CHECK (r.notes()[0].muted && r.notes()[1].muted && ! r.notes()[2].muted);
    HS_CHECK_MSG (r.p.getDocument().getUndoName() == "Mute notes", r.p.getDocument().getUndoName().toStdString());
    HS_CHECK (r.roll().getSelection().size() == 2);   // selection kept

    // Mixed selection (one muted, one not): M mutes both; M again unmutes both.
    r.roll().setSelection ({ 1, 2 });
    HS_CHECK (r.key ('m'));
    HS_CHECK (r.notes()[1].muted && r.notes()[2].muted);
    HS_CHECK (r.key ('M'));
    HS_CHECK (! r.notes()[1].muted && ! r.notes()[2].muted && r.notes()[0].muted);

    // Undo / redo walk the mute history.
    HS_CHECK (r.p.getDocument().undo()); r.settle();
    HS_CHECK (r.notes()[1].muted && r.notes()[2].muted);
    HS_CHECK (r.p.getDocument().undo()); r.settle();
    HS_CHECK (r.notes()[1].muted && ! r.notes()[2].muted);
    HS_CHECK (r.p.getDocument().redo()); r.settle();
    HS_CHECK (r.notes()[1].muted && r.notes()[2].muted);

    // Shift+M / Ctrl+M must not mute (M only without modifiers); no selection: M is not consumed.
    r.roll().setSelection ({ 3 });
    r.key ('M', juce::ModifierKeys::shiftModifier);
    HS_CHECK (! r.notes()[3].muted);
    r.roll().clearSelection();
    HS_CHECK (! r.key ('M'));

    // Muted notes: not in the export and not in the selection MIDI file.
    const auto out = qa3Out().getChildFile ("mute_export.mid");
    HS_REQUIRE (r.p.exportMidi (out).wasOk());
    const auto parsed = parseFile (out);
    int expected = 0;
    for (const auto& n : r.notes()) expected += n.muted ? 0 : 1;
    HS_CHECK_MSG ((int) parsed.notes.size() == expected, std::to_string (parsed.notes.size()) + " vs " + std::to_string (expected));

    // All notes muted: export still succeeds or explains; playback plays nothing.
    r.roll().selectAll();
    r.key ('M');
    bool allMuted = true;
    for (const auto& n : r.notes()) allMuted = allMuted && n.muted;
    HS_CHECK (allMuted);
    const auto out2 = qa3Out().getChildFile ("mute_all_export.mid");
    const auto res = r.p.exportMidi (out2);
    std::printf ("    export with every note muted: %s \"%s\"\n", res.wasOk() ? "ok" : "failed", res.getErrorMessage().toRawUTF8());
    if (res.wasOk())
        std::printf ("    exported file has %zu notes\n", parseFile (out2).notes.size());
    HS_CHECK (writePng (*r.ed, "mute_all_muted"));
}

HS_TEST (qa3_mute_during_playback_ends_the_sounding_note)
{
    pt::Rig rig;
    auto& p = *rig.p;
    pt::setParam (p, ParamID::instrument, (float) Instrument::Piano);
    auto notes = std::vector<hs::Note> { note (0.1, 3.0, 60), note (0.1, 3.0, 64) };
    p.getDocument().setNotes (notes, hs::Mode::Instrument, "test");
    pt::pump (50);
    p.startPlayback();
    rig.runFixed (48000, 512);   // 1 s: both notes sounding
    int ons = 0;
    for (const auto& e : rig.midi) ons += e.on ? 1 : 0;
    HS_CHECK (ons == 2);

    notes[0].muted = true;   // what PianoRoll::toggleMuteSelection does
    p.getDocument().setNotes (notes, "Mute note");
    pt::pump (50);
    const auto mutedAt = rig.position;
    rig.runFixed (48000, 512);
    juce::int64 offAt = -1;
    for (const auto& e : rig.midi)
        if (! e.on && e.pitch == 60 && e.pos >= mutedAt) { offAt = e.pos; break; }
    HS_CHECK_MSG (offAt >= 0, "muting a sounding note sends its note-off");
    if (offAt >= 0)
    {
        std::printf ("    note-off %lld samples after the mute reached the processor\n", (long long) (offAt - mutedAt));
        HS_CHECK (offAt - mutedAt <= 1024);
    }
    // the other note keeps sounding until its end
    bool otherOff = false;
    for (const auto& e : rig.midi) otherOff = otherOff || (! e.on && e.pitch == 64 && e.pos < (juce::int64) (2.9 * 48000));
    HS_CHECK (! otherOff);

    // Unmute while playing: the note is NOT restarted mid-way (documented behaviour of NotePlayer)?
    notes[0].muted = false;
    p.getDocument().setNotes (notes, "Unmute note");
    pt::pump (50);
    const auto unmutedAt = rig.position;
    rig.runFixed (24000, 512);
    bool restarted = false;
    for (const auto& e : rig.midi) restarted = restarted || (e.on && e.pitch == 60 && e.pos >= unmutedAt);
    std::printf ("    unmuting mid-note restarts it: %s\n", restarted ? "yes" : "no (it plays again from its next start)");

    p.stopPlayback();
    rig.runFixed (4096, 512);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

HS_TEST (qa3_all_notes_mute_button_mid_playback)
{
    // The toolbar "mute all notes" button flips ParamID::playNotes. Measure what is still heard
    // and what MIDI still goes to the host after it is pressed during a long note.
    pt::Rig rig;
    auto& p = *rig.p;
    pt::setParam (p, ParamID::instrument, (float) Instrument::Violin);   // sustaining sound
    p.getDocument().setNotes ({ note (0.1, 4.0, 60), note (2.0, 2.5, 67) }, hs::Mode::Instrument, "test");
    pt::pump (1500);   // let the sample bank load (not needed for violin, harmless)
    std::vector<float> out;
    p.startPlayback();
    rig.runFixed (48000, 512, nullptr, &out);   // 1 s
    const double before = rms (out, 38400, 48000);
    const size_t muteAt = out.size();
    pt::setParam (p, ParamID::playNotes, 0.0f);
    rig.runFixed (48000 * 2, 512, nullptr, &out);   // to 3 s
    const double after200 = rms (out, muteAt + 9600, muteAt + 19200);       // 0.2 .. 0.4 s after
    const double afterLate = rms (out, muteAt + 4 * 9600, muteAt + 6 * 9600); // 0.8 .. 1.2 s after
    std::printf ("    preview RMS before %.4f, 0.2-0.4 s after mute %.4f, 0.8-1.2 s after %.4f\n", before, after200, afterLate);
    HS_CHECK (before > 1.0e-3);

    // Reference: the same note simply ending (note-off) at the moment of the mute. Muting may leave
    // the instrument's natural release tail, but no more than a normal note-off does. (The first
    // version of this check demanded < 1 % after 0.2 s, which a violin's own release does not meet;
    // changed after the fix in 77246ff, see QA-203 in the report.)
    double refAfter200 = 0.0;
    {
        pt::Rig ref;
        pt::setParam (*ref.p, ParamID::instrument, (float) Instrument::Violin);
        ref.p->getDocument().setNotes ({ note (0.1, (double) muteAt / 48000.0, 60) }, hs::Mode::Instrument, "ref");
        pt::pump (50);
        std::vector<float> refOut;
        ref.p->startPlayback();
        ref.runFixed (48000 * 2, 512, nullptr, &refOut);
        refAfter200 = rms (refOut, muteAt + 9600, muteAt + 19200);
    }
    std::printf ("    normal note-off at the same moment: RMS 0.2-0.4 s after %.4f\n", refAfter200);
    HS_CHECK_MSG (after200 <= refAfter200 * 1.5 + 1.0e-4, "QA-203: notes already sounding keep playing after 'mute all notes'");
    HS_CHECK_MSG (afterLate < before * 0.01, "QA-203: notes already sounding keep playing after 'mute all notes'");

    bool midiAfter = false;
    for (const auto& e : rig.midi) midiAfter = midiAfter || (e.on && e.pos >= (juce::int64) muteAt);
    std::printf ("    MIDI note-ons still sent to the host while all notes are muted: %s\n", midiAfter ? "yes" : "no");
    HS_CHECK_MSG (! midiAfter, "QA-203: note-ons still go to the host while all notes are muted");
    p.stopPlayback();
    rig.runFixed (4096, 512);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

HS_TEST (qa3_recording_mute_mid_playback_click)
{
    // Muting / unmuting the recording (playAudio) while it plays: is the cut faded or a step?
    pt::Rig rig;
    auto& p = *rig.p;
    std::vector<float> sine ((size_t) (48000 * 3));
    for (size_t i = 0; i < sine.size(); ++i)
        sine[i] = 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * (double) i / 48000.0);
    const auto wav = qa3Out().getChildFile ("sine220.wav");
    HS_REQUIRE (pt::writeWav (wav, { sine }, 48000.0, 32));
    HS_REQUIRE (p.loadAudioFile (wav).wasOk());
    pt::setParam (p, ParamID::playNotes, 0.0f);
    pt::pump (100);

    std::vector<float> out;
    p.startPlayback();
    rig.runFixed (24000, 480, nullptr, &out);
    // advance block by block until the last output sample is near a peak, then mute
    for (int i = 0; i < 200 && std::abs (out.back()) < 0.4f; ++i)
        rig.runFixed (37, 37, nullptr, &out);
    const size_t at = out.size();
    pt::setParam (p, ParamID::playAudio, 0.0f);
    rig.runFixed (9600, 480, nullptr, &out);
    float baseline = 0.0f;
    for (size_t i = 1000; i < 20000; ++i) baseline = std::max (baseline, std::abs (out[i] - out[i - 1]));
    float step = 0.0f;
    for (size_t i = at; i < at + 64 && i < out.size(); ++i) step = std::max (step, std::abs (out[i] - out[i - 1]));
    std::printf ("    muting the recording mid-play: last sample %.3f, largest step %.3f (normal max step %.4f)\n",
                 out[at - 1], step, baseline);
    HS_CHECK_MSG (step < baseline * 4.0f, "QA-204: muting the recording during playback cuts it without a fade (click)");

    // unmute again
    for (int i = 0; i < 200 && std::abs (out.back()) > 0.01f; ++i)
        rig.runFixed (37, 37, nullptr, &out);
    const size_t at2 = out.size();
    pt::setParam (p, ParamID::playAudio, 1.0f);
    rig.runFixed (4800, 480, nullptr, &out);
    float step2 = 0.0f;
    for (size_t i = at2; i < at2 + 64 && i < out.size(); ++i) step2 = std::max (step2, std::abs (out[i] - out[i - 1]));
    std::printf ("    unmuting mid-play: largest step %.3f\n", step2);
    p.stopPlayback();
    rig.runFixed (4800, 480);
}

HS_TEST (qa3_redetect_replaces_muted_notes_and_undo_restores_them)
{
    if (pt::voiceEngineIsPlaceholder())
        return;
    EditorRig r (44100.0);
    HS_REQUIRE (analyseSyntheticHum (r.p, "redetect_hum"));
    r.settle();
    const auto n0 = r.notes().size();
    HS_REQUIRE (n0 >= 4);
    r.roll().setSelection ({ 0, 2 });
    r.key ('M');
    HS_CHECK (r.notes()[0].muted && r.notes()[2].muted);
    const auto mutedNotes = r.notes();

    pt::setParam (r.p, ParamID::sensitivity, 0.6f);   // re-detect
    HS_CHECK (pt::pumpUntil ([&] {
        r.p.getDocument().dispatchPendingMessages();
        for (const auto& n : r.notes()) if (n.muted) return false;
        return true; }, 5000));
    std::printf ("    after re-detect: %zu notes, undo name \"%s\"\n", r.notes().size(), r.p.getDocument().getUndoName().toRawUTF8());
    HS_CHECK (r.p.getDocument().undo());
    r.settle();
    HS_CHECK (sameNotes (r.notes(), mutedNotes));
    // State round trip of the restored mute flags.
    juce::MemoryBlock state;
    r.p.getStateInformation (state);
    HumScribeProcessor other;
    other.setStateInformation (state.getData(), (int) state.getSize());
    pt::pump (100);
    other.getDocument().dispatchPendingMessages();
    HS_CHECK (other.getDocument().getNotes().size() == mutedNotes.size()
              && other.getDocument().getNotes()[0].muted && other.getDocument().getNotes()[2].muted);
}

//==============================================================================
// Copy / cut / paste, Windows clipboard, selection MIDI file
//==============================================================================
HS_TEST (qa3_clipboard_copy_puts_a_midi_file_on_the_windows_clipboard)
{
    EditorRig r;
    pt::setParam (r.p, ParamID::tempoMode, 1.0f);
    pt::setParam (r.p, ParamID::tempo, 120.0f);                        // bar = 2 s
    pt::setParam (r.p, ParamID::instrument, (float) Instrument::Flute); // GM 73
    r.p.getDocument().setNotes ({ note (1.0, 1.4, 60), note (2.5, 2.9, 62, 0.5f), note (3.0, 3.5, 64, 0.9f), note (4.0, 4.4, 65) },
                                hs::Mode::Voice, "test");
    r.settle();

    // Empty selection: Ctrl+C changes nothing.
    HS_REQUIRE (qa3::putClipboardText (L"qa3 marker"));
    r.roll().clearSelection();
    r.ctrl ('C');
    auto clip = qa3::readClipboardFiles();
    HS_CHECK (clip.opened && ! clip.hasDrop);

    r.roll().setSelection ({ 1, 2 });
    HS_CHECK (r.ctrl ('C'));
    clip = qa3::readClipboardFiles();
    HS_REQUIRE (clip.opened);
    HS_CHECK_MSG (clip.hasDrop, "CF_HDROP present after Ctrl+C");
    HS_REQUIRE (clip.files.size() == 1);
    const juce::File f (juce::String (clip.files[0].c_str()));
    std::printf ("    clipboard file: %s (%lld bytes), preferred effect %d\n", f.getFullPathName().toRawUTF8(),
                 (long long) f.getSize(), clip.preferredEffect);
    HS_CHECK (f.existsAsFile() && f.hasFileExtension ("mid"));
    HS_CHECK (clip.preferredEffect == 1);   // DROPEFFECT_COPY: pasting never moves our temp file
    const auto parsed = parseFile (f);
    HS_REQUIRE (parsed.notes.size() == 2);
    // first copied note at 2.5 s = beat 2 of bar 2 (bar starts at 2.0 s) -> 0.5 s into the file
    HS_CHECK_NEAR (parsed.notes[0].start, 0.5, 0.002);
    HS_CHECK_NEAR (parsed.notes[1].start, 1.0, 0.002);
    HS_CHECK (parsed.notes[0].pitch == 62 && parsed.notes[1].pitch == 64);
    HS_CHECK (programIn (f) == 73);
    HS_CHECK (channelOfFirstNoteOn (f) == 1);
    // Leave a known clipboard for the PowerShell check run after this suite.
    qa3::putClipboardText (L"");
    r.ctrl ('C');
}

HS_TEST (qa3_paste_at_playhead_twice_and_cut)
{
    EditorRig r;
    pt::setParam (r.p, ParamID::tempoMode, 1.0f);
    pt::setParam (r.p, ParamID::tempo, 120.0f);
    pt::setParam (r.p, ParamID::quantize, 0.0f);   // Off -> grid 1/16 = 0.125 s
    r.p.getDocument().setNotes ({ note (1.0, 1.4, 60), note (1.5, 1.9, 62), note (2.0, 2.4, 64), note (2.5, 2.9, 65) },
                                hs::Mode::Voice, "test");
    r.settle();
    r.roll().setSelection ({ 1, 2 });
    r.ctrl ('C');

    // The playhead can only be placed inside the timeline (here: up to the last note end, 2.9 s).
    r.p.setPlayheadSeconds (2.42);
    r.settle();
    HS_CHECK (r.ctrl ('V'));
    HS_REQUIRE (r.notes().size() == 6);
    const auto sel = r.roll().getSelectedNotes();
    HS_REQUIRE (sel.size() == 2);
    std::printf ("    pasted at %.4f and %.4f (playhead 2.42, grid %.4f)\n", sel[0].start, sel[1].start, r.p.getGridSeconds());
    HS_CHECK_NEAR (sel[0].start, 2.375, 1e-6);
    HS_CHECK_NEAR (sel[1].start, 2.875, 1e-6);
    HS_CHECK (sel[0].pitch == 62 && sel[1].pitch == 64);

    // Paste again at the same playhead: exact duplicates on top of the first paste.
    HS_CHECK (r.ctrl ('V'));
    std::printf ("    after a second paste at the same playhead: %zu notes\n", r.notes().size());
    int dup = 0;
    for (size_t i = 0; i < r.notes().size(); ++i)
        for (size_t j = i + 1; j < r.notes().size(); ++j)
            if (r.notes()[i].pitch == r.notes()[j].pitch && std::abs (r.notes()[i].start - r.notes()[j].start) < 1e-9)
                ++dup;
    std::printf ("    exact duplicate notes in the document: %d\n", dup);

    // What a DAW receives for stacked duplicates, and whether playback leaves anything stuck.
    const auto out = qa3Out().getChildFile ("paste_twice.mid");
    HS_REQUIRE (r.p.exportMidi (out).wasOk());
    std::printf ("    exported notes: %zu (document %zu)\n", parseFile (out).notes.size(), r.notes().size());

    // Undo both pastes, then cut.
    HS_CHECK (r.p.getDocument().undo()); r.settle();
    HS_CHECK (r.p.getDocument().undo()); r.settle();
    HS_CHECK (r.notes().size() == 4);
    r.roll().setSelection ({ 0 });
    HS_CHECK (r.ctrl ('X'));
    HS_CHECK (r.notes().size() == 3 && r.notes()[0].pitch == 62);
    r.p.setPlayheadSeconds (0.0);
    r.settle();
    HS_CHECK (r.ctrl ('V'));
    HS_CHECK (r.notes().size() == 4 && r.notes()[0].pitch == 60 && std::abs (r.notes()[0].start) < 1e-9);
    HS_CHECK (r.p.getDocument().undo()); r.settle();
    HS_CHECK (r.p.getDocument().undo()); r.settle();
    HS_CHECK (r.notes().size() == 4 && r.notes()[0].pitch == 60 && std::abs (r.notes()[0].start - 1.0) < 1e-9);
}

HS_TEST (qa3_paste_duplicates_play_without_stuck_notes)
{
    pt::Rig rig;
    auto& p = *rig.p;
    // Two identical stacked notes (what pasting twice at one playhead produces) plus an overlap.
    p.getDocument().setNotes ({ note (0.1, 0.6, 60), note (0.1, 0.6, 60), note (0.3, 0.9, 60) }, hs::Mode::Voice, "test");
    pt::pump (50);
    p.startPlayback();
    rig.runFixed (48000, 512);
    p.stopPlayback();
    rig.runFixed (2048, 512);
    int ons = 0, offs = 0;
    for (const auto& e : rig.midi) (e.on ? ons : offs)++;
    std::printf ("    stacked duplicates: %d note-ons, %d note-offs, stuck %d\n", ons, offs, pt::countStuckNotes (rig.midi));
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

HS_TEST (qa3_paste_between_drums_and_pitched)
{
    EditorRig r;
    // Copy three drum hits (kick, snare, closed hat).
    r.p.getDocument().setNotes ({ note (0.5, 0.6, 36), note (1.0, 1.1, 38), note (1.5, 1.6, 42) }, hs::Mode::Drums, "drums");
    r.settle();
    r.roll().selectAll();
    r.ctrl ('C');

    // Paste them into a melody.
    r.p.getDocument().setNotes ({ note (0.5, 1.0, 64), note (1.0, 1.5, 67) }, hs::Mode::Voice, "melody");
    r.settle();
    r.p.setPlayheadSeconds (2.0);
    r.settle();
    const auto before = r.notes().size();
    r.ctrl ('V');
    std::printf ("    drum hits pasted into a Voice document: %zu -> %zu notes, kind %d\n", before, r.notes().size(),
                 (int) r.p.getDocument().getKind());
    int drumPitches = 0;
    for (const auto& n : r.notes()) drumPitches += (n.pitch == 36 || n.pitch == 38 || n.pitch == 42) ? 1 : 0;
    std::printf ("    melody now contains %d notes at the drum pitches C2 / D2 / F#2\n", drumPitches);
    HS_CHECK (writePng (*r.ed, "paste_drums_into_melody"));
    HS_CHECK_MSG (drumPitches == 0, "QA-202: drum hits pasted into a melody become low pitched notes (no warning, no conversion)");

    // And a melody into a drum document.
    r.roll().setSelection ({ 0, 1 });
    r.p.getDocument().setNotes ({ note (0.5, 1.0, 64), note (1.0, 1.5, 67) }, hs::Mode::Voice, "melody2");
    r.settle();
    r.roll().selectAll();
    r.ctrl ('C');
    r.p.getDocument().setNotes ({ note (0.5, 0.6, 36), note (1.0, 1.1, 38) }, hs::Mode::Drums, "drums2");
    r.settle();
    r.p.setPlayheadSeconds (2.0);
    r.settle();
    r.ctrl ('V');
    std::printf ("    melody pasted into drums: %zu notes, pitches:", r.notes().size());
    for (const auto& n : r.notes()) std::printf (" %d", n.pitch);
    std::printf ("\n");
    HS_CHECK (writePng (*r.ed, "paste_melody_into_drums"));
    const auto out = qa3Out().getChildFile ("paste_melody_into_drums.mid");
    HS_REQUIRE (r.p.exportMidi (out).wasOk());
    std::printf ("    exported on channel %d with pitches:", channelOfFirstNoteOn (out));
    for (const auto& n : parseFile (out).notes) std::printf (" %d", n.pitch);
    std::printf ("\n");
}

HS_TEST (qa3_copy_muted_only_selection)
{
    EditorRig r;
    r.p.getDocument().setNotes ({ note (1.0, 1.4, 60, 0.8f, true), note (2.0, 2.4, 62) }, hs::Mode::Voice, "test");
    r.settle();
    juce::String hint;
    r.roll().onHint = [&] (const juce::String& h) { hint = h; };
    r.p.clearStatusMessage();
    r.roll().setSelection ({ 0 });
    r.ctrl ('C');
    const auto status = r.p.getStatusMessage();
    std::printf ("    hint: \"%s\"\n    status: \"%s\" (error %d)\n", hint.toRawUTF8(), status.text.toRawUTF8(), (int) status.isError);
    HS_CHECK_MSG (! (hint.contains ("copied") && status.isError), "QA-206: copying only muted notes reports 'copied' and an error at once");
    // Toolbar "Drag notes" is enabled for a muted-only selection although it cannot drag anything.
}

HS_TEST (qa3_selection_file_shift_and_drums)
{
    pt::Rig rig;
    auto& p = *rig.p;
    pt::setParam (p, ParamID::tempoMode, 1.0f);
    pt::setParam (p, ParamID::tempo, 90.0f);   // bar = 2.6667 s
    const double bar = 240.0 / 90.0;
    // first selected note just before bar 3 (floating-point edge) and one exactly on bar 2
    {
        const auto f = p.createTempMidiFileForNotes ({ note (2.0 * bar - 1e-7, 2.0 * bar + 0.3, 60), note (2.0 * bar + 0.5, 2.0 * bar + 0.9, 62) }, "edge");
        HS_REQUIRE (f.existsAsFile());
        const auto parsed = parseFile (f);
        HS_REQUIRE (parsed.notes.size() == 2);
        std::printf ("    first note just before a bar line lands at %.6f s in the file\n", parsed.notes[0].start);
        HS_CHECK (parsed.notes[0].start < 0.001 || std::abs (parsed.notes[0].start - bar) < 0.001);
    }
    {
        const auto f = p.createTempMidiFileForNotes ({ note (bar, bar + 0.3, 60) }, "onbar");
        HS_REQUIRE (f.existsAsFile());
        HS_CHECK_NEAR (parseFile (f).notes[0].start, 0.0, 0.002);
    }
    // drums: channel 10, no program change
    p.getDocument().setNotes ({ note (0.5, 0.6, 36), note (1.0, 1.1, 38) }, hs::Mode::Drums, "drums");
    {
        const auto f = p.createTempMidiFileForNotes (p.getDocument().getNotes(), "drums");
        HS_REQUIRE (f.existsAsFile());
        HS_CHECK (channelOfFirstNoteOn (f) == 10);
        HS_CHECK (programIn (f) == -1);
    }
    // name collision: the same suffix twice gives a valid file each time
    const auto a = p.createTempMidiFileForNotes ({ note (0.0, 0.5, 60) }, "same");
    const auto b = p.createTempMidiFileForNotes ({ note (0.0, 0.5, 61) }, "same");
    HS_CHECK (a.existsAsFile() && b.existsAsFile());
    HS_CHECK (parseFile (b).notes.size() == 1 && parseFile (b).notes[0].pitch == 61);
}

//==============================================================================
// Instruments through the processor
//==============================================================================
HS_TEST (qa3_instrument_switching_mid_playback_is_clean)
{
    pt::Rig rig;
    auto& p = *rig.p;
    pt::pump (2000);   // background decode of the piano samples
    std::vector<hs::Note> notes;
    for (int i = 0; i < 24; ++i)
        for (int k = 0; k < 4; ++k)
            notes.push_back (note (0.1 + 0.25 * i, 0.1 + 0.25 * i + 0.6, 36 + (i * 7 + k * 4) % 60, 0.3f + 0.025f * (float) i));
    p.getDocument().setNotes (notes, hs::Mode::Instrument, "chords");
    pt::pump (50);

    std::vector<float> out;
    p.startPlayback();
    int inst = 0;
    double worstUs = 0.0, sumUs = 0.0;
    int blocks = 0;
    for (int chunk = 0; chunk < 33; ++chunk)
    {
        pt::setParam (p, ParamID::instrument, (float) (inst++ % kNumInstruments));
        for (int b = 0; b < 19; ++b)   // ~0.2 s
        {
            const auto t0 = std::chrono::steady_clock::now();
            rig.processOne (512, nullptr, &out);
            const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
            worstUs = std::max (worstUs, us); sumUs += us; ++blocks;
        }
    }
    p.stopPlayback();
    rig.runFixed (48000 * 5, 512, nullptr, &out);   // tails: piano up to several seconds

    bool finite = true;
    float peak = 0.0f, maxStep = 0.0f;
    for (size_t i = 0; i < out.size(); ++i)
    {
        finite = finite && std::isfinite (out[i]);
        peak = std::max (peak, std::abs (out[i]));
        if (i > 0) maxStep = std::max (maxStep, std::abs (out[i] - out[i - 1]));
    }
    const double tail = rms (out, out.size() - 24000, out.size());
    std::printf ("    switching every 0.2 s: peak %.3f, max sample step %.3f, final 0.5 s RMS %.2e, block mean %.1f us, max %.1f us (512 @ 48k = 10667 us)\n",
                 peak, maxStep, tail, sumUs / blocks, worstUs);
    HS_CHECK (finite);
    HS_CHECK (peak < 1.5f);
    HS_CHECK (tail < 1.0e-4);
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

HS_TEST (qa3_instrument_cpu_per_sound_16_note_chords)
{
    pt::Rig rig;
    auto& p = *rig.p;
    pt::pump (2000);
    std::vector<hs::Note> notes;
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 16; ++k)
            notes.push_back (note (0.05 + 0.5 * i, 0.05 + 0.5 * i + 0.45, 40 + k * 3, 0.8f));
    p.getDocument().setNotes (notes, hs::Mode::Instrument, "chords16");
    pt::pump (50);
    for (int inst = 0; inst < kNumInstruments; ++inst)
    {
        pt::setParam (p, ParamID::instrument, (float) inst);
        p.setPlayheadSeconds (0.0);
        pt::pump (10);
        p.startPlayback();
        double sum = 0.0, worst = 0.0;
        int blocks = 0;
        std::vector<float> out;
        for (int b = 0; b < 375; ++b)   // 4 s
        {
            const auto t0 = std::chrono::steady_clock::now();
            rig.processOne (512, nullptr, &out);
            const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
            sum += us; worst = std::max (worst, us); ++blocks;
        }
        p.stopPlayback();
        rig.runFixed (48000 * 3, 512);
        float peak = 0.0f;
        for (float v : out) peak = std::max (peak, std::abs (v));
        std::printf ("    %-15s 16-note chords: mean %.1f us, max %.1f us per 512-sample block, peak %.3f\n",
                     instrumentName ((Instrument) inst), sum / blocks, worst, peak);
        HS_CHECK (worst < 10667.0 * 0.5);
    }
    HS_CHECK (pt::countStuckNotes (rig.midi) == 0);
}

//==============================================================================
// Auto scale through the processor
//==============================================================================
HS_TEST (qa3_use_detected_key_is_one_undo_step)
{
    if (pt::voiceEngineIsPlaceholder())
        return;
    EditorRig r (44100.0);
    HS_REQUIRE (analyseSyntheticHum (r.p, "usekey_hum"));
    r.settle();
    const auto raw = r.notes();
    const auto d = r.p.getDetectedScale();
    HS_REQUIRE (d.valid);
    r.p.applyDetectedScale();
    HS_CHECK (pt::pumpUntil ([&] { r.p.getDocument().dispatchPendingMessages(); return ! sameNotes (r.notes(), raw); }, 5000));
    pt::pump (500);   // any further debounced re-detects
    r.settle();
    const auto corrected = r.notes();
    HS_CHECK (r.p.getDocument().undo());
    r.settle();
    std::printf ("    one undo after 'Use detected key' gives back the uncorrected notes: %s\n",
                 sameNotes (r.notes(), raw) ? "yes" : "no");
    HS_CHECK (sameNotes (r.notes(), raw));
    juce::ignoreUnused (corrected);

    // The Advanced panel shows the detected key; render it at the smallest window for review.
    r.ed->setAdvancedOpen (true);
    r.ed->setSize (820, 540);
    pt::setParam (r.p, ParamID::autoScale, 1.0f);
    pt::pump (300);
    r.settle();
    HS_CHECK (writePng (*r.ed, "advanced_autoscale_min_size"));
    r.ed->setSize (1200, 720);
    r.settle();
    HS_CHECK (writePng (*r.ed, "advanced_autoscale_1200"));

    // The whole Advanced panel content (it scrolls), at the panel width of the smallest window.
    std::function<juce::Viewport* (juce::Component&)> findViewport = [&] (juce::Component& c) -> juce::Viewport*
    {
        for (auto* ch : c.getChildren())
        {
            if (auto* v = dynamic_cast<juce::Viewport*> (ch))
                if (v->getViewedComponent() != nullptr && v->getViewedComponent()->getHeight() > 400)
                    return v;
            if (auto* found = findViewport (*ch))
                return found;
        }
        return nullptr;
    };
    for (bool autoOn : { true, false })
    {
        pt::setParam (r.p, ParamID::autoScale, autoOn ? 1.0f : 0.0f);
        pt::pump (300);
        r.settle();
        if (auto* vp = findViewport (*r.ed))
            HS_CHECK (writePng (*vp->getViewedComponent(), autoOn ? "advanced_content_auto_on" : "advanced_content_auto_off"));
        else
            HS_CHECK_MSG (false, "Advanced panel viewport not found");
    }
}

HS_TEST (qa3_new_parameters_survive_state)
{
    pt::Rig rig;
    auto& p = *rig.p;
    pt::setParam (p, ParamID::instrument, (float) Instrument::Harmonium);
    pt::setParam (p, ParamID::autoScale, 1.0f);
    pt::setParam (p, ParamID::playAudio, 0.0f);
    pt::setParam (p, ParamID::playNotes, 0.0f);
    juce::MemoryBlock state;
    p.getStateInformation (state);
    pt::Rig other;
    other.p->setStateInformation (state.getData(), (int) state.getSize());
    pt::pump (50);
    HS_CHECK (juce::roundToInt (pt::getParam (*other.p, ParamID::instrument)) == (int) Instrument::Harmonium);
    HS_CHECK (pt::getParam (*other.p, ParamID::autoScale) > 0.5f);
    HS_CHECK (pt::getParam (*other.p, ParamID::playAudio) < 0.5f);
    HS_CHECK (pt::getParam (*other.p, ParamID::playNotes) < 0.5f);
}

//==============================================================================
// Host audio hint, bus pairings
//==============================================================================
HS_TEST (qa3_waiting_for_host_audio_hint_in_the_editor)
{
    EditorRig r;
    r.p.startRecording();
    pt::pump (1000);
    r.settle();
    const auto text = r.ed->getStatusText();
    std::printf ("    status while the host sends nothing: \"%s\"\n", text.toRawUTF8());
    HS_CHECK_MSG (text.containsIgnoreCase ("waiting for audio"), text.toStdString());
    HS_CHECK (writePng (*r.ed, "waiting_for_host_audio"));

    // The host starts processing: the hint goes away.
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < 60; ++i)
    {
        buffer.clear();
        for (int s = 0; s < 512; ++s) buffer.setSample (0, s, 0.2f * std::sin (0.05f * (float) (i * 512 + s)));
        r.p.processBlock (buffer, midi);
        pt::pump (10);
    }
    r.settle();
    std::printf ("    status once audio arrives: \"%s\"\n", r.ed->getStatusText().toRawUTF8());
    HS_CHECK (! r.p.isWaitingForHostAudio());
    HS_CHECK (! r.ed->getStatusText().containsIgnoreCase ("waiting for audio"));

    // The host stops in the middle of the take (transport stopped): hint comes back.
    pt::pump (800);
    r.settle();
    HS_CHECK (r.p.isWaitingForHostAudio());
    r.p.stopRecording();
    r.settle();
    std::printf ("    status after stopping that take: \"%s\"\n", r.ed->getStatusText().toRawUTF8());
    HS_CHECK (r.p.hasAudio());
}

HS_TEST (qa3_bus_pairings_record_and_play)
{
    struct Pair { int in, out; };
    for (auto pr : { Pair { 1, 1 }, Pair { 1, 2 }, Pair { 2, 1 }, Pair { 2, 2 } })
    {
        pt::initJuce();
        HumScribeProcessor p;
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (pr.in == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo());
        layout.outputBuses.add (pr.out == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo());
        HS_REQUIRE (p.setBusesLayout (layout));
        p.setRateAndBufferSizeDetails (44100.0, 256);
        p.prepareToPlay (44100.0, 256);
        const int ch = std::max (pr.in, pr.out);
        juce::AudioBuffer<float> buffer (ch, 256);
        juce::MidiBuffer midi;
        p.startRecording();
        for (int b = 0; b < 200; ++b)
        {
            buffer.clear();
            for (int c = 0; c < pr.in; ++c)
                for (int s = 0; s < 256; ++s)
                    buffer.setSample (c, s, 0.3f * std::sin (2.0f * 3.14159265f * 330.0f * (float) (b * 256 + s) / 44100.0f));
            p.processBlock (buffer, midi);
        }
        p.stopRecording();
        pt::pump (100);
        std::printf ("    %d in / %d out: recorded %.2f s, accepted %d\n", pr.in, pr.out, p.getAudioLengthSeconds(), 1);
        HS_CHECK (p.hasAudio() && p.getAudioLengthSeconds() > 1.0);
        p.releaseResources();
    }
    // Layouts that must be refused (no input / surround).
    HumScribeProcessor p;
    juce::AudioProcessor::BusesLayout none;
    none.inputBuses.add (juce::AudioChannelSet::disabled());
    none.outputBuses.add (juce::AudioChannelSet::stereo());
    std::printf ("    disabled input + stereo out supported: %d\n", (int) p.checkBusesLayoutSupported (none));
    juce::AudioProcessor::BusesLayout surround;
    surround.inputBuses.add (juce::AudioChannelSet::create5point1());
    surround.outputBuses.add (juce::AudioChannelSet::create5point1());
    HS_CHECK (! p.checkBusesLayoutSupported (surround));
}

//==============================================================================
// Editor at its smallest size: toolbar controls visible, inside, not overlapping
//==============================================================================
HS_TEST (qa3_toolbar_at_smallest_size)
{
    EditorRig r;
    auto notes = std::vector<hs::Note> { note (0.5, 1.0, 60), note (1.0, 1.5, 62, 0.8f, true), note (1.5, 2.0, 64),
                                         note (2.0, 3.0, 67, 0.8f, true), note (3.0, 3.5, 65) };
    r.p.getDocument().setNotes (notes, hs::Mode::Voice, "test");
    r.settle();
    r.roll().setSelection ({ 0, 1 });
    r.settle();

    struct Size { int w, h; bool adv; const char* name; };
    for (auto sz : { Size { 820, 540, true, "min_adv" }, Size { 820, 540, false, "min" }, Size { 980, 640, true, "default_adv" },
                     Size { 1600, 1000, false, "max" } })
    {
        r.ed->setAdvancedOpen (sz.adv);
        r.ed->setSize (sz.w, sz.h);
        r.settle();
        // The note toolbar row is the row holding the "mute all notes" button.
        juce::Component* muteAll = nullptr;
        for (auto* c : r.ed->getChildren())
            if (c->getTitle().endsWith ("the notes"))
                muteAll = c;
        HS_REQUIRE (muteAll != nullptr);
        const int rowY = muteAll->getBounds().getCentreY();
        std::vector<juce::Component*> tool;
        for (auto* c : r.ed->getChildren())
        {
            if (! c->isVisible() || c == &r.roll() || c->getHeight() > 60)
                continue;
            if (std::abs (c->getBounds().getCentreY() - rowY) < 20)
                tool.push_back (c);
        }
        int rightmost = 0;
        for (auto* c : tool) rightmost = std::max (rightmost, c->getRight());
        std::printf ("    %s: rightmost toolbar control ends at x=%d, piano-roll panel ends at x=%d\n", sz.name, rightmost,
                     r.roll().getRight());
        int overlaps = 0, outside = 0;
        for (size_t i = 0; i < tool.size(); ++i)
        {
            if (! r.ed->getLocalBounds().contains (tool[i]->getBounds())) ++outside;
            for (size_t j = i + 1; j < tool.size(); ++j)
                if (tool[i]->getBounds().intersects (tool[j]->getBounds()))
                {
                    ++overlaps;
                    std::printf ("      overlap: \"%s\" %s and \"%s\" %s\n", tool[i]->getTitle().toRawUTF8(),
                                 tool[i]->getBounds().toString().toRawUTF8(), tool[j]->getTitle().toRawUTF8(),
                                 tool[j]->getBounds().toString().toRawUTF8());
                }
        }
        juce::String names;
        for (auto* c : tool)
        {
            names << c->getTitle();
            if (auto* b = dynamic_cast<juce::Button*> (c)) names << "[" << b->getButtonText() << "]";
            names << " " << c->getBounds().toString() << "; ";
        }
        std::printf ("    %s (%dx%d): %zu toolbar controls, %d overlapping pairs, %d outside: %s\n", sz.name, sz.w, sz.h,
                     tool.size(), overlaps, outside, names.toRawUTF8());
        HS_CHECK (overlaps == 0 && outside == 0);
        HS_CHECK_MSG (rightmost <= r.roll().getRight(), "QA-209: the input meter sticks out of the piano-roll panel");
        HS_CHECK (writePng (*r.ed, juce::String ("toolbar_") + sz.name));
    }
}

HS_TEST (qa3_paste_after_the_last_note_is_possible)
{
    // QA-205: the playhead is clamped to the timeline (audio length or last note end), so the
    // clipboard can never be pasted after the end of the take to continue a phrase.
    EditorRig r;
    pt::setParam (r.p, ParamID::tempoMode, 1.0f);
    pt::setParam (r.p, ParamID::tempo, 120.0f);
    r.p.getDocument().setNotes ({ note (0.5, 1.0, 60), note (1.0, 1.5, 62), note (1.5, 1.9, 64) }, hs::Mode::Voice, "test");
    r.settle();
    r.roll().selectAll();
    r.ctrl ('C');
    r.p.setPlayheadSeconds (2.0);   // the next bar, as a user would click it on the ruler
    r.settle();
    std::printf ("    playhead requested 2.0 s, got %.3f s (timeline %.3f s)\n", r.p.getPlayheadSeconds(), r.p.getTimelineLengthSeconds());
    r.ctrl ('V');
    const auto sel = r.roll().getSelectedNotes();
    HS_REQUIRE (! sel.empty());
    std::printf ("    pasted phrase starts at %.3f s (the original ends at 1.9 s)\n", sel[0].start);
    HS_CHECK_MSG (sel[0].start >= 1.9 - 1e-9, "QA-205: paste cannot go after the last note; it overlaps the original");
}

HS_TEST (qa3_instrument_peak_levels_by_chord_size)
{
    // Output peak of the preview (default level 70 %) for 1, 4, 8 and 16-note chords at full velocity.
    pt::Rig rig;
    auto& p = *rig.p;
    pt::pump (2000);
    float worst8 = 0.0f;
    for (int size : { 1, 4, 8, 16 })
    {
        std::vector<hs::Note> notes;
        for (int k = 0; k < size; ++k)
            notes.push_back (note (0.05, 1.5, 48 + k * 3, 1.0f));
        p.getDocument().setNotes (notes, hs::Mode::Instrument, "chord");
        pt::pump (50);
        std::printf ("    %2d-note chord, velocity 1.0, peak:", size);
        for (int inst = 0; inst < kNumInstruments; ++inst)
        {
            pt::setParam (p, ParamID::instrument, (float) inst);
            p.setPlayheadSeconds (0.0);
            pt::pump (10);
            std::vector<float> out;
            p.startPlayback();
            rig.runFixed (48000, 512, nullptr, &out);
            p.stopPlayback();
            rig.runFixed (48000 * 3, 512);
            float peak = 0.0f;
            for (float v : out) peak = std::max (peak, std::abs (v));
            std::printf (" %s %.2f;", instrumentName ((Instrument) inst), peak);
            if (size <= 8) worst8 = std::max (worst8, peak);
        }
        std::printf ("\n");
    }
    HS_CHECK_MSG (worst8 <= 1.0f, "QA-210: an 8-note chord at full velocity goes over 0 dBFS at the default preview level");
}

HS_TEST (qa3_toolbar_mute_buttons_send_change_gestures)
{
    // QA-207: a host records a parameter change made in the plugin UI as a user gesture only when it
    // is wrapped in begin/endChangeGesture. Click the two new mute buttons and count the gestures.
    struct Counter : juce::AudioProcessorListener
    {
        int begins = 0, ends = 0, changes = 0;
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++changes; }
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override { ++begins; }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override { ++ends; }
    } counter;

    EditorRig r;
    r.p.addListener (&counter);
    std::vector<juce::Button*> clicked;
    std::function<void (juce::Component&)> visit = [&] (juce::Component& c)
    {
        for (auto* ch : c.getChildren())
        {
            if (auto* b = dynamic_cast<juce::Button*> (ch))
                if (b->getTitle() == "Mute the notes" || b->getTitle() == "Mute the recording")
                    clicked.push_back (b);
            visit (*ch);
        }
    };
    visit (*r.ed);
    HS_REQUIRE (clicked.size() == 2);
    for (auto* b : clicked)
        b->triggerClick();
    r.settle();
    std::printf ("    2 mute clicks: %d parameter changes, %d gesture begins, %d gesture ends\n", counter.changes, counter.begins, counter.ends);
    HS_CHECK (counter.changes >= 2);
    HS_CHECK_MSG (counter.begins >= 2 && counter.ends >= 2, "QA-207: mute buttons change parameters without a change gesture");
    r.p.removeListener (&counter);
}

HS_TEST (qa3_export_with_every_note_muted_explains)
{
    // QA-211: with every note muted, Export MIDI writes an empty file and reports success, while an
    // empty document gets "There are no notes to export yet".
    pt::Rig rig;
    auto& p = *rig.p;
    p.getDocument().setNotes ({ note (0.5, 1.0, 60, 0.8f, true), note (1.0, 1.5, 62, 0.8f, true) }, hs::Mode::Voice, "test");
    pt::pump (20);
    p.clearStatusMessage();
    const auto out = qa3Out().getChildFile ("all_muted.mid");
    out.deleteFile();
    const auto res = p.exportMidi (out);
    std::printf ("    exportMidi: %s; file %s (%zu notes); status \"%s\"\n", res.wasOk() ? "ok" : "failed",
                 out.existsAsFile() ? "written" : "not written", out.existsAsFile() ? parseFile (out).notes.size() : (size_t) 0,
                 p.getStatusMessage().text.toRawUTF8());
    const auto dragFile = p.createTempMidiFile();
    std::printf ("    drag-out file: %s (%zu notes)\n", dragFile.getFullPathName().toRawUTF8(),
                 dragFile.existsAsFile() ? parseFile (dragFile).notes.size() : (size_t) 0);
    HS_CHECK_MSG (! res.wasOk(), "QA-211: exporting only muted notes silently writes an empty MIDI file");
}

HS_TEST (full_screen_button_in_plugin_mode_grows_and_restores)
{
    // Inside a DAW the editor grows to fill its screen and goes back afterwards; the full-screen size
    // is never saved as the normal window size. (Standalone kiosk mode is not run in tests: it would
    // take over the desktop.)
    EditorRig r;
    r.ed->setSize (1000, 650);
    r.settle();
    const auto before = r.ed->getBounds();
    HS_CHECK (! r.ed->isFullScreen());

    r.ed->setFullScreen (true);
    r.settle();
    std::printf ("    full screen: %dx%d (was %dx%d)\n", r.ed->getWidth(), r.ed->getHeight(), before.getWidth(), before.getHeight());
    HS_CHECK (r.ed->isFullScreen());
    HS_CHECK (r.ed->getWidth() >= before.getWidth() && r.ed->getHeight() >= before.getHeight());
    for (int i = 0; i < 40; ++i)   // longer than the 20-tick size-save countdown
    {
        pt::pump (35);
        r.settle();
    }

    r.ed->setFullScreen (false);
    r.settle();
    HS_CHECK (! r.ed->isFullScreen());
    HS_CHECK (r.ed->getWidth() == before.getWidth() && r.ed->getHeight() == before.getHeight());
    const int savedW = (int) r.p.getUiPreference ("windowWidth", 0);
    HS_CHECK (savedW == 0 || savedW <= before.getWidth());

    // F11 toggles too.
    HS_CHECK (r.ed->keyPressed (juce::KeyPress (juce::KeyPress::F11Key)));
    HS_CHECK (r.ed->isFullScreen());
    HS_CHECK (r.ed->keyPressed (juce::KeyPress (juce::KeyPress::F11Key)));
    HS_CHECK (! r.ed->isFullScreen());
}

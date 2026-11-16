// Independent QA, pass 2: the finished editor, driven headlessly with the REAL processor.
//
// * qa_ui_every_visible_control_is_bound: walks the component tree in every mode, with and
//   without the Advanced panel, at the minimum, default and maximum sizes. Every visible button
//   must have an action (onClick / drag-out) or move a parameter when toggled; every visible
//   slider and combo box must move a parameter (or have a value callback). Also checks for
//   placeholder text, controls without an accessible name, controls outside their parent and
//   overlapping interactive controls.
// * qa_ui_real_workflow_through_the_editor: import -> Analyze (step button) -> notes in the
//   piano roll -> synthetic mouse edits in the piano roll (double-click adds, drag transposes)
//   -> Undo button -> export, rendering PNGs of real results (IDMT drums and CSD singing when
//   HS_QA_DATA is set, synthetic audio otherwise) to <test output>/plugin/qa_ui/.
// Synthetic mouse events go straight to the component; this is not a real mouse, OS or host.
#include "PluginTestUtils.h"
#include "PluginEditor.h"

#include <cstdlib>
#include <filesystem>
#include <regex>
#include <set>
#include <typeinfo>

using namespace humscribe;

namespace
{
juce::File uiOut()
{
    auto d = pt::outputDir().getChildFile ("qa_ui");
    d.createDirectory();
    return d;
}

void collect (juce::Component& c, std::vector<juce::Component*>& out)
{
    for (auto* ch : c.getChildren())
    {
        out.push_back (ch);
        collect (*ch, out);
    }
}

bool showing (juce::Component* c, juce::Component* root)
{
    for (auto* p = c; p != nullptr && p != root; p = p->getParentComponent())
        if (! p->isVisible())
            return false;
    return c->getWidth() > 0 && c->getHeight() > 0;
}

juce::String typeName (juce::Component* c)
{
    juce::String t (typeid (*c).name());
    return t.fromLastOccurrenceOf (":", false, false).fromLastOccurrenceOf (" ", false, false);
}

juce::String label (juce::Component* c)
{
    juce::String s = c->getTitle();
    if (auto* b = dynamic_cast<juce::Button*> (c))
        s << " | " << b->getButtonText() << " | " << b->getName();
    if (auto* t = dynamic_cast<juce::SettableTooltipClient*> (c))
        s << " | " << t->getTooltip();
    if (auto* p = c->getParentComponent())
        s << " | parent " << typeName (p) << " " << p->getTitle();
    return s;
}

std::vector<float> paramValues (HumScribeProcessor& p)
{
    std::vector<float> v;
    for (auto* prm : p.getParameters())
        v.push_back (prm->getValue());
    return v;
}

void settle (HumScribeEditor& ed, HumScribeProcessor& p)
{
    pt::pump (30);
    p.getDocument().dispatchPendingMessages();
    p.dispatchPendingMessages();
    ed.refreshNow();
}

bool writePng (juce::Component& c, const juce::String& name, float scale = 1.0f)
{
    const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, scale);
    const auto f = uiOut().getChildFile (name + ".png");
    f.deleteFile();
    juce::FileOutputStream out (f);
    return out.openedOk() && juce::PNGImageFormat().writeImageToStream (img, out);
}

juce::MouseEvent mouse (juce::Component& c, juce::Point<float> pos, juce::Point<float> downPos, int clicks, bool dragged)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (src, pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f,
                             juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                             juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY,
                             &c, &c, now, downPos, now, clicks, dragged);
}

/** pt::initJuce() keeps JUCE alive in a function-local static, so JUCE is shut down during static
    teardown, AFTER function-local statics that JUCE itself creates later (first font / editor use)
    have already been destroyed. With an editor created, that ends the run with
    STATUS_HEAP_CORRUPTION. Registering the shutdown with atexit after the first editor exists runs
    it before those statics are destroyed, which is the order the real app and plugin use. */
void editorTestsInit()
{
    pt::initJuce();
    static const bool registered = []
    {
        {
            HumScribeProcessor warm;
            std::unique_ptr<juce::AudioProcessorEditor> ed (warm.createEditor());
            const auto img = ed->createComponentSnapshot (ed->getLocalBounds());   // fonts, glyph caches
            juce::ignoreUnused (img);
        }
        pt::pump (20);
        if (std::getenv ("HS_QA_NO_ATEXIT_SHUTDOWN") == nullptr)
            std::atexit ([] { juce::shutdownJuce_GUI(); });
        return true;
    }();
    juce::ignoreUnused (registered);
}

std::filesystem::path qaData()
{
    if (const char* e = std::getenv ("HS_QA_DATA"))
        return e;
    return {};
}
} // namespace

HS_TEST (qa_ui_every_visible_control_is_bound)
{
    editorTestsInit();
    HumScribeProcessor p;
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> base (p.createEditor());
    auto* ed = dynamic_cast<HumScribeEditor*> (base.get());
    HS_REQUIRE (ed != nullptr);
    ed->setSetupGuideVisible (false);

    // Notes in the document so the toolbar and "Selected notes" controls are live.
    p.getDocument().setNotes (pt::makeNotes (12, 0.4, 0.3, 60), hs::Mode::Voice, "Detect notes");
    settle (*ed, p);

    const std::regex placeholder ("(TODO|TBD|FIXME|[Pp]laceholder|[Ll]orem|XXX|\\?\\?\\?|[Nn]ot implemented|[Cc]oming soon)");
    int controls = 0, unbound = 0, unnamed = 0, outside = 0, overlaps = 0, placeholderHits = 0;
    std::set<std::string> reported;
    auto once = [&] (const juce::String& key, const juce::String& msg)
    {
        if (reported.insert (key.toStdString()).second)
            std::printf ("      %s\n", msg.toRawUTF8());
    };

    const char* modeNames[] = { "Voice", "Drums", "Instrument", "Import" };
    const juce::Point<int> sizes[] = { { 820, 540 }, { 980, 640 }, { 1600, 1000 } };
    for (int m = 0; m < 4; ++m)
        for (bool adv : { false, true })
            for (auto sz : sizes)
            {
                p.setInputMode ((InputMode) m);
                ed->setAdvancedOpen (adv);
                ed->setSize (sz.x, sz.y);
                settle (*ed, p);
                if (adv)
                    p.getDocument().dispatchPendingMessages();

                std::vector<juce::Component*> all;
                collect (*ed, all);
                std::vector<juce::Component*> interactive;
                const juce::String where = juce::String (modeNames[m]) + (adv ? "+Advanced " : " ") + juce::String (sz.x) + "x" + juce::String (sz.y);

                for (auto* c : all)
                {
                    if (! showing (c, ed))
                        continue;

                    juce::StringArray texts { c->getTitle(), c->getName() };
                    if (auto* b = dynamic_cast<juce::Button*> (c)) texts.add (b->getButtonText());
                    if (auto* t = dynamic_cast<juce::SettableTooltipClient*> (c)) texts.add (t->getTooltip());
                    if (auto* cb = dynamic_cast<juce::ComboBox*> (c))
                        for (int i = 0; i < cb->getNumItems(); ++i) texts.add (cb->getItemText (i));
                    for (const auto& t : texts)
                        if (std::regex_search (t.toStdString(), placeholder))
                        {
                            ++placeholderHits;
                            once ("ph" + t, "PLACEHOLDER TEXT: \"" + t + "\" in " + typeName (c));
                        }

                    // Inside the parent (viewport content may legitimately be taller than the viewport).
                    if (auto* parent = c->getParentComponent(); parent != nullptr && dynamic_cast<juce::Viewport*> (parent->getParentComponent()) == nullptr
                        && dynamic_cast<juce::Viewport*> (parent) == nullptr)
                        if (! parent->getLocalBounds().expanded (1).contains (c->getBounds()))
                        {
                            ++outside;
                            once ("out" + typeName (c) + label (c) + where, "OUTSIDE PARENT at " + where + ": " + typeName (c) + " " + c->getBounds().toString()
                                                         + " in " + parent->getLocalBounds().toString() + " [" + label (c) + "]");
                        }

                    auto* button = dynamic_cast<juce::Button*> (c);
                    auto* slider = dynamic_cast<juce::Slider*> (c);
                    auto* combo = dynamic_cast<juce::ComboBox*> (c);
                    if (button == nullptr && slider == nullptr && combo == nullptr)
                        continue;
                    if (dynamic_cast<juce::ScrollBar*> (c->getParentComponent()) != nullptr)
                        continue;   // scroll bar arrows
                    if (! c->isEnabled())
                        continue;   // disabled controls cannot be used; their enabling is checked elsewhere
                    interactive.push_back (c);
                    ++controls;

                    // Accessible name: what a screen reader announces.
                    juce::String name = c->getTitle();
                    if (name.isEmpty() && button != nullptr) name = button->getButtonText();
                    if (name.isEmpty())
                        if (auto* t = dynamic_cast<juce::SettableTooltipClient*> (c)) name = t->getTooltip();
                    if (name.isEmpty() && c->getParentComponent() != nullptr) name = c->getParentComponent()->getTitle();
                    if (name.trim().isEmpty())
                    {
                        ++unnamed;
                        once ("nm" + typeName (c) + label (c), "NO ACCESSIBLE NAME: " + typeName (c) + " [" + label (c) + "]");
                    }

                    // Bound to something real?
                    const auto before = paramValues (p);
                    bool bound = false;
                    if (button != nullptr)
                    {
                        bound = button->onClick != nullptr;
                        if (auto* sb = dynamic_cast<ui::StepButton*> (c); sb != nullptr && sb->onDragOut != nullptr)
                            bound = true;
                        if (! bound && button->getClickingTogglesState())
                        {
                            const bool was = button->getToggleState();
                            button->setToggleState (! was, juce::sendNotificationSync);
                            bound = paramValues (p) != before;
                            button->setToggleState (was, juce::sendNotificationSync);
                        }
                    }
                    else if (slider != nullptr)
                    {
                        const double was = slider->getValue();
                        const double target = std::abs (was - slider->getMinimum()) > std::abs (was - slider->getMaximum()) ? slider->getMinimum() : slider->getMaximum();
                        slider->setValue (target, juce::sendNotificationSync);
                        bound = paramValues (p) != before || slider->onValueChange != nullptr;
                        slider->setValue (was, juce::sendNotificationSync);
                    }
                    else if (combo != nullptr && combo->getNumItems() > 1)
                    {
                        const int was = combo->getSelectedItemIndex();
                        combo->setSelectedItemIndex (was == 0 ? 1 : 0, juce::sendNotificationSync);
                        bound = paramValues (p) != before || combo->onChange != nullptr;
                        combo->setSelectedItemIndex (was, juce::sendNotificationSync);
                    }
                    if (! bound)
                    {
                        ++unbound;
                        once ("ub" + typeName (c) + label (c), "UNBOUND at " + where + ": " + typeName (c) + " [" + label (c) + "]");
                    }
                }

                // Overlapping interactive controls (in editor coordinates).
                for (size_t i = 0; i < interactive.size(); ++i)
                    for (size_t j = i + 1; j < interactive.size(); ++j)
                    {
                        auto a = ed->getLocalArea (interactive[i], interactive[i]->getLocalBounds());
                        auto b = ed->getLocalArea (interactive[j], interactive[j]->getLocalBounds());
                        // Clip to the visible part of any viewport.
                        if (a.intersects (b) && a.getIntersection (b).getWidth() > 2 && a.getIntersection (b).getHeight() > 2
                            && ! interactive[i]->isParentOf (interactive[j]) && ! interactive[j]->isParentOf (interactive[i]))
                        {
                            ++overlaps;
                            once ("ov" + label (interactive[i]) + label (interactive[j]) + where,
                                  "OVERLAP at " + where + ": " + typeName (interactive[i]) + " [" + label (interactive[i]) + "] and "
                                      + typeName (interactive[j]) + " [" + label (interactive[j]) + "]");
                        }
                    }
                writePng (*ed, juce::String ("bind_") + modeNames[m] + (adv ? "_adv_" : "_") + juce::String (sz.x));
            }

    std::printf ("    %d control checks: %d unbound, %d without accessible name, %d outside parent, %d overlaps, %d placeholder texts\n",
                 controls, unbound, unnamed, outside, overlaps, placeholderHits);
    HS_CHECK (controls > 20);
    HS_CHECK_MSG (unbound == 0, "visible controls without any binding");
    HS_CHECK_MSG (placeholderHits == 0, "placeholder text visible");
    HS_CHECK_MSG (outside == 0, "controls outside their parent");
    HS_CHECK_MSG (overlaps == 0, "overlapping interactive controls");
    // Accessible names are reported, not failed: a missing name is a Low accessibility finding.

    base.reset();
    p.releaseResources();
    pt::pump (20);
}

HS_TEST (qa_ui_real_workflow_through_the_editor)
{
    editorTestsInit();
    HumScribeProcessor p;
    p.setRateAndBufferSizeDetails (44100.0, 512);
    p.prepareToPlay (44100.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> base (p.createEditor());
    auto* ed = dynamic_cast<HumScribeEditor*> (base.get());
    HS_REQUIRE (ed != nullptr);
    ed->setSetupGuideVisible (false);
    ed->setSize (1200, 720);
    auto& doc = p.getDocument();
    auto& roll = ed->getPianoRoll();

    struct Case { InputMode mode; std::filesystem::path file; const char* name; };
    std::vector<Case> cases;
    const auto data = qaData();
    if (! data.empty() && std::filesystem::exists (data / "idmt_smt_drums"))
    {
        cases.push_back ({ InputMode::Drums, data / "idmt_smt_drums" / "audio" / "RealDrum01_07#MIX.wav", "real_drums_RealDrum01_07" });
        cases.push_back ({ InputMode::Voice, data / "csd" / "ChoralSingingDataset" / "CSD_ND_alto_1.wav", "real_voice_CSD_ND_alto" });
    }
    else
    {
        const auto f = uiOut().getChildFile ("synthetic_hum.wav");
        HS_REQUIRE (pt::writeWav (f, { hs_test::synthHum ({ { 0.3, 0.8, 60 }, { 0.9, 1.5, 64 }, { 1.6, 2.4, 67 } }, 44100.0, 3.0) }, 44100.0, 16));
        cases.push_back ({ InputMode::Voice, f.getFullPathName().toStdString(), "synthetic_voice" });
    }

    for (const auto& c : cases)
    {
        p.setInputMode (c.mode);
        settle (*ed, p);
        const auto file = juce::File (c.file.string());
        HS_CHECK_MSG (file.existsAsFile(), c.file.string());
        HS_REQUIRE (file.existsAsFile());
        HS_REQUIRE (p.loadAudioFile (file).wasOk());
        settle (*ed, p);
        HS_CHECK_MSG (ed->getStepButton (1).isEmphasised(), "Analyze is the emphasised step after import");
        HS_CHECK_MSG (ed->getStatusText().isNotEmpty(), "status says something after import");
        std::printf ("    [%s] after import: \"%s\"\n", c.name, ed->getStatusText().toRawUTF8());

        // Analyze through the step button, as a user would.
        auto& analyze = const_cast<ui::StepButton&> (ed->getStepButton (1));
        analyze.triggerClick();
        HS_CHECK (pt::pumpUntil ([&] { return p.isAnalyzing(); }, 2000));
        HS_CHECK (pt::pumpUntil ([&] { ed->refreshNow(); return p.getSessionState() == SessionState::HasNotes; }, 120000));
        settle (*ed, p);
        const auto n = doc.getNotes().size();
        std::printf ("    [%s] after Analyze: %zu notes, status \"%s\"\n", c.name, n, ed->getStatusText().toRawUTF8());
        HS_CHECK (n > 0);
        HS_CHECK_MSG (ed->getStatusText().contains (juce::String ((int) n)), "status reports the number of notes found");
        HS_CHECK_MSG (ed->getStepButton (2).isEmphasised(), "Export is emphasised after analysis");
        HS_CHECK (writePng (*ed, juce::String ("flow_") + c.name));

        // Mouse: double-click an empty spot adds a note; dragging a note moves it; Undo restores.
        roll.zoomToFit();
        settle (*ed, p);
        const auto grid = roll.getGridArea().toFloat();
        juce::Point<float> empty;
        bool foundEmpty = false;
        for (float y = grid.getY() + 6.0f; y < grid.getBottom() && ! foundEmpty; y += 7.0f)
            for (float x = grid.getX() + 10.0f; x < grid.getRight() - 10.0f && ! foundEmpty; x += 13.0f)
                if (ui::hitTest (doc.getNotes(), 10.0, roll.getTimeAxis(), roll.getRowMap(), roll.getRowAxis(), { x, y }).index < 0
                    && roll.getRowMap().pitchForRow (roll.getRowAxis().rowAt (y)) >= 0)
                {
                    empty = { x, y };
                    foundEmpty = true;
                }
        HS_REQUIRE (foundEmpty);
        roll.mouseDown (mouse (roll, empty, empty, 1, false));
        roll.mouseUp (mouse (roll, empty, empty, 1, false));
        roll.mouseDown (mouse (roll, empty, empty, 2, false));
        roll.mouseDoubleClick (mouse (roll, empty, empty, 2, false));
        roll.mouseUp (mouse (roll, empty, empty, 2, false));
        settle (*ed, p);
        std::printf ("    [%s] double-click on empty grid: %zu -> %zu notes\n", c.name, n, doc.getNotes().size());
        HS_CHECK_MSG (doc.getNotes().size() == n + 1, "double-click on the empty grid adds one note");

        // Drag the first visible note one row down (pitched: one semitone lower; drums: next lane).
        int idx = -1;
        juce::Rectangle<float> nb;
        for (size_t i = 0; i < doc.getNotes().size() && idx < 0; ++i)
        {
            const auto r = ui::noteBounds (doc.getNotes()[i], roll.getTimeAxis(), roll.getRowMap(), roll.getRowAxis(), roll.getRowMap().isDrums());
            if (grid.reduced (4.0f).contains (r.getCentre()) && r.getWidth() >= 6.0f && roll.getRowMap().rowForPitch (doc.getNotes()[i].pitch) + 1 < roll.getRowMap().getNumRows())
            {
                idx = (int) i;
                nb = r;
            }
        }
        HS_REQUIRE (idx >= 0);
        const auto before = doc.getNotes()[(size_t) idx];
        const int targetPitch = roll.getRowMap().pitchForRow (roll.getRowMap().rowForPitch (before.pitch) + 1);
        auto countPitch = [&] (int pitch) { int k = 0; for (const auto& note : doc.getNotes()) k += note.pitch == pitch; return k; };
        const int srcBefore = countPitch (before.pitch), dstBefore = countPitch (targetPitch);
        const auto from = nb.getCentre();
        const auto to = from.translated (0.0f, roll.getRowAxis().rowHeight);
        roll.mouseDown (mouse (roll, from, from, 1, false));
        roll.mouseDrag (mouse (roll, from.translated (0.0f, roll.getRowAxis().rowHeight * 0.5f), from, 1, true));
        roll.mouseDrag (mouse (roll, to, from, 1, true));
        roll.mouseUp (mouse (roll, to, from, 1, true));
        settle (*ed, p);
        // The start may snap to the grid during a move (snappedDelta), so match by pitch counts.
        const bool moved = countPitch (before.pitch) == srcBefore - 1 && countPitch (targetPitch) == dstBefore + 1;
        double startShift = 1e9;
        for (const auto& note : doc.getNotes())
            if (note.pitch == targetPitch)
                startShift = std::min (startShift, std::abs (note.start - before.start));
        std::printf ("    [%s] drag note %d (pitch %d -> %d) one row down: %s, start shift %.3f s\n", c.name, idx, before.pitch, targetPitch,
                     moved ? "moved" : "NOT moved", startShift);
        HS_CHECK_MSG (moved, "dragging a note one row moves it to the next row's pitch");
        HS_CHECK (writePng (*ed, juce::String ("flow_") + c.name + "_edited"));

        // Undo twice through the toolbar's Undo button.
        juce::Button* undoButton = nullptr;
        std::vector<juce::Component*> all;
        collect (*ed, all);
        for (auto* comp : all)
            if (auto* b = dynamic_cast<juce::Button*> (comp); b != nullptr && b->getName() == "Undo")
                undoButton = b;
        HS_REQUIRE (undoButton != nullptr);
        undoButton->triggerClick();
        pt::pump (30);
        undoButton->triggerClick();
        settle (*ed, p);
        HS_CHECK_MSG (doc.getNotes().size() == n, "two Undo clicks remove the drag and the added note");

        // Export: the document and the written file agree.
        const auto mid = uiOut().getChildFile (juce::String (c.name) + ".mid");
        HS_CHECK (p.exportMidi (mid).wasOk());
        hs::ParsedMidi parsed;
        juce::MemoryBlock bytes;
        HS_REQUIRE (mid.loadFileAsData (bytes));
        HS_REQUIRE (hs::parseMidiFile (static_cast<const uint8_t*> (bytes.getData()), bytes.getSize(), parsed));
        std::printf ("    [%s] exported %zu notes (document %zu)\n", c.name, parsed.notes.size(), doc.getNotes().size());
        HS_CHECK (parsed.notes.size() == doc.getNotes().size());
    }

    base.reset();
    p.releaseResources();
    pt::pump (20);
}

// A document change the piano roll has not been told about yet (its change message is async)
// must not leave the selection pointing past the end of the notes: the processor replaces the
// notes from a timer whenever a detection parameter moves (host automation included), and the
// roll's edit functions (Delete, arrow-key nudge, velocity) index the notes with the selection.
HS_TEST (qa_ui_selection_never_points_past_the_document)
{
    editorTestsInit();
    HumScribeProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> base (p.createEditor());
    auto* ed = dynamic_cast<HumScribeEditor*> (base.get());
    HS_REQUIRE (ed != nullptr);
    auto& doc = p.getDocument();
    auto& roll = ed->getPianoRoll();

    doc.setNotes (pt::makeNotes (20, 0.3, 0.2, 60), hs::Mode::Voice, "Detect notes");
    settle (*ed, p);
    roll.setSelection ({ 17, 18, 19 });
    HS_REQUIRE (roll.getSelection().size() == 3);

    // What the processor's re-detect does (redetectNow -> setNotesLive), no message pumped yet.
    doc.beginGesture();
    doc.setNotesLive (pt::makeNotes (5, 0.3, 0.2, 60));
    int stale = 0;
    for (int i : roll.getSelection())
        stale += i >= (int) doc.getNotes().size();
    std::printf ("    selection after a re-detect, before the change message: %zu indices, %d past the %zu notes\n",
                 roll.getSelection().size(), stale, doc.getNotes().size());
    HS_CHECK_MSG (stale == 0, "selection indices past the end of the document (Delete / nudge / velocity would index out of bounds)");
    doc.endGesture ("Detect notes");
    settle (*ed, p);
    base.reset();
    pt::pump (10);
}

// Heap check around the editor's lifecycle: every HumScribeProcessorTests run that creates an
// editor ends with STATUS_HEAP_CORRUPTION (0xC0000374) at process exit. HeapValidate on the CRT
// heap (the process heap with the static UCRT) after each step shows whether the corruption
// happens while the editor lives / is destroyed, or only in static teardown.
extern "C" __declspec (dllimport) void* __stdcall GetProcessHeap();
extern "C" __declspec (dllimport) int __stdcall HeapValidate (void*, unsigned long, const void*);

HS_TEST (qa_ui_editor_lifecycle_keeps_the_heap_valid)
{
    editorTestsInit();
    auto heapOk = [] { return HeapValidate (GetProcessHeap(), 0, nullptr) != 0; };
    std::printf ("    heap valid at start: %d\n", (int) heapOk());
    for (int round = 0; round < 3; ++round)
    {
        auto p = std::make_unique<HumScribeProcessor>();
        std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
        pt::pump (100);
        const bool live = heapOk();
        ed.reset();
        const bool afterEditor = heapOk();
        pt::pump (100);
        const bool afterPump = heapOk();
        p.reset();
        pt::pump (50);
        const bool afterProcessor = heapOk();
        std::printf ("    round %d: editor live %d, editor deleted %d, after pump %d, processor deleted %d\n", round,
                     (int) live, (int) afterEditor, (int) afterPump, (int) afterProcessor);
        HS_CHECK (live && afterEditor && afterPump && afterProcessor);
    }
}

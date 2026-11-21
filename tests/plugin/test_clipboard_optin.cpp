// Opt-in (it replaces the user's clipboard): set HS_TEST_CLIPBOARD=1 to run.
// Verifies that copyMidiToSystemClipboard really leaves the SMF bytes under every MIDI format name
// and the .mid file as a copied file, by reading the Windows clipboard back.
#include "PluginTestUtils.h"

#include "ui/FileClipboard.h"

#ifdef _WIN32
 #include <windows.h>
 #include <shellapi.h>
#endif

HS_TEST (clipboard_holds_midi_bytes_and_file_optin)
{
#ifdef _WIN32
    if (std::getenv ("HS_TEST_CLIPBOARD") == nullptr)
    {
        std::printf ("    SKIPPED (set HS_TEST_CLIPBOARD=1; this test replaces the clipboard)\n");
        return;
    }

    pt::Rig rig;
    const auto file = rig.p->createTempMidiFileForNotes ({ { 0.0, 0.5, 60, 0.8f, 1.0f }, { 0.5, 1.0, 64, 0.8f, 1.0f } }, "clipboard test");
    HS_REQUIRE (file.existsAsFile());
    juce::MemoryBlock smf;
    HS_REQUIRE (file.loadFileAsData (smf));
    const auto* bytes = static_cast<const uint8_t*> (smf.getData());
    const std::vector<uint8_t> expected (bytes, bytes + smf.getSize());

    HS_REQUIRE (humscribe::ui::copyMidiToSystemClipboard (file.getFullPathName().toWideCharPointer(), expected));

    HS_REQUIRE (OpenClipboard (nullptr));
    for (const auto& name : humscribe::ui::midiClipboardFormatNames())
    {
        const UINT format = RegisterClipboardFormatW (name.c_str());
        HANDLE h = GetClipboardData (format);
        HS_CHECK_MSG (h != nullptr, "format missing");
        if (h != nullptr)
        {
            const auto* p = static_cast<const uint8_t*> (GlobalLock (h));
            const size_t size = GlobalSize (h);
            HS_CHECK (p != nullptr && size >= expected.size() && std::memcmp (p, expected.data(), expected.size()) == 0);
            GlobalUnlock (h);
        }
    }

    HANDLE drop = GetClipboardData (CF_HDROP);
    HS_CHECK (drop != nullptr);
    if (drop != nullptr)
    {
        wchar_t path[MAX_PATH * 2] = {};
        HS_CHECK (DragQueryFileW (static_cast<HDROP> (drop), 0xFFFFFFFF, nullptr, 0) == 1);
        DragQueryFileW (static_cast<HDROP> (drop), 0, path, (UINT) (sizeof (path) / sizeof (path[0])));
        HS_CHECK (juce::String (path) == file.getFullPathName());
    }
    CloseClipboard();
    std::printf ("    clipboard verified: %d MIDI formats + file %s\n", (int) humscribe::ui::midiClipboardFormatNames().size(),
                 file.getFileName().toRawUTF8());
#endif
}

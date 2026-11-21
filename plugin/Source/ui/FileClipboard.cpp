#include "FileClipboard.h"

#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <shlobj.h>
 #include <cstring>
#endif

namespace humscribe::ui
{

const std::vector<std::wstring>& midiClipboardFormatNames()
{
    static const std::vector<std::wstring> names { L"MIDI", L"Standard MIDI File", L"audio/midi", L"application/x-midi" };
    return names;
}

#ifdef _WIN32
namespace
{
    HGLOBAL makeGlobal (const void* data, size_t bytes)
    {
        HGLOBAL h = GlobalAlloc (GHND, bytes);
        if (h == nullptr)
            return nullptr;
        void* p = GlobalLock (h);
        if (p == nullptr)
        {
            GlobalFree (h);
            return nullptr;
        }
        std::memcpy (p, data, bytes);
        GlobalUnlock (h);
        return h;
    }

    /** DROPFILES header followed by a double-null-terminated list of wide paths. */
    HGLOBAL makeDropFiles (const std::vector<std::wstring>& paths)
    {
        std::wstring list;
        for (const auto& p : paths)
        {
            list += p;
            list.push_back (L'\0');
        }
        list.push_back (L'\0');

        std::vector<char> buffer (sizeof (DROPFILES) + list.size() * sizeof (wchar_t), 0);
        auto* header = reinterpret_cast<DROPFILES*> (buffer.data());
        header->pFiles = sizeof (DROPFILES);
        header->fWide = TRUE;
        std::memcpy (buffer.data() + sizeof (DROPFILES), list.data(), list.size() * sizeof (wchar_t));
        return makeGlobal (buffer.data(), buffer.size());
    }

    /** Hands `h` to the clipboard; frees it if the clipboard refuses it. */
    bool setData (UINT format, HGLOBAL h)
    {
        if (h == nullptr || format == 0)
            return false;
        if (SetClipboardData (format, h) != nullptr)
            return true;   // the clipboard owns it now
        GlobalFree (h);
        return false;
    }

    /** Opens the clipboard, retrying briefly: another program may hold it for a moment. */
    bool openClipboard()
    {
        for (int attempt = 0; attempt < 10; ++attempt)
        {
            if (OpenClipboard (nullptr))
                return true;
            Sleep (15);
        }
        return false;
    }

    void addFileEntries (const std::vector<std::wstring>& paths, bool& placedAny)
    {
        placedAny = setData (CF_HDROP, makeDropFiles (paths)) || placedAny;
        // "Copy", not "move", so pasting never deletes our file.
        const DWORD copyEffect = DROPEFFECT_COPY;
        static const UINT preferredEffect = RegisterClipboardFormatW (L"Preferred DropEffect");
        setData (preferredEffect, makeGlobal (&copyEffect, sizeof (copyEffect)));
    }
}
#endif

bool copyFilesToSystemClipboard (const std::vector<std::wstring>& absolutePaths)
{
   #ifdef _WIN32
    if (absolutePaths.empty() || ! openClipboard())
        return false;
    EmptyClipboard();
    bool placed = false;
    addFileEntries (absolutePaths, placed);
    CloseClipboard();
    return placed;
   #else
    (void) absolutePaths;
    return false;
   #endif
}

bool copyMidiToSystemClipboard (const std::wstring& midiFilePath, const std::vector<uint8_t>& smfBytes)
{
   #ifdef _WIN32
    if (smfBytes.empty() || ! openClipboard())
        return false;
    EmptyClipboard();

    bool placed = false;
    for (const auto& name : midiClipboardFormatNames())
        placed = setData (RegisterClipboardFormatW (name.c_str()), makeGlobal (smfBytes.data(), smfBytes.size())) || placed;

    if (! midiFilePath.empty())
        addFileEntries ({ midiFilePath }, placed);

    CloseClipboard();
    return placed;
   #else
    (void) midiFilePath;
    (void) smfBytes;
    return false;
   #endif
}

} // namespace humscribe::ui

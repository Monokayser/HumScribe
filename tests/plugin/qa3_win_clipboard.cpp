// Independent QA pass 3: reads the Windows clipboard back (CF_HDROP file list and the
// "Preferred DropEffect"), separate from the JUCE translation units to keep <windows.h> out of them.
#include <string>
#include <vector>

#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #include <shlobj.h>
 #ifdef _MSC_VER
  #pragma comment (lib, "shell32.lib")
  #pragma comment (lib, "user32.lib")
 #endif
#endif

namespace qa3
{

struct ClipboardFiles
{
    bool opened = false;
    bool hasDrop = false;
    std::vector<std::wstring> files;
    int preferredEffect = -1;   // DROPEFFECT_* or -1 when absent
};

ClipboardFiles readClipboardFiles()
{
    ClipboardFiles out;
   #ifdef _WIN32
    for (int attempt = 0; attempt < 20 && ! out.opened; ++attempt)
    {
        out.opened = OpenClipboard (nullptr) != 0;
        if (! out.opened)
            Sleep (10);
    }
    if (! out.opened)
        return out;

    if (HANDLE h = GetClipboardData (CF_HDROP))
    {
        out.hasDrop = true;
        auto drop = static_cast<HDROP> (h);
        const UINT count = DragQueryFileW (drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i)
        {
            const UINT len = DragQueryFileW (drop, i, nullptr, 0);
            std::wstring s (len + 1, L'\0');
            DragQueryFileW (drop, i, s.data(), len + 1);
            s.resize (len);
            out.files.push_back (s);
        }
    }

    const UINT effectFormat = RegisterClipboardFormatW (L"Preferred DropEffect");
    if (HANDLE e = GetClipboardData (effectFormat))
    {
        if (auto* p = static_cast<const DWORD*> (GlobalLock (e)))
        {
            out.preferredEffect = (int) *p;
            GlobalUnlock (e);
        }
    }
    CloseClipboard();
   #endif
    return out;
}

/** Puts plain text on the clipboard (to prove a later copy replaced it). */
bool putClipboardText (const std::wstring& text)
{
   #ifdef _WIN32
    if (! OpenClipboard (nullptr))
        return false;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof (wchar_t);
    HGLOBAL g = GlobalAlloc (GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (g != nullptr)
    {
        if (void* p = GlobalLock (g))
        {
            memcpy (p, text.c_str(), bytes);
            GlobalUnlock (g);
            ok = SetClipboardData (CF_UNICODETEXT, g) != nullptr;
        }
        if (! ok)
            GlobalFree (g);
    }
    CloseClipboard();
    return ok;
   #else
    (void) text;
    return false;
   #endif
}

} // namespace qa3

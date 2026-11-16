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

bool copyFilesToSystemClipboard (const std::vector<std::wstring>& absolutePaths)
{
   #ifdef _WIN32
    if (absolutePaths.empty())
        return false;

    // DROPFILES header followed by a double-null-terminated list of wide paths.
    std::wstring list;
    for (const auto& p : absolutePaths)
    {
        list += p;
        list.push_back (L'\0');
    }
    list.push_back (L'\0');

    const size_t bytes = sizeof (DROPFILES) + list.size() * sizeof (wchar_t);
    HGLOBAL files = GlobalAlloc (GHND, bytes);
    if (files == nullptr)
        return false;

    auto* header = static_cast<DROPFILES*> (GlobalLock (files));
    if (header == nullptr)
    {
        GlobalFree (files);
        return false;
    }
    header->pFiles = sizeof (DROPFILES);
    header->fWide = TRUE;
    std::memcpy (reinterpret_cast<char*> (header) + sizeof (DROPFILES), list.data(), list.size() * sizeof (wchar_t));
    GlobalUnlock (files);

    // "Copy" (not "move"), so pasting never deletes our file.
    HGLOBAL effect = GlobalAlloc (GHND, sizeof (DWORD));
    if (effect != nullptr)
    {
        if (auto* e = static_cast<DWORD*> (GlobalLock (effect)))
        {
            *e = DROPEFFECT_COPY;
            GlobalUnlock (effect);
        }
    }

    if (! OpenClipboard (nullptr))
    {
        GlobalFree (files);
        if (effect != nullptr) GlobalFree (effect);
        return false;
    }

    EmptyClipboard();
    const bool ok = SetClipboardData (CF_HDROP, files) != nullptr;
    if (! ok)
        GlobalFree (files);   // ownership passes to the clipboard only on success

    if (effect != nullptr)
    {
        static const UINT preferredEffect = RegisterClipboardFormatW (L"Preferred DropEffect");
        if (SetClipboardData (preferredEffect, effect) == nullptr)
            GlobalFree (effect);
    }

    CloseClipboard();
    return ok;
   #else
    (void) absolutePaths;
    return false;
   #endif
}

} // namespace humscribe::ui

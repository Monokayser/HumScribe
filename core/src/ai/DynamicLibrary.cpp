#include "DynamicLibrary.h"

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#else
 #include <dlfcn.h>
 #include <sys/stat.h>
#endif

#include <vector>

namespace hs
{
namespace bp
{

#ifdef _WIN32
namespace
{
    bool utf8ToWide (const std::string& in, std::wstring& out)
    {
        out.clear();
        if (in.empty())
            return true;
        const int n = MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, in.data(), (int) in.size(), nullptr, 0);
        if (n <= 0)
            return false;
        out.resize ((size_t) n);
        return MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, in.data(), (int) in.size(), &out[0], n) == n;
    }

    std::string wideToUtf8 (const std::wstring& in)
    {
        if (in.empty())
            return {};
        const int n = WideCharToMultiByte (CP_UTF8, 0, in.data(), (int) in.size(), nullptr, 0, nullptr, nullptr);
        if (n <= 0)
            return {};
        std::string out ((size_t) n, '\0');
        WideCharToMultiByte (CP_UTF8, 0, in.data(), (int) in.size(), &out[0], n, nullptr, nullptr);
        return out;
    }

    bool isAbsoluteWindowsPath (const std::wstring& p)
    {
        if (p.size() >= 3 && ((p[0] >= L'A' && p[0] <= L'Z') || (p[0] >= L'a' && p[0] <= L'z'))
            && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/'))
            return true;
        return p.size() >= 2 && (p[0] == L'\\' || p[0] == L'/') && (p[1] == L'\\' || p[1] == L'/');  // UNC
    }

    std::string lastErrorText (DWORD code)
    {
        wchar_t* buffer = nullptr;
        const DWORD n = FormatMessageW (FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                        nullptr, code, 0, (LPWSTR) &buffer, 0, nullptr);
        std::wstring text = (n > 0 && buffer != nullptr) ? std::wstring (buffer, n) : std::wstring();
        if (buffer != nullptr)
            LocalFree (buffer);
        while (! text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ' || text.back() == L'.'))
            text.pop_back();
        return "Windows error " + std::to_string (code) + (text.empty() ? std::string() : ": " + wideToUtf8 (text));
    }

    std::wstring modulePath (HMODULE module)
    {
        std::vector<wchar_t> buffer (MAX_PATH);
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            const DWORD n = GetModuleFileNameW (module, buffer.data(), (DWORD) buffer.size());
            if (n == 0)
                return {};
            if (n < buffer.size())
                return std::wstring (buffer.data(), n);
            buffer.resize (buffer.size() * 4);
        }
        return {};
    }

    /** Volume serial + file index: robust against 8.3 names, case, slashes, junctions. */
    bool fileIdentity (const std::wstring& path, BY_HANDLE_FILE_INFORMATION& info)
    {
        HANDLE h = CreateFileW (path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        const bool ok = GetFileInformationByHandle (h, &info) != 0;
        CloseHandle (h);
        return ok;
    }

    bool sameFile (const std::wstring& a, const std::wstring& b)
    {
        BY_HANDLE_FILE_INFORMATION ia {}, ib {};
        if (! fileIdentity (a, ia) || ! fileIdentity (b, ib))
            return _wcsicmp (a.c_str(), b.c_str()) == 0;
        return ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber
            && ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
    }
}

bool DynamicLibrary::open (const std::string& pathUtf8, const char* probeSymbol, std::string& error)
{
    close();

    std::wstring path;
    if (pathUtf8.empty() || ! utf8ToWide (pathUtf8, path))
    {
        error = "The AI runtime location is not set or is not valid text. [path: \"" + pathUtf8 + "\"]";
        return false;
    }

    if (! isAbsoluteWindowsPath (path))
    {
        // A bare name would go through the DLL search order and could pick up any copy.
        error = "The AI runtime location must be a full path. [got: \"" + pathUtf8 + "\"]";
        return false;
    }

    const DWORD attributes = GetFileAttributesW (path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
    {
        error = "The AI runtime (ONNX Runtime) is missing; reinstalling HumScribe should restore it. [file not found: "
              + pathUtf8 + "]";
        return false;
    }

    // Suppress the system "bad image" message box for this thread; the host must never block on it.
    DWORD oldMode = 0;
    const BOOL changedMode = SetThreadErrorMode (SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &oldMode);
    HMODULE module = LoadLibraryExW (path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    const DWORD loadError = module == nullptr ? GetLastError() : 0;
    if (changedMode)
        SetThreadErrorMode (oldMode, nullptr);

    if (module == nullptr)
    {
        error = "The AI runtime (ONNX Runtime) could not be opened; the file may be damaged or for a different system. ["
              + lastErrorText (loadError) + "; " + pathUtf8 + "]";
        return false;
    }

    const std::wstring actual = modulePath (module);
    if (actual.empty() || ! sameFile (actual, path))
    {
        FreeLibrary (module);
        error = "Another plugin or program has already loaded a different copy of ONNX Runtime into this process, "
                "so HumScribe's AI engine cannot start here. [loaded: " + wideToUtf8 (actual) + "; expected: " + pathUtf8 + "]";
        return false;
    }

    handle = (void*) module;

    if (probeSymbol != nullptr && symbol (probeSymbol) == nullptr)
    {
        close();
        error = "The file given as the AI runtime is not ONNX Runtime. [" + std::string (probeSymbol)
              + " not exported by " + pathUtf8 + "]";
        return false;
    }

    return true;
}

void DynamicLibrary::close()
{
    if (handle != nullptr)
        FreeLibrary ((HMODULE) handle);
    handle = nullptr;
}

void* DynamicLibrary::symbol (const char* name) const
{
    if (handle == nullptr || name == nullptr)
        return nullptr;
    return (void*) GetProcAddress ((HMODULE) handle, name);
}

#else // POSIX ------------------------------------------------------------------

bool DynamicLibrary::open (const std::string& path, const char* probeSymbol, std::string& error)
{
    close();

    if (path.empty() || path[0] != '/')
    {
        error = "The AI runtime location must be a full path. [got: \"" + path + "\"]";
        return false;
    }

    struct stat wanted {};
    if (stat (path.c_str(), &wanted) != 0 || S_ISDIR (wanted.st_mode))
    {
        error = "The AI runtime (ONNX Runtime) is missing; reinstalling HumScribe should restore it. [file not found: "
              + path + "]";
        return false;
    }

    void* h = dlopen (path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (h == nullptr)
    {
        const char* why = dlerror();
        error = "The AI runtime (ONNX Runtime) could not be opened; the file may be damaged or for a different system. ["
              + std::string (why != nullptr ? why : "dlopen failed") + "]";
        return false;
    }

    handle = h;

    void* probe = probeSymbol != nullptr ? symbol (probeSymbol) : nullptr;
    if (probeSymbol != nullptr && probe == nullptr)
    {
        close();
        error = "The file given as the AI runtime is not ONNX Runtime. [" + std::string (probeSymbol)
              + " not exported by " + path + "]";
        return false;
    }

    if (probe != nullptr)
    {
        // dlsym may resolve to an already-loaded copy with the same soname: check where it lives.
        Dl_info info {};
        struct stat actual {};
        if (dladdr (probe, &info) != 0 && info.dli_fname != nullptr && stat (info.dli_fname, &actual) == 0
            && (actual.st_dev != wanted.st_dev || actual.st_ino != wanted.st_ino))
        {
            const std::string loaded = info.dli_fname;
            close();
            error = "Another plugin or program has already loaded a different copy of ONNX Runtime into this process, "
                    "so HumScribe's AI engine cannot start here. [loaded: " + loaded + "; expected: " + path + "]";
            return false;
        }
    }

    return true;
}

void DynamicLibrary::close()
{
    if (handle != nullptr)
        dlclose (handle);
    handle = nullptr;
}

void* DynamicLibrary::symbol (const char* name) const
{
    if (handle == nullptr || name == nullptr)
        return nullptr;
    return dlsym (handle, name);
}

#endif

} // namespace bp
} // namespace hs

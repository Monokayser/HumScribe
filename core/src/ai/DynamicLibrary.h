// HumScribe engine - minimal run-time shared library loading (no link-time dependency).
#pragma once

#include <string>

namespace hs
{
namespace bp
{

/** Owns one reference to a shared library opened from an absolute path. Never throws. */
class DynamicLibrary
{
public:
    DynamicLibrary() = default;
    ~DynamicLibrary() { close(); }

    DynamicLibrary (const DynamicLibrary&) = delete;
    DynamicLibrary& operator= (const DynamicLibrary&) = delete;

    /** Opens `absolutePathUtf8` and looks up `probeSymbol`. On failure returns false and sets
        `error` to a user-facing sentence followed by technical detail in brackets.
        Also fails when the process hands back a different file than the one requested
        (a copy with the same name already loaded by the host or another plugin), because
        its ABI may not match the headers we were compiled against. */
    bool open (const std::string& absolutePathUtf8, const char* probeSymbol, std::string& error);

    void close();
    bool isOpen() const { return handle != nullptr; }

    /** Returns nullptr when the symbol is missing. */
    void* symbol (const char* name) const;

private:
    void* handle = nullptr;
};

} // namespace bp
} // namespace hs

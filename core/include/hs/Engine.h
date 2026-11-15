// HumScribe engine - the one entry point the plugin, CLI and tests use.
#pragma once

#include "Analysis.h"
#include "Settings.h"

#include <memory>

namespace hs
{

class Engine
{
public:
    Engine();
    ~Engine();

    Engine (const Engine&) = delete;
    Engine& operator= (const Engine&) = delete;

    /** Tells the engine where ONNX Runtime lives and hands it the Basic Pitch model.
        The model bytes are copied. Nothing is loaded until Instrument analysis is
        first requested (or isAiAvailable() is called). */
    void configureAi (const std::string& runtimeLibraryPathUtf8, const void* modelData, size_t modelBytes);

    /** Loads the AI runtime if necessary and reports whether it works. */
    bool isAiAvailable (std::string* whyNot = nullptr);

    /** Frees the ONNX Runtime session (it is re-created on demand). */
    void releaseAi();

    /** Expensive stage. Thread-safe with respect to decode(); do not call analyze()
        concurrently on the same Engine. On cancellation returns ok == false, error == "cancelled". */
    Analysis analyze (AudioView audio, Mode mode, const RunContext& ctx = {});

    /** Cheap stage: analysis + settings -> notes, sorted by start time. */
    static std::vector<Note> decode (const Analysis& analysis, const Settings& settings);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace hs

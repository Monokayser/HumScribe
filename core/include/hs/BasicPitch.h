// HumScribe engine - polyphonic transcription with Spotify's Basic Pitch model
// (Apache-2.0) executed by ONNX Runtime (MIT).
//
// ONNX Runtime is opened dynamically from an explicit path (LoadLibraryExW /
// dlopen); nothing is linked at build time. If the library or model cannot be
// loaded the rest of the engine keeps working and reports a clear error.
#pragma once

#include "Analysis.h"
#include "Settings.h"

#include <memory>

namespace hs
{

class BasicPitchModel
{
public:
    BasicPitchModel();
    ~BasicPitchModel();

    BasicPitchModel (const BasicPitchModel&) = delete;
    BasicPitchModel& operator= (const BasicPitchModel&) = delete;

    /** Loads ONNX Runtime from `runtimeLibraryPathUtf8` and creates a session from the
        in-memory model bytes (the bytes are copied). Returns false and fills `error`
        on failure. Safe to call again after a failure. */
    bool load (const std::string& runtimeLibraryPathUtf8, const void* modelData, size_t modelBytes, std::string& error);

    bool isLoaded() const;
    void unload();

    /** Resamples to 22.05 kHz, runs the model over overlapping 2 s windows and stitches
        the note / onset posteriorgrams. Returns false with `error` set on failure or
        cancellation ("cancelled"). */
    bool analyze (AudioView audio, PolyAnalysis& out, std::string& error, const RunContext& ctx = {});

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

/** Turns posteriorgrams into notes (port of Basic Pitch's output_to_notes_polyphonic).
    Cheap; safe to call on every knob move. */
std::vector<Note> decodePoly (const PolyAnalysis& analysis, const InstrumentSettings& settings);

} // namespace hs

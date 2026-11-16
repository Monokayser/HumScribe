// HumScribe engine - shared types.
// The engine is plain C++17 with no JUCE or DAW dependency.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace hs
{

/** Which detection engine to run. */
enum class Mode : int
{
    Voice = 0,      // monophonic voice / humming / whistling (pYIN based)
    Drums = 1,      // percussive hits -> General MIDI drum notes
    Instrument = 2  // polyphonic pitched audio (Basic Pitch neural model)
};

/** One detected or edited note. Times are seconds from the start of the clip. */
struct Note
{
    double start = 0.0;       // seconds
    double end = 0.0;         // seconds, always > start
    int pitch = 60;           // MIDI note number 0..127
    float velocity = 0.8f;    // 0..1
    float confidence = 1.0f;  // 0..1, how sure the detector is (drums: of the class)
    bool muted = false;       // muted by the user: kept for editing, never played or exported

    double length() const { return end - start; }
};

/** Non-owning view of mono float audio. */
struct AudioView
{
    const float* data = nullptr;
    size_t size = 0;
    double sampleRate = 44100.0;

    double duration() const { return sampleRate > 0.0 ? (double) size / sampleRate : 0.0; }
    bool empty() const { return data == nullptr || size == 0; }
};

/** Progress reporting and cooperative cancellation for the expensive analysis stage.
    Both members are optional. `progress` is called from the analysing thread. */
struct RunContext
{
    std::function<void (float)> progress;        // 0..1
    const std::atomic<bool>* cancel = nullptr;   // set to true to abort

    void report (float fraction) const { if (progress) progress (fraction); }
    bool cancelled() const { return cancel != nullptr && cancel->load (std::memory_order_relaxed); }
};

/** Drum classes produced by the drum engine. */
enum class DrumClass : int
{
    Kick = 0,
    Snare,
    ClosedHat,
    OpenHat,
    Tom,
    Cymbal,
    Perc,
    Count
};

constexpr int kNumDrumClasses = (int) DrumClass::Count;

/** General MIDI percussion note for a drum class. */
inline int drumClassToMidi (DrumClass c)
{
    switch (c)
    {
        case DrumClass::Kick:      return 36;
        case DrumClass::Snare:     return 38;
        case DrumClass::ClosedHat: return 42;
        case DrumClass::OpenHat:   return 46;
        case DrumClass::Tom:       return 45;
        case DrumClass::Cymbal:    return 49;
        case DrumClass::Perc:      return 39;
        case DrumClass::Count:     break;
    }
    return 39;
}

inline const char* drumClassName (DrumClass c)
{
    switch (c)
    {
        case DrumClass::Kick:      return "Kick";
        case DrumClass::Snare:     return "Snare";
        case DrumClass::ClosedHat: return "Closed Hat";
        case DrumClass::OpenHat:   return "Open Hat";
        case DrumClass::Tom:       return "Tom";
        case DrumClass::Cymbal:    return "Cymbal";
        case DrumClass::Perc:      return "Perc";
        case DrumClass::Count:     break;
    }
    return "Perc";
}

} // namespace hs

// The recorded piano samples (FreePats "Upright Piano KW", CC0), decoded from the embedded Ogg
// Vorbis files into memory on a background thread. Shared by every PreviewSynth in the process.
//
// Real-time contract: the audio thread only calls isReady() (an atomic load) and, once it has
// returned true, the const accessors. The data never changes after it is published.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace humscribe::engine::instruments
{

class PianoSampleBank
{
public:
    struct Region
    {
        const int16_t* data = nullptr;   // data[-1] and data[length .. length + 2] are valid guard samples
        int length = 0;                  // frames
        int loopStart = -1, loopEnd = -1; // loopEnd is exclusive; -1 = not looped
        int rootKey = 60;
        float tuneCents = 0.0f;          // fine-tuning correction (see PianoSampleMap.h)
        double sampleRate = 44100.0;
    };

    /** The process-wide bank, created (and its decoding started) on first use. Message thread. */
    static std::shared_ptr<PianoSampleBank> acquire();

    ~PianoSampleBank();

    bool isReady() const noexcept { return ready.load (std::memory_order_acquire); }
    bool hasFailed() const noexcept { return failed.load (std::memory_order_acquire); }

    /** Blocks until decoding finished (or failed). For tests and offline use, never the audio thread. */
    bool waitUntilReady (int timeoutMs) const;

    /** layer 0 = soft, 1 = hard. Only valid once isReady() returned true. */
    const Region& regionFor (int layer, int key) const noexcept;

    int getNumRegions() const noexcept { return (int) regions.size(); }
    size_t getMemoryBytes() const noexcept { return memoryBytes; }
    double getDecodeSeconds() const noexcept { return decodeSeconds; }

    PianoSampleBank (const PianoSampleBank&) = delete;
    PianoSampleBank& operator= (const PianoSampleBank&) = delete;

private:
    PianoSampleBank();
    void load();

    std::vector<std::vector<int16_t>> storage;
    std::vector<Region> regions;
    int keyMap[2][128] {};
    size_t memoryBytes = 0;
    double decodeSeconds = 0.0;

    std::atomic<bool> ready { false }, failed { false }, stopRequested { false };
    std::thread loader;
};

} // namespace humscribe::engine::instruments

#include "PianoSampleBank.h"

#include "PianoSampleMap.h"
#include "HumScribeData.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>

namespace humscribe::engine::instruments
{

std::shared_ptr<PianoSampleBank> PianoSampleBank::acquire()
{
    static std::mutex mutex;
    static std::weak_ptr<PianoSampleBank> current;

    const std::lock_guard<std::mutex> lock (mutex);
    if (auto existing = current.lock())
        return existing;

    std::shared_ptr<PianoSampleBank> bank (new PianoSampleBank());
    current = bank;
    return bank;
}

PianoSampleBank::PianoSampleBank()
{
    // Decoding ~325 s of audio takes a noticeable fraction of a second, so it runs in the
    // background: plugin scans and construction stay fast, and the synth plays the soft piano
    // until the samples are ready.
    loader = std::thread ([this] { load(); });
}

PianoSampleBank::~PianoSampleBank()
{
    // Destroyed with the last PreviewSynth (processor teardown), never during DLL unload.
    stopRequested.store (true);
    if (loader.joinable())
        loader.join();
}

bool PianoSampleBank::waitUntilReady (int timeoutMs) const
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (timeoutMs);
    while (! isReady() && ! hasFailed())
    {
        if (std::chrono::steady_clock::now() > end)
            return false;
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
    return isReady();
}

const PianoSampleBank::Region& PianoSampleBank::regionFor (int layer, int key) const noexcept
{
    return regions[(size_t) keyMap[std::clamp (layer, 0, 1)][std::clamp (key, 0, 127)]];
}

void PianoSampleBank::load()
{
    const auto start = std::chrono::steady_clock::now();
    juce::OggVorbisAudioFormat format;

    constexpr int numRegions = (int) (sizeof (kPianoRegions) / sizeof (kPianoRegions[0]));
    storage.resize ((size_t) numRegions);
    regions.resize ((size_t) numRegions);

    for (int r = 0; r < numRegions; ++r)
    {
        if (stopRequested.load())
            return;

        const auto& info = kPianoRegions[r];
        int dataSize = 0;
        const char* data = HumScribeData::getNamedResource (info.resource, dataSize);
        if (data == nullptr || dataSize <= 0)
        {
            failed.store (true, std::memory_order_release);
            return;
        }

        std::unique_ptr<juce::AudioFormatReader> reader (
            format.createReaderFor (new juce::MemoryInputStream (data, (size_t) dataSize, false), true));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->lengthInSamples > (1 << 24))
        {
            failed.store (true, std::memory_order_release);
            return;
        }

        const int frames = (int) reader->lengthInSamples;
        juce::AudioBuffer<float> buffer (1, frames);
        reader->read (&buffer, 0, frames, 0, true, false);
        float* x = buffer.getWritePointer (0);

        Region region;
        region.rootKey = info.rootKey;
        region.tuneCents = info.tuneCents;
        region.sampleRate = reader->sampleRate > 1000.0 ? reader->sampleRate : (double) kPianoSampleRate;

        const bool looped = info.loopStart >= 0 && info.loopEnd > info.loopStart;
        int length = frames;
        if (looped)
        {
            region.loopEnd = std::min (info.loopEnd + 1, frames);   // SFZ loop_end is inclusive
            region.loopStart = std::min (info.loopStart, region.loopEnd - 1);
            length = region.loopEnd;

            // Bake a short crossfade into the end of the loop so the jump back to loopStart is
            // seamless even after lossy coding (the last loop sample becomes the one before loopStart).
            const int loopLength = region.loopEnd - region.loopStart;
            const int fade = std::min ({ 1024, region.loopStart, loopLength / 2 });
            for (int j = 0; j < fade; ++j)
            {
                const float w = (float) (j + 1) / (float) fade;
                float& dst = x[region.loopEnd - fade + j];
                dst = dst * (1.0f - w) + x[region.loopStart - fade + j] * w;
            }
        }
        else
        {
            // Short fade at the very end: a one-shot sample must end at zero.
            const int fade = std::min (frames, (int) (0.01 * region.sampleRate));
            for (int j = 0; j < fade; ++j)
                x[frames - fade + j] *= (float) (fade - 1 - j) / (float) fade;
        }

        // int16 halves the memory (~29 MB instead of ~57 MB); the recordings' noise floor is far above it.
        auto& store = storage[(size_t) r];
        store.assign ((size_t) length + 4, 0);
        for (int i = 0; i < length; ++i)
            store[(size_t) i + 1] = (int16_t) std::lrint (std::clamp (x[i], -1.0f, 1.0f) * 32767.0f);
        if (looped)
            for (int g = 0; g < 3; ++g)   // guards continue into the loop start: no wrap logic when interpolating
                store[(size_t) (length + 1 + g)] = store[(size_t) (region.loopStart + 1 + std::min (g, length - region.loopStart - 1))];

        region.data = store.data() + 1;
        region.length = length;
        regions[(size_t) r] = region;
        memoryBytes += store.size() * sizeof (int16_t);
    }

    // Key -> region, per layer. Keys outside a layer's ranges use the nearest region.
    for (int layer = 0; layer < 2; ++layer)
    {
        for (int key = 0; key < 128; ++key)
        {
            int best = -1, bestDistance = 1 << 30;
            for (int r = 0; r < numRegions; ++r)
            {
                const auto& info = kPianoRegions[r];
                if (info.layer != layer)
                    continue;
                const int distance = key < info.loKey ? info.loKey - key : (key > info.hiKey ? key - info.hiKey : 0);
                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    best = r;
                }
            }
            keyMap[layer][key] = std::max (0, best);
        }
    }

    decodeSeconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    ready.store (true, std::memory_order_release);
}

} // namespace humscribe::engine::instruments

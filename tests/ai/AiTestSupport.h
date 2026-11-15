// Shared helpers for the Basic Pitch tests.
#pragma once

#include "hs_test.h"
#include "TestSignals.h"

#include "hs/BasicPitch.h"

#include "../../core/src/ai/BasicPitchInternal.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <psapi.h>
#endif

namespace hs_ai_test
{

inline std::vector<uint8_t> readFile (const std::string& path)
{
    std::ifstream in (path, std::ios::binary);
    if (! in)
        return {};
    return std::vector<uint8_t> ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
}

inline const std::vector<uint8_t>& modelBytes()
{
    static const std::vector<uint8_t> bytes = readFile (HS_TEST_MODEL_FILE);
    return bytes;
}

inline bool loadModel (hs::BasicPitchModel& model, std::string& error)
{
    const auto& bytes = modelBytes();
    return model.load (HS_TEST_ORT_LIBRARY, bytes.data(), bytes.size(), error);
}

/** One loaded model shared by the accuracy tests (loading costs a few hundred ms). */
inline hs::BasicPitchModel& sharedModel()
{
    static std::unique_ptr<hs::BasicPitchModel> model;
    if (model == nullptr || ! model->isLoaded())
    {
        model = std::make_unique<hs::BasicPitchModel>();
        std::string error;
        if (! loadModel (*model, error))
            std::printf ("    shared model failed to load: %s\n", error.c_str());
    }
    return *model;
}

inline double nowMs()
{
    using namespace std::chrono;
    return duration<double, std::milli> (steady_clock::now().time_since_epoch()).count();
}

struct MemoryUsage { double workingSetMB = 0.0, privateMB = 0.0; };

inline MemoryUsage memoryUsage()
{
    MemoryUsage m;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters {};
    counters.cb = sizeof (counters);
    if (GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &counters, sizeof (counters)))
    {
        m.workingSetMB = (double) counters.WorkingSetSize / (1024.0 * 1024.0);
        m.privateMB = (double) counters.PrivateUsage / (1024.0 * 1024.0);
    }
#endif
    return m;
}

inline std::vector<hs::Note> transcribe (hs::BasicPitchModel& model, const std::vector<float>& audio, double sampleRate,
                                         const hs::InstrumentSettings& settings = {}, hs::PolyAnalysis* analysisOut = nullptr)
{
    hs::PolyAnalysis analysis;
    std::string error;
    hs::AudioView view { audio.data(), audio.size(), sampleRate };
    if (! model.analyze (view, analysis, error))
    {
        std::printf ("    analyze failed: %s\n", error.c_str());
        return {};
    }
    auto notes = hs::decodePoly (analysis, settings);
    if (analysisOut != nullptr)
        *analysisOut = std::move (analysis);
    return notes;
}

/** 30 s of busy synthetic piano (two voices + triads + a held bass) and its ground truth. */
inline const std::vector<hs_test::RefNote>& busyReference()
{
    static const std::vector<hs_test::RefNote> notes = []
    {
        std::vector<hs_test::RefNote> n;
        const int chordRoots[4] = { 60, 57, 53, 55 };
        for (int bar = 0; bar < 15; ++bar)
        {
            const double t0 = 0.2 + bar * 1.95;
            const int root = chordRoots[bar % 4];
            n.push_back ({ t0, t0 + 1.8, root - 24, 0.7f });                      // bass
            for (int v : { 0, 4, 7 })
                n.push_back ({ t0 + 0.5, t0 + 1.4, root + v - (v == 4 && bar % 2 ? 1 : 0), 0.6f });  // chord
            for (int k = 0; k < 4; ++k)                                            // melody
                n.push_back ({ t0 + k * 0.48, t0 + k * 0.48 + 0.4, 72 + ((bar * 3 + k * 2) % 9), 0.85f });
        }
        return n;
    }();
    return notes;
}

inline std::vector<float> busyAudio (double sampleRate, double seconds = 30.0)
{
    return hs_test::synthPiano (busyReference(), sampleRate, seconds);
}

inline void printNotes (const char* label, const std::vector<hs::Note>& notes, size_t limit = 40)
{
    std::printf ("    %s (%zu):", label, notes.size());
    for (size_t i = 0; i < notes.size() && i < limit; ++i)
        std::printf (" %d@%.3f-%.3f", notes[i].pitch, notes[i].start, notes[i].end);
    std::printf ("\n");
}

//==============================================================================
// Bit-exact port of make_signal_int() in tools/python/make_reference.py.
namespace reference
{
    constexpr int kNumSamples = 79380;
    constexpr int kSampleRate = 22050;
    constexpr int kNumPartials = 4;
    constexpr float kScale = 262144.0f;

    struct ToneSpec { int64_t start, length, millihertz, amplitude; };

    inline const std::vector<ToneSpec>& tones()
    {
        static const std::vector<ToneSpec> t {
            { 2205, 15435, 261626, 150 }, { 2205, 15435, 329628, 140 }, { 2205, 15435, 391995, 130 },
            { 19845, 11025, 220000, 200 },
            { 31973, 13230, 293665, 170 }, { 31973, 13230, 349228, 160 },
            { 46305, 8820, 195998, 190 },
            { 48510, 11025, 493883, 150 },
            { 57330, 11025, 523251, 180 },
            { 68355, 9923, 164814, 200 }, { 68355, 9923, 391995, 150 },
        };
        return t;
    }

    inline std::vector<int64_t> signalInt()
    {
        std::vector<int64_t> total ((size_t) kNumSamples, 0);
        for (const auto& tone : tones())
        {
            const int64_t inc = (tone.millihertz << 32) / ((int64_t) kSampleRate * 1000);
            for (int64_t t = 0; t < tone.length; ++t)
            {
                int64_t partialSum = 0;
                for (int64_t h = 1; h <= kNumPartials; ++h)
                {
                    const int64_t phase = (h * inc * t) & 0xFFFFFFFFLL;
                    const int64_t x = (phase >> 16) - 32768;
                    const int64_t ax = x < 0 ? -x : x;
                    const int64_t mag = (ax * (32768 - ax)) >> (13 + h - 1);
                    partialSum += x < 0 ? -mag : mag;
                }
                const int64_t env = 4096 - (3072 * t) / tone.length;
                const int64_t attack = std::min<int64_t> (t, 64);
                const int64_t release = std::min<int64_t> (tone.length - 1 - t, 256);
                const int64_t absSum = partialSum < 0 ? -partialSum : partialSum;
                const int64_t mag = (absSum * env * attack * release * tone.amplitude) >> 34;
                total[(size_t) (tone.start + t)] += partialSum < 0 ? -mag : mag;
            }
        }

        uint32_t state = 12345;
        for (int n = 0; n < kNumSamples; ++n)
        {
            state = state * 1664525u + 1013904223u;
            total[(size_t) n] += (int64_t) ((state >> 16) & 0xFF) - 128;
        }
        return total;
    }

    inline uint32_t checksum (const std::vector<int64_t>& s)
    {
        uint32_t c = 0;
        for (int64_t v : s)
            c = c * 31u + (uint32_t) (v + (1 << 20));
        return c;
    }

    inline std::vector<float> signalFloat (const std::vector<int64_t>& s)
    {
        std::vector<float> out (s.size());
        for (size_t i = 0; i < s.size(); ++i)
            out[i] = (float) s[i] / kScale;
        return out;
    }

    struct RefNoteEvent { int startFrame, endFrame, pitch; float amplitude; double startSeconds, endSeconds; };
    struct NoteSet { float sensitivity = 0, minNoteMs = 0; std::vector<RefNoteEvent> notes; };

    struct File
    {
        bool ok = false;
        uint32_t numSamples = 0, checksum = 0;
        int numFrames = 0;
        std::vector<float> note, onset;
        std::vector<NoteSet> sets;
    };

    inline File load()
    {
        File f;
        const auto bytes = readFile (std::string (HS_TEST_DATA_DIR) + "/ai/basic_pitch_reference.bin");
        size_t pos = 0;
        auto take = [&] (void* dst, size_t n) { if (pos + n > bytes.size()) return false; std::memcpy (dst, bytes.data() + pos, n); pos += n; return true; };

        char magic[4] = {};
        uint32_t header[6] = {};
        if (! take (magic, 4) || std::memcmp (magic, "HSBP", 4) != 0 || ! take (header, sizeof (header)) || header[0] != 1 || header[4] != 88)
            return f;
        f.numSamples = header[1];
        f.checksum = header[2];
        f.numFrames = (int) header[3];
        const size_t cells = (size_t) f.numFrames * 88;
        f.note.resize (cells);
        f.onset.resize (cells);
        if (! take (f.note.data(), cells * 4) || ! take (f.onset.data(), cells * 4))
            return f;

        for (uint32_t s = 0; s < header[5]; ++s)
        {
            NoteSet set;
            uint32_t count = 0;
            if (! take (&set.sensitivity, 4) || ! take (&set.minNoteMs, 4) || ! take (&count, 4))
                return f;
            for (uint32_t i = 0; i < count; ++i)
            {
                RefNoteEvent e {};
                if (! take (&e.startFrame, 4) || ! take (&e.endFrame, 4) || ! take (&e.pitch, 4) || ! take (&e.amplitude, 4)
                    || ! take (&e.startSeconds, 8) || ! take (&e.endSeconds, 8))
                    return f;
                set.notes.push_back (e);
            }
            f.sets.push_back (std::move (set));
        }
        f.ok = pos == bytes.size();
        return f;
    }
}

} // namespace hs_ai_test

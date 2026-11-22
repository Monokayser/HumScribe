// HumScribe engine - music source separation ("layers") with Deezer's Spleeter 5-stem model
// (MIT), converted to ONNX by tools/python/convert_spleeter.py and executed by ONNX Runtime.
//
// The mix is split into vocals, piano, drums, bass and other instruments. Each stem is then
// transcribed by the engine that suits it (see stemMode). Like Basic Pitch, ONNX Runtime is opened
// at run time from an explicit path, and nothing here allocates per sample on the audio thread:
// separation runs on the analysis thread and streams its output to a sink.
#pragma once

#include "Types.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace hs
{

enum class Stem : int
{
    Vocals = 0,
    Piano,
    Drums,
    Bass,
    Other,
    Count
};

constexpr int kNumStems = (int) Stem::Count;

/** "Vocals", "Piano", "Drums", "Bass", "Other". */
const char* stemName (Stem);

/** The engine each stem is transcribed with: vocals -> Voice, drums -> Drums, the rest -> Instrument. */
Mode stemMode (Stem);

/** Stereo input; `right` may equal `left` for mono. */
struct StereoView
{
    const float* left = nullptr;
    const float* right = nullptr;
    size_t numSamples = 0;
    double sampleRate = 0.0;
};

/** Receives separated audio in order, block by block, at kSeparationSampleRate. Called once per stem
    for every block, with the same numSamples. Return false to stop (for example, a disk error). */
using StemSink = std::function<bool (Stem stem, const float* left, const float* right, size_t numSamples)>;

constexpr double kSeparationSampleRate = 44100.0;

class StemSeparator
{
public:
    StemSeparator();
    ~StemSeparator();

    StemSeparator (const StemSeparator&) = delete;
    StemSeparator& operator= (const StemSeparator&) = delete;

    /** Opens ONNX Runtime and the separation model file. Returns false with `error` set (a user-facing
        sentence followed by technical detail in brackets) on failure. Safe to call again. */
    bool load (const std::string& runtimeLibraryPathUtf8, const std::string& modelPathUtf8, std::string& error);
    bool isLoaded() const;
    void unload();

    /** Separates the input. Resamples to 44.1 kHz when needed, then streams every stem to `sink`.
        Total output length equals the (resampled) input length. Reports progress 0..1 and polls
        cancellation between segments (about 12 s of audio each). Returns false with `error` set on
        failure, or "cancelled". */
    bool separate (StereoView input, const StemSink& sink, std::string& error, const RunContext& ctx = {});

    /** Same, taking ownership of the channels (no extra copy of a long song). `right` may be empty
        for mono. */
    bool separate (std::vector<float>&& left, std::vector<float>&& right, double sampleRate, const StemSink& sink,
                   std::string& error, const RunContext& ctx = {});

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace hs

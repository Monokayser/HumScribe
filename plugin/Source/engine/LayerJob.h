// "Separate layers" analysis: splits an imported song into vocals, piano, drums, bass and other
// with hs::StemSeparator, writes each layer to a WAV file, then finds the notes of every layer
// with the engine that suits it (vocals -> Voice, drums -> Drums, the rest -> Instrument).
// Runs on the analysis thread; nothing here touches the message thread or the audio thread.
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include "ClipData.h"

#include "hs/Analysis.h"
#include "hs/Engine.h"
#include "hs/Separation.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace humscribe::engine
{

struct LayerJobInput
{
    juce::File sourceFile;                       // the imported file, re-read in stereo
    juce::int64 sourceSkip = 0, sourceLength = 0; // the range import decoded (MP3 delays removed)
    std::shared_ptr<const AudioClip> monoClip;    // used when the file cannot be re-read
    juce::File runtimeLibrary, modelFile;
    juce::File outputFolder;                     // one WAV per layer is written here
};

struct LayerJobLayer
{
    hs::Stem stem = hs::Stem::Other;
    juce::File audioFile;                        // stereo 16-bit WAV at 44.1 kHz
    float peak = 0.0f, rms = 0.0f;
    bool silent = true;                          // too quiet to transcribe
    std::shared_ptr<hs::Analysis> analysis;      // null when silent or when its analysis failed
    std::vector<float> peakMin, peakMax;         // mono min/max per kLayerPeakBlock samples (waveform overview)
    std::string error;                           // why this layer has no analysis (other than silence)
};

struct LayerJobOutput
{
    bool ok = false;
    std::string error;                           // "cancelled" when cancelled
    bool usedStereo = false;
    std::vector<LayerJobLayer> layers;           // all five stems, in hs::Stem order
};

/** Stage reported while the job runs: 0 = separating, 1 + hs::kNumStems = finding the notes of every
    layer (vocals and drums on a second thread, the instrument layers on this one). */
LayerJobOutput runLayerJob (const LayerJobInput& input, hs::StemSeparator& separator, hs::Engine& engine,
                            const hs::RunContext& ctx, std::atomic<int>& stage);

/** Reads a layer WAV as a mono clip (channels averaged) with its peak summary. Null on failure. */
std::shared_ptr<const AudioClip> loadLayerClip (const juce::File& wav);

/** Samples per entry of LayerJobLayer::peakMin / peakMax (about 23 ms at 44.1 kHz). */
constexpr int kLayerPeakBlock = 1024;

/** Below this peak a separated layer counts as silent (about -46 dBFS). */
constexpr float kSilentLayerPeak = 0.005f;

/** A layer this far below the whole song (RMS) holds only leakage from the others, so its notes are
    not looked for. Measured on the QA mix: real parts -4.8 to -9.2 dB, the empty bass layer -42.3 dB. */
constexpr float kLeakageBelowMixDb = -35.0f;

} // namespace humscribe::engine

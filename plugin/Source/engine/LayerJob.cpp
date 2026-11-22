#include "LayerJob.h"

#include "AudioImport.h"

#include <array>
#include <future>
#include <cmath>

namespace humscribe::engine
{
namespace
{
    /** Re-reads the imported range in stereo (first two channels; mono files give an empty right). */
    bool readStereo (const juce::File& file, juce::int64 skip, juce::int64 length, std::vector<float>& left,
                     std::vector<float>& right, double& rate, const hs::RunContext& ctx)
    {
        if (file == juce::File() || ! file.existsAsFile() || length <= 0)
            return false;

        juce::AudioFormatManager formats;   // this thread's own instance
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->numChannels < 1 || ! (reader->sampleRate > 0.0))
            return false;

        rate = reader->sampleRate;
        const int channels = (int) std::min<unsigned int> (2, reader->numChannels);
        left.assign ((size_t) length, 0.0f);
        if (channels == 2)
            right.assign ((size_t) length, 0.0f);
        else
            right.clear();

        constexpr int kChunk = 65536;
        juce::AudioBuffer<float> chunk ((int) reader->numChannels, kChunk);
        for (juce::int64 pos = 0; pos < length; pos += kChunk)
        {
            if (ctx.cancelled())
                return false;
            const int n = (int) std::min<juce::int64> (kChunk, length - pos);
            chunk.clear();
            reader->read (chunk.getArrayOfWritePointers(), (int) reader->numChannels, skip + pos, n);   // short reads stay silent
            std::copy (chunk.getReadPointer (0), chunk.getReadPointer (0) + n, left.begin() + pos);
            if (channels == 2)
                std::copy (chunk.getReadPointer (1), chunk.getReadPointer (1) + n, right.begin() + pos);
        }
        return true;
    }

    struct LayerWriter
    {
        std::unique_ptr<juce::AudioFormatWriter> writer;
        double sumSquares = 0.0;
        juce::int64 count = 0;
        float peak = 0.0f;
        std::vector<float> peakMin, peakMax;   // per kLayerPeakBlock samples
        float blockMin = 0.0f, blockMax = 0.0f;
        int inBlock = 0;
    };
}

LayerJobOutput runLayerJob (const LayerJobInput& input, hs::StemSeparator& separator, hs::Engine& engine,
                            const hs::RunContext& ctx, std::atomic<int>& stage)
{
    LayerJobOutput out;
    stage.store (0);

    auto sub = [&ctx] (float from, float to)
    {
        hs::RunContext c;
        c.cancel = ctx.cancel;
        c.progress = [&ctx, from, to] (float p) { ctx.report (from + (to - from) * juce::jlimit (0.0f, 1.0f, p)); };
        return c;
    };

    // 1. The separation model (loaded for each song on this thread, unloaded after separating).
    if (! separator.isLoaded())
    {
        std::string error;
        if (! separator.load (input.runtimeLibrary.getFullPathName().toStdString(),
                              input.modelFile.getFullPathName().toStdString(), error))
        {
            out.error = error;
            return out;
        }
    }

    // 2. Stereo source (falls back to the mono clip).
    std::vector<float> left, right;
    double rate = 0.0;
    out.usedStereo = readStereo (input.sourceFile, input.sourceSkip, input.sourceLength, left, right, rate, ctx);
    if (ctx.cancelled())
    {
        out.error = "cancelled";
        return out;
    }
    if (! out.usedStereo)
    {
        if (input.monoClip == nullptr || input.monoClip->samples.empty())
        {
            out.error = "There is no audio to separate.";
            return out;
        }
        left = input.monoClip->samples;
        right.clear();
        rate = input.monoClip->sampleRate;
    }

    // Loudness of the whole song, to tell a real layer from leakage.
    double mixSquares = 0.0;
    for (size_t i = 0; i < left.size(); ++i)
    {
        const float m = right.empty() ? left[i] : 0.5f * (left[i] + right[i]);
        mixSquares += (double) m * m;
    }
    const double mixRms = left.empty() ? 0.0 : std::sqrt (mixSquares / (double) left.size());

    // 3. Separate, streaming every layer into its own WAV file.
    if (! input.outputFolder.isDirectory() && ! input.outputFolder.createDirectory().wasOk())
    {
        out.error = "The temporary folder for separated layers could not be created.";
        return out;
    }

    std::array<LayerWriter, hs::kNumStems> writers;
    juce::WavAudioFormat wav;
    for (int s = 0; s < hs::kNumStems; ++s)
    {
        LayerJobLayer layer;
        layer.stem = (hs::Stem) s;
        layer.audioFile = input.outputFolder.getChildFile (juce::String (hs::stemName (layer.stem)) + ".wav");
        layer.audioFile.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (layer.audioFile);
        if (stream == nullptr || static_cast<juce::FileOutputStream*> (stream.get())->failedToOpen())
        {
            out.error = "The separated layers could not be saved in the temporary folder.";
            return out;
        }
        writers[(size_t) s].writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                                     .withSampleRate (hs::kSeparationSampleRate)
                                                                     .withNumChannels (2)
                                                                     .withBitsPerSample (16));
        if (writers[(size_t) s].writer == nullptr)
        {
            out.error = "The separated layers could not be saved in the temporary folder.";
            return out;
        }
        out.layers.push_back (layer);
    }

    std::string error;
    const auto sink = [&writers] (hs::Stem s, const float* l, const float* r, size_t n)
    {
        auto& w = writers[(size_t) s];
        for (size_t i = 0; i < n; ++i)
        {
            const float m = 0.5f * (l[i] + r[i]);
            w.sumSquares += (double) m * m;
            w.peak = std::max (w.peak, std::max (std::abs (l[i]), std::abs (r[i])));
            w.blockMin = w.inBlock == 0 ? m : std::min (w.blockMin, m);
            w.blockMax = w.inBlock == 0 ? m : std::max (w.blockMax, m);
            if (++w.inBlock == kLayerPeakBlock)
            {
                w.peakMin.push_back (w.blockMin);
                w.peakMax.push_back (w.blockMax);
                w.inBlock = 0;
            }
        }
        w.count += (juce::int64) n;
        const float* channels[2] = { l, r };
        return w.writer->writeFromFloatArrays (channels, 2, (int) n);
    };

    const bool separated = separator.separate (std::move (left), std::move (right), rate, sink, error, sub (0.0f, 0.55f));
    for (int s = 0; s < hs::kNumStems; ++s)
    {
        auto& w = writers[(size_t) s];
        w.writer.reset();   // flushes and closes the file
        auto& layer = out.layers[(size_t) s];
        layer.peak = w.peak;
        layer.rms = w.count > 0 ? (float) std::sqrt (w.sumSquares / (double) w.count) : 0.0f;
        layer.silent = layer.peak < kSilentLayerPeak
                    || (double) layer.rms < mixRms * std::pow (10.0, kLeakageBelowMixDb / 20.0);
        if (w.inBlock > 0)
        {
            w.peakMin.push_back (w.blockMin);
            w.peakMax.push_back (w.blockMax);
        }
        layer.peakMin = std::move (w.peakMin);
        layer.peakMax = std::move (w.peakMax);
    }
    // The model takes about 200 MB once loaded; give it back before the note analysis (and so a
    // DAW session does not keep it). Loading it again for the next song takes about a second.
    separator.unload();
    if (! separated)
    {
        out.error = error;
        return out;
    }

    // 4. Notes for every layer that is not silent. Vocals and drums (signal processing) run on a
    //    second thread while the instrument layers (one AI model, whose runs are serialised) run here.
    stage.store (1 + hs::kNumStems);   // "every layer"
    std::array<std::atomic<float>, hs::kNumStems> layerProgress {};
    int audible = 0;
    for (const auto& l : out.layers)
        audible += l.silent ? 0 : 1;
    auto reportOverall = [&]
    {
        float sum = 0.0f;
        for (const auto& p : layerProgress)
            sum += p.load();
        ctx.report (0.55f + 0.45f * (audible > 0 ? sum / (float) audible : 1.0f));
    };

    std::atomic<bool> cancelled { false };
    auto analyseLayer = [&] (LayerJobLayer& layer)
    {
        if (layer.silent || ctx.cancelled())
            return;
        const auto clip = loadLayerClip (layer.audioFile);
        if (clip == nullptr)
        {
            layer.error = "The separated audio could not be read back.";
            return;
        }
        hs::RunContext c;
        c.cancel = ctx.cancel;
        const auto index = (size_t) layer.stem;
        c.progress = [&layerProgress, &reportOverall, index] (float p)
        {
            layerProgress[index].store (juce::jlimit (0.0f, 1.0f, p));
            reportOverall();
        };
        const hs::AudioView view { clip->samples.data(), clip->samples.size(), clip->sampleRate };
        auto analysis = std::make_shared<hs::Analysis> (engine.analyze (view, hs::stemMode (layer.stem), c));
        layerProgress[index].store (1.0f);
        if (analysis->ok)
            layer.analysis = std::move (analysis);
        else if (analysis->error == "cancelled" || ctx.cancelled())
            cancelled.store (true);
        else
            layer.error = analysis->error;
    };

    auto side = std::async (std::launch::async, [&]
    {
        for (auto& layer : out.layers)
            if (hs::stemMode (layer.stem) != hs::Mode::Instrument)
                analyseLayer (layer);
    });
    for (auto& layer : out.layers)
        if (hs::stemMode (layer.stem) == hs::Mode::Instrument)
            analyseLayer (layer);
    side.get();

    if (cancelled.load() || ctx.cancelled())
    {
        out.error = "cancelled";
        return out;
    }

    ctx.report (1.0f);
    out.ok = true;
    return out;
}

std::shared_ptr<const AudioClip> loadLayerClip (const juce::File& wav)
{
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatReader> reader (format.createReaderFor (new juce::FileInputStream (wav), true));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels < 1)
        return nullptr;

    try
    {
        auto clip = std::make_shared<AudioClip>();
        clip->sampleRate = reader->sampleRate;
        clip->samples.assign ((size_t) reader->lengthInSamples, 0.0f);
        const int channels = (int) reader->numChannels;
        constexpr int kChunk = 65536;
        juce::AudioBuffer<float> chunk (channels, kChunk);
        const float gain = 1.0f / (float) channels;
        for (juce::int64 pos = 0; pos < reader->lengthInSamples; pos += kChunk)
        {
            const int n = (int) std::min<juce::int64> (kChunk, reader->lengthInSamples - pos);
            chunk.clear();
            if (! reader->read (chunk.getArrayOfWritePointers(), channels, pos, n))
                return nullptr;
            float* d = clip->samples.data() + pos;
            for (int c = 0; c < channels; ++c)
            {
                const float* src = chunk.getReadPointer (c);
                for (int i = 0; i < n; ++i)
                    d[i] += src[i] * gain;
            }
        }
        rebuildPeaks (*clip);
        return clip;
    }
    catch (const std::bad_alloc&)
    {
        return nullptr;
    }
}

} // namespace humscribe::engine

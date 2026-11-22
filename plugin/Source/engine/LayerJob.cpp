#include "LayerJob.h"

#include "AudioImport.h"

#include <array>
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
        layer.silent = layer.peak < kSilentLayerPeak;
    }
    // The model takes about 200 MB once loaded; give it back before the note analysis (and so a
    // DAW session does not keep it). Loading it again for the next song takes about a second.
    separator.unload();
    if (! separated)
    {
        out.error = error;
        return out;
    }

    // 4. Notes for every layer that is not silent.
    int audible = 0;
    for (const auto& l : out.layers)
        audible += l.silent ? 0 : 1;
    float at = 0.55f;
    const float step = audible > 0 ? 0.45f / (float) audible : 0.0f;

    for (auto& layer : out.layers)
    {
        if (layer.silent)
            continue;
        if (ctx.cancelled())
        {
            out.error = "cancelled";
            return out;
        }
        stage.store (1 + (int) layer.stem);

        const auto clip = loadLayerClip (layer.audioFile);
        if (clip == nullptr)
        {
            layer.error = "The separated audio could not be read back.";
            at += step;
            continue;
        }
        const hs::AudioView view { clip->samples.data(), clip->samples.size(), clip->sampleRate };
        auto analysis = std::make_shared<hs::Analysis> (engine.analyze (view, hs::stemMode (layer.stem), sub (at, at + step)));
        at += step;
        if (analysis->ok)
            layer.analysis = std::move (analysis);
        else if (analysis->error == "cancelled" || ctx.cancelled())
        {
            out.error = "cancelled";
            return out;
        }
        else
            layer.error = analysis->error;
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

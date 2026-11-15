#include "hs/Engine.h"

#include "hs/BasicPitch.h"
#include "hs/Drums.h"
#include "hs/NoteOps.h"
#include "hs/Tempo.h"
#include "hs/Voice.h"

#include <cmath>
#include <exception>
#include <mutex>

namespace hs
{

struct Engine::Impl
{
    std::mutex aiMutex;
    std::string runtimePath;
    std::vector<uint8_t> modelBytes;
    BasicPitchModel model;
    std::string aiError;

    bool ensureAi (std::string& error)
    {
        std::lock_guard<std::mutex> lock (aiMutex);

        if (model.isLoaded())
            return true;

        if (modelBytes.empty())
        {
            error = "The AI model is not configured.";
            return false;
        }

        std::string loadError;
        if (! model.load (runtimePath, modelBytes.data(), modelBytes.size(), loadError))
        {
            aiError = loadError;
            error = loadError;
            return false;
        }

        aiError.clear();
        return true;
    }
};

Engine::Engine() : impl (std::make_unique<Impl>()) {}
Engine::~Engine() = default;

void Engine::configureAi (const std::string& runtimeLibraryPathUtf8, const void* modelData, size_t modelBytes)
{
    std::lock_guard<std::mutex> lock (impl->aiMutex);
    impl->model.unload();
    impl->runtimePath = runtimeLibraryPathUtf8;
    const auto* bytes = static_cast<const uint8_t*> (modelData);
    impl->modelBytes.assign (bytes, bytes + (modelData != nullptr ? modelBytes : 0));
}

bool Engine::isAiAvailable (std::string* whyNot)
{
    std::string error;
    const bool ok = impl->ensureAi (error);
    if (! ok && whyNot != nullptr)
        *whyNot = error;
    return ok;
}

void Engine::releaseAi()
{
    std::lock_guard<std::mutex> lock (impl->aiMutex);
    impl->model.unload();
}

Analysis Engine::analyze (AudioView audio, Mode mode, const RunContext& ctx)
{
    Analysis result;
    result.mode = mode;
    result.duration = audio.duration();

    if (audio.empty() || audio.sampleRate < 4000.0)
    {
        result.error = "There is no audio to analyse.";
        return result;
    }

    if (result.duration < 0.15)
    {
        result.error = "The recording is too short to analyse.";
        return result;
    }

    try
    {
        // Leave the last few percent of the progress bar for tempo estimation.
        RunContext inner;
        inner.cancel = ctx.cancel;
        inner.progress = [&ctx] (float p) { ctx.report (0.92f * p); };

        switch (mode)
        {
            case Mode::Voice:
                result.voice = analyzeVoice (audio, inner);
                break;

            case Mode::Drums:
                result.drums = analyzeDrums (audio, inner);
                break;

            case Mode::Instrument:
            {
                std::string error;
                if (! impl->ensureAi (error))
                {
                    result.error = "The AI engine could not start: " + error;
                    return result;
                }

                std::lock_guard<std::mutex> lock (impl->aiMutex);
                if (! impl->model.analyze (audio, result.poly, error, inner))
                {
                    result.error = error.empty() ? "The AI analysis failed." : error;
                    return result;
                }
                break;
            }
        }

        if (ctx.cancelled())
        {
            result.error = "cancelled";
            return result;
        }

        RunContext tempoCtx;
        tempoCtx.cancel = ctx.cancel;
        result.bpm = estimateTempo (audio, tempoCtx);
        if (! std::isfinite (result.bpm) || result.bpm < 0.0)
            result.bpm = 0.0;

        if (ctx.cancelled())
        {
            result.error = "cancelled";
            return result;
        }

        ctx.report (1.0f);
        result.ok = true;
    }
    catch (const std::bad_alloc&)
    {
        result = {};
        result.mode = mode;
        result.error = "Not enough memory to analyse this recording. Try a shorter one.";
    }
    catch (const std::exception& e)
    {
        result.ok = false;
        result.error = std::string ("Analysis failed: ") + e.what();
    }

    return result;
}

std::vector<Note> Engine::decode (const Analysis& analysis, const Settings& settings)
{
    std::vector<Note> notes;
    if (! analysis.ok)
        return notes;

    switch (analysis.mode)
    {
        case Mode::Voice:      notes = decodeVoice (analysis.voice, settings.voice); break;
        case Mode::Drums:      notes = decodeDrums (analysis.drums, settings.drums); break;
        case Mode::Instrument: notes = decodePoly (analysis.poly, settings.instrument); break;
    }

    // Defensive clean-up so every consumer gets valid, ordered notes.
    for (auto& n : notes)
    {
        n.pitch = n.pitch < 0 ? 0 : (n.pitch > 127 ? 127 : n.pitch);
        n.velocity = n.velocity < 0.01f ? 0.01f : (n.velocity > 1.0f ? 1.0f : n.velocity);
        if (n.start < 0.0) n.start = 0.0;
        if (analysis.duration > 0.0 && n.end > analysis.duration) n.end = analysis.duration;
    }
    removeShort (notes, 1e-3);
    sortNotes (notes);
    removeOverlaps (notes);
    return notes;
}

} // namespace hs

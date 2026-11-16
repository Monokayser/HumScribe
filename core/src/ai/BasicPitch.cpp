// Basic Pitch inference on ONNX Runtime, opened at run time through the C API.
// Windowing and stitching follow basic_pitch/inference.py (see tools/python/make_reference.py).
#include "hs/BasicPitch.h"
#include "hs/Resampler.h"

#include "BasicPitchInternal.h"
#include "DynamicLibrary.h"

#include <onnxruntime_c_api.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <new>
#include <thread>

namespace hs
{
namespace bp
{
RuntimeTuning& runtimeTuning()
{
    static RuntimeTuning tuning;
    return tuning;
}
}

namespace
{
    constexpr const char* kRuntimeName = "ONNX Runtime";

    int automaticThreadCount()
    {
        const unsigned hw = std::thread::hardware_concurrency();
        const int half = (int) (hw / 2);
        return std::max (1, std::min (4, half));
    }
}

struct BasicPitchModel::Impl
{
    bp::DynamicLibrary library;
    const OrtApi* api = nullptr;
    OrtEnv* env = nullptr;
    OrtSession* session = nullptr;
    OrtMemoryInfo* memoryInfo = nullptr;

    ~Impl() { release(); }

    void release() noexcept
    {
        if (api != nullptr)
        {
            if (session != nullptr)    api->ReleaseSession (session);
            if (memoryInfo != nullptr) api->ReleaseMemoryInfo (memoryInfo);
            if (env != nullptr)        api->ReleaseEnv (env);
        }
        session = nullptr;
        memoryInfo = nullptr;
        env = nullptr;
        api = nullptr;
        library.close();
    }

    /** Consumes `status`. Returns true when it was OK (null). */
    bool check (OrtStatus* status, std::string& detail) const
    {
        if (status == nullptr)
            return true;
        const char* message = api->GetErrorMessage (status);
        detail = message != nullptr ? message : "unknown error";
        api->ReleaseStatus (status);
        return false;
    }

    bool load (const std::string& runtimePath, const void* modelData, size_t modelBytes, std::string& error);
    bool verifyModelSignature (std::string& detail);
    bool runBatch (float* input, int batch, std::vector<float>& noteOut, std::vector<float>& onsetOut, std::string& detail);
};

bool BasicPitchModel::Impl::load (const std::string& runtimePath, const void* modelData, size_t modelBytes, std::string& error)
{
    release();

    if (modelData == nullptr || modelBytes == 0)
    {
        error = "The AI model is missing. [no model data]";
        return false;
    }

    if (! library.open (runtimePath, "OrtGetApiBase", error))
        return false;

    using GetApiBaseFn = const OrtApiBase* (ORT_API_CALL*) (void);
    const auto getApiBase = reinterpret_cast<GetApiBaseFn> (library.symbol ("OrtGetApiBase"));
    const OrtApiBase* base = getApiBase != nullptr ? getApiBase() : nullptr;
    if (base == nullptr || base->GetApi == nullptr)
    {
        release();
        error = "The AI runtime (ONNX Runtime) did not start. [OrtGetApiBase returned null: " + runtimePath + "]";
        return false;
    }

    api = base->GetApi (ORT_API_VERSION);
    if (api == nullptr)
    {
        const char* version = base->GetVersionString != nullptr ? base->GetVersionString() : nullptr;
        const std::string found = version != nullptr ? version : "unknown";
        library.close();
        error = "The installed AI runtime (ONNX Runtime " + found + ") is too old for this version of HumScribe; "
                "reinstalling HumScribe should fix this. [needs ONNX Runtime 1." + std::to_string (ORT_API_VERSION)
              + " or newer (C API version " + std::to_string (ORT_API_VERSION) + "); " + runtimePath + "]";
        return false;
    }

    std::string detail;
    if (! check (api->CreateEnv (ORT_LOGGING_LEVEL_ERROR, "HumScribe", &env), detail))
    {
        release();
        error = "The AI runtime (ONNX Runtime) could not be initialised. [CreateEnv: " + detail + "]";
        return false;
    }

    const auto& tuning = bp::runtimeTuning();
    OrtSessionOptions* options = nullptr;
    bool ok = check (api->CreateSessionOptions (&options), detail);
    const int threads = tuning.intraOpThreads > 0 ? std::min (tuning.intraOpThreads, 64) : automaticThreadCount();
    if (ok) ok = check (api->SetSessionGraphOptimizationLevel (options, ORT_ENABLE_ALL), detail);
    if (ok) ok = check (api->SetIntraOpNumThreads (options, threads), detail);
    if (ok) ok = check (api->SetInterOpNumThreads (options, 1), detail);
    if (ok) ok = check (api->SetSessionExecutionMode (options, ORT_SEQUENTIAL), detail);
    if (ok) ok = check (api->SetSessionLogSeverityLevel (options, ORT_LOGGING_LEVEL_ERROR), detail);
    if (ok && ! tuning.cpuArena) ok = check (api->DisableCpuMemArena (options), detail);
    if (ok) ok = check (api->AddSessionConfigEntry (options, "session.intra_op.allow_spinning", tuning.allowSpinning ? "1" : "0"), detail);
    if (ok) ok = check (api->AddSessionConfigEntry (options, "session.inter_op.allow_spinning", tuning.allowSpinning ? "1" : "0"), detail);

    if (! ok)
    {
        if (options != nullptr)
            api->ReleaseSessionOptions (options);
        release();
        error = "The AI runtime (ONNX Runtime) rejected its settings. [" + detail + "]";
        return false;
    }

    ok = check (api->CreateSessionFromArray (env, modelData, modelBytes, options, &session), detail);
    api->ReleaseSessionOptions (options);
    if (! ok)
    {
        release();
        error = "The AI model file is damaged or is not the Basic Pitch model; reinstalling HumScribe should restore it. ["
              + std::string (kRuntimeName) + ": " + detail + "]";
        return false;
    }

    if (! verifyModelSignature (detail))
    {
        release();
        error = "The AI model file is not the Basic Pitch model this version of HumScribe expects. [" + detail + "]";
        return false;
    }

    if (! check (api->CreateCpuMemoryInfo (OrtDeviceAllocator, OrtMemTypeDefault, &memoryInfo), detail))
    {
        release();
        error = "The AI runtime (ONNX Runtime) could not be initialised. [CreateCpuMemoryInfo: " + detail + "]";
        return false;
    }

    return true;
}

bool BasicPitchModel::Impl::verifyModelSignature (std::string& detail)
{
    OrtAllocator* allocator = nullptr;
    if (! check (api->GetAllocatorWithDefaultOptions (&allocator), detail))
        return false;

    auto nameAt = [&] (bool input, size_t index, std::string& name) -> bool
    {
        char* raw = nullptr;
        OrtStatus* status = input ? api->SessionGetInputName (session, index, allocator, &raw)
                                  : api->SessionGetOutputName (session, index, allocator, &raw);
        if (! check (status, detail))
            return false;
        name = raw != nullptr ? raw : "";
        if (raw != nullptr)
            api->AllocatorFree (allocator, raw);
        return true;
    };

    size_t numInputs = 0, numOutputs = 0;
    if (! check (api->SessionGetInputCount (session, &numInputs), detail)
        || ! check (api->SessionGetOutputCount (session, &numOutputs), detail))
        return false;

    std::string name;
    if (numInputs != 1 || ! nameAt (true, 0, name) || name != bp::kInputName)
    {
        if (detail.empty())
            detail = "expected one input named " + std::string (bp::kInputName) + ", found " + std::to_string (numInputs)
                   + (numInputs > 0 ? " (first: " + name + ")" : std::string());
        return false;
    }

    bool hasNote = false, hasOnset = false;
    for (size_t i = 0; i < numOutputs; ++i)
    {
        if (! nameAt (false, i, name))
            return false;
        hasNote = hasNote || name == bp::kNoteOutputName;
        hasOnset = hasOnset || name == bp::kOnsetOutputName;
    }
    if (! hasNote || ! hasOnset)
    {
        detail = "outputs " + std::string (bp::kNoteOutputName) + " / " + bp::kOnsetOutputName + " not found";
        return false;
    }

    // Input must be [batch, 43844, 1] float.
    OrtTypeInfo* typeInfo = nullptr;
    if (! check (api->SessionGetInputTypeInfo (session, 0, &typeInfo), detail))
        return false;
    const OrtTensorTypeAndShapeInfo* tensorInfo = nullptr;
    bool ok = check (api->CastTypeInfoToTensorInfo (typeInfo, &tensorInfo), detail) && tensorInfo != nullptr;
    ONNXTensorElementDataType type = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
    size_t rank = 0;
    int64_t dims[3] = { 0, 0, 0 };
    if (ok) ok = check (api->GetTensorElementType (tensorInfo, &type), detail);
    if (ok) ok = check (api->GetDimensionsCount (tensorInfo, &rank), detail);
    if (ok && rank == 3) ok = check (api->GetDimensions (tensorInfo, dims, 3), detail);
    api->ReleaseTypeInfo (typeInfo);
    if (! ok)
        return false;
    if (type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || rank != 3 || dims[1] != bp::kWindowSamples || dims[2] != 1)
    {
        detail = "unexpected input shape/type (rank " + std::to_string (rank) + ", dims " + std::to_string (dims[1])
               + " x " + std::to_string (dims[2]) + ")";
        return false;
    }
    return true;
}

bool BasicPitchModel::Impl::runBatch (float* input, int batch, std::vector<float>& noteOut, std::vector<float>& onsetOut,
                                      std::string& detail)
{
    const int64_t shape[3] = { batch, bp::kWindowSamples, 1 };
    const size_t inputCount = (size_t) batch * bp::kWindowSamples;
    OrtValue* inputValue = nullptr;
    if (! check (api->CreateTensorWithDataAsOrtValue (memoryInfo, input, inputCount * sizeof (float), shape, 3,
                                                      ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &inputValue), detail))
        return false;

    const char* inputNames[1] = { bp::kInputName };
    const char* outputNames[2] = { bp::kNoteOutputName, bp::kOnsetOutputName };
    OrtValue* outputs[2] = { nullptr, nullptr };
    bool ok = check (api->Run (session, nullptr, inputNames, &inputValue, 1, outputNames, 2, outputs), detail);
    api->ReleaseValue (inputValue);

    const size_t expected = (size_t) batch * bp::kWindowFrames * bp::kNumPitches;
    std::vector<float>* targets[2] = { &noteOut, &onsetOut };
    for (int k = 0; k < 2 && ok; ++k)
    {
        OrtTensorTypeAndShapeInfo* info = nullptr;
        size_t count = 0;
        ok = check (api->GetTensorTypeAndShape (outputs[k], &info), detail);
        if (ok)
        {
            ok = check (api->GetTensorShapeElementCount (info, &count), detail);
            api->ReleaseTensorTypeAndShapeInfo (info);
        }
        if (ok && count != expected)
        {
            detail = "output " + std::string (outputNames[k]) + " has " + std::to_string (count) + " values, expected "
                   + std::to_string (expected);
            ok = false;
        }
        void* data = nullptr;
        if (ok)
            ok = check (api->GetTensorMutableData (outputs[k], &data), detail) && data != nullptr;
        if (ok)
            targets[k]->assign (static_cast<const float*> (data), static_cast<const float*> (data) + expected);
    }

    for (auto* v : outputs)
        if (v != nullptr)
            api->ReleaseValue (v);
    return ok;
}

//==============================================================================
BasicPitchModel::BasicPitchModel() : impl (std::make_unique<Impl>()) {}

BasicPitchModel::~BasicPitchModel()
{
    try { impl.reset(); } catch (...) {}
}

bool BasicPitchModel::load (const std::string& runtimeLibraryPathUtf8, const void* modelData, size_t modelBytes, std::string& error)
{
    try
    {
        return impl->load (runtimeLibraryPathUtf8, modelData, modelBytes, error);
    }
    catch (const std::bad_alloc&)
    {
        impl->release();
        error = "There is not enough memory to start the AI engine.";
    }
    catch (const std::exception& e)
    {
        impl->release();
        error = std::string ("The AI engine could not be started. [") + e.what() + "]";
    }
    catch (...)
    {
        impl->release();
        error = "The AI engine could not be started. [unknown exception]";
    }
    return false;
}

bool BasicPitchModel::isLoaded() const
{
    return impl->session != nullptr;
}

void BasicPitchModel::unload()
{
    impl->release();
}

bool BasicPitchModel::analyze (AudioView audio, PolyAnalysis& out, std::string& error, const RunContext& ctx)
{
    try
    {
        if (! isLoaded())
        {
            error = "The AI model is not loaded.";
            return false;
        }

        if (audio.empty() || ! (audio.sampleRate > 0.0) || ! std::isfinite (audio.sampleRate))
        {
            error = "There is no audio to analyse.";
            return false;
        }

        if (ctx.cancelled())
        {
            error = "cancelled";
            return false;
        }

        // Non-finite samples would smear across the resampling filter: zero them first,
        // copying only when there is something to fix.
        std::vector<float> sanitised;
        const float* source = audio.data;
        for (size_t i = 0; i < audio.size; ++i)
        {
            if ((i & 0xfffff) == 0 && ctx.cancelled())   // ~1 M samples between checks
            {
                error = "cancelled";
                return false;
            }
            if (! std::isfinite (audio.data[i]))
            {
                sanitised.assign (audio.data, audio.data + audio.size);
                for (auto& s : sanitised)
                    if (! std::isfinite (s))
                        s = 0.0f;
                source = sanitised.data();
                break;
            }
        }

        std::vector<float> x;
        if (! resample (source, audio.size, audio.sampleRate, bp::kSampleRate, x, ctx, 0.0f, 0.03f))
        {
            error = ctx.cancelled() ? "cancelled" : "The audio could not be converted for analysis.";
            return false;
        }
        std::vector<float>().swap (sanitised);
        ctx.report (0.03f);

        PolyAnalysis result;
        // Stitched frames advance by kHopSamples per 142 frames, i.e. ~86.58 fps on average
        // (not the model's nominal 86.13); decodePoly uses Basic Pitch's own frame->time map.
        result.frameRate = bp::kSampleRate * bp::kFramesPerWindow / (double) bp::kHopSamples;
        result.numFrames = bp::expectedFrames (x.size());
        const size_t cells = (size_t) result.numFrames * bp::kNumPitches;
        result.note.assign (cells, 0.0f);
        result.onset.assign (cells, 0.0f);

        const int numWindows = (result.numFrames + bp::kFramesPerWindow - 1) / bp::kFramesPerWindow;
        const int batchLimit = std::max (1, std::min (16, bp::runtimeTuning().batchSize));
        std::vector<float> input ((size_t) batchLimit * bp::kWindowSamples);
        std::vector<int> batchWindows;
        std::vector<float> noteOut, onsetOut;
        const long long total = (long long) x.size();

        auto stitch = [&] (int window, const float* noteWin, const float* onsetWin)
        {
            for (int j = bp::kTrimFrames; j < bp::kWindowFrames - bp::kTrimFrames; ++j)
            {
                const int frame = window * bp::kFramesPerWindow + (j - bp::kTrimFrames);
                if (frame >= result.numFrames)
                    break;
                float* dstNote = result.note.data() + (size_t) frame * bp::kNumPitches;
                float* dstOnset = result.onset.data() + (size_t) frame * bp::kNumPitches;
                const float* srcNote = noteWin + (size_t) j * bp::kNumPitches;
                const float* srcOnset = onsetWin + (size_t) j * bp::kNumPitches;
                for (int p = 0; p < bp::kNumPitches; ++p)
                {
                    const float n = srcNote[p], o = srcOnset[p];
                    dstNote[p] = std::isfinite (n) ? std::min (1.0f, std::max (0.0f, n)) : 0.0f;
                    dstOnset[p] = std::isfinite (o) ? std::min (1.0f, std::max (0.0f, o)) : 0.0f;
                }
            }
        };

        int window = 0;
        while (window < numWindows)
        {
            if (ctx.cancelled())
            {
                error = "cancelled";
                return false;
            }

            // Gather up to batchLimit non-silent windows. Window w covers padded samples
            // [w*hop, w*hop + 43844); the padding is overlap/2 zeros in front of the audio.
            batchWindows.clear();
            while (window < numWindows && (int) batchWindows.size() < batchLimit)
            {
                float* dst = input.data() + batchWindows.size() * (size_t) bp::kWindowSamples;
                const long long first = (long long) window * bp::kHopSamples - bp::kLeadInSamples;
                bool silent = true;
                for (int i = 0; i < bp::kWindowSamples; ++i)
                {
                    const long long k = first + i;
                    const float v = (k >= 0 && k < total) ? x[(size_t) k] : 0.0f;
                    dst[i] = v;
                    silent = silent && v == 0.0f;
                }
                // The model hallucinates notes on exact digital silence; leave those frames at zero.
                if (! silent)
                    batchWindows.push_back (window);
                ++window;
            }

            if (! batchWindows.empty())
            {
                std::string detail;
                if (! impl->runBatch (input.data(), (int) batchWindows.size(), noteOut, onsetOut, detail))
                {
                    error = "The AI analysis failed. [" + std::string (kRuntimeName) + ": " + detail + "]";
                    return false;
                }
                const size_t stride = (size_t) bp::kWindowFrames * bp::kNumPitches;
                for (size_t b = 0; b < batchWindows.size(); ++b)
                    stitch (batchWindows[b], noteOut.data() + b * stride, onsetOut.data() + b * stride);
            }

            ctx.report (0.03f + 0.97f * (float) window / (float) std::max (1, numWindows));
        }

        if (ctx.cancelled())
        {
            error = "cancelled";
            return false;
        }

        out = std::move (result);
        ctx.report (1.0f);
        return true;
    }
    catch (const std::bad_alloc&)
    {
        error = "There is not enough memory to analyse this recording; try a shorter selection.";
    }
    catch (const std::exception& e)
    {
        error = std::string ("The AI analysis failed. [") + e.what() + "]";
    }
    catch (...)
    {
        error = "The AI analysis failed. [unknown exception]";
    }
    return false;
}

} // namespace hs

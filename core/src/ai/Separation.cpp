// Music source separation (Spleeter 5 stems) on ONNX Runtime, opened at run time through the C API.
//
// Signal path, matching spleeter/model/__init__.py (5stems.json):
//   * 44.1 kHz stereo; 4096 zeros are prepended (so the first samples are fully overlapped).
//   * STFT: 4096-sample periodic Hann frames, hop 1024; bins 0..1023 (0..11 kHz) feed the network.
//   * The network sees 512-frame segments (about 11.9 s; the last one zero-padded) and returns ratio
//     masks for the five stems (computed inside the ONNX graph, see tools/python/convert_spleeter.py).
//   * Above bin 1023 (11 kHz) each frame uses the average of its mask ("mask_extension": "average"),
//     so the stems keep the full bandwidth and still add up to the mix.
//   * Inverse STFT by overlap-add with the same window, divided by the window-power sum (1.5).
// Output is streamed: samples are handed to the sink as soon as every frame covering them is done.
#include "hs/Separation.h"
#include "hs/Resampler.h"
#include "hs/WavIO.h"

#include "DynamicLibrary.h"
#include "dsp/DspCommon.h"

#include <onnxruntime_c_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <new>
#include <thread>

namespace hs
{
namespace
{
    constexpr int kFrame = 4096;
    constexpr int kHop = 1024;
    constexpr int kBins = kFrame / 2 + 1;   // 2049
    constexpr int kModelBins = 1024;
    constexpr int kSegmentFrames = 512;
    constexpr float kWindowPowerSum = 1.5f; // sum of squared periodic Hann windows at hop N/4
    constexpr const char* kInputName = "x";
    constexpr const char* kOutputName = "masks";

    /** Every logical core but one (separation is a job the user waits for; one core stays free for
        the DAW). Measured on 4 cores / 8 threads: 8 threads 0.15x real time, 4 threads 0.18x. */
    int separationThreadCount()
    {
        const int hw = (int) std::thread::hardware_concurrency();
        return std::max (1, std::min (16, hw - 1));
    }
}

const char* stemName (Stem s)
{
    switch (s)
    {
        case Stem::Vocals: return "Vocals";
        case Stem::Piano:  return "Piano";
        case Stem::Drums:  return "Drums";
        case Stem::Bass:   return "Bass";
        case Stem::Other:  return "Other";
        case Stem::Count:  break;
    }
    return "Other";
}

Mode stemMode (Stem s)
{
    switch (s)
    {
        case Stem::Vocals: return Mode::Voice;
        case Stem::Drums:  return Mode::Drums;
        default:           return Mode::Instrument;
    }
}

struct StemSeparator::Impl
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

    bool check (OrtStatus* status, std::string& detail) const
    {
        if (status == nullptr)
            return true;
        const char* message = api->GetErrorMessage (status);
        detail = message != nullptr ? message : "unknown error";
        api->ReleaseStatus (status);
        return false;
    }

    bool load (const std::string& runtimePath, const std::string& modelPath, std::string& error);
    bool verifyModel (std::string& detail);
    bool run (float* input, std::vector<float>& masks, std::string& detail);
};

bool StemSeparator::Impl::load (const std::string& runtimePath, const std::string& modelPath, std::string& error)
{
    release();

    std::vector<char> model;
    {
        std::FILE* f = detail::openFile (modelPath, "rb");
        if (f == nullptr)
        {
            error = "The layer separation model is not installed. Reinstall HumScribe with \"Layer separation\" "
                    "ticked. [missing: " + modelPath + "]";
            return false;
        }
        std::fseek (f, 0, SEEK_END);
        const long size = std::ftell (f);
        std::fseek (f, 0, SEEK_SET);
        bool readOk = size > 1024;
        if (readOk)
        {
            try { model.resize ((size_t) size); }
            catch (const std::bad_alloc&) { readOk = false; }
        }
        readOk = readOk && std::fread (model.data(), 1, model.size(), f) == model.size();
        std::fclose (f);
        if (! readOk)
        {
            error = "The layer separation model could not be read; reinstalling HumScribe should fix this. [" + modelPath + "]";
            return false;
        }
    }

    if (! library.open (runtimePath, "OrtGetApiBase", error))
        return false;

    using GetApiBaseFn = const OrtApiBase* (ORT_API_CALL*) (void);
    const auto getApiBase = reinterpret_cast<GetApiBaseFn> (library.symbol ("OrtGetApiBase"));
    const OrtApiBase* base = getApiBase != nullptr ? getApiBase() : nullptr;
    api = base != nullptr && base->GetApi != nullptr ? base->GetApi (ORT_API_VERSION) : nullptr;
    if (api == nullptr)
    {
        library.close();
        error = "The AI runtime (ONNX Runtime) did not start or is too old; reinstalling HumScribe should fix this. ["
                + runtimePath + "]";
        return false;
    }

    std::string detail;
    if (! check (api->CreateEnv (ORT_LOGGING_LEVEL_ERROR, "HumScribe", &env), detail))
    {
        release();
        error = "The AI runtime (ONNX Runtime) could not be initialised. [CreateEnv: " + detail + "]";
        return false;
    }

    OrtSessionOptions* options = nullptr;
    bool ok = check (api->CreateSessionOptions (&options), detail);
    if (ok) ok = check (api->SetSessionGraphOptimizationLevel (options, ORT_ENABLE_ALL), detail);
    if (ok) ok = check (api->SetIntraOpNumThreads (options, separationThreadCount()), detail);
    if (ok) ok = check (api->SetInterOpNumThreads (options, 1), detail);
    if (ok) ok = check (api->SetSessionExecutionMode (options, ORT_SEQUENTIAL), detail);
    if (ok) ok = check (api->DisableCpuMemArena (options), detail);   // give memory back after a song
    if (ok) ok = check (api->AddSessionConfigEntry (options, "session.intra_op.allow_spinning", "0"), detail);
    if (ok) ok = check (api->CreateSessionFromArray (env, model.data(), model.size(), options, &session), detail);
    if (options != nullptr)
        api->ReleaseSessionOptions (options);
    if (! ok)
    {
        release();
        error = "The layer separation model is damaged; reinstalling HumScribe should fix this. [ONNX Runtime: " + detail + "]";
        return false;
    }

    if (! verifyModel (detail))
    {
        release();
        error = "The layer separation model is not the one this version of HumScribe expects. [" + detail + "]";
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

bool StemSeparator::Impl::verifyModel (std::string& detail)
{
    OrtAllocator* allocator = nullptr;
    if (! check (api->GetAllocatorWithDefaultOptions (&allocator), detail))
        return false;

    size_t numInputs = 0, numOutputs = 0;
    if (! check (api->SessionGetInputCount (session, &numInputs), detail)
        || ! check (api->SessionGetOutputCount (session, &numOutputs), detail))
        return false;
    if (numInputs != 1 || numOutputs != 1)
    {
        detail = "expected 1 input and 1 output, found " + std::to_string (numInputs) + " and " + std::to_string (numOutputs);
        return false;
    }

    auto nameOf = [&] (bool input) -> std::string
    {
        char* raw = nullptr;
        OrtStatus* status = input ? api->SessionGetInputName (session, 0, allocator, &raw)
                                  : api->SessionGetOutputName (session, 0, allocator, &raw);
        std::string ignored;
        if (! check (status, ignored))
            return {};
        std::string name = raw != nullptr ? raw : "";
        if (raw != nullptr)
            api->AllocatorFree (allocator, raw);
        return name;
    };
    if (nameOf (true) != kInputName || nameOf (false) != kOutputName)
    {
        detail = "input/output names do not match (expected x -> masks)";
        return false;
    }

    // Input [2, segments, 512, 1024] float.
    OrtTypeInfo* typeInfo = nullptr;
    if (! check (api->SessionGetInputTypeInfo (session, 0, &typeInfo), detail))
        return false;
    const OrtTensorTypeAndShapeInfo* info = nullptr;
    bool ok = check (api->CastTypeInfoToTensorInfo (typeInfo, &info), detail) && info != nullptr;
    size_t rank = 0;
    int64_t dims[4] = {};
    ONNXTensorElementDataType type = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
    if (ok) ok = check (api->GetTensorElementType (info, &type), detail);
    if (ok) ok = check (api->GetDimensionsCount (info, &rank), detail);
    if (ok && rank == 4) ok = check (api->GetDimensions (info, dims, 4), detail);
    api->ReleaseTypeInfo (typeInfo);
    if (! ok)
        return false;
    if (type != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || rank != 4 || dims[0] != 2 || dims[2] != kSegmentFrames || dims[3] != kModelBins)
    {
        detail = "unexpected input shape (rank " + std::to_string (rank) + ")";
        return false;
    }
    return true;
}

bool StemSeparator::Impl::run (float* input, std::vector<float>& masks, std::string& detail)
{
    const int64_t shape[4] = { 2, 1, kSegmentFrames, kModelBins };
    const size_t count = (size_t) 2 * kSegmentFrames * kModelBins;
    OrtValue* inputValue = nullptr;
    if (! check (api->CreateTensorWithDataAsOrtValue (memoryInfo, input, count * sizeof (float), shape, 4,
                                                      ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &inputValue), detail))
        return false;

    const char* inputNames[1] = { kInputName };
    const char* outputNames[1] = { kOutputName };
    OrtValue* output = nullptr;
    bool ok = check (api->Run (session, nullptr, inputNames, &inputValue, 1, outputNames, 1, &output), detail);
    api->ReleaseValue (inputValue);
    if (! ok)
        return false;

    float* data = nullptr;
    OrtTensorTypeAndShapeInfo* info = nullptr;
    size_t elements = 0;
    ok = check (api->GetTensorMutableData (output, (void**) &data), detail)
      && check (api->GetTensorTypeAndShape (output, &info), detail)
      && check (api->GetTensorShapeElementCount (info, &elements), detail);
    if (info != nullptr)
        api->ReleaseTensorTypeAndShapeInfo (info);
    const size_t expected = (size_t) kNumStems * count;
    if (ok && (data == nullptr || elements != expected))
    {
        detail = "unexpected output size " + std::to_string (elements) + " (expected " + std::to_string (expected) + ")";
        ok = false;
    }
    if (ok)
        masks.assign (data, data + expected);   // [stem][channel][frame][bin]
    api->ReleaseValue (output);
    return ok;
}

//==============================================================================
StemSeparator::StemSeparator() : impl (std::make_unique<Impl>()) {}
StemSeparator::~StemSeparator() = default;

bool StemSeparator::load (const std::string& runtimePath, const std::string& modelPath, std::string& error)
{
    try
    {
        return impl->load (runtimePath, modelPath, error);
    }
    catch (const std::exception& e)
    {
        impl->release();
        error = std::string ("The layer separation model could not be loaded. [") + e.what() + "]";
        return false;
    }
}

bool StemSeparator::isLoaded() const { return impl->session != nullptr; }
void StemSeparator::unload() { impl->release(); }

bool StemSeparator::separate (StereoView input, const StemSink& sink, std::string& error, const RunContext& ctx)
{
    if (input.left == nullptr || input.numSamples == 0)
    {
        error = "There is no audio to separate.";
        return false;
    }
    try
    {
        std::vector<float> l (input.left, input.left + input.numSamples), r;
        if (input.right != nullptr && input.right != input.left)
            r.assign (input.right, input.right + input.numSamples);
        return separate (std::move (l), std::move (r), input.sampleRate, sink, error, ctx);
    }
    catch (const std::bad_alloc&)
    {
        error = "There is not enough memory to separate this file. Try a shorter file.";
        return false;
    }
}

bool StemSeparator::separate (std::vector<float>&& left, std::vector<float>&& right, double sampleRate, const StemSink& sink,
                              std::string& error, const RunContext& ctx)
{
    if (! isLoaded())
    {
        error = "The layer separation model is not loaded.";
        return false;
    }
    if (left.empty() || ! (sampleRate >= 1000.0 && sampleRate <= 1.0e6) || ! sink
        || (! right.empty() && right.size() != left.size()))
    {
        error = "There is no audio to separate.";
        return false;
    }

    try
    {
        // 1. 44.1 kHz, sanitised (NaN/Inf -> 0, clamped). Mono is used for both channels.
        std::vector<float> l = std::move (left), r = std::move (right);
        const bool mono = r.empty();
        if (std::abs (sampleRate - kSeparationSampleRate) > 0.5)
        {
            std::vector<float> out;
            if (! resample (l.data(), l.size(), sampleRate, kSeparationSampleRate, out, ctx, 0.0f, mono ? 0.04f : 0.02f))
            {
                error = ctx.cancelled() ? "cancelled" : "The audio could not be resampled for separation.";
                return false;
            }
            l.swap (out);
            if (! mono)
            {
                out.clear();
                if (! resample (r.data(), r.size(), sampleRate, kSeparationSampleRate, out, ctx, 0.02f, 0.04f))
                {
                    error = ctx.cancelled() ? "cancelled" : "The audio could not be resampled for separation.";
                    return false;
                }
                r.swap (out);
                r.resize (l.size(), 0.0f);
            }
        }
        if (mono)
            r = l;
        for (auto* v : { &l, &r })
            for (auto& s : *v)
                s = std::isfinite (s) ? std::clamp (s, -4.0f, 4.0f) : 0.0f;

        const size_t length = l.size();
        // Padded domain: 4096 zeros, then the signal. Frames cover [f*hop, f*hop + 4096).
        const size_t paddedLength = length + kFrame;
        const size_t numFrames = (paddedLength + kHop - 1) / kHop;                 // every sample covered
        const size_t numSegments = (numFrames + kSegmentFrames - 1) / kSegmentFrames;

        auto paddedSample = [&] (const std::vector<float>& x, size_t m) -> float
        {
            return m >= (size_t) kFrame && m - kFrame < length ? x[m - kFrame] : 0.0f;
        };

        const dsp::Fft fft (kFrame);
        const auto window = dsp::hannWindow (kFrame);
        std::vector<float> re (kFrame), im (kFrame);

        // Spectra of the current segment: [frame][bin] for each channel.
        const size_t segBins = (size_t) kSegmentFrames * kBins;
        std::vector<float> specLRe (segBins), specLIm (segBins), specRRe (segBins), specRIm (segBins);
        std::vector<float> modelInput ((size_t) 2 * kSegmentFrames * kModelBins);
        std::vector<float> masks;

        // Overlap-add accumulators per stem and channel, in the padded domain, holding samples from
        // `olaStart` on; trimmed after each segment.
        std::array<std::vector<float>, kNumStems> olaL, olaR;
        size_t olaStart = 0;      // padded index of ola[0]
        size_t emitted = 0;       // padded index up to which output was handed to the sink
        const float scale = 1.0f / ((float) kFrame * kWindowPowerSum);   // inverse FFT is unnormalised

        std::vector<float> outL, outR;

        for (size_t seg = 0; seg < numSegments; ++seg)
        {
            if (ctx.cancelled())
            {
                error = "cancelled";
                return false;
            }

            const size_t firstFrame = seg * kSegmentFrames;
            const size_t framesHere = std::min ((size_t) kSegmentFrames, numFrames - firstFrame);

            // 2. STFT of both channels at once (re = left, im = right), then split.
            std::fill (modelInput.begin(), modelInput.end(), 0.0f);
            for (size_t f = 0; f < framesHere; ++f)
            {
                const size_t start = (firstFrame + f) * kHop;
                for (int i = 0; i < kFrame; ++i)
                {
                    re[(size_t) i] = paddedSample (l, start + (size_t) i) * window[(size_t) i];
                    im[(size_t) i] = paddedSample (r, start + (size_t) i) * window[(size_t) i];
                }
                fft.transform (re.data(), im.data(), false);
                const size_t o = f * kBins;
                fft.splitTwoReal (re.data(), im.data(), &specLRe[o], &specLIm[o], &specRRe[o], &specRIm[o]);
                for (int b = 0; b < kModelBins; ++b)
                {
                    const size_t bi = o + (size_t) b;
                    modelInput[f * kModelBins + (size_t) b] = std::sqrt (specLRe[bi] * specLRe[bi] + specLIm[bi] * specLIm[bi]);
                    modelInput[((size_t) kSegmentFrames + f) * kModelBins + (size_t) b] = std::sqrt (specRRe[bi] * specRRe[bi] + specRIm[bi] * specRIm[bi]);
                }
            }

            // 3. Masks for the five stems.
            std::string detail;
            if (! impl->run (modelInput.data(), masks, detail))
            {
                error = "Layer separation failed. [ONNX Runtime: " + detail + "]";
                return false;
            }

            // 4. Masked inverse STFT of every stem, overlap-added.
            const size_t segEnd = (firstFrame + framesHere - 1) * kHop + kFrame;   // padded end of the last frame
            for (int s = 0; s < kNumStems; ++s)
            {
                auto& al = olaL[(size_t) s];
                auto& ar = olaR[(size_t) s];
                if (al.size() < segEnd - olaStart)
                {
                    al.resize (segEnd - olaStart, 0.0f);
                    ar.resize (segEnd - olaStart, 0.0f);
                }
                const float* maskL = &masks[((size_t) s * 2 + 0) * kSegmentFrames * kModelBins];
                const float* maskR = &masks[((size_t) s * 2 + 1) * kSegmentFrames * kModelBins];

                for (size_t f = 0; f < framesHere; ++f)
                {
                    const size_t o = f * kBins;
                    // Z = A + iB for the two real outputs. Bins above 1023 use the frame's mean mask.
                    std::fill (re.begin(), re.end(), 0.0f);
                    std::fill (im.begin(), im.end(), 0.0f);
                    float meanL = 0.0f, meanR = 0.0f;
                    for (int b = 0; b < kModelBins; ++b)
                    {
                        meanL += maskL[f * kModelBins + (size_t) b];
                        meanR += maskR[f * kModelBins + (size_t) b];
                    }
                    meanL /= (float) kModelBins;
                    meanR /= (float) kModelBins;
                    for (int b = 0; b < kBins; ++b)
                    {
                        const float ml = b < kModelBins ? maskL[f * kModelBins + (size_t) b] : meanL;
                        const float mr = b < kModelBins ? maskR[f * kModelBins + (size_t) b] : meanR;
                        const float aRe = specLRe[o + (size_t) b] * ml, aIm = specLIm[o + (size_t) b] * ml;
                        const float bRe = specRRe[o + (size_t) b] * mr, bIm = specRIm[o + (size_t) b] * mr;
                        // bin k: A + iB
                        re[(size_t) b] = aRe - bIm;
                        im[(size_t) b] = aIm + bRe;
                        if (b > 0 && b < kFrame / 2)
                        {
                            // bin n-k: conj(A) + i conj(B)
                            re[(size_t) (kFrame - b)] = aRe + bIm;
                            im[(size_t) (kFrame - b)] = -aIm + bRe;
                        }
                    }
                    fft.transform (re.data(), im.data(), true);

                    const size_t start = (firstFrame + f) * kHop - olaStart;
                    for (int i = 0; i < kFrame; ++i)
                    {
                        const float w = window[(size_t) i] * scale;
                        al[start + (size_t) i] += re[(size_t) i] * w;
                        ar[start + (size_t) i] += im[(size_t) i] * w;
                    }
                }
            }

            // 5. Emit what no later frame touches: padded samples below the next frame's start.
            const bool last = seg + 1 == numSegments;
            const size_t completeUpTo = last ? paddedLength : (firstFrame + framesHere) * kHop;
            const size_t from = std::max (emitted, (size_t) kFrame);   // skip the 4096 prepended zeros
            if (completeUpTo > from)
            {
                const size_t n = completeUpTo - from;
                for (int s = 0; s < kNumStems; ++s)
                {
                    const float* pl = olaL[(size_t) s].data() + (from - olaStart);
                    const float* pr = olaR[(size_t) s].data() + (from - olaStart);
                    outL.assign (pl, pl + n);
                    outR.assign (pr, pr + n);
                    if (! sink ((Stem) s, outL.data(), outR.data(), n))
                    {
                        error = "The separated audio could not be stored (the disk may be full).";
                        return false;
                    }
                }
                emitted = completeUpTo;
            }

            // Drop the samples that were handed out.
            const size_t keepFrom = std::max (emitted, olaStart);
            if (keepFrom > olaStart)
            {
                const size_t drop = keepFrom - olaStart;
                for (int s = 0; s < kNumStems; ++s)
                {
                    auto& al = olaL[(size_t) s];
                    auto& ar = olaR[(size_t) s];
                    const size_t d = std::min (drop, al.size());
                    al.erase (al.begin(), al.begin() + (std::ptrdiff_t) d);
                    ar.erase (ar.begin(), ar.begin() + (std::ptrdiff_t) d);
                }
                olaStart = keepFrom;
            }

            ctx.report (0.04f + 0.96f * (float) (seg + 1) / (float) numSegments);
        }
        return true;
    }
    catch (const std::bad_alloc&)
    {
        error = "There is not enough memory to separate this file. Try a shorter file.";
        return false;
    }
    catch (const std::exception& e)
    {
        error = std::string ("Layer separation failed. [") + e.what() + "]";
        return false;
    }
}

} // namespace hs

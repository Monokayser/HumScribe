// Failure paths: the plugin must report clear errors and never crash the host.
#include "AiTestSupport.h"

#include <atomic>
#include <cmath>
#include <limits>
#include <random>

using namespace hs;
using namespace hs_ai_test;

namespace
{
    bool contains (const std::string& text, const char* part) { return text.find (part) != std::string::npos; }

    void expectLoadFailure (const char* label, const std::string& runtime, const void* data, size_t size, const char* mustMention)
    {
        BasicPitchModel model;
        std::string error;
        const bool ok = model.load (runtime, data, size, error);
        std::printf ("    %-22s -> %s\n", label, error.c_str());
        HS_CHECK (! ok);
        HS_CHECK (! model.isLoaded());
        HS_CHECK (! error.empty());
        if (mustMention != nullptr)
            HS_CHECK_MSG (contains (error, mustMention), error);

        // Analyze on the failed model reports an error instead of crashing.
        const std::vector<float> audio (22050, 0.1f);
        PolyAnalysis out;
        std::string analyzeError;
        HS_CHECK (! model.analyze ({ audio.data(), audio.size(), 22050.0 }, out, analyzeError));
        HS_CHECK (! analyzeError.empty());
    }
}

HS_TEST (failure_bad_runtime_paths)
{
    const auto& bytes = modelBytes();
    HS_REQUIRE (! bytes.empty());
    expectLoadFailure ("missing file", "C:/HumScribe/does/not/exist/onnxruntime.dll", bytes.data(), bytes.size(), "missing");
    expectLoadFailure ("empty path", "", bytes.data(), bytes.size(), nullptr);
    expectLoadFailure ("relative path", "onnxruntime.dll", bytes.data(), bytes.size(), "full path");
    expectLoadFailure ("directory", HS_TEST_DATA_DIR, bytes.data(), bytes.size(), "missing");
    expectLoadFailure ("invalid UTF-8", std::string ("C:/\xff\xfe/onnxruntime.dll"), bytes.data(), bytes.size(), nullptr);
#ifdef _WIN32
    expectLoadFailure ("non-ORT DLL", "C:\\Windows\\System32\\kernel32.dll", bytes.data(), bytes.size(), "not ONNX Runtime");
    expectLoadFailure ("non-DLL file", HS_TEST_MODEL_FILE, bytes.data(), bytes.size(), "could not be opened");
#endif
}

#ifdef _WIN32
// Windows 11 ships its own, older onnxruntime.dll in System32 (1.17 here). It must be
// rejected with its version named, and its presence in the process must not stop ours.
HS_TEST (failure_other_onnxruntime_versions)
{
    const char* systemOrt = "C:\\Windows\\System32\\onnxruntime.dll";
    if (GetFileAttributesA (systemOrt) == INVALID_FILE_ATTRIBUTES)
    {
        std::printf ("    no %s on this machine; skipped\n", systemOrt);
        return;
    }

    const auto& bytes = modelBytes();
    expectLoadFailure ("System32 ORT 1.17", systemOrt, bytes.data(), bytes.size(), "too old");

    // Simulate another plugin that loaded the system copy first.
    HMODULE other = LoadLibraryExA (systemOrt, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    HS_REQUIRE (other != nullptr);
    {
        BasicPitchModel model;
        std::string error;
        const bool ok = loadModel (model, error);
        std::printf ("    with System32 copy already loaded: %s\n", ok ? "loaded our own copy" : error.c_str());
        HS_CHECK (ok);
        if (ok)
        {
            const auto audio = hs_test::synthPiano ({ { 0.2, 0.8, 64, 0.8f } }, 44100.0, 1.2);
            const auto notes = transcribe (model, audio, 44100.0);
            HS_CHECK (notes.size() >= 1 && notes[0].pitch == 64);
        }
    }
    FreeLibrary (other);
}
#endif

HS_TEST (failure_bad_model_bytes)
{
    const auto& bytes = modelBytes();
    HS_REQUIRE (! bytes.empty());

    std::vector<uint8_t> garbage (64 * 1024);
    std::mt19937 rng (5);
    for (auto& b : garbage)
        b = (uint8_t) (rng() & 0xFF);
    expectLoadFailure ("random bytes", HS_TEST_ORT_LIBRARY, garbage.data(), garbage.size(), "model");

    const std::vector<uint8_t> truncated (bytes.begin(), bytes.begin() + (std::ptrdiff_t) (bytes.size() / 2));
    expectLoadFailure ("truncated model", HS_TEST_ORT_LIBRARY, truncated.data(), truncated.size(), "model");

    const std::vector<uint8_t> tiny (bytes.begin(), bytes.begin() + 16);
    expectLoadFailure ("16-byte model", HS_TEST_ORT_LIBRARY, tiny.data(), tiny.size(), "model");

    expectLoadFailure ("null model", HS_TEST_ORT_LIBRARY, nullptr, 1234, "model");
    expectLoadFailure ("zero-length model", HS_TEST_ORT_LIBRARY, bytes.data(), 0, "model");

    // A failure leaves the object reusable.
    BasicPitchModel model;
    std::string error;
    HS_CHECK (! model.load (HS_TEST_ORT_LIBRARY, garbage.data(), garbage.size(), error));
    HS_CHECK (loadModel (model, error));
    HS_CHECK (model.isLoaded());
}

HS_TEST (failure_analyze_before_load_and_after_unload)
{
    BasicPitchModel model;
    const std::vector<float> audio (44100, 0.1f);
    PolyAnalysis out;
    std::string error;
    HS_CHECK (! model.analyze ({ audio.data(), audio.size(), 44100.0 }, out, error));
    std::printf ("    before load: %s\n", error.c_str());
    HS_CHECK (! error.empty());

    HS_REQUIRE (loadModel (model, error));
    model.unload();
    model.unload();  // idempotent
    HS_CHECK (! model.isLoaded());
    error.clear();
    HS_CHECK (! model.analyze ({ audio.data(), audio.size(), 44100.0 }, out, error));
    HS_CHECK (! error.empty());
}

HS_TEST (failure_hostile_audio)
{
    auto& model = sharedModel();
    HS_REQUIRE (model.isLoaded());
    std::string error;
    PolyAnalysis out;

    // Empty / invalid views.
    HS_CHECK (! model.analyze ({ nullptr, 0, 44100.0 }, out, error));
    std::printf ("    empty audio: %s\n", error.c_str());
    const std::vector<float> one (1, 0.5f);
    error.clear();
    HS_CHECK (! model.analyze ({ one.data(), one.size(), 0.0 }, out, error));
    HS_CHECK (! model.analyze ({ one.data(), one.size(), std::numeric_limits<double>::quiet_NaN() }, out, error));

    // One sample: valid, just no frames.
    HS_CHECK (model.analyze ({ one.data(), one.size(), 44100.0 }, out, error));
    HS_CHECK (out.numFrames == 0);
    HS_CHECK (decodePoly (out, {}).empty());

    // Exact digital silence: skipped windows, all zero, no notes.
    const std::vector<float> silence (44100 * 5, 0.0f);
    HS_CHECK (model.analyze ({ silence.data(), silence.size(), 44100.0 }, out, error));
    HS_CHECK (out.numFrames > 400);
    float peak = 0.0f;
    for (float v : out.note) peak = std::max (peak, v);
    for (float v : out.onset) peak = std::max (peak, v);
    HS_CHECK (peak == 0.0f);
    HS_CHECK (decodePoly (out, {}).empty());

    // NaN / Inf sprinkled into a real note: outputs stay finite and the note is still found.
    auto audio = hs_test::synthPiano ({ { 0.3, 1.5, 67, 0.8f } }, 44100.0, 2.5);
    for (size_t i = 1000; i < audio.size(); i += 9973)
        audio[i] = (i / 9973) % 2 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    HS_CHECK (model.analyze ({ audio.data(), audio.size(), 44100.0 }, out, error));
    bool finite = true;
    for (float v : out.note) finite = finite && std::isfinite (v) && v >= 0.0f && v <= 1.0f;
    HS_CHECK (finite);
    const auto notes = decodePoly (out, {});
    bool found67 = false;
    for (const auto& n : notes) found67 = found67 || (n.pitch == 67 && std::abs (n.start - 0.3) < 0.05);
    HS_CHECK (found67);

    // DC, full-scale clipping and absurd levels: must not fail or produce non-finite output.
    std::vector<float> dc (44100 * 3, 0.7f);
    std::vector<float> square (44100 * 3);
    for (size_t i = 0; i < square.size(); ++i)
        square[i] = (i / 100) % 2 ? 1.0f : -1.0f;
    std::vector<float> huge (44100 * 3);
    for (size_t i = 0; i < huge.size(); ++i)
        huge[i] = 1.0e6f * (float) std::sin (2.0 * hs_test::kPi * 220.0 * (double) i / 44100.0);
    for (const auto* signal : { &dc, &square, &huge })
    {
        HS_CHECK (model.analyze ({ signal->data(), signal->size(), 44100.0 }, out, error));
        bool ok = true;
        for (float v : out.note) ok = ok && std::isfinite (v);
        for (float v : out.onset) ok = ok && std::isfinite (v);
        HS_CHECK (ok);
        const auto n = decodePoly (out, {});
        std::printf ("    hostile signal: %d frames, %zu notes\n", out.numFrames, n.size());
    }

    // Shorter than one model window (0.4 s) still transcribes.
    const auto shortClip = hs_test::synthPiano ({ { 0.05, 0.35, 72, 0.8f } }, 48000.0, 0.4);
    HS_CHECK (model.analyze ({ shortClip.data(), shortClip.size(), 48000.0 }, out, error));
    InstrumentSettings s;
    s.minNoteMs = 60.0f;
    const auto shortNotes = decodePoly (out, s);
    std::printf ("    0.4 s clip: %d frames, notes:", out.numFrames);
    for (const auto& n : shortNotes) std::printf (" %d@%.3f", n.pitch, n.start);
    std::printf ("\n");
    HS_CHECK (shortNotes.size() == 1 && shortNotes[0].pitch == 72);
}

HS_TEST (failure_cancellation)
{
    auto& model = sharedModel();
    HS_REQUIRE (model.isLoaded());
    const auto audio = busyAudio (44100.0, 20.0);

    PolyAnalysis out;
    out.numFrames = -7;  // sentinel: must be untouched on cancellation
    std::atomic<bool> cancel { false };
    std::vector<float> progress;
    RunContext ctx;
    ctx.cancel = &cancel;
    ctx.progress = [&] (float p)
    {
        progress.push_back (p);
        if (p > 0.3f)
            cancel = true;
    };

    std::string error;
    const double t0 = nowMs();
    HS_CHECK (! model.analyze ({ audio.data(), audio.size(), 44100.0 }, out, error, ctx));
    const double elapsed = nowMs() - t0;
    HS_CHECK (error == "cancelled");
    HS_CHECK (out.numFrames == -7);
    HS_CHECK (! progress.empty() && progress.back() < 0.6f);
    std::printf ("    cancelled after %.0f ms at progress %.2f\n", elapsed, progress.empty() ? -1.0f : progress.back());

    // Pre-cancelled.
    error.clear();
    HS_CHECK (! model.analyze ({ audio.data(), audio.size(), 44100.0 }, out, error, ctx));
    HS_CHECK (error == "cancelled");

    // Full run: progress is monotonic and reaches 1; the model still works after cancelling.
    cancel = false;
    progress.clear();
    ctx.progress = [&] (float p) { progress.push_back (p); };
    HS_CHECK (model.analyze ({ audio.data(), audio.size(), 44100.0 }, out, error, ctx));
    bool monotonic = true;
    for (size_t i = 1; i < progress.size(); ++i)
        monotonic = monotonic && progress[i] >= progress[i - 1];
    HS_CHECK (monotonic);
    HS_CHECK (! progress.empty() && progress.back() == 1.0f);
    HS_CHECK (progress.size() >= 10);
}

HS_TEST (failure_load_unload_cycles)
{
    const auto audio = hs_test::synthPiano ({ { 0.2, 0.9, 60, 0.8f }, { 0.2, 0.9, 64, 0.8f } }, 44100.0, 1.5);
    BasicPitchModel model;
    std::string error;

    // Warm-up cycle so one-time allocations (CRT, ORT statics) are not counted as leaks.
    HS_REQUIRE (loadModel (model, error));
    HS_REQUIRE (transcribe (model, audio, 44100.0).size() >= 2);
    model.unload();

    const auto before = memoryUsage();
    constexpr int kCycles = 12;
    for (int i = 0; i < kCycles; ++i)
    {
        HS_REQUIRE (loadModel (model, error));
        HS_CHECK (transcribe (model, audio, 44100.0).size() >= 2);
        model.unload();
    }
    const auto after = memoryUsage();
    const double growth = after.privateMB - before.privateMB;
    std::printf ("    %d load/analyze/unload cycles: private %.1f -> %.1f MB, working set %.1f -> %.1f MB\n", kCycles,
                 before.privateMB, after.privateMB, before.workingSetMB, after.workingSetMB);
    HS_METRIC ("load_unload_private_growth_mb_per_cycle", growth / kCycles);
    HS_CHECK (growth / kCycles < 1.0);

    // A second, independent instance alongside the first (two plugin instances).
    BasicPitchModel other;
    HS_CHECK (loadModel (model, error));
    HS_CHECK (loadModel (other, error));
    HS_CHECK (transcribe (other, audio, 44100.0).size() >= 2);
    other.unload();
    HS_CHECK (transcribe (model, audio, 44100.0).size() >= 2);
}

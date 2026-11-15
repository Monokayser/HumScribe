// Speed and memory measurements. For clean memory numbers run this file's tests in their own
// process:  hs_tests_ai perf_
#include "AiTestSupport.h"

#include <algorithm>
#include <thread>

using namespace hs;
using namespace hs_ai_test;

namespace
{
    double timeAnalyze (BasicPitchModel& model, const std::vector<float>& audio, double rate, PolyAnalysis* out = nullptr)
    {
        PolyAnalysis analysis;
        std::string error;
        const double t0 = nowMs();
        const bool ok = model.analyze ({ audio.data(), audio.size(), rate }, analysis, error);
        const double ms = nowMs() - t0;
        if (! ok)
            std::printf ("    analyze failed: %s\n", error.c_str());
        if (out != nullptr)
            *out = std::move (analysis);
        return ok ? ms : -1.0;
    }

    struct TuningScope
    {
        bp::RuntimeTuning saved = bp::runtimeTuning();
        ~TuningScope() { bp::runtimeTuning() = saved; }
    };
}

HS_TEST (perf_load_time_speed_and_memory)
{
    const auto audio = busyAudio (44100.0);
    (void) modelBytes();

    const auto m0 = memoryUsage();
    BasicPitchModel model;
    std::string error;
    const double t0 = nowMs();
    HS_REQUIRE (loadModel (model, error));
    const double loadMs = nowMs() - t0;
    const auto m1 = memoryUsage();

    const double firstMs = timeAnalyze (model, audio, 44100.0);
    const auto m2 = memoryUsage();
    const double secondMs = timeAnalyze (model, audio, 44100.0);
    const auto m3 = memoryUsage();
    model.unload();
    const auto m4 = memoryUsage();

    std::printf ("    hardware threads %u; load %.0f ms; 30 s analysis %.0f ms (first), %.0f ms (second)\n",
                 std::thread::hardware_concurrency(), loadMs, firstMs, secondMs);
    std::printf ("    working set MB: before %.1f, loaded %.1f, after analysis %.1f / %.1f, unloaded %.1f\n", m0.workingSetMB,
                 m1.workingSetMB, m2.workingSetMB, m3.workingSetMB, m4.workingSetMB);
    std::printf ("    private MB:     before %.1f, loaded %.1f, after analysis %.1f / %.1f, unloaded %.1f\n", m0.privateMB,
                 m1.privateMB, m2.privateMB, m3.privateMB, m4.privateMB);

    HS_METRIC ("load_ms", loadMs);
    HS_METRIC ("analyze_30s_ms", secondMs);
    HS_METRIC ("x_realtime_30s", 30000.0 / secondMs);
    HS_METRIC ("working_set_growth_after_load_mb", m1.workingSetMB - m0.workingSetMB);
    HS_METRIC ("working_set_growth_after_analysis_mb", m3.workingSetMB - m0.workingSetMB);
    HS_METRIC ("private_growth_after_load_mb", m1.privateMB - m0.privateMB);
    HS_METRIC ("private_growth_after_analysis_mb", m3.privateMB - m0.privateMB);
    HS_METRIC ("private_after_unload_vs_before_mb", m4.privateMB - m0.privateMB);
    HS_CHECK (secondMs > 0.0 && secondMs < 30000.0);
}

HS_TEST (perf_batch_threads_spinning)
{
    TuningScope scope;
    const auto audio = busyAudio (44100.0);
    std::string error;

    struct Config { int batch, threads; bool spin; };
    const Config configs[] = { { 1, 0, false }, { 2, 0, false }, { 4, 0, false }, { 8, 0, false },
                               { 1, 2, false }, { 1, 4, false }, { 1, 0, true }, { 4, 0, true } };
    for (const auto& c : configs)
    {
        bp::runtimeTuning().batchSize = c.batch;
        bp::runtimeTuning().intraOpThreads = c.threads;
        bp::runtimeTuning().allowSpinning = c.spin;
        BasicPitchModel model;
        HS_REQUIRE (loadModel (model, error));
        timeAnalyze (model, audio, 44100.0);  // warm-up
        double best = 1e18;
        for (int r = 0; r < 2; ++r)
            best = std::min (best, timeAnalyze (model, audio, 44100.0));
        std::printf ("    batch %d, threads %s, spinning %s: 30 s in %.0f ms (%.1fx real time)\n", c.batch,
                     c.threads == 0 ? "auto" : std::to_string (c.threads).c_str(), c.spin ? "on " : "off", best, 30000.0 / best);
    }
}

HS_TEST (perf_cpu_arena)
{
    TuningScope scope;
    const auto audio = busyAudio (44100.0);
    std::string error;

    for (bool arena : { false, true, false })
    {
        bp::runtimeTuning().cpuArena = arena;
        const auto m0 = memoryUsage();
        BasicPitchModel model;
        HS_REQUIRE (loadModel (model, error));
        const auto m1 = memoryUsage();
        const double ms = timeAnalyze (model, audio, 44100.0);
        const auto m2 = memoryUsage();
        model.unload();
        std::printf ("    arena %-3s: private +%.1f MB loaded, +%.1f MB idle after analysis; working set +%.1f / +%.1f MB; %.0f ms\n",
                     arena ? "on" : "off", m1.privateMB - m0.privateMB, m2.privateMB - m0.privateMB,
                     m1.workingSetMB - m0.workingSetMB, m2.workingSetMB - m0.workingSetMB, ms);
        HS_METRIC (arena ? "idle_private_after_analysis_arena_on_mb" : "idle_private_after_analysis_arena_off_mb",
                   m2.privateMB - m0.privateMB);
    }
}

HS_TEST (perf_ten_minute_clip)
{
    auto& model = sharedModel();
    HS_REQUIRE (model.isLoaded());

    const auto chunk = busyAudio (44100.0);
    std::vector<float> audio;
    audio.reserve (chunk.size() * 20);
    for (int i = 0; i < 20; ++i)
        audio.insert (audio.end(), chunk.begin(), chunk.end());

    PolyAnalysis analysis;
    const auto m0 = memoryUsage();
    const double ms = timeAnalyze (model, audio, 44100.0, &analysis);
    const auto m1 = memoryUsage();
    HS_REQUIRE (ms > 0.0);

    const size_t resampled = (size_t) std::floor ((double) audio.size() * 22050.0 / 44100.0 + 0.5);
    HS_CHECK (analysis.numFrames == bp::expectedFrames (resampled));
    HS_CHECK (analysis.note.size() == (size_t) analysis.numFrames * 88);

    const double t0 = nowMs();
    const auto notes = decodePoly (analysis, {});
    const double decodeMs = nowMs() - t0;

    // The 30 s piece repeats 20 times, so the long clip should hold ~20x its notes.
    PolyAnalysis chunkAnalysis;
    timeAnalyze (model, chunk, 44100.0, &chunkAnalysis);
    const size_t chunkNotes = decodePoly (chunkAnalysis, {}).size();
    std::printf ("    10 min: %d frames in %.1f s (%.1fx real time), %zu notes (30 s alone: %zu), decode %.1f ms, "
                 "private +%.1f MB held by result\n", analysis.numFrames, ms / 1000.0, 600000.0 / ms, notes.size(), chunkNotes,
                 decodeMs, m1.privateMB - m0.privateMB);
    HS_METRIC ("analyze_10min_s", ms / 1000.0);
    HS_METRIC ("decode_10min_ms", decodeMs);
    HS_CHECK (std::abs ((double) notes.size() - 20.0 * chunkNotes) <= 0.1 * 20.0 * chunkNotes);
}

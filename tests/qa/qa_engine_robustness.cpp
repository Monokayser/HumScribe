// Independent QA: engine-level cancellation latency, long-clip cost and progress behaviour.
//
// docs/history/AGENT_BRIEF.md requires every analysis loop to poll cancellation at least every ~50 ms of
// work. The processor relies on it: cancelling, starting a new take, or closing the plugin waits
// for the analysis thread, and AnalysisWorker::shutdown() gives up (and kills the thread) after
// 20 s. These tests measure the time from setting the cancel flag to analyze() returning, at
// several points into a 10-minute clip (the import limit), at 48 kHz and 192 kHz.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Engine.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <thread>

namespace
{
using Clock = std::chrono::steady_clock;

std::vector<uint8_t> readModel()
{
    std::ifstream f (HS_TEST_MODEL_FILE, std::ios::binary);
    return std::vector<uint8_t> ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
}

/** A cheap, musically plausible long signal: a looping melody with some noise. */
std::vector<float> longClip (double sampleRate, double seconds)
{
    const size_t n = (size_t) (sampleRate * seconds);
    std::vector<float> x (n);
    uint32_t seed = 12345;
    double phase = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sampleRate;
        const int step = (int) (t * 4.0) % 8;
        const double hz = 220.0 * std::pow (2.0, (double) ((step * 5) % 12) / 12.0);
        phase += 2.0 * 3.14159265358979 * hz / sampleRate;
        if (phase > 6.283185307179586) phase -= 6.283185307179586;
        seed = seed * 1664525u + 1013904223u;
        const double noise = ((double) (seed >> 8) / 16777216.0 - 0.5) * 0.01;
        const double env = std::fmod (t * 4.0, 1.0) < 0.8 ? 0.4 : 0.0;
        x[i] = (float) (env * std::sin (phase) + noise);
    }
    return x;
}

struct CancelResult
{
    double latencyMs = 0.0;
    bool returnedOk = false;
    std::string error;
};

CancelResult cancelAfter (hs::Engine& engine, const std::vector<float>& clip, double rate, hs::Mode mode, int delayMs)
{
    std::atomic<bool> cancel { false };
    std::atomic<bool> done { false };
    hs::Analysis result;
    hs::RunContext ctx;
    ctx.cancel = &cancel;

    std::thread worker ([&]
    {
        result = engine.analyze ({ clip.data(), clip.size(), rate }, mode, ctx);
        done.store (true);
    });

    std::this_thread::sleep_for (std::chrono::milliseconds (delayMs));
    const auto t0 = Clock::now();
    cancel.store (true);
    while (! done.load())
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    CancelResult r;
    r.latencyMs = std::chrono::duration<double, std::milli> (Clock::now() - t0).count();
    worker.join();
    r.returnedOk = result.ok;
    r.error = result.error;
    return r;
}

const char* modeName (hs::Mode m)
{
    return m == hs::Mode::Voice ? "voice" : m == hs::Mode::Drums ? "drums" : "instrument";
}

void runCancelMatrix (double rate)
{
    const auto clip = longClip (rate, 600.0);
    const auto model = readModel();
    hs::Engine engine;
    engine.configureAi (HS_TEST_ORT_LIBRARY, model.data(), model.size());

    for (auto mode : { hs::Mode::Voice, hs::Mode::Drums, hs::Mode::Instrument })
    {
        // Full run first: total time and monotonic progress.
        float lastProgress = 0.0f;
        bool monotonic = true;
        hs::RunContext ctx;
        ctx.progress = [&] (float p) { if (p + 1e-6f < lastProgress) monotonic = false; lastProgress = p; };
        const auto t0 = Clock::now();
        const auto full = engine.analyze ({ clip.data(), clip.size(), rate }, mode, ctx);
        const double fullMs = std::chrono::duration<double, std::milli> (Clock::now() - t0).count();
        HS_CHECK_MSG (full.ok, full.error);
        HS_CHECK (monotonic);
        HS_CHECK_NEAR (lastProgress, 1.0, 1e-6);
        std::printf ("    %s @ %.0f Hz, 600 s clip: full analysis %.0f ms (%.1fx real time)\n", modeName (mode), rate, fullMs, 600000.0 / fullMs);

        double worst = 0.0;
        for (int delayMs : { 50, 300, 1500, 4000 })
        {
            const auto r = cancelAfter (engine, clip, rate, mode, delayMs);
            std::printf ("      cancel after %4d ms -> returned in %7.1f ms (ok=%d, error=\"%s\")\n", delayMs, r.latencyMs,
                         (int) r.returnedOk, r.error.c_str());
            if (! r.returnedOk)
                HS_CHECK_MSG (r.error == "cancelled", "a cancelled analysis must report \"cancelled\", got: " + r.error);
            worst = std::max (worst, r.latencyMs);
        }

        char name[96];
        std::snprintf (name, sizeof (name), "cancel_latency_worst_ms_%s_%.0fHz", modeName (mode), rate);
        HS_METRIC (name, worst);
        // Generous bound (5x the brief's ~50 ms polling rule) so only real non-polling stages fail.
        HS_CHECK_MSG (worst <= 250.0, std::string (name) + " = " + std::to_string (worst) + " ms (limit 250 ms)");
    }
}
} // namespace

HS_TEST (qa_cancel_latency_600s_48k)
{
    runCancelMatrix (48000.0);
}

HS_TEST (qa_cancel_latency_600s_192k)
{
    runCancelMatrix (192000.0);
}

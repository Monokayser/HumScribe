// Tempo estimation on synthetic drum loops (TestSignals.h). Not real-world proof.
#include "hs_test.h"
#include "TestSignals.h"

#include "hs/Tempo.h"

#include <chrono>
#include <string>

using namespace hs_test;

namespace
{
    std::vector<RefHit> loop (double bpm, double seconds, int variant)
    {
        std::vector<RefHit> h;
        const double step = 60.0 / bpm / 4.0;
        const char* kick  = variant == 0 ? "x.......x.x....." : "x...x...x...x...";
        const char* snare = "....x.......x...";
        const char* hat   = variant == 0 ? "x.x.x.x.x.x.x.x." : "..x...x...x...x.";
        for (int i = 0; 0.25 + i * step < seconds - 0.5; ++i)
        {
            const double t = 0.25 + i * step;
            if (kick[i % 16] == 'x')  h.push_back ({ t, DrumKind::Kick, 0.9f });
            if (snare[i % 16] == 'x') h.push_back ({ t, DrumKind::Snare, 0.85f });
            if (hat[i % 16] == 'x')   h.push_back ({ t, DrumKind::ClosedHat, 0.6f });
        }
        return h;
    }
}

HS_TEST (tempo_synthetic_loops_within_1_5_percent)
{
    int exact = 0, halfOrDouble = 0, wrong = 0, total = 0;
    for (int variant = 0; variant < 2; ++variant)
    {
        for (double bpm : { 80.0, 100.0, 120.0, 128.0, 140.0, 160.0 })
        {
            const auto audio = synthDrums (loop (bpm, 12.0, variant), 44100.0, 12.0);
            const double est = hs::estimateTempo ({ audio.data(), audio.size(), 44100.0 });
            const auto near = [&] (double target) { return std::abs (est - target) <= 0.015 * target; };
            const char* verdict = "WRONG";
            ++total;
            if (near (bpm)) { ++exact; verdict = "exact"; }
            else if (near (bpm * 2.0) || near (bpm * 0.5)) { ++halfOrDouble; verdict = "half/double"; }
            else ++wrong;
            std::printf ("    %s loop %5.1f BPM -> %7.2f  (%+.2f %%)  %s\n", variant == 0 ? "rock " : "house", bpm, est,
                         100.0 * (est - bpm) / bpm, verdict);
        }
    }
    HS_METRIC ("tempo_exact_count", exact);
    HS_METRIC ("tempo_half_double_count", halfOrDouble);
    HS_METRIC ("tempo_wrong_count", wrong);
    HS_METRIC ("tempo_cases", total);
    HS_CHECK (wrong == 0);
    HS_CHECK (exact >= total - 2);
}

HS_TEST (tempo_zero_without_a_confident_pulse)
{
    const double sr = 44100.0;
    std::vector<float> silence ((size_t) (8.0 * sr), 0.0f);
    HS_CHECK (hs::estimateTempo ({ silence.data(), silence.size(), sr }) == 0.0);

    const auto shortLoop = synthDrums (loop (120.0, 2.5, 0), sr, 2.5);
    HS_CHECK (hs::estimateTempo ({ shortLoop.data(), shortLoop.size(), sr }) == 0.0);

    HumOptions o;
    o.noiseDb = -30.0;
    const auto noise = synthHum ({}, sr, 8.0, o);
    const double noiseBpm = hs::estimateTempo ({ noise.data(), noise.size(), sr });
    std::printf ("    noise -> %.2f BPM\n", noiseBpm);
    HS_CHECK (noiseBpm == 0.0);

    // Free-time humming: irregular note lengths, no pulse.
    std::mt19937 rng (3);
    std::uniform_real_distribution<double> len (0.18, 1.1), gap (0.0, 0.35);
    std::vector<RefNote> notes;
    double t = 0.3;
    while (t < 11.0)
    {
        const double d = len (rng);
        notes.push_back ({ t, t + d, 55 + (int) (rng() % 12), 0.8f });
        t += d + gap (rng);
    }
    const auto hum = synthHum (notes, sr, 12.0);
    const double humBpm = hs::estimateTempo ({ hum.data(), hum.size(), sr });
    std::printf ("    free-time hum -> %.2f BPM\n", humBpm);
    HS_METRIC ("tempo_free_time_hum_bpm", humBpm);
    HS_CHECK (humBpm == 0.0);
}

HS_TEST (tempo_speed_30s)
{
    const auto audio = synthDrums (loop (120.0, 30.0, 0), 44100.0, 30.0);
    const auto t0 = std::chrono::steady_clock::now();
    const double bpm = hs::estimateTempo ({ audio.data(), audio.size(), 44100.0 });
    const double sec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    HS_METRIC ("estimateTempo_x_realtime_30s", 30.0 / sec);
    HS_CHECK (std::abs (bpm - 120.0) < 1.8);
}

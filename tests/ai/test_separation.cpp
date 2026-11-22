// Layer separation engine: plumbing checks that need only the model (no QA data).
#include "hs_test.h"

#include "hs/Separation.h"

#include <atomic>
#include <cmath>
#include <filesystem>

namespace
{
bool modelPresent()
{
    if (std::filesystem::exists (HS_TEST_SEPARATION_MODEL))
        return true;
    std::printf ("    SKIP: %s not found (scripts/fetch-deps.ps1 downloads it)\n", HS_TEST_SEPARATION_MODEL);
    return false;
}

/** A few tones and a soft noise floor, all below 10 kHz, so the five stems must add back up to it. */
std::vector<float> tones (double rate, double seconds, unsigned seed)
{
    std::vector<float> x ((size_t) (rate * seconds));
    unsigned s = seed;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / rate;
        s = s * 1664525u + 1013904223u;
        const double noise = ((double) (s >> 8) / 16777216.0 - 0.5) * 0.002;
        x[i] = (float) (0.2 * std::sin (2 * M_PI * 220.0 * t) + 0.1 * std::sin (2 * M_PI * 659.3 * t)
                        + 0.05 * std::sin (2 * M_PI * 1760.0 * t) * (std::fmod (t, 0.5) < 0.25 ? 1.0 : 0.0) + noise);
    }
    return x;
}

struct Collected
{
    std::vector<float> sumL, sumR;
    size_t perStem[hs::kNumStems] = {};
    bool finite = true;
};

hs::StemSink collector (Collected& c)
{
    return [&c] (hs::Stem s, const float* l, const float* r, size_t n)
    {
        const size_t at = c.perStem[(int) s];
        if (c.sumL.size() < at + n)
        {
            c.sumL.resize (at + n, 0.0f);
            c.sumR.resize (at + n, 0.0f);
        }
        for (size_t i = 0; i < n; ++i)
        {
            c.finite = c.finite && std::isfinite (l[i]) && std::isfinite (r[i]);
            c.sumL[at + i] += l[i];
            c.sumR[at + i] += r[i];
        }
        c.perStem[(int) s] += n;
        return true;
    };
}
} // namespace

HS_TEST (separation_stems_add_up_to_the_mix)
{
    if (! modelPresent())
        return;
    hs::StemSeparator sep;
    std::string error;
    HS_REQUIRE_MSG (sep.load (HS_TEST_ORT_LIBRARY, HS_TEST_SEPARATION_MODEL, error), error);

    const auto l = tones (44100.0, 14.0, 1), r = tones (44100.0, 14.0, 2);   // two segments
    Collected c;
    HS_REQUIRE_MSG (sep.separate ({ l.data(), r.data(), l.size(), 44100.0 }, collector (c), error), error);

    for (int s = 0; s < hs::kNumStems; ++s)
        HS_CHECK (c.perStem[s] == l.size());
    HS_CHECK (c.finite);

    // The masks sum to one below 11 kHz, so the stems add back up to the input (away from the edges).
    double sig = 0.0, err = 0.0;
    for (size_t i = 4096; i + 4096 < l.size(); ++i)
    {
        sig += (double) l[i] * l[i] + (double) r[i] * r[i];
        const double dl = l[i] - c.sumL[i], dr = r[i] - c.sumR[i];
        err += dl * dl + dr * dr;
    }
    const double snr = 10.0 * std::log10 (sig / (err + 1e-20));
    std::printf ("    sum of the five stems vs the input: %.1f dB\n", snr);
    HS_CHECK (snr > 40.0);
}

HS_TEST (separation_handles_mono_48k_short_and_cancel)
{
    if (! modelPresent())
        return;
    hs::StemSeparator sep;
    std::string error;
    HS_REQUIRE_MSG (sep.load (HS_TEST_ORT_LIBRARY, HS_TEST_SEPARATION_MODEL, error), error);

    // Mono at 48 kHz: output is at 44.1 kHz with the same duration.
    const auto x = tones (48000.0, 3.0, 3);
    Collected c;
    HS_REQUIRE_MSG (sep.separate ({ x.data(), x.data(), x.size(), 48000.0 }, collector (c), error), error);
    const size_t expected = (size_t) std::llround (3.0 * 44100.0);
    std::printf ("    48 kHz mono, 3 s -> %zu samples per stem at 44.1 kHz\n", c.perStem[0]);
    HS_CHECK (c.perStem[0] + 2 >= expected && c.perStem[0] <= expected + 2);
    HS_CHECK (c.finite);

    // Very short input (shorter than one STFT frame).
    std::vector<float> tiny (1000, 0.1f);
    Collected t;
    HS_REQUIRE_MSG (sep.separate ({ tiny.data(), nullptr, tiny.size(), 44100.0 }, collector (t), error), error);
    HS_CHECK (t.perStem[4] == tiny.size());

    // Cancellation.
    std::atomic<bool> cancel { true };
    hs::RunContext ctx;
    ctx.cancel = &cancel;
    Collected k;
    HS_CHECK (! sep.separate ({ x.data(), x.data(), x.size(), 48000.0 }, collector (k), error, ctx));
    HS_CHECK (error == "cancelled");

    // A missing model gives a clear message.
    hs::StemSeparator missing;
    HS_CHECK (! missing.load (HS_TEST_ORT_LIBRARY, "no/such/model.onnx", error));
    HS_CHECK (error.find ("not installed") != std::string::npos);
}

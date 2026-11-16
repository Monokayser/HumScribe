// Small real-time helpers shared by the preview instruments: RBJ biquads, one-pole filters and
// a per-voice noise source. Everything is allocation-free and header-only.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace humscribe::engine::instruments
{

constexpr double kPi = 3.141592653589793;
constexpr double kTwoPi = 6.283185307179586;

struct BiquadCoefs
{
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;

    // Robert Bristow-Johnson's cookbook designs. Frequencies are clamped below Nyquist so very low
    // host sample rates still give stable filters.
    static double clampHz (double hz, double fs) noexcept { return std::clamp (hz, 10.0, fs * 0.45); }

    static BiquadCoefs fromRaw (double b0, double b1, double b2, double a0, double a1, double a2) noexcept
    {
        BiquadCoefs c;
        c.b0 = (float) (b0 / a0); c.b1 = (float) (b1 / a0); c.b2 = (float) (b2 / a0);
        c.a1 = (float) (a1 / a0); c.a2 = (float) (a2 / a0);
        return c;
    }

    static BiquadCoefs lowPass (double fs, double hz, double q) noexcept
    {
        const double w = kTwoPi * clampHz (hz, fs) / fs, cw = std::cos (w), al = std::sin (w) / (2.0 * q);
        return fromRaw ((1 - cw) / 2, 1 - cw, (1 - cw) / 2, 1 + al, -2 * cw, 1 - al);
    }

    static BiquadCoefs highPass (double fs, double hz, double q) noexcept
    {
        const double w = kTwoPi * clampHz (hz, fs) / fs, cw = std::cos (w), al = std::sin (w) / (2.0 * q);
        return fromRaw ((1 + cw) / 2, -(1 + cw), (1 + cw) / 2, 1 + al, -2 * cw, 1 - al);
    }

    /** Band-pass with 0 dB gain at the centre. */
    static BiquadCoefs bandPass (double fs, double hz, double q) noexcept
    {
        const double w = kTwoPi * clampHz (hz, fs) / fs, cw = std::cos (w), al = std::sin (w) / (2.0 * q);
        return fromRaw (al, 0, -al, 1 + al, -2 * cw, 1 - al);
    }

    static BiquadCoefs peak (double fs, double hz, double q, double gainDb) noexcept
    {
        const double A = std::pow (10.0, gainDb / 40.0);
        const double w = kTwoPi * clampHz (hz, fs) / fs, cw = std::cos (w), al = std::sin (w) / (2.0 * q);
        return fromRaw (1 + al * A, -2 * cw, 1 - al * A, 1 + al / A, -2 * cw, 1 - al / A);
    }
};

struct Biquad
{
    float z1 = 0.0f, z2 = 0.0f;

    float process (const BiquadCoefs& c, float x) noexcept
    {
        const float y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

/** exp(-1 / (seconds * fs)): per-sample multiplier of an exponential decay with time constant `seconds`. */
inline float decayCoef (double seconds, double fs) noexcept
{
    return (float) std::exp (-1.0 / (std::max (1.0e-5, seconds) * fs));
}

/** Coefficient of a one-pole low-pass y += k * (x - y) with cut-off `hz`. */
inline float onePoleK (double hz, double fs) noexcept
{
    return (float) (1.0 - std::exp (-kTwoPi * std::clamp (hz, 1.0, fs * 0.49) / fs));
}

struct Noise
{
    uint32_t state = 0x9E3779B9u;

    void seed (uint32_t s) noexcept { state = s != 0 ? s : 0x9E3779B9u; }

    /** xorshift32 white noise in -1..1. */
    float next() noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) ((double) state * (2.0 / 4294967295.0) - 1.0);
    }
};

inline double centsToRatio (double cents) noexcept { return std::pow (2.0, cents / 1200.0); }

} // namespace humscribe::engine::instruments

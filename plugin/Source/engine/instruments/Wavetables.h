// Band-limited ("mip-mapped") single-cycle wavetables for the sustained preview instruments.
// Each table exists in several versions with a growing number of harmonics; a voice picks the
// richest version whose highest harmonic stays below its limit (well under Nyquist), so the
// oscillators do not alias at any pitch or sample rate. Built once per process, then read-only.
#pragma once

#include <array>
#include <vector>

namespace humscribe::engine::instruments
{

class Wavetable
{
public:
    static constexpr int kSize = 4096;      // samples per cycle (power of two)
    static constexpr int kLevels = 21;      // 1 .. 1024 harmonics in half-octave steps

    /** amplitudes[k - 1] is the sine amplitude of harmonic k (the vector may be shorter than 1024). */
    void build (const std::vector<double>& amplitudes);

    /** Richest level whose top harmonic (times `headroom`, for vibrato) stays below maxHz. */
    int levelFor (double fundamentalHz, double maxHz, double headroom = 1.0) const noexcept;

    /** phase in [0, 1). Linear interpolation: with at most kSize / 4 harmonics its error is far below audibility. */
    float read (int level, double phase) const noexcept
    {
        const double pos = phase * kSize;
        const int i = (int) pos;
        const float frac = (float) (pos - i);
        const float* t = data.data() + (size_t) level * (kSize + 1) + (i & (kSize - 1));
        return t[0] + frac * (t[1] - t[0]);
    }

    int harmonicsAt (int level) const noexcept { return harmonics[(size_t) level]; }

private:
    std::array<int, kLevels> harmonics {};
    std::vector<float> data;    // kLevels x (kSize + 1), last sample of each level repeats the first
};

/** The shared tables (rate independent). First call builds them (about a millisecond of work per table);
    call it from a non-real-time thread first (PreviewSynth::prepare does). */
struct WavetableSet
{
    Wavetable bowed;    // violin string (Helmholtz motion: sawtooth-like)
    Wavetable flute;    // nearly sinusoidal
    Wavetable reed;     // harmonium free reed: bright, nasal

    static const WavetableSet& get();
};

} // namespace humscribe::engine::instruments

#include "Wavetables.h"

#include "DspUtils.h"

#include <algorithm>
#include <cmath>

namespace humscribe::engine::instruments
{

void Wavetable::build (const std::vector<double>& amplitudes)
{
    constexpr int N = kSize;
    std::vector<double> sine ((size_t) N), acc ((size_t) N, 0.0);
    for (int n = 0; n < N; ++n)
        sine[(size_t) n] = std::sin (kTwoPi * n / N);

    data.assign ((size_t) kLevels * (N + 1), 0.0f);

    // Each level adds the harmonics the previous one lacked, so building all levels costs one
    // pass over the richest table. sin(2*pi*k*n/N) is read exactly from the sine table.
    int done = 0;
    double peak = 0.0;
    std::vector<double> levels ((size_t) kLevels * N);
    for (int level = 0; level < kLevels; ++level)
    {
        const int h = std::max (1, (int) std::lround (std::pow (2.0, level * 0.5)));
        harmonics[(size_t) level] = h;
        for (int k = done + 1; k <= h; ++k)
        {
            const double a = k <= (int) amplitudes.size() ? amplitudes[(size_t) k - 1] : 0.0;
            if (a == 0.0)
                continue;
            for (int n = 0; n < N; ++n)
                acc[(size_t) n] += a * sine[(size_t) ((k * n) & (N - 1))];
        }
        done = std::max (done, h);
        std::copy (acc.begin(), acc.end(), levels.begin() + (ptrdiff_t) level * N);
        for (double v : acc)
            peak = std::max (peak, std::abs (v));
    }

    // One common scale for all levels: switching level between notes must not change loudness.
    const double scale = peak > 0.0 ? 1.0 / peak : 1.0;
    for (int level = 0; level < kLevels; ++level)
    {
        float* t = data.data() + (size_t) level * (N + 1);
        for (int n = 0; n < N; ++n)
            t[n] = (float) (levels[(size_t) level * N + (size_t) n] * scale);
        t[N] = t[0];
    }
}

int Wavetable::levelFor (double fundamentalHz, double maxHz, double headroom) const noexcept
{
    const double top = fundamentalHz * std::max (1.0, headroom);
    int best = 0;
    for (int level = 0; level < kLevels; ++level)
        if (harmonics[(size_t) level] * top <= maxHz)
            best = level;
    return best;
}

const WavetableSet& WavetableSet::get()
{
    // Function-local static: built once, thread-safe initialisation (C++11).
    static const WavetableSet set = []
    {
        WavetableSet s;
        std::vector<double> a (1024);

        // Bowed string: ideal Helmholtz motion is a sawtooth (1/k); a slightly steeper tilt and a
        // shallow dip around the bowing point (about 1/9 of the string) soften the raw edge.
        for (int k = 1; k <= 1024; ++k)
            a[(size_t) k - 1] = std::pow ((double) k, -1.05) * (0.75 + 0.25 * std::abs (std::cos (kPi * k / 9.0)));
        s.bowed.build (a);

        // Flute: strong fundamental, weak upper partials (the 2nd is the main colour).
        std::fill (a.begin(), a.end(), 0.0);
        a[0] = 1.0; a[1] = 0.24; a[2] = 0.11; a[3] = 0.045; a[4] = 0.02; a[5] = 0.008;
        s.flute.build (a);

        // Free reed: rich spectrum, roughly -5 dB/octave, with a nasal formant region around
        // harmonics 4..9; even harmonics a little weaker than odd ones.
        for (int k = 1; k <= 1024; ++k)
        {
            const double formant = 1.0 + 1.2 * std::exp (-std::pow ((k - 6.0) / 3.0, 2.0));
            const double parity = (k % 2 == 0) ? 0.8 : 1.0;
            a[(size_t) k - 1] = std::pow ((double) k, -0.85) * formant * parity;
        }
        s.reed.build (a);
        return s;
    }();
    return set;
}

} // namespace humscribe::engine::instruments

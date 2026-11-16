// Per-onset drum features and the three logistic detectors (weights in DrumModel.h).
//
// All features are scale-free log ratios of band powers of the same hit:
//   shape   - share of the onset's energy increase in each of 14 bands (spectral shape)
//   share   - the same for four band groups: L 30-150 Hz, M 150-600 Hz, N 0.6-4 kHz, H 4-16 kHz
//   rise    - group power after the onset against just before it (what is new)
//   decay   - group power 25 ms and 70 ms later against the onset (ring vs. tick)
//   slope   - power-density tilt between neighbouring groups (bright hat vs. dark snare body)
// so a quiet kit, a different microphone gain or a mastered loop shift them only mildly.
#include "DrumFeatures.h"

#include "DrumModel.h"

#include <algorithm>
#include <cmath>

namespace hs
{
namespace dsp
{

namespace
{
    constexpr double kEps = 1e-14;
    struct Group { int a, b; };
    constexpr Group kGroups[4] = { { 0, 3 }, { 3, 6 }, { 6, 10 }, { 10, 14 } };  // L, M, N, H

    double lg (double x) { return std::log10 (x + kEps); }

    template <typename Arr>
    double groupSum (const Arr& v, Group g)
    {
        double s = 0.0;
        for (int k = g.a; k < g.b; ++k)
            s += (double) v[(size_t) k];
        return s;
    }

    template <typename Arr>
    double density (const Arr& v, Group g) { return lg (groupSum (v, g) / (kDrumBandEdges[g.b] - kDrumBandEdges[g.a])); }
}

void drumModelFeatures (const DrumOnsetInfo& o, double* out)
{
    std::array<double, kDrumBands> inc {};
    double total = 0.0;
    for (int b = 0; b < kDrumBands; ++b)
    {
        inc[(size_t) b] = std::max (0.0, (double) o.post[(size_t) b] - (double) o.pre[(size_t) b]);
        total += inc[(size_t) b];
    }
    total += kEps;
    for (auto& v : inc)
        v += 1e-6 * total;  // no band is exactly empty: keeps the logs finite and bounded

    int n = 0;
    for (int b = 0; b < kDrumBands; ++b)
        out[n++] = lg (inc[(size_t) b]) - std::log10 (total);

    double decay1[4] {}, decay2[4] {};
    for (int g = 0; g < 4; ++g)
    {
        const double post = groupSum (o.post, kGroups[g]);
        out[n++] = lg (groupSum (inc, kGroups[g])) - std::log10 (total);
        out[n++] = lg (post) - lg (groupSum (o.pre, kGroups[g]));
        decay1[g] = lg (groupSum (o.late1, kGroups[g])) - lg (post);
        decay2[g] = lg (groupSum (o.late2, kGroups[g])) - lg (post);
        out[n++] = decay1[g];
        out[n++] = decay2[g];
    }

    auto slopes = [&] (const auto& v)
    {
        out[n++] = density (v, kGroups[3]) - density (v, kGroups[2]);
        out[n++] = density (v, kGroups[2]) - density (v, kGroups[1]);
        out[n++] = density (v, kGroups[1]) - density (v, kGroups[0]);
    };
    slopes (inc);
    slopes (o.late1);
    slopes (o.late2);
    out[n++] = decay1[3] - decay1[2];
    out[n++] = decay2[3] - decay2[2];
    out[n++] = decay1[3] - decay1[1];

    for (int i = 0; i < n; ++i)
        out[i] = std::isfinite (out[i]) ? std::max (-8.0, std::min (8.0, out[i])) : 0.0;
}

bool drumDetectorProbabilities (const DrumOnsetInfo& o, std::array<float, 3>& prob)
{
    prob = {};
    double energy = 0.0;
    for (int b = 0; b < kDrumBands; ++b)
        energy += std::max (0.0f, o.post[(size_t) b] - o.pre[(size_t) b]);
    if (! (energy > 0.0) || ! std::isfinite (energy))
        return false;

    double f[kDrumModelFeatures];
    drumModelFeatures (o, f);
    const double* weights[3] = { kDrumModel_low, kDrumModel_snare, kDrumModel_hat };
    const double bias[3] = { kDrumModel_low_bias, kDrumModel_snare_bias, kDrumModel_hat_bias };
    for (int d = 0; d < 3; ++d)
    {
        double z = bias[d];
        for (int i = 0; i < kDrumModelFeatures; ++i)
            z += weights[d][i] * f[i];
        prob[(size_t) d] = (float) (1.0 / (1.0 + std::exp (-std::max (-30.0, std::min (30.0, z)))));
    }
    return true;
}

} // namespace dsp
} // namespace hs

// HumScribe engine - per-onset drum detectors (generated; see DrumFeatures.h for the features).
//
// Three logistic detectors over spectral-shape, rise and decay features of each onset:
// low drum (kick / tom), snare, hat family (closed / open hat, cymbal). Trained only on the tuning
// split of docs/briefs/dsp-fix1.md: IDMT-SMT-Drums WaveDrum (70 sampled kits), RealDrum01_00..06
// and the synthetic test kit. RealDrum01_07..13 is held out for validation.
// Feature order:
//   shape0, shape1, shape2, shape3, shape4, shape5, shape6, shape7
//   shape8, shape9, shape10, shape11, shape12, shape13, shareL, riseL
//   decay1L, decay2L, shareM, riseM, decay1M, decay2M, shareN, riseN
//   decay1N, decay2N, shareH, riseH, decay1H, decay2H, slopeHN_inc, slopeNM_inc
//   slopeML_inc, slopeHN_l1, slopeNM_l1, slopeML_l1, slopeHN_l2, slopeNM_l2, slopeML_l2, dHN1
//   dHN2, dHM1
#pragma once

namespace hs
{
namespace dsp
{

constexpr int kDrumModelFeatures = 42;

constexpr double kDrumModel_low_bias = -5.67249;
constexpr double kDrumModel_low[kDrumModelFeatures] = {
    -0.429631, 0.234822, 0.199706, 0.0688141, -0.0381535, -0.0152982,
    -0.0386443, 0.0202257, 0.0794132, 0.0275907, 0.0173052, 0.0339786,
    0.00756314, 0.0521913, 0.161701, 0.524256, 0.505914, -0.214813,
    0.169092, 0.0724958, 0.0474258, -0.202473, 0.0602515, -0.0800464,
    -0.403641, -0.244695, 0.0456705, 0.13907, -0.0490477, -0.0255661,
    -0.0240884, -0.0783491, -0.0396289, -0.111436, -0.400012, -0.512303,
    0.124799, -0.282258, -0.451827, 0.699622, 0.66523, -0.0739979,
};

constexpr double kDrumModel_snare_bias = -4.20347;
constexpr double kDrumModel_snare[kDrumModelFeatures] = {
    -0.313896, -0.0849341, -0.139649, 0.0892304, 0.130382, -0.0662009,
    0.0546447, 0.132626, 0.155637, 0.120714, 0.0369958, 0.0355172,
    0.0709656, 0.128978, -0.0939339, 0.191403, 0.261514, 0.00737408,
    0.02901, 0.350609, -0.109505, -0.555399, 0.0852902, 0.225123,
    0.600315, -0.0142703, 0.0373193, -0.250058, 0.413413, 0.0791941,
    -0.0594677, 0.0231362, 0.0615401, -0.685946, -0.310425, 0.583468,
    -0.348037, 0.169438, 0.397407, -0.359811, 0.336412, 0.283125,
};

constexpr double kDrumModel_hat_bias = -2.65431;
constexpr double kDrumModel_hat[kDrumModelFeatures] = {
    -0.634639, -0.0069469, 0.0331965, -0.0464829, -0.0332249, 0.070567,
    0.00797077, 0.0186695, -0.0235022, 0.0853239, 0.191094, 0.210701,
    0.211559, 0.277308, 0.0175873, -0.0217932, 0.108961, -0.0371806,
    -0.0424516, -0.0985034, 0.153304, -0.0448145, -0.0699728, 0.110046,
    0.163139, -0.292949, -0.0194459, 0.63511, 0.689481, -0.341228,
    0.0406319, -0.0572114, -0.0431415, 0.44692, 0.0940736, -0.0492209,
    -0.115182, -0.114587, -0.0705334, 0.981031, -0.311592, 0.188006,
};

} // namespace dsp
} // namespace hs

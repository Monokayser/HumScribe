// HumScribe engine - offline sample-rate conversion (windowed-sinc).
#pragma once

#include "Types.h"

namespace hs
{

/** Converts mono audio from one sample rate to another with a Kaiser-windowed sinc
    filter (anti-aliased when downsampling). Returns a copy when the rates match. */
std::vector<float> resample (const float* input, size_t numSamples, double inputRate, double outputRate);

inline std::vector<float> resample (AudioView audio, double outputRate)
{
    return resample (audio.data, audio.size, audio.sampleRate, outputRate);
}

} // namespace hs

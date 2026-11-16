// HumScribe engine - offline sample-rate conversion (windowed-sinc).
#pragma once

#include "Types.h"

namespace hs
{

/** Converts mono audio from one sample rate to another with a Kaiser-windowed sinc
    filter (anti-aliased when downsampling). Returns a copy when the rates match. */
std::vector<float> resample (const float* input, size_t numSamples, double inputRate, double outputRate);

/** Same conversion, cancellable: polls ctx.cancelled() every few milliseconds of work and
    reports progress from progressStart to progressEnd. Returns false (output cleared) when
    cancelled or when the input is invalid. */
bool resample (const float* input, size_t numSamples, double inputRate, double outputRate,
               std::vector<float>& output, const RunContext& ctx,
               float progressStart = 0.0f, float progressEnd = 0.0f);

inline std::vector<float> resample (AudioView audio, double outputRate)
{
    return resample (audio.data, audio.size, audio.sampleRate, outputRate);
}

} // namespace hs

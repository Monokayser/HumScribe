// HumScribe engine - tempo estimation.
#pragma once

#include "Types.h"

namespace hs
{

/** Estimates the tempo of a clip from its onset envelope.
    Returns BPM in [60, 200], or 0 when there is no confident estimate
    (very short clips, or no clear pulse). Accepts any sample rate. */
double estimateTempo (AudioView audio, const RunContext& ctx = {});

} // namespace hs

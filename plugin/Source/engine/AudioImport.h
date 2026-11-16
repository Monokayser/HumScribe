// Import helpers that fill gaps in JUCE's readers.
#pragma once

#include <juce_core/juce_core.h>

namespace humscribe::engine
{

/** Gapless information from an MP3's Xing/Info + LAME (or Lavc) tag. */
struct Mp3Gapless
{
    bool found = false;
    int encoderDelay = 0;   // samples the encoder added at the start
    int padding = 0;        // samples the encoder added at the end
    juce::int64 validSamples = -1;  // exact audio length from the Xing frame count, or -1 if unknown
};

/** Reads the gapless tag from the first audio frame. Returns found == false when absent. */
Mp3Gapless readMp3Gapless (const juce::File& file);

/** Fixed delay of the MPEG layer III synthesis filter bank, added by every decoder
    (including JUCE's) on top of the encoder delay. */
constexpr int kMp3DecoderDelay = 529;

} // namespace humscribe::engine

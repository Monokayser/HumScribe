// HumScribe engine - drum transcription.
#pragma once

#include "Analysis.h"
#include "Settings.h"

namespace hs
{

/** Detects percussive hits and classifies each one. Accepts any sample rate. */
DrumAnalysis analyzeDrums (AudioView audio, const RunContext& ctx = {});

/** Converts hits to General MIDI drum notes (fixed short length), filtered by sensitivity.
    Note::confidence carries the classification confidence so the UI can flag uncertain hits. */
std::vector<Note> decodeDrums (const DrumAnalysis& analysis, const DrumSettings& settings);

} // namespace hs

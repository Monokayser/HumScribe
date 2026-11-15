// HumScribe engine - voice / humming transcription (monophonic).
#pragma once

#include "Analysis.h"
#include "Settings.h"

namespace hs
{

/** Runs pitch tracking (pYIN), level and onset-strength extraction.
    Accepts any sample rate. Returns an empty analysis when cancelled. */
VoiceAnalysis analyzeVoice (AudioView audio, const RunContext& ctx = {});

/** Segments the pitch track into notes. Cheap; safe to call on every knob move. */
std::vector<Note> decodeVoice (const VoiceAnalysis& analysis, const VoiceSettings& settings);

} // namespace hs

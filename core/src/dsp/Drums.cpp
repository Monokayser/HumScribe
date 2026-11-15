// PLACEHOLDER - replaced by the DSP agent with the real drum engine.
#include "hs/Drums.h"

namespace hs
{

DrumAnalysis analyzeDrums (AudioView, const RunContext&) { return {}; }
std::vector<Note> decodeDrums (const DrumAnalysis&, const DrumSettings&) { return {}; }

} // namespace hs

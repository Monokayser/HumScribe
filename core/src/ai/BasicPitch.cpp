// PLACEHOLDER - replaced by the AI agent with the real ONNX Runtime implementation.
#include "hs/BasicPitch.h"

namespace hs
{

struct BasicPitchModel::Impl {};

BasicPitchModel::BasicPitchModel() : impl (std::make_unique<Impl>()) {}
BasicPitchModel::~BasicPitchModel() = default;

bool BasicPitchModel::load (const std::string&, const void*, size_t, std::string& error)
{
    error = "The AI engine is not built yet.";
    return false;
}

bool BasicPitchModel::isLoaded() const { return false; }
void BasicPitchModel::unload() {}

bool BasicPitchModel::analyze (AudioView, PolyAnalysis&, std::string& error, const RunContext&)
{
    error = "The AI engine is not built yet.";
    return false;
}

std::vector<Note> decodePoly (const PolyAnalysis&, const InstrumentSettings&) { return {}; }

} // namespace hs

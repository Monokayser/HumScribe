// PLACEHOLDER implementation so the project links while the real processor is written.
// Replaced wholesale by the Plugin/DAW agent. Behaviour here is deliberately inert.
#include "PluginProcessor.h"

namespace humscribe
{

struct HumScribeProcessor::Impl {};

HumScribeProcessor::HumScribeProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "HumScribe", createParameterLayout()),
      impl (std::make_unique<Impl>())
{
}

HumScribeProcessor::~HumScribeProcessor() = default;

InputMode HumScribeProcessor::getInputMode() const
{
    return (InputMode) juce::roundToInt (apvts.getRawParameterValue (ParamID::mode)->load());
}

void HumScribeProcessor::setInputMode (InputMode mode)
{
    if (auto* p = apvts.getParameter (ParamID::mode))
        p->setValueNotifyingHost (p->convertTo0to1 ((float) (int) mode));
}

hs::Mode HumScribeProcessor::getEngineMode() const { return hs::Mode::Voice; }
SessionState HumScribeProcessor::getSessionState() const { return SessionState::Empty; }
StatusMessage HumScribeProcessor::getStatusMessage() const { return {}; }
void HumScribeProcessor::clearStatusMessage() {}
void HumScribeProcessor::clearSession() { document.clear(); }
void HumScribeProcessor::startRecording() {}
void HumScribeProcessor::stopRecording() {}
bool HumScribeProcessor::isRecording() const { return false; }
float HumScribeProcessor::getInputLevel() const { return 0.0f; }
bool HumScribeProcessor::consumeInputClipFlag() { return false; }
bool HumScribeProcessor::hasInputSignal() const { return false; }
bool HumScribeProcessor::hasAudio() const { return false; }
double HumScribeProcessor::getAudioLengthSeconds() const { return 0.0; }
double HumScribeProcessor::getAudioSampleRate() const { return 44100.0; }
juce::String HumScribeProcessor::getAudioSourceName() const { return {}; }
juce::Result HumScribeProcessor::loadAudioFile (const juce::File&) { return juce::Result::fail ("Not implemented"); }
juce::String HumScribeProcessor::getImportWildcard() { return "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"; }
bool HumScribeProcessor::isSupportedAudioFile (const juce::File& f) { return f.hasFileExtension ("wav;aif;aiff;flac;ogg;mp3"); }

void HumScribeProcessor::getWaveformPeaks (double, double, int numBins, std::vector<float>& mins, std::vector<float>& maxs) const
{
    mins.assign ((size_t) juce::jmax (0, numBins), 0.0f);
    maxs.assign ((size_t) juce::jmax (0, numBins), 0.0f);
}

void HumScribeProcessor::startPlayback() {}
void HumScribeProcessor::stopPlayback() {}
bool HumScribeProcessor::isPlaying() const { return false; }
double HumScribeProcessor::getPlayheadSeconds() const { return 0.0; }
void HumScribeProcessor::setPlayheadSeconds (double) {}
double HumScribeProcessor::getTimelineLengthSeconds() const { return 0.0; }
void HumScribeProcessor::auditionNote (int, float) {}
bool HumScribeProcessor::startAnalysis() { return false; }
void HumScribeProcessor::cancelAnalysis() {}
bool HumScribeProcessor::isAnalyzing() const { return false; }
float HumScribeProcessor::getAnalysisProgress() const { return 0.0f; }
bool HumScribeProcessor::hasAnalysis() const { return false; }
double HumScribeProcessor::getDetectedTempo() const { return 0.0; }
double HumScribeProcessor::getEffectiveTempo() const { return 120.0; }
bool HumScribeProcessor::hasHostTempo() const { return false; }
void HumScribeProcessor::redetectNotes() {}
void HumScribeProcessor::quantizeNotes (const std::vector<int>*) {}
double HumScribeProcessor::getGridSeconds() const { return 0.125; }
juce::Result HumScribeProcessor::exportMidi (const juce::File&) const { return juce::Result::fail ("Not implemented"); }
juce::File HumScribeProcessor::createTempMidiFile() const { return {}; }
juce::String HumScribeProcessor::getSuggestedMidiName() const { return "HumScribe"; }
AiStatus HumScribeProcessor::getAiStatus() const { return {}; }
void HumScribeProcessor::checkAiAsync() {}
bool HumScribeProcessor::isFirstRun() const { return false; }
void HumScribeProcessor::markFirstRunDone() {}
juce::var HumScribeProcessor::getUiPreference (const juce::String&, const juce::var& fallback) const { return fallback; }
void HumScribeProcessor::setUiPreference (const juce::String&, const juce::var&) {}

void HumScribeProcessor::prepareToPlay (double, int) {}
void HumScribeProcessor::releaseResources() {}

bool HumScribeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    return in == out && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

void HumScribeProcessor::processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer& midi) { midi.clear(); }

juce::AudioProcessorEditor* HumScribeProcessor::createEditor() { return createHumScribeEditor (*this); }

void HumScribeProcessor::getStateInformation (juce::MemoryBlock&) {}
void HumScribeProcessor::setStateInformation (const void*, int) {}

} // namespace humscribe

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new humscribe::HumScribeProcessor();
}

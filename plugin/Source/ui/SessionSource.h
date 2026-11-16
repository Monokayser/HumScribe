// Read-only view of the processor's live session state, as seen by the UI.
//
// The editor reads everything it displays through this class instead of calling the
// processor directly. The default implementation simply forwards to HumScribeProcessor;
// the headless snapshot tool substitutes values so it can render states (recording,
// analysing, ...) that need real audio to reach. Actions always go to the processor.
#pragma once

#include "../PluginProcessor.h"
#include "StandaloneAccess.h"

namespace humscribe::ui
{

class SessionSource
{
public:
    explicit SessionSource (HumScribeProcessor& p) : processor (p) {}
    virtual ~SessionSource() = default;

    virtual SessionState getSessionState() const        { return processor.getSessionState(); }
    virtual StatusMessage getStatusMessage() const      { return processor.getStatusMessage(); }
    virtual bool isRecording() const                    { return processor.isRecording(); }
    virtual bool isAnalyzing() const                    { return processor.isAnalyzing(); }
    virtual float getAnalysisProgress() const           { return processor.getAnalysisProgress(); }
    virtual float getInputLevel() const                 { return processor.getInputLevel(); }
    virtual bool consumeInputClipFlag()                 { return processor.consumeInputClipFlag(); }
    virtual bool hasInputSignal() const                 { return processor.hasInputSignal(); }
    virtual bool isWaitingForHostAudio() const          { return processor.isWaitingForHostAudio(); }
    virtual bool hasAudio() const                       { return processor.hasAudio(); }
    virtual double getAudioLengthSeconds() const        { return processor.getAudioLengthSeconds(); }
    virtual juce::String getAudioSourceName() const     { return processor.getAudioSourceName(); }
    virtual bool isPlaying() const                      { return processor.isPlaying(); }
    virtual double getPlayheadSeconds() const           { return processor.getPlayheadSeconds(); }
    virtual double getTimelineLengthSeconds() const     { return processor.getTimelineLengthSeconds(); }
    virtual double getDetectedTempo() const             { return processor.getDetectedTempo(); }
    virtual double getEffectiveTempo() const            { return processor.getEffectiveTempo(); }
    virtual bool hasHostTempo() const                   { return processor.hasHostTempo(); }
    virtual double getGridSeconds() const               { return processor.getGridSeconds(); }
    virtual AiStatus getAiStatus() const                { return processor.getAiStatus(); }
    virtual bool isFirstRun() const                     { return processor.isFirstRun(); }
    virtual bool isStandalone() const                   { return processor.isStandalone(); }
    /** Standalone only: the sound card input in use (empty if none). */
    virtual juce::String getInputDeviceName() const     { return standalone::getInputDeviceName(); }

    virtual void getWaveformPeaks (double startSeconds, double endSeconds, int numBins,
                                   std::vector<float>& mins, std::vector<float>& maxs) const
    {
        processor.getWaveformPeaks (startSeconds, endSeconds, numBins, mins, maxs);
    }

    HumScribeProcessor& processor;

    JUCE_DECLARE_NON_COPYABLE (SessionSource)
};

} // namespace humscribe::ui

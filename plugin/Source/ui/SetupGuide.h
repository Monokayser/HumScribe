// First-run setup guide: an in-window overlay (never a modal dialog) that checks the
// system, the AI engine, the audio input and the input level, with plain troubleshooting.
#pragma once

#include "Controls.h"
#include "SessionSource.h"

namespace humscribe::ui
{

class SetupGuide : public juce::Component
{
public:
    explicit SetupGuide (SessionSource&);

    /** Called ~30 times a second while visible. */
    void updateLive();
    /** Restarts the checks (called each time the guide is shown). */
    void restart();

    /** Called after Start or Skip (the first-run flag has already been cleared). */
    std::function<void()> onFinished;

    enum class Status { Pending, Ok, Warning, Failed, Info };
    Status getStepStatus (int index) const { return steps[(size_t) index].status; }

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override {}   // the backdrop swallows clicks

private:
    struct Step
    {
        juce::String title, detail;
        Status status = Status::Pending;
    };

    SessionSource& source;
    std::array<Step, 4> steps;
    juce::TextButton audioSettings { "Audio settings..." }, skip { "Skip setup" }, start { "Start" };
    LevelMeter meter;
    float loudestSeen = 0.0f;
    double openedMs = 0.0;
    int spinnerPhase = 0;

    juce::Rectangle<int> card, stepsArea;
    juce::Rectangle<int> stepRow (int index) const;
    void finish();
    void setStep (int index, Status, const juce::String& title, const juce::String& detail);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SetupGuide)
};

} // namespace humscribe::ui

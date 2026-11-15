// The collapsible Advanced panel: every setting that a beginner does not need,
// bound to the APVTS parameters, showing only what applies to the current mode.
#pragma once

#include "Controls.h"
#include "PianoRoll.h"
#include "SessionSource.h"

namespace humscribe::ui
{

class AdvancedPanel : public juce::Component
{
public:
    AdvancedPanel (SessionSource&, PianoRoll&);
    ~AdvancedPanel() override;

    /** Called ~30 times a second by the editor while the panel is visible. */
    void updateLive();
    /** Refreshes the "selected notes" section (selection or velocities changed). */
    void selectionChanged();

    std::function<void()> onClose;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class Content;
    SessionSource& source;
    IconButton closeButton { "Close Advanced panel", Icon::Close };
    juce::Viewport viewport;
    std::unique_ptr<Content> content;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AdvancedPanel)
};

} // namespace humscribe::ui

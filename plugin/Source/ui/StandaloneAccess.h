// Access to the Standalone app's audio device (input device name, audio settings dialog).
// Isolated here because it needs JUCE's standalone wrapper header.
#pragma once

#include <juce_core/juce_core.h>

namespace humscribe::ui::standalone
{

/** True when running inside JUCE's standalone wrapper. */
bool isAvailable();

/** Current input device name, or empty when none is open. */
juce::String getInputDeviceName();

/** Number of active input channels on the current device (0 if none). */
int getActiveInputChannelCount();

/** Opens JUCE's audio settings window (does nothing outside the Standalone app). */
void showAudioSettings();

/** JUCE's standalone wrapper mutes the input by default to avoid a speaker-to-mic feedback loop,
    which would make Record capture silence. HumScribe does its own monitoring (off by default in
    the Standalone app), so the wrapper's mute is switched off. Does nothing outside the Standalone app. */
void unmuteInput();

} // namespace humscribe::ui::standalone

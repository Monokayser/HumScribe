// Internal hooks that let the headless tests exercise behaviour that would otherwise take
// minutes (the recording limit) or touch the real user's files (the settings file).
// Not used by the editor; production code only reads them.
#pragma once

#include <juce_core/juce_core.h>

namespace humscribe::testhooks
{

/** Overrides HumScribeProcessor::kMaxRecordSeconds for takes started afterwards (<= 0 restores it). */
void setMaxRecordSecondsOverride (double seconds);
double getMaxRecordSeconds (double defaultSeconds);

/** Folder for the per-user settings file. An invalid File restores the default location.
    Takes effect for settings objects created afterwards (i.e. when no processor exists). */
void setUserSettingsDirectory (const juce::File& directory);
juce::File getUserSettingsDirectory();

} // namespace humscribe::testhooks

// Per-user settings (first-run flag, UI preferences) stored in the user's application-data
// folder, not in the DAW project. One instance is shared by all processors in a process
// (juce::SharedResourcePointer); an inter-process lock and reload-before-write keep several
// processes (e.g. FL Studio plus the standalone app) from overwriting each other's changes.
#pragma once

#include <juce_data_structures/juce_data_structures.h>

#include <memory>
#include <mutex>

namespace humscribe::engine
{

class UserSettings
{
public:
    UserSettings();
    ~UserSettings();

    juce::var get (const juce::String& key, const juce::var& fallback);
    void set (const juce::String& key, const juce::var& value);

    juce::File getFile() const { return file; }

private:
    void reloadIfChangedLocked();

    std::mutex mutex;
    juce::InterProcessLock processLock { "HumScribeUserSettings" };
    juce::File file;
    std::unique_ptr<juce::PropertiesFile> properties;
    juce::Time lastModification;

    JUCE_DECLARE_NON_COPYABLE (UserSettings)
};

} // namespace humscribe::engine

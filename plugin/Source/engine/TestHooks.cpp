#include "TestHooks.h"

#include <atomic>
#include <mutex>

namespace humscribe::testhooks
{

namespace
{
    std::atomic<double> maxRecordOverride { 0.0 };

    std::mutex& settingsDirMutex()
    {
        static std::mutex m;
        return m;
    }

    juce::File& settingsDirOverride()
    {
        static juce::File dir;
        return dir;
    }
}

void setMaxRecordSecondsOverride (double seconds)
{
    maxRecordOverride.store (std::isfinite (seconds) ? seconds : 0.0);
}

double getMaxRecordSeconds (double defaultSeconds)
{
    const double v = maxRecordOverride.load();
    return v > 0.0 ? v : defaultSeconds;
}

void setUserSettingsDirectory (const juce::File& directory)
{
    std::lock_guard<std::mutex> lock (settingsDirMutex());
    settingsDirOverride() = directory;
}

juce::File getUserSettingsDirectory()
{
    {
        std::lock_guard<std::mutex> lock (settingsDirMutex());
        if (settingsDirOverride() != juce::File())
            return settingsDirOverride();
    }

    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("HumScribe");
}

} // namespace humscribe::testhooks

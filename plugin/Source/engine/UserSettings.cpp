#include "UserSettings.h"

#include "TestHooks.h"

namespace humscribe::engine
{

UserSettings::UserSettings()
{
    const auto folder = testhooks::getUserSettingsDirectory();
    folder.createDirectory();
    file = folder.getChildFile ("HumScribe.settings");

    juce::PropertiesFile::Options options;
    options.applicationName = "HumScribe";
    options.filenameSuffix = "settings";
    options.folderName = "HumScribe";
    options.osxLibrarySubFolder = "Application Support";
    options.storageFormat = juce::PropertiesFile::storeAsXML;
    options.millisecondsBeforeSaving = -1;   // saved explicitly after every change
    options.processLock = &processLock;

    properties = std::make_unique<juce::PropertiesFile> (file, options);
    lastModification = file.getLastModificationTime();
}

UserSettings::~UserSettings()
{
    std::lock_guard<std::mutex> lock (mutex);
    if (properties != nullptr)
        properties->saveIfNeeded();
}

void UserSettings::reloadIfChangedLocked()
{
    // Another process may have written the file since we last looked.
    const auto modified = file.getLastModificationTime();
    if (modified != lastModification)
    {
        properties->reload();
        lastModification = modified;
    }
}

juce::var UserSettings::get (const juce::String& key, const juce::var& fallback)
{
    std::lock_guard<std::mutex> lock (mutex);
    reloadIfChangedLocked();

    if (key.isEmpty() || ! properties->containsKey (key))
        return fallback;

    // Values are stored as JSON so their types (bool, number, string, array, object) survive.
    const auto parsed = juce::JSON::fromString (properties->getValue (key));
    return parsed.isVoid() ? fallback : parsed;
}

void UserSettings::set (const juce::String& key, const juce::var& value)
{
    if (key.isEmpty())
        return;

    std::lock_guard<std::mutex> lock (mutex);
    reloadIfChangedLocked();
    properties->setValue (key, juce::JSON::toString (value, true));
    properties->saveIfNeeded();
    lastModification = file.getLastModificationTime();
}

} // namespace humscribe::engine

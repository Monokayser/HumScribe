#include "StandaloneAccess.h"

#include <juce_audio_utils/juce_audio_utils.h>

#if JucePlugin_Build_Standalone
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

namespace humscribe::ui::standalone
{

#if JucePlugin_Build_Standalone
static juce::StandalonePluginHolder* holder()
{
    return juce::StandalonePluginHolder::getInstance();
}
#endif

bool isAvailable()
{
   #if JucePlugin_Build_Standalone
    return holder() != nullptr;
   #else
    return false;
   #endif
}

juce::String getInputDeviceName()
{
   #if JucePlugin_Build_Standalone
    if (auto* h = holder())
        if (auto* device = h->deviceManager.getCurrentAudioDevice())
            if (device->getActiveInputChannels().countNumberOfSetBits() > 0)
            {
                // With separate input/output devices (e.g. Windows Audio) the setup names the input.
                const auto name = h->deviceManager.getAudioDeviceSetup().inputDeviceName;
                return name.isNotEmpty() ? name : device->getName();
            }
   #endif
    return {};
}

int getActiveInputChannelCount()
{
   #if JucePlugin_Build_Standalone
    if (auto* h = holder())
        if (auto* device = h->deviceManager.getCurrentAudioDevice())
            return device->getActiveInputChannels().countNumberOfSetBits();
   #endif
    return 0;
}

void showAudioSettings()
{
   #if JucePlugin_Build_Standalone
    if (auto* h = holder())
        h->showAudioSettingsDialog();
   #endif
}

void unmuteInput()
{
   #if JucePlugin_Build_Standalone
    if (auto* h = holder())
        if ((bool) h->getMuteInputValue().getValue())
            h->getMuteInputValue().setValue (false);
   #endif
}

} // namespace humscribe::ui::standalone

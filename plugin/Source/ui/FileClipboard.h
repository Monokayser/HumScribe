// Puts files on the system clipboard as "copied files" (Windows CF_HDROP), so the MIDI file of a
// note selection can be pasted into Explorer, a DAW's browser or any app that accepts pasted files.
// JUCE's SystemClipboard only handles text.
#pragma once

#include <string>
#include <vector>

namespace humscribe::ui
{

/** Returns false when the clipboard is unavailable or on platforms without file clipboard support. */
bool copyFilesToSystemClipboard (const std::vector<std::wstring>& absolutePaths);

} // namespace humscribe::ui

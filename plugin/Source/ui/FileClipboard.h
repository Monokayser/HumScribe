// Puts MIDI on the system clipboard so other programs can paste it.
// JUCE's SystemClipboard only handles text, so this uses the Win32 clipboard directly.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace humscribe::ui
{

/** Puts files on the clipboard as "copied files" (CF_HDROP): pasteable into File Explorer and into
    programs that accept pasted files. Returns false when the clipboard is unavailable. */
bool copyFilesToSystemClipboard (const std::vector<std::wstring>& absolutePaths);

/** Puts one Standard MIDI File on the clipboard in every common form at once, in a single clipboard
    transaction:
      * the raw SMF bytes under the registered formats "MIDI", "Standard MIDI File", "audio/midi" and
        "application/x-midi" (what sequencers that "copy to MIDI clipboard" use, e.g. for FL Studio's
        Piano roll "Paste from MIDI clipboard", Shift+Ctrl+V), and
      * the .mid file itself as a copied file (CF_HDROP).
    Returns false when the clipboard is unavailable or nothing could be placed. */
bool copyMidiToSystemClipboard (const std::wstring& midiFilePath, const std::vector<uint8_t>& smfBytes);

/** Names of the registered formats copyMidiToSystemClipboard writes the SMF bytes under. */
const std::vector<std::wstring>& midiClipboardFormatNames();

} // namespace humscribe::ui

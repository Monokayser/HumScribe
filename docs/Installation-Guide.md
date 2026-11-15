# Installing HumScribe (Windows)

## Requirements
* Windows 10 or 11, 64-bit (x64).
* About 60 MB of disk space.
* A DAW that loads VST3 plugins (for example FL Studio, Ableton Live, Cubase or REAPER),
  or none at all if you only use the standalone app.
* No internet connection, account or activation is needed.

## Install
1. Run `HumScribe-<version>-Windows-x64-Setup.exe`.
2. Choose **Install for all users** (recommended; asks for administrator permission) or
   **Install for me only** (no administrator permission needed).
3. Pick **VST3 plugin and standalone app** (default) or **VST3 plugin only**.
4. Keep the suggested VST3 folder unless your DAW scans a different one:
   * all users: `C:\Program Files\Common Files\VST3`
   * me only: `%LOCALAPPDATA%\Programs\Common\VST3`
5. Finish.

### Silent install (IT / scripted)
```
HumScribe-<version>-Windows-x64-Setup.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART
HumScribe-<version>-Windows-x64-Setup.exe /VERYSILENT /CURRENTUSER /TYPE=plugin
```

## Make your DAW find it

**FL Studio**
1. *Options → Manage plugins → Find installed plugins* (tick *Verify plugins*).
2. If you installed "for me only", first add `%LOCALAPPDATA%\Programs\Common\VST3` under
   *Plugin search paths*.
3. On a **Mixer** track, open an empty effect slot and choose **HumScribe**.
4. To record your voice: set that mixer track's input to your microphone (top-right of the
   Mixer, *Input* selector), arm nothing else, and press **Record** inside HumScribe.

**Ableton Live:** *Preferences → Plug-Ins → Use VST3 Plug-In System Folders* on, then
*Rescan*. Put HumScribe on an audio track whose input is your microphone, with monitoring
set to *In* (or *Auto* while armed).

**Cubase / REAPER / others:** rescan VST3 plugins; insert HumScribe on an audio track
that receives your microphone.

## Standalone app
Start **HumScribe** from the Start menu. The first time, the setup guide checks the AI
engine, lets you pick your microphone and shows a live level meter.

If no sound arrives: *Windows Settings → Privacy & security → Microphone* → turn on
*Microphone access* and *Let desktop apps access your microphone*.

## Update
Run the newer installer over the old one. Your settings and your DAW projects are kept;
the VST3 folder you chose last time is suggested again.

## Uninstall
*Settings → Apps → Installed apps → HumScribe → Uninstall*. This removes the plugin and
app files. Your settings folder `%APPDATA%\HumScribe` is left in place; delete it by hand
if you want a completely clean removal.

## Troubleshooting
| Problem | What to do |
|---|---|
| DAW does not list HumScribe | Rescan; check the VST3 folder above contains `HumScribe.vst3`; for "me only" installs add the per-user folder to the DAW's search paths. |
| "AI engine could not start" | Instrument mode needs the files inside `HumScribe.vst3\Contents\x86_64-win` (`onnxruntime.dll` and four `*140*.dll`). Reinstall; check your antivirus did not quarantine them. Voice & Humming and Drums still work without it. |
| Meter stays flat | In a DAW, the track HumScribe sits on must receive your microphone. In the standalone app, choose the input in the setup guide or *Settings*, and check Windows microphone privacy. |
| Setup says it cannot create the folder | Run setup again and choose "Install for all users", or choose a folder you can write to. |

Verify a download with PowerShell: `Get-FileHash .\HumScribe-<version>-Windows-x64-Setup.exe`
and compare the result with `SHA256SUMS.txt`.

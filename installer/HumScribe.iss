; HumScribe Windows installer (Inno Setup 6).
; Built by scripts/package-windows.ps1, which stages files into dist\stage and passes:
;   /DAppVersion=1.0.0  /DStageDir=<abs path>  /DOutputDir=<abs path>
;
; Layout installed:
;   <VST3 folder>\HumScribe.vst3\                      (VST3 bundle)
;   <LV2 folder>\HumScribe.lv2\                        (LV2 bundle)
;   Common Files\HumScribe\                           (shared AI runtime: onnxruntime + VC++ runtime, once)
;   {app}\HumScribe.exe                                (standalone app, optional; uses the shared runtime)
;   {app}\Docs\                                        (manual, licences)
; User settings live in %APPDATA%\HumScribe and are never touched by setup or uninstall.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef StageDir
  #define StageDir "..\dist\stage"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

#define AppName "HumScribe"
#define AppPublisher "HumScribe Audio"

[Setup]
AppId={{6B0E4C1A-6E1D-4F5B-9B8E-2A7D3C9F1E42}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
; Always installs for all users, so the plugin lands in C:\Program Files\Common Files\VST3: the
; folder every 64-bit FL Studio (20 and later) and every other VST3 host scans by default.
; IT/testing can still force a per-user install with /CURRENTUSER on the command line.
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
DisableWelcomePage=no
DisableReadyPage=no
OutputDir={#OutputDir}
OutputBaseFilename=HumScribe-{#AppVersion}-Windows-x64-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#AppName} {#AppVersion}
UninstallDisplayIcon={app}\HumScribe.exe
SetupIconFile=HumScribe.ico
CloseApplications=yes
RestartApplications=no
SetupLogging=yes
LicenseFile={#StageDir}\Docs\LICENSE-NOTICE.txt

[Types]
Name: "full"; Description: "VST3 plugin and standalone app"
Name: "plugin"; Description: "VST3 plugin only"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plugin (FL Studio, Ableton Live, Cubase, Studio One, REAPER, Bitwig, Cakewalk, ...)"; Types: full plugin custom; Flags: fixed
Name: "lv2"; Description: "LV2 plugin (Ardour, Mixbus, Carla, Qtractor, ...)"; Types: full plugin custom
Name: "standalone"; Description: "Standalone app (record and convert without a DAW)"; Types: full custom
Name: "layers"; Description: "Layer separation: split songs into vocals, drums, bass, piano and other (AI model, about 100 MB)"; Types: full plugin custom

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut for the standalone app"; Components: standalone; Flags: unchecked

[InstallDelete]
Type: files; Name: "{code:GetRuntimeDir}\spleeter-5stems.onnx"; Components: not layers
; Versions before 1.0.1 kept a private copy of the AI runtime inside every plugin and the app.
; It now lives once in the shared runtime folder, so remove the old copies on upgrade.
Type: files; Name: "{code:GetVst3Dir}\HumScribe.vst3\Contents\x86_64-win\onnxruntime.dll"
Type: files; Name: "{code:GetVst3Dir}\HumScribe.vst3\Contents\x86_64-win\msvcp140.dll"
Type: files; Name: "{code:GetVst3Dir}\HumScribe.vst3\Contents\x86_64-win\msvcp140_1.dll"
Type: files; Name: "{code:GetVst3Dir}\HumScribe.vst3\Contents\x86_64-win\vcruntime140.dll"
Type: files; Name: "{code:GetVst3Dir}\HumScribe.vst3\Contents\x86_64-win\vcruntime140_1.dll"
Type: files; Name: "{code:GetLv2Dir}\HumScribe.lv2\onnxruntime.dll"
Type: files; Name: "{code:GetLv2Dir}\HumScribe.lv2\msvcp140.dll"
Type: files; Name: "{code:GetLv2Dir}\HumScribe.lv2\msvcp140_1.dll"
Type: files; Name: "{code:GetLv2Dir}\HumScribe.lv2\vcruntime140.dll"
Type: files; Name: "{code:GetLv2Dir}\HumScribe.lv2\vcruntime140_1.dll"
Type: files; Name: "{app}\onnxruntime.dll"
Type: files; Name: "{app}\msvcp140.dll"
Type: files; Name: "{app}\msvcp140_1.dll"
Type: files; Name: "{app}\vcruntime140.dll"
Type: files; Name: "{app}\vcruntime140_1.dll"

[Files]
; Shared AI runtime (ONNX Runtime + its VC++ runtime), installed once for the plugins and the app.
Source: "{#StageDir}\Runtime\*"; DestDir: "{code:GetRuntimeDir}"; Flags: ignoreversion
; Spleeter 5-stem separation model (MIT, Deezer). HumScribe looks for it next to onnxruntime.dll.
Source: "{#StageDir}\Models\spleeter-5stems.onnx"; DestDir: "{code:GetRuntimeDir}"; Components: layers; Flags: ignoreversion
; VST3 bundle: copied as a whole folder into the chosen VST3 directory.
Source: "{#StageDir}\VST3\HumScribe.vst3\*"; DestDir: "{code:GetVst3Dir}\HumScribe.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
; LV2 bundle (standard Windows LV2 folder)
Source: "{#StageDir}\LV2\HumScribe.lv2\*"; DestDir: "{code:GetLv2Dir}\HumScribe.lv2"; Components: lv2; Flags: ignoreversion recursesubdirs createallsubdirs
; Standalone
Source: "{#StageDir}\Standalone\*"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion recursesubdirs createallsubdirs
; Documentation is always installed
Source: "{#StageDir}\Docs\*"; DestDir: "{app}\Docs"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\HumScribe.exe"; IconFilename: "{app}\HumScribe.exe"; Components: standalone
Name: "{autoprograms}\{#AppName} User Manual"; Filename: "{app}\Docs\User-Manual.html"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\HumScribe.exe"; IconFilename: "{app}\HumScribe.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\HumScribe.exe"; Description: "Open HumScribe now"; Components: standalone; Flags: postinstall nowait skipifsilent unchecked
Filename: "{app}\Docs\User-Manual.html"; Description: "Read the quick start guide"; Flags: postinstall shellexec skipifsilent unchecked

[UninstallDelete]
; Only the folders setup created. %APPDATA%\HumScribe (your settings) is kept on purpose.
Type: filesandordirs; Name: "{code:GetVst3Dir}\HumScribe.vst3"
Type: filesandordirs; Name: "{code:GetLv2Dir}\HumScribe.lv2"
Type: filesandordirs; Name: "{code:GetRuntimeDir}"

[Registry]
; Listed first on purpose: uninstall undoes these entries in reverse order, so the publisher key
; is checked for emptiness after the HumScribe key below has been removed (QA-010).
Root: HKA; Subkey: "Software\{#AppPublisher}"; Flags: uninsdeletekeyifempty
; Remember the VST3 folder so updates and uninstall use the same place.
Root: HKA; Subkey: "Software\{#AppPublisher}\{#AppName}"; ValueType: string; ValueName: "Vst3Dir"; ValueData: "{code:GetVst3Dir}"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\{#AppPublisher}\{#AppName}"; ValueType: string; ValueName: "Version"; ValueData: "{#AppVersion}"

[Code]
var
  Vst3DirPage: TInputDirWizardPage;
  StoredVst3Dir: String;

function DefaultVst3Dir(): String;
begin
  // Steinberg's standard locations: system-wide, or per user for non-admin installs.
  // Per-user plugins must be added to the DAW's plugin search paths if it does not scan that folder.
  if IsAdminInstallMode() then
    Result := ExpandConstant('{commoncf64}\VST3')
  else
    Result := ExpandConstant('{localappdata}\Programs\Common\VST3');
end;

function GetLv2Dir(Param: String): String;
begin
  // The LV2 specification's default search paths on Windows.
  if IsAdminInstallMode() then
    Result := ExpandConstant('{commoncf64}\LV2')
  else
    Result := ExpandConstant('{userappdata}\LV2');
end;

function GetRuntimeDir(Param: String): String;
begin
  // Must match findAiRuntime() in PluginProcessor.cpp.
  if IsAdminInstallMode() then
    Result := ExpandConstant('{commoncf64}\HumScribe')
  else
    Result := ExpandConstant('{localappdata}\Programs\Common\HumScribe');
end;

function SettingsRoot(): Integer;
begin
  if IsAdminInstallMode() then Result := HKLM else Result := HKCU;
end;

function GetVst3Dir(Param: String): String;
begin
  if Assigned(Vst3DirPage) then
    Result := Vst3DirPage.Values[0]
  else if StoredVst3Dir <> '' then
    Result := StoredVst3Dir
  else
    Result := DefaultVst3Dir();
end;

procedure InitializeWizard();
begin
  if not RegQueryStringValue(SettingsRoot(), 'Software\{#AppPublisher}\{#AppName}', 'Vst3Dir', StoredVst3Dir) then
    StoredVst3Dir := '';

  Vst3DirPage := CreateInputDirPage(wpSelectComponents,
    'VST3 plugin folder', 'Where should the VST3 plugin be installed?',
    'Most DAWs, including FL Studio, look in the standard folder below. ' +
    'Only change it if your DAW is set up to scan a different folder.',
    False, '');
  Vst3DirPage.Add('VST3 folder:');
  if StoredVst3Dir <> '' then
    Vst3DirPage.Values[0] := StoredVst3Dir
  else
    Vst3DirPage.Values[0] := DefaultVst3Dir();
end;

function InitializeUninstall(): Boolean;
begin
  if not RegQueryStringValue(SettingsRoot(), 'Software\{#AppPublisher}\{#AppName}', 'Vst3Dir', StoredVst3Dir) then
    StoredVst3Dir := '';
  Result := True;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dir: String;
begin
  Result := True;
  if Assigned(Vst3DirPage) and (CurPageID = Vst3DirPage.ID) then
  begin
    Dir := Trim(Vst3DirPage.Values[0]);
    if Dir = '' then
    begin
      MsgBox('Please choose a folder for the VST3 plugin.', mbError, MB_OK);
      Result := False;
    end
    else if not DirExists(Dir) and not ForceDirectories(Dir) then
    begin
      MsgBox('Setup could not create the folder:' + #13#10 + Dir + #13#10#13#10 +
             'Choose another folder, or run setup as an administrator.', mbError, MB_OK);
      Result := False;
    end;
  end;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo,
  MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := MemoComponentsInfo + NewLine + NewLine +
            'VST3 plugin folder:' + NewLine + Space + GetVst3Dir('') + NewLine + NewLine;
  if WizardIsComponentSelected('standalone') then
    Result := Result + MemoDirInfo + NewLine + NewLine;
  Result := Result + MemoTasksInfo;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    if not FileExists(GetVst3Dir('') + '\HumScribe.vst3\Contents\x86_64-win\HumScribe.vst3') then
      MsgBox('The VST3 plugin file was not found after installation in:' + #13#10 + GetVst3Dir('') + #13#10#13#10 +
             'Please run setup again. If an antivirus program is active, ' +
             'check whether it quarantined the file.', mbError, MB_OK);
  end;
end;

// The standard installation asks no folder questions: folders are only offered under "Custom".
function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := False;
  if (PageID = wpSelectDir) or (Assigned(Vst3DirPage) and (PageID = Vst3DirPage.ID)) then
    Result := WizardSetupType(False) <> 'custom';
end;

function FindFLStudio(): String;
var
  Names: TArrayOfString;
  I: Integer;
  Name: String;
begin
  Result := '';
  // FL Studio registers an uninstall entry per version ("FL Studio 21", "FL Studio 2024", ...).
  if RegGetSubkeyNames(HKLM, 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall', Names) then
    for I := 0 to GetArrayLength(Names) - 1 do
      if RegQueryStringValue(HKLM, 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\' + Names[I], 'DisplayName', Name) then
        if (Pos('FL Studio', Name) = 1) and (Pos('ASIO', Name) = 0) then
        begin
          Result := Name;
          Exit;
        end;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  FL: String;
begin
  if CurPageID = wpFinished then
  begin
    FL := FindFLStudio();
    WizardForm.FinishedLabel.Caption :=
      'HumScribe is installed in your VST3 folder:' + #13#10 + GetVst3Dir('') + #13#10#13#10 +
      'To use it in FL Studio (one time only):' + #13#10 +
      '  1.  Open FL Studio > Options > Manage plugins' + #13#10 +
      '  2.  Click "Find installed plugins"' + #13#10 +
      '  3.  Add HumScribe as an effect on a Mixer track that has your microphone as Input' + #13#10#13#10;
    if FL <> '' then
      WizardForm.FinishedLabel.Caption := WizardForm.FinishedLabel.Caption + 'Found on this PC: ' + FL + '.' + #13#10#13#10;
    WizardForm.FinishedLabel.Caption := WizardForm.FinishedLabel.Caption +
      'Other DAWs (Ableton Live, Cubase, Studio One, REAPER, Bitwig, Cakewalk, ...): rescan your VST3 plugins. ' +
      'LV2 hosts (Ardour, Mixbus, Carla, ...): rescan LV2 plugins. Software that cannot load plugins: use the ' +
      'HumScribe app from the Start menu and export a MIDI file.';
  end;
end;

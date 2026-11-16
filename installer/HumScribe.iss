; HumScribe Windows installer (Inno Setup 6).
; Built by scripts/package-windows.ps1, which stages files into dist\stage and passes:
;   /DAppVersion=1.0.0  /DStageDir=<abs path>  /DOutputDir=<abs path>
;
; Layout installed:
;   <VST3 folder>\HumScribe.vst3\                      (bundle; onnxruntime + VC runtime inside x86_64-win)
;   {app}\HumScribe.exe + onnxruntime.dll + VC runtime  (standalone app, optional)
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
PrivilegesRequired=admin
; "Install for me only" needs no administrator rights (plugin goes to the per-user VST3 folder).
PrivilegesRequiredOverridesAllowed=dialog commandline
OutputDir={#OutputDir}
OutputBaseFilename=HumScribe-{#AppVersion}-Windows-x64-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#AppName} {#AppVersion}
UninstallDisplayIcon={app}\HumScribe.exe
CloseApplications=yes
RestartApplications=no
SetupLogging=yes
LicenseFile={#StageDir}\Docs\LICENSE-NOTICE.txt

[Types]
Name: "full"; Description: "VST3 plugin and standalone app"
Name: "plugin"; Description: "VST3 plugin only"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plugin (FL Studio, Ableton Live, Cubase, REAPER, ...)"; Types: full plugin custom; Flags: fixed
Name: "standalone"; Description: "Standalone app (record and convert without a DAW)"; Types: full custom

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut for the standalone app"; Components: standalone; Flags: unchecked

[Files]
; VST3 bundle: copied as a whole folder into the chosen VST3 directory.
Source: "{#StageDir}\VST3\HumScribe.vst3\*"; DestDir: "{code:GetVst3Dir}\HumScribe.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
; Standalone
Source: "{#StageDir}\Standalone\*"; DestDir: "{app}"; Components: standalone; Flags: ignoreversion recursesubdirs createallsubdirs
; Documentation is always installed
Source: "{#StageDir}\Docs\*"; DestDir: "{app}\Docs"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\HumScribe.exe"; Components: standalone
Name: "{autoprograms}\{#AppName} User Manual"; Filename: "{app}\Docs\User-Manual.html"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\HumScribe.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\HumScribe.exe"; Description: "Open HumScribe now"; Components: standalone; Flags: postinstall nowait skipifsilent unchecked
Filename: "{app}\Docs\User-Manual.html"; Description: "Read the quick start guide"; Flags: postinstall shellexec skipifsilent unchecked

[UninstallDelete]
; Only the folders setup created. %APPDATA%\HumScribe (your settings) is kept on purpose.
Type: filesandordirs; Name: "{code:GetVst3Dir}\HumScribe.vst3"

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

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpFinished then
    WizardForm.FinishedLabel.Caption :=
      'HumScribe is installed.' + #13#10#13#10 +
      'In FL Studio: Options > Manage plugins > Find installed plugins, then add HumScribe ' +
      'as an effect on the mixer track you want to record.' + #13#10#13#10 +
      'Other DAWs: rescan your VST3 plugins.';
end;

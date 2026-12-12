; Build with build-installer.ps1 using a checked payload.
#ifndef PayloadDir
  #error PayloadDir is required
#endif
#ifndef ModVersion
  #error ModVersion is required; use build-installer.ps1
#endif
#ifndef OutputDir
  #define OutputDir "..\dist-installer"
#endif
#ifndef DefaultRenderer
  #define DefaultRenderer "Original"
#endif
#if (DefaultRenderer != "Original") && (DefaultRenderer != "DXVK")
  #error DefaultRenderer must be Original or DXVK
#endif
#if DefaultRenderer == "DXVK"
  #if !FileExists(PayloadDir + "\renderer-dxvk-x86\d3d9.dll")
    #error DXVK default requires the checked renderer bundle
  #endif
#endif

[Setup]
#ifdef InstallerSmoke
AppId={{8DE44CFA-A638-4B40-9A57-A43A5E987164}
  #define ProductName "Blood Money VR Installer Test"
#elif defined InstallerPreview
AppId={{B04697BC-44B4-4D4F-BF5D-59D1C07F96FF}
  #define ProductName "Blood Money VR Preview"
#else
AppId={{D3F39551-4E6C-456B-9A29-6DF9D7CB7A47}
  #define ProductName "Blood Money VR"
#endif
AppName={#ProductName}
AppVersion={#ModVersion}
AppPublisher=Blood Money VR project
AppComments=Community VR mod for Hitman: Blood Money (early-access community mod)
#ifdef InstallerPreview
DefaultDirName={localappdata}\BloodMoneyVR-Preview
#else
DefaultDirName={localappdata}\BloodMoneyVR
#endif
UsePreviousAppDir=yes
DefaultGroupName={#ProductName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
MinVersion=10.0
ArchitecturesAllowed=x64compatible
OutputDir={#OutputDir}
#ifdef InstallerPreview
OutputBaseFilename=BloodMoneyVR-{#ModVersion}-Preview-Setup
#else
OutputBaseFilename=BloodMoneyVR-{#ModVersion}-Setup
#endif
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#ProductName}
UninstallDisplayIcon={app}\BloodMoneyVR.exe
CloseApplications=no
RestartApplications=no
SetupLogging=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
english.SettingsShortcut=Blood Money VR Settings
english.GameTitle=Select Hitman: Blood Money
english.GameSubtitle=Steam libraries are searched automatically. You can select the game executable yourself.
english.GameDescription=Choose HitmanBloodMoney.exe from your installed game. The mod will be installed separately on the next page.
english.GameExe=Game executable:
english.GameFilter=Hitman: Blood Money executable|HitmanBloodMoney.exe|Executable files|*.exe
english.InvalidGame=Select an existing HitmanBloodMoney.exe. Quotes, relative paths and line breaks are not allowed.
english.UnknownGame=This game executable is not supported by this build. Select the original supported Steam executable or the supported PC version. SHA256: %1
english.GameReadError=The game executable could not be checked. Check that the file is readable.
english.SeparateDirectory=Choose a separate folder for the mod, rather than the game folder itself.
english.ShortDirectory=Choose a shorter mod folder path (under 220 characters).
english.GameLabel=Game:
english.RuntimeNote=After installation, choose Quest Link / Air Link, Virtual Desktop / VDXR, or SteamVR in Blood Money VR Settings. For Steam Link on Quest, connect to this PC first; Save & play starts SteamVR and checks the headset before launching the game.
english.DesktopIcon=Create desktop shortcuts for Play and Settings
english.LaunchVR=Launch Blood Money VR
english.OpenGuide=Read the installation and controls guide
english.Busy=Blood Money VR is running from the selected folder. Save and close the game and VR helpers, then retry. The installer will not close them for you.
english.CannotInspect=The installer could not check whether this mod folder is in use. Close Blood Money and its VR helpers, then retry.
english.CannotWrite=The selected mod folder is not writable. Choose a folder in your user profile, such as the default location.
english.ConfigWriteFailed=The mod settings could not be saved. Check write access to the mod folder.
english.UpgradeFailed=The previous Blood Money VR installation could not be replaced. Its registered folder or uninstaller is unavailable. Repair or uninstall that installation before retrying.
english.UpgradeSettingsFailed=The old mod settings could not be removed. The update was stopped; keep the installer log for diagnostics.
english.UnsafeDirectory=The mod folder and its parents must be regular folders, without junctions or symbolic links.
english.UpgradeNote=The previous installed copy and all eight mod and launcher INI files will be removed. This installation uses fresh settings; choose your connection again in Blood Money VR Settings. Shortcuts will point to this installation.

[Tasks]
Name: "desktopicon"; Description: "{cm:DesktopIcon}"

[Files]
Source: "{#PayloadDir}\*"; DestDir: "{app}"; Excludes: "*.ini,BloodMoneyVR.exe"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#PayloadDir}\*.ini"; DestDir: "{app}"; Flags: ignoreversion uninsneveruninstall
Source: "{#PayloadDir}\BloodMoneyVR.exe"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
#if defined InstallerSmoke || defined InstallerPreview
Name: "{userprograms}\{#ProductName}"; Filename: "{app}\BloodMoneyVR.exe"; WorkingDir: "{app}"
Name: "{userprograms}\{#ProductName} Settings"; Filename: "{app}\BloodMoneyVR.exe"; Parameters: "--settings"; WorkingDir: "{app}"
Name: "{userdesktop}\{#ProductName}"; Filename: "{app}\BloodMoneyVR.exe"; WorkingDir: "{app}"; Tasks: desktopicon
Name: "{userdesktop}\{#ProductName} Settings"; Filename: "{app}\BloodMoneyVR.exe"; Parameters: "--settings"; WorkingDir: "{app}"; Tasks: desktopicon
#else
Name: "{userprograms}\Blood Money VR"; Filename: "{app}\BloodMoneyVR.exe"; WorkingDir: "{app}"
Name: "{userprograms}\{cm:SettingsShortcut}"; Filename: "{app}\BloodMoneyVR.exe"; Parameters: "--settings"; WorkingDir: "{app}"
Name: "{userdesktop}\Blood Money VR"; Filename: "{app}\BloodMoneyVR.exe"; WorkingDir: "{app}"; Tasks: desktopicon
Name: "{userdesktop}\{cm:SettingsShortcut}"; Filename: "{app}\BloodMoneyVR.exe"; Parameters: "--settings"; WorkingDir: "{app}"; Tasks: desktopicon
#endif

[Run]
Filename: "{app}\BloodMoneyVR.exe"; Description: "{cm:LaunchVR}"; Flags: postinstall nowait skipifsilent unchecked
Filename: "{app}\README-EN.txt"; Description: "{cm:OpenGuide}"; Flags: shellexec postinstall skipifsilent

[Code]
const
  PublishedUninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{D3F39551-4E6C-456B-9A29-6DF9D7CB7A47}_is1';
  SteamHash = 'b45bf59665f98b6547152218f33a0fe006836290f004960a49c37918f22d2713';
  LegacyHash = 'c83423b8b5003297869bc1f2cca73ca4336caedd3cd45a3867ab205406dafa8d';
  Retail10Hash = 'bf5fbd3cff9b7e926a38b0719737a43fc96d42d03cfa618ee3b9ce17aee42d23';
  EidosHash = '957fe9738a10cdc23c371628f36142e4cda65057f59127e277ebb05c68ded7ae';
  Eidos12Hash = '63ac4d021f6541297ff71b15a2cb40cfdcffecdec4c1adc71dbbc20aa28a17a4';
var
  GamePage: TInputFileWizardPage;
  SelectedGame: String;
  PreviousRemoved: Boolean;
  PreviousFolder: String;

function UninstallKey: String;
begin
#ifdef InstallerSmoke
  Result := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{8DE44CFA-A638-4B40-9A57-A43A5E987164}_is1';
#elif defined InstallerPreview
  Result := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{B04697BC-44B4-4D4F-BF5D-59D1C07F96FF}_is1';
#else
  Result := PublishedUninstallKey;
#endif
end;

function InitializeSetup: Boolean;
var
  FixtureId: String;
begin
#ifdef InstallerSmoke
  { Test installers require an explicit fixture invocation and separate /DIR. }
  Result := False;
#else
  Result := True;
#endif
  FixtureId := ExpandConstant('{param:FIXTUREAPPID|}');
  if FixtureId <> '' then begin
#ifdef InstallerSmoke
    Result := CompareText(FixtureId, '8DE44CFA-A638-4B40-9A57-A43A5E987164') = 0;
#else
    { A fixture must never overwrite the real app's registration. }
    Result := False;
#endif
  end;
end;

function AbsolutePath(const Value: String): Boolean;
begin
  Result := False;
  if (Value = '') or (Length(Value) >= 260) or (Pos('"', Value) <> 0) or
     (Pos(#13, Value) <> 0) or (Pos(#10, Value) <> 0) then Exit;
  if Length(Value) < 3 then Exit;
  Result := ((Value[2] = ':') and ((Value[3] = '\') or (Value[3] = '/'))) or
            (Copy(Value, 1, 2) = '\\');
end;

function CanonicalFolder(const Value: String): String;
begin
  Result := RemoveBackslashUnlessRoot(ExpandFileName(Value));
  StringChangeEx(Result, '/', '\', True);
end;

#ifdef InstallerPreview
function IsPublishedFolder(const Folder: String): Boolean;
var
  Registered: String;
begin
  Result := CompareText(Folder, CanonicalFolder(ExpandConstant('{localappdata}\BloodMoneyVR'))) = 0;
  if not Result then
    if RegQueryStringValue(HKCU32, PublishedUninstallKey, 'InstallLocation', Registered) then
      Result := CompareText(Folder, CanonicalFolder(Registered)) = 0;
  if not Result then
    if RegQueryStringValue(HKCU64, PublishedUninstallKey, 'InstallLocation', Registered) then
      Result := CompareText(Folder, CanonicalFolder(Registered)) = 0;
end;
#endif

function CheckIdle(const Helper, Folder: String): String;
var
  ExitCode: Integer;
begin
  Result := '';
  if not Exec(Helper, '--check-install-path "' + Folder + '"',
    ExpandConstant('{tmp}'), SW_HIDE, ewWaitUntilTerminated, ExitCode) then
    Result := CustomMessage('CannotInspect')
  else if ExitCode = 4 then Result := CustomMessage('Busy')
  else if ExitCode <> 0 then Result := CustomMessage('CannotInspect');
  if Result <> '' then Log('Folder check failed: ' + Folder);
end;

function FolderWritable(const Folder: String): Boolean;
var
  I: Integer;
  Probe: String;
begin
  Result := False;
  if not ForceDirectories(Folder) then Exit;
  for I := 0 to 99 do begin
    Probe := AddBackslash(Folder) + '.BloodMoneyVR-write-check-' + IntToStr(I) + '.tmp';
    if not FileExists(Probe) and not DirExists(Probe) then begin
      if SaveStringToFile(Probe, 'write check', False) then Result := DeleteFile(Probe);
      Exit;
    end;
  end;
end;

function NativeFileAttributes(const FileName: String): LongWord;
  external 'GetFileAttributesW@kernel32.dll stdcall';

function RegularFolderChain(const Folder: String): Boolean;
var
  Current, Parent: String;
  Attributes: LongWord;
begin
  Result := False;
  Current := CanonicalFolder(Folder);
  while Current <> '' do begin
    if DirExists(Current) then begin
      Attributes := NativeFileAttributes(Current);
      if (Attributes = $FFFFFFFF) or ((Attributes and $400) <> 0) then Exit;
    end;
    Parent := ExtractFileDir(Current);
    if CompareText(Parent, Current) = 0 then Break;
    Current := Parent;
  end;
  Result := True;
end;

function RemoveOldSettings(const Folder: String): String;
var
  Names: TArrayOfString;
  I: Integer;
  FileName: String;
begin
  Result := CustomMessage('UnsafeDirectory');
  if not RegularFolderChain(Folder) then Exit;
  Names := ['camera.ini', 'vr.ini', 'hands.ini', 'reload.ini', 'mod.ini',
            'weapon-grips.ini', 'grip-tuning.ini', 'launcher.ini'];
  Result := CustomMessage('UpgradeSettingsFailed');
  for I := 0 to GetArrayLength(Names) - 1 do begin
    FileName := AddBackslash(Folder) + Names[I];
    { Unlink only these known files. This also breaks hard/symbolic file links
      instead of overwriting another file through an existing link. }
    if DirExists(FileName) then Exit;
    if FileExists(FileName) and not DeleteFile(FileName) then Exit;
  end;
  Result := '';
end;

function FinishReplacement(const Destination: String): String;
begin
  Result := '';
  if CompareText(PreviousFolder, Destination) <> 0 then begin
    { Do not silently leave a launchable old copy if uninstall could not
      remove a binary (for example, a process started after the idle check). }
    if FileExists(AddBackslash(PreviousFolder) + 'BloodMoneyVR.exe') or
       FileExists(AddBackslash(PreviousFolder) + 'LaunchVR.exe') or
       FileExists(AddBackslash(PreviousFolder) + 'LaunchCamera.exe') or
       FileExists(AddBackslash(PreviousFolder) + 'BloodMoneyCamera.dll') or
       FileExists(AddBackslash(PreviousFolder) + 'BloodMoneyHands.dll') or
       FileExists(AddBackslash(PreviousFolder) + 'BloodMoneyReload.dll') then
      Result := CustomMessage('UpgradeFailed') + #13#10 + PreviousFolder;
  end;
end;

function ReplacePrevious(const Helper, Destination, GameFolder: String): String;
var
  RootKey: Integer;
  Folder, Uninstaller, Name, Target: String;
  ExitCode: Integer;
begin
  Result := '';
  if PreviousRemoved then begin Result := FinishReplacement(Destination); Exit; end;
  { Only our current-user AppId is eligible. Never enumerate/delete directories. }
  RootKey := HKCU32;
  if not RegKeyExists(RootKey, UninstallKey) then begin
    RootKey := HKCU64;
    if not RegKeyExists(RootKey, UninstallKey) then Exit;
  end;
  Result := CustomMessage('UpgradeFailed');
  if not RegQueryStringValue(RootKey, UninstallKey, 'InstallLocation', Folder) or
     not RegQueryStringValue(RootKey, UninstallKey, 'UninstallString', Uninstaller) then Exit;
  Folder := Trim(Folder);
  Uninstaller := Trim(Uninstaller);
  if (Length(Uninstaller) > 2) and (Uninstaller[1] = '"') and
     (Uninstaller[Length(Uninstaller)] = '"') then
    Uninstaller := Copy(Uninstaller, 2, Length(Uninstaller) - 2);
  if not AbsolutePath(Folder) or not AbsolutePath(Uninstaller) then Exit;
  Folder := CanonicalFolder(Folder);
  if (Length(Folder) <= 3) or not DirExists(Folder) or
     (CompareText(Folder, GameFolder) = 0) then Exit;
  if not RegularFolderChain(Folder) then begin Result := CustomMessage('UnsafeDirectory'); Exit; end;
  Name := Lowercase(ExtractFileName(Uninstaller));
  if (Length(Name) <> 12) or (Copy(Name, 1, 5) <> 'unins') or
     (StrToIntDef(Copy(Name, 6, 3), -1) < 0) or (Copy(Name, 9, 4) <> '.exe') or
     (CompareText(CanonicalFolder(ExtractFileDir(Uninstaller)), Folder) <> 0) or
     not FileExists(Uninstaller) then Exit;
  Result := CheckIdle(Helper, Folder);
  if Result <> '' then Exit;
  { Older uninstallers use the installed launcher for their in-use check.
    A missing launcher can be repaired from this verified installer payload. }
  Target := AddBackslash(Folder) + 'BloodMoneyVR.exe';
  if not FileExists(Target) then
    if not FileCopy(Helper, Target, True) then begin Result := CustomMessage('UpgradeFailed'); Exit; end;
  Log('Replacing registered installation: ' + Folder);
  if not Exec(Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', Folder,
    SW_HIDE, ewWaitUntilTerminated, ExitCode) then begin Result := CustomMessage('UpgradeFailed'); Exit; end;
  if ExitCode <> 0 then begin Result := CustomMessage('UpgradeFailed'); Exit; end;
  PreviousFolder := Folder;
  PreviousRemoved := True;
  Result := RemoveOldSettings(Folder);
  if Result <> '' then Exit;
  Result := FinishReplacement(Destination);
end;

// Read the two quoted tokens used by Steam's VDF/ACF entries. Nested structures
// and comments do not produce a value. Escaped path separators are decoded.
function QuotedToken(const Line: String; var At: Integer; var Token: String): Boolean;
var
  Ch: Char;
begin
  Result := False;
  Token := '';
  while (At <= Length(Line)) and (Line[At] <= ' ') do At := At + 1;
  if At > Length(Line) then Exit;
  if Line[At] <> '"' then Exit;
  At := At + 1;
  while At <= Length(Line) do begin
    Ch := Line[At];
    At := At + 1;
    if Ch = '"' then begin Result := True; Exit; end;
    if (Ch = '\') and (At <= Length(Line)) then begin
      if (Line[At] = '\') or (Line[At] = '"') then begin
        Ch := Line[At];
        At := At + 1;
      end;
    end;
    Token := Token + Ch;
  end;
end;

function EntryValue(const FileName, Key: String): String;
var
  Lines: TArrayOfString;
  I, At: Integer;
  Name, Value: String;
begin
  Result := '';
  if not LoadStringsFromFile(FileName, Lines) then Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    At := 1;
    if QuotedToken(Lines[I], At, Name) and QuotedToken(Lines[I], At, Value) then
      if CompareText(Name, Key) = 0 then begin Result := Value; Exit; end;
  end;
end;

function LibraryGame(const LibraryPath: String): String;
var
  Folder, Candidate: String;
begin
  Result := '';
  Folder := EntryValue(AddBackslash(LibraryPath) + 'steamapps\appmanifest_6860.acf', 'installdir');
  if (Folder = '') or (Pos('\', Folder) <> 0) or (Pos('/', Folder) <> 0) or
     (Folder = '.') or (Folder = '..') then Folder := 'Hitman Blood Money';
  Candidate := AddBackslash(LibraryPath) + 'steamapps\common\' + Folder + '\HitmanBloodMoney.exe';
  if FileExists(Candidate) then Result := Candidate;
end;

function FindSteamGame: String;
var
  SteamPath, Installed, Name, Value: String;
  Lines: TArrayOfString;
  I, At: Integer;
begin
  Result := '';
  if RegQueryStringValue(HKLM32, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\Steam App 6860', 'InstallLocation', Installed) then begin
    Installed := AddBackslash(Installed) + 'HitmanBloodMoney.exe';
    if FileExists(Installed) then begin Result := Installed; Exit; end;
  end;
  if not RegQueryStringValue(HKCU, 'Software\Valve\Steam', 'SteamPath', SteamPath) then
    if not RegQueryStringValue(HKLM32, 'Software\Valve\Steam', 'InstallPath', SteamPath) then Exit;
  Result := LibraryGame(SteamPath);
  if Result <> '' then Exit;
  if not LoadStringsFromFile(AddBackslash(SteamPath) + 'steamapps\libraryfolders.vdf', Lines) then Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    At := 1;
    if QuotedToken(Lines[I], At, Name) and QuotedToken(Lines[I], At, Value) then
      if (CompareText(Name, 'path') = 0) or ((StrToIntDef(Name, -1) >= 0) and AbsolutePath(Value)) then begin
        Result := LibraryGame(Value);
        if Result <> '' then Exit;
      end;
  end;
end;

function ValidateGame: Boolean;
var
  Hash: String;
begin
  Result := False;
  SelectedGame := Trim(GamePage.Values[0]);
  if not AbsolutePath(SelectedGame) or not FileExists(SelectedGame) or
     (CompareText(ExtractFileName(SelectedGame), 'HitmanBloodMoney.exe') <> 0) then begin
    SuppressibleMsgBox(CustomMessage('InvalidGame'), mbError, MB_OK, IDOK);
    Exit;
  end;
  try
    Hash := Lowercase(GetSHA256OfFile(SelectedGame));
  except
    SuppressibleMsgBox(CustomMessage('GameReadError'), mbError, MB_OK, IDOK);
    Exit;
  end;
  if (Hash <> SteamHash) and (Hash <> LegacyHash) and (Hash <> Retail10Hash) and (Hash <> EidosHash) and (Hash <> Eidos12Hash) then begin
    SuppressibleMsgBox(FmtMessage(CustomMessage('UnknownGame'), [Hash]), mbError, MB_OK, IDOK);
    Exit;
  end;
  Result := True;
end;

function ExistingGame: String;
var
  Folder, Line: String;
  Lines: TArrayOfString;
  I, EqualsAt: Integer;
  InGame: Boolean;
begin
  Result := '';
  if not RegQueryStringValue(HKCU32, UninstallKey, 'InstallLocation', Folder) then
    if not RegQueryStringValue(HKCU64, UninstallKey, 'InstallLocation', Folder) then Exit;
  if not AbsolutePath(Folder) then Exit;
  if not LoadStringsFromFile(AddBackslash(Folder) + 'launcher.ini', Lines) then Exit;
  InGame := False;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    Line := Trim(Lines[I]);
    if Copy(Line, 1, 1) = '[' then InGame := CompareText(Line, '[Game]') = 0;
    EqualsAt := Pos('=', Line);
    if InGame and (EqualsAt > 0) and (CompareText(Trim(Copy(Line, 1, EqualsAt - 1)), 'Exe') = 0) then
      Result := Trim(Copy(Line, EqualsAt + 1, Length(Line)));
  end;
end;

procedure InitializeWizard;
var
  Candidate: String;
begin
  GamePage := CreateInputFilePage(wpWelcome, CustomMessage('GameTitle'),
    CustomMessage('GameSubtitle'), CustomMessage('GameDescription'));
  GamePage.Add(CustomMessage('GameExe'), CustomMessage('GameFilter'), '.exe');
  Candidate := ExpandConstant('{param:GAMEEXE|}');
  if Candidate = '' then Candidate := ExistingGame;
  if Candidate = '' then Candidate := GetPreviousData('GameExe', '');
  if Candidate = '' then Candidate := FindSteamGame;
  GamePage.Values[0] := Candidate;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  ModPath, GamePath: String;
begin
  Result := True;
  if CurPageID = GamePage.ID then Result := ValidateGame;
  if CurPageID = wpSelectDir then begin
    ModPath := RemoveBackslashUnlessRoot(ExpandFileName(WizardDirValue));
    GamePath := RemoveBackslashUnlessRoot(ExpandFileName(ExtractFileDir(SelectedGame)));
    StringChangeEx(ModPath, '/', '\', True);
    StringChangeEx(GamePath, '/', '\', True);
    if CompareText(ModPath, GamePath) = 0 then begin
      SuppressibleMsgBox(CustomMessage('SeparateDirectory'), mbError, MB_OK, IDOK);
      Result := False;
    end;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Helper, ModPath, GamePath: String;
begin
  Result := '';
  if not ValidateGame then begin Result := CustomMessage('InvalidGame'); Exit; end;
  ModPath := RemoveBackslashUnlessRoot(ExpandFileName(WizardDirValue));
  GamePath := RemoveBackslashUnlessRoot(ExpandFileName(ExtractFileDir(SelectedGame)));
  StringChangeEx(ModPath, '/', '\', True);
  StringChangeEx(GamePath, '/', '\', True);
  if CompareText(ModPath, GamePath) = 0 then begin Result := CustomMessage('SeparateDirectory'); Exit; end;
#ifdef InstallerPreview
  if IsPublishedFolder(ModPath) then begin
    Result := 'Select a separate folder for Blood Money VR Preview.';
    Exit;
  end;
#endif
  if Length(ModPath) >= 220 then begin Result := CustomMessage('ShortDirectory'); Exit; end;
  // The temporary helper inspects module paths only. It never closes processes.
  ExtractTemporaryFile('BloodMoneyVR.exe');
  Helper := ExpandConstant('{tmp}\BloodMoneyVR.exe');
  Result := CheckIdle(Helper, ModPath);
  if Result <> '' then Exit;
  if not RegularFolderChain(ModPath) then begin Result := CustomMessage('UnsafeDirectory'); Exit; end;
  if not FolderWritable(ModPath) then begin Result := CustomMessage('CannotWrite'); Exit; end;
  Result := ReplacePrevious(Helper, ModPath, GamePath);
  if Result <> '' then Exit;
  Result := RemoveOldSettings(ModPath);
end;

procedure AddMissingSetting(const Section, Key, Value, FileName: String);
begin
  { Presence, not value, matters: preserve explicit 0/Default/Meta and empty keys. }
  if not IniKeyExists(Section, Key, FileName) then
    if not SetIniString(Section, Key, Value, FileName) then
      RaiseException(CustomMessage('ConfigWriteFailed'));
end;

procedure SaveGameSelection;
var
  Lines: TArrayOfString;
  FileName: String;
begin
  FileName := ExpandConstant('{app}\launcher.ini');
  { Every install starts fresh; only this wizard's current game choice is used. }
  Lines := ['[Game]', 'Exe=' + SelectedGame, '', '[Launcher]',
            'Connection=Auto', 'Language=en', 'Renderer={#DefaultRenderer}'];
  if not SaveStringsToUTF8FileWithoutBOM(FileName, Lines, False) then
    RaiseException(CustomMessage('ConfigWriteFailed'));
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then begin
    SaveGameSelection;
    { The freshly installed profile must not enable the dev inventory cheat. }
    if not SetIniString('Interaction', 'DebugMeleeInventory', '0',
        ExpandConstant('{app}\hands.ini')) then
      RaiseException(CustomMessage('ConfigWriteFailed'));
    { Also support older checked profiles without the fallback fields. }
    AddMissingSetting('VR', 'AllowBackendFallback', '1', ExpandConstant('{app}\vr.ini'));
    AddMissingSetting('Audio', 'Output', 'Auto', ExpandConstant('{app}\vr.ini'));
    AddMissingSetting('Audio', 'FallbackToDefault', '1', ExpandConstant('{app}\vr.ini'));
  end;
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  SetPreviousData(PreviousDataKey, 'GameExe', SelectedGame);
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
begin
  Result := CustomMessage('GameLabel') + NewLine + Space + SelectedGame + NewLine + NewLine +
    MemoDirInfo + NewLine + NewLine;
  if RegKeyExists(HKCU32, UninstallKey) or RegKeyExists(HKCU64, UninstallKey) then
    Result := Result + CustomMessage('UpgradeNote') + NewLine + NewLine;
  Result := Result + CustomMessage('RuntimeNote') + NewLine + NewLine + MemoTasksInfo;
end;

function InitializeUninstall: Boolean;
var
  ExitCode: Integer;
  Helper: String;
begin
  Result := False;
  Helper := ExpandConstant('{app}\BloodMoneyVR.exe');
  if not Exec(Helper, '--check-install-path "' + ExpandConstant('{app}') + '"',
    ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, ExitCode) then begin
    SuppressibleMsgBox(CustomMessage('CannotInspect'), mbError, MB_OK, IDOK); Exit;
  end;
  if ExitCode <> 0 then begin
    if ExitCode = 4 then
      SuppressibleMsgBox(CustomMessage('Busy'), mbError, MB_OK, IDOK)
    else
      SuppressibleMsgBox(CustomMessage('CannotInspect'), mbError, MB_OK, IDOK);
    Exit;
  end;
  Result := True;
end;

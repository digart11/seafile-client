#ifndef PayloadDir
  #define PayloadDir "..\..\release\Seafile-digART-x64"
#endif
#ifndef OutputPath
  #define OutputPath "..\..\release\installer"
#endif

#include "..\src\digart-version.h"
#define MyAppName "Seafile (digART Edition)"
#define MyAppVersion DIGART_MOD_VERSION
#define MyAppId "Seafile-digART-Edition"
#define MyAppExeName "seafile-applet.exe"

[Setup]
AppId={#MyAppId}
VersionInfoVersion={#DIGART_FILE_VERSION}
VersionInfoProductTextVersion={#MyAppVersion}
VersionInfoDescription=Seafile digART Mod {#MyAppVersion} Setup
UsePreviousAppDir=yes
UsePreviousTasks=yes
UninstallLogMode=append
SetupMutex=Global\digART.Seafile.Setup
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher=digART
AppVerName={#MyAppName} {#MyAppVersion}
DefaultDirName={autopf}\Seafile
DefaultGroupName=Seafile
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern dark
WizardSizePercent=125,115
DisableWelcomePage=yes
Compression=lzma2/max
SolidCompression=yes
OutputBaseFilename=Seafile-digART-Mod-{#MyAppVersion}-x64-Setup
OutputDir={#OutputPath}
SetupIconFile={#PayloadDir}\orange-cloud.ico
LicenseFile={#PayloadDir}\LICENSE.txt
UninstallDisplayIcon={app}\orange-cloud.ico
CloseApplications=no
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked
Name: "overlaypriority"; Description: "Prioritize Seafile sync icons (may displace other cloud sync icons)"; Check: FreshSetup

[Files]
Source: "..\images\graphite-install.png"; Flags: dontcopy
Source: "{#PayloadDir}\*"; DestDir: "{app}"; Excludes: "ShellExtension\*,Redist\*,unins*.exe,unins*.dat,unins*.msg,*.pdb,*.ilk,*.exp,*.lib,*-Preview.exe"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#PayloadDir}\ShellExtension\seafile_ext64.dll"; DestDir: "{commonappdata}\SeafileExt"; Flags: ignoreversion restartreplace uninsrestartdelete; Check: NeedShellFile
Source: "{#PayloadDir}\Redist\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall; Check: FreshSetup

[Icons]
Name: "{autoprograms}\Seafile"; Filename: "{app}\seafile-applet.exe"
Name: "{autodesktop}\Seafile"; Filename: "{app}\seafile-applet.exe"; Tasks: desktopicon

[UninstallRun]
Filename: "{app}\seafile-applet.exe"; Parameters: "--unregister-explorer-navigation"; Flags: runhidden waituntilterminated; RunOnceId: "RemoveExplorerNavigation"
; Supersede 9.0.22's unconditional delete in the appended uninstall log.
; Only CurUninstallStepChanged may delete an entry after verifying its value.
Filename: "{sys}\reg.exe"; Parameters: "query ""HKCU\Software\Microsoft\Windows\CurrentVersion\Run"" /v Seafile"; Flags: runhidden waituntilterminated; RunOnceId: "RemoveSeafileStartup"

[Run]
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing Microsoft Visual C++ runtime..."; Flags: waituntilterminated; Check: FreshSetup
Filename: "{app}\seafile-applet.exe"; Parameters: "--enable-explorer-navigation"; Flags: runhidden waituntilterminated runasoriginaluser; Check: FreshSetup
Filename: "{sys}\reg.exe"; Parameters: "add ""HKCU\Software\Microsoft\Windows\CurrentVersion\Run"" /v Seafile /t REG_SZ /d ""\""{app}\seafile-applet.exe\"""" /f"; Flags: runhidden waituntilterminated runasoriginaluser; Check: CreateStartup
Filename: "{app}\seafile-applet.exe"; Description: "Launch Seafile"; Flags: nowait postinstall skipifsilent runasoriginaluser; Check: CanLaunch

[Registry]
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; ValueData: "SeafileExt"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE607}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE607}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE607}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE607}"; ValueData: "SeafileExtIconSyncing"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE608}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE608}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE608}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE608}"; ValueData: "SeafileExtIconError"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE609}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE609}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE609}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE609}"; ValueData: "SeafileExtIconSynced"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60A}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60A}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60A}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60A}"; ValueData: "SeafileExtIconPartialSynced"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60B}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60B}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60B}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60B}"; ValueData: "SeafileExtIconCloud"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60C}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60C}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60C}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60C}"; ValueData: "SeafileExtIconReadOnly"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60D}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60D}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60D}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60D}"; ValueData: "SeafileExtIconLockedByOthers"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60E}"; ValueType: string; ValueData: "SeafileExt"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60E}\InprocServer32"; ValueType: string; ValueData: "{commonappdata}\SeafileExt\seafile_ext64.dll"
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE60E}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60E}"; ValueData: "SeafileExtIconLockedByMe"; Flags: uninsdeletevalue
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .01SeafileExtIconSynced"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE609}"; Flags: uninsdeletekey; Check: HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.01SeafileExtIconSynced"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE609}"; Flags: uninsdeletekey; Check: not HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .02SeafileExtIconSyncing"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE607}"; Flags: uninsdeletekey; Check: HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.02SeafileExtIconSyncing"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE607}"; Flags: uninsdeletekey; Check: not HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .03SeafileExtIconPartialSynced"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60A}"; Flags: uninsdeletekey; Check: HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.03SeafileExtIconPartialSynced"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60A}"; Flags: uninsdeletekey; Check: not HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .04SeafileExtIconLockedByOthers"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60D}"; Flags: uninsdeletekey; Check: HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.04SeafileExtIconLockedByOthers"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60D}"; Flags: uninsdeletekey; Check: not HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .05SeafileExtIconLockedByMe"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60E}"; Flags: uninsdeletekey; Check: HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.05SeafileExtIconLockedByMe"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60E}"; Flags: uninsdeletekey; Check: not HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .06SeafileExtIconReadOnly"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60C}"; Flags: uninsdeletekey; Check: HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.06SeafileExtIconReadOnly"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60C}"; Flags: uninsdeletekey; Check: not HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .07SeafileExtIconCloud"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60B}"; Flags: uninsdeletekey; Check: HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.07SeafileExtIconCloud"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60B}"; Flags: uninsdeletekey; Check: not HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .08SeafileExtIconError"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE608}"; Flags: uninsdeletekey; Check: HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.08SeafileExtIconError"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE608}"; Flags: uninsdeletekey; Check: not HighOverlayPriority
Root: HKLM; Subkey: "SOFTWARE\Classes\*\shellex\ContextMenuHandlers\SeafileExt"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\Directory\shellex\ContextMenuHandlers\SeafileExt"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\Folder\shellex\ContextMenuHandlers\SeafileExt"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\Directory\Background\shellex\ContextMenuHandlers\SeafileExt"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; ValueType: string; ValueName: "ContextMenuOptIn"; ValueData: ""

[Code]

const
  AppRegistration = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{#MyAppId}_is1';
  StartupKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
  ShellClass = 'SOFTWARE\Classes\CLSID\{AD201805-4E05-4F2F-B0DE-D0381E6AE60';
  OverlayKey = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\';
  StopMessage =
    'Setup cannot confirm that Seafile is stopped.' + #13#10 + #13#10 +
    'Let transfers finish, then choose Quit in the Seafile tray menu. ' +
    'Check other Windows sessions and retry. No processes will be stopped.';

var
  ExistingPath, ExistingVersion: String;
  ExistingPriority: Boolean;

function FreshSetup(): Boolean;
begin
  Result := ExistingPath = '';
end;

function CreateStartup(): Boolean;
begin
  Result := FreshSetup() and not RegValueExists(HKCU, StartupKey, 'Seafile');
end;

function HighOverlayPriority(): Boolean;
begin
  if FreshSetup() then
    Result := WizardIsTaskSelected('overlaypriority')
  else
    Result := ExistingPriority;
end;

function SamePath(A, B: String): Boolean;
begin
  Result := (A <> '') and (B <> '') and
    (CompareText(RemoveBackslashUnlessRoot(ExpandFileName(A)),
                 RemoveBackslashUnlessRoot(ExpandFileName(B))) = 0);
end;

function ShellFile(): String;
begin
  Result := ExpandConstant('{commonappdata}\SeafileExt\seafile_ext64.dll');
end;

function NeedShellFile(): Boolean;
begin
  // Explorer can hold this DLL open. Reuse byte-identical files on upgrade.
  Result := True;
  if not FreshSetup() and FileExists(ShellFile()) then
    Result := CompareText(GetSHA256OfFile(ShellFile()),
                          '{#GetSHA256OfFile(PayloadDir + "\ShellExtension\seafile_ext64.dll")}') <> 0;
end;

function RegistrationMatches(): Boolean;
var
  Directory, Version, Location, Publisher, Name, Uninstaller: String;
begin
  Result := False;
  if not RegQueryStringValue(HKLM64, AppRegistration, 'Inno Setup: App Path', Directory) or
     not RegQueryStringValue(HKLM64, AppRegistration, 'InstallLocation', Location) or
     not RegQueryStringValue(HKLM64, AppRegistration, 'DisplayVersion', Version) or
     not RegQueryStringValue(HKLM64, AppRegistration, 'Publisher', Publisher) or
     not RegQueryStringValue(HKLM64, AppRegistration, 'DisplayName', Name) or
     not RegQueryStringValue(HKLM64, AppRegistration, 'UninstallString', Uninstaller) then
    Exit;

  Uninstaller := RemoveQuotes(Uninstaller);
  Result := (Publisher = 'digART') and
    ((Version = '9.0.22') or (Version = '9.0.23') or (Version = '9.0.23.4') or (Version = '1.2 RC1') or
     (Version = '{#MyAppVersion}')) and
    (Name = '{#MyAppName} ' + Version) and
    (Version = ExistingVersion) and SamePath(Directory, ExistingPath) and
    SamePath(Directory, Location) and SamePath(Directory, ExtractFileDir(Uninstaller)) and
    FileExists(Uninstaller) and FileExists(ChangeFileExt(Uninstaller, '.dat'));
end;

function CheckOwnership(): String;
var
  Key, Path, Version, DefaultDir: String;
  I: Integer;
begin
  Result := 'A different or incomplete Seafile installation was detected. ' +
            'Restore its original installer registration before continuing.';
  if RegKeyExists(HKLM32, AppRegistration) or RegKeyExists(HKCU64, AppRegistration) or
     RegKeyExists(HKCU32, AppRegistration) then Exit;
  if FreshSetup() then begin
    if RegKeyExists(HKLM64, AppRegistration) or FileExists(ShellFile()) then Exit;
  end else begin
    if not RegistrationMatches() then Exit;
    // The applet may be missing after an interrupted installation.
    Path := AddBackslash(ExistingPath) + '{#MyAppExeName}';
    if FileExists(Path) then begin
      if not GetVersionNumbersString(Path, Version) then Exit;
      if (Version <> '9.0.22.0') and (Version <> '9.0.23.0') and
         (Version <> '9.0.23.4') and (Version <> '1.2.0.1') and (Version <> '{#DIGART_FILE_VERSION}') then Exit;
    end;
  end;

  DefaultDir := ExpandConstant('{autopf}\Seafile');
  if FileExists(DefaultDir + '\bin\{#MyAppExeName}') or
     (FileExists(DefaultDir + '\{#MyAppExeName}') and not SamePath(DefaultDir, ExistingPath)) then Exit;

  for I := 1 to 9 do begin
    Key := ShellClass + Copy('6789ABCDE', I, 1) + '}';
    if RegKeyExists(HKLM64, Key) then begin
      if FreshSetup() then Exit;
      Key := Key + '\InprocServer32';
      if RegKeyExists(HKLM64, Key) and
         (not RegQueryStringValue(HKLM64, Key, '', Path) or not SamePath(Path, ShellFile())) then Exit;
    end;
  end;
  Result := '';
end;

function SeafileProcessesRunning(): Boolean;
var
  WMI, Services, Processes: Variant;
begin
  Result := True;
  try
    WMI := CreateOleObject('WbemScripting.SWbemLocator');
    Services := WMI.ConnectServer('.', 'root\CIMV2');
    Processes := Services.ExecQuery(
      'SELECT Name FROM Win32_Process WHERE Name="seafile-applet.exe" OR Name="seaf-daemon.exe"');
    Result := Processes.Count > 0;
  except
    Log('Unable to verify Seafile process state.');
  end;
end;

function RequireStopped(Silent: Boolean): Boolean;
begin
  Result := False;
  while SeafileProcessesRunning() do begin
    Log(StopMessage);
    if Silent then Exit;
    if SuppressibleMsgBox(StopMessage, mbError, MB_RETRYCANCEL, IDCANCEL) <> IDRETRY then Exit;
  end;
  Result := True;
end;

function CheckStoppedProfiles(): Boolean;
var
  Tool, Problem: String;
  Status: Integer;
begin
  Result := False;
  Tool := ExpandConstant('{app}\recovery-check.exe');
  Problem := 'Seafile cannot verify all configured local profiles. Restore access to the stopped profiles or repair digART Mod {#MyAppVersion} before uninstalling.';
  if FileExists(Tool) and
     (CompareText(GetSHA256OfFile(Tool), '{#GetSHA256OfFile(PayloadDir + "\recovery-check.exe")}') = 0) then
    if Exec(Tool, '--stopped-profiles', ExpandConstant('{sys}'), SW_HIDE, ewWaitUntilTerminated, Status) then begin
      Result := Status = 0;
      if Status = 10 then
        Problem := 'Seafile has pending file changes. Open Issues in digART Mod {#MyAppVersion}, preserve the versions and complete recovery before uninstalling.';
    end;
  if not Result then begin
    Problem := Problem + #13#10 + 'Do not start an older engine on this profile. For rollback, restore matching offline checkpoints.';
    Log(Problem);
    SuppressibleMsgBox(Problem, mbError, MB_OK, IDOK);
  end;
end;

function InitializeUninstall(): Boolean;
begin
  Result := RequireStopped(UninstallSilent());
  if Result then Result := CheckStoppedProfiles();
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Command: String;
begin
  if CurUninstallStep = usUninstall then begin
    if not RequireStopped(UninstallSilent()) then Abort;
    if not CheckStoppedProfiles() then Abort;
  end;
  if CurUninstallStep = usPostUninstall then begin
    if RegQueryStringValue(HKCU, StartupKey, 'Seafile', Command) and
       (CompareText(RemoveQuotes(Command), ExpandConstant('{app}\{#MyAppExeName}')) = 0) then
      if not RegDeleteValue(HKCU, StartupKey, 'Seafile') then
        Log('Could not remove the current user startup entry.');
  end;
end;

function InitializeSetup(): Boolean;
var
  Error, PreviousTasks: String;
begin
  if RegKeyExists(HKLM64, AppRegistration) then begin
    RegQueryStringValue(HKLM64, AppRegistration, 'Inno Setup: App Path', ExistingPath);
    RegQueryStringValue(HKLM64, AppRegistration, 'DisplayVersion', ExistingVersion);
    RegQueryStringValue(HKLM64, AppRegistration, 'Inno Setup: Selected Tasks', PreviousTasks);
    ExistingPriority := RegKeyExists(HKLM64, OverlayKey + '                .01SeafileExtIconSynced') or
      (Pos(',overlaypriority,', ',' + Lowercase(PreviousTasks) + ',') <> 0);
  end;
  Error := CheckOwnership();
  Result := Error = '';
  if not Result then begin
    Log(Error);
    SuppressibleMsgBox(Error, mbError, MB_OK, IDOK);
  end;
end;

function IsDirEmpty(Directory: String): Boolean;
var
  Entry: TFindRec;
begin
  Result := False;
  if not FindFirst(AddBackslash(Directory) + '*', Entry) then Exit;
  try
    repeat
      if (Entry.Name <> '.') and (Entry.Name <> '..') then Exit;
    until not FindNext(Entry);
    Result := True;
  finally
    FindClose(Entry);
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Destination: String;
begin
  Result := CheckOwnership();
  if Result <> '' then Exit;
  Destination := ExpandConstant('{app}');
  if FileExists(AddBackslash(Destination) + 'bin\{#MyAppExeName}') then begin
    Result := 'The selected folder contains a different Seafile distribution.';
    Exit;
  end;
  if FreshSetup() then begin
    if DirExists(Destination) and not IsDirEmpty(Destination) then begin
      Result := 'Choose an empty directory for the new Seafile installation.';
      Exit;
    end;
  end else if not SamePath(Destination, ExistingPath) then begin
    Result := 'Updates and repairs must use the registered installation directory.';
    Exit;
  end;
  if not RequireStopped(WizardSilent()) then Result := StopMessage;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then
    if not RequireStopped(WizardSilent()) then Abort;
end;

function CanLaunch(): Boolean;
begin
  Result := not SeafileProcessesRunning();
end;

procedure AddFeature(Page: TWizardPage; X, Y: Integer; Caption: String);
var
  IconLabel, TextLabel: TNewStaticText;
begin
  IconLabel := TNewStaticText.Create(Page);
  IconLabel.Parent := Page.Surface;
  IconLabel.Left := X;
  IconLabel.Top := Y;
  IconLabel.Font.Color := $00CCE289;
  IconLabel.Font.Size := 13;
  IconLabel.Font.Style := [fsBold];
  IconLabel.Caption := '+';

  TextLabel := TNewStaticText.Create(Page);
  TextLabel.Parent := Page.Surface;
  TextLabel.Left := X + ScaleX(22);
  TextLabel.Top := Y + ScaleY(2);
  TextLabel.Font.Size := 9;
  TextLabel.Caption := Caption;
end;

procedure InitializeWizard();
var
  Page: TWizardPage;
  Artwork: TBitmapImage;
  Label1, Label2, Label3, Label4: TNewStaticText;
  X, Y, W, H: Integer;
begin
  Page := CreateCustomPage(
    wpWelcome,
    'Welcome to Seafile',
    'Discover the digART Edition'
  );

  ExtractTemporaryFile('graphite-install.png');

  H := Page.SurfaceHeight - ScaleY(8);
  W := H * 460 div 562;

  Artwork := TBitmapImage.Create(Page);
  Artwork.Parent := Page.Surface;
  Artwork.Left := 0;
  Artwork.Top := ScaleY(4);
  Artwork.Width := W;
  Artwork.Height := H;
  Artwork.Stretch := True;
  Artwork.PngImage.LoadFromFile(
    ExpandConstant('{tmp}\graphite-install.png')
  );

  X := W + ScaleX(18);

  Label1 := TNewStaticText.Create(Page);
  Label1.Parent := Page.Surface;
  Label1.Left := X;
  Label1.Top := ScaleY(8);
  Label1.Font.Size := 22;
  Label1.Font.Style := [fsBold];
  Label1.Caption := 'Seafile';

  Label2 := TNewStaticText.Create(Page);
  Label2.Parent := Page.Surface;
  Label2.Left := X;
  Label2.Top := ScaleY(43);
  Label2.Font.Size := 13;
  Label2.Font.Color := $00CCE289;
  Label2.Caption := 'digART Mod {#MyAppVersion}';

  Label3 := TNewStaticText.Create(Page);
  Label3.Parent := Page.Surface;
  Label3.Left := X;
  Label3.Top := ScaleY(68);
  if FreshSetup() then
    Label3.Caption := 'New installation · {#MyAppVersion}'
  else if ExistingVersion = '{#MyAppVersion}' then
    Label3.Caption := 'Repair · {#MyAppVersion}'
  else
    Label3.Caption := 'Update · ' + ExistingVersion + ' to {#MyAppVersion}';

  Y := ScaleY(100);

  AddFeature(Page, X, Y, 'Graphite tray and appearance presets');
  AddFeature(Page, X, Y + ScaleY(25), 'Selective folder synchronization');
  AddFeature(Page, X, Y + ScaleY(50), 'Windows Explorer integration');
  AddFeature(Page, X, Y + ScaleY(75), 'Live storage and transfer status');
  AddFeature(Page, X, Y + ScaleY(100), 'Sync issues and recovery copies');

  Label4 := TNewStaticText.Create(Page);
  Label4.Parent := Page.Surface;
  Label4.Left := X;
  Label4.Top := Y + ScaleY(137);
  Label4.AutoSize := False;
  Label4.Width := Page.SurfaceWidth - X - ScaleX(4);
  Label4.Height := ScaleY(58);
  Label4.WordWrap := True;
  if FreshSetup() then
    Label4.Caption := 'Sign in, choose your folder and review the libraries to sync.'
  else
    Label4.Caption := 'Your profile and library locations stay in place. Finish syncing and quit Seafile before installing.';
end;

#ifndef PayloadDir
  #define PayloadDir "..\..\release\Seafile-digART-x64"
#endif
#ifndef OutputPath
  #define OutputPath "..\..\release\installer"
#endif

#define MyAppName "Seafile (digART Edition)"
#define MyAppVersion "9.0.22"
#define MyAppExeName "seafile-applet.exe"

[Setup]
AppId=Seafile-digART-Edition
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
WizardStyle=modern
WizardSizePercent=125,115
DisableWelcomePage=yes
Compression=lzma2/max
SolidCompression=yes
OutputBaseFilename=Seafile-digART-9.0.22-x64-Setup
OutputDir={#OutputPath}
SetupIconFile={#PayloadDir}\sea.ico
LicenseFile={#PayloadDir}\LICENSE.txt
UninstallDisplayIcon={app}\sea.ico
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked
Name: "overlaypriority"; Description: "Prioritize Seafile sync icons (may displace other cloud sync icons)"

[Files]
Source: "..\sea-install.png"; Flags: dontcopy
Source: "{#PayloadDir}\*"; DestDir: "{app}"; Excludes: "ShellExtension\*,Redist\*"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#PayloadDir}\ShellExtension\seafile_ext64.dll"; DestDir: "{commonappdata}\SeafileExt"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#PayloadDir}\Redist\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall

[Icons]
Name: "{autoprograms}\Seafile"; Filename: "{app}\seafile-applet.exe"
Name: "{autodesktop}\Seafile"; Filename: "{app}\seafile-applet.exe"; Tasks: desktopicon

[UninstallRun]
Filename: "{app}\seafile-applet.exe"; Parameters: "--unregister-explorer-navigation"; Flags: runhidden waituntilterminated; RunOnceId: "RemoveExplorerNavigation"
Filename: "{sys}\reg.exe"; Parameters: "delete ""HKCU\Software\Microsoft\Windows\CurrentVersion\Run"" /v Seafile /f"; Flags: runhidden waituntilterminated; RunOnceId: "RemoveSeafileStartup"

[Run]
Filename: "{app}\seafile-applet.exe"; Parameters: "--enable-explorer-navigation"; Flags: runhidden waituntilterminated runasoriginaluser
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; StatusMsg: "Installing Microsoft Visual C++ runtime..."; Flags: waituntilterminated
Filename: "{sys}\reg.exe"; Parameters: "add ""HKCU\Software\Microsoft\Windows\CurrentVersion\Run"" /v Seafile /t REG_SZ /d ""\""{app}\seafile-applet.exe\"""" /f"; Flags: runhidden waituntilterminated runasoriginaluser
Filename: "{app}\seafile-applet.exe"; Description: "Launch Seafile"; Flags: nowait postinstall skipifsilent runasoriginaluser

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
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .01SeafileExtIconSynced"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE609}"; Flags: uninsdeletekey; Tasks: overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.01SeafileExtIconSynced"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE609}"; Flags: uninsdeletekey; Tasks: not overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .02SeafileExtIconSyncing"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE607}"; Flags: uninsdeletekey; Tasks: overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.02SeafileExtIconSyncing"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE607}"; Flags: uninsdeletekey; Tasks: not overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .03SeafileExtIconPartialSynced"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60A}"; Flags: uninsdeletekey; Tasks: overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.03SeafileExtIconPartialSynced"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60A}"; Flags: uninsdeletekey; Tasks: not overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .04SeafileExtIconLockedByOthers"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60D}"; Flags: uninsdeletekey; Tasks: overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.04SeafileExtIconLockedByOthers"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60D}"; Flags: uninsdeletekey; Tasks: not overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .05SeafileExtIconLockedByMe"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60E}"; Flags: uninsdeletekey; Tasks: overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.05SeafileExtIconLockedByMe"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60E}"; Flags: uninsdeletekey; Tasks: not overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .06SeafileExtIconReadOnly"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60C}"; Flags: uninsdeletekey; Tasks: overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.06SeafileExtIconReadOnly"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60C}"; Flags: uninsdeletekey; Tasks: not overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .07SeafileExtIconCloud"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60B}"; Flags: uninsdeletekey; Tasks: overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.07SeafileExtIconCloud"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE60B}"; Flags: uninsdeletekey; Tasks: not overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\                .08SeafileExtIconError"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE608}"; Flags: uninsdeletekey; Tasks: overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\ShellIconOverlayIdentifiers\.08SeafileExtIconError"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE608}"; Flags: uninsdeletekey; Tasks: not overlaypriority
Root: HKLM; Subkey: "SOFTWARE\Classes\*\shellex\ContextMenuHandlers\SeafileExt"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\Directory\shellex\ContextMenuHandlers\SeafileExt"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\Folder\shellex\ContextMenuHandlers\SeafileExt"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\Directory\Background\shellex\ContextMenuHandlers\SeafileExt"; ValueType: string; ValueData: "{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; Flags: uninsdeletekey
Root: HKLM; Subkey: "SOFTWARE\Classes\CLSID\{{AD201805-4E05-4F2F-B0DE-D0381E6AE606}"; ValueType: string; ValueName: "ContextMenuOptIn"; ValueData: ""

[Code]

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

function RequestSeafileShutdown(): Boolean;
var
  ResultCode, Attempt: Integer;
begin
  Result := False;

  if not SeafileProcessesRunning() then
  begin
    Result := True;
    Exit;
  end;

  Log('Requesting normal Seafile shutdown.');

  if Exec(
    ExpandConstant('{app}\seafile-applet.exe'),
    '--stop',
    ExpandConstant('{app}'),
    SW_HIDE,
    ewNoWait,
    ResultCode) then
  begin
    for Attempt := 1 to 30 do
    begin
      Sleep(500);

      if not SeafileProcessesRunning() then
      begin
        Log('Automatic Seafile shutdown completed.');
        Result := True;
        Exit;
      end;
    end;
  end;

  Log('Automatic shutdown unsuccessful; manual closure required.');
end;

function InitializeUninstall(): Boolean;
begin
  Result := False;

  RequestSeafileShutdown();

  while SeafileProcessesRunning() do
  begin
    if MsgBox(
      'Seafile is still running, or its process state could not be verified.' +
      Chr(13) + Chr(10) + Chr(13) + Chr(10) +
      'Exit Seafile from the system tray and click Retry.',
      mbError, MB_RETRYCANCEL) <> IDRETRY then
      Exit;
  end;

  Result := True;
end;

function InitializeSetup(): Boolean;
begin
  Result := True;

  if FileExists(ExpandConstant('{commonappdata}\SeafileExt\seafile_ext64.dll')) or
     FileExists(ExpandConstant('{autopf}\Seafile\bin\seafile-applet.exe')) or
     RegKeyExists(HKLM64, 'SOFTWARE\Classes\CLSID\{AD201805-4E05-4F2F-B0DE-D0381E6AE609}') then
  begin
    MsgBox(
      'An existing Seafile installation or shell extension was detected.' + #13#10 +
      'This test installer requires a clean installation environment.',
      mbError, MB_OK);
    Result := False;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';

  if FileExists(ExpandConstant('{app}\seafile-applet.exe')) then
    Result := 'The selected installation directory already contains Seafile.';
end;

procedure AddFeature(Page: TWizardPage; X, Y: Integer; Caption: String);
var
  IconLabel, TextLabel: TNewStaticText;
begin
  IconLabel := TNewStaticText.Create(Page);
  IconLabel.Parent := Page.Surface;
  IconLabel.Left := X;
  IconLabel.Top := Y;
  IconLabel.Font.Color := $004090E8;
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

  ExtractTemporaryFile('sea-install.png');

  H := Page.SurfaceHeight - ScaleY(8);
  W := H * 731 div 844;

  Artwork := TBitmapImage.Create(Page);
  Artwork.Parent := Page.Surface;
  Artwork.Left := 0;
  Artwork.Top := ScaleY(4);
  Artwork.Width := W;
  Artwork.Height := H;
  Artwork.Stretch := True;
  Artwork.PngImage.LoadFromFile(
    ExpandConstant('{tmp}\sea-install.png')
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
  Label2.Font.Color := $002678CC;
  Label2.Caption := 'digART Edition';

  Label3 := TNewStaticText.Create(Page);
  Label3.Parent := Page.Surface;
  Label3.Left := X;
  Label3.Top := ScaleY(68);
  Label3.Caption := 'Version 9.0.22';

  Y := ScaleY(100);

  AddFeature(Page, X, Y, 'Modern glass dashboard');
  AddFeature(Page, X, Y + ScaleY(25), 'Selective folder synchronization');
  AddFeature(Page, X, Y + ScaleY(50), 'Windows Explorer integration');
  AddFeature(Page, X, Y + ScaleY(75), 'Live storage and transfer status');
  AddFeature(Page, X, Y + ScaleY(100), 'Improved recent file activity');

  Label4 := TNewStaticText.Create(Page);
  Label4.Parent := Page.Surface;
  Label4.Left := X;
  Label4.Top := Y + ScaleY(137);
  Label4.AutoSize := False;
  Label4.Width := Page.SurfaceWidth - X - ScaleX(4);
  Label4.Height := ScaleY(58);
  Label4.WordWrap := True;
  Label4.Caption :=
    'An unofficial customized edition of the open-source Seafile desktop client.';
end;

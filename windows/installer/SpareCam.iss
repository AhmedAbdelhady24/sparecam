; SpareCam Windows installer — Program Files + COM registration for the virtual camera.
#define MyAppName "SpareCam"
#define MyAppVersion "0.1.6"
#define MyAppPublisher "Ahmed Abdelhady"
#define MyAppURL "https://github.com/AhmedAbdelhady24/sparecam"
#define MyAppExeName "SpareCam.exe"
; Versioned icon filename: Windows caches shortcut icons by path. Bump this when the
; artwork changes so Start Menu / Desktop shortcuts pick up a fresh cache entry.
#define MyAppIconFile "SpareCam-icon-v2.ico"

#ifndef SourceDir
  #define SourceDir "..\out-install"
#endif

[Setup]
AppId={{A7C3E9F1-2B4D-4E6A-9C8F-1D2E3F4A5B6C}}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
LicenseFile=..\..\LICENSE
OutputDir=..\..\
OutputBaseFilename=SpareCam-windows-{#MyAppVersion}-setup
SetupIconFile=..\src\SpareCam.App\SpareCam.ico
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallDisplayIcon={app}\{#MyAppIconFile}
VersionInfoVersion={#MyAppVersion}
VersionInfoProductName={#MyAppName}
; Ask the shell to refresh associations / icons after install.
ChangesAssociations=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Additional icons:"; Flags: unchecked

[Dirs]
; Shared NV12 bus between the desktop app and Frame Server (Local Service / session 0).
Name: "{commonappdata}\{#MyAppName}"; Permissions: users-modify system-full

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
; Explicit shortcut icon (versioned name). Also copied by build.ps1 into SourceDir.
Source: "..\src\SpareCam.App\SpareCam.ico"; DestDir: "{app}"; DestName: "{#MyAppIconFile}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppIconFile}"
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppIconFile}"; Tasks: desktopicon

[Run]
; Drop stale COM registrations from older portable/dev builds (HKCU + HKLM) before regsvr32.
Filename: "{sys}\reg.exe"; Parameters: "delete ""HKCU\Software\Classes\CLSID\{{6F1C8A24-9B37-4E5D-A1C0-7D2E4B8F91A6}}"" /f"; StatusMsg: "Clearing per-user SpareCam COM registration..."; Flags: runhidden waituntilterminated
Filename: "{sys}\reg.exe"; Parameters: "delete ""HKLM\Software\Classes\CLSID\{{6F1C8A24-9B37-4E5D-A1C0-7D2E4B8F91A6}}"" /f"; StatusMsg: "Clearing machine SpareCam COM registration..."; Flags: runhidden waituntilterminated
; Stale frame.dat with a protected ACL (no Local Service) kept Teams black across upgrades.
Filename: "{sys}\cmd.exe"; Parameters: "/c if exist ""{commonappdata}\{#MyAppName}\frame.dat"" del /f /q ""{commonappdata}\{#MyAppName}\frame.dat"""; StatusMsg: "Resetting shared frame file..."; Flags: runhidden waituntilterminated
; Local Service (S-1-5-19) must read/write frame.dat — users-modify alone left Teams black.
Filename: "{sys}\icacls.exe"; Parameters: """{commonappdata}\{#MyAppName}"" /grant *S-1-5-19:(OI)(CI)M /grant *S-1-5-18:(OI)(CI)F /grant *S-1-5-32-545:(OI)(CI)M /T"; StatusMsg: "Allowing Frame Server to read camera frames..."; Flags: runhidden waituntilterminated
; DllRegisterServer writes the media-source CLSID (HKLM when elevated).
Filename: "{sys}\regsvr32.exe"; Parameters: "/s ""{app}\SpareCam.Source.dll"""; StatusMsg: "Registering the SpareCam virtual camera..."; Flags: runhidden waituntilterminated
; Flush the Windows icon cache so upgraded Desktop / Start shortcuts show the new artwork.
Filename: "{sys}\ie4uinit.exe"; Parameters: "-show"; StatusMsg: "Refreshing desktop icons..."; Flags: runhidden waituntilterminated skipifdoesntexist
Filename: "{app}\{#MyAppExeName}"; Description: "Launch SpareCam"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{sys}\regsvr32.exe"; Parameters: "/u /s ""{app}\SpareCam.Source.dll"""; RunOnceId: "UnregisterSpareCam"; Flags: runhidden waituntilterminated

[Code]
const
  SHCNE_ASSOCCHANGED = $08000000;
  SHCNF_IDLIST = $0000;

procedure SHChangeNotify(wEventId: Longint; uFlags: UINT; dwItem1, dwItem2: Longint);
  external 'SHChangeNotify@shell32.dll stdcall';

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, 0, 0);
end;

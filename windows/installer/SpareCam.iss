; SpareCam Windows installer — Program Files + COM registration for the virtual camera.
#define MyAppName "SpareCam"
#define MyAppVersion "0.1.1"
#define MyAppPublisher "Ahmed Abdelhady"
#define MyAppURL "https://github.com/AhmedAbdelhady24/sparecam"
#define MyAppExeName "SpareCam.exe"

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
UninstallDisplayIcon={app}\{#MyAppExeName}
VersionInfoVersion={#MyAppVersion}
VersionInfoProductName={#MyAppName}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Additional icons:"; Flags: unchecked

[Dirs]
; Shared NV12 bus between the desktop app and Frame Server (session 0).
Name: "{commonappdata}\{#MyAppName}"; Permissions: users-modify

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
; DllRegisterServer writes the media-source CLSID (HKLM when elevated).
Filename: "{sys}\regsvr32.exe"; Parameters: "/s ""{app}\SpareCam.Source.dll"""; StatusMsg: "Registering the SpareCam virtual camera..."; Flags: runhidden waituntilterminated
Filename: "{app}\{#MyAppExeName}"; Description: "Launch SpareCam"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "{sys}\regsvr32.exe"; Parameters: "/u /s ""{app}\SpareCam.Source.dll"""; RunOnceId: "UnregisterSpareCam"; Flags: runhidden waituntilterminated

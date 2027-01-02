#define AppVersion "0.19pre"

[Setup]
AppId={{7C1E4B52-9A3D-4F6B-8E21-5D0A6C9F3B17}
AppName=Vareon Client
AppVersion={#AppVersion}
AppPublisherURL=https://github.com/wintorss/vareonclient
DefaultDirName={localappdata}\Programs\Vareon Client
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
OutputDir=..\dist
OutputBaseFilename=vareonclient-{#AppVersion}
SetupIconFile=..\assets\brand\vareon.ico
UninstallDisplayIcon={app}\Vareon.App.exe
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Files]
Source: "..\dist\app\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\LICENSE"; DestDir: "{app}"
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"

[Icons]
Name: "{autoprograms}\Vareon Client"; Filename: "{app}\Vareon.App.exe"
Name: "{autodesktop}\Vareon Client"; Filename: "{app}\Vareon.App.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Vareon.App.exe"; Description: "Open Vareon Client"; Flags: nowait postinstall skipifsilent

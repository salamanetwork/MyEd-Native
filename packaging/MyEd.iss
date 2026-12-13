#include "..\stage\MyEdVersion.iss"
[Setup]
AppId=MyEdNative
AppName=MyEd Native
AppVersion={#MyEdVersion}
DefaultDirName={localappdata}\Programs\MyEd Native
DefaultGroupName=MyEd Native
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=MyEd-Native-{#MyEdVersion}-Windows-x64-Setup
Compression=lzma2
SolidCompression=yes
SetupIconFile=myed.ico
UninstallDisplayIcon={app}\bin\MyEd.exe

[Files]
Source: "..\stage\*"; DestDir: "{app}"; Excludes: "MyEdVersion.iss"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{autoprograms}\MyEd Native (Diagnostic Mode)"; Filename: "{app}\bin\MyEd.exe"; Parameters: "--safe-mode"; IconFilename: "{app}\bin\MyEd.exe"; IconIndex: 0
Name: "{autoprograms}\MyEd Native"; Filename: "{app}\bin\MyEd.exe"; IconFilename: "{app}\bin\MyEd.exe"; IconIndex: 0

[Run]
Filename: "{app}\bin\MyEd.exe"; Description: "Launch MyEd Native"; Flags: nowait postinstall skipifsilent

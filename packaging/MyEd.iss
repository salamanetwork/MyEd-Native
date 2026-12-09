[Setup]
AppId=MyEdNative
AppName=MyEd Native
AppVersion=0.1.0
DefaultDirName={localappdata}\Programs\MyEd Native
DefaultGroupName=MyEd Native
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=MyEd-Native-Windows-x64-Setup
Compression=lzma2
SolidCompression=yes
UninstallDisplayIcon={app}\bin\MyEd.exe

[Files]
Source: "..\stage\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{autoprograms}\MyEd Native"; Filename: "{app}\bin\MyEd.exe"

[Run]
Filename: "{app}\bin\MyEd.exe"; Description: "Launch MyEd Native"; Flags: nowait postinstall skipifsilent

; Inno Setup script for the 0.05 Studio Mix Live Windows installer. Run by the Windows workflow.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{6E0B5C14-92D7-4B0E-A8A3-005A192C0505}
AppName=0.05 Studio Mix Live
AppVersion={#AppVersion}
AppPublisher=0.05
DefaultDirName={autopf}\0.05 Studio Mix Live
DisableProgramGroupPage=yes
DefaultGroupName=0.05 Studio Mix Live
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=0.05-Studio-Mix-Live-Setup-{#AppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\0.05 Studio Mix Live.exe
SetupIconFile=icon.ico
CloseApplications=yes
; the mix, scenes and plugin list live in %LOCALAPPDATA%\0.05 STUDIO MIX. Upgrading or uninstalling leaves them alone.

[Tasks]
Name: "desktopicon"; Description: "Desktop shortcut"

[Files]
Source: "{#Exe}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\0.05 Studio Mix Live"; Filename: "{app}\0.05 Studio Mix Live.exe"
Name: "{group}\0.05 Studio Mix Live (pretend band)"; Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--pretend"
Name: "{group}\Uninstall 0.05 Studio Mix Live"; Filename: "{uninstallexe}"
Name: "{autodesktop}\0.05 Studio Mix Live"; Filename: "{app}\0.05 Studio Mix Live.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\0.05 Studio Mix Live.exe"; Description: "Open 0.05 Studio Mix Live now"; Flags: postinstall nowait skipifsilent

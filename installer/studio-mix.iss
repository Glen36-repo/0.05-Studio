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
Name: "firewall"; Description: "Let the band's phones through Windows Firewall (this program only, local network only)"

[Files]
Source: "{#Exe}"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\0.05 Studio Mix Live"; Filename: "{app}\0.05 Studio Mix Live.exe"
Name: "{group}\0.05 Studio Mix Live (pretend band)"; Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--pretend"
Name: "{group}\Uninstall 0.05 Studio Mix Live"; Filename: "{uninstallexe}"
Name: "{autodesktop}\0.05 Studio Mix Live"; Filename: "{app}\0.05 Studio Mix Live.exe"; Tasks: desktopicon

[Run]
; remove first, so reinstalling doesn't leave two
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""0.05 Studio Mix Live"""; Flags: runhidden; Tasks: firewall
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""0.05 Studio Mix Live"" dir=in action=allow protocol=TCP localport=8776-8785 remoteip=localsubnet program=""{app}\0.05 Studio Mix Live.exe"" enable=yes profile=any"; Flags: runhidden; StatusMsg: "Letting the band's phones through the firewall..."; Tasks: firewall
Filename: "{app}\0.05 Studio Mix Live.exe"; Description: "Open 0.05 Studio Mix Live now"; Flags: postinstall nowait skipifsilent

[UninstallRun]
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""0.05 Studio Mix Live"""; Flags: runhidden; RunOnceId: "firewall"

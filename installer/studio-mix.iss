; Inno Setup script for both Windows installers: 0.05 Studio Mix Live, and with /DHost the 0.05 Plugin Host. Run by the Windows workflow.
; They install beside each other, so they share no folder, icon, setting or mutex.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

#ifdef Host
  #define Name "0.05 Plugin Host"
  #define SetupName "0.05-Plugin-Host-Setup"
  #define Id "2B8F7D30-51C6-4E1B-9C47-005A24050505"
  #define Icon "host.ico"
  #define HandOver "0.05PluginHost"
  #define Pretend "pretend desk"
#else
  #define Name "0.05 Studio Mix Live"
  #define SetupName "0.05-Studio-Mix-Live-Setup"
  #define Id "6E0B5C14-92D7-4B0E-A8A3-005A192C0505"
  #define Icon "icon.ico"
  #define HandOver "0.05StudioMix"
  #define Pretend "pretend band"
#endif

[Setup]
AppId={{{#Id}}
AppName={#Name}
AppVersion={#AppVersion}
AppPublisher=0.05
DefaultDirName={autopf}\{#Name}
DisableProgramGroupPage=yes
DefaultGroupName={#Name}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename={#SetupName}-{#AppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\{#Name}.exe
SetupIconFile={#Icon}
CloseApplications=yes
; the mix, scenes and plugin list live in %LOCALAPPDATA%\0.05 STUDIO MIX, or 0.05 PLUGIN HOST. Upgrading or uninstalling leaves them alone.

[Tasks]
Name: "desktopicon"; Description: "Desktop shortcut"
#ifndef Host
Name: "claude"; Description: "Let Claude on this PC see and change the mix (Setup has a look only switch)"
Name: "firewall"; Description: "Let the band's phones through Windows Firewall (this program only, local network only)"
#else
Name: "firewall"; Description: "Let the band's tablet through Windows Firewall (this program only, local network only)"
#endif

[Files]
Source: "{#Exe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\THIRD-PARTY.txt"; DestDir: "{app}"; Flags: ignoreversion
; Microsoft's own small installer for WebView2, which draws the mixer in the window. Only used if this PC doesn't have it.
Source: "{#WebView}"; DestDir: "{tmp}"; DestName: "webview2.exe"; Flags: deleteafterinstall; Check: NeedsWebView

#ifndef Host
[InstallDelete]
; a test build, 0.11.0, had the Plugin Host in here
Type: files; Name: "{group}\0.05 Plugin Host.lnk"
Type: files; Name: "{group}\0.05 Plugin Host (pretend desk).lnk"
#endif

[Icons]
Name: "{group}\{#Name}"; Filename: "{app}\{#Name}.exe"
Name: "{group}\{#Name} ({#Pretend})"; Filename: "{app}\{#Name}.exe"; Parameters: "--pretend"
Name: "{group}\Uninstall {#Name}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#Name}"; Filename: "{app}\{#Name}.exe"; Tasks: desktopicon

[Run]
Filename: "{tmp}\webview2.exe"; Parameters: "/silent /install"; StatusMsg: "Getting WebView2 from Microsoft (needs the internet)..."; Check: NeedsWebView
#ifndef Host
; remove first, so reinstalling doesn't leave two
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""{#Name}"""; Flags: runhidden; Tasks: firewall
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""{#Name}"" dir=in action=allow protocol=TCP localport=8776-8785 remoteip=localsubnet program=""{app}\{#Name}.exe"" enable=yes profile=any"; Flags: runhidden; StatusMsg: "Letting the band's phones through the firewall..."; Tasks: firewall
Filename: "{app}\{#Name}.exe"; Parameters: "--claude-setup"; Flags: runhidden runasoriginaluser; StatusMsg: "Adding it to Claude..."; Tasks: claude
#else
; nothing listens there until the tablet is turned on in Setup
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""{#Name}"""; Flags: runhidden; Tasks: firewall
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""{#Name}"" dir=in action=allow protocol=TCP localport=8830 remoteip=localsubnet program=""{app}\{#Name}.exe"" enable=yes profile=any"; Flags: runhidden; StatusMsg: "Letting the band's tablet through the firewall..."; Tasks: firewall
#endif
Filename: "{app}\{#Name}.exe"; Description: "Open {#Name} now"; Flags: postinstall nowait skipifsilent
; after an update from inside the program
Filename: "{app}\{#Name}.exe"; Flags: nowait runasoriginaluser; Check: Updating

[UninstallRun]
Filename: "{app}\{#Name}.exe"; Parameters: "--start-with-windows off"; Flags: runhidden; RunOnceId: "startup"
#ifndef Host
Filename: "{app}\{#Name}.exe"; Parameters: "--claude-remove"; Flags: runhidden; RunOnceId: "claude"
#endif
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""{#Name}"""; Flags: runhidden; RunOnceId: "firewall"

[Code]
{ started by the program itself, see src/Update.h }
function Updating(): Boolean;
begin
  Result := ExpandConstant('{param:update|0}') = '1';
end;

function InitializeSetup(): Boolean;
begin
  { runs once Windows has had its Yes: tells the program it can close }
  if Updating() then
    CreateMutex('{#HandOver}Update');
  Result := True;
end;

#ifndef Host
{ Claude Desktop keeps copies of the program running with --mcp. They have no window, so Windows can't ask them to close,
  and Setup freezes trying. They hold nothing worth saving, so they're ended. The mixer itself is never ended here. }
procedure EndClaudesCopies();
var
  Found, One: Variant;
  I: Integer;
  Line, Path: String;
begin
  try
    Found := CreateOleObject('WbemScripting.SWbemLocator');      { one step a line: Inno Setup can't join them }
    Found := Found.ConnectServer('.', 'root\cimv2');
    Found := Found.ExecQuery('SELECT * FROM Win32_Process WHERE Name = "{#Name}.exe"');
    for I := 0 to Found.Count - 1 do begin
      One := Found.ItemIndex(I);
      if VarIsNull(One.CommandLine) or VarIsNull(One.ExecutablePath) then
        continue;
      Line := One.CommandLine;
      Path := One.ExecutablePath;
      if (Pos('--mcp', Line) > 0) and (CompareText(Path, ExpandConstant('{app}\{#Name}.exe')) = 0) then begin
        Log('Ending a copy that Claude Desktop had running');
        One.Terminate();
      end;
    end;
  except
    Log('Could not look for copies that Claude Desktop has running: ' + GetExceptionMessage);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
    EndClaudesCopies();
end;
#endif

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  I: Integer;
begin
  Result := '';
#ifndef Host
  EndClaudesCopies();
#endif
  if not Updating() then
    exit;
  for I := 1 to 60 do begin
    if not CheckForMutexes('{#HandOver}Closing') then
      exit;
    Sleep(500);
  end;
  Result := '{#Name} is still open. Close it and try again.';
end;

function Has(Root: Integer; Key: String): Boolean;
var V: String;
begin
  Result := RegQueryStringValue(Root, Key + '\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}', 'pv', V) and (V <> '') and (V <> '0.0.0.0');
end;

function NeedsWebView: Boolean;
begin
  Result := not (Has(HKLM, 'SOFTWARE\WOW6432Node') or Has(HKLM, 'SOFTWARE') or Has(HKCU, 'Software'));
  if Result then Log('WebView2 is missing') else Log('WebView2 is here');
end;

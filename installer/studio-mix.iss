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
; the mix, scenes and plugin list live in %LOCALAPPDATA%\0.05 STUDIO MIX (and 0.05 PLUGIN HOST). Upgrading or uninstalling leaves them alone.

[Tasks]
Name: "desktopicon"; Description: "Desktop shortcut"
Name: "hosticon"; Description: "Desktop shortcut for the Plugin Host (plugins on the desk's vocals, for gigs)"
Name: "claude"; Description: "Let Claude on this PC see and change the mix (Setup has a look only switch)"
Name: "firewall"; Description: "Let the band's phones through Windows Firewall (this program only, local network only)"

[Files]
Source: "{#Exe}"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\THIRD-PARTY.txt"; DestDir: "{app}"; Flags: ignoreversion
; Microsoft's own small installer for WebView2, which draws the mixer in the window. Only used if this PC doesn't have it.
Source: "{#WebView}"; DestDir: "{tmp}"; DestName: "webview2.exe"; Flags: deleteafterinstall; Check: NeedsWebView

[Icons]
Name: "{group}\0.05 Studio Mix Live"; Filename: "{app}\0.05 Studio Mix Live.exe"
Name: "{group}\0.05 Studio Mix Live (pretend band)"; Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--pretend"
Name: "{group}\0.05 Plugin Host"; Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--host"
Name: "{group}\0.05 Plugin Host (pretend desk)"; Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--host --pretend"
Name: "{group}\Uninstall 0.05 Studio Mix Live"; Filename: "{uninstallexe}"
Name: "{autodesktop}\0.05 Studio Mix Live"; Filename: "{app}\0.05 Studio Mix Live.exe"; Tasks: desktopicon
Name: "{autodesktop}\0.05 Plugin Host"; Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--host"; Tasks: hosticon

[Run]
Filename: "{tmp}\webview2.exe"; Parameters: "/silent /install"; StatusMsg: "Getting WebView2 from Microsoft (needs the internet)..."; Check: NeedsWebView
; remove first, so reinstalling doesn't leave two
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""0.05 Studio Mix Live"""; Flags: runhidden; Tasks: firewall
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall add rule name=""0.05 Studio Mix Live"" dir=in action=allow protocol=TCP localport=8776-8785 remoteip=localsubnet program=""{app}\0.05 Studio Mix Live.exe"" enable=yes profile=any"; Flags: runhidden; StatusMsg: "Letting the band's phones through the firewall..."; Tasks: firewall
Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--claude-setup"; Flags: runhidden runasoriginaluser; StatusMsg: "Adding it to Claude..."; Tasks: claude
Filename: "{app}\0.05 Studio Mix Live.exe"; Description: "Open 0.05 Studio Mix Live now"; Flags: postinstall nowait skipifsilent
; after an update from inside the program
Filename: "{app}\0.05 Studio Mix Live.exe"; Flags: nowait runasoriginaluser; Check: UpdatingMixer
Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--host"; Flags: nowait runasoriginaluser; Check: UpdatingHost

[UninstallRun]
Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--claude-remove"; Flags: runhidden; RunOnceId: "claude"
Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--start-with-windows off"; Flags: runhidden; RunOnceId: "startup"
Filename: "{app}\0.05 Studio Mix Live.exe"; Parameters: "--host --start-with-windows off"; Flags: runhidden; RunOnceId: "hoststartup"
Filename: "{sys}\netsh.exe"; Parameters: "advfirewall firewall delete rule name=""0.05 Studio Mix Live"""; Flags: runhidden; RunOnceId: "firewall"

[Code]
{ started by the program itself, see src/Update.h }
function Updating(): Boolean;
begin
  Result := ExpandConstant('{param:update|0}') = '1';
end;

{ which of the two asked for it, so the same one opens again }
function UpdatingHost(): Boolean;
begin
  Result := Updating() and (ExpandConstant('{param:host|0}') = '1');
end;

function UpdatingMixer(): Boolean;
begin
  Result := Updating() and not UpdatingHost();
end;

function InitializeSetup(): Boolean;
begin
  { runs once Windows has had its Yes: tells the program it can close }
  if Updating() then
    CreateMutex('0.05StudioMixUpdate');
  Result := True;
end;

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
    Found := Found.ExecQuery('SELECT * FROM Win32_Process WHERE Name = "0.05 Studio Mix Live.exe"');
    for I := 0 to Found.Count - 1 do begin
      One := Found.ItemIndex(I);
      if VarIsNull(One.CommandLine) or VarIsNull(One.ExecutablePath) then
        continue;
      Line := One.CommandLine;
      Path := One.ExecutablePath;
      if (Pos('--mcp', Line) > 0) and (CompareText(Path, ExpandConstant('{app}\0.05 Studio Mix Live.exe')) = 0) then begin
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

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  I: Integer;
begin
  Result := '';
  EndClaudesCopies();
  if not Updating() then
    exit;
  for I := 1 to 60 do begin
    if not CheckForMutexes('0.05StudioMixClosing') then
      exit;
    Sleep(500);
  end;
  Result := '0.05 Studio Mix Live is still open. Close it and try again.';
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

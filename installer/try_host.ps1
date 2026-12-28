# Install both finished setup files for real, beside each other, open both at once, and take the Plugin Host out again. For the build machine only.
param([Parameter(Mandatory)] [string] $Setup, [Parameter(Mandatory)] [string] $Mixer)
$ErrorActionPreference = "Stop"
$run = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$mix = Join-Path $env:ProgramFiles "0.05 Studio Mix Live\0.05 Studio Mix Live.exe"
$rack = Join-Path $env:ProgramFiles "0.05 Plugin Host\0.05 Plugin Host.exe"
$claude = Join-Path $env:APPDATA "Claude\claude_desktop_config.json"
New-Item -ItemType Directory -Force (Split-Path $claude) | Out-Null
'{"mcpServers": {}}' | Set-Content $claude

function Install($file) {
  $p = Start-Process $file -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART" -Wait -PassThru
  if ($p.ExitCode -ne 0) { throw "installing $file failed ($($p.ExitCode))" }
}
function Uninstall($exe) {
  Start-Process (Join-Path (Split-Path $exe) "unins000.exe") -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART" -Wait
  foreach ($i in 1..60) { if (-not (Test-Path $exe)) { return }; Start-Sleep 1 }
  throw "uninstall left $exe behind"
}
function Open($exe, $port, $title) {
  $p = Start-Process $exe -PassThru -ArgumentList "--pretend", "--port", $port, "--data", "`"$(Join-Path $env:TEMP "both-$port")`""
  foreach ($i in 1..60) {
    Start-Sleep 1
    try { $s = Invoke-RestMethod "http://127.0.0.1:$port/api/state" } catch { continue }
    if ($s.inWindow -ge 1) { break }
  }
  if (-not $s -or $s.inWindow -lt 1) { throw "$title didn't open" }
  $p.Refresh()
  if ($p.MainWindowTitle -ne $title) { throw "its window is called $($p.MainWindowTitle), not $title" }
  @{ p = $p; s = $s }
}

Install $Mixer
$before = (Get-FileHash $mix).Hash, (Get-Content $claude -Raw)
Install $Setup
if (-not (Test-Path $rack)) { throw "the Plugin Host is missing" }
if ((Get-FileHash $mix).Hash -ne $before[0] -or (Get-Content $claude -Raw) -ne $before[1]) { throw "the Plugin Host's installer touched Studio Mix Live" }
$link = Join-Path ([Environment]::GetFolderPath("CommonPrograms")) "0.05 Plugin Host\0.05 Plugin Host.lnk"
if ((New-Object -ComObject WScript.Shell).CreateShortcut($link).TargetPath -ne $rack) { throw "the Plugin Host's icon opens the wrong one" }

$a = Open $mix 8795 "0.05 Studio Mix Live"
$b = Open $rack 8815 "0.05 Plugin Host"
if ($a.s.host -or -not $b.s.host) { throw "one of them is the wrong program" }
if ($a.p.HasExited) { throw "opening the Plugin Host closed the mixer" }
Start-Sleep 3
foreach ($x in $b, $a) {
  if (-not $x.p.CloseMainWindow()) { throw "no window to close" }
  if (-not $x.p.WaitForExit(15000)) { throw "it didn't close" }
}
Write-Host "Both open at once: Studio Mix Live $($a.s.version), Plugin Host $($b.s.version)"

if (-not (Get-NetFirewallRule -DisplayName "0.05 Plugin Host" -ErrorAction SilentlyContinue)) { throw "no firewall rule for the tablet" }
foreach ($exe in $mix, $rack) { if ((Start-Process $exe -ArgumentList "--start-with-windows", "on" -Wait -PassThru).ExitCode -ne 0) { throw "opening with Windows didn't turn on" } }
if ((Get-ItemProperty $run)."0.05 Plugin Host" -ne ('"' + $rack + '"')) { throw "opening the Plugin Host with Windows is wrong" }
Uninstall $rack
if (Get-NetFirewallRule -DisplayName "0.05 Plugin Host" -ErrorAction SilentlyContinue) { throw "uninstall left the tablet's firewall rule" }
if ((Get-ItemProperty $run)."0.05 Plugin Host") { throw "uninstall left the Plugin Host opening with Windows" }
if ((Get-ItemProperty $run)."0.05 Studio Mix Live" -ne ('"' + $mix + '"') -or (Get-FileHash $mix).Hash -ne $before[0]) { throw "taking the Plugin Host out touched Studio Mix Live" }
if (-not (Get-NetFirewallRule -DisplayName "0.05 Studio Mix Live" -ErrorAction SilentlyContinue)) { throw "taking the Plugin Host out took the phones' firewall rule" }
Uninstall $mix
Write-Host "The Plugin Host came out and left Studio Mix Live alone"

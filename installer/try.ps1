# Install the finished setup file for real, open the window, check the screen loads inside it, uninstall. For the build machine only.
param([Parameter(Mandatory)] [string] $Setup)
$ErrorActionPreference = "Stop"
$app = Join-Path $env:ProgramFiles "0.05 Studio Mix Live"
$exe = Join-Path $app "0.05 Studio Mix Live.exe"
# where the Claude app has kept its settings: the old place, and a newer one
$claudes = (Join-Path $env:APPDATA "Claude\claude_desktop_config.json"), (Join-Path $env:LOCALAPPDATA "Claude-Data\claude_test\claude_desktop_config.json")
foreach ($f in $claudes) {
  New-Item -ItemType Directory -Force (Split-Path $f) | Out-Null
  '{"mcpServers": {"dmx-suite": {"command": "keep me"}}, "other": 1}' | Set-Content $f
}

$p = Start-Process $Setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=$env:TEMP\studio-setup.log" -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "install failed ($($p.ExitCode))" }
if (-not (Test-Path $exe)) { throw "the program is missing" }
if (-not (Get-NetFirewallRule -DisplayName "0.05 Studio Mix Live" -ErrorAction SilentlyContinue)) { throw "no firewall rule for the phones" }
foreach ($f in $claudes) {
  $c = Get-Content $f -Raw | ConvertFrom-Json
  if ($c.mcpServers.'0.05-studio-mix'.command -ne $exe -or $c.mcpServers.'dmx-suite'.command -ne "keep me" -or $c.other -ne 1) { throw "Claude's settings are wrong in $f" }
}
Get-Content "$env:TEMP\studio-setup.log" | Select-String "WebView2 is" | Select-Object -First 1
Write-Host "Installed"

# installing again with a hidden copy running, as Claude Desktop keeps
function Hidden {
  $i = New-Object System.Diagnostics.ProcessStartInfo $exe, "--mcp"
  $i.UseShellExecute = $false; $i.RedirectStandardInput = $true; $i.RedirectStandardOutput = $true
  $h = [System.Diagnostics.Process]::Start($i)
  Start-Sleep 2
  if ($h.HasExited) { throw "the hidden copy didn't stay open" }
  $h
}
$hidden = (Hidden), (Hidden)
$p = Start-Process $Setup -ArgumentList "/SILENT", "/NORESTART", "/LOG=$env:TEMP\studio-again.log" -PassThru
$null = $p.Handle      # or its exit code is lost
if (-not $p.WaitForExit(120000)) { Get-Content "$env:TEMP\studio-again.log" -Tail 20; throw "the installer got stuck on Claude's hidden copies" }
if ($p.ExitCode -ne 0) { throw "installing again failed ($($p.ExitCode))" }
if ($hidden | Where-Object { -not $_.HasExited }) { throw "a hidden copy is still running" }
if (@(Select-String "Ending a copy" "$env:TEMP\studio-again.log").Count -ne 2) { Get-Content "$env:TEMP\studio-again.log"; throw "it wasn't the installer's own step that ended them" }
Write-Host "Installed again over Claude's hidden copies"

$run = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
function Starts { (Get-ItemProperty $run -ErrorAction SilentlyContinue)."0.05 Studio Mix Live" }
foreach ($to in "on", "off", "on") {
  $p = Start-Process $exe -ArgumentList "--start-with-windows", $to -Wait -PassThru
  if ($p.ExitCode -ne 0) { throw "opening with Windows didn't turn $to" }
  $want = if ($to -eq "on") { '"' + $exe + '"' } else { $null }
  if ((Starts) -ne $want) { throw "opening with Windows is wrong when it's $to" }
}

$data = Join-Path $env:TEMP "studio-try"
$bg = Start-Process $exe -PassThru -ArgumentList "--pretend", "--port", "8795", "--data", "`"$data`""
$s = $null
foreach ($i in 1..60) {
  Start-Sleep 1
  try { $s = Invoke-RestMethod http://127.0.0.1:8795/api/state } catch { continue }
  if ($s.inWindow -ge 1) { break }
}
if (-not $s) { throw "it didn't open" }
if ($s.inWindow -lt 1) { throw "the window opened but the screen didn't load in it" }
Start-Sleep 3
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
$r = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$b = New-Object System.Drawing.Bitmap $r.Width, $r.Height
[System.Drawing.Graphics]::FromImage($b).CopyFromScreen(0, 0, 0, 0, $b.Size)
New-Item -ItemType Directory -Force dist | Out-Null
$b.Save((Join-Path (Get-Location) "dist\window.png"))
if (-not $bg.CloseMainWindow()) { throw "no window to close" }
if (-not $bg.WaitForExit(15000)) { throw "it didn't close" }
if (-not (Test-Path (Join-Path $data "session.json"))) { throw "it didn't save on closing" }
Write-Host "Window opened with the screen in it, closed and saved"

# the same program as the Plugin Host, by its own icon's settings
$link = Join-Path ([Environment]::GetFolderPath("CommonPrograms")) "0.05 Studio Mix Live\0.05 Plugin Host.lnk"
if (-not (Test-Path $link)) { throw "the Plugin Host has no icon" }
if ((New-Object -ComObject WScript.Shell).CreateShortcut($link).Arguments -ne "--host") { throw "the Plugin Host's icon opens the wrong one" }
$data = Join-Path $env:TEMP "host-try"
$bg = Start-Process $exe -PassThru -ArgumentList "--host", "--pretend", "--port", "8815", "--data", "`"$data`""
$s = $null
foreach ($i in 1..60) {
  Start-Sleep 1
  try { $s = Invoke-RestMethod http://127.0.0.1:8815/api/state } catch { continue }
  if ($s.inWindow -ge 1) { break }
}
if (-not $s -or -not $s.host -or $s.inWindow -lt 1) { throw "the Plugin Host didn't open" }
$bg.Refresh()
if ($bg.MainWindowTitle -ne "0.05 Plugin Host") { throw "its window is called $($bg.MainWindowTitle)" }
Start-Sleep 3
if (-not $bg.CloseMainWindow()) { throw "no Plugin Host window to close" }
if (-not $bg.WaitForExit(15000)) { throw "the Plugin Host didn't close" }
Write-Host "The Plugin Host opened and closed"

$hidden = Hidden
$p = Start-Process (Join-Path $app "unins000.exe") -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART" -Wait -PassThru
Start-Sleep 3
if (Test-Path $exe) { throw "uninstall left the program behind" }
if (Get-NetFirewallRule -DisplayName "0.05 Studio Mix Live" -ErrorAction SilentlyContinue) { throw "uninstall left the firewall rule" }
foreach ($f in $claudes) { if ((Get-Content $f -Raw | ConvertFrom-Json).mcpServers.'0.05-studio-mix') { throw "uninstall left Claude's entry in $f" } }
if (Starts) { throw "uninstall left it opening with Windows" }
Write-Host "Uninstalled cleanly"

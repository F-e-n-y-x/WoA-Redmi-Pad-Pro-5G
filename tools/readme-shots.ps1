# readme-shots.ps1 v2: run in the interactive console session, elevated (schtasks /it /rl HIGHEST). Full-screen PNGs for the
# README in C:\ruan\shots\. Uses UI Automation to pick Task Manager pages. Desktop icons hidden for the desktop shot.
Add-Type -AssemblyName System.Windows.Forms, System.Drawing, UIAutomationClient, UIAutomationTypes
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class W { [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); }
"@
[W]::SetProcessDPIAware() | Out-Null
$AE = [System.Windows.Automation.AutomationElement]; $TS = [System.Windows.Automation.TreeScope]
$out = 'C:\ruan\shots'; Remove-Item "$out\*" -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force $out | Out-Null
$log = "$out\log.txt"; function L($m) { Add-Content $log ('{0:HH:mm:ss} {1}' -f (Get-Date), $m) }
function Shot($name) {
  $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
  $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
  $bmp.Save("$out\$name.png", [System.Drawing.Imaging.ImageFormat]::Png); $g.Dispose(); $bmp.Dispose(); L "$name" }
function Max($proc) { for ($i = 0; $i -lt 20; $i++) { $p = Get-Process $proc -ErrorAction SilentlyContinue | Where-Object MainWindowHandle -ne 0 | Select-Object -First 1
    if ($p) { [W]::ShowWindow($p.MainWindowHandle, 3) | Out-Null; [W]::SetForegroundWindow($p.MainWindowHandle) | Out-Null; return $p }; Start-Sleep 1 }; L "no window: $proc" }
function Pick($win, $like) {   # select/invoke the first UIA element whose Name matches
  $all = $win.FindAll($TS::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) { $n = $e.Current.Name; if ($n -and $n -like $like) {
      foreach ($pat in [System.Windows.Automation.SelectionItemPattern]::Pattern, [System.Windows.Automation.InvokePattern]::Pattern) {
        try { $o = $e.GetCurrentPattern($pat); if ($pat -eq [System.Windows.Automation.SelectionItemPattern]::Pattern) { $o.Select() } else { $o.Invoke() }; L "picked '$n'"; return $true } catch {} } } }
  L "not found: $like"; return $false }
function Close($proc) { Get-Process $proc -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue; Start-Sleep 2 }
L '--- start'
Get-Process taskmgr, mmc, msinfo32, winver, RuanControl -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
# 1 desktop without icons
$adv = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced'
Set-ItemProperty $adv HideIcons 1; Stop-Process -Name explorer -Force; Start-Sleep 6
(New-Object -ComObject Shell.Application).MinimizeAll(); Start-Sleep 3; Shot '01-desktop'
Set-ItemProperty $adv HideIcons 0; Stop-Process -Name explorer -Force; Start-Sleep 6
# 2-4 Task Manager performance pages
Start-Process taskmgr.exe; $p = Max 'taskmgr'; Start-Sleep 4
$win = $AE::FromHandle($p.MainWindowHandle)
Pick $win 'Performance*' | Out-Null; Start-Sleep 4
foreach ($pg in @(@('CPU*', '02-taskmgr-cpu'), @('Memory*', '03-taskmgr-memory'), @('GPU*', '04-taskmgr-gpu'), @('Wi-Fi*', '05-taskmgr-wifi'), @('Disk*', '06-taskmgr-disk'))) {
  if (Pick $win $pg[0]) { Start-Sleep 5; Shot $pg[1] } }
Close 'taskmgr'
# 7 Device Manager
Start-Process mmc.exe 'devmgmt.msc'; $p = Max 'mmc'; Start-Sleep 5; Shot '07-device-manager'; Close 'mmc'
# 8 System Information
Start-Process msinfo32.exe; $p = Max 'msinfo32'; Start-Sleep 10; Shot '08-system-information'; Close 'msinfo32'
# 9 Network and Sharing Center + 10 Network Connections (SSID gets blurred on the PC)
Start-Process control.exe '/name Microsoft.NetworkAndSharingCenter'; Start-Sleep 6; $p = Max 'explorer'; Start-Sleep 3; Shot '09-network-sharing'
Start-Process control.exe 'ncpa.cpl'; Start-Sleep 6; Shot '10-network-connections'
(New-Object -ComObject Shell.Application).Windows() | ForEach-Object { try { $_.Quit() } catch {} }
# 11 winver, 12 Ruan Control
Start-Process winver.exe; Start-Sleep 4; Shot '11-winver'; Close 'winver'
Start-Process 'C:\Program Files\RuanControl\RuanControl.exe'; $p = Max 'RuanControl'; Start-Sleep 4; Shot '12-ruan-control'
L '--- done'

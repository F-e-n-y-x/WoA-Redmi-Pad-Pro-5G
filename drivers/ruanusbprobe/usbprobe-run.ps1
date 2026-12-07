# usbprobe-run.ps1 (SYSTEM, PowerShell 5.1; from once\70-usbprobe.ps1): one 60 s ruanusbprobe sample run -> status\usbprobe-<time>.txt.
# Refuses unless the xHCI (ACPI PNP0D10) is in D0: an unclocked register read can reset the SoC. The devnode is removed afterwards,
# so the probe never samples at boot (driver package stays in the store; the next run re-creates the node).
$d = 'C:\ProgramData\ruan'; $g = "$d\usbprobe"; $hwid = 'Root\RuanUsbProbe'
$P = 'HKLM:\SYSTEM\CurrentControlSet\Services\ruanusbprobe\Parameters'
$out = "$d\status\usbprobe-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
function L($m) { $s = "$([Environment]::TickCount / 1000)s $m"; $s; Add-Content $out $s }
function Run($exe, $a, $sec) {   # timeout instead of a stuck RuanBoot (e.g. a session-0 prompt)
  $o = "$env:TEMP\usbprobe-run.out"; $e = "$env:TEMP\usbprobe-run.err"
  $p = Start-Process $exe -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput $o -RedirectStandardError $e
  $null = $p.Handle
  if (-not $p.WaitForExit($sec * 1000)) { $p.Kill(); $null = $p.WaitForExit(5000); L "TIMEOUT after $sec s: $exe $a" }
  (Get-Content $o, $e -ErrorAction SilentlyContinue) | ForEach-Object { L "  | $_" }
  L "exit $($p.ExitCode): $exe $a"
}
function Usb {   # USB devnodes + the xHCI power state (DEVPKEY_Device_PowerData bytes 4-7 = most recent D-state, 1 = D0)
  Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'PNP0D10|^USB\\' } | ForEach-Object {
    $pd = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_PowerData -ErrorAction SilentlyContinue).Data
    $ds = if ($pd) { [BitConverter]::ToInt32($pd, 4) } else { -1 }
    L "  $($_.Status) D$($ds - 1) $($_.InstanceId) $($_.FriendlyName)"
  }
}
L 'usbprobe run'
$x = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'PNP0D10' })
Usb
if ($x.Count -ne 1) { L "REFUSED: $($x.Count) present PNP0D10 devices"; return }
$pd = (Get-PnpDeviceProperty -InstanceId $x[0].InstanceId -KeyName DEVPKEY_Device_PowerData -ErrorAction SilentlyContinue).Data
if (-not $pd -or [BitConverter]::ToInt32($pd, 4) -ne 1) { L 'REFUSED: xHCI not in D0 (or power data unreadable): registers may be unclocked'; return }
Remove-ItemProperty $P -Name Log -ErrorAction SilentlyContinue
$n = @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid })
if ($n.Count -eq 0) { Run "$g\devcon.exe" "install `"$g\ruanusbprobe.inf`" $hwid" 180 }
elseif ($n.Count -eq 1) { Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$($n[0].InstanceId)`"" 120 }
else { L "REFUSED: $($n.Count) probe devnodes"; return }
Start-Sleep 70
L '--- Log (one t-line pair per second)'
(Get-ItemProperty $P -ErrorAction SilentlyContinue).Log | ForEach-Object { L "  $_" }
L '--- after'
Usb
Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid } | ForEach-Object {
  Run "$env:SystemRoot\System32\pnputil.exe" "/remove-device `"$($_.InstanceId)`"" 120 }

# d3d11-debug-run.ps1 (SYSTEM task, fresh boot of out/uefi-gpu-wddm4.img): render-only GPU bring-up (EnableDisplay 0, so DWM stays on
# Basic Display), swap in the debug ruanumd.dll, run d3d11test with RUAN_UMD_DEBUG=1, collect UMD trail + KMD status.
# Output: C:\ProgramData\ruan\status\d3d11-debug-<time>.txt. Question: what does the GPU do with the first D3D11 submit?
$d = 'C:\ProgramData\ruan'; $w = "$d\wddm"; $p = 'HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters'
$out = "$d\status\d3d11-debug-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
function L($m) { $s = "$([Environment]::TickCount / 1000)s $m"; Add-Content $out $s }
function Run($exe, $a, $sec) {
  $o = "$env:TEMP\d3dd.out"; $e = "$env:TEMP\d3dd.err"
  $pr = Start-Process $exe -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput $o -RedirectStandardError $e
  $null = $pr.Handle
  if (-not $pr.WaitForExit($sec * 1000)) { $pr.Kill(); L "TIMEOUT after $sec s: $exe $a" }
  (Get-Content $o, $e -ErrorAction SilentlyContinue) | ForEach-Object { L "  | $_" }
  L ("exit 0x{0:X8}: $exe $a" -f $pr.ExitCode)
}
$up = ((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).TotalSeconds
if ($up -lt 126) { Start-Sleep -Seconds ([int](127 - $up)) }
$dev = Get-PnpDevice -InstanceId 'ACPI\RUAN0016\0' -ErrorAction SilentlyContinue
if (-not $dev) { L 'REFUSED: no ACPI\RUAN0016\0 (not the GPU image)'; Add-Content $out 'DONE'; return }
# swap the UMD in the driver's DriverStore folder (rename keeps an in-use file working)
$inf = (Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName DEVPKEY_Device_DriverInfPath).Data
$store = Split-Path ((Get-WindowsDriver -Online -Driver $inf -ErrorAction SilentlyContinue | Select-Object -First 1).OriginalFileName)
L "device $($dev.Status) inf $inf store $store"
if ($store) {
  Remove-Item "$store\ruanumd.dll.old" -Force -ErrorAction SilentlyContinue
  Rename-Item "$store\ruanumd.dll" 'ruanumd.dll.old' -ErrorAction SilentlyContinue
  Copy-Item "$d\umd-debug\ruanumd.dll" "$store\ruanumd.dll" -Force
  L "umd now $((Get-FileHash "$store\ruanumd.dll").Hash.Substring(0,16)) (want $((Get-FileHash "$d\umd-debug\ruanumd.dll").Hash.Substring(0,16)))"
}
Set-ItemProperty $p -Name Arm -Type DWord -Value 1
Set-ItemProperty $p -Name EnableDisplay -Type DWord -Value 0
Set-ItemProperty $p -Name GpuMaxStep -Type DWord -Value 5
Set-ItemProperty $p -Name AllowZap -Type DWord -Value 1
Set-ItemProperty $p -Name RingSubmit -Type DWord -Value 1
Run "$env:SystemRoot\System32\pnputil.exe" '/restart-device "ACPI\RUAN0016\0"' 120
Start-Sleep 8
L "device after restart: $((Get-PnpDevice -InstanceId 'ACPI\RUAN0016\0').Status)"
Run "$w\wddmtest.exe" 'vram' 60
Remove-Item "$d\umd-debug.txt" -ErrorAction SilentlyContinue
$env:RUAN_UMD_DEBUG = '1'
Run "$d\umd-debug\d3d11test.exe" '' 90
$env:RUAN_UMD_DEBUG = $null
Add-Content $out '--- umd-debug.txt'
Get-Content "$d\umd-debug.txt" -ErrorAction SilentlyContinue | Select-Object -First 400 | Add-Content $out
Add-Content $out '--- KMD Status (new lines)'
@((Get-ItemProperty $p -Name Status -ErrorAction SilentlyContinue).Status) | Select-Object -Last 150 | Add-Content $out
Add-Content $out '--- crash events'
Get-WinEvent -LogName Application -MaxEvents 50 -ErrorAction SilentlyContinue | Where-Object { $_.Id -eq 1000 -and $_.TimeCreated -gt (Get-Date).AddMinutes(-5) } |
  ForEach-Object { ($_.Message -split "`n" | Select-Object -First 8) -join ' | ' } | Add-Content $out
Set-ItemProperty $p -Name GpuMaxStep -Type DWord -Value 0
Add-Content $out 'DONE'

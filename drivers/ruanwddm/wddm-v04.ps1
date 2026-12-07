# wddm-v04.ps1 <self> (SYSTEM, PowerShell 5.1; from once\64-wddm-v04.ps1) -> status\wddm-v04-<time>.txt. No GPU access anywhere.
# Needs the out/uefi-gpu-wddm.img boot (DSDT GPU0 _HID RUAN0016, last in \_SB). Removes the ruanbus test devnodes + package, binds
# ruanwddm 0.0.0.5 to ACPI\RUAN0016 (unarmed: Code 10), then one armed start there. Root\RuanWddm stays disabled.
$d = 'C:\ProgramData\ruan'; $g = "$d\wddm"; $Test = 'v04'
$P = 'SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters'; $thumb = '37BAA456D786643D612F385C3D14B0222707225A'
$out = "$d\status\wddm-$Test-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
function L($m) { $s = "$([Environment]::TickCount / 1000)s $m"; $s; Add-Content $out $s }
function Run($exe, $a, $sec) {
  $o = "$env:TEMP\wddm-run.out"; $e = "$env:TEMP\wddm-run.err"
  $p = Start-Process $exe -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput $o -RedirectStandardError $e
  $null = $p.Handle
  if (-not $p.WaitForExit($sec * 1000)) { $p.Kill(); $null = $p.WaitForExit(5000); L "TIMEOUT after $sec s: $exe $a" }
  (Get-Content $o, $e -ErrorAction SilentlyContinue) | ForEach-Object { L "  | $_" }
  L "exit $($p.ExitCode): $exe $a"
}
function Nodes($hw) { ,@(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hw }) }
function Ver($id) { (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_DriverVersion -ErrorAction SilentlyContinue).Data }
function Done($s) { if ($s -and (Test-Path $s)) { Move-Item $s "$d\once\done\" -Force; Write-VolumeCache -DriveLetter C } }
function Armed($id, $what) {   # one armed restart of $id, then its state + the driver's Status lines
  $k.SetValue('Caps', 3, [Microsoft.Win32.RegistryValueKind]::DWord)
  $k.SetValue('Arm', 1, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush()
  L "=== $what : armed; restarting $id"
  Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$id`"" 120
  Start-Sleep 10
  $n = @(Get-PnpDevice -InstanceId $id -ErrorAction SilentlyContinue)
  L "after: Arm $($k.GetValue('Arm')) status $($n[0].Status) problem $($n[0].Problem) driver $(Ver $id)"
  if ($k.GetValue('Arm') -ne 0) { $k.SetValue('Arm', 0, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush(); L 'StartDevice did not run: disarmed' }
  $k.GetValue('Status') | ForEach-Object { L "  st: $_" }
  if ($n[0].Status -eq 'OK') { L "PASS ($what): adapter stays started" }
}
$self = $args[0]
L "wddm-$Test"
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
if ($k -and $k.GetValue('RuanWddmTest') -eq $Test) { L "REFUSED: $Test already armed once"; Done $self; return }
foreach ($s in 'Root', 'TrustedPublisher') { if (-not (Test-Path "Cert:\LocalMachine\$s\$thumb")) { L "REFUSED: test cert not in $s"; Done $self; return } }
foreach ($f in 'ruanwddm.sys', 'ruanwddm.inf', 'ruanwddm.cat') { if (-not (Test-Path "$g\$f")) { L "REFUSED: $g\$f missing"; Done $self; return } }
$a = Nodes 'ACPI\RUAN0016'
if ($a.Count -ne 1) { L "REFUSED: $($a.Count) ACPI\RUAN0016 devnodes (not booted with out/uefi-gpu-wddm.img?)"; Done $self; return }
$aid = $a[0].InstanceId
$want = (Select-String -Path "$g\ruanwddm.inf" -Pattern 'DriverVer\s*=\s*[^,]+,\s*(\S+)').Matches[0].Groups[1].Value
(Nodes 'Root\RuanWddm') + (Nodes 'Root\RuanBus') + (Nodes 'RUAN\VEN_5143&DEV_0710') + $a | ForEach-Object { L "  before: $($_.Status) problem $($_.Problem) $($_.InstanceId) driver $(Ver $_.InstanceId)" }
(Nodes 'RUAN\VEN_5143&DEV_0710') + (Nodes 'Root\RuanBus') | ForEach-Object { L "removing $($_.InstanceId)"; Run "$env:SystemRoot\System32\pnputil.exe" "/remove-device `"$($_.InstanceId)`"" 120 }
$pub = $null
foreach ($l in (pnputil /enum-drivers)) {
  if ($l -match ':\s+(oem\d+\.inf)\s*$') { $pub = $Matches[1] }
  elseif ($pub -and $l -match ':\s+ruanbus\.inf\s*$') { L "deleting ruanbus package $pub"; Run "$env:SystemRoot\System32\pnputil.exe" "/delete-driver $pub /uninstall /force" 120; $pub = $null }
}
Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\ruanwddm.inf`" /install" 180
if ((Ver $aid) -ne $want) { L "ACPI node driver '$(Ver $aid)', want ${want}: scanning + restarting once"; Run "$env:SystemRoot\System32\pnputil.exe" "/scan-devices" 60; Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$aid`"" 120 }
if ((Ver $aid) -ne $want) { L "REFUSED: ACPI node driver '$(Ver $aid)', want $want"; Done $self; return }
$img = (Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm).ImagePath -replace '^\\\?\?\\', ''
$img = $img -replace '^\\SystemRoot\\', "$env:SystemRoot\" -replace '^(?i)System32\\', "$env:SystemRoot\System32\"
if ((Get-FileHash $img -ErrorAction SilentlyContinue).Hash -ne (Get-FileHash "$g\ruanwddm.sys").Hash) { L "REFUSED: service image $img is not the package's"; Done $self; return }
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
$a = Nodes 'ACPI\RUAN0016'
L "ACPI node $aid status $($a[0].Status) problem $($a[0].Problem) driver $(Ver $aid)"
L '--- AddLog so far (last 12)'
@($k.GetValue('AddLog')) | Select-Object -Last 12 | ForEach-Object { L "  add: $_" }
$k.SetValue('RuanWddmTest', $Test, [Microsoft.Win32.RegistryValueKind]::String); $k.Flush()
Done $self
while ([Environment]::TickCount -lt 150000) { Start-Sleep 5 }
Armed $aid 'ACPI GPU0'
L '--- AddLog after (last 12)'
@($k.GetValue('AddLog')) | Select-Object -Last 12 | ForEach-Object { L "  add: $_" }
L '--- Microsoft-Windows-DxgKrnl-Admin (last 12)'
Get-WinEvent -LogName 'Microsoft-Windows-DxgKrnl-Admin' -MaxEvents 12 -ErrorAction SilentlyContinue | ForEach-Object { L "  $($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+', ' ')" }
Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { L "  display: $($_.Status) problem $($_.Problem) $($_.InstanceId) $($_.FriendlyName)" }
L "  dwm: $((Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id)"
Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | ForEach-Object { L "  video: $($_.Name) status $($_.Status) driver $($_.DriverVersion)" }

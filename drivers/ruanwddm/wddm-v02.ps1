# wddm-v02.ps1 <self> (SYSTEM, PowerShell 5.1; from once\62-wddm-v02.ps1) -> status\wddm-v02-<time>.txt. No GPU access anywhere.
# A: driver 0.0.0.3 on Root\RuanWddm, one armed start (Caps 3) with device-property diagnostics.
# B: disable Root\RuanWddm, install ruanbus (Root\RuanBus) whose child PDO RUAN\VEN_5143&DEV_0710 has bus type/number/address,
#    one armed start of ruanwddm on that child. Then the DxgKrnl-Admin log (event 549 names the failing step).
$d = 'C:\ProgramData\ruan'; $g = "$d\wddm"; $Test = 'v02'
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
foreach ($f in 'ruanwddm.sys', 'ruanwddm.inf', 'ruanwddm.cat', 'devcon.exe', 'bus\ruanbus.sys', 'bus\ruanbus.inf', 'bus\ruanbus.cat') {
  if (-not (Test-Path "$g\$f")) { L "REFUSED: $g\$f missing"; Done $self; return } }
$want = (Select-String -Path "$g\ruanwddm.inf" -Pattern 'DriverVer\s*=\s*[^,]+,\s*(\S+)').Matches[0].Groups[1].Value
Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\ruanwddm.inf`" /install" 180
Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\bus\ruanbus.inf`"" 180
$r = Nodes 'Root\RuanWddm'
if ($r.Count -ne 1) { L "REFUSED: $($r.Count) Root\RuanWddm devnodes"; Done $self; return }
$rid = $r[0].InstanceId
if ((Ver $rid) -ne $want) { L "REFUSED: $rid driver $(Ver $rid), want $want"; Done $self; return }
$img = (Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm).ImagePath -replace '^\\\?\?\\', ''
$img = $img -replace '^\\SystemRoot\\', "$env:SystemRoot\" -replace '^(?i)System32\\', "$env:SystemRoot\System32\"
if ((Get-FileHash $img -ErrorAction SilentlyContinue).Hash -ne (Get-FileHash "$g\ruanwddm.sys").Hash) { L "REFUSED: service image $img is not the package's"; Done $self; return }
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
$k.SetValue('RuanWddmTest', $Test, [Microsoft.Win32.RegistryValueKind]::String); $k.Flush()
Done $self
while ([Environment]::TickCount -lt 150000) { Start-Sleep 5 }
Armed $rid 'A root devnode'
L "disabling $rid (frees the single adapter slot for the bus child)"
Run "$env:SystemRoot\System32\pnputil.exe" "/disable-device `"$rid`"" 120
if ((Nodes 'Root\RuanBus').Count -eq 0) { Run "$g\devcon.exe" "install `"$g\bus\ruanbus.inf`" Root\RuanBus" 180 }
for ($i = 0; $i -lt 30 -and (Nodes 'RUAN\VEN_5143&DEV_0710').Count -eq 0; $i++) { Start-Sleep 1 }
$c = Nodes 'RUAN\VEN_5143&DEV_0710'
(Nodes 'Root\RuanBus') + $c | ForEach-Object { L "  node: $($_.Status) problem $($_.Problem) $($_.InstanceId) driver $(Ver $_.InstanceId)" }
if ($c.Count -eq 1) { Armed $c[0].InstanceId 'B ruanbus child' } else { L "no single ruanbus child ($($c.Count)): B skipped" }
L '--- Microsoft-Windows-DxgKrnl-Admin (last 12)'
Get-WinEvent -LogName 'Microsoft-Windows-DxgKrnl-Admin' -MaxEvents 12 -ErrorAction SilentlyContinue | ForEach-Object { L "  $($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+', ' ')" }
Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { L "  display: $($_.Status) problem $($_.Problem) $($_.InstanceId) $($_.FriendlyName)" }
L "  dwm: $((Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id)"

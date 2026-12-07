# wddm-v03.ps1 <self> (SYSTEM, PowerShell 5.1; from once\63-wddm-v03.ps1) -> status\wddm-v03-<time>.txt. No GPU access anywhere.
# Driver 0.0.0.4 (per-devnode adapter contexts, AddLog of every AddDevice/StartDevice/Remove across loads) onto the ruanbus child
# RUAN\VEN_5143&DEV_0710 (v0.2: CM_PROB_FAILED_ADD), then one armed start there; the root devnode stays disabled.
$d = 'C:\ProgramData\ruan'; $g = "$d\wddm"; $Test = 'v03'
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
(Nodes 'Root\RuanWddm') + (Nodes 'Root\RuanBus') + (Nodes 'RUAN\VEN_5143&DEV_0710') | ForEach-Object { L "  before: $($_.Status) problem $($_.Problem) $($_.InstanceId) driver $(Ver $_.InstanceId)" }
$r = Nodes 'Root\RuanWddm'
if ($r.Count -eq 1 -and $r[0].Status -ne 'Error' -and $r[0].Problem -ne 22) { L "disabling $($r[0].InstanceId)"; Run "$env:SystemRoot\System32\pnputil.exe" "/disable-device `"$($r[0].InstanceId)`"" 120 }
if ((Nodes 'Root\RuanBus').Count -eq 0) { Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\bus\ruanbus.inf`"" 180; Run "$g\devcon.exe" "install `"$g\bus\ruanbus.inf`" Root\RuanBus" 180 }
Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\ruanwddm.inf`" /install" 180
for ($i = 0; $i -lt 30 -and (Nodes 'RUAN\VEN_5143&DEV_0710').Count -eq 0; $i++) { Start-Sleep 1 }
$c = Nodes 'RUAN\VEN_5143&DEV_0710'
if ($c.Count -ne 1) { L "REFUSED: $($c.Count) ruanbus children"; Done $self; return }
$cid = $c[0].InstanceId
if ((Ver $cid) -ne $want) { L "child driver $(Ver $cid), want ${want}: restarting it once"; Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$cid`"" 120 }
if ((Ver $cid) -ne $want) { L "REFUSED: child driver $(Ver $cid), want $want"; Done $self; return }
$img = (Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm).ImagePath -replace '^\\\?\?\\', ''
$img = $img -replace '^\\SystemRoot\\', "$env:SystemRoot\" -replace '^(?i)System32\\', "$env:SystemRoot\System32\"
if ((Get-FileHash $img -ErrorAction SilentlyContinue).Hash -ne (Get-FileHash "$g\ruanwddm.sys").Hash) { L "REFUSED: service image $img is not the package's"; Done $self; return }
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
$c = Nodes 'RUAN\VEN_5143&DEV_0710'
L "child $cid status $($c[0].Status) problem $($c[0].Problem) driver $(Ver $cid)"
L '--- AddLog so far'
$k.GetValue('AddLog') | ForEach-Object { L "  add: $_" }
$k.SetValue('RuanWddmTest', $Test, [Microsoft.Win32.RegistryValueKind]::String); $k.Flush()
Done $self
while ([Environment]::TickCount -lt 150000) { Start-Sleep 5 }
Armed $cid 'ruanbus child'
L '--- AddLog after'
$k.GetValue('AddLog') | ForEach-Object { L "  add: $_" }
L '--- LastBoot'
$k.GetValue('LastBoot') | ForEach-Object { L "  lb: $_" }
L '--- Microsoft-Windows-DxgKrnl-Admin (last 12)'
Get-WinEvent -LogName 'Microsoft-Windows-DxgKrnl-Admin' -MaxEvents 12 -ErrorAction SilentlyContinue | ForEach-Object { L "  $($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+', ' ')" }
Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { L "  display: $($_.Status) problem $($_.Problem) $($_.InstanceId) $($_.FriendlyName)" }
L "  dwm: $((Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id)"

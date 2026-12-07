# wddm-v06.ps1 <self> (SYSTEM, PowerShell 5.1; from once\66-wddm-v06.ps1) -> status\wddm-v06-<time>.txt (+ wddm-v06-dxdiag.txt). No GPU access.
# Needs out/uefi-gpu-wddm.img (ACPI\RUAN0016). ruanwddm 0.0.0.7: CreateDevice pInfo-union bug fixed (v0.5 bugcheck 0x7E), UMD-name values
# now written by the INF, HISTORYBUFFERPRECISION answered. One armed start, then status, AddLog, DxgKrnl-Admin, adapters, dxdiag.
$d = 'C:\ProgramData\ruan'; $g = "$d\wddm"; $Test = 'v06'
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
function Dump($path, $tag) {
  if (-not (Test-Path $path)) { L "  [$tag] $path : missing"; return }
  $i = Get-Item $path
  L "  [$tag] $path"
  foreach ($n in $i.GetValueNames()) { L ("      {0} = {1}" -f $n, (@($i.GetValue($n)) -join ' | ')) }
  foreach ($sk in $i.GetSubKeyNames()) { L "      <subkey> $sk" }
}
function Keys($id) {   # software key, hardware key + Device Parameters, Control\Video entries that point at the device
  $drv = (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data
  if ($drv) { Dump "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$drv" "sw $id" }
  Dump "HKLM:\SYSTEM\CurrentControlSet\Enum\$id\Device Parameters" "hw $id"
  $vid = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Enum\$id\Device Parameters" -ErrorAction SilentlyContinue).VideoID
  if ($vid) { Get-ChildItem "HKLM:\SYSTEM\CurrentControlSet\Control\Video\$vid" -ErrorAction SilentlyContinue | ForEach-Object { Dump $_.PSPath "video $vid" } }
  else { L "  [$id] no VideoID in Device Parameters" }
  $script:lastDrv = $drv   # returned via a script variable: L lines are pipeline output too
}
$self = $args[0]
L "wddm-$Test"
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
if ($k -and $k.GetValue('RuanWddmTest') -eq $Test) { L "REFUSED: $Test already armed once"; Done $self; return }
foreach ($s in 'Root', 'TrustedPublisher') { if (-not (Test-Path "Cert:\LocalMachine\$s\$thumb")) { L "REFUSED: test cert not in $s"; Done $self; return } }
foreach ($f in 'ruanwddm.sys', 'ruanwddm.inf', 'ruanwddm.cat', 'ruanumd.dll') { if (-not (Test-Path "$g\$f")) { L "REFUSED: $g\$f missing"; Done $self; return } }
$a = Nodes 'ACPI\RUAN0016'
if ($a.Count -ne 1) { L "REFUSED: $($a.Count) ACPI\RUAN0016 devnodes (not booted with out/uefi-gpu-wddm.img?)"; Done $self; return }
$aid = $a[0].InstanceId
$want = (Select-String -Path "$g\ruanwddm.inf" -Pattern 'DriverVer\s*=\s*[^,]+,\s*(\S+)').Matches[0].Groups[1].Value
(Nodes 'Root\RuanWddm') + (Nodes 'Root\RuanBus') + (Nodes 'RUAN\VEN_5143&DEV_0710') + $a | ForEach-Object { L "  before: $($_.Status) problem $($_.Problem) $($_.InstanceId) driver $(Ver $_.InstanceId)" }
(Nodes 'RUAN\VEN_5143&DEV_0710') + (Nodes 'Root\RuanBus') | ForEach-Object { L "removing $($_.InstanceId)"; Run "$env:SystemRoot\System32\pnputil.exe" "/remove-device `"$($_.InstanceId)`" /subtree" 120 }
Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\ruanwddm.inf`" /install" 180
if ((Ver $aid) -ne $want) { L "ACPI node driver '$(Ver $aid)', want ${want}: restarting once"; Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$aid`"" 120 }
if ((Ver $aid) -ne $want) { L "REFUSED: ACPI node driver '$(Ver $aid)', want $want"; Done $self; return }
$img = (Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm).ImagePath -replace '^\\\?\?\\', ''
$img = $img -replace '^\\SystemRoot\\', "$env:SystemRoot\" -replace '^(?i)System32\\', "$env:SystemRoot\System32\"
if ((Get-FileHash $img -ErrorAction SilentlyContinue).Hash -ne (Get-FileHash "$g\ruanwddm.sys").Hash) { L "REFUSED: service image $img is not the package's"; Done $self; return }
L "service image $img; ruanumd.dll in the DriverStore: $(Test-Path (Join-Path (Split-Path $img) 'ruanumd.dll'))"
L '--- registry: software key (UMD names must come from the INF now)'
Keys $aid | Out-Null
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
$k.SetValue('RuanWddmTest', $Test, [Microsoft.Win32.RegistryValueKind]::String); $k.Flush()
Done $self
while ([Environment]::TickCount -lt 150000) { Start-Sleep 5 }
Armed $aid 'ACPI GPU0, INF UMD names'
Start-Sleep 20
$n = @(Get-PnpDevice -InstanceId $aid)
L "20 s later: status $($n[0].Status) problem $($n[0].Problem)"
$k.GetValue('Status') | Select-Object -Skip 0 | ForEach-Object { L "  st2: $_" }
L '--- AddLog (last 12)'
@($k.GetValue('AddLog')) | Select-Object -Last 12 | ForEach-Object { L "  add: $_" }
L '--- Microsoft-Windows-DxgKrnl-Admin (last 12)'
Get-WinEvent -LogName 'Microsoft-Windows-DxgKrnl-Admin' -MaxEvents 12 -ErrorAction SilentlyContinue | ForEach-Object { L "  $($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+', ' ')" }
Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { L "  display: $($_.Status) problem $($_.Problem) $($_.InstanceId) $($_.FriendlyName)" }
Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | ForEach-Object { L "  video: $($_.Name) status $($_.Status) driver $($_.DriverVersion)" }
L "  dwm: $((Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id)"
Run "$env:SystemRoot\System32\dxdiag.exe" "/whql:off /t $d\status\wddm-$Test-dxdiag.txt" 150

# wddm-run.ps1 <self> <test> (SYSTEM, PowerShell 5.1; from once\6x-wddm-*.ps1): armed ruanwddm starts -> status\wddm-<test>-<time>.txt.
# v0.1: updates an older installed driver, then sweeps Parameters\Caps variants (one armed restart each, same boot: v0.x touches no
# GPU hardware) until the adapter stays started; dumps dxgkrnl's own event logs (they may name the rejected cap).
# Install Root\RuanWddm if absent (unarmed -> Code 10 by design), mark + move the once-script, wait for 150 s uptime, Arm=1 (flushed),
# restart the device, then report driver Status, devnode state, display adapters and dxdiag. Never arms twice (marker RuanWddmTest).
$d = 'C:\ProgramData\ruan'; $g = "$d\wddm"; $hwid = 'Root\RuanWddm'; $Test = if ($args[1]) { $args[1] } else { 'v0' }
$Sweep = 0x3, 0xB, 0x7, 0x13, 0x23, 0x1, 0x0   # Caps bits: 1 GDI kmcb, 2 cancel-aware, 4 WDDM 1.2, 8 Cdd-Dwm interop, 0x10 no preemption, 0x20 no FlipOnVSyncMmIo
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
function Nodes { ,@(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid }) }
function Done($s) { if ($s -and (Test-Path $s)) { Move-Item $s "$d\once\done\" -Force; Write-VolumeCache -DriveLetter C } }
function Adapters {
  Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { L "  display: $($_.Status) problem $($_.Problem) $($_.InstanceId) $($_.FriendlyName)" }
  Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'RuanGpu|ROOT\\SYSTEM' -and $_.HardwareID -contains 'Root\RuanGpu' } |
    ForEach-Object { L "  ruangpu devnode: $($_.Status) $($_.InstanceId) (should be disabled for this test)" }
  L "  dwm: $((Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id)"
}
$self = $args[0]
L "wddm-run $Test"
Adapters
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
if ($k -and $k.GetValue('RuanWddmTest') -eq $Test) { L "REFUSED: $Test already armed once (RuanWddmTest)"; Done $self; return }
foreach ($s in 'Root', 'TrustedPublisher') { if (-not (Test-Path "Cert:\LocalMachine\$s\$thumb")) { L "REFUSED: test cert not in $s"; Done $self; return } }
foreach ($f in 'ruanwddm.sys', 'ruanwddm.inf', 'ruanwddm.cat', 'devcon.exe') { if (-not (Test-Path "$g\$f")) { L "REFUSED: $g\$f missing"; Done $self; return } }
$n = @(Nodes)
if ($n.Count -eq 0) { L 'installing Root\RuanWddm (unarmed: Code 10 expected)'; Run "$g\devcon.exe" "install `"$g\ruanwddm.inf`" $hwid" 180; $n = @(Nodes) }
if ($n.Count -ne 1) { L "REFUSED: $($n.Count) Root\RuanWddm devnodes"; Done $self; return }
$id = $n[0].InstanceId
$want = (Select-String -Path "$g\ruanwddm.inf" -Pattern 'DriverVer\s*=\s*[^,]+,\s*(\S+)').Matches[0].Groups[1].Value
function Ver { (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_DriverVersion -ErrorAction SilentlyContinue).Data }
if ((Ver) -ne $want) { L "driver $(Ver), package ${want}: updating"; Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\ruanwddm.inf`" /install" 180 }
if ((Ver) -ne $want) { L "REFUSED: device driver $(Ver), want $want"; Done $self; return }
$img = (Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm -ErrorAction SilentlyContinue).ImagePath -replace '^\\\?\?\\', ''
$img = $img -replace '^\\SystemRoot\\', "$env:SystemRoot\" -replace '^(?i)System32\\', "$env:SystemRoot\System32\"
if ((Get-FileHash $img -ErrorAction SilentlyContinue).Hash -ne (Get-FileHash "$g\ruanwddm.sys").Hash) { L "REFUSED: service image $img is not the package's sys"; Done $self; return }
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
L "device $id status $($n[0].Status) problem $($n[0].Problem); LastBoot: $(($k.GetValue('LastBoot')) -join ' | ')"
$k.SetValue('RuanWddmTest', $Test, [Microsoft.Win32.RegistryValueKind]::String); $k.Flush()
Done $self
while ([Environment]::TickCount -lt 150000) { Start-Sleep 5 }
foreach ($c in $Sweep) {
  $k.SetValue('Caps', $c, [Microsoft.Win32.RegistryValueKind]::DWord)
  $k.SetValue('Arm', 1, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush()
  L ("=== Caps 0x{0:X}: armed; restarting $id" -f $c)
  Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$id`"" 120
  Start-Sleep 10
  $n = @(Nodes)
  L "after: Arm $($k.GetValue('Arm')) device status $($n[0].Status) problem $($n[0].Problem)"
  if ($k.GetValue('Arm') -ne 0) { $k.SetValue('Arm', 0, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush(); L 'StartDevice did not run: disarmed' }
  $k.GetValue('Status') | ForEach-Object { L "  st: $_" }
  if ($n[0].Status -eq 'OK') { L ("PASS with Caps 0x{0:X}: adapter stays started" -f $c); break }
}
Adapters
Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | ForEach-Object { L "  video: $($_.Name) status $($_.Status) driver $($_.DriverVersion)" }
Run "$env:SystemRoot\System32\dxdiag.exe" "/whql:off /t $d\status\wddm-$Test-dxdiag.txt" 150
foreach ($ln in 'Microsoft-Windows-DxgKrnl-Admin', 'Microsoft-Windows-DxgKrnl-Operational') {
  L "--- $ln (last 25)"
  Get-WinEvent -LogName $ln -MaxEvents 25 -ErrorAction SilentlyContinue | ForEach-Object { L "  $($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+', ' ')" }
}
L '--- System: Display / DxgKrnl providers (last 15)'
Get-WinEvent -LogName System -MaxEvents 3000 -ErrorAction SilentlyContinue | Where-Object { $_.ProviderName -match 'Display|DxgKrnl|Video' } |
  Select-Object -First 15 | ForEach-Object { L "  $($_.TimeCreated) $($_.ProviderName) id $($_.Id) $($_.Message -replace '\s+', ' ')" }
Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 41, 1001, 4101 } -MaxEvents 4 -ErrorAction SilentlyContinue | ForEach-Object { L "  event $($_.Id) $($_.TimeCreated) $($_.Message.Substring(0, [Math]::Min(160, $_.Message.Length)))" }

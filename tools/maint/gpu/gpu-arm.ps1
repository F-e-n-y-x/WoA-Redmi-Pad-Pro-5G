# gpu-arm.ps1 -Test <id> -MaxStep <n> [-Step3Part <n>] [-Revert] -Self <once script path>   (runs as SYSTEM from a RuanBoot once-script; PowerShell 5.1)
# One armed ruangpu run (windows/GPU-STATE.md): install Root\RuanGpu if absent (Arm=0 -> touches nothing), mark the test as
# armed (flushed), take the once-script out of the mailbox, then after >= 150 s uptime set MaxStep/Arm=1 and restart the device.
# The driver clears Arm (flushed) before its first hardware access. If the SoC resets, 51-gpu-report.ps1 reports at the next boot
# and this test is never armed again (marker RuanGpuTest = <id>; the once-script is already in done\).
# An installed devnode with another driver version than the package's INF is updated first (pnputil /add-driver /install).
# -Revert: after the run, restart the (now unarmed) device once more, so the driver's unload revert runs now, logged.
param([Parameter(Mandatory)][string]$Test, [Parameter(Mandatory)][int]$MaxStep, [string]$Self, [switch]$Revert, [int]$Step3Part = 0)
$ErrorActionPreference = 'Continue'
$d = 'C:\ProgramData\ruan'; $g = "$d\gpu"; $hwid = 'Root\RuanGpu'
$P = 'SYSTEM\CurrentControlSet\Services\ruangpu\Parameters'
$thumb = '37BAA456D786643D612F385C3D14B0222707225A'
$log = "$d\status\gpu-$Test-arm-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
function L($m) { $s = "$([Environment]::TickCount / 1000)s $m"; $s; Add-Content $log $s }
function Run($exe, $a, $sec) {   # a Session-0 prompt or hang becomes a logged timeout instead of a stuck RuanBoot
  $o = "$env:TEMP\gpu-run.out"; $e = "$env:TEMP\gpu-run.err"
  $p = Start-Process $exe -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput $o -RedirectStandardError $e
  $null = $p.Handle   # PS 5.1: without a cached handle ExitCode reads empty
  if (-not $p.WaitForExit($sec * 1000)) { $p.Kill(); $null = $p.WaitForExit(5000); L "TIMEOUT after $sec s: $exe $a" }
  (Get-Content $o, $e -ErrorAction SilentlyContinue) | ForEach-Object { L "  | $_" }
  L "exit $($p.ExitCode): $exe $a"
  $p.ExitCode
}
function Nodes { @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid }) }
function Done { if ($Self -and (Test-Path $Self)) { Move-Item $Self "$d\once\done\" -Force; Write-VolumeCache -DriveLetter C } }

L "gpu-arm $Test MaxStep $MaxStep (uptime $([Environment]::TickCount) ms)"
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
if ($k -and $k.GetValue('RuanGpuTest') -eq $Test) { L "REFUSED: $Test was already armed once (RuanGpuTest); not re-arming. Report: 51-gpu-report.ps1"; Done; return }
L "testsigning: $((bcdedit /enum '{current}' | Select-String testsigning) -join ' ')"
foreach ($s in 'Root', 'TrustedPublisher') {
  if (-not (Test-Path "Cert:\LocalMachine\$s\$thumb")) { L "REFUSED: test cert $thumb not in LocalMachine\$s (devcon would prompt in session 0)"; Done; return }
}
foreach ($f in 'ruangpu.sys', 'ruangpu.inf', 'ruangpu.cat', 'gmu_gen70000.bin', 'a710_sqe.fw', 'a710_zap.mbn', 'devcon.exe') {
  if (-not (Test-Path "$g\$f")) { L "REFUSED: $g\$f missing (package not pushed)"; Done; return }
}
Get-FileHash "$g\ruangpu.sys", "$g\ruangpu.cat", "$g\ruangpu.inf" | ForEach-Object { L "sha256 $($_.Hash.Substring(0,16)) $(Split-Path -Leaf $_.Path)" }

$n = @(Nodes)
if ($n.Count -eq 0) {
  L 'installing Root\RuanGpu (INF default Arm=0: the start at install touches no hardware)'
  Run "$g\devcon.exe" "install `"$g\ruangpu.inf`" $hwid" 180 | Out-Null
  $n = @(Nodes)
}
if ($n.Count -ne 1) { L "REFUSED: $($n.Count) Root\RuanGpu devnodes (want exactly 1): $($n.InstanceId -join ', ')"; Done; return }
$id = $n[0].InstanceId
$want = (Select-String -Path "$g\ruangpu.inf" -Pattern 'DriverVer\s*=\s*[^,]+,\s*(\S+)').Matches[0].Groups[1].Value
function Ver { (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_DriverVersion -ErrorAction SilentlyContinue).Data }
if ((Ver) -ne $want) {
  L "driver $(Ver) on $id, package ${want}: updating"
  $rc = @(Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\ruangpu.inf`" /install" 180)[-1]
  if ($rc -eq 3010) { L 'REFUSED: update needs a reboot (old image may still be loaded)'; Done; return }
  if ((Ver) -ne $want) { L "REFUSED: device still has driver $(Ver), want $want"; Done; return }
}
# the image the service loads (INF DirId 13: run from the DriverStore), e.g. \SystemRoot\System32\DriverStore\FileRepository\...\ruangpu.sys
$img = (Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruangpu -ErrorAction SilentlyContinue).ImagePath -replace '^\\\?\?\\', ''
$img = $img -replace '^\\SystemRoot\\', "$env:SystemRoot\" -replace '^(?i)System32\\', "$env:SystemRoot\System32\"
$h1 = (Get-FileHash $img -ErrorAction SilentlyContinue).Hash; $h2 = (Get-FileHash "$g\ruangpu.sys").Hash
if ($h1 -ne $h2) { L "REFUSED: service image $img ($h1) is not the package's ruangpu.sys $h2"; Done; return }
L "service image $img = package sys"
$n = @(Nodes)
L "device $id driver $(Ver) status $($n[0].Status) problem $($n[0].Problem)"
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
if (-not $k) { L "REFUSED: $P missing after install"; Done; return }

# Mark + take the once-script out BEFORE arming: a SoC reset during the run must not lead to a second arm at the next boot.
$k.SetValue('RuanGpuTest', $Test, [Microsoft.Win32.RegistryValueKind]::String); $k.Flush()
Done
L 'marker RuanGpuTest flushed, once-script moved to done\, volume cache flushed'

while ([Environment]::TickCount -lt 150000) { Start-Sleep 5 }   # driver skips armed starts < 120 s after boot (KeQueryInterruptTime)
$k.SetValue('MaxStep', $MaxStep, [Microsoft.Win32.RegistryValueKind]::DWord)
$k.SetValue('Step3Part', $Step3Part, [Microsoft.Win32.RegistryValueKind]::DWord)   # always written: a later test never inherits it
$k.SetValue('Arm', 1, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush()
L "armed: MaxStep $MaxStep Step3Part $Step3Part Arm 1; restarting $id"
Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$id`"" 120 | Out-Null
Start-Sleep 5
L "after: Arm $($k.GetValue('Arm')) MaxStep $($k.GetValue('MaxStep'))"
$ran = ($k.GetValue('Arm') -eq 0)
# The driver clears Arm before its first access, so Arm still 1 = it did not run: disarm, or a later unattended restart would run it.
if ($k.GetValue('Arm') -ne 0) { $k.SetValue('Arm', 0, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush(); L 'run did not happen: disarmed (Arm 0)' }
if ($Revert -and $ran) {
  Start-Sleep 5
  L "revert: restarting $id unarmed (unload reverts what the run turned on; lines 'release: ...')"
  Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$id`"" 120 | Out-Null
  Start-Sleep 5
}
$k.GetValue('RuanGpuStatus') | ForEach-Object { L "  st: $_" }

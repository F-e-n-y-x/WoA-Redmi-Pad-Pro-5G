# wddm-v07.ps1 <self> [GpuMaxStep, default 4] [test name, default v07] [noacpipost] [tool] (SYSTEM, PowerShell 5.1; from once\67-wddm-v07.ps1) -> status\wddm-v07-<time>.txt.
# Needs a FRESH warm boot of out/uefi-gpu-wddm.img (ACPI\RUAN0016) in which ruangpu was NOT armed (gpucore step 3 refuses if the GMU
# already ran). ruanwddm 0.0.0.8 runs the proven ruangpu steps 1..GpuMaxStep (gpucore) inside DxgkDdiStartDevice. Root\RuanGpu is
# disabled (devcon) before the armed start and re-enabled at the end (it then starts unarmed: touches nothing).
$d = 'C:\ProgramData\ruan'; $g = "$d\wddm"; $Test = if ($args[2]) { $args[2] } else { 'v07' }   # v07a: same flow, Class=System driver; GpuMaxStep 0 = no GPU access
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
function OpenP {   # v07 05:06: OpenSubKey returned $null after the driver install re-created the service key -> create + re-open
  # v11 06:40: right after a driver install CreateSubKey throws "The parameter is incorrect" for a while -> retry up to 20 s, then reg.exe
  $script:k = $null
  for ($i = 0; $i -lt 20 -and -not $script:k; $i++) {
    try { $script:k = [Microsoft.Win32.Registry]::LocalMachine.CreateSubKey($P) } catch { Start-Sleep 1 }
  }
  if (-not $script:k) { & reg.exe add "HKLM\$P" /f | Out-Null; $script:k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true) }
  if (-not $script:k) { L "cannot open/create HKLM\$P" } elseif ($i -gt 1) { L "OpenP: key opened after $i tries" }
}
function Pkgs {   # pnputil /enum-drivers blocks for ruanwddm.inf: published name + version
  $o = @(); $cur = @{}
  foreach ($l in (pnputil /enum-drivers)) {
    if ($l -match '^\s*$') { if ($cur.Orig -eq 'ruanwddm.inf') { $o += [pscustomobject]$cur }; $cur = @{}; continue }
    if ($l -match '^[^:]+:\s+(oem\d+\.inf)\s*$') { $cur.Pub = $Matches[1] }
    elseif ($l -match '^[^:]+:\s+(\S+\.inf)\s*$') { $cur.Orig = $Matches[1].ToLower() }
    elseif ($l -match '(\d+\.\d+\.\d+\.\d+)\s*$' -and $cur.Pub -and -not $cur.Ver) { $cur.Ver = $Matches[1] }
  }
  if ($cur.Orig -eq 'ruanwddm.inf') { $o += [pscustomobject]$cur }
  ,$o
}
function Armed($id, $what) {   # one armed restart of $id, then its state + the driver's Status lines
  OpenP; $k = $script:k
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
$Gms = if ($args.Count -ge 2 -and $null -ne $args[1] -and "$($args[1])" -ne '') { [int]$args[1] } else { 4 }   # an explicit 0 must stay 0
L "wddm-$Test GpuMaxStep $Gms"
OpenP
if ($k -and $k.GetValue('RuanWddmTest') -eq $Test) { L "REFUSED: $Test already armed once"; Done $self; return }
foreach ($s in 'Root', 'TrustedPublisher') { if (-not (Test-Path "Cert:\LocalMachine\$s\$thumb")) { L "REFUSED: test cert not in $s"; Done $self; return } }
foreach ($f in 'ruanwddm.sys', 'ruanwddm.inf', 'ruanwddm.cat', 'ruanumd.dll', 'gmu_gen70000.bin', 'a710_sqe.fw', 'a710_zap.mbn', 'devcon.exe') {
  if (-not (Test-Path "$g\$f")) { L "REFUSED: $g\$f missing"; Done $self; return } }
$spmi = @()   # v0.11: SPMI pollers to pause (devcon disable) around the zap start; empty = none running (Start 4 / not installed / RuanSpmiQuiet)
if ($Gms -eq 5) {   # zap: no SPMI traffic during the SCM calls (it reset the SoC on macOS); gpucore uses \Callback\RuanSpmiQuiet or Start 4
  $minCb = @{ ruanbatt = [version]'1.0.0.7'; ruanbuttons = [version]'1.0.0.9' }
  foreach ($sv in 'ruanbatt', 'ruanbuttons') {
    $st = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Services\$sv" -ErrorAction SilentlyContinue).Start
    $nodes = @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.Service -eq $sv -or @((Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_LowerFilters -ErrorAction SilentlyContinue).Data) -contains $sv })   # ruanbuttons is a lower filter under mshidkmdf
    $nver = $null; if ($nodes.Count -ge 1) { try { $nver = [version](Ver $nodes[0].InstanceId) } catch {} }
    L "$sv Start = $st, ver = $nver, devnodes: $(($nodes | ForEach-Object { "$($_.InstanceId) $($_.Status)" }) -join ', ')"
    if ($null -ne $st -and $st -ne 4) {
      if ($nver -and $nver -ge $minCb[$sv]) { L "  $sv $nver supports RuanSpmiQuiet callback: no Start=4/disable needed" }
      elseif ($nodes.Count -lt 1) { L "REFUSED: $sv Start $st but no devnode found to pause"; return }
      else { $spmi += $nodes }
    }
  }
}
$a = Nodes 'ACPI\RUAN0016'
if ($a.Count -ne 1) { L "REFUSED: $($a.Count) ACPI\RUAN0016 devnodes (not booted with out/uefi-gpu-wddm.img?)"; Done $self; return }
$aid = $a[0].InstanceId
$gp = 'HKLM:\SYSTEM\CurrentControlSet\Services\ruangpu\Parameters'
$ga = (Get-ItemProperty $gp -ErrorAction SilentlyContinue).Arm
if ($ga) { L "REFUSED: ruangpu Arm is $ga in this boot (gpucore must be the only GPU owner)"; Done $self; return }
$want = (Select-String -Path "$g\ruanwddm.inf" -Pattern 'DriverVer\s*=\s*[^,]+,\s*(\S+)').Matches[0].Groups[1].Value
$wantCls = (Select-String -Path "$g\ruanwddm.inf" -Pattern '^\s*Class\s*=\s*(\S+)').Matches[0].Groups[1].Value
(Nodes 'Root\RuanGpu') + (Nodes 'Root\RuanWddm') + $a | ForEach-Object { L "  before: $($_.Status) problem $($_.Problem) $($_.InstanceId) driver $(Ver $_.InstanceId)" }
(Pkgs) | ForEach-Object { L "  package before: $($_.Pub) $($_.Ver)" }
$v = "$(Ver $aid)"
$curCls = (Get-PnpDeviceProperty -InstanceId $aid -KeyName DEVPKEY_Device_Class -ErrorAction SilentlyContinue).Data
if ($v -eq $want -and $curCls -eq $wantCls) { L "device already has ${want} (class ${curCls}), no reinstall" }
else {
(Nodes 'Root\RuanWddm') | ForEach-Object { L "removing leftover $($_.InstanceId)"; Run "$env:SystemRoot\System32\pnputil.exe" "/remove-device `"$($_.InstanceId)`"" 120 }
if ($curCls -and $curCls -ne $wantCls) {
  L "class changing '$curCls' -> '$wantCls': removing ACPI devnode + stale packages for clean class install"
  Run "$env:SystemRoot\System32\pnputil.exe" "/remove-device `"$aid`"" 120
  (Pkgs) | ForEach-Object { L "deleting old ruanwddm package $($_.Pub) $($_.Ver)"; Run "$env:SystemRoot\System32\pnputil.exe" "/delete-driver $($_.Pub) /uninstall /force" 120 }
  Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\ruanwddm.inf`" /install" 180
  Run "$env:SystemRoot\System32\pnputil.exe" "/scan-devices" 120
  $a = Nodes 'ACPI\RUAN0016'
  if ($a.Count -ne 1) { L "REFUSED: $($a.Count) ACPI\RUAN0016 devnodes after rescan"; Done $self; return }
  $aid = $a[0].InstanceId
} else {
  Run "$env:SystemRoot\System32\pnputil.exe" "/add-driver `"$g\ruanwddm.inf`"" 180
  # v07 05:06: pnputil /install called the ACPI node "up-to-date" and left 0.0.0.7 on it -> force this INF onto ACPI\RUAN0016
  Run "$g\devcon.exe" "update `"$g\ruanwddm.inf`" ACPI\RUAN0016" 180
}
$v = "$(Ver $aid)"
L "version check: device '$v' package '$want'"
if ($v -ne $want) { L 'restarting the node once'; Run "$env:SystemRoot\System32\pnputil.exe" "/restart-device `"$aid`"" 120; $v = "$(Ver $aid)"; L "version check 2: device '$v'" }
if ($v -ne $want) { L "REFUSED: ACPI node driver '$v', want '$want'"; Done $self; return }
(Pkgs) | Where-Object { $_.Ver -ne $want } | ForEach-Object { L "deleting stale ruanwddm package $($_.Pub) $($_.Ver)"; Run "$env:SystemRoot\System32\pnputil.exe" "/delete-driver $($_.Pub) /uninstall /force" 120 }
}
L "device class $((Get-PnpDeviceProperty -InstanceId $aid -KeyName DEVPKEY_Device_Class -ErrorAction SilentlyContinue).Data), driver key $((Get-PnpDeviceProperty -InstanceId $aid -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data)"
(Pkgs) | ForEach-Object { L "  package after: $($_.Pub) $($_.Ver)" }
OpenP
$img = (Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm).ImagePath -replace '^\\\?\?\\', ''
$img = $img -replace '^\\SystemRoot\\', "$env:SystemRoot\" -replace '^(?i)System32\\', "$env:SystemRoot\System32\"
if ((Get-FileHash $img -ErrorAction SilentlyContinue).Hash -ne (Get-FileHash "$g\ruanwddm.sys").Hash) { L "REFUSED: service image $img is not the package's"; Done $self; return }
foreach ($f in 'gmu_gen70000.bin', 'a710_sqe.fw') {
  $q = "$env:SystemRoot\System32\drivers\ruangpu\$f"
  if ((Get-FileHash $q -ErrorAction SilentlyContinue).Hash -ne (Get-FileHash "$g\$f").Hash) { L "REFUSED: $q missing or not the package's"; Done $self; return } }
OpenP
if (-not $k) { L "REFUSED: no Parameters key"; Done $self; return }
$k.SetValue('RuanWddmTest', $Test, [Microsoft.Win32.RegistryValueKind]::String); $k.Flush()
Done $self
while ([Environment]::TickCount -lt 150000) { Start-Sleep 5 }
$r = Nodes 'Root\RuanGpu'
foreach ($n in $r) { L "disabling $($n.InstanceId) (Root\RuanGpu must not run with gpucore)"; Run "$g\devcon.exe" "disable `"@$($n.InstanceId)`"" 120 }
(Nodes 'Root\RuanGpu') | ForEach-Object { L "  ruangpu devnode now: $($_.Status) problem $($_.Problem)" }
if ($args[3] -eq 'noacpipost') {
  # v0.8a: dxgkrnl DpiFdoDetectPostDevice (public PDB, research/gpu-ruanwddm-plan.md) makes every ACPI-bus adapter the POST device unless
  # Control\GraphicsDrivers\DisableAutoAcpiPostDeivce (sic) is nonzero; a POST device must not be render-only (StartAdapter_PostDeviceIsRenderOnly).
  $gd = 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'
  $has = Select-String -Path "$env:SystemRoot\System32\drivers\dxgkrnl.sys" -Pattern 'DisableAutoAcpiPostDeivce' -Encoding Unicode -Quiet
  L "this dxgkrnl.sys contains DisableAutoAcpiPostDeivce: $has"
  New-ItemProperty $gd -Name DisableAutoAcpiPostDeivce -PropertyType DWord -Value 1 -Force | Out-Null
  L "set $gd\DisableAutoAcpiPostDeivce = $((Get-ItemProperty $gd).DisableAutoAcpiPostDeivce)"
}
OpenP
$k.SetValue('AllowZap', $(if ($Gms -eq 5) { 1 } else { 0 }), [Microsoft.Win32.RegistryValueKind]::DWord)
$k.SetValue('MapWriteTest', 0, [Microsoft.Win32.RegistryValueKind]::DWord)   # v0.8c knob, off: v0.9 checks the GPU's own write
$k.SetValue('RingSubmit', $(if ($args[4] -eq 'tool') { 1 } else { 0 }), [Microsoft.Win32.RegistryValueKind]::DWord)   # v0.9: DMA buffers on the CP ring
$k.SetValue('GpuMaxStep', $Gms, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush()
L "GpuMaxStep now $($k.GetValue('GpuMaxStep'))"
try {
  if ($spmi.Count) {   # v0.11: pause ruanbatt/ruanbuttons for the zap only (D0Exit stops their poll timers; no SPMI writes on that path)
    foreach ($n in $spmi) { L "pausing SPMI poller $($n.InstanceId) ($($n.Service))"; Run "$g\devcon.exe" "disable `"@$($n.InstanceId)`"" 120 }
    $ok = $true
    foreach ($n in $spmi) { $q = @(Get-PnpDevice -InstanceId $n.InstanceId -ErrorAction SilentlyContinue); L "  now: $($q[0].Status) problem $($q[0].Problem)"; if ("$($q[0].Problem)" -ne 'CM_PROB_DISABLED') { $ok = $false } }
    OpenP
    if ($ok) { $k.SetValue('SpmiPaused', 1, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush(); L 'SpmiPaused = 1 (one shot, gpucore clears it)' }
    else { L 'a poller did not disable: SpmiPaused not set, gpucore will refuse step 5 (steps 1-4 still run)' }
  }
  Armed $aid "ACPI GPU0 + gpucore 1..$Gms"
} finally {
  OpenP; if ($k) { $k.SetValue('SpmiPaused', 0, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush() }
  foreach ($n in $spmi) { L "resuming SPMI poller $($n.InstanceId)"; Run "$g\devcon.exe" "enable `"@$($n.InstanceId)`"" 120
    $q = @(Get-PnpDevice -InstanceId $n.InstanceId -ErrorAction SilentlyContinue); L "  now: $($q[0].Status) problem $($q[0].Problem)" }
}
OpenP
$k.SetValue('GpuMaxStep', 0, [Microsoft.Win32.RegistryValueKind]::DWord); $k.SetValue('RingSubmit', 0, [Microsoft.Win32.RegistryValueKind]::DWord); $k.SetValue('AllowZap', 0, [Microsoft.Win32.RegistryValueKind]::DWord); $k.Flush()   # a later restart/boot never re-runs it
if ($args[4] -eq 'tool') {   # v0.8c: user-mode D3DKMT client against the started adapter
  $n = @(Get-PnpDevice -InstanceId $aid)
  if ($n[0].Status -eq 'OK' -and (Test-Path "$g\wddmtest.exe")) {
    L '--- wddmtest.exe (D3DKMT: device, context, 64 KiB allocation, Render, Lock)'
    if (Test-Path "$g\wddmtest2.exe") {   # v0.11: msm escapes (Turnip's sequence) incl. ring wrap, before the dxgkrnl path below
      L '--- wddmtest2.exe (msm over D3DKMTEscape: VERSION, GET_PARAM, BOs, submit, EOP write, boundary checks, ring wrap)'
      Run "$g\wddmtest2.exe" "run" 180
    }
    Run "$g\wddmtest.exe" "run" 60   # Start-Process refuses an empty ArgumentList; the tool ignores its arguments
    OpenP; L '--- Status after wddmtest (driver lines: CreateAllocation / OpenAllocation / paging MAP_APERTURE / Render)'
    @($k.GetValue('Status')) | Select-Object -Skip 0 | ForEach-Object { L "  st3: $_" }
  } else { L "wddmtest skipped: adapter status $($n[0].Status) or exe missing" }
}
L '--- RuanGpuStatus (gpucore lines; after a reset: the last line names the access)'
@($k.GetValue('RuanGpuStatus')) | ForEach-Object { L "  gpu: $_" }
Start-Sleep 10
$n = @(Get-PnpDevice -InstanceId $aid)
L "10 s later: status $($n[0].Status) problem $($n[0].Problem)"
L '--- AddLog (last 14)'
@($k.GetValue('AddLog')) | Select-Object -Last 14 | ForEach-Object { L "  add: $_" }
L '--- Microsoft-Windows-DxgKrnl-Admin (last 8)'
Get-WinEvent -LogName 'Microsoft-Windows-DxgKrnl-Admin' -MaxEvents 8 -ErrorAction SilentlyContinue | ForEach-Object { L "  $($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+', ' ')" }
Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { L "  display: $($_.Status) problem $($_.Problem) $($_.InstanceId) $($_.FriendlyName)" }
Get-CimInstance Win32_VideoController -ErrorAction SilentlyContinue | ForEach-Object { L "  vidctl: $($_.Name) driver $($_.DriverVersion) status $($_.Status)" }
(Get-Counter '\GPU Adapter Memory(*)\Shared Usage' -ErrorAction SilentlyContinue).CounterSamples | ForEach-Object { L "  gpu-mem: $($_.Path) = $($_.CookedValue)" }
L "  dwm: $((Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id)"
foreach ($n in $r) { L "re-enabling $($n.InstanceId) (unarmed: touches nothing)"; Run "$g\devcon.exe" "enable `"@$($n.InstanceId)`"" 120 }

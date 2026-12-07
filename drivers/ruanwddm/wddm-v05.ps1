# wddm-v05.ps1 <self> (SYSTEM, PowerShell 5.1; from once\65-wddm-v05.ps1) -> status\wddm-v05-<time>.txt (+ wddm-v05-procmon-*.csv). No GPU access.
# Needs out/uefi-gpu-wddm.img (ACPI\RUAN0016). v0.4 failed in dxgkrnl AddAdapter with c0000034 (= a missing registry key/value, I).
# 1) dumps the adapter's software key, hardware key and Control\Video entries (and BasicDisplay's for comparison);
# 2) armed start #0 as is, under Process Monitor: the System process's NAME/PATH NOT FOUND registry results name what dxgkrnl looked for;
# 3) armed start #1 with UserModeDriverName/Wow + InstalledDisplayDrivers (placeholder ruanumd.dll) in the software key.
$d = 'C:\ProgramData\ruan'; $g = "$d\wddm"; $Test = 'v05'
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
$umd = Join-Path (Split-Path $img) 'ruanumd.dll'
L "service image $img; placeholder UMD $umd exists: $(Test-Path $umd)"
L '--- registry: our adapter'
Keys $aid | Out-Null; $drv = $script:lastDrv
L '--- registry: Microsoft Basic Display (comparison)'
Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match '^ROOT\\BASICDISPLAY|^ROOT\\BASICRENDER' } | ForEach-Object { Keys $_.InstanceId | Out-Null }
$k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($P, $true)
$k.SetValue('RuanWddmTest', $Test, [Microsoft.Win32.RegistryValueKind]::String); $k.Flush()
Done $self
while ([Environment]::TickCount -lt 150000) { Start-Sleep 5 }
# Process Monitor (Sysinternals, Microsoft-signed) around armed start #0: which registry names does the System process miss?
$pm = "$g\tools\Procmon64a.exe"; $pml = "$g\v05.pml"; $csv = "$g\v05.csv"
if (Test-Path $pm) {
  Remove-Item $pml, $csv -ErrorAction SilentlyContinue
  Start-Process $pm -ArgumentList "/AcceptEula /Quiet /Minimized /BackingFile `"$pml`"" | Out-Null
  Start-Sleep 8
  L 'procmon capture started'
} else { L 'procmon not in the package: start #0 without trace' }
Armed $aid '#0 as is'
if (Test-Path $pm) {
  Run $pm "/Terminate" 60
  Start-Sleep 3
  Run $pm "/AcceptEula /Quiet /OpenLog `"$pml`" /SaveAs `"$csv`"" 300
  if (Test-Path $csv) {
    $hits = Import-Csv $csv | Where-Object { $_.'Process Name' -eq 'System' -and $_.Operation -like 'Reg*' -and $_.Result -match 'NOT FOUND' }
    L "procmon: $(@($hits).Count) System registry NOT FOUND results; distinct paths (max 150):"
    $hits | Select-Object -ExpandProperty Path -Unique | Select-Object -First 150 | ForEach-Object { L "  nf: $_" }
    $hits | Export-Csv "$d\status\wddm-v05-procmon-notfound.csv" -NoTypeInformation
  } else { L 'procmon CSV conversion failed (pml kept in C:\ProgramData\ruan\wddm)' }
}
$n = @(Get-PnpDevice -InstanceId $aid)
if ($n[0].Status -ne 'OK' -and $drv) {
  $sw = "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$drv"
  New-ItemProperty $sw -Name UserModeDriverName -PropertyType MultiString -Value @($umd, $umd, $umd, $umd) -Force | Out-Null
  New-ItemProperty $sw -Name UserModeDriverNameWow -PropertyType MultiString -Value @('ruanumd.dll', 'ruanumd.dll', 'ruanumd.dll', 'ruanumd.dll') -Force | Out-Null
  New-ItemProperty $sw -Name InstalledDisplayDrivers -PropertyType MultiString -Value @('ruanumd') -Force | Out-Null
  L "set UserModeDriverName/Wow + InstalledDisplayDrivers in $sw"
  Armed $aid '#1 with UMD names'
}
L '--- AddLog (last 12)'
@($k.GetValue('AddLog')) | Select-Object -Last 12 | ForEach-Object { L "  add: $_" }
L '--- Microsoft-Windows-DxgKrnl-Admin (last 12)'
Get-WinEvent -LogName 'Microsoft-Windows-DxgKrnl-Admin' -MaxEvents 12 -ErrorAction SilentlyContinue | ForEach-Object { L "  $($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+', ' ')" }
Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { L "  display: $($_.Status) problem $($_.Problem) $($_.InstanceId) $($_.FriendlyName)" }
L "  dwm: $((Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1).Id)"

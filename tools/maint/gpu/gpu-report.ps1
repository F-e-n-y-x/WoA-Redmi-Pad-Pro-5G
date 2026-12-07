# gpu-report.ps1 -Test <id>   READ-ONLY report of the last ruangpu run -> C:\ProgramData\ruan\status\gpu-<id>-report-<time>.txt.
# Never arms, never restarts: safe to run any number of times (also at the boot after a SoC reset).
param([string]$Test)
$d = 'C:\ProgramData\ruan'; $hwid = 'Root\RuanGpu'
$P = 'HKLM:\SYSTEM\CurrentControlSet\Services\ruangpu\Parameters'
if (-not $Test) { $Test = (Get-ItemProperty $P -ErrorAction SilentlyContinue).RuanGpuTest; if (-not $Test) { $Test = 'gpu' } }   # default: the last armed test
$out = "$d\status\gpu-$Test-report-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
& {
  "gpu-report $Test  uptime $([Environment]::TickCount) ms  boot $((Get-CimInstance Win32_OperatingSystem).LastBootUpTime)"
  $v = Get-ItemProperty $P -ErrorAction SilentlyContinue
  if (-not $v) { 'ruangpu Parameters key missing (driver not installed)' }
  else {
    "RuanGpuTest $($v.RuanGpuTest)  MaxStep $($v.MaxStep)  Arm $($v.Arm)"
    '--- RuanGpuStatus (last armed run; after a reset the last line names the access that killed the SoC)'
    $v.RuanGpuStatus
    '--- RuanGpuStatusLast (the run before)'
    $v.RuanGpuStatusLast
  }
  '--- devnodes'
  Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid } | Format-Table -AutoSize Status, Problem, InstanceId, FriendlyName
  Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid } | ForEach-Object {
    "driver version $((Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_DriverVersion).Data)" }
  Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\ruangpu -ErrorAction SilentlyContinue | Format-List Start, ImagePath
  pnputil /enum-drivers | Select-String -Context 1, 5 'ruangpu.inf' | Out-String
  '--- Kernel-Power 41 / BugCheck 1001 (last 3)'
  Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 41, 1001 } -MaxEvents 3 -ErrorAction SilentlyContinue | Format-List TimeCreated, Id, Message
  '--- System log mentioning ruangpu / RuanGpu (last 10)'
  Get-WinEvent -LogName System -MaxEvents 3000 -ErrorAction SilentlyContinue | Where-Object { $_.Message -match 'ruangpu|RuanGpu' } |
    Select-Object -First 10 | Format-List TimeCreated, Id, ProviderName, Message
} *> $out
"report written: $out"

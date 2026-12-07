# gpu-remove.ps1   Rollback: disarm, remove every Root\RuanGpu devnode and every ruangpu.inf package from the driver store.
# Offline alternative (Windows does not boot): maint svc-pending.txt line "ruangpu 4" (service disabled, the driver never loads).
$d = 'C:\ProgramData\ruan'; $g = "$d\gpu"; $hwid = 'Root\RuanGpu'
$out = "$d\status\gpu-remove-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
& {
  reg add HKLM\SYSTEM\CurrentControlSet\Services\ruangpu\Parameters /v Arm /t REG_DWORD /d 0 /f
  Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid } | ForEach-Object {
    "removing $($_.InstanceId)"; pnputil /remove-device "$($_.InstanceId)"
  }
  # published names (oemNN.inf) whose original name is ruangpu.inf
  $pub = $null
  foreach ($l in (pnputil /enum-drivers)) {
    if ($l -match ':\s+(oem\d+\.inf)\s*$') { $pub = $Matches[1] }
    elseif ($pub -and $l -match ':\s+ruangpu\.inf\s*$') { "deleting $pub"; pnputil /delete-driver $pub /uninstall /force; $pub = $null }
  }
  '--- left over (expect nothing)'
  Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid } | Format-Table -AutoSize Status, InstanceId
  pnputil /enum-drivers | Select-String -Context 1, 5 'ruangpu.inf' | Out-String
} *> $out
"remove written: $out"

# wddm-remove.ps1: disarm, remove every Root\RuanWddm / Root\RuanBus / ruanbus-child devnode and every ruanwddm.inf / ruanbus.inf package -> status\wddm-remove-<time>.txt
# Offline (Windows does not boot): maint svc-pending.txt line "ruanwddm 4".
$hwid = 'Root\RuanWddm'; $out = "C:\ProgramData\ruan\status\wddm-remove-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
& {
  reg add HKLM\SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters /v Arm /t REG_DWORD /d 0 /f
  reg delete HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers /v DisableAutoAcpiPostDeivce /f   # v0.8a POST-device override
  Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid -or $_.HardwareID -contains 'RUAN\VEN_5143&DEV_0710' -or $_.HardwareID -contains 'Root\RuanBus' } |
    ForEach-Object { "removing $($_.InstanceId)"; pnputil /remove-device "$($_.InstanceId)" }
  $pub = $null
  foreach ($l in (pnputil /enum-drivers)) {
    if ($l -match ':\s+(oem\d+\.inf)\s*$') { $pub = $Matches[1] }
    elseif ($pub -and $l -match ':\s+(ruanwddm|ruanbus)\.inf\s*$') { "deleting $pub"; pnputil /delete-driver $pub /uninstall /force; $pub = $null }
  }
  '--- left over (expect nothing)'
  pnputil /enum-drivers | Select-String -Context 1, 5 'ruanwddm.inf|ruanbus.inf' | Out-String
} *> $out

# usbprobe-remove.ps1: remove every Root\RuanUsbProbe devnode and every ruanusbprobe.inf package -> status\usbprobe-remove-<time>.txt
$hwid = 'Root\RuanUsbProbe'; $out = "C:\ProgramData\ruan\status\usbprobe-remove-$(Get-Date -Format yyyyMMdd-HHmmss).txt"
& {
  Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains $hwid } | ForEach-Object {
    "removing $($_.InstanceId)"; pnputil /remove-device "$($_.InstanceId)" }
  $pub = $null
  foreach ($l in (pnputil /enum-drivers)) {
    if ($l -match ':\s+(oem\d+\.inf)\s*$') { $pub = $Matches[1] }
    elseif ($pub -and $l -match ':\s+ruanusbprobe\.inf\s*$') { "deleting $pub"; pnputil /delete-driver $pub /uninstall /force; $pub = $null }
  }
  '--- left over (expect nothing)'
  pnputil /enum-drivers | Select-String -Context 1, 5 'ruanusbprobe.inf' | Out-String
} *> $out

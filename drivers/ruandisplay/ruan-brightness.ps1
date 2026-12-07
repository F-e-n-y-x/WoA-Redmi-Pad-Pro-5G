# ruan-brightness.ps1 [-Remove]: root route only (Root\RuanDisplay). monitor.sys creates WmiMonitorBrightness (and so the
# Settings / Quick Settings slider) only for an internal connector or when the monitor's driver key has BrightnessControl=1.
# A root adapter cannot report an internal connector, so set the value on DISPLAY\RUA7435. Run elevated after ruandisplay
# has started once (the monitor must exist), then reboot. research/brightness-native.md
param([switch]$Remove)
$ErrorActionPreference = 'Stop'
$mons = @(Get-PnpDevice -Class Monitor | Where-Object { $_.InstanceId -like 'DISPLAY\RUA7435\*' })
if (-not $mons) { Write-Host 'no DISPLAY\RUA7435 monitor: ruandisplay has not started yet'; exit 1 }
foreach ($m in $mons) {
    $drv = (Get-PnpDeviceProperty -InstanceId $m.InstanceId -KeyName DEVPKEY_Device_Driver).Data
    if (-not $drv) { Write-Host "$($m.InstanceId): no driver key, skipped"; continue }
    $key = "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$drv"
    if ($Remove) { Remove-ItemProperty $key BrightnessControl -ErrorAction SilentlyContinue }
    else { New-ItemProperty $key BrightnessControl -PropertyType DWord -Value 1 -Force | Out-Null }
    Write-Host "$($m.InstanceId) ($drv): BrightnessControl $(if ($Remove) {'removed'} else {'= 1'})"
}
Write-Host 'reboot to apply'

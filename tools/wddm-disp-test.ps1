$ErrorActionPreference = 'Continue'
$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters'
$gd = 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers'

$up = ((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).TotalSeconds
Write-Host ("Uptime: {0:F1}s" -f $up)
if ($up -lt 125) {
    $wait = [int](126 - $up)
    Write-Host "Waiting ${wait}s for >125s boot-loop guard..."
    Start-Sleep -Seconds $wait
}

New-Item -Path $p -Force | Out-Null
Set-ItemProperty -Path $gd -Name DisableAutoAcpiPostDeivce -Type DWord -Value 0
Set-ItemProperty -Path $p -Name Arm -Type DWord -Value 1
Set-ItemProperty -Path $p -Name EnableDisplay -Type DWord -Value 1
Set-ItemProperty -Path $p -Name GpuMaxStep -Type DWord -Value 5
Set-ItemProperty -Path $p -Name AllowZap -Type DWord -Value 1
Set-ItemProperty -Path $p -Name RingSubmit -Type DWord -Value 1

Write-Host "Restarting ACPI\RUAN0016\0 with EnableDisplay=1..."
$pnputil = pnputil /restart-device "ACPI\RUAN0016\0" 2>&1
$pnputil | Out-String | Write-Host

Start-Sleep -Seconds 8

Write-Host "=== Display PnP Devices ==="
Get-PnpDevice -Class Display -EA SilentlyContinue | Select-Object Status, Problem, FriendlyName, InstanceId | Format-Table -AutoSize | Out-String | Write-Host

Write-Host "=== Win32_VideoController ==="
Get-CimInstance Win32_VideoController | Select-Object Name, Status, DriverVersion, AdapterRAM, CurrentHorizontalResolution, CurrentVerticalResolution, CurrentRefreshRate, CurrentBitsPerPixel, VideoModeDescription | Format-List | Out-String | Write-Host

Write-Host "=== Brightness WMI ==="
Get-CimInstance -Namespace root/wmi -ClassName WmiMonitorBrightness -EA SilentlyContinue | Select-Object CurrentBrightness, Levels | Format-List | Out-String | Write-Host

Write-Host "=== DWM Process ==="
$dwm = Get-Process dwm -EA SilentlyContinue
if ($dwm) {
    Write-Host ("dwm PID={0} StartTime={1}" -f $dwm.Id, $dwm.StartTime)
    $mods = $dwm.Modules | Where-Object { $_.ModuleName -match 'ruan|d3d|dxgi|warp' } | Select-Object -ExpandProperty ModuleName
    Write-Host ("dwm modules: {0}" -f ($mods -join ', '))
} else {
    Write-Host "dwm NOT running!"
}

Write-Host "=== Recent Errors (Application/System 2m) ==="
$since = (Get-Date).AddMinutes(-2)
Get-WinEvent -FilterHashtable @{LogName='Application','System'; Level=1,2; StartTime=$since} -MaxEvents 12 -EA SilentlyContinue |
    Select-Object TimeCreated, LogName, Id, ProviderName, Message | Format-List | Out-String | Write-Host

Write-Host "=== ruanwddm Parameters\Status ==="
$st = (Get-ItemProperty -Path $p -Name Status -EA SilentlyContinue).Status
if ($st) { $st | ForEach-Object { Write-Host $_ } }

Write-Host "=== wddmtest.exe vram ==="
$wt = & C:\ProgramData\ruan\wddm\wddmtest.exe vram 2>&1
$wt | Out-String | Write-Host

Write-Host "=== d3d11test.exe ==="
$dt = & C:\ProgramData\ruan\wddm\d3d11test.exe 2>&1
$dt | Out-String | Write-Host

Write-Host "=== GPU PerfMon ==="
Get-Counter '\GPU Adapter Memory(*)\Dedicated Usage','\GPU Engine(*)\Utilization Percentage' -EA SilentlyContinue |
    Select-Object -ExpandProperty CounterSamples | Where-Object { $_.CookedValue -gt 0 } |
    Select-Object InstanceName, Path, CookedValue | Format-Table -AutoSize | Out-String | Write-Host

# v1.0 first Turnip run: ruanwddm v0.11 bring-up with the zap (GpuMaxStep 5, ruanbatt/ruanbuttons Start 4 for this boot), wddmtest2 +
# wddmtest, then Turnip vktest (fill + compute). Restores Start 3 before vktest (a GPU hang needs a reboot). -> status\wddm-v12-*, vktest-*
& C:\ProgramData\ruan\wddm\wddm-v07.ps1 $PSCommandPath 5 v12 noacpipost tool
foreach ($sv in 'ruanbatt', 'ruanbuttons') { Set-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Services\$sv" -Name Start -Value 3 }
Write-VolumeCache -DriveLetter C
& C:\ProgramData\ruan\turnip\run-vktest.ps1 C:\ProgramData\ruan\turnip

# btprobe-run.ps1 (SYSTEM task): install Root\RuanBtProbe, read its 3 s sample log, remove the devnode. Output C:\ruan\btprobe.txt
$g = 'C:\ruan\btprobe'; $out = 'C:\ruan\btprobe.txt'; $P = 'HKLM:\SYSTEM\CurrentControlSet\Services\ruanbtprobe\Parameters'
Remove-Item $out -ErrorAction SilentlyContinue
Remove-ItemProperty $P -Name Log -ErrorAction SilentlyContinue
& "$g\devcon.exe" install "$g\ruanbtprobe.inf" 'Root\RuanBtProbe' *>> $out
Start-Sleep 8
Add-Content $out '--- Log'
Add-Content $out ((Get-ItemProperty $P -ErrorAction SilentlyContinue).Log)
Get-PnpDevice | Where-Object { $_.HardwareID -contains 'Root\RuanBtProbe' } | ForEach-Object { pnputil /remove-device "$($_.InstanceId)" *>> $out }
Add-Content $out 'DONE'

# btdbg.ps1 (SYSTEM task): capture kernel debug output while restarting the BT transport device. Output C:\ruan\btdbg.txt
$out = 'C:\ruan\btdbg.txt'; $log = 'C:\ruan\btdbg-raw.txt'; Remove-Item $out, $log -ErrorAction SilentlyContinue
& C:\ruan\btprobe\btdbg-pre.ps1 *>> $out
$id = (Get-PnpDevice | Where-Object { $_.InstanceId -like 'ACPI\QCOM0A6B\*' }).InstanceId
$p = Start-Process 'C:\ruan\btprobe\dbgviewcli64a.exe' -ArgumentList '--accepteula','-k','-v','--no-win32','-l',$log,'--duration','45' -NoNewWindow -PassThru -RedirectStandardOutput 'C:\ruan\btdbg-stdout.txt'
Start-Sleep 4
Add-Content $out "restart $id"
pnputil /disable-device "$id" *>> $out; Start-Sleep 3; Add-Content $out "--- btlog after disable"; Get-Content C:\Data\ProgramData\btlog.log -ErrorAction SilentlyContinue | Select-Object -Last 200 | Add-Content $out; pnputil /enable-device "$id" *>> $out
Start-Sleep 25
Add-Content $out (Get-PnpDevice -InstanceId $id | Format-List Status,Problem | Out-String)
$p.WaitForExit(30000) | Out-Null; if (-not $p.HasExited) { $p.Kill() }
Add-Content $out '--- raw'
Get-Content $log, 'C:\ruan\btdbg-stdout.txt' -ErrorAction SilentlyContinue | Select-Object -First 400 | Add-Content $out
Add-Content $out "--- btlog.log"; Get-Content C:\Data\ProgramData\btlog.log -ErrorAction SilentlyContinue | Select-Object -First 300 | Add-Content $out
Add-Content $out "DONE"

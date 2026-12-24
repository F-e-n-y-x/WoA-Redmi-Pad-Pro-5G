# qcuart-wpp.ps1 (SYSTEM task): WPP capture of qcuart7280 (control GUID ce22e47e-...) while BTH0 is disabled/enabled. Output C:\ruan\qcuart-wpp.txt
$out = 'C:\ruan\qcuart-wpp.txt'; $etl = 'C:\ruan\qcuart.etl'; Remove-Item $out, $etl, C:\ruan\qcuart-fmt.txt -ErrorAction SilentlyContinue
$id = (Get-PnpDevice | Where-Object { $_.InstanceId -like 'ACPI\QCOM0A6B\*' }).InstanceId
logman stop qcuartwpp -ets *> $null
logman create trace qcuartwpp -p '{ce22e47e-2675-49c8-9d20-790bdaca429b}' 0xffffffff 0xff -o $etl -ets *>> $out
pnputil /disable-device "$id" *>> $out; Start-Sleep 2; pnputil /enable-device "$id" *>> $out; Start-Sleep 8
logman stop qcuartwpp -ets *>> $out
& C:\ruan\btprobe\tracefmt.exe $etl -o C:\ruan\qcuart-fmt.txt -nosummary *>> $out
Add-Content $out '--- fmt'
Get-Content C:\ruan\qcuart-fmt.txt -ErrorAction SilentlyContinue | Select-Object -First 300 | Add-Content $out
Add-Content $out (Get-PnpDevice -InstanceId $id | Format-List Status,Problem | Out-String)
Add-Content $out 'DONE'

Get-PnpDevice | Where-Object { $_.InstanceId -match 'QCOM0A16|QCOM0A6B|VEN_QCOM&DEV_0A16|VEN_QCOM&DEV_0A6B|QCA_SHB|BTH' -or $_.Class -eq 'Bluetooth' } | Format-Table -AutoSize Status,Class,FriendlyName,InstanceId | Out-String -Width 220
pnputil /enum-drivers | Select-String -Context 0,6 'qcuart|qcbtfm|qcbtadd' | Out-String -Width 220

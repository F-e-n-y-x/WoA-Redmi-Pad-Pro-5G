$q = 'HKLM:\SYSTEM\CurrentControlSet\Services\qcbtuart\parameters'
New-Item -Force $q | Out-Null
foreach ($n in 'DebugLevel','DebugFlags') { Set-ItemProperty $q -Name $n -Value -1 -Type DWord }
foreach ($n in 'BtLogEnabled','FWLogEnabled','HCIDumpEnabled') { Set-ItemProperty $q -Name $n -Value 1 -Type DWord }
$s = 'HKLM:\SYSTEM\CurrentControlSet\Services\QcBluetooth\Parameters'
New-Item -Force $s | Out-Null
foreach ($n in 'DebugLevel','DebugFlags') { Set-ItemProperty $s -Name $n -Value -1 -Type DWord }
Set-ItemProperty $s -Name BtLogEnabled -Value 1 -Type DWord

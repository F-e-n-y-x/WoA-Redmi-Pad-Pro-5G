Get-WinEvent -FilterHashtable @{LogName='System'; Id=41,1001,6008,1074} -MaxEvents 8 -ErrorAction SilentlyContinue | ForEach-Object {
  $m = ($_.Message -replace '\s+',' '); if ($m.Length -gt 220) { $m = $m.Substring(0,220) }
  '{0:MM-dd HH:mm:ss} {1} {2}' -f $_.TimeCreated, $_.Id, $m }
Get-ChildItem C:\Windows\Minidump -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 3 | ForEach-Object { 'minidump {0} {1:MM-dd HH:mm}' -f $_.Name, $_.LastWriteTime }
Get-PnpDevice | Where-Object InstanceId -like '*RUAN0AD7*' | ForEach-Object { 'ipab {0} {1}' -f $_.Status, ($_ | Get-PnpDeviceProperty DEVPKEY_Device_DriverVersion).Data }
Get-PnpDevice | Where-Object InstanceId -like 'IPAB*' | ForEach-Object { 'cell {0} {1}' -f $_.Status, $_.InstanceId }

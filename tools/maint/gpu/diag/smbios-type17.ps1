$r = (Get-CimInstance -Namespace root\wmi -ClassName MSSmBios_RawSMBiosTables).SMBiosData
$i = 0
while ($i -lt $r.Length) {
  $t = $r[$i]; $len = $r[$i+1]
  if ($t -eq 17) { "type17 len $len hex: " + (($r[$i..($i+$len-1)] | % { '{0:x2}' -f $_ }) -join ' ') }
  $j = $i + $len; $s = ''
  while (-not ($r[$j] -eq 0 -and $r[$j+1] -eq 0)) { $s += [char]$r[$j]; $j++ }
  if ($t -eq 17) { "strings: " + ($s -replace "`0", ' | ') }
  $i = $j + 2; if ($t -eq 127) { break }
}
Get-CimInstance Win32_PhysicalMemory | fl Manufacturer, PartNumber, FormFactor, SMBIOSMemoryType, DeviceLocator, BankLabel

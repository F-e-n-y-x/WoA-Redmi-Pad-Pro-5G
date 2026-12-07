Get-CimInstance Win32_PhysicalMemory | % { "mem: speed $($_.Speed) configured $($_.ConfiguredClockSpeed) type $($_.SMBIOSMemoryType) cap $($_.Capacity) $($_.Manufacturer)" }
"boot $((Get-CimInstance Win32_OperatingSystem).LastBootUpTime) tick $([Environment]::TickCount/1000)"
Get-PnpDevice -PresentOnly | ? { $_.Status -ne 'OK' } | % { "notok: $($_.Status) $($_.InstanceId) $($_.FriendlyName)" }

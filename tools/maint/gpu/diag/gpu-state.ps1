"boot: $((Get-CimInstance Win32_OperatingSystem).LastBootUpTime)"
dir C:\Windows\Minidump -EA 0 | sort LastWriteTime | select -Last 3 | % { "dump $($_.Name) $($_.LastWriteTime) $($_.Length)" }
Get-WinEvent -FilterHashtable @{LogName='System'; Id=1001,41,6008,1074} -MaxEvents 6 -EA 0 | % { "$($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+',' ')".Substring(0,[Math]::Min(300,"$($_.TimeCreated) id $($_.Id) $($_.Message -replace '\s+',' ')".Length)) }
$k='HKLM:\SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters'; $i=Get-ItemProperty $k; "RuanWddmTest $($i.RuanWddmTest) Arm $($i.Arm) GpuMaxStep $($i.GpuMaxStep) AllowZap $($i.AllowZap) SpmiPaused $($i.SpmiPaused)"
@($i.RuanGpuStatus) | select -Last 25 | % { "gpu: $_" }
@($i.Status) | select -Last 25 | % { "st: $_" }
dir C:\ProgramData\ruan\status | sort LastWriteTime | select -Last 4 | % { "$($_.Name) $($_.LastWriteTime) $($_.Length)" }

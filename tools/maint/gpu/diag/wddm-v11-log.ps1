dir C:\ProgramData\ruan\status | sort LastWriteTime | select -Last 3 | % { "$($_.Name) $($_.LastWriteTime)" }
$f = dir C:\ProgramData\ruan\status\wddm-v11-* | sort LastWriteTime | select -Last 1; "== $($f.Name)"; Get-Content $f.FullName | ? { $_ -notmatch '^\S+s   \|\s*$' }
"tick $([Environment]::TickCount/1000)"; Get-Process powershell -EA 0 | % { "ps $($_.Id) $($_.StartTime)" }

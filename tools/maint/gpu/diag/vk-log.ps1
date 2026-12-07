$v = dir C:\ProgramData\ruan\status\vktest-* -EA 0 | sort LastWriteTime | select -Last 1
if ($v) { "== $($v.Name)"; Get-Content $v.FullName }
$w = dir C:\ProgramData\ruan\status\wddm-v12-* -EA 0 | sort LastWriteTime | select -Last 1
if ($w) { "== $($w.Name)"; Get-Content $w.FullName | Select-String 'REFUSED|PASS|FAIL|step 5|trust_cntl 0|10 s later' | % { $_.Line } }
"tick $([Environment]::TickCount/1000)"

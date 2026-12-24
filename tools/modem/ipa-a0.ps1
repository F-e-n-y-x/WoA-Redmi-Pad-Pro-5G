# ipa-a0.ps1 (runs ON the tablet, survives Wi-Fi blips): publish the AP IPA QMI service, then boot MPSS, log what the
# modem sends. Output: C:\ruan\ipa-a0.txt
$out = 'C:\ruan\ipa-a0.txt'; Remove-Item $out -ErrorAction SilentlyContinue
$p = Start-Process -FilePath 'C:\ruan\m2\qmi_probe.exe' -ArgumentList 'ipasvc','150' -RedirectStandardOutput 'C:\ruan\ipa-a0-probe.txt' -NoNewWindow -PassThru
Start-Sleep 10
& powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\mpss-start.ps1
$p.WaitForExit(170000) | Out-Null
Get-Content C:\ruan\ipa-a0-probe.txt | Where-Object { $_ -match 'svc 0x31|qbind|from node|->' } | Set-Content $out
Add-Content $out (& C:\ruan\ipab6\ruan_diag.exe | Select-String '435|Crash421' | ForEach-Object { $_.Line })
Add-Content $out 'DONE'

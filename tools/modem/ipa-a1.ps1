# ipa-a1.ps1 (runs ON the tablet as onlogon task RuanIpaA1): publish the AP IPA QMI service, boot MPSS, answer
# INDICATION_REGISTER with INIT_DRIVER (M = 0) + INIT_COMPLETE, then activate Airtel (slot 1) and watch for the
# ipa_sio assert for 4 min. Output: C:\ruan\ipa-a1.txt
$out = 'C:\ruan\ipa-a1.txt'; Remove-Item $out -ErrorAction SilentlyContinue
function diag { & C:\ruan\ipab6\ruan_diag.exe | Select-String '435|Crash421' | ForEach-Object { "$(Get-Date -f HH:mm:ss) $($_.Line)" } }
$p = Start-Process -FilePath 'C:\ruan\m2\qmi_probe.exe' -ArgumentList 'ipasvc','420','init' -RedirectStandardOutput 'C:\ruan\ipa-a1-probe.txt' -NoNewWindow -PassThru
Start-Sleep 10
& powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\mpss-start.ps1
Start-Sleep 90
Add-Content $out (diag)
Add-Content $out '--- provision Airtel'
Add-Content $out (& C:\ruan\m2\qmi_probe.exe provision 2>&1 | Select-String 'Provision|result|slot' | ForEach-Object { $_.Line })
foreach ($i in 1..12) { Start-Sleep 20; Add-Content $out (diag) }
Add-Content $out '--- sysinfo'
Add-Content $out (& C:\ruan\m2\qmi_probe.exe sysinfo 2>&1 | Select-String 'service|PLMN|reject|result' | ForEach-Object { $_.Line })
$p.WaitForExit(200000) | Out-Null
Add-Content $out '--- ipasvc'
Add-Content $out (Get-Content C:\ruan\ipa-a1-probe.txt | Where-Object { $_ -notmatch 'value hidden' })
Add-Content $out 'DONE'

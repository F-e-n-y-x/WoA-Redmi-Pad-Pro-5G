# uim-early.ps1 (one-shot task, same boot, RuanMpssBoot disabled): boot MPSS, read UIM config/slots as soon as UIM is
# on QRTR (before the ipa_sio assert window), optionally deactivate card 1 (Airtel), then watch health 4 min.
# Arg: 'deprov' to deactivate primary GW. Output: C:\ruan\uim-early.txt
param([string]$mode = '')
$out = 'C:\ruan\uim-early.txt'; Remove-Item $out -ErrorAction SilentlyContinue
function diag { & C:\ruan\ipab6\ruan_diag.exe | Select-String '435|Crash421' | ForEach-Object { "$(Get-Date -f HH:mm:ss.fff) $($_.Line)" } }
& powershell -NoProfile -ExecutionPolicy Bypass -File C:\ruan\ipab8\mpss-start.ps1
Add-Content $out "$(Get-Date -f HH:mm:ss.fff) IOCTL done"
foreach ($i in 1..60) {
  $c = & C:\ruan\m2\qmi_probe.exe uimcfg 2>&1
  if ($c -match 'UIM \(svc') { break }; Start-Sleep -Milliseconds 500 }
Add-Content $out "$(Get-Date -f HH:mm:ss.fff) UIM up"
if ($mode -eq 'deprov') { Add-Content $out (& C:\ruan\m2\qmi_probe.exe deprovision 0 2>&1 | Select-String 'deactivate|result' | ForEach-Object { "$(Get-Date -f HH:mm:ss.fff) $($_.Line)" }) }
Add-Content $out ($c | Select-String 'TLV|result' | ForEach-Object { $_.Line })
Add-Content $out (& C:\ruan\m2\qmi_probe.exe slots 2>&1 | Select-String 'slot|result' | ForEach-Object { $_.Line })
foreach ($i in 1..12) { Start-Sleep 20; Add-Content $out (diag) }
Add-Content $out (& C:\ruan\m2\qmi_probe.exe sysinfo 2>&1 | Select-String 'service|PLMN' | ForEach-Object { $_.Line })
Add-Content $out 'DONE'

# RuanBoot (runs as SYSTEM at every boot, service created offline by maint.sh). Mailbox for the single-cable workflow:
# 1) runs C:\ProgramData\ruan\once\*.ps1 (name order), output to once\<name>.out, then moves each to once\done\
# 2) after 120 s writes a status snapshot C:\ProgramData\ruan\status\<time>.txt (read back over the UEFI maintenance disk)
$d = 'C:\ProgramData\ruan'
New-Item -ItemType Directory -Force "$d\once\done", "$d\status" | Out-Null
function L($m) { Add-Content "$d\boot.log" "$(Get-Date -Format s) $m" }
L 'ruanboot start'
foreach ($f in Get-ChildItem "$d\once\*.ps1" | Sort-Object Name) {
  L "run $($f.Name)"
  try { & $f.FullName *>> "$d\once\$($f.BaseName).out" } catch { L "error $($f.Name): $_" }
  Move-Item $f.FullName "$d\once\done\" -Force
}
Start-Sleep 120
$s = "$d\status\$(Get-Date -Format yyyyMMdd-HHmmss).txt"
& {
  Get-Date; (Get-CimInstance Win32_OperatingSystem).LastBootUpTime
  Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match 'QCOM|WPSS' -or $_.Class -eq 'Net' } | Format-Table -AutoSize Status, Problem, InstanceId, FriendlyName
  Get-NetAdapter | Format-Table -AutoSize Name, InterfaceDescription, Status, MacAddress
  netsh wlan show interfaces; netsh wlan show networks mode=bssid
  Get-NetIPAddress -AddressFamily IPv4 | Format-Table -AutoSize InterfaceAlias, IPAddress
  Get-WinEvent -FilterHashtable @{ LogName = 'System'; Id = 41, 1001 } -MaxEvents 4 -ErrorAction SilentlyContinue | Format-List TimeCreated, Id, Message
  pnputil /enum-drivers | Select-String -Context 1, 5 'qc' | Select-String 'Original|Version'
} *> $s
logman stop RuanSub -ets *> $null
L "status $s"
# reboot.flag = N: test cycles. After the status, N-1 and restart (the UEFI PMIC mark sends a restart to fastboot).
$f = "$d\reboot.flag"
if (Test-Path $f) {
  $n = [int](Get-Content $f -Raw)
  if ($n -gt 1) { Set-Content $f ($n - 1) } else { Remove-Item $f -Force }
  if ($n -gt 0) { L "reboot.flag $n -> restart"; shutdown /r /t 5 /c ruanboot }
}

# Startup task (SYSTEM): make the EFS disk writable, then boot MPSS (ruanipab DeferMpssBoot = 1).
# SanPolicy OfflineAll re-marks the disk read-only on every boot; MPSS must be able to write modemst1/2.
$log = 'C:\ruan\mpss-start.log'
function L($m) { Add-Content $log ('{0:HH:mm:ss.fff} {1}' -f (Get-Date), $m) }
L '--- start'
$efs = 'ebbeadaf-22c9-e33b-8f5d-0e81686a68cb'     # modemst1 GPT type
$disk = $null
for ($i = 0; $i -lt 60 -and -not $disk; $i++) {
  $p = Get-Partition -ErrorAction SilentlyContinue | Where-Object { ($_.GptType -replace '[{}]','') -eq $efs } | Select-Object -First 1
  if ($p) { $disk = $p.DiskNumber } else { Start-Sleep 1 } }
if ($null -eq $disk) { L 'EFS disk not found; booting MPSS anyway (read-only EFS)' }
else {
  Set-Disk -Number $disk -IsOffline $false -ErrorAction SilentlyContinue
  Set-Disk -Number $disk -IsReadOnly $false -ErrorAction SilentlyContinue
  $d = Get-Disk -Number $disk; L ("EFS disk {0}: IsOffline={1} IsReadOnly={2}" -f $disk, $d.IsOffline, $d.IsReadOnly) }
L ((& 'C:\ruan\ipab8\ruan_mpss_boot.exe') -join ' ')

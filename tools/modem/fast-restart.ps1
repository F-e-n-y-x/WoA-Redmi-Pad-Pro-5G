# Fast Restart: flush registry hives and all volumes, then reset straight to fastboot (ruanipab IOCTL_RUAN_FASTBOOT_RESET).
# Skips the Windows shutdown that hangs 15-30 min on the Qualcomm subsystem drivers (bugcheck 0xA0/0xF0).
Write-Host 'Fast Restart: saving everything...'
foreach ($h in 'SYSTEM','SOFTWARE','SAM','SECURITY') { try { $k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($h, $false); if ($k) { $k.Flush(); $k.Close() } } catch {} }
try { $k = [Microsoft.Win32.Registry]::CurrentUser; $k.Flush() } catch {}
Get-Volume | Where-Object { $_.DriveLetter } | ForEach-Object {
  try { $v = New-Object System.IO.FileStream("\\.\$($_.DriveLetter):", 'Open', 'ReadWrite', 'ReadWrite'); $v.Flush($true); $v.Close() } catch {} }
Start-Sleep -Seconds 2
& 'C:\ruan\ruan_reboot.exe'

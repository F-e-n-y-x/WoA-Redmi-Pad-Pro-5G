# 1) ruanipab loads from a fixed path, so updates = copy file + fast reset (no PnP reinstall / full restart).
# 2) Desktop "Fast Restart" shortcut for the user. Run as admin.
$src = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\ruanipab').ImagePath
"old ImagePath: $src"
$sys = $src -replace '^\\SystemRoot', $env:SystemRoot
Copy-Item -Force $sys "$env:SystemRoot\System32\drivers\ruanipab.sys"
Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\ruanipab' -Name ImagePath -Value '\SystemRoot\System32\drivers\ruanipab.sys'
"new ImagePath: " + (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\ruanipab').ImagePath
Copy-Item -Force C:\ruan\ipab8\ruan_reboot.exe C:\ruan\ruan_reboot.exe
Copy-Item -Force C:\ruan\fast-restart.ps1 C:\ruan\fast-restart.ps1 -ErrorAction SilentlyContinue
$ws = New-Object -ComObject WScript.Shell
$lnk = $ws.CreateShortcut("C:\Users\Public\Desktop\Fast Restart.lnk")
$lnk.TargetPath = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
$lnk.Arguments = '-NoProfile -ExecutionPolicy Bypass -File C:\ruan\fast-restart.ps1'
$lnk.IconLocation = "$env:SystemRoot\System32\shell32.dll,238"
$lnk.Save()
$b = [System.IO.File]::ReadAllBytes("C:\Users\Public\Desktop\Fast Restart.lnk"); $b[0x15] = $b[0x15] -bor 0x20; [System.IO.File]::WriteAllBytes("C:\Users\Public\Desktop\Fast Restart.lnk", $b)   # run as administrator
'shortcut: C:\Users\Public\Desktop\Fast Restart.lnk'

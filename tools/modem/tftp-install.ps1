# Expand the MPSS TFTP tree (Android /vendor/rfs/msm/mpss layout) into QcTftpKmdf's root.
$root = "$env:SystemRoot\System32\drivers\DriverData\Qualcomm\TFTP"   # kernel \DriverData = System32\drivers\DriverData
New-Item -ItemType Directory -Force $root | Out-Null
Expand-Archive -Force C:\ruan\tftp-mpss.zip -DestinationPath $root
$n = (Get-ChildItem "$root\rfs\msm\mpss\readonly\firmware\image\modem_pr" -Recurse -File).Count
"modem_pr files: $n"
$v = New-Object System.IO.FileStream("\\.\C:", 'Open', 'ReadWrite', 'ReadWrite'); $v.Flush($true); $v.Close()

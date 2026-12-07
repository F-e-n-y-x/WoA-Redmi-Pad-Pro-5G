# Run on the tablet (elevated, over SSH) before the next cold Wi-Fi boot: install qcwlan 1.0.4056.4401 (fw version check off,
# ETW debug level 8) and arm the RuanSub boot autologger with qcsubsys WPP + qcwlan ETW providers (wifi-port.md 15, 19).
param([string]$Pkg = 'C:\ProgramData\ruan\qcwlan4401')
pnputil /add-driver "$Pkg\qcwlan7280.inf" /install
$a = 'HKLM\SYSTEM\CurrentControlSet\Control\WMI\Autologger\RuanSub'
reg add $a /v Start /t REG_DWORD /d 1 /f | Out-Null
reg add $a /v Guid /t REG_SZ /d '{5FEAED36-B360-4275-BCD4-42BB21EFDF2F}' /f | Out-Null
reg add $a /v FileName /t REG_SZ /d 'C:\ProgramData\ruan\wifiboot.etl' /f | Out-Null
reg add $a /v BufferSize /t REG_DWORD /d 16 /f | Out-Null
reg add $a /v FlushTimer /t REG_DWORD /d 1 /f | Out-Null
reg add $a /v MaxFileSize /t REG_DWORD /d 32 /f | Out-Null
reg add $a /v LogFileMode /t REG_DWORD /d 0x1202 /f | Out-Null
foreach ($g in '{8601DCB7-CA1A-48B7-91B4-E113B7D2A655}','{A77E292C-44CF-4821-907A-93AC09231A2D}','{BB6F5B93-635C-47BE-816F-E895E77064A8}','{57E95397-C84E-4F53-9473-56207AAA5938}') {
  reg add "$a\$g" /v Enabled /t REG_DWORD /d 1 /f | Out-Null
  reg add "$a\$g" /v EnableLevel /t REG_DWORD /d 0xff /f | Out-Null
  reg add "$a\$g" /v EnableFlags /t REG_DWORD /d 0xffffffff /f | Out-Null
  reg add "$a\$g" /v MatchAnyKeyword /t REG_QWORD /d 0xffffffffffffffff /f | Out-Null
}
reg query $a /s | Select-String 'FileName|\{'
pnputil /enum-drivers | Select-String -Context 1,5 'qcwlan7280.inf' | Select-String 'Published|Version'

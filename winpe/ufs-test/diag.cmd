@echo off
setlocal enabledelayedexpansion
color 1F
echo == RUAN UFS TEST == & ver
echo [W] wpeinit !time! & wpeinit & echo [W] rc=!errorlevel! !time!
timeout /t 10 /nobreak >nul
echo [D] devices !time!
pnputil /enum-devices > X:\all.txt 2>&1
type X:\all.txt | findstr /i "QCOM24A5 CC_0109 UFS Disk SCSI Storage"
echo [D] problem devices:
pnputil /enum-devices /problem > X:\prob.txt 2>&1
type X:\prob.txt | findstr /i "Instance Description Problem Status"
echo [K] diskpart list disk !time!
echo list disk > X:\dp.txt
diskpart /s X:\dp.txt
echo [K] done !time!
for /l %%i in (1,1,36) do (echo end %%i !time! & timeout /t 5 /nobreak >nul)

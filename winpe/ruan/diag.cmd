@echo off
setlocal enabledelayedexpansion
color 1F
echo == RUAN WINPE BISECT 2 == & ver
for /l %%i in (1,1,4) do (echo pre %%i !time! & timeout /t 5 /nobreak >nul)
echo [W] wpeinit !time! & wpeinit & echo [W] rc=!errorlevel! !time!
for /l %%i in (1,1,4) do (echo mid %%i !time! & timeout /t 5 /nobreak >nul)
echo [P] pnputil problem !time!
pnputil /enum-devices /problem > X:\prob.txt 2>&1
echo [P] rc=!errorlevel! !time!
for /f %%c in ('type X:\prob.txt ^| find /c "Instance ID"') do echo [P] problem devices: %%c
for /l %%i in (1,1,6) do (echo post %%i !time! & timeout /t 5 /nobreak >nul)
type X:\prob.txt | findstr /i "Description Problem"
for /l %%i in (1,1,40) do (echo end %%i !time! & timeout /t 5 /nobreak >nul)

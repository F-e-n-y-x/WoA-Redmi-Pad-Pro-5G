@echo off
rem Windows runs this as SYSTEM after OOBE (account "ruan" exists), before the first logon.
call C:\ProgramData\ruan\ruan-setup.cmd complete

(Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0003\0\Device Parameters').RuanButtonsStatus
Get-Process RuanControl -EA 0 | % { "app pid $($_.Id) session $($_.SessionId) ver $($_.MainModule.FileVersionInfo.FileVersion)" }
Get-Content C:\ProgramData\ruan\ruancontrol-errors.txt -Tail 3 -EA 0

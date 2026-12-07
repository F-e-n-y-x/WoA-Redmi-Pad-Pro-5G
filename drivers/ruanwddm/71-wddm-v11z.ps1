# ruanwddm v0.11 with the zap: devcon cannot disable ACPI\RUAN0002/0003 ("Disable failed"), so ruanbatt + ruanbuttons are set to Start 4
# before this boot (proven v0.10 route); restores Start 3 at the end (active from the next boot). -> status\wddm-v11z-*.txt
& C:\ProgramData\ruan\wddm\wddm-v07.ps1 $PSCommandPath 5 v11z noacpipost tool
foreach ($sv in 'ruanbatt', 'ruanbuttons') { Set-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Services\$sv" -Name Start -Value 3 }

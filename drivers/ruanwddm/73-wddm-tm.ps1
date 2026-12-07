# TM-A + TM-B + SPMI-quiet test: Display class + DXCoreAttributes + WDDM 2.0 physical mode + RuanSpmiQuiet callback (Start=3)
# -> status\wddm-tm1-*.txt, then Turnip vktest -> status\vktest-*.txt
& C:\ProgramData\ruan\wddm\wddm-v07.ps1 $PSCommandPath 5 tm1 noacpipost tool
& C:\ProgramData\ruan\turnip\run-vktest.ps1 C:\ProgramData\ruan\turnip

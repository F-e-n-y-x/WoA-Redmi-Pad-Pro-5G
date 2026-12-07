# G2a (windows/GPU-STATE.md): ruangpu 1.0.0.3 MaxStep=3 Step3Part=1: steps 1-2 as G1, then GMU firmware (TCM + DDR via SMMU stream 5),
# cold boot to FW_INIT 0x100, PDC/RSC, HFI ready. No rail votes, GX stays off. Not reversible in-boot: reboot powers it off.
& C:\ProgramData\ruan\gpu\gpu-arm.ps1 -Test g2a -MaxStep 3 -Step3Part 1 -Self $PSCommandPath

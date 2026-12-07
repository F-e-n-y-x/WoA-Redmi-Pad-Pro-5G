# G2b (windows/GPU-STATE.md), only after G2a passed, in a fresh boot: MaxStep=3 full: G2a + cmd-db rail votes, HFI PERF/BW tables,
# CORE_FW_START, GX_BW_PERF_VOTE, OOB GPU SET, HFI START, SPTPRAC -> GX on (734 MHz NOM corner), RBBM read. Reboot powers it off.
& C:\ProgramData\ruan\gpu\gpu-arm.ps1 -Test g2b -MaxStep 3 -Step3Part 0 -Self $PSCommandPath

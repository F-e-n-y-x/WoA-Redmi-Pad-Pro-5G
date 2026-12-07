# G1 (windows/GPU-STATE.md): ruangpu 1.0.0.2 MaxStep=2 (CX GDSC, GPU-CC clocks, GPLL0 votes, GMU/hub RCGs, GMU branches, read-only
# GMU + SMMU survey), one armed run, then an unarmed restart so the unload revert runs logged. Needs the package in C:\ProgramData\ruan\gpu.
& C:\ProgramData\ruan\gpu\gpu-arm.ps1 -Test g1 -MaxStep 2 -Revert -Self $PSCommandPath

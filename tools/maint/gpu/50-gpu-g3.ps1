# G3 (windows/GPU-STATE.md) = the Route W go/no-go, after G2b passed, in its own fresh COLD boot: ruangpu 1.0.0.3 MaxStep=4: steps 1-3
# (GX on) + gen7 hw_init, SMMU stream 0 (bank 2), SQE, ring, ME_INIT, CP_NOP + CP_MEM_WRITE 0xC0FFEE01 read back by the CPU. No zap.
& C:\ProgramData\ruan\gpu\gpu-arm.ps1 -Test g3 -MaxStep 4 -Step3Part 0 -Self $PSCommandPath

# ruanwddm v0.8b (research/gpu-ruanwddm-plan.md): FRESH warm boot of out/uefi-gpu-wddm.img; driver 0.0.1.1 runs gpucore 1..4, then the 64 MiB
# aperture on SMMU bank 2 + its KMD-only self-test (map/CP write/unmap+TLB) -> status\wddm-v08b-*.txt
& C:\ProgramData\ruan\wddm\wddm-v07.ps1 $PSCommandPath 4 v08b noacpipost

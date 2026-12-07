# ruanwddm v0.10 (research/gpu-ruanwddm-plan.md): ZAP. Prereq: ruanbatt + ruanbuttons Start=4, then a FRESH warm boot of out/uefi-gpu-wddm.img.
# Driver 0.0.4.0 runs gpucore steps 1-5 (step 5 = SCM PAS 13 + CP_SET_SECURE_MODE 0, macOS rbu62b), aperture, ring, wddmtest -> status\wddm-v10-*.txt
& C:\ProgramData\ruan\wddm\wddm-v07.ps1 $PSCommandPath 5 v10 noacpipost tool

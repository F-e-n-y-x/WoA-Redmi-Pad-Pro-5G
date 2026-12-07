# ruanwddm v0.11 (research/gpu-ruanwddm-plan.md): msm escapes + ring wrap. Fresh warm boot of out/uefi-gpu-wddm.img; ruanbatt/ruanbuttons
# may stay at Start 3: the script pauses their devnodes (devcon disable) only around the armed start (zap) and re-enables them.
# Driver 0.0.5.0: gpucore steps 1-5 (zap), aperture + BO window, KGSL ring framing + EOP fences, wddmtest2 (msm) then wddmtest (dxgkrnl)
# -> status\wddm-v11-*.txt
& C:\ProgramData\ruan\wddm\wddm-v07.ps1 $PSCommandPath 5 v11 noacpipost tool

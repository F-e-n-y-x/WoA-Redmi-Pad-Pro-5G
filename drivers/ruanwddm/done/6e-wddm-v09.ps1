# ruanwddm v0.9 (research/gpu-ruanwddm-plan.md): FRESH warm boot of out/uefi-gpu-wddm.img; driver 0.0.3.0 with RingSubmit: DMA buffers run on the CP
# ring as IBs, patched addresses, fence page; wddmtest.exe submits CP_MEM_WRITE 600D600D into its allocation -> status\wddm-v09-*.txt
& C:\ProgramData\ruan\wddm\wddm-v07.ps1 $PSCommandPath 4 v09 noacpipost tool

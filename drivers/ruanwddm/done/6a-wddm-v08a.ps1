# ruanwddm v0.8a (research/gpu-ruanwddm-plan.md): uefi-gpu-wddm.img, driver 0.0.0.9 (unchanged) + GraphicsDrivers\DisableAutoAcpiPostDeivce=1 so the
# ACPI GPU0 is not auto-made the POST device. Fresh warm boot (nothing ran the GMU): GpuMaxStep 4; otherwise change 4 to 0. -> status\wddm-v08a-*.txt
& C:\ProgramData\ruan\wddm\wddm-v07.ps1 $PSCommandPath 4 v08a noacpipost

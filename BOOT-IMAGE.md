# The one boot image: `uefi-all`

**From 2026-12-10, every Windows test and fix starts from this image (user decision).**
Don't add features to the older per-feature trees (`uefi-mpss`, `uefi-gpu`, `uefi-bt`, `uefi-ucsi`, …). Change `uefi-all`, rebuild,
bump the number, and update this file.

| | |
|---|---|
| Tree | `/DATA/tank/ruan-win/uefi-all` (copy of `uefi-mpss` + GPU parts; not a git repo). Tree = uefi-all4 state (2026-12-10 06:25). |
| Current image (daily + test base) | `out/uefi-all4.img` (sha256 b7ce068d7264cd12…) |
| Reproduce | `windows/uefi/all/ucsi-to-all.diff` (full diff from `uefi-ucsi`) + `windows/acpi/all/DSDT_ALL.dsl` (→ `DSDT_ALL.aml`) |
| Build | `cd /DATA/tank/ruan-win/uefi-all && . ../uefi-ruan/.venv/bin/activate && python3 build_uefi.py -d ruan` → `Mu-ruan.img`; copy to `out/uefi-allN.img` |
| Boot (RAM only) | `fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-allN.img` |

## What is in it

| Feature | Where | Default state |
|---|---|---|
| Base (UFS, USB-C/UCSI, touch, buttons, battery, backlight, ADSP) | from `uefi-ucsi` | on |
| Wi-Fi (WPSS run + SMMU bypass) | RuanTest `RUAN_WIFI_WPSS 2` | on |
| Bluetooth: SE5 clocks + pins + BT_EN kept on | RuanTest `RUAN_BT_PROBE 2` (BtProbe(TRUE)) | on |
| Bluetooth ACPI: UAR8 + BTH0, **UartSerialBus V1** (qcuart rejects V2) | DSDT | on. Needs class-key `SWInBandSleepEnabled=1` in Windows (research/bluetooth.md §9) |
| Modem: MPSS preload in UEFI, Windows `ruanipab` boots it | RuanTest `RUAN_MPSS_BOOT 2`, DSDT `AMSS` + `IPAB` (RUAN0AD7) | preloaded. Windows boots it only if task `RuanMpssBoot` is enabled (see modem handover) |
| GPU: `GPU0` (RUAN0016) ACPI device | DSDT (block identical to agy's DSDT_GPU) | present, but **dormant**: `ruanwddm` service is Start=4 (Code 32) |
| GPU memory map: 512 MiB VRAM at 0xC0000000, ~970 MiB RAM reclaimed | MemoryMapLib.c (agy's uefi-gpu map) | on |
| **RMTFS 0x9F000000/8 MiB reserved** | MemoryMapLib.c (new in uefi-all) | on. agy's GPU map had freed this range, but the modem's rmtfs buffer lives there (ruanipab `IPAB_RMTFS_PA`). Never give it to Windows |

Checked when merging (2026-12-10, Claude):
- `uefi-gpu` vs `uefi-ucsi`: only MemoryMapLib.c, fdf, DSDT_GPU. `uefi-mpss` vs `uefi-ucsi`: only RuanTest/WifiWpss/BtProbe, fdf, DSDT_MPSS. No overlapping code.
- `DSDT_ALL` decompiled = `DSDT_MPSS` (mpss5, BT V1) + the GPU0 block. Nothing removed (diff verified).
- All fixed physical addresses our code uses sit inside reserved entries of the new map: WPSS 0x85300000, MPSS 0x8BC00000, ADSP 0x9A200000,
  IPA/GSI/zap 0x89E00000, SMEM 0x80900000, rmtfs 0x9F000000.
- FVMAIN contains RUAN0016, the BT V1 descriptor (no V2), the RMTFS + GPU VRAM entries, the MPSS preload and BT probe strings.

## Turning the GPU on (test boots only)
In Windows (SYSTEM): `ruanwddm` Start=3, then the agy flow (`drivers/ruanwddm/wddm-v07.ps1` or `tools/wddm-disp-test.ps1`: Arm,
GpuMaxStep 5, AllowZap, RingSubmit, EnableDisplay, then restart `ACPI\RUAN0016\0` after uptime > 125 s). Set Start=4 again afterwards.
GPU state and open D3D11 bug: GPU-STATE.md (newest entries at the end).

## Rules for changing it
- One change per image number. Record each image (number, sha256, what changed, device result) in the table below.
- Keep the memory-map rule: any fixed PA a driver uses must be inside a MEM_RES entry.
- Windows registry writes in SOFTWARE/HKCU can be lost on fast resets (memory note): keep switches in SYSTEM or in files.

| Image | sha256 (first 16) | Change | Device result |
|---|---|---|---|
| uefi-all1 | 70cd6aeac5ac4398 | merge mpss5 + GPU0/VRAM map + RMTFS reserve | **PASS 2026-12-10 01:45** [V]: RAM 6.96 GiB; UCSI, touch, battery (81 %), backlight, Wi-Fi, BT transport + radio OK; AMSS + IPAB OK; GPU0 present, Code 32 (dormant by design); manual modem boot: QMI DMS/NAS/WMS/UIM up (rmtfs/EFS OK), then the known Airtel ipa_sio assert (same as mpss5) |
| uefi-all2 | 112a60e6699c3dd5 | IPA MMIO map (0x03E00000+0x200000) + RuanTest `IpaFwsBootRun` (IP0/CN0/SH0/MC0 RPMh BCM votes + PAS 15 `ipa_fws` to 0x89E00000 before MPSS preload + `GSI_STATUS` read) | **PASS (IPA/GSI) 2026-12-10** [V]: `uefi-all-ipaprobe` log `windows/logs/20261210-022029/log.txt`: IP0/CN0/SH0/MC0 `rc 0`, `FLAVOR_0 0x0B0F0B1A`, `SHARED_MEM_SIZE 0x00000880`, PAS 15 `ipa_fws` `x0 0`, `GSI_STATUS` `0 -> 1` (`ENABLED=1`). Windows `ruanipab 1.0.0.11`: `IpaVoteRc=0`, `IpaGsiStatus=1`, `IpaSmp2pRc=0x21` (`enabled=1`); `INIT_DRIVER` still times out (`ipa_sio.c:2854`) -> needs `a1-2` (SMEM 497 + IPA HW/SRAM init) |
| uefi-all-ipaprobe | dbe2a446e9bdbfc9 | test image (agy): IPA/GSI probe with USB log | log `logs/20261210-022029/log.txt` (source of the uefi-all2 GSI numbers) |
| uefi-all3 | de0cf1827235877b | (agy, 2026-12-10 04:35) DBG2 table (KDNET over USB, CDC-EEM) + DSDT `USB0` xHCI host **replaced** by `UFN0` (INT3445 Synopsys USB function) for a PC↔tablet USB link | **NOT a daily image** [V from agy's log]: the PC sees KdNet EEM 045e:064d and Windows' kdnic is Up, but Linux `cdc_eem` bind fails (-110), no RX; ufxsynopsys fought KDNET for the controller (agy disabled `ACPI\INT3445\0`); agy's `ruanusbattach` (`UsbfnProceedWithAttach`) caused a BSOD (reverted to `UsbfnPortDetectedNoCad`). **USB host (docks, keyboards, OTG) does not exist in this image.** The proper fix is a dual-role URS ACPI device (host + function children), not replacing USB0. |
| uefi-all4 | b7ce068d7264cd12 | (Claude) all2 IPA stage with **IP0 vote only** (CN0/SH0/MC0 raw APPS votes removed: they replace the UEFI bus driver's votes), USB0 xHCI host restored + DBG2 dropped (all3 USB-function work reverted in the tree; backup of all3 RuanTest.c in backup/20261210), `RUAN_HOST_NOBOOST` back to 1 (agy had 0 = 5 V boost on, unsafe with the PC on the cable) | **PASS 3/3 boots** (all2: 1/3). With ruanipab 1.0.0.12 (pipes UL 2 / DL 18): `ipa_sio.c:1751` gone, next modem assert `ds_rmnet_meta_sm.c:5639: Assertion 0 failed` (before Airtel activation) |

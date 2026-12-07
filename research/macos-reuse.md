# What the macOS/iPadOS port gives the Windows port

2026-12-03. Read-only study of `macOS/unixnu-ruan/package/*` (the same files as `/root/unixnu-work/UniXNU-ruan/package`), `macOS/.planning/STATE.md` and the macOS Wi-Fi notes. Tags: **V** = seen in source, a log or a note; **I** = inference.
Rule of thumb: register state that the UEFI sets (TLMM pin config, GCC branch enables, PMIC registers) survives ExitBootServices, because Windows has no Qualcomm clock, pinctrl or PMIC driver that could undo it (I). Anything that needs an interrupt, a thread or a protocol (QMI, HID reports, battery polling) needs a Windows kernel driver. Inbox Windows drivers cover none of these Qualcomm blocks, so no ACPI-only route exists for touch, buttons, battery, backlight, Wi-Fi or GPU.

## 1. Touch (NT36532, SPI on QUP1 SE3) — the key finding
**macOS does not enable the FIFO either. It bit-bangs SPI on the same pins through TLMM.** (V, `RuanTouch.c` 1670-1712)
- `geni_spi_init()` (RuanTouch.c 464-529) checks `GENI_FW_REVISION_RO` proto == 1, then `if (GENI_IF_DISABLE_RO & 1) return "the serial engine's FIFO interface is disabled"`. On ruan this fails exactly like our UEFI probe (SE3 = GSI-only). It never writes `SE_FIFO_IF_DISABLE` (0x2008).
- The fallback is "falling back to bitbang": gpio10 MISO, 11 MOSI, 12 CLK and 13 CS are set to **function 0 (plain GPIO)**, outputs at 6 mA with no pull. Then `bitbang_fast_transfer()` runs SPI mode 0, MSB first.
  - Each bit is a write to `GPIO_IO(n)` (`tlmm + 0x1000*n + 4`; bit1 = out, bit0 = in), with a read-back to let the level settle, then a clock edge.
  - The MMIO round-trips set the pace, about 1-3 MHz. The chip takes up to 9.6 MHz.
  - If MISO/MOSI do not answer, it retries with the two swapped.
  - Code comment: "NT36532 resets itself (0xFD in its event buffer) when transfers drag on". So the transfers must not sleep per bit or per byte.
- TLMM base is **0x0F100000**, mapped 0x100000 (V, RuanTouch.c 101). Our UEFI probe already wrote gpio10-13 config 0x84 without a fault, so TLMM is writable from EL1 under Gunyah (V, touch-probe log).
- **Power/reset:** none. "ruan: TDDI, powered and reset with the panel; only the report line is ours" (V, RuanTouch.c 1638). The panel is already lit by XBL/UEFI, so the chip is powered.
- **Firmware:** the BOE image `novatek_ts_fw_boe.bin` is compiled in as `novatek_ruan_fw[]` and parsed in `novatek_probe` (V, hakios.novatek_ruan.h 11/430). I did not trace the whole download. The NT36532 register map is in the same header: event buffer 0x125800, BOOT_RDY 0x1FB50D, SWRST_SIF 0x1FB43E, ENG_RST 0x7FFF80, chunk 1024 B.
- **Report line:** GPIO 54 (DT `novatek,irq-gpio = <&tlmm 0x36 0x2001>`). Configured as an input with pull-up (V, hakios.novatek_ruan.h 13-16, 62-70). Two modes:
  - **Default: polling.** It reads the points every 8 ms (boot arg `touch_poll_us`, range 250-100000) and keeps packets that pass the checksum. The edge is too short to catch by polling the level.
  - **`touch_irq=1`: a real interrupt.**
    - Path: `INTR_CFG` at `tlmm + 0x1000*54 + 8` (enable bit0, polarity bit1, detection [3:2], raw-status bit4, target [7:5] = 3 apps), rising edge. Status is at `+0xc`.
    - It uses the **TLMM summary interrupt, SPI 208 level-high = GSIV 240**, shared with every TLMM pin. This needs **no PDC writes**. Linux instead routes GPIO 54 through the PDC (parrot_pdc_map {54→SPI 609}), which is only needed for wake from sleep.
- **What differs from our attempt:** nothing about the SE. macOS gives up on the engine at the same bit our UEFI saw. Our write to 0x2008 faults (xPU/Gunyah protected), and macOS never tries it.

**Windows plan (no GPI DMA needed):**
- (a) **UEFI, once, before Windows:** set gpio10-13 to GPIO function (CS high, CLK low), set gpio54 as input with pull-up, and arm INTR_CFG for a rising edge with target apps. These are TLMM registers, so they survive ExitBootServices (I). Optional, since the driver can do it itself.
- (b) **Windows KMDF driver**, adapted from the pipa NT36532 source (`/DATA/tank/ruan-win/touch/ruan`):
  - Replace the SPB/SpiCx transport with `bitbang_fast_transfer` over a mapped TLMM resource.
  - Run transfers at DISPATCH_LEVEL with no waits per byte. A 10-point read is about 100 B, roughly 0.5 ms (I).
  - Report through VHF/HID as the pipa driver does.
- **ACPI for TCH0:**
  - `Memory32Fixed` 0x0F100000 / 0x100000, or only the pages for pins 10-13 and 54: each pin has a 0x1000 stride, so 0x0F10A000-0x0F10DFFF and 0x0F136000.
  - `Interrupt(ResourceConsumer, Level, ActiveHigh, Shared) {240}`, or no interrupt and an 8 ms timer as in macOS default mode.
  - In the ISR: check `INTR_STATUS` of pin 54 and clear it. Ignore other pins: it is a shared summary line.
- **No inbox driver applies.** There is no TLMM GPIO controller driver (Qualcomm's qcgpio is not inbox), so `GpioInt`/`SpiSerialBus` resources cannot be used. The touch driver must own the TLMM pages itself. Make sure no other ACPI device claims TLMM.
- Contrast **(V)**: QUP0 SE1 (0x984000, backlight I2C) **is** in FIFO mode. RuanBacklight.cpp drives it through `GENI_TX_FIFO` 0x700 / `RX_FIFO` 0x780. GSI-only is a per-SE TZ choice for SE3, not wrapper-wide.

## 2. USB host / VBUS
- macOS has **nothing** on role or VBUS. `UsbDebugCdc.cpp` runs dwc3 in device mode only (CDC debug link). `RuanBattery.c` only reads `usb_voltage_uv`. None of it is reusable for OTG.
- Reusable piece: the **SPMI PMIC-arbiter v7 access code** in `RuanBattery.c`, `RuanButtons.c` and `BootReset.c`:
  - Windows: core 0x0C400000, cnfg 0x0C42D000, plus chnls 0x0C440000 and obsrvr 0x0C500000 (also in our BootResetCore.h).
  - Turning on the charger PMIC's OTG boost (pm7250b SMB5 `DCDC_CMD_OTG`, Linux `qcom_pmic` / `smb5` offsets) is an SPMI write the UEFI can do once before Windows. The boost stays on across ExitBootServices (I: offsets not checked against ruan's PMIC; this is the uefi-ctl3 work in research/usb-vbus.md).
- Windows side: inbox usbxhci already binds (STATE). No extra driver once VBUS is present.

## 3. Wi-Fi (WCN6750 via WPSS). Worked only in the **iPadOS** build, never in macOS
**What reached what (V):**
- rbu169p (`ruan-wifi=4`): radio-on scan. Log line `wpss st 9 err 0 … ready 150ms glink 96/7 | wlan st 8` (stage 8 = scanned).
- rbu185u / rbu188u (2026-11-21, `ruan-wifi=5`): `wpa.log` CTRL-EVENT-CONNECTED, DHCP 192.168.10.109.
- macOS: the Wi-Fi objects were never linked. k21's link failed on `_ruan_wifi_start` / `_ruan_bt_start`, and the macOS build skips `build-ram-root-probe.py`. en0 there is a dummy. The repo copy of `RuanWifiWpss.cpp` now has `kDefaultMode 0`, and agy has edited the package since (STATE.md 186-192).

**Working iPadOS sequence.** All polled, no IRQs. Code: `RuanWifiWpss.cpp`, `WpssProbe.cpp`, `RuanWifi.cpp`, `WifiNet.cpp`, `Qcom{Scm,Mdt,Smem,Smp2p,Glink,Qrtr,Qmp}.c`.
1. **AOSS QMP** at 0xC300000+0x400, rung through IPCC (0xED18000) client 0 signal 0: `load_state` "wpss" on.
2. **RPMh** through the apps RSC DRV2 (0x17A20000, TCS block +0xD00, cmd-db at 0x80860000):
   - TCS1: proxy votes `cx.lvl` and `mx.lvl` = 384, dropped after handover.
   - TCS2: WCN VRMs smpb7 880 mV, smpe8 1872, smpb8 1256, smpb9 2200, ldob22 1800 (RuanWifi.cpp ~318).
3. **WL_EN** = TLMM gpio36 high (BT_EN 35 and SW_CTRL 61 are for BT).
4. **PAS id 6** via SiP SCM, carveout 0x85300000 + 0x1900000:
   - Calls: init_image 0x42000201 (metadata = ELF+phdrs+hash ≈5 KiB, contiguous), mem_setup 0x42000202, copy segments, auth_and_reset 0x42000205.
   - Order is Linux's by default. **Accepted under Gunyah (err 0) (V).**
   - Firmware is `qca6750/wpss.mdt`+`.bNN`, read in place from **modem_a (FAT16)**, or a merged `wpss.mbn` for RAM roots.
5. **SMEM** at 0x80900000 (TCSR mutex lock 3 at 0x1F43000).
6. **SMP2P** in 617 / out 616, remote pid 13, IPCC client 0x18 signal 2. Wait for "slave-kernel" ready (bit 1), then the "wlan" and "wlan_soc_wake" entries.
7. **GLINK IPCRTR** over SMEM, then **QRTR**, then **QMI WLFW service 69**.
8. **QMI WLFW:**
   - Send the BDF: `bdwlan.eNN` / `bdwlan.elf`, or Xiaomi's `bd83u{in,gl,cn,ce,fcc,jp}.elf`.
   - Send `regdb.bin` from `image/qca6750/`.
   - Wait for FW_READY.
9. **ath11k**: WMI ready, CE pipes 0-6 plus data rings in a DMA window 0x8C000000-0x9A200000 (below 4 GiB), SMMU SIDs 0x1C00/0x1C01, MSI target 0x17210040.
10. Then en0 → wpa_supplicant → DHCP.

**Open faults (V):**
- No internet route or status-bar icon (configd).
- wifid is denied IO80211Interface.
- The first join waits 20 s (ath11k 11d-scan, I).
- SMMU fault at 46 s (fsr 0x400).

**For Windows:**
- UEFI could do steps 1-6 (QMP, RPMh votes, WL_EN, PAS 6), so WPSS is running at ExitBootServices (I).
- Steps 7-10 are a full host stack (GLINK/QRTR/QMI/ath11k-CE/NDIS-WDI) and need Windows kernel drivers. The only existing ones are Qualcomm's SC7280 set used on lisa (qcpil, qcglink, qcipcrouter, qcwlan …). Those expect to load WPSS themselves and to get their own PEP/SMMU, so a UEFI-started WPSS would clash (I).
- The iPadOS sequence is the hardware reference for writing ACPI resources for those drivers: PAS 6 works under Gunyah, plus the carveout, SMEM/IPCC/SMP2P numbers and the firmware names.
- Realistic order: USB Ethernet first (needs §2), then try lisa's SC7280 packs with ACPI copied from lisa and ruan's numbers. Weeks, low odds (research/wifi.md).

## 4. GPU (Adreno 710)
What macOS/iPadOS does (V: `RuanGpuPower.c`, `RuanAdrenoGlue.cpp`, `RuanA710*.h`):
- Enable `gcc_gpu_cfg_ahb_clk`, power the CX GDSC and the GPUCC AHB / SMMU-vote clocks.
- Boot the GMU (HFI), turn GX on, run gen7 hw_init.
- GPU SMMU context bank 2, SID 0 mask 0x400. Bank 0 is Gunyah's.
- Zap shader `a710_zap.mbn` through SCM **PAS 13** (all `st 0` under Gunyah, V). GPU IRQ is SPI 300, or polled.
- Metal on top through Turnip/UniXNU's Adreno740 driver.

**Windows:** this is a full WDDM KMD + UMD (D3D12/DXGK) job. Adreno 710 is gen7. Qualcomm's Windows drivers exist only for SC7180/SC7280/SC8180X/SC8280XP (gen6-class) and X Elite (X1-85), and are tied to chip IDs and to Qualcomm's own PEP/GMU/RPMh/SMMU drivers (I). No route with ACPI alone. Stay on **BasicDisplay (GOP framebuffer)**. The UEFI could pre-power the GPU, but that is useless without a KMD.

## 5. Backlight, battery, buttons
- **Backlight (V, RuanBacklight.cpp):**
  - Silergy **SY7758 at I2C 0x2E** on **QUP0 SE1 (0x00984000), FIFO mode**, polled. The bootloader's divider and SCL timing are kept.
  - WLED/LPG are disabled; the panel is `bl_ctrl_external`.
  - UEFI: write one brightness value from ruan.cfg before Windows. It persists.
  - Windows: BasicDisplay has no brightness control and there is no inbox QUP I2C driver. A tiny KMDF driver (SE1 MMIO in ACPI) plus Ruan Control can set it.
- **Battery (V, RuanBattery.c):**
  - It reads the PM7250B / PMK8350 fuel-gauge and charger status over SPMI (arbiter v7, observer channel). This works from EL1 under Gunyah.
  - Windows: needs a battery miniclass KMDF driver doing the same SPMI reads. CmBatt needs AML with a data source, and AML cannot reach SPMI without an OpRegion handler driver.
- **Buttons (V, RuanButtons.c):**
  - Power = PMK8350 PON `KPDPWR_N`, Vol-down = PON `RESIN_N`, both read from PON real-time status.
  - Vol-up = **PM6450 GPIO1** (SID 1, 0x8800; DT pinctrl@8800 gpio1, device log 2026-11-13), pull-up, active low. (RuanButtons.c header says PM7325 GPIO6: that is redwood, not ruan.)
  - All are polled over SPMI. No IRQ, no PDC.
  - Windows: inbox PNP0C40 needs GpioInt from a PMIC GPIO driver, which does not exist. So: one "ruan PMIC" KMDF driver (polling SPMI) that sends HID consumer/system-control reports through VHF. Put battery and buttons in the same driver.
- **Reset to fastboot:** already reused (BootResetCore.h, PMIC reboot reason). Done in our UEFI.

## Summary table
| Feature | UEFI once (kept after EBS) | Windows kernel driver | Existing driver + ACPI only |
|---|---|---|---|
| Touch | gpio10-13 → GPIO fn 0, gpio54 input + INTR_CFG | KMDF: pipa NT36532 + TLMM bit-bang SPI, SPI 240 or 8 ms poll | no |
| USB host | VBUS boost via SPMI, dwc3 host switch | none (inbox usbxhci) | yes, once VBUS is on |
| Wi-Fi | possible QMP/RPMh/WL_EN/PAS 6 | full stack (SC7280 packs from lisa?) | no |
| GPU | pointless | full WDDM KMD/UMD | no → BasicDisplay |
| Backlight | fixed level over SE1 I2C | small KMDF if slider wanted | no |
| Battery / buttons | none | one SPMI KMDF (battery miniclass + VHF HID) | no |

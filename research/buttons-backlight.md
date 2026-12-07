# Buttons + backlight on Windows (2026-12-03)

Two KMDF drivers, built and test-signed on Linux the same way as ruanbatt (clang-cl + WDK NuGet, osslsigncode, makecat; `research/driver-build.md`). Both compile with `/WX`: 0 warnings. **Neither has been loaded on the device yet.**

| Driver | ACPI | Output |
|---|---|---|
| `drivers/ruanbuttons` | `\_SB.BTN0`, `RUAN0003`, no `_CRS` | `out/ruanbuttons.{sys,inf,cat}` |
| `drivers/ruanbacklight` | `\_SB.BKL0`, `RUAN0004`, SE1 + 2 GCC pages + SE4 | `out/ruanbacklight.{sys,inf,cat}` (1.0.0.2) |

Rebuild: `drivers/<name>/build.sh`.

## 1. Buttons (`ruanbuttons`)

### Hardware (verified on device by macOS, 2026-11-13)
None of the three keys is an SoC pin. All three are PMIC inputs, read **read-only** through the SPMI arbiter v7 EE 0 observer, the same way ruanbatt reads them.

| Key | PMIC peripheral (PPID) | Register | Pressed when |
|---|---|---|---|
| Power | PMK8350 PON_HLOS, SID 0 0x1300 (0x013) | RT_STS 0x10 bit 7 (KPDPWR_N) | bit set |
| Volume down | same | RT_STS 0x10 bit 6 (RESIN_N) | bit set |
| Volume up | **PM6450 GPIO1**, SID 1 0x8800 (0x188) | RT_STS 0x10 bit 0 (pin level) | bit clear (pull-up, key to ground) |

Sanity checks are ported from macOS. A key that fails its check is never reported.
- PON: TYPE 0x04 = 0x01 and SUBTYPE 0x05 = 0x09.
- GPIO: TYPE = 0x10 and SUBTYPE 0x10..0x13.
- Volume up is only trusted when all of these hold:
  - MODE 0x40 [1:0] = 0 (input)
  - PULL 0x42 [2:0] < 4 (pull-up)
  - EN 0x46 bit 7 set
- Debounce: two equal looks in a row.
- A key is believed only after it has been seen released once.

Sources:
- `macOS/macos/unixnu-ruan-macos/package/RuanButtons.c`:
  - :141-142 peripheral IDs
  - :336-343 bit masks
  - :434 volume-up polarity
  - :494-522 GPIO checks
  - the button_look debounce
- Device log `macOS/archive/logs/2026-11-13-ios-8cores-buttons.log`:
  - :104-113: arbiter v7, 768 channels; PON on APID 408, type 01/09; GPIO1 on APID 432, type 10/10.
  - :226: GPIO registers 00 01 00 00 00 01 80 00, input, pull-up, enabled.
  - :3162 onwards: power, volume up and volume down presses.
- DT `macOS/docs/hardware/private/ruan-live.dts`:
  - :7867 pon_hlos@1300 (pwrkey 0x74, resin 0x72)
  - :8124 pinctrl@8800 "qcom,pm6450-gpio" key_vol_up gpio1 bias-pull-up
  - :26458 gpio_keys vol_up (code 0x73)
- Correction: `research/macos-reuse.md` used to say "PM7325 GPIO6". That came from the RuanButtons.c header, which was written for redwood, and is now fixed.

### Windows side
- Stack: `ACPI\RUAN0003` → ruanbuttons (lower filter) → mshidkmdf → hidclass. This is the same pattern as ruantouchbb.
- Two top-level collections:
  - Report 1, **Consumer Control** (0x0C:0x01): Volume Increment 0xE9 and Volume Decrement 0xEA.
  - Report 2, **Generic Desktop System Control** (0x01:0x80): **System Power Down 0x81**.
- These are the usages Windows' inbox HID clients turn into volume keys and the power-button action, the same as a USB keyboard's media and power keys.
  - (I) The usage values are from memory of Microsoft's hardware-button guidance and were not re-fetched here.
  - If Windows ignores power, try System Sleep 0x82.
- Polling: one-shot passive timer of 16 ms, which lands on the 15.6 ms tick, so about 31 ms. The shortest press seen on the device was 85 ms. No `ExSetTimerResolution`.
  - `shortcut:` polled, not interrupt-driven. Upgrade path: the PON / PMIC GPIO interrupt through the arbiter, which needs a PDC/GIC route and a write to the PMIC interrupt enables. That breaks the read-only rule, so it needs a separate decision.
- **No `_CRS`.** The arbiter ranges (0x0C400000/0x3000, 0x0C440000/0x8000) are already BAT0's resources. A second claim on the same ranges would probably get one of the two devices Code 12. So the driver maps the two fixed ranges itself with `MmMapIoSpaceEx`.
  - `shortcut:` Driver Verifier may flag this. If it does, merge battery and buttons into one "ruan PMIC" device.
- Status value `HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0003\0\Device Parameters\RuanButtonsStatus`, e.g. `usable=111 down=000 presses pwr=2 vup=5 vdn=1 fails=0 dropped=0`. It is rewritten on every change.
- Debug output (DbgView, prefix `ruanbuttons:`): arbiter version, APIDs, type checks, every press and release.

### Risks
- **Power key → sleep.** Windows' default power-button action on a tablet is Sleep. This port has no PEP and no wake source, and polling stops in D0Exit, so the tablet may never come back.
  - Set the action to "Do nothing" **before** installing; see the test steps.
  - Holding power for about 10 s still does the PMIC's own hardware reset, whatever Windows does.
- **Two drivers on one arbiter without a shared lock: verdict SAFE, no code change (review 2026-12-03).**
  - Linux `drivers/spmi/spmi-pmic-arb.c` (torvalds master, fetched 2026-12-03): only **v1** has one shared command channel per EE (`pmic_arb_offset_v1`: `0x800 + 0x80 * channel`), and there the bus lock is required. **v7** (ruan, version read 0x7xxxxxxx) gives every APID its own observer channel: `pmic_arb_offset_v7`, `PMIC_ARB_CHANNEL_OBS: 0x8000 * ee + 0x20 * apid`, with its own CMD 0x00 / STATUS 0x08 / RDATA0 0x18. The Linux `bus->lock` (`raw_spin_lock_irqsave` in `pmic_arb_read_cmd`) is one software lock for the whole bus; it serialises users of the *same* channel and the driver's tables. The hardware does not need it across different APIDs: the arbiter already serialises bus transactions between channels and between EEs (ADSP and modem use the bus at the same time).
  - The two drivers' APID sets are disjoint: ruanbatt = PM7250B SID 8 CHGR/DCDC/USB/QG (389/498/392/401 on the device), ruanbuttons = PMK8350 PON SID 0 + PM6450 GPIO1 SID 1 (408/432). So no channel register is written by both. The APID map (core +0x2000) and version reads are read-only.
  - Same-channel use inside each driver is serialised: ruanbatt takes `c->lock` around every `SpmiRead` (Sample() is the only caller: poll, QueryStatus, QueryInformation); ruanbuttons reads only from Probe() in PrepareHardware (before D0Entry starts the timer) and from its one-shot passive timer, and its IOCTL handler only completes reads from cached state.
  - If either driver logs read failures (`fails=` > 0), check this again first.
- Dropped events: if hidclass has no read pending, the report is dropped and counted in `dropped=`. That can leave a key stuck down until its next change.

## 2. Backlight (`ruanbacklight`)

### Hardware (verified on device by macOS)
- It is not PMIC WLED: WLED and LPG are disabled in the DT and the panel is `bl_ctrl_external`.
- It is not a DSI DCS command either.
- The backlight is **two Silergy SY7758, both at I2C 0x2E**: chip 1 on **QUP0 SE1** (GENI, `i2c@984000`, clock GCC_QUPV3_WRAP0_S1, id 64, CBCR 0x27140) and chip 2 on **QUP0 SE4** (`i2c@990000`, GCC_QUPV3_WRAP0_S4, id 70 = 0x46, CBCR **0x274DC**, `gcc-parrot.c` in /root/unixnu-work/gpu-dev/src-ref). Android binds both to its sy7758 driver and exposes one `panel0-backlight` (V, android-probe-20261203.md).
- Mirror, not different roles (I): the two DT nodes are identical (`reg = <0x2e>`, `compatible = "sy,sy7758"`, no other properties), so the vendor driver cannot configure them differently; one backlight device drives both. Vendor sy7758 source not found locally (mainline `drivers/video/backlight/sy7758.c`, 7.3, handles one instance and does not answer it). SE4 also carries `ocp2131@3e` (LCD bias): the driver only ever addresses 0x2E.
- The bootloader leaves the SE clocked, running the I2C firmware, with its SCL timing set.

| What | Register | Access |
|---|---|---|
| GCC CBCR wrap0 S1 / M-AHB / S-AHB / core | 0x127140, 0x127004, 0x127008, 0x133000 | read only (bit 31 = clock off, then the SE is not touched) |
| GCC CBCR wrap0 S4 | 0x1274DC (same GCC page) | read only, before SE4 is touched |
| GENI FW_REVISION_RO | SE+0x068 [15:8] = 3 (I2C) | read only |
| GENI engine setup | DMA_MODE_EN 0x258 b0=0, SE_IRQ_EN 0xE1C \|=0xF, M_IRQ_EN 0x614 \|=0x7FC07E7F, TX/RX packing 0x260/0x264/0x284/0x288 | written on the first IOCTL (SE1) / first SET (SE4), same values as macOS (I2C transport, not the chip) |
| SY7758 DEV_ID | 0x03 | read |
| SY7758 BRT_L / BRT_H | 0x10 [7:0] / 0x11 [3:0], 12-bit level | **written** on SET, then read back |
| SY7758 DEV_CTL | 0x01 bits 2:1 | **written once**, on the first SET: set to 2 (brightness from the I2C register), other bits kept |

- **Exception to "brightness registers only": DEV_CTL.** The bootloader leaves the chip taking brightness from the panel's PWM, so writes to BRT alone change nothing on screen. macOS found this and switches the mode after the level is written (RuanBacklight.cpp:196-203). The driver does the same, once, and only when the user first sets a level.
- Nothing else on the chip is written. Loading the driver touches neither the SE nor the chip.
- **Two chips (1.0.0.2, 2026-12-03):** GET uses chip 1 only (its level, read at the first IOCTL and kept by verified SETs). Every SET writes chip 1 first (the proven path; its result is the IOCTL status), then the same level to chip 2, and each chip gets its own one-time DEV_CTL read-modify-write. Chip 2 is checked on the first SET: S4 CBCR on, FW protocol = I2C, DEV_ID and DEV_CTL read. If any of these fail (or BKL0 has no SE4 range, e.g. an older DSDT), chip 2 is never touched again until the device restarts and the SET still succeeds with chip 1 only. Later chip 2 I2C errors only show in the status. Status gains `; se4=...`: `not touched yet (first SET)`, `ok level=N id=.. ctl=.. regmode=1`, `clock off (GCC 1274DC = ...)`, `protocol N, not I2C`, `no answer (m_irq ...)`, `not in _CRS`, or a level/DEV_CTL error. `errors=`/`lastirq=` count both chips.
- (I) Is SE4 clocked and running I2C firmware after ExitBootServices? Unknown: macOS never touched it. If the bootloader did not set it up, the result is `se4=clock off`/`protocol`, not a fault.

Sources (`macOS/macos/unixnu-ruan-macos/package/RuanBacklight.cpp`):
- :23-39 hardware, addresses, CBCR list
- :41-54 GENI registers and bits
- :76-123 geni_recover / geni_i2c
- :125-133 SY7758 read/write
- :140-161 clock and protocol checks
- :163-208 init and mode switch
- :210-232 set level, readback, floor 16
- :67 cap 1600

DT (`ruan-live.dts`):
- :15366-15386 i2c@984000 sy7758@2e.
- **Also :15651-15672: a second sy7758@2e on i2c@990000 (QUP0 SE4), status "ok"**, plus ocp2131@3e. macOS drives only SE1, and the panel visibly follows it. Android binds both (V, 2026-12-03), so the driver mirrors to SE4 (above).

### Windows interface: why an IOCTL, not ACPI `_BCL`/`_BCM`
Windows evaluates `_BCL`/`_BCM` only through a WDDM display driver that exposes brightness. Either the miniport implements `DXGK_BRIGHTNESS_INTERFACE`, or dxgkrnl calls the ACPI methods on the ACPI-enumerated display adapter's output child (`_ADR`/`_DOD`). Neither path works here:
- Microsoft Basic Display Adapter (BasicDisplay.sys on the GOP framebuffer) has no brightness interface and is not bound to an ACPI display device. monitor.sys therefore never calls `_BCM`, and the Settings slider stays hidden.
- AML cannot reach the SY7758 either. I2C from AML needs a GenericSerialBus OpRegion served by an SPB controller driver for the GENI SE, and none exists.

So the driver exposes a small control device instead:
- `\\.\RuanBacklight`, `FILE_DEVICE_UNKNOWN`. Access is SYSTEM and Administrators only, through INF `Security` `D:P(A;;GA;;;SY)(A;;GA;;;BA)`.
- `IOCTL_RUANBL_GET` = `CTL_CODE(0x8001, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)` = **0x80012000**. Output is 8 bytes: `ULONG percent, ULONG chip level`.
- `IOCTL_RUANBL_SET` = `CTL_CODE(0x8001, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)` = **0x80012004**. Input is 4 bytes: `ULONG percent` 0..100, mapped to chip level 16..1600.
  - 16 is the macOS floor: never fully dark, because there would be no way back.
  - 1600 is the macOS cap for "full". The chip goes up to 4095, Android's max.
  - Values above 100 get `STATUS_INVALID_PARAMETER`.
- Errors:
  - `STATUS_DEVICE_NOT_READY`: a clock is off, the SE is not running I2C firmware, or the chip does not answer. The reason is in the status value.
  - `STATUS_IO_DEVICE_ERROR`: an I2C error or a readback mismatch.
- Status value `HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0004\0\Device Parameters\RuanBacklightStatus`, e.g. `SY7758 ok; level=816 boot=... id=.. ctl=.. regmode=1 errors=0 lastirq=...; se4=ok level=816 id=.. ctl=.. regmode=1`.
- No persistence. The level lasts until reboot, and the bootloader sets its own level at power-on.
  - Ruan Fixes has a Brightness slider (2026-12-03). It does **not** re-apply a saved value at login, on purpose: nothing writes brightness at boot until the transport is proven on the device.

### Risks
- **Clocks after ExitBootServices: unverified.** Mu-Silicium may not leave QUP0 SE1 clocked. The driver reads the CBCRs first and reports "QUP0 clock off" instead of touching a gated block; on macOS, a gated LPASS access reset the tablet. If the clocks are off, the fix is in UEFI (turn GCC_QUPV3_WRAP0_S1 on before Windows), not in Windows.
- The GENI engine has no other owner on Windows: no QUP or SPB driver is installed. A future Qualcomm qcspi/qci2c stack would conflict with this driver.
- Turning brightness to 0 % still gives level 16. The panel does not go black.

## 3. ACPI
- `acpi/netrani/DSDT_TOUCH.asl` now has BTN0 and BKL0 after BAT0. BKL0 `_CRS` has a 4th range, `Memory32Fixed (ReadWrite, 0x00990000, 0x00004000)` (SE4), in DSDT_TOUCH.asl and DSDT_WIFI.asl (2026-12-03 17:12; DSDT_WIFI now has BAT0/BTN0/BKL0, the snippet below is history).
- iasl 20250404: 0 errors, 0 warnings, 0 remarks (both). AML is 793 bytes (was 781) and was copied to `drivers/ruanbatt/out/DSDT_TOUCH.aml`, the path battery.md uses. It now holds TCH0 + BAT0 + BTN0 + BKL0.
- DSDT_WIFI.asl now carries BAT0, BTN0 and BKL0 itself; the snippet below is the original paste (history, without the SE4 range).

```asl
        Device (BAT0)
        {
            Name (_HID, "RUAN0002")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0C400000, 0x00003000)
                Memory32Fixed (ReadWrite, 0x0C440000, 0x00008000)
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
        Device (BTN0)   // no _CRS: maps BAT0's arbiter ranges itself
        {
            Name (_HID, "RUAN0003")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
        Device (BKL0)
        {
            Name (_HID, "RUAN0004")
            Name (_UID, 0)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00984000, 0x00004000)
                Memory32Fixed (ReadOnly, 0x00127000, 0x00001000)
                Memory32Fixed (ReadOnly, 0x00133000, 0x00001000)
            })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
```

Image: `/DATA/tank/ruan-win/out/uefi-daily.img` (rebuilt 2026-12-03 17:14 with the SE4 range, sha256 `c5b90bca260afc225ee02a02007f13955cf0c0c02517ce9396e54de4e805f24b`, log `out/daily2-build.log`; new DSDT_TOUCH bytes found in the built FVMAIN.Fv, old ones gone; not booted). `out/uefi-wifi.img` rebuilt 17:15 the same way with DSDT_WIFI (`b05c43e361417e677d37c2c0084d687fc8d2648fce610bc8787c4dcbfbf6747b`). Backups `*.pre-se4.bak` next to them. The Pro reinstall installs both drivers from `C:\ProgramData\ruan\drivers\<name>` in `ruan-setup.cmd complete`, after PBUTTONACTION 0; the commands below are for a manual (re)install.

## 4. Test procedure (needs the tablet; ask first)
1. Boot a UEFI image whose DSDT has BTN0 and BKL0. In Device Manager, "Unknown device" `ACPI\RUAN0003` and `ACPI\RUAN0004` should appear.
2. **Before buttons:** `powercfg /setacvalueindex SCHEME_CURRENT SUB_BUTTONS PBUTTONACTION 0` and the same with `/setdcvalueindex`, then `powercfg /setactive SCHEME_CURRENT`. This sets the power button to "Do nothing".
3. `pnputil /add-driver C:\ProgramData\ruan\drivers\ruanbuttons\ruanbuttons.inf /install`. In Device Manager → Human Interface Devices you should see "ruan Buttons", plus "HID-compliant consumer control device" and "HID-compliant system controller".
4. `reg query "HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0003\0\Device Parameters" /v RuanButtonsStatus` should show `usable=111`. Press volume up and down: the volume flyout should move and `presses` should count. Press power: `pwr` should count and nothing else should happen, because the action is "Do nothing".
5. Only after step 4 passes: set PBUTTONACTION to 1 (sleep) or 3 (shut down) if the user wants it. Test wake separately; expect it to fail until PEP and a wake source exist.
6. `pnputil /add-driver C:\ProgramData\ruan\drivers\ruanbacklight\ruanbacklight.inf /install`.
7. **First check the clocks, without any write:** send one GET from an admin PowerShell (P/Invoke `DeviceIoControl` 0x80012000), then read `RuanBacklightStatus`. Possible results:
   - `SY7758 ok`, with `boot=` the bootloader's level: go on.
   - `QUP0 clock off`, `SE protocol`, or `read failed`: stop. Nothing was written to the chip.
8. SET 50, then 10, then 100. The whole panel should follow, and the status should show `regmode=1`, `errors=0` and `se4=ok ... regmode=1`. If `se4=` shows clock off/protocol/no answer, the SET still worked on chip 1: note whether part of the panel stays at the old brightness (then SE4 needs a UEFI clock/firmware setup).

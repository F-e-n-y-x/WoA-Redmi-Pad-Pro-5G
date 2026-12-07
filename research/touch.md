# Touch on Windows (ruan): NT36532 driver package

Written 2026-12-03. Nothing has been built for Windows or tested on the tablet yet. Tags: **V** = verified (source or local file), **I** = inference/guess.

## What exists
| Thing | Path |
|---|---|
| Upstream driver (untrusted download, not executed) | `/DATA/tank/ruan-win/touch/upstream/pipa` (nishant713/woa-pipa-v2 @145dbeb), `drivers/nt36532spi/` |
| ruan driver source (patched copy: .c, .inx, .vcxproj) | `/DATA/tank/ruan-win/touch/ruan/` |
| Patch vs upstream | `/DATA/tank/ruan-win/touch/nt36532spi-ruan.patch` |
| Touch firmware (from stock `vendor_a/firmware`) | `/DATA/tank/ruan-win/touch/fw/` with `nt36532_boe.bin` (= novatek_ts_fw_boe.bin) and `nt36532_csot.bin` (= novatek_ts_fw_csot.bin). The `novatek_ts_mp_*` files are the factory-test firmware: **do not use them** |
| ACPI | `windows/acpi/netrani/DSDT_TOUCH.asl` = DSDT_USB + `\_SB.TCH0`. iasl: 0 errors. AML copy: `/DATA/tank/ruan-win/touch/DSDT_TOUCH.aml` |

Only source exists upstream, so there is no prebuilt .sys. **The .sys is not built yet** (see Build).

## Changes made for ruan (all in the patch)
1. SE base check `0x990000` → `0x0A8C000`. V: DT `spi@a8c000` reg 0xa8c000/0x4000.
2. Firmware files: `\SystemRoot\System32\drivers\nt36532_boe.bin` first, then `nt36532_csot.bin`. Upstream used csot/tianma.
   - V: this tablet's panel is `n83_35_02_0a ... nt36532 boe`, per the bootargs in `macOS/docs/hardware/ruan-dt-inventory.md`.
   - V: the stock module `nt36532_spi.ko` loads `novatek_ts_fw_{boe,csot}.bin`.
   - V: both blobs have the same hw-CRC header as the one pipa parses. Size 245760 is inside the driver's 4 KiB..1 MiB limit. `fw[0x20]=0x03` means cascade.
3. HID: the X/Y logical maximum is no longer hard-coded.
   - Default 15999/25599 (I: 1600x2560 x10, the same scale as pipa).
   - `BringUp` rewrites it from the firmware-info abs_x/abs_y (>= 1000) before hidclass reads the descriptor.
   - Physical size 162.9 x 260.6 mm (V: DT `mdss-pan-physical-*-dimension` 0x65d/0xa2e).
4. Names changed from "pipa" to "ruan".

Unchanged, and V to match ruan: SPI mode 0 (the DT has no cpol/cpha), CS0 (`touch@0` reg 0), 9.6 MHz (DT `spi-max-frequency` 0x927c00), chip check trim 0x036532, the NT36532 cascade memory map, and 10/20 ms polling. The driver uses no IRQ, GPIO, GPI DMA or PEP.

## ACPI node (DSDT_TOUCH.asl)
`Device(TCH0)` with:
- `_HID "QCOM250F"` (what the INF matches)
- `Memory32Fixed(0x0A8C000, 0x4000)`
- `Interrupt(Level, ActiveHigh, Exclusive){388}`. V: DT `<0 0x164 4>`: SPI 0x164 = 356, +32 = GSIV 388 (0x184). 388 already includes the +32. The driver never connects this IRQ.
- `_STA 0x0F`

There is no GpioInt and no GIO0, because we have no GPIO driver.

To use it, point a copy of `AcpiTablesUSB.inf` at `DSDT_TOUCH.aml` in place of `DSDT_USB.aml`, and rebuild the UEFI. The FILE_GUID must stay `…-06CD`.

## Build (needs Windows; not possible here as-is)
No WDK headers or libs exist on this host (`wdf.h`/`ntddk.h` not found). clang-cl + lld-link could work in theory with the WDK NuGet package (`Microsoft.Windows.WDK.ARM64`), but that would mean hand-replicating the KMDF stub linking (WdfDriverEntry.lib, wdfldr), so it is not worth it. The VM route:
1. A Windows 11 x64 VM, about 60 GB disk, with Visual Studio 2022 (Desktop C++ workload plus **MSVC ARM64 build tools** and the Spectre-mitigated ARM64 libs) and the matching **WDK** with its VS extension. The EWDK ISO alone also works (`LaunchBuildEnv.cmd`).
2. Copy in `ruan/`, then run `msbuild nt36532spi.vcxproj /p:Configuration=Release /p:Platform=ARM64`.
   - The `.inx` is turned into an `.inf` by stampinf, which replaces `$KMDFVERSION$` with 1.15. If you build outside VS, run `stampinf -f nt36532spi.inf -a ARM64 -k 1.15 -v 1.0.0.3`.
3. Test-sign the package:
   - `makecert -r -pe -ss PrivateCertStore -n CN=ruan-test ruan.cer`
   - `inf2cat /driver:. /os:10_NT_ARM64` (EnableInf2cat is false in the vcxproj, so run it by hand)
   - `signtool sign /fd sha256 /s PrivateCertStore /n ruan-test nt36532spi.sys nt36532spi.cat`
4. Output: `nt36532spi.sys`, `nt36532spi.inf`, `nt36532spi.cat`.

## Install into the offline image (W: = Windows partition)
```
dism /Image:W:\ /Add-Driver /Driver:<dir with .inf/.sys/.cat> /ForceUnsigned
copy nt36532_boe.bin  W:\Windows\System32\drivers\
copy nt36532_csot.bin W:\Windows\System32\drivers\   (fallback only; it is the wrong panel for this unit)
```
- Testsigning and nointegritychecks are already on.
- The firmware must be at exactly `\SystemRoot\System32\drivers\nt36532_{boe,csot}.bin`. It is read at every D0 and on drop-out recovery.
- Check the result after boot: Device Manager → Human Interface Devices → "ruan Touch Screen (NT36532)".
- Debug output uses the `nt365:` prefix (DbgPrintEx IHVDRIVER, error level). Look at the "SE fw_rev … proto=", "chip id @1FB104", "fw info … abs_x" and "hb:" lines.

## What the UEFI must leave on (for the probe agent)
There is no PEP, so nothing in Windows turns these on. UEFI must leave them enabled at ExitBootServices:
1. Clocks:
   - `gcc_qupv3_wrap_1_m_ahb_clk` and `gcc_qupv3_wrap_1_s_ahb_clk`
   - `gcc_qupv3_wrap1_core_2x_clk` and `gcc_qupv3_wrap1_core_clk`
   - `gcc_qupv3_wrap1_s3_clk` **at 19.2 MHz (XO)**. The driver selects DFS index 0 (`GENI_CLK_SEL`=0) and divides by 2. A different SE clock rate scales SPI SCLK the same way, so the result must stay at or under 9.6 MHz.
2. Pinmux: gpio10/11/12/13 set to the qup1_se3 function (MISO/MOSI/CLK/CS), 6 mA, no pull, matching `qupv3_se9_spi_*_active`.
3. SE firmware: `GENI_FW_REVISION_RO` (0x0A8C068) bits 15:8 must read **1 (SPI)**. The driver refuses anything else, and nobody in Windows loads SE firmware.
4. Panel: the panel must stay powered and out of reset (TDDI: the touch IC sits on the panel rails and RESX). The UEFI framebuffer/GOP panel stays on under Windows today, which should cover this (I).
5. The SE must not be left mid-transfer or in GSI/DMA mode. The driver forces FIFO mode, but if UEFI's SPIDxe used the SE, it should close it cleanly while keeping the clocks on. Note that SPIDxe's `spi_close` disables the clock.

## Open risks
- Does the SE3 GENI firmware actually say SPI on ruan? (I, the probe answers this.) Do the clocks survive the UEFI ExitBootServices handlers? (I)
- abs_x/abs_y units are not verified. If firmware info is garbage (<1000), the default 15999/25599 applies, and touch may be scaled wrong. The fix is a rebuild with the logged abs values.
- Touch orientation: pipa reports native portrait. Windows on ruan renders portrait 1600x2560 per the GOP, so this should line up (I).
- The pen (`novatek,pen-support`) is ignored: the driver reads the pen bytes but never reports them.
- Polling costs some CPU and battery; IRQ mode needs GIO0 (QCOM0A0C) plus GpioInt gpio54, later.
- The source compiles for pipa upstream; the ruan diff is small but **unbuilt**. The first build may need trivial fixes.

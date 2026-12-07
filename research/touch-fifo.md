# Touch SE3 FIFO mode (GSI-only to FIFO)

2026-12-03. Code written and syntax-checked. **Not built into an image and not tested on the tablet.** Tags: **V** = verified (source or local file), **I** = inference.

## Problem
touchprobe-0451 (`windows/logs/touchprobe-0451/log.txt`) reported `fw_rev=00000102` (SPI, rev 0x02), `if_disable=00000001` and `dma_mode=00000001`. So SE3 is running SPI firmware, but with the FIFO interface turned off and GSI/DMA mode on. The pipa driver only polls the FIFO, so it cannot run in this state.

## Findings
1. **Linux can load SE firmware itself.** V: torvalds/linux master `drivers/soc/qcom/qcom-geni-se.c`, function `geni_load_se_fw()`, entry point `geni_load_se_firmware()`. The file comes from the wrapper's `firmware-name` property. GSI mode is chosen only by the SE-node bool `qcom,enable-gsi-dma`; the default is FIFO. The loader runs these steps in order:
   - config regs written at `0x100 + idx*4`
   - firmware words copied to `SE_GENI_CFG_RAMN` 0x1010, then `FORCE_DEFAULT`
   - `SER_CLK_SEL` set in `SE_GENI_CLK_CTRL` 0x2000
   - `DMA_IF_EN` set in 0x2004
   - **`FIFO_IF_DISABLE` bit0 in `SE_FIFO_IF_DISABLE` 0x2008: cleared for FIFO, set for GSI.** This is the bit that `GENI_IF_DISABLE_RO` (0x64) reflects (I, from the naming and the fact that the loader writes it last).

   For FIFO mode, `geni_configure_xfer_mode(FIFO)` then does `DMA_MODE_EN &= ~1`, `SE_IRQ_EN = 0xF` and `SE_GSI_EVENT_EN = 0`.
2. **ruan's SE firmware.** `qupv3fw.elf` exists as V: `/DATA/ruan-work/analysis-boot/stockimg/qupv3fw.elf` (identical to the b40 release image, sha256 87484bf0…). A copy is at `/DATA/tank/ruan-win/touch/qupfw/qupv3fw.elf`.
   - Parsed with the Linux rules (PT_LOAD, non-paged, magic `SEFW`, version 1). Segment 7 is `proto=1` (SPI), fw_version 0xb02, cfg_version 9, 442 words, 69 cfg pairs, core 0x300a0000.
   - The low byte 0x02 matches the running `fw_rev=0x102`. So SE3 already runs this SPI image, and only the mode bit differs (I).
   - Segment 10 is the hash/signature segment. On stock, TZ/XBL loads this ELF (`qupv3fw` partition). Nothing in HLOS does.
3. **DT.** V: `ruan-live.dts` `spi@a8c000` has `dmas = <&gpi …>` (GPI) and `qcom,wrapper-core`. It has no `qcom,shared-se`, `qcom,load-firmware`, `qcom,le-vm` or `firmware-name`, and the wrapper `qcom,qupv3_1_geni_se@ac0000` has no `firmware-name` either.
   - So the stock TZ/XBL loads SE3 in GSI mode, matching the stock spi-geni driver's GSI path.
   - `qcom,shared-se` is absent, so the SE is not marked as shared with another EE (I: not owned by TZ/ADSP at runtime).
4. **Can EL1 write it?** Unknown, and only the device can tell. The 0x2000-0x2008 registers are written by the firmware loader. If TZ's xPU locks SE3's config region after its load, the write is either dropped or raises an external abort. Upstream Linux writes these registers from EL1 on the boards it supports (V: the code exists), but those boards have no TZ-loaded firmware (I). This is why the code prints before the write and reads the register back afterwards.

## Code (new files only)
- `/DATA/tank/ruan-win/uefi-ruan/Platforms/Xiaomi/ruanPkg/Applications/RuanTest/TouchFw.c`
- `/DATA/tank/ruan-win/uefi-ruan/Platforms/Xiaomi/ruanPkg/Applications/RuanTest/TouchFw.h`

`EFI_STATUS TouchSeFifoEnable (VOID)` does this:
1. Dumps 0x68, 0x64, 0x2008, 0x2004, 0x258, 0xE18 and 0xE1C.
2. Returns `EFI_NOT_READY` if the protocol is not 1.
3. If FIFO is already enabled, skips the write.
4. Otherwise it prints, clears bit0 of 0x2008 and dumps again. If 0x64 bit0 is still 1, it returns `EFI_ACCESS_DENIED`.
5. Sets FIFO transfer mode (as Linux does), dumps, and returns `EFI_SUCCESS`.

There are no loops. Every line starts with `touchfw:`. It needs the QUP clocks on, which TouchProbe step 1 already does.

Syntax check: the clang command line from `out/touchprobe-build.log`, changed to `-fsyntax-only` with AutoGen.h included, passes with `-Werror`.

## Integration (other agent owns RuanTest.c/.inf)
RuanTest.c, near the includes (next to `#include <Protocol/EFIClock.h>`):
```c
#include "TouchFw.h"
```
In TouchProbe, directly before `if (IfDis & BIT0) {` (currently line 876):
```c
  if ((IfDis & BIT0) && !EFI_ERROR (TouchSeFifoEnable ())) IfDis = RD (SE3 + GENI_IF_DISABLE_RO);
```
RuanTest.inf `[Sources]`, after `RuanTest.c`:
```
  TouchFw.c
```

## Test procedure
1. Apply the 3 lines and rebuild the touch-probe image as before (`out/touchprobe-build.log` flow). RUAN_GPT_WRITE / RUAN_INSTALL_WRITE stay 0.
2. RAM-boot it only (`fastboot boot`, with the usual OK), then read `touch:`/`touchfw:` from the USB log. If there is no log, read the panel with the camera.
3. Read the result:

| Result | Meaning / next step |
|---|---|
| `after-write if_dis_ro=…0` then `chip id … NT36532 OK` | Done. The polled pipa driver works if Windows keeps this state; the same 1 write has to happen before ExitBootServices on every boot. |
| `write ignored` (`fifo_if_dis` reads back 1 or `if_dis_ro` stays 1) | The register is locked by TZ. Next: a full reload from `qupv3fw.elf` segment 7 (the Linux `geni_load_se_fw` order). That is also likely locked, so the realistic path is a GPI DMA Windows driver (or the Qualcomm SPI KMDF + GPI, which needs a PEP). |
| Last line `clearing FIFO_IF_DISABLE`, then hang/reset | An xPU abort. Do not retry. Same fallback as above. |
| `xfer timeout` after a successful enable | The mode switched, but the engine also needs `SER_CLK_SEL`/CGC (the Linux steps 17-18). Add `SE_GENI_CLK_CTRL` 0x2000 bit0 and `DMA_IF_EN` 0x2004 next. |

## Not checked
- Whether TZ re-applies GSI mode after ExitBootServices or on a QUP power collapse. Windows has no PEP, so the SE should not power-collapse (I).
- The exact bit mapping between 0x2008 and 0x64. It is inferred from the Linux loader and the probe readings. The test confirms it.

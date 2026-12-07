# Touch probe in UEFI (NT36532 on QUP wrapper 1 SE3)

2026-12-03. Built, **not tested on the tablet**.
- Image: `/DATA/tank/ruan-win/out/uefi-touchprobe.img` (sha256 4f339b817544475f18628356ad71c57ed312983a0e35b8a5df15332ec0c84b8e).
- ruan.dsc/fdf are still on `ruan/AcpiTablesPE.inf`, RUAN_GPT_WRITE / RUAN_INSTALL_WRITE are 0, and nothing is committed.
- Patch: `windows/uefi/touch-probe.patch` (RuanTest.c + RuanTest.inf; `git apply` from /DATA/tank/ruan-win/uefi-ruan).
- Build log: `/DATA/tank/ruan-win/out/touchprobe-build.log`.

## What it does
`TouchProbe()` (guarded by `#define RUAN_TOUCH_PROBE 1`) runs right after the Shell commands and before the first SealLog/USB window. Every line starts with `touch:` and goes into the USB log (LUN0) and onto the panel. All polling is bounded: each SPI transfer is at most 200000 x 1 us, then GENI cancel. Each step that fails prints a message and returns, and RuanTest carries on (USB window, Windows boot) as before.

1. **Clocks** (EFI_CLOCK_PROTOCOL, gEfiClockProtocolGuid): GetClockID + EnableClock for
   - `gcc_qupv3_wrap_1_m_ahb_clk`
   - `gcc_qupv3_wrap_1_s_ahb_clk`
   - `gcc_qupv3_wrap1_core_2x_clk`
   - `gcc_qupv3_wrap1_core_clk`
   - `gcc_qupv3_wrap1_s3_clk`

   The names come from `strings ClockDxe.efi`. The DT SE node has clocks 0x54/0x5d/0x5e = se/m-ahb/s-ahb on GCC 0x22.

   After that it calls SetClockFreqHz(s3, 19.2 MHz, CLOSEST) and logs GetClockFreqHz. If any enable fails, the probe stops before any SE access, because an unclocked access hangs the bus.
2. **Pins** (raw TLMM; parrot.h: ctl = 0x0F000000 + REG_BASE 0x100000 + 0x1000*n, io = ctl+4; bits pull[1:0] mux[5:2] drv[8:6] OE b9):
   - gpio10-13 = 0x84 (mux 1 = `qup1_se3_l0..l3`, f1 in parrot.h PINGROUP; drive 2 = 6 mA as in the DT; no pull). Bits above 9 are preserved.
   - gpio54 = GPIO, input (OE 0), pull-up. Drive is unchanged. The probe logs the level.
   - The touch `interrupt-parent` 0x147 is `pinctrl@f000000`. TLMM `qcom,gpios-reserved` = 2,3 only, so 10-13/54 are not TZ-reserved.
   - Source: `MiCode`-derived `pinctrl-parrot.h` in cupid-development/android_kernel_xiaomi_sm8450 (`drivers/pinctrl/qcom/pinctrl-parrot.h` L14-45, L1559-1565, L1646).
3. **SE check** (0x0A8C000, inside UEFI's "QUP" 0x00800000/0x300000 MMIO map): logs
   - GENI_FW_REVISION_RO (0x68): proto = bits 15:8, 1 = SPI
   - GENI_IF_DISABLE_RO (0x64): bit0 = FIFO interface disabled
   - SE_HW_PARAM_0 (0xE24): TX FIFO depth = bits 21:16; 16 is used if that reads below 4
   - GENI_STATUS, M_CLK_CFG, CLK_SEL, DMA_MODE_EN

   If proto != 1 the probe stops (it does not load SE firmware). If FIFO is disabled (GSI-only) it also stops.
4. **GENI init**, the same sequence as pipa `GeniInit`:
   - io_init (CGC 0x7F, DMA_GENERAL_CFG |= 0xF, OUTPUT_CTRL 0x7F, FORCE_DEFAULT 1)
   - IRQ clear and FIFO mode (DMA_MODE_EN bit0 = 0, GSI_EVENT_EN 0). M_IRQ_EN gets DONE/err/watermarks; SE_IRQ_EN (the GIC line) is left alone.
   - SPI mode 0, CS0, 8-bit (WORD_LEN 4), no CS toggle, pipa's MSB-first 4x8 packing, CLK_SEL 0
   - Divider = ceil(s3 rate / 9.6 MHz), or 2 if the rate reads 0
5. **Chip ID**, the Novatek SPI protocol as in Linux nt36xxx_spi / pipa NvtRead:
   - Set the page with a 3-byte TX `FF, addr>>15, addr>>7`.
   - Full-duplex read with `addr & 0x7F`, a dummy byte, then 7 bytes at **0x1FB104**.
   - Pass = data bytes [3..5] = `32 65 03` (pipa's NT36532 check).
   - No chip reset and no other writes.

Clocks and pins are not turned off afterwards.

## Reading the result (log or panel)
| Last/notable line | Meaning |
|---|---|
| `clk ... enable=<error>` | ClockDxe has no such clock or refused it. SE untouched. |
| `proto=0` (or not 1) | No SPI firmware in SE3 at UEFI time. pipa's route needs it, so it would have to be loaded (QUP FW from XBL/TZ) first. |
| `FIFO interface disabled` | SE3 is GSI-only. A FIFO-polling driver (pipa) cannot work; GPI DMA would be needed. |
| `xfer timeout ... m_irq/rxst/txst/status` | The SE does not run commands. Check the clock rate line and GENI_STATUS. |
| ID all `00` or all `ff` | The SPI engine works but the IC does not answer (no power/reset from the panel, or wrong CS/mode). |
| `NT36532 OK` | SPI path to the touch IC proven. Next: pipa driver with base 0x0A8C000 + QCOM250F node. |
| Hang, no USB log | An access aborted (unclocked or XPU-protected SE). Read the last `touch:` line on the panel with the camera. |

## Not verified
- Whether ClockDxe/SPIDxe or another driver gates the QUP clocks at ExitBootServices. ClockDxe.efi has no ExitBootServices strings; SPIDxe and the others were not checked. Windows-side proof is still needed.
- The actual SE3 rate if the RCG is in DFS mode. CLK_SEL 0 picks DFS level 0. The rate ClockDxe reports is logged, but under DFS the real SCLK may differ.
- The SE_HW_PARAM_0 FIFO-depth field width (falls back to 16).
- No bootloader reset before the read. If the ID does not match, the next step is the Novatek bootloader reset (0x69 to SWRST_N8). ruan's DT has no `novatek,swrst-n8-addr`, so pipa's 0x03F0FE is unconfirmed for ruan.
- gpio54 has a DT camera function (`cci_i2c_scl2`, cci_scl2_active). The touch node uses it as its IRQ, so it is set to a GPIO input here. That is harmless in UEFI, where the camera is unused.

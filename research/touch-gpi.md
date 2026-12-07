# Touch over GPI DMA (and the bit-bang path that already works)

2026-12-03. Code written and syntax-checked (clang `-fsyntax-only -Werror` with the RuanTest flags from `out/touchprobe-build.log`). **Not built into an image and not tested on the tablet.** Tags: **V** = verified (source or local file), **I** = inference.

## Headline: FIFO mode cannot be "copied" from macOS, because macOS does not use FIFO either
- V: the macOS USB logs (`macOS/logs/usb-20261127-*.log`, `usb-20261130-*.log`, 13 boots) all show this sequence:
  1. `focaltech: geni proto=01`
  2. `cannot use serial engine: the serial engine's FIFO interface is disabled`
  3. `falling back to bitbang`
  4. `bitbang_init in=0a out=0b`
  5. `chip answers on pins driven by hand`
  6. `touch screen ready`

  `.planning/research/fable-2026-12-02/logs-crashes-hw.md` says the same.
- So IF_DISABLE=1 under macOS too. Nothing in their boot path enables FIFO: no SE firmware load and no different QUP DXE.
- macOS touch works by **bit-banging SPI on gpio10-13 as plain TLMM GPIOs**: MISO 10, MOSI 11, CLK 12, CS 13, mode 0. The register writes themselves pace the clock, at roughly 1-3 MHz (`RuanTouch.c` `bitbang_fast_transfer`, L688). The macOS notes say this costs about 19 polls/s idle.
- This is the only device-proven path. It needs no GPI, no SMMU, no QUP DMA and no SE clocks, only TLMM MMIO (0x0F100000).
- Device-proven Novatek facts from `hakios.novatek_ruan.h`, which differ from pipa:
  - The identify sequence is:
    1. `ENG_RST` 0x7FFF80 = 0x5A, then wait 11 ms
    2. `SWRST_SIF` **0x1FB43E** = 0x69, then wait 5 ms (pipa uses 0x03F0FE)
    3. Set page, then read 0x1FB104
    4. Pass if bytes 3..5 = `32 65 03`
  - The event buffer is at 0x125800.
  - The chip has no flash, so the host must download the firmware (`novatek_ts_fw_boe.bin`) every boot.
  - The IRQ is gpio54, falling edge, latched in TLMM INTR_STATUS and polled.

## GPI facts (for SE3 on ruan)
| Item | Value | Source |
|---|---|---|
| GPI instance | `qcom,gpi-dma@a00000`, reg 0xA00000/0x60000, `qcom,gpi-ee-offset` 0x10000, max-num-gpii 12, gpii-mask 0x3E, **static-gpii-mask 0x01**, ev-factor 2, `iommus = <&apps_smmu 0x416 0>`, dma-coherent, IOVA pool 0x100000/0x100000 | V: `ruan-live.dts` L15741 |
| SE3 dmas | `<&gpi 0 3 1 0x40 2>, <&gpi 1 3 1 0x40 2>` = chid 0 TX / 1 RX, seid 3, proto 1 (SPI), 64 TREs, flags 2 | V: DT L15958 |
| GPII | `static_gpii_no = (2 & 0x1E) >> 1 = 1`, which gives static GPII **0** (mask 0x01). It is not dynamic. | V: downstream `gpi.c` `gpi_of_dma_xlate` / `msm_gpi.h` STATIC_GPII_BMSK 0x1E |
| Register base | `ee_base = gpi-top - ee_offset = 0x9F0000`. All GPII registers, including `gpii->regs` (SCRATCH/QOS/ERROR_LOG), are relative to ee_base. | V: downstream `gpi_probe` L3141, L3249 |

GPII 0 registers:

| Register | Address |
|---|---|
| CH0 / CH1 CNTXT | 0xA10000 / 0xA10080 |
| CH QOS | +0x5C |
| CH SCRATCH0-3 | +0x60..0x6C |
| EV CNTXT | 0xA11000 |
| CH DB0 / DB1 | 0xA12000 / 0xA12008 |
| EV DB | 0xA12100 |
| CH_CMD | 0xA13008 |
| EV_CMD | 0xA13010 |
| TYPE_IRQ | 0xA13080 |
| ERROR_LOG | 0xA13200 |

All from V: `msm_gpi_mmio.h`.

The window is inside UEFI's QUP MMIO map (0x800000/0x300000). V: touch-probe.md.

| Item | Value | Source |
|---|---|---|
| Context layout | CNTXT_0: el_size<<24, chstate[23:20], erindex<<14, dir<<3 (TX=OUT=1), proto 2. EV CNTXT_0: 16<<24, intype<<16, chtype 2. R_LENGTH is in bytes, then base LSB/MSB, RP +0x10, WP +0x18. Doorbell MSB at db+4. Each ring must be aligned to its power-of-2 length. | V: downstream `gpi_alloc_chan`, `gpi_alloc_ev_chan`, `gpi_alloc_ring` |
| Command order | EV ALLOC, program EV context, EV DB = base+len-16 (gives every slot to HW). For each channel: CH ALLOC, program context. Then SCRATCH0 = `!chid<<16 \| proto<<4 \| seid`, QOS = 1, then START. Command completion is the CHSTATE change (Linux waits on the CH_CTRL IRQ, we poll). | V: downstream gpi.c |
| SPI TREs (TX ring) | CONFIG0 {word_len = bpw-4, TX/RX pack bits 24/25, CPOL b13, CPHA b12; d2 = clk_div[11:0] \| clk_src[19:16]; type 0x22 + CHAIN}, then GO {cmd[4:0] (1 TX, 2 RX, 3 DUPLEX), cs[10:8], FRAG b26; d2 = rx_len only for RX; type 0x20; DUPLEX = CHAIN+LINK, TX = CHAIN, RX = IEOB+LINK}, then DMA {addr, len, type 0x10, IEOT on TX}. RX ring: one DMA TRE. | V: upstream `gpi_create_spi_tre`, `spi-geni-qcom.c` setup_gsi_xfer |
| Event | dword2 = len[23:0] \| code<<24; dword3 = status \| type<<16 (0x22 xfer complete, 0x30 immediate) \| chid<<24 | V: upstream gpi.c event structs |
| EL1 access | Linux (HLOS, EL1 under the hypervisor) programs GPII 0 itself on stock. GPII 0 is listed in HLOS's `static-gpii-mask`, so it is HLOS-owned (I: not xPU-locked against EL1). Not proven at UEFI time. The code peeks with reads only before writing. | I |

## Code (new files only)
- `/DATA/tank/ruan-win/uefi-ruan/Platforms/Xiaomi/ruanPkg/Applications/RuanTest/TouchGpi.c`
- `/DATA/tank/ruan-win/uefi-ruan/Platforms/Xiaomi/ruanPkg/Applications/RuanTest/TouchGpi.h`

`EFI_STATUS TouchGpiReadChipId (UINT8 *Id, UINTN Len)` (Len 6..16) does this:
1. **GPI**:
   - Peeks first, with reads only: CH0/CH1/EV context, IRQ status, ERROR_LOG, and SE3 DMA_MODE_EN/GSI_EVENT_EN/SE_IRQ_EN.
   - Allocates 2 pages below 4 GiB. Page 0 holds TX ring +0, RX ring +0x400, TX buf +0x800 and RX buf +0xC00. Page 1 is a 128-entry event ring.
   - Cleans and invalidates with `dc civac` + `dsb sy` around every DMA, so no extra library is needed.
   - If the channels or the event ring are in a stale state, it resets and de-allocates them first.
   - Makes sure DMA_MODE_EN=1 and GSI_EVENT_EN=0xF. Writing these is I (from `geni_se_select_mode`); TZ already leaves DMA_MODE_EN=1.
   - Sets up EV, CH0, CH1 and starts them in the order above.
   - Every transfer is full-duplex: CONFIG0 (8-bit, mode 0, div 2 = 9.6 MHz from 19.2 MHz, DFS 0), GO DUPLEX CS0 FRAG=0, then DMA. The RX DMA TRE is queued and its doorbell rung **before** TX.
   - It polls the event ring for 200 ms per transfer and prints every event.
   - Shortcut: IEOT is also set on the RX DMA TRE (downstream does this, upstream does not), so polling sees an EOT on both channels.
2. **Novatek identify** (the same function over either bus):
   - Raw read of 7 bytes at 0x1FB104 (set page `FF a>>15 a>>7`, then `a&0x7F` + dummy).
   - If it does not match: ENG_RST 0x5A, SWRST_SIF 0x69, then read again.
3. **Bit-bang fallback**: if GPI setup, a transfer or the ID check fails, it switches gpio10-13 to GPIO (CS high, CLK/MOSI low out, MISO in, 6 mA) and runs the macOS loop.

Every wait is bounded: 100 ms per command and 200 ms per transfer. Every step prints a `touchgpi:` line, and every failure prints and returns.

## Integration (RuanTest.c/.inf belong to the other agent)
RuanTest.c, next to `#include "TouchFw.h"` (L29):
```c
#include "TouchGpi.h"
```
In TouchProbe, inside `if (IfDis & BIT0) {` (L881), before its `Print`/`return`:
```c
    { UINT8 Id[7]; Print (L"touch: gpi/bitbang chip id -> %r\n", TouchGpiReadChipId (Id, sizeof Id)); }
```
RuanTest.inf `[Sources]`:
```
  TouchGpi.c
  TouchGpi.h
```
The QUP clocks and the gpio10-13 SPI mux come from TouchProbe steps 1-2, which run before this point. GPI needs the mux. Bit-bang overrides it.

## How to read the result
| Log | Meaning |
|---|---|
| Hang right after `peek GPII0` | The GPII 0 window is not EL1-readable at UEFI time. GPI is out. The bit-bang path is unaffected, but it is never reached in this build, so skip GPI next time. |
| `ev alloc timeout` / `ch alloc timeout` | The GPI does not run commands. GPI core clock (I: possibly `gcc_qupv3_wrap1_core*` is not enough) or EE ownership. |
| `xfer timeout`, err/glob non-zero, or no events | Most likely the SMMU: SID 0x416 is not in bypass, so physical ring addresses fault. Or there is no QUP→DDR interconnect vote in UEFI. |
| `gpi id: xx xx xx 32 65 03 ...` / `NT36532 OK via GPI DMA` | GPI path proven. |
| `NT36532 OK via bit-bang` | Same as macOS. Use bit-bang on Windows. |
| ID all 00/ff on both | The IC is not answering (panel rails/reset). macOS works on the same panel, so check the pin config line. |

## Risks
- **SMMU (biggest GPI risk, I):** the GPI masters through apps_smmu SID 0x416. If the hypervisor/UEFI has not put that stream in bypass, the DMA faults silently (no events). The fallback covers this.
- ENG_RST/SWRST resets the TDDI touch engine. macOS does exactly this while the panel shows its picture and the display survives (V by use), but it has not been tried under the UEFI GOP.
- The GPI state is left running after the call (channels started). That is harmless for Windows, which does not touch GPI today.
- The SE3 `oversampling` value is not known (upstream uses 2 on some QUP versions). That would give 4.8 MHz instead of 9.6, which is still in spec.
- Not checked: whether stock uefi_a ships a Qualcomm GPI DXE. Nothing named gpi/spi/qup was found in `uefi-ruan/Binaries/ruan`.

## Windows driver: what it would need
1. **Bit-bang (recommended first, proven):**
   - Extend the pipa-derived `nt36532spi` driver. Replace its GENI FIFO bus layer with the TLMM bit-bang (map 0x0F10A000..0x0F10D007 plus gpio54's block for the INTR_STATUS latch).
   - Add an ACPI `Memory32Fixed` for TLMM in TCH0. Note that the GPIO driver (QCOM0A0C) would also claim TLMM, so keep both off or share the mapping.
   - Port `nvt_download` (host firmware download, 1 KiB chunks) and the event-buffer read at 0x125800.
   - No PEP, no clocks and no SE are needed.
   - Cost: CPU time for every transfer. 1 MHz-class SCLK makes a 1 KiB firmware chunk take about 10 ms.
2. **Qualcomm qcgpi + SPI KMDF from an SC7280/8cx driver pack:** these need the PEP (QCPEP) for clocks/ICB votes, ACPI `GPI0`/SPI nodes with Qualcomm-private _DSD/resources, and an SMMU configuration (`qcsmmu`). That is a large dependency chain, and the parrot SE/GPI versions may not match. Not recommended.
3. **Own GPI inside the pipa-derived driver:**
   - Port the `TouchGpi.c` sequence: MmMapIoSpace 0xA10000..0xA14000, a contiguous non-cached DMA buffer, and polled events.
   - It only makes sense if this UEFI test shows `NT36532 OK via GPI DMA`, which proves the SMMU stream is passed through. Windows without an SMMU driver keeps whatever state UEFI/the hypervisor left.
   - Gain: real 9.6 MHz SCLK and less CPU than bit-bang.

## Sources
- torvalds/linux master: `drivers/dma/qcom/gpi.c`, `drivers/spi/spi-geni-qcom.c`, `include/linux/dma/qcom-gpi-dma.h`
- cupid-development/android_kernel_xiaomi_sm8450 (lineage-22.2): `drivers/dma/qcom/gpi.c`, `msm_gpi_mmio.h`, `include/linux/msm_gpi.h`, `drivers/spi/spi-msm-geni.c`

Copies of all of these: `/DATA/tank/ruan-win/touch/gpisrc/`.
- `macOS/unixnu-ruan/package/RuanTouch.c` (L117-140 GPIO, L625-712 bit-bang, L1660-1712 bring-up), `hakios.novatek_ruan.h` (L26-27, L140-210, L304-336)

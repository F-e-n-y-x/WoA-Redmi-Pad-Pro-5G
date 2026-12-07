# ruantouchbb: NT36532 touch driver over bit-banged SPI (2026-12-03)

Source: `/DATA/tank/ruan-win/touch/ruan-bb/` (`ruantouchbb.c/.h/.inf/.vcxproj`, `build.sh`).
Built, test-signed and cataloged on Linux, but **never run on the tablet**.

## What it is
- A KMDF 1.33 lower filter under mshidkmdf, bound to `ACPI\RUAN0001` (`\_SB.TCH0` in `windows/acpi/netrani/DSDT_TOUCH.asl`).
- `_CRS` is a single `Memory32Fixed 0x0F100000 / 0x37000` region (TLMM, GPIO 0-54). The driver maps it with `MmMapIoSpaceEx`.
  It refuses any other base, or a region shorter than 0xE000.
- Transport: SPI mode 0 bit-banged on GPIO 10 (MISO), 11 (MOSI), 12 (CLK) and 13 (CS). This is a direct port of UEFI
  `TgBbInit`/`TgBbXfer` (chip id `20 00 04 32 65 03 10` on 2026-12-03) and of macOS `bitbang_fast_transfer`.
  - Outputs use ctl `(2<<6)|BIT9` (GPIO function, 6 mA, OE, no pull), with the level written before the ctl.
  - MISO uses ctl `2<<6`. io bit 1 drives the pin, io bit 0 reads it.
  - Each bit is: write MOSI, read it back, CLK high, read back, sample MISO, CLK low. There is no delay per bit.
- Each transfer runs at `DISPATCH_LEVEL` (KeRaiseIrql), so a thread switch cannot hold CS low. The chip resets
  itself (0xFD) when a transfer drags on. IRQL is raised per transfer, never for a whole download (1 KiB chunks).
- Protocol, host download and HID come from the pipa driver as patched for ruan (`touch/ruan/nt36532spi.c`), with these ruan fixes:
  - Bootloader reset goes to `SWRST_SIF 0x1FB43E`. pipa's `0x03F0FE` was still in the patched pipa `Download()`, which was a latent bug.
  - Identify: a raw trim read (log only), then always `ENG_RST 0x5A`, wait 11 ms, `SWRST 0x69`, wait 5 ms, read again (the macOS order before every proven download).
  - Axes: raw portrait coordinates. ruan macOS boots with `touch_flip`/`touch_swap` = 0; only staged rotation patches set them.
  - ILM/DLM CRC is computed over the image (`nvt_crc32`, macOS-proven), not taken from header `0x18`.
  - `size+1` bytes are written only when they fit inside the image.
  - Points: 65 bytes from `0x125800`, checked with the vendor checksum (`sum(pd[0..63]) + pd[64] == 0 mod 256`).
    A buffer of all `0xFF` is idle and counts as "no contacts", so lifts are still sent.
  - Coordinates are 16 bit (`x = r1<<8 | r2`). The HID logical max comes from fw info `abs_x-1`/`abs_y-1`, used only when `b0+b1 == 0xFF`.
    The default is 15999 x 25599. The physical size is 162.9 x 260.6 mm.
  - Recovery: 12 polls in a row of `0x77` (ESD) or `0xFD/0xFE` (watchdog) start a firmware re-download, at most once every 2 s.
- Polling uses a passive WDF timer re-armed every 8 ms. `ExSetTimerResolution(1 ms)` is held while polling, because
  otherwise an 8 ms relative timer rounds up to 15.6 ms. GPIO54 is mapped but not used yet. A later irq path would
  need the TLMM summary SPI 208 (GSIV 240) or the PDC (54 -> SPI 609).
- Firmware: `\SystemRoot\System32\drivers\nt36532_boe.bin`. The INF copies it there (DIRID 12) and it is listed in the .cat.
  Only BOE is supported; the CSOT fallback was dropped so a BOE panel never gets CSOT firmware.

## Build
- clang-cl on Linux: `/DATA/tank/ruan-win/touch/ruan-bb/build.sh`. It runs `windows/tools/kmdf/build.sh`, then remakes and
  re-signs the .cat with the firmware added. Output in `out/`: `ruantouchbb.sys/.inf/.cat`, `nt36532_boe.bin`,
  `ruantest.cer`, and `DSDT_TOUCH.aml` (iasl: 0 errors). Imports: ntoskrnl, HAL (KfRaiseIrql/KfLowerIrql), WDFLDR.
- The shared `build.sh` must get a **relative** dir. clang-cl treats an input path that starts with `/D` (`/DATA/...`) as a `/D` define
  ("no input files"). The example in driver-build.md, which uses an absolute `/DATA/...` path, hits this.
- WDK/MSBuild: `ruantouchbb.vcxproj` (KMDF 1.33, Release|ARM64). Untested.

## Install (tablet; ask the ROM session first)
`bcdedit /set testsigning on`. Add `ruantest.cer` to the Root and TrustedPublisher stores. Then `pnputil /add-driver ruantouchbb.inf /install`.
UEFI must publish the new DSDT_TOUCH.aml. Debug output in DbgView/kd has the `ruanbb:` prefix: pins, chip id, download, fw info and an `hb:` line every 10 s.

## Untested / risks
- Nothing has run on hardware. Bit-bang speed under Windows MMIO mapping is unknown. A full 240 KiB download is about 2 M
  clock cycles, roughly 1-2 s if the macOS rate holds.
- Every 8 ms poll costs about 70 bytes x 8 bits x 6 MMIO accesses at DISPATCH. That is CPU time even when idle. The GPIO54 irq would fix it.
- The TLMM region overlaps any future GIO0/qcgpio node.

## 2026-12-03 evening: "touch sometimes stops working" (1.0.0.5)
Cause (measured with the new status value): the drop-out recovery re-downloaded the firmware whenever the event buffer
read 0xFD/0xFE for ~100 ms. On ruan that pattern is the firmware's normal idle state, about 2 s after the last touch,
while the reset-state byte (event buf +0x60) stays 0xA3 (normal run). Result: while idle, a ~7 s re-download every ~10 s
(1.0.0.3 status: recoveries=6 in 60 s, all `wdt0xFD`), so touches during a re-download were lost.
Fix: the 0xFD/0x77 pattern only triggers a re-download when the reset-state byte is outside 0xA0..0xAF. Plus a
liveness watchdog: with no contact reported for 2 s, read that byte every 2 s; 3 bad reads in a row -> re-download (at
most every 30 s). A failed bring-up at D0 entry keeps polling, so the watchdog retries it. A dropped HID report (no
pending read) no longer commits the contact state, so a lost lift is re-sent instead of leaving a stuck contact.
After the fix: 1900 polls, 0 recoveries, rst=A3, raw `FD FD FD FD FD FD` (bad checksum, counted as badsum). Touch itself
was not tested in this session (nobody touched the panel).
Status: `HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0001\0\Device Parameters\RuanTouchStatus`, every ~5 s: fw, polls,
badsum, idle (all-0xFF), touches, reports, dropped, lifts, recoveries, last cause, bringups, fails, rst, rstbad,
seconds since the last report, first 6 raw bytes.
Also seen: device start blocks ~6.8 s (Kernel-PnP watchdog 902/903: the firmware download runs in D0 entry).

## 2026-12-03 ~19:55: the 0xFD drop-out is a real firmware death ~1.3 s after every download (1.0.0.7/1.0.0.8)
User: with 1.0.0.5 (no reload) the buffer reads FD under a finger, so FD is not idle: 1.0.0.6+ reload on it again.
Registry knobs in RUAN0001 `Device Parameters` (read at D0 entry): `PollMs` (8), `HostCmd` (0xAE), `FdReload` (1), `ClearLen` (7).
Measured (status `polls` between reloads, idle panel):
| config | polls to FD | wall time |
|---|---|---|
| poll 8 ms, 0xAE, clear 1 B | ~120-150 | ~1.3 s |
| HostCmd 0 (no fw CRC check) | ~150 idle, longer while touched | ~1.2 s idle |
| poll 20 ms | ~65-85 | ~1.3-1.7 s |
| poll 1 ms | ~380-400 | ~1.3 s |
| clear 7 B at +0x60 (macOS) | ~140-200 | ~1.3 s |
So it is time based, not caused by our reads, the CRC-check command or the reset-status clear. The ILM/DLM CRCs we compute
equal the header values (0x1328AF2D, 0xBA4C25F8). macOS logs never show FD (every poll valid, thousands of polls), so
something in the Windows environment differs (display/DDIC state, a pin, power), not the download itself.

## 2026-12-03 ~20:03: faster reload + diagnosis (1.0.0.11)
- Bring-up was 6.8 s, of which the download is 6.7 s (status `dl=`/`up=`). Write-only transfers now skip the per-bit
  read-backs and only write MOSI when it changes (FastDl, default 1): download **2.7 s**, the chip's CRC passes on the first pass.
  That is the floor for Windows' uncached TLMM mapping (~0.65 us per register write); ~1 s would need the GENI SPI engine.
- GPIO54 (report line) was ctl 0 (no pull) under Windows; macOS sets GPIO + pull-up. Now pull-up (IntPull, default 1): the
  line still reads 0, so the chip itself holds it low. FD timing unchanged. Status shows `g54=ctl/io/intr_cfg`.
- No effect on the ~1.3 s death: poll 1/8/20 ms, HostCmd 0, 7-byte clear, INT pull-up. macOS uses the same bit-bang,
  sequence and firmware and shows no FD. Remaining suspects: Windows-side display/DPU state (TDDI) and transfer stalls
  (CS held low by hypervisor/interrupt preemption: "the NT36532 resets itself when a transfer drags on").

## 2026-12-03 ~20:06: ROOT CAUSE of the 0xFD drop-out: slow SPI reads (1.0.0.13)
- Stall check (status `cs=`): every 65-byte point read held CS low **2.2-2.6 ms** (6 MMIO accesses per bit, ~0.65 us
  each under Windows; macOS does the same bit-bang at ~1-3 MHz, i.e. ~0.3 ms). The NT36532 firmware tolerates that
  during REK, then dies (0xFD) as soon as it is in normal run (~1.3 s after boot), whatever the poll rate.
- Fix: reads without the MOSI/CLK read-backs (FastRd, default 1; Device-memory accesses stay in order): CS low
  ~1.1-1.3 ms. Result: 1800+ polls, **0 reloads**, rst=A3, badsum 10 (only around boot). Was ~1.3 s alive / reload loop.
- Display ruled out: INTF1 frame count (0x0AE360AC, read-only, DpuProbe=1 once) advanced 6 frames in 100 ms
  (60 Hz video mode, counter = uptime x 60). 0x6C / 0xA8 read 0 (offsets not valid for this DPU or count enable off).
- Reload (if ever needed again) is 2.7 s with the fast write path. Knobs kept in Device Parameters: PollMs, HostCmd,
  FdReload, ClearLen, FastDl, FastRd, IntPull, DpuProbe.

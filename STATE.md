# Windows on ruan: STATE

Updated 2026-12-02 (review session). Owner: windows/ (see AGENTS.md). Plan: README.md. Nothing has been booted, flashed or partitioned yet.

## What exists and where
| Thing | Path | Status |
|---|---|---|
| UEFI + ACPI + Shell boot image (Android boot v4: gzip(BootShim+FD)+DTB) | `/DATA/tank/ruan-win/out/uefi-acpi.img` (2125824 B, sha256 `558362c0…deb81`) | built 2026-12-02 21:56, **host-verified, not booted** |
| Build tree (copy of unixnu-work.old/uefi-ruan; macOS tree untouched) | `/DATA/tank/ruan-win/uefi-ruan` | build: `. .venv/bin/activate && python3 build_uefi.py -d ruan` (do NOT use macOS/uefi/build-ruan.sh: it rsyncs `--delete` over ruanPkg) |
| Build logs | `/DATA/tank/ruan-win/out/w1b-build.log` (first build), `w1c-build.log` (current) | exit 0 |
| Tree changes vs the macOS UEFI | `windows/uefi/ruanPkg-changes.patch` (incl. RuanTest app), `windows/uefi/silicon-changes.patch` (boot options, USB/fastboot backstop) | durable copies |
| ACPI sources | `windows/acpi/netrani/*.dsl, DSDT_Minimal.asl, AcpiTables.inf` | all 7 compile with iasl 20250404, 0 errors; build-tree .aml byte-identical to a fresh compile |
| WinPE/GPT plan | `W2-winpe-and-gpt.md` | paper only, nothing run |
| Research | `research/ecosystem.md`, `research/local-uefi.md` | web claims not re-verified here except the items below |

`windows/uefi-acpi.img` (named in the session prompt) does not exist; `*.img` is git-ignored anyway. The image lives only in /DATA/tank/ruan-win/out/.

## Review findings (2026-12-02)
Fixed (both would have broken the ladder; found by reading the code, not on device):
1. **Shell was unreachable.** Silicium's `MsBootOptionsLib` registers only "Internal Storage", "USB Storage" and hidden FFU/Mass Storage; it never adds a Shell option (PcBdsPkg's PcdShellFile is not used by this lib). Fix: `QcomPkg/Library/PlatformBootOptionsLib/PlatformBootOptions.c` now adds an ACTIVE "UEFI Shell" (Shell.inf GUID 7C04A583-…). Boot order: Internal Storage → USB Storage → UEFI Shell. `strings BdsDxe.efi` shows "UEFI Shell".
2. **ACPI tables would never install.** `ruan/AcpiTables.inf` FILE_GUID was `7E374E25-…-06CE`; AcpiPlatformDxe only reads `PcdAcpiTableStorageFile` = `…-06CD` (all 39 other Silicium-ACPI platforms use 06CD). Fixed to 06CD; the FFS now holds 7 RAW sections (the 7 .aml).

Checked and true:
- Image = boot header v4, kernel gzip = 112-byte BootShim + the exact 3 MiB `SILICIUM_UEFI.fd` (byte-compared). FD_BASE 0xA7100000, size 0x300000 (ruan.toml), same as the macOS Mu-ruan.img.
- FV contains AcpiTableDxe, AcpiPlatformDxe, AcpiTables, Shell, BootManagerMenuApp, IortDtDxe.
- No disk fall-through to macOS: this tree has no XnuLoader/payload code, sda22 is APFS and the UEFI has no APFS driver. "Internal Storage" only boots a FAT ESP with `\EFI\BOOT\BOOTAA64.EFI`, none known on UFS. W1b's "BdsDxe boots from disk (UniXNU loader)" was wrong.
- UEFI variables are RAM-emulated (`PcdEmuVariableNvModeEnable TRUE`): no NV writes to UFS.
- ACPI values vs `macOS/docs/hardware/private/ruan-live.dts`: GICD 0x17200000, GICR 0x17260000 stride 0x20000, MPIDR n<<8, timer PPIs 13/14/11 → GSIV 29/30/27, MMIO timer frame0 0x17421000/0x17422000 SPI 8/6 → 40/38, UFS 0x1d84000 SPI 0x109 → 297 + SMMU stream 0x20 + dma-coherent, dwc3 0xa600000 SPI 0x85 → 165 + stream 0x80, GENI UART 0x98c000 SPI 0x25c → 636. CPUs: 0-3 A55, 4-7 A78. FADT: HW-reduced, PSCI via SMC.

Corrections to earlier notes:
- GTDT Non-Secure EL2 timer = 0x1A (26), copied from Kodiak; the DT's 4th timer PPI is 12 → **28**. Windows runs at EL1 under Gunyah, so likely harmless; kept as-is, now counted as guessed.
- IortDtDxe does **not** add an IORT; it only sets CacheCoherency on the XBL DT's UFS IORT node. No duplicate-IORT risk (W1b's failure note was wrong).
- SPCR points at the GENI UART, but `msm_geni_serial.con_enabled=0` and no UART pads are known: no serial output to expect. Output = panel only.

Still guessed / untested: IORT layout, PPTT caches, DSDT UFS `_HID` "QCOM24A5", APIC TRBE + FACP Hypervisor ID from Kodiak, no MCFG/DBG2/CSRT/PEP. See also the research results below.

## Research results (Opus agent, 2026-12-02, primary sources; raw fetches in /tmp/w2res/, not durable)
- **GPT fix (Verified):** Aloha `InstallationGuides/GPTErrata.md`: as root on Android, `gdisk /dev/block/sdX`, keys `x j <Enter> k <Enter> w y`, every LUN until gdisk errors. nabu's `common` does the same: `printf 'x\nj\n\nk\n\nw\nY\n' | gdisk "$d"` (port only that line; the rest of `common` unmounts everything and its `restoregpt` loads nabu's GPT). `j`/`k` with defaults move the entry arrays flush to the headers and close the slack. sda (32 entries = 1 sector, N=30535680): firstUsable 6→3, lastUsable 30535674→30535677, backup entries 30535675→30535678; entries/GUIDs unchanged. Sector size taken from the device (4096 OK).
- **KernelErrataPatcher is already built in** (SiliciumPkg links KernelErrataPatcherLib into BdsDxe; NetraniPkg enables the ACTLR_EL1/AMCNTENSET0/GICv3-no-IRM patches; covers 24H2).
- **Gunyah watchdog:** uke (live repo github.com/katty-projects/uke-woa-dualboot) has `UkeGunyahWdtDxe.c` (SMCs 0x86000008(0xffff,30000), 0x86000005(2), 0x86000007) and it also switches dwc3 to host mode at ExitBootServices. Upstream Silicium has no Gunyah code and peridot boots Windows, so the 30 s reset is unconfirmed for ruan.
- **Minimal ACPI that boots Windows (peridot):** SSDT, APIC, DBG2, DSDT, FACP, GTDT, PPTT. No IORT/SPCR/MCFG/CSRT. → for WinPE, try **without our guessed IORT** first.
- **HIDs:** UFS `QCOM24A5` (+ `CC_010901`), single region 0x01D84000/0x1C000, `_CCA 1`, in lisa/peridot/uke (our DSDT has two regions: align to the single one before WinPE). USB: `PNP0D10` (XHCI, uke) or role-switch `PNP0CA1`. Inbox `storufs.inf` claims QCOM24A5/CC_010901 (seen on amd64 22621; ARM64 inferred).
- garnet (same SoC) still has ACPI commented out and "Windows Boot ❌": nobody has Netrani tables yet.

## Open questions
- Does the ABL still `fastboot boot` this image (same layout as the macOS Mu-ruan.img that booted)? Step 1 answers it.
- WinPE delivery (W2 §1.3): USB host does not work in this UEFI → RAM-disk payload, or a disk ESP (partition change, ask first). uke's dwc3 host-mode switch is a lead.
- Other LUNs' count/sector size and GPT backups (W2 G1/G2) not done yet.

## Step ladder
| # | Step | Status |
|---|---|---|
| 1 | `fastboot boot` uefi-acpi.img: logo/boot menu on the panel, ends in the UEFI Shell | **PASS 2026-12-02 22:03** |
| 2 | ACPI + memory map. No keyboard in UEFI (no USB host/touch), so each check is its own image whose Shell boot option runs one command: `out/uefi-acpi-acpil.img` (`acpiview -l`), `-acpiall.img` (`acpiview`, error count at the end), `-memmap.img` (`memmap`) | 2a `acpiview -l` **PASS 22:17**; 2b full parse 49 errors/0 warnings (22:50); 2c memmap 6159 MB (22:50) |
| 3 | WinPE ARM64 from a RAM disk pushed over USB | **PASS 2026-12-02 23:26: Windows kernel boots, WinPE + Windows Setup GUI on the panel, stable 10 min** |
| 4 | Windows installed on UFS, boots to the desktop | **PASS 2026-12-03 ~03:45** (UFS: inbox storufs) |
| 5 | Input: touch NT36532 SPI / USB host (OTG keyboard+mouse) | next |

## First test commands (Part 2, RAM-only, only after the user confirms the tablet is free)
```
fastboot devices                                  # expect <redacted>
fastboot -s <redacted> getvar battery-voltage        # note it; low battery explains resets
# if the user entered fastboot by hand (Power+Vol-down): fastboot -s <redacted> reboot bootloader, once
fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-acpi.img
```
Expected: Silicium logo, ~3 s, "Internal Storage"/"USB Storage" fail fast, then the Shell prompt. Volume Up during the logo opens the Boot Manager menu with "UEFI Shell" as a fallback.
In the Shell: `acpiview -s` must list XSDT FACP DSDT APIC GTDT IORT PPTT SPCR; `acpiview -t FACP` X_DSDT non-zero; `memmap` for the map.
Failures: black panel → note battery, power-cycle; hang after logo with no Shell → retry with IORT/PPTT dropped from AcpiTables.inf.
Afterwards: hold Power+Vol-down to park the tablet in fastboot (`fastboot reboot bootloader` from the Shell isn't possible).

## Results log
- 2026-12-02 22:03 step 1, `uefi-acpi.img` (sha 558362c0), battery 4221 mV: **UEFI Shell reached** on the panel (user photos macOS/testing/20261202_220409.jpg, _220526.jpg). Startup mapping table lists UFS block devices VenHw(D33F1985-F107-4A85-BE38-68DC7AD32CEA)/HD(1..77,GPT) and VenHw(4BA1D05F-088E-483F-A97E-B19B9CCF59B0)/HD(1..5,GPT), then "Press ESC ... startup.nsh", then `Shell>`. No FSx mappings seen. Nothing written to the tablet.
- Shell args: Silicium MsBootOptionsLib now registers "UEFI Shell" itself with LoadOptions `RUAN_SHELL_ARGS` (`Shell.efi -nomap -noversion <cmd>`); the PlatformBootOptions.c change was reverted. Patches: `uefi/silicon-changes.patch`.
- 22:12 first `acpiview -l` image: "'acpiview' is not recognized" (photo 20261202_221229.jpg). Cause: ruan.dsc declared AcpiViewCommandLib but did not link it into Shell.inf as a `NULL|` command lib. Fixed. This also proved the LoadOptions command-line path works.
- 22:17 step 2a, `uefi-acpi-acpil.img`, battery 4218 mV: **Installed tables: RSDP XSDT FACP DSDT APIC GTDT IORT PPTT SPCR BGRT** (photo 20261202_221750.jpg). All 7 of ours are installed by AcpiPlatformDxe; BGRT is from the boot logo.
- Auto-return to fastboot (user asked for no more button presses): QcomPkg PlatformBootManager.c now arms a 90 s timer in BdsEntry that sets the PMIC reboot reason to "bootloader" (BootResetCore.h copied from macOS/unixnu-ruan/package; SPMI 0xC400000/0xC42D000/0xC440000/0xC500000 are inside MemoryMapLib's AOSS device map) and then does a cold reset. If the mark fails it is a plain restart into Android. **Works on device:** booted 22:20:52, back in fastboot 22:22:29 without buttons; RuanTest shows "bootloader mark rc=0 (00 -> 04)".

## Test loop (hands-free, since 2026-12-02 22:47)
`windows/tools/ruan-test.sh [img]` (default `/DATA/tank/ruan-win/out/uefi-ruantest.img`): fastboot boot → **RuanTest** app (ruanPkg/Applications/RuanTest, first active boot option) runs the Shell commands in `mCommands[]` (console text hooked into RAM), takes a GOP screenshot, signals `gUsbControllerInitGuid` (Qcom only does that in BDS OnDemandConInConnect), serves a **read-only RAM disk** as USB mass storage LUN 0 for 90 s (all other LUNs cleared, UFS never assigned), then PMIC "bootloader" mark + reset → fastboot. `tools/ruan-fetch.py` (pyusb venv /DATA/tank/ruan-win/tools/.venv) reads it over USB Bulk-Only (INQUIRY/READ CAPACITY/READ(10) only, tablet serial <redacted> + "RUANLOG1" magic checked) → `windows/logs/<time>/log.txt` + `screen.png`; raw disk in /DATA/tank/ruan-win/logs/. Linux's own usb-storage scan stalls (device answers GET MAX LUN = 240), hence the direct reader.
Camera: DroidCam 192.168.10.25:4747 (one client only) relayed by /DATA/tank/ruan-win/tools/camrelay.py on this PC: http://192.168.10.10:8090/ (live), /latest.jpg (frame).

## ACPI validation (acpiview on device, log windows/logs/20261202-224954)
- 49 errors, 0 warnings: 8x APIC TRBE interrupt (Kodiak 0x500B) → **fixed to 0**, verified 23:03 run (windows/logs/20261202-225721); 39x PPTT cache nodes without sizes/valid flags (Kodiak template; fill real SM7435 cache data later); 1x PPTT type-2 ID structure deprecated; IORT rev E not parseable by this acpiview (peridot boots without IORT anyway).
- FACP from photos: checksum OK, X_DSDT 0xFBE9C098 (patched), HW_REDUCED_ACPI=1, ARM_BOOT_ARCH=1 (PSCI).
- Memory map: 6,159 MB total, 6.04 GB Available, ACPI_Recl 2 pages, Reserved 1.96 GB (HYP/PIL/TZ/display/kernel holes).

## Step 3: Windows boots (2026-12-02)
- Image: Win11 IoT Enterprise LTSC 2024 eval ARM64 en-us, 26100.1742 (`/DATA/tank/ruan-win/w2/iso/`, from MS CDN via fwlink 2269595). SHA256 3DCDBA9C...32E8 differs from MS's PDF value CCEC358A... (other refresh); `bootaa64.efi`/`bootmgr.efi` MS Authenticode verified, `boot.wim` passes `wimlib-imagex verify` (index 1 WinPE, 2 Setup, boot index 2).
- UEFI `out/uefi-pe.img`: ACPI set **without IORT**, DSDT_PE (UFS0 + USB0 `_STA` 0: no UFS access from Windows = no 24H2 GPT rewrite; no XHCI while dwc3 is in device mode). RuanTest LUN1 push disk (1.5 GiB RAM), PMIC bootloader mark before StartImage.
- Tools: `tools/build-pe-img.sh A|B` (GPT+FAT32 image from the ISO, files only), `tools/ruan-pe.sh <img> [min]` (boot, push via `PUSH=` in ruan-fetch.py, camera recording at 2 fps to /DATA/tank/ruan-win/cam/<run>, catch a second log, wait for fastboot). PC side: `usb-storage` quirk `05c6:f000:i` (set at runtime in /sys/module/usb_storage/parameters/quirks; redo after a PC reboot).
- Dummy push (23:19): FAT found on the pushed image, LoadImage of a fake file = Unsupported (as expected).
- **Stage A (23:23, 93 MiB, no boot.wim):** Windows Boot Manager runs from the RAM disk and draws "Recovery: A required device isn't connected or can't be accessed" (expected without boot.wim); reset ~75 s later landed in fastboot (PMIC mark works for Windows-side resets).
- **Stage B (23:25, 675 MiB with boot.wim, push ~30 s at ~22 MB/s):** Silicium logo → **Windows Setup window on the blue Setup background** within ~1 min, stable for the whole 10-min recording (camera frames /DATA/tank/ruan-win/cam/pe-20261202-232532). So: winload + KernelErrataPatcher + ntoskrnl + HAL + our ACPI (APIC/GTDT/FACP/PPTT/SPCR/DSDT_PE) + Gunyah are OK, basic display works. Gunyah watchdog did NOT bite in 10 min (the uke WDT DXE is not needed so far).
- Setup waits for input: no touch/keyboard driver yet. To leave it: hold Power (+Vol-down); the PMIC mark sends the reset to fastboot.

## Next (proposed)
1. Input: unhide USB0 + switch dwc3 to host mode at ExitBootServices (uke's UkeGunyahWdtDxe does this) → USB keyboard/mouse via OTG hub. Or automate WinPE with a startnet.cmd added to boot.wim offline (`wimlib-imagex update`), no input needed.
2. Install target: user allows backing up and reusing the macOS partition sda22 (2026-12-02). Before any UFS write: read-only backup of sda22 + every LUN's GPT (RuanTest could expose UFS LUNs read-only through a write-rejecting BlockIo wrapper), then the GPT errata fix (W2 §2.3) on all LUNs.
3. UFS under Windows: QCOM24A5 + inbox storufs (uke needed its own ukeufs.sys).

## WinPE diagnostics + stability (2026-12-02/03 night)
- `windows/winpe/` (winpeshl.ini + ruan/*.cmd) goes into an exported WinPE index 1 (`/DATA/tank/ruan-win/w2/diag/boot.wim`) with `timeout.exe`/`findstr.exe` (+ .mui) copied from install.wim (WinPE lacks them) and the SYSTEM hive with CrashControl AutoReboot=0 (hivexsh). `tools/build-pe-img.sh D` packs it; output read by camera (big Consolas console font set via HKCU\Console).
- Seen on device: Windows 10.0.26100.1742, **8 CPUs ARM64**, wpeinit rc=0 in ~6 s, `pnputil /enum-devices /problem` = **0 problem devices** (UFS/USB hidden in this DSDT).
- **Real bug fixed: GTDT timer flags.** With Always On=0 (Kodiak copy) Windows' clock stalled (console time advanced 25 s per 150 s real). Set Always On=1 on all four architected timers (as Kailua/Waipio under Gunyah) → clock runs at real rate.
- Gunyah watchdog: RuanTest calls control(disable)=1 (refused), bite 300 s=0, bark 300 s=0, ping=0 before StartImage; a later busy WinPE ran >5 min with no reset.
- "Deaths" ~30 s after pnputil/ping in earlier runs were **my script**: `type | findstr` with findstr.exe missing ended diag.cmd early and start.cmd then ran `wpeutil reboot`. With findstr added and no auto-reboot the system stays up at the prompt (camera 00:33).

## UFS backup + GPT errata prep (2026-12-03 00:45-01:00)
- RuanTest now exposes UFS LU0-LU5 as USB LUN 2-7 through a wrapper (reads pass through, writes refused unless the RUAN_GPT_WRITE=1 build, and then only LU1-7 and only outside [FirstUsable, LastUsable]). USB window stays open while the PC reads. BDS backstop 3600 s. PC needs GET MAX LUN before the first CBW (Qualcomm MSD).
- `tools/ruan-backup.py` (read-only) → `/DATA/tank/ruan-win/backup/20261203/` (+ copy on /DATA/blue/ruan-win-backup/20261203): per LU primary GPT area, backup tail, partition list; **sda22 `unixnu` full image 34359717888 B, sha256 8e669d0ab1b98052f72780b8a6014f28c5f0cd0a768e40930a96fb70cb5dfa9a** (~40 MB/s).
- LUs (all 4096-B sectors): LU0 30535680 blocks/22 parts (= the 2026-11-19 `sda-primary.new.bin` layout byte for byte from LBA 1), LU1 3072/5, LU2 3072/5, LU3 8192/3, LU4 720896/77 (96 entries), LU5 8192/5. All have entries at LBA 2 and first usable 6 (the slack the 24H2 bug uses).
- `tools/gpt-errata-offline.py`: rebuilds each LU's GPT areas in a sparse file, 4096-B loop device, exact Aloha keystrokes `gdisk x j <Enter> k <Enter> w Y`, `sgdisk -v` = OK for LU1-5. Changes: LBA 1 + backup entries/header (LU1/2/3/5: first usable 6→3, last +3; LU4: 6→5, 720890→720891); entries unchanged. Blocks in `backup/20261203/errata/luN-errata.json`.
- `tools/gpt-errata-apply.py` (APPLIED 2026-12-03 01:16, see below): needs the RUAN_GPT_WRITE build; per LU checks the live GPT still equals the backup, skips LBA 0, writes tail blocks then LBA 1, reads back. `DRY=1` = check only.
- Prepared for the storufs test (after the errata fix): `acpi/netrani/DSDT_UFS.asl` (UFS0 present, single region 0x01D84000/0x1C000, _CID CC_010901; USB0 hidden), WinPE hive `SYSTEM.ufs` with partmgr SanPolicy=3 (OfflineAll: disks seen but not mounted/written).

## GPT errata fix APPLIED (2026-12-03 01:16, user OK)
- Second backup copy verified first (/DATA/blue/ruan-win-backup/20261203, sha256 OK, GPT dumps identical).
- `uefi-gptfix.img` (RUAN_GPT_WRITE=1, source switched back to 0 afterwards) → dry run: all LUs matched the backup → apply LU1-5: tail blocks then LBA 1, read-back OK (`windows/logs/errata-apply.log`).
- Independent re-dump (`backup/20261203-after-errata`): `sgdisk -v` OK on LU1-5, partition entries unchanged; LU1/2/3/5 usable 3-(end-3), LU4 5-720891; LU0 untouched (6-30535674).
- Full cold boot afterwards (PBL → XBL on LU1/LU2 → ABL) reached fastboot at 01:19:48 (slot a): bootloaders accept the new headers.
- Restore if ever needed: write `luN-primary.bin` LBA 1 block and `luN-backup-tail.bin` back from /DATA/tank/ruan-win/backup/20261203 the same way (gpt-errata-apply.py with swapped inputs).

## Windows sees the UFS (2026-12-03 01:23)
- `out/uefi-ufs.img`: ACPI with DSDT_UFS (UFS0 QCOM24A5/_CID CC_010901, one region 0x01D84000/0x1C000, SPI 297, _CCA 1), no IORT, USB0 hidden. WinPE `boot-ufs.wim`: hive SYSTEM.ufs (SanPolicy=3 OfflineAll, AutoReboot=0), script `windows/winpe/ufs-test/`.
- **Inbox storufs works**: `diskpart list disk` = 6 GPT disks, all Offline as intended: Disk 0 116 GB (LU0), 1/2 12 MB (LU1/2), 3 32 MB, 4 2816 MB, 5 32 MB. pnputil: no problem devices. Camera: `windows/logs/pe-20261203-012201/cam-diskpart.jpg`. (uke needed its own ukeufs.sys; ruan does not, so far.)
- To do right after: re-dump all GPTs and compare with `backup/20261203-after-errata` (24H2 rewrite check).

## Install attempt (2026-12-03 02:10-02:46, user OK) — state for the next session
Done on the tablet:
- LU0 GPT rewritten (4 blocks, read-back OK, `install/lu0-newgpt.json`): entry 22 `esp` 22147072-22223871 (EF00, GUID ba4e4483-4ab9-4a8b-ab1b-aaeea688ee9c), entry 23 `win` 22223872-30535674 (0700, c5af640e-c413-4dbd-a10a-79627bb2014b). Entries 1-21 unchanged. Cold boot → fastboot OK. sda22/unixnu macOS root is GONE from the tablet (backup: backup/20261203/lu0-unixnu.img + /DATA/blue copy).
- ESP written (empty FAT32, 4K sectors) and the ntfs-3g/wimlib NTFS image's allocated clusters (9.8 GiB, `install/win-runs.json`) written to `win`; sampled read-back OK.
Problem:
- In WinPE (uefi-win.img + `winpe/install/` script) the ESP is seen fine (FAT32, Hidden) but **`win` shows as RAW** (31 GB, all free): Windows does not mount the ntfs-3g-made 4K-sector NTFS, although its boot sector is normal (bps 4096, spc 1, FRS 4096, MFT cluster 4). So the label check aborted before bcdboot (by design); ESP still empty.
- diskpart fixes found: no `mountvol /N`; order `online disk, rescan, select disk 0, attributes disk clear readonly` → disk becomes writable (Read-only: No); assign letters then works.
Next (proposed): let Windows make the NTFS: rewrite LU0 GPT once more into `esp` + `win` (NTFS, ~24 GiB) + `stage` (FAT32 ~7.7 GiB, holds install.swm split <4 GiB, written from the PC with mkfs.vfat/mcopy image); allow `stage` in RUAN_INSTALL_WRITE; WinPE: format win NTFS, `dism /Apply-Image /ImageFile:T:\install.swm /SWMFile:T:\install*.swm /Index:1 /ApplyDir:W:\ /Compact`, copy unattend to W:\Windows\Panther, SanPolicy via reg load, bcdboot, testsigning, remove EFI\Boot; later delete `stage`. Script edits: always normalize CRLF before patching .cmd files (two runs were lost to that).

## Install v2 (2026-12-03 02:50-)
- LU0 GPT now: 22 `esp` 22147072-22223871, 23 `win` 22223872-28962810 (25.7 GiB), 24 `stage` 28962812-30535674 (6 GiB, FAT32 4K, GUID in install/guids.txt) — `install/lu0-stagegpt.json`, read-back OK. Stage holds install.swm (3.66 GB) + install2.swm + unattend.xml (written 4.3 GB, sampled read-back OK).
- WinPE `winpe/install/diag.cmd` v2: online/rescan/clear readonly, letters S=22 T=24 W=23, label checks, `format W: /FS:NTFS`, `dism /Apply-Image ... /Compact`, unattend → W:\Windows\Panther, offline SanPolicy=3, bcdboot, testsigning, remove EFI\Boot; full log copied to T:\ruan-install-log.txt (read it from the PC: ruan-backup.py --part stage + mtools).
- **Install v2 SUCCEEDED (03:05-03:10)** after two fixes: (1) WinPE must keep the default SanPolicy=1 (with OfflineAll the onlined disk stays read-only: "Cannot format. This volume is write protected"); the script now offlines disks 1-5 first and onlines only disk 0. (2) Windows formats `win` itself (ntfs-3g 4K NTFS was RAW). Log (T:\ruan-install-log.txt, read from the PC): format OK, `dism /Apply-Image /Compact` rc=0 in 4.6 min, unattend → Panther, SanPolicy=3 in the installed hive, bcdboot "Boot files successfully created", testsigning/nointegritychecks/recoveryenabled no/timeout 0, EFI\Boot removed, ESP has EFI\Microsoft\Boot\bootmgfw.efi + BCD.
- First boot from UFS: `fastboot boot out/uefi-win.img` (UFS ACPI) → RuanTest: no push → BootEsp (ESP GUID) → bootmgfw.efi. Camera: /DATA/tank/ruan-win/cam/firstboot-*.

## WINDOWS 11 RUNS FROM UFS (2026-12-03 ~03:45)
- 1st boot (uefi-win.img → RuanTest BootEsp): "Getting ready" (specialize) ~3 min, then the normal setup restart → fastboot (PMIC mark).
- 2nd boot (same image): unattend skipped OOBE, autologon `ruan` → **Windows 11 IoT LTSC desktop + Start menu on the panel** (photo windows/windows-desktop.jpg, user photo). Inbox storufs boots it; basic display (GOP framebuffer).
- To boot Windows now: tablet in fastboot → `fastboot boot /DATA/tank/ruan-win/out/uefi-win.img` (RuanTest waits 120 s for a PC push, then starts Windows from the ESP). Every reset lands in fastboot (PMIC mark).
- Not working yet: touch (NT36532 over SPI needs GENI SPI + TLMM GPIO + touch drivers — none exist for SM7435), USB (hidden in ACPI; dwc3 is in device mode), Wi-Fi, audio, GPU accel, battery/buttons.

## Public repo
https://github.com/F-e-n-y-x/WoA-Redmi-Pad-Pro-5G (PRIVATE since 2026-12-04 21:13 on user request; created 2026-12-03; updated e9647b1 = tracked windows/ files minus testing/): copy of windows/ (README there is the public one; PLAN.md = this README). Staging clone: /DATA/tank/ruan-win/gh-woa.

## Input status (2026-12-03 ~05:00)
- **USB host** (`out/uefi-usb.img`, `uefi/usb-host.patch`, DSDT_USB): Windows binds usbxhci + root hub (xHCI 1.10, no problem codes) but no device ever connects (`research/usb-diagnosis.md`). Suspect PHY low-power/ref clock lost at ExitBootServices (UsbConfigDxe) or VBUS/role. Next: print PORTSC1 (0x0A600420) + GUSB2PHYCFG (0x0A60C200) 2 s after the switch with a hub plugged (camera), then keep PHY awake at EBS.
- **uefi-ctl.img hang (05:34)** after the usb diag, in the 5 s hold before StartImage. Fix in `out/uefi-ctl2.img` (`uefi/ruan-control-fix2.patch`): switch last, TPL_NOTIFY over switch/diag/hold, all PORTSCn + Supported Protocol caps at t+0 and t+3s. See RUAN-CONTROL.md "Fix 2". Not tested.
- **Touch probe** (`out/uefi-touchprobe.img`, `uefi/touch-probe.patch`, `research/touch-probe.md`), run 04:51 (log `logs/touchprobe-0451/`): QUP wrap1 + SE3 clocks on (19.2 MHz), gpio10-13 → SPI func (ctl 0x84), SE fw rev 0x102 proto SPI, **but IF_DISABLE=1: SE3 is GSI-only (FIFO disabled)** → pipa's FIFO-polling driver cannot work as is. Options: (a) GPI DMA (Qualcomm qcgpi + GSI programming: big), (b) reload SE3 QUP firmware in FIFO mode (qupv3fw.elf from vendor; check if SE is not secure-locked), (c) check the other SE/wrapper.
- **Touch driver** (`research/touch.md`): ruan-patched pipa NT36532 source in /DATA/tank/ruan-win/touch/ruan (patch nt36532spi-ruan.patch), stock BOE firmware in /DATA/tank/ruan-win/touch/fw, `acpi/netrani/DSDT_TOUCH.asl` (TCH0). Needs a Windows VM with the WDK to build. Blocked by the GSI-only finding above.
- Wi-Fi (WCN6750): `research/wifi.md`: only lisa (SM7325) runs it, via SC7280 drivers (qcscm/qcpil/qcipc/qcglink/qcipcrouter/qcsmmu/qcpep/qcsubsys/qcwlan) + merged wpss.mbn; ruan firmware in NON-HLOS image/qca6750 (WLAN.MSL.2.0 vs lisa MSL.1.0.1). Weeks-months, low odds; USB Ethernet is the realistic RDP path.
- Planned WinPE tweak session (not done): Run key `shutdown /r /t 1200` (auto-restart → fastboot), RDP on (fDenyTSConnections=0), firewall off.
- **Touch FIFO switch (2026-12-03 05:45, `out/uefi-touchfifo.img`, `research/touch-fifo.md`, TouchFw.c): writing SE3 `SE_FIFO_IF_DISABLE` (0x0A8C000+0x2008) → "Synchronous Exception at 0xFBB16758"** (user photo 20261203_055114). The register is protected (TZ/Gunyah); SE3 stays GSI-only. **Touch therefore needs GPI DMA** (Qualcomm GPI/GSI on QUP wrapper 1 for the pipa-style driver, or an SPI-over-GPI implementation), or a different route (e.g. ask TZ via SCM to load SE fw in FIFO mode — unknown). RUAN_TOUCH_FORCE back to 0; TouchSeFifoEnable() still compiled in (only runs with touch_probe=1).
- USB host: uefi-ctl2.img (host switch last before StartImage, all PORTSC printed) — result still pending (user missed the screen twice).

## OPEN TASKS (2026-12-03 06:00, in priority order)
1. **USB host**: uefi-ctl2 result (05:57, photo 20261203_055716): port1 USB2.0, port2 USB3.0, both PORTSC 0x2A0 (PP 1, CCS 0) → controller OK, **no VBUS** (mouse unlit). uefi-ctl3 (06:11, photo 20261203_061119): UsbPwrCtrl rev 10001 ports=1 idx0=0, SetVbusSourceEn(0,1)=Success but detect=0 srcok=0 → no-op backend (ADSP owns Type-C/charger). Next: PMIC OTG boost via SPMI (verify reg + ownership) or OTG adapter with power pass-through.
2. **ruan.cfg on the ESP** (`pc_window=0`, `usb=host`) + **WinPE tweak session**: copy RuanControl.exe (/DATA/tank/ruan-win/out/RuanControl/) to C:\, register logon task (highest privileges), RDP on (fDenyTSConnections=0), firewall off, optional auto-restart Run key. Use the stage-partition WinPE pattern (winpe/install/diag.cmd style, default SanPolicy=1, offline disks 1-5, log to T:\).
3. **Touch**: macOS ALSO sees IF_DISABLE=1 and drives NT36532 by **bit-banging SPI on gpio10-13** (only proven path; research/touch-gpi.md). uefi-ctl4.img runs TouchGpiReadChipId (GPI first, then bit-bang) at boot — check `touch: gpi/bitbang chip id` in the log. Windows plan: pipa-derived driver with GPIO bit-bang via TLMM MMIO (needs VM+WDK). Old note: SE3 is GSI-only and the FIFO switch faults → need GPI DMA (QUP wrapper 1 GPI at DT gpi_dma node) for SPI; or SCM call to load SE fw in FIFO mode. Driver source ready (/DATA/tank/ruan-win/touch/ruan, needs Windows VM + WDK). Firmware /DATA/tank/ruan-win/touch/fw.
4. **Power-on boot menu** without PC: flash UEFI (uefi-ctl*) to the unused boot slot (back up first; ask user; ROM session owns Android) + "Android" menu entry (reset with normal reason / slot switch). User asked for Android/Windows/other selection at power-on.
5. **Superlite**: DISM-remove Edge/Defender/SmartScreen/OneDrive + Ghost-Spectre-style service tweaks (research/lite-windows.md).
6. Wi-Fi (research/wifi.md): long project; USB Ethernet first.
7. Public repo F-e-n-y-x/WoA-Redmi-Pad-Pro-5G: push updates only on request; never DroidCam frames (use user photos from macOS/testing, cropped).
User preferences this session: hands-free tests, continue in this session (do not suggest fresh sessions), use Opus agents (one Fable allowed), multi-agent OK.
8. **Reuse the macOS port** (user, 2026-12-03): macOS/unixnu-ruan/package has working touch (RuanTouch.c + hakios.novatek_ruan.h, same SE3 0xa8c000, needs FIFO mode — find why macOS boot has IF_DISABLE=0), Wi-Fi WPSS (RuanWifiWpss.cpp; per user only the iPadOS build reached scan+connect, macOS no Wi-Fi), Bluetooth, Adreno/Metal glue, RPMh supplies. Mapping in research/macos-reuse.md (agent running).
9. **RDP over the USB cable** (user idea, 2026-12-03): tablet stays in USB device mode; Windows USB function stack (ufxsynopsys) + network function → PC RDPs over the cable, no VBUS needed. Research: research/usb-function-rdp.md (agent running). PMIC OTG boost agent → uefi-ctl5.img / research/usb-otg-pmic.md. uefi-ctl4.img (built, untested): 15 s menu + touch GPI/bit-bang chip-ID probe at boot.
10. **06:25 ctl6 run**: GPI register access hung the bus (no output ~10 s, reset → Android, user video 20261203_062447.mp4). uefi-ctl7.img: GPI skipped, bit-bang only (macOS-proven) + OTG read-only probe (owner + 0x1153/0x1140/0x1544 on PM7250B SID 8; write compiled out RUAN_OTG_WRITE 0). Test ctl7: photo touch lines after start + OTG lines before Windows.
- Android → fastboot without buttons: `adb -s <redacted> reboot bootloader` (USB adb works when the tablet lands in Android).
11. **06:33 ctl7**: OTG probe shows EE0 OWNS PM7250B DCDC (ppid 0x811 apid 498) and Type-C (ppid 0x815 apid 502) → writes allowed. uefi-ctl8.img = RUAN_OTG_WRITE 1 (0x1153 bit1 clear, 0x1140 bit0 set; volatile). Test with OTG adapter + mouse only, no charger. Touch bit-bang result not captured yet (read it via "PC link only" + ruan-fetch).
12. **TOUCH CHIP ANSWERS (06:39, logs/ctl8-0638/log.txt): bit-bang SPI on gpio10-13 reads NT36532 id `20 00 04 32 65 03 10` → "NT36532 OK via bit-bang"**. Next: Windows touch driver = pipa NT36532 protocol + this bit-bang transport (TouchGpi.c TgBbInit/TgBbXfer + macOS RuanTouch.c bitbang_fast_transfer), TLMM MMIO 0x0F100000 mapped by the driver; firmware download (BOE fw in /DATA/tank/ruan-win/touch/fw), polling 8 ms or GPIO54 irq. Build needs Windows VM + WDK.
13. **USB HOST WORKS (06:42, uefi-ctl8.img)**: PMIC OTG boost write (PM7250B SID 8: 0x1153 bit1 clear, 0x1140 bit0 set; EE0 owns DCDC apid 498) + UsbConfig host switch + DSDT_USB (PNP0D10) → OTG mouse lights up when Windows boots and the **pointer works in Windows**. Make RUAN_OTG_WRITE 1 the default for host mode. Next: hub with keyboard + USB Ethernet → RDP.
14. **Touch test packaged**: pe-TOUCH.img (config session + cert import + dism Add-Driver ruantouchbb, log T:\ruan-touch-log.txt) then boot out/uefi-win-touch.img (DSDT_TOUCH RUAN0001 + USB host + OTG) → menu "Windows (USB host)". Run order: research/touch-test.md.
15. **07:07 pe-TOUCH ran**: cfg/RuanControl/RDP on/firewall off/cert ROOT+TrustedPublisher/testsigning OK; **dism /Add-Driver failed 0x80004002** in WinPE → touch driver NOT installed. Next: copy driver dir to W:\ProgramData\ruan\touch and run `pnputil /add-driver ...\ruantouchbb.inf /install` from the first-boot SYSTEM setup.cmd. Account ruan was not admin (UAC only "No") → setup.cmd now adds ruan to Administrators at first boot. Tablet IP 192.168.10.102 (USB Ethernet works).
16. **07:20**: RDP port 3389 OPEN on 192.168.10.102. UAC still only "No" (ruan not admin yet; sign out/in after first-boot service; else read service log). Touch NOT working after pnputil session — next: check Device Manager for RUAN0001 / first-boot log (C:\ProgramData\ruan\*.log via RDP), driver load errors (setupapi.dev.log), TLMM mapping, firmware download. USB host default in uefi-win-touch.img.
17. **Screens analysed (research/screens-20261203.md)**: no admin account exists at all (ruan = standard; UAC has no fields, only "No") → the first-boot SYSTEM service from the config session did NOT take effect (check its log/whether the service ran: W:\ProgramData\ruan\*.log via a read-only partition copy, ruan-backup.py --part win + ntfscat). Touch driver not installed; Device Manager shows one "Unknown device" (likely ACPI\RUAN0001). System: LTSC eval 26100.1742, 8 cores, 8 GB (6.0 usable), Realtek USB GbE. Next: fix admin first — options: (a) debug why the SYSTEM service did not run; (b) offline utilman/sethc swap from WinPE for one SYSTEM cmd at the logon screen (own device, recovery technique) to run `net localgroup administrators ruan /add` + `pnputil /add-driver C:\ProgramData\ruan\touch\ruantouchbb.inf /install`; then check Device Manager for RUAN0001 status + setupapi.dev.log.
18. User has Windows 11 Pro keys (and others) if needed: option to install Pro ARM64 (UUP dump / MS media) instead of the 90-day LTSC eval, or later edition upgrade. Admin-fix session pe-ADMIN.img being built (research/admin-fix.md): utilman IFEO → SYSTEM fix.cmd at logon screen (admin + pnputil touch driver).
19. **User decision 2026-12-03**: keep IoT Enterprise LTSC (leaner); priority = fix admin + install drivers properly (touch).
20. **Long-term goal (user)**: daily-use Windows 11 tablet mode with Wi-Fi, Bluetooth, battery, fast charging, 5G. Order: admin+touch → battery/charging (ADSP pmic_glink: UCSI/battery miniclass) → Wi-Fi/BT (WPSS/WCN6750; iPadOS sequence in research/macos-reuse.md, lisa SC7280 drivers) → 5G modem (MPSS + QMI/MBIM, hardest) → rotation/brightness/sleep (PEP).
21. Utilman/IFEO admin-fix approach was blocked by safeguards — do NOT use it. **Next: clean reinstall** via the proven install v2 flow (stage partition + WinPE format/dism/bcdboot) with a corrected unattend: LocalAccount ruan in Administrators (verify Panther\UnattendGC\setupact.log afterwards), specialize RunSynchronous: pnputil /add-driver C:\ProgramData\ruan\touch\ruantouchbb.inf /install (copy driver dir + cert import in WinPE), keep RDP/firewall/RuanControl/ruan.cfg steps.
22. User wants GPU offload + resolution change: today BasicDisplay on the GOP framebuffer (1600x2560 only, CPU-rendered). Short term: scaling (DPI) in Settings; extra GOP modes in UEFI. Long term: Adreno 710 WDDM driver (none exists; macOS GPU bring-up as reference) — research task. **2026-12-03 done:** `out/uefi-modes-touch.img` (= uefi-win-touch + GOP modes 1200x1920/1000x1600/800x1280 centred 1:1, ruan.cfg `display=`; patch uefi/display-modes.patch; NOT booted). Test: 1) no key → still 1600x2560; 2) `display=1200x1920` → Settings shows it, no shear; 3) Settings orientation (BasicDisplay rotation). Plan: research/gpu.md (Stage 1 = DPU VIG0 QSEED upscale from UEFI, start with a read-only DPU dump; DPU cannot rotate 90°; Qualcomm packs don't fit A710 gen7_3_0; best route = topaz-woa-style own WDDM KMD + Mesa FD710 reusing the macOS GPU bring-up).
23. **AGREED PLAN (user, 2026-12-03)**: reinstall with **Windows 11 Pro ARM64 24H2** (UUP dump, user key) — Windows Update stopped (policy/services), trims; account ruan = verified admin (test unattend first); touch driver + cert during setup (SYSTEM); **"Ruan Fixes" app** (extend RuanControl: settings, driver install via pnputil, logs); **remote door for Claude**: OpenSSH Server (built-in capability) + key auth from this PC → run commands/copy drivers/debug without fastboot; keep RDP. Process: media → unattend test → image drivers → WinPE install → first boot checks → activate → trims.

## AUTO-WORK LOG (for context compaction) — 2026-12-03 ~08:00
Running background agents (results land in windows/research + commits): a135bf919901d577c = Win11 Pro ARM64 reinstall prep (UUP media, unattend admin+SSH+updates off, pe-INSTALLPRO, Ruan Fixes app driver/remote pages → research/reinstall-pro.md, STATE item 24); a345347cc7b30a6ff = battery+charging KMDF (RUAN0002) then buttons/backlight (research/battery.md); af87d77c170ac0174 = Wi-Fi/BT port (lisa SC7280 chain vs own, DSDT_WIFI.asl, firmware → research/wifi-port.md); a4190bbbcc61bf242 = display modes (uefi-modes.img) + GPU plan from macOS/iPadOS GPU reports (research/gpu.md).
Next task sets to launch when those finish (no need to ask the user): (1) superlite trims for Pro (DISM offline: Edge/OneDrive/Defender optional/telemetry/services, Ghost-Spectre-style registry); (2) 5G modem research (MPSS PAS load, QMI/MBIM, Qualcomm modem drivers in SC7280/8cx packs, SIM); (3) Ruan Fixes app features: rotation (accelerometer behind ADSP/SSC — research), brightness (backlight driver), USB host/device toggle, battery panel; (4) power-on boot menu without PC: flash UEFI to unused boot slot (needs user OK; ROM session owns Android) + Android entry; (5) Windows sleep/PEP research; (6) GPIO54 interrupt for touch; (7) update public repo F-e-n-y-x/WoA-Redmi-Pad-Pro-5G only on request (no DroidCam images).
- 2026-12-03: task sets (2) 5G modem + (5) sleep/PEP research started as one agent -> research/modem-5g.md, research/sleep-pep.md.
- 2026-12-03: Wi-Fi plan done (research/wifi-port.md, DSDT_WIFI.asl, fw merged; qcipcc7280.sys needs IPCC addr patch 0x400000->0x0ED10000). Follow-up agent: RE qcsubsys "already loaded" detection + stage out/uefi-wpss.img (RAM-only WPSS load test).
- 2026-12-03: battery driver ruanbatt (RUAN0002, read-only SPMI) built+signed, BAT0 in DSDT_TOUCH.asl; no image yet. Buttons (RUAN0003) + backlight (RUAN0004) agent started. TODO when tree free: one "daily" UEFI image = TOUCH+BAT0+buttons+backlight ACPI.
- 2026-12-03: display agent done: out/uefi-modes-touch.img (GOP modes 1200x1920/1000x1600/800x1280 letterboxed via ruan.cfg display=), research/gpu.md (no Qualcomm pack fits Adreno 710; own driver = months). Follow-up agent: out/uefi-dpudump.img (read-only DPU dump) + out/uefi-scale-touch.img (DPU scaler stretch, scale=1).
- 2026-12-03: research/modem-5g.md (cell data blocked: ruan IPA 5.2, no Windows driver; modem boot = weeks after Wi-Fi; realistic = USB MBIM dongle/tethering; EFS modemst1/2/fsg/fsc/persist NOT backed up -> ask user before any modem test) + research/sleep-pep.md (no PEP -> disable Modern Standby PlatformAoAcOverride=0, hibernate off, timeouts 0; sent to reinstall agent).
- 2026-12-03: Pro reinstall STAGED (0fc310b): run order research/reinstall-pro.md §7; root cause of non-admin = ComputerName RUAN == account ruan (0x8007056b) -> RUAN-PAD + SetupComplete. SSH key /DATA/tank/ruan-win/ssh/ruan_ed25519. Image is 26100.1 (add CU over SSH later). Superlite first-boot script agent started (ruan-lite.ps1).
- 2026-12-03: buttons (RUAN0003, vol-up = PM6450 GPIO1) + backlight (RUAN0004, SY7758 I2C 0x2E, IOCTL) drivers built (6ce0127). DPU: out/uefi-dpudump.img (read-only dump, test first) + out/uefi-scale-touch.img (ruan.cfg display=1200x1920 scale=1) staged (c812cec). Integration agent: out/uefi-daily.img + drivers into Pro payload + app brightness/battery.
- 2026-12-03: Wi-Fi E1 staged out/uefi-wpss.img (PILDxe FULL_WPSS from modem_a; qcsubsys loaded-check = TZ SCM 0x0200021A + SMP2P slave-kernel; E2 needs INF UefiLoadedSubsysDetectionStatus=0 + SubsysUefiLoadedImageAction=1). Superlite ruan-lite.ps1 in pe-INSTALLPRO (c38bf64). research/rotation.md: BasicDisplay supports 90/270 in code (untested; test on local console, not RDP); accel behind ADSP (I3C 0x68) -> auto-rotate = weeks; rotation buttons going into Ruan Fixes.
Rules: research other projects online first (Aloha, Silicium, Renegade, lisa/pipa/uke/nabu, upstream Linux, macOS/iPadOS reports in macOS/); Opus agents; commit windows/ only; tablet actions only via user; RAM-only fastboot boots; never flash/partition without OK.
24. **Battery (route A) built, not on device**: `drivers/ruanbatt` (KMDF battc miniclass, ACPI\RUAN0002 = `\_SB.BAT0` in DSDT_TOUCH.asl, read-only SPMI observer reads of PM7250B QG/CHGR/USB/DCDC as macOS RuanBattery.c). Status in registry value RuanBattStatus (Device Parameters) for checking charging/fast charging under Windows. Needs a UEFI image with the new DSDT_TOUCH.aml (steps in research/battery.md) + BAT0 in DSDT_WIFI. Next hardware item proposed: buttons (PON KPDPWR/RESIN + PM7325 GPIO6) in the same SPMI style via VHF HID.
25. **Buttons + backlight built, not on device** (2026-12-03): `drivers/ruanbuttons` (ACPI\RUAN0003 `\_SB.BTN0`, no _CRS; HID lower filter under mshidkmdf; PON KPDPWR/RESIN + **PM6450 GPIO1** vol-up, read-only SPMI, 16 ms poll) and `drivers/ruanbacklight` (ACPI\RUAN0004 `\_SB.BKL0`; SY7758 I2C 0x2E on QUP0 SE1, `\\.\RuanBacklight` IOCTL get/set percent; writes BRT 0x10/0x11 + DEV_CTL mode once). Both nodes in DSDT_TOUCH.asl; DSDT_WIFI snippet + test procedure (power button action = Do nothing first) in research/buttons-backlight.md.
24. **Pro reinstall PREPARED (2026-12-03 ~09:00, nothing run on the tablet)**: `research/reinstall-pro.md` (run order §7). Root cause of "ruan not admin": ComputerName `RUAN` = account `ruan` → UnattendGC `failed to add 'ruan' to group 'Users'/'Administrators' (0x8007056b)`; ruan was in no group. New `install/unattend-pro.xml` (ComputerName RUAN-PAD, checked by `tools/check-unattend.py`) + SetupComplete.cmd (SYSTEM) belt-and-braces. Media: UUP 26100 Pro ARM64 **build 26100.1** (CU not integrated) → `/DATA/tank/ruan-win/w3/install-pro.wim` (verified) → `stage-pro.img` + `stage-pro-runs.json`; PE `w2/pe-INSTALLPRO.img` (payload: touch driver + cert, OpenSSH cab/zip + key `/DATA/tank/ruan-win/ssh/ruan_ed25519`, Ruan Fixes app, ruan.cfg usb=host, WU off, Modern Standby/hibernate/fast startup off + powercfg timeouts 0, buttons/lid nothing). Ruan Fixes app: Drivers + Remote access tabs.

## NEXT TABLET SESSION — run order (everything staged 2026-12-03 ~10:00, nothing booted yet)
All agents finished; no agent running. Images in /DATA/tank/ruan-win/out/, logs via tools/ruan-test.sh.
1. **Pro reinstall** (UFS write of stage + win, user-agreed plan): research/reinstall-pro.md §7 steps 1-8. Boot `uefi-daily.img` from first boot on (TOUCH+BAT0+BTN0+BKL0, host default, GOP modes). Fallback: uefi-modes-touch.img. Then SSH door, hardware checklist §7.6b, activation with the user's Pro key, CU over SSH (end of reinstall-pro.md, back up `win` first).
2. **DPU dump** (RAM-only, read-only): `tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-dpudump.img` → `dpu …` lines; then `uefi-scale-touch.img` with ruan.cfg `display=1200x1920` + `scale=1` (research/gpu.md).
2b. **ADSP dump** (RAM-only, read-only): `tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-adspdump.img`, then `grep "^adsp: " logs/<newest>/log.txt | grep -v hex` (research/adsp.md).
3. **Wi-Fi E1**: ran 17:08, Load Error in 2 ms (PILDxe label lookup needs Qualcomm's partition record). Retry with `out/uefi-wpss2.img` (record on modem_a + PILDxe's own text), research/wifi-port.md §11.
3b. **Wi-Fi E2** only if E1 passes AND after the ADSP dump (qcglink resets the ADSP edge too; note battery values before/after; §10): research/wifi-port.md §9 (13 driver pkgs in /DATA/tank/ruan-win/wifi/e2/, boot out/uefi-wifi.img; rollback = sc config ... start= disabled for qcipcc/qcscm).
4. Rotation on the local screen via Ruan Fixes (research/rotation.md).
5. **ADSP link dump** (RAM-only, read-only, no Windows): `tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-adspdump.img` → `grep '^adsp: ' … | grep -v hex`; decides attach vs restart for battery route B + accel (research/adsp.md §1, §4).
5. **Wi-Fi E2** (only after E1 passed): stage `/DATA/tank/ruan-win/wifi/e2` over SSH under uefi-daily, then boot `out/uefi-wifi.img` (daily + DSDT_WIFI + WPSS left running); procedure research/wifi-port.md §9.
   E2 unknowns closed statically (wifi-port.md §10): qcpil does not touch the pool at start (keep DoNotReturnMemoryToHLOS 1); GLINK INF values = ruan's; qcglink links up only if `wpss: glink end` shows tx tail 0; it also resets the ADSP (lpass) edge indices: watch charging. W3: ruan.cfg `wifi_smmu=1` (SIDs 0x1C00/0x1C01 pass-through) + qcwlan7280 enableSMMU 0 (both staged; uefi-wifi.img sha b05c43e3… since 17:15, + BKL0 SE4 range).
Open after that: GPIO54 touch IRQ (after touch is confirmed), power-on boot menu without PC (needs user OK + ROM session), EFS backup before any modem work (needs user OK).
Closed today: battery/buttons/backlight drivers + daily image (d8dcef0, 34ffc32, 359dec9); SPMI concurrency safe (per-APID channels, v7).
- 2026-12-03 ~11:30: E2 unknowns resolved statically (wifi-port.md §10, 67dbefb/d1ff315): no INF address changes needed, enableSMMU 0, optional wifi_smmu=1 passthrough. Agents paused: further work needs device results (staged tests above).
- 2026-12-03 18:45: **USB dock fix staged** `out/uefi-daily2.img` (sha b764a9db…, not booted): uefi-daily forced the OTG boost even with a powered dock on the port (two sources on VBUS, no charging, dock never attaches). New ruan.cfg `otg=auto|on|off` (default auto: boost only if TYPEC 0x1506 shows no Rp and USBIN 0x1310 b4 no VBUS); boost off before device mode. OTG limit is 1.5 A (raw 02, max 3 A), left as is. Shared tree has the change (otg=on = old). Test A/B/C + Android gap (PD/DR_Swap in ADSP via UCSI glink): research/usb-dock.md.

## 2026-12-03 evening: Pro installed on the tablet (device results)
- ADSP dump: SCM 0x0200021A (PAS state query) **Unsupported** on ruan TZ; GLINK edges idle, ADSP not started by UEFI at that point.
- DPU dump crashed (no log, reset to Android) → uefi-dpudump/uefi-scale parked (gpu.md).
- Wi-Fi E1: Load Error in 2 ms = PILDxe can't mount modem_a (missing Qualcomm partition-record protocol); fix staged out/uefi-wpss2.img (not run).
- Pro install: first run broke setup (touch pnputil in specialize showed an untrusted-publisher prompt; forced reset → "restarted unexpectedly"). Fixed (adab253: drivers in complete pass + runtime certutil), reinstalled, desktop up, **ruan = Administrators**, hostname RUAN-PAD, IP 192.168.10.102 (USB Ethernet), SSH works with password (key auth rejected: check administrators_authorized_keys ACL).
- Clock was 2024-04-01 (no RTC sync) → ruanbatt refused (cert not yet valid); set via SSH. TODO: time sync at boot.
- **All 4 drivers Code 39, 0xC0000018 / Kernel-PnP 219 0xC000026C** → touch/brightness don't work yet; build-system debug agent running (SSH to tablet).
- Powered dock + several USB devices: uefi-daily turns the OTG boost on unconditionally; fix staged out/uefi-daily2.img (ruan.cfg otg=auto, research/usb-dock.md), not booted yet.
- 2026-12-03 19:45: **Ruan Fixes touch redesign** built (Fluent look, nav rail, toggles/segmented, finger pan, tray flyout with brightness/battery/rotate, Win+Ctrl+Up/Down + OSD, otg= choice, Logs page, logon task now `--tray`); exe /DATA/tank/ruan-win/out/RuanControl (sha 40f1829c…; overlay scroll indicator instead of the light native bar), pe-INSTALLPRO rebuilt. Not run on Windows yet; live-tablet update command in app/RuanControl/README.md.
- 19:21 boot: drivers load (fix: lld-link /tsaware:no + non-CA test cert 37BAA456…, makecat hash sort); Defender disabled offline (pe-NODEF); WU off (tools/wu-off.cmd), services trimmed (tools/svc-off.cmd), privacy (tools/privacy.ps1), Chrome 158 ARM64, UAC no prompt for admins. Freeze 19:04 = ruanbatt 1.0.0.2 stop hang (fixed 1.0.0.3, staged oem9; ruanbatt Start=4 set → after next boot `pnputil /add-driver …ruanbatt.inf /install` then Start back to 3).
- Touch: 1.0.0.5 (no reload on FD) = touch dead (chip reads FD even under a finger); reverting to rate-limited reload + macOS comparison in progress.
- Native brightness slider: KMDOD prototype windows/drivers/ruandisplay 1.0.0.2 (research/brightness-native.md), not installed; test after touch is stable.
- Dual-boot power-on menu: agent building (research/dualboot.md); flashing needs user OK + ROM session.
- 20:30 **Touch works continuously** (ruantouchbb 1.0.0.13, 3f54713): cause = CS held low 2.2-2.6 ms per read (bit-bang read-backs) → NT36532 firmware dies ~1.3 s after download; fast reads ~1.1-1.3 ms → 207k polls, 627 touches, 0 recoveries, 0 dropped. User confirmed. New Ruan Fixes UI installed (8b756c8).
- 21:5x: **ruanbatt 1.0.0.4** (pct from IR-compensated OCV + smoothing, soc.h; 0xBF was stuck at 252 = fake 99 %; AC only from a USBIN read; fv/sdam diagnostics). Staged as oem5 (no /install, 1.0.0.3 = oem9 still running). Switch: Start=4, reboot, Start=3, `pnputil /add-driver C:\Windows\INF\oem5.inf /install`. pe-INSTALLPRO rebuilt with 1.0.0.4.
- 21:50 ruanbatt 1.0.0.4 (voltage-based %, e69caba) staged as oem5; ruanbatt Start=4 set → AFTER NEXT REBOOT: reg Start=3 + pnputil /add-driver C:\Windows\INF\oem5.inf /install. Docks (Dell WD19 K20A001, LG USB-C monitor) need USB-PD DR_Swap → research/usb-pd.md agent.
- USB-PD plan research/usb-pd.md (0a454bb): PM7250B has its own PD PHY (SID8 0x1700) → PD sink + DR_Swap in RuanTest possible (M1), Windows PD driver later (M3), DP Alt Mode months (M4). M0 test staged out/uefi-pddump.img (volatile PMIC writes, dock will Hard Reset; procedure usb-pd.md §5; charge tablet first).
- 22:4x **GPU step 1 built, not installed**: drivers/ruangpu (KMDF, Root\RuanGpu, ACPI\RUAN0006 later) = macOS Adreno 710 bring-up ported: MaxStep 1 probe / 2 CX+GMU clocks / 3 GMU boot+GX on / 4 CP + CP_MEM_WRITE readback / 5 zap PAS 13 + SET_SECURE_MODE 0; one run per Arm=1 (cleared+flushed first), status lines flushed before each access (Services\ruangpu\Parameters RuanGpuStatus). Step 5 needs ruanbatt+ruanbuttons Start=4 + reboot (SPMI during SCM resets). Found: 0x80D40000 (macOS zap metadata page) is Windows RAM here (RamManagerDxe maps MemoryMapLib holes as Conventional) → own page <4 GiB. Procedure: research/gpu-windows-step1.md. Firmware not in git (/DATA/tank/ruan-win/gpu/fw).
- GPU step 1 staged: windows/drivers/ruangpu (Root\RuanGpu, MaxStep 1-5, Arm=1 one-shot, status Services\ruangpu\Parameters\RuanGpuStatus), procedure research/gpu-windows-step1.md; step 5 (zap/SCM) needs ruanbatt+ruanbuttons Start=4. ADSP route agent running (research/adsp-route.md): dock/PD + battery + fast charge + accel via lisa pmic_glink drivers. Runtime OTG toggle agent running (ruanbatt 1.0.0.5 + app).
- 22:5x **Runtime USB power (OTG) control built, not on device**: ruanbatt **1.0.0.5** (first PMIC writes: DCDC 0x40 b0 / 0x53 b1 / 0x52, one write-channel page, EE 0 owner checked; 1 s policy otg.h: Rp while boosting → off, empty port → on in auto, fault retry 3× at 2 s; `\\.\RuanUsbPower` admin IOCTL; OtgAuto default 1; RuanBattStatus `| otg=…`) + Ruan Fixes 1.1.0 (USB page live toggles, flyout toggle); pe-INSTALLPRO rebuilt. "Rd on CC" unreadable (sink-only port) → UEFI auto rule. Live install (OtgAuto=0 seed, Start=4 → reboot → /install): research/usb-dock.md §6.
- 22:50 Wi-Fi E1 v2 (uefi-wpss2.img): partition record on modem_a Success (mount fix works), then **hang inside ProcessPilImage(FULL_WPSS)** (no return; photo windows/testing/20261203_225103.jpg). Likely PAS auth_and_reset / load without RPMh cx/mx + WCN rail votes (PILProxyDxe has no WPSS proxy). Next: port proxy votes from macOS before the load, or load via SCM steps with logging between.
- 23:00 **ADSP route plan** research/adsp-route.md: UEFI boots the ADSP (PILDxe + ADSP proxy) → ChargerPD owns Type-C/PD/charging; Windows pmic_glink (qcglink+qcabd+qcpmicglink, ADSP_SNIPPET.asl) later; PD-PHY plan (usb-pd.md M1-M3) shelved. Staged, NOT booted: A1 `out/uefi-adspboot.img` (sha 6a16e0b5…, early exit, live PILDxe text + hang watcher; forced variants -adsp/-adsp2), A2 `out/uefi-adspwin.img` (sha b546c29b…, ADSP then Windows, otg off); `out/uefi-wpss3.img` (sha 2f8e972c…) = Wi-Fi E1 with the same hang evidence. Run A1 first (adsp-route.md §5); full power-off after.
- 00:25 **Wi-Fi W1 PASS**: uefi-wpss6.img boots WPSS (ready+handover in 39 ms, GLINK VERSION queued). Cause of all PAS hangs = pending unhandled SPI 229/INTID 261 → masked around PAS (wifi-port.md §13). Next: Windows side (E2).
- 01:05 Wi-Fi: E2a PASS (00:52, Windows boots normally with WPSS started by uefi-wifi-e2a.img). E2b: 13 wifi-e2 packages re-signed with the current non-CA cert (old ones had the rejected CA cert); out/uefi-wifi-e2b.img (b654ef18…) = E2a + DSDT_WIFI (QCOM IPCC/GLINK/SCM/PIL/WPSS nodes + RUAN0001-4); 12 base packages STAGED on the tablet (oem17-28, no install). Next: restart with uefi-wifi-e2b.img, check PnP over SSH; undo = boot uefi-daily.img.
- 01:10 E2b on device (uefi-wifi-e2b.img): all Qualcomm base devices Started (SCM, IPCC patched, GLINK, PIL, TFTP, PDSR, RPEN, IPC router, QCOM0A1E/0A20); WPSS QCOM0AE2 = Code 31, 0xC000003B (path syntax bad) in qcsubsys AddDevice; suspect Resources\BinaryPath C:\...RWPS.bin (DOS path). RE agent on it (§14). Charging: uefi-daily/e2b force OTG boost → no charging in Windows; fix = ruanbatt 1.0.0.5 USB power switch (built, untested).

### 2026-12-04 15:57 E2b + patched qcsubsys 2.0.4056.4401 (device, over SSH)
- Booted uefi-wifi-e2b.img (b654ef18) 15:47; deleted WHQL oem28, added patched qcsubsys (hashes on tablet = build: sys f4c6ac8d, inf 45b017c1, cat 4a3a664c) -> new oem28, signer "Ruan Test Driver Signing".
- Live result (no reboot): ACPI\QCOM0AE2 **Started** (Kernel-PnP 410 at 15:56:30, version .4401). The Code 31 / 0xC000003B is gone. QCOM0A1E/0A20 Started too. The 01:10 BinaryPath suspicion is ruled out; the cause was the PEP call (wifi-port.md section 14).
- Device Parameters\Desktop\0 (_HID QCOM0A28, QWLN) and Class\...\0029\WPSS UefiLoaded* values present. **No WLAN child (WPSS\VEN_QCOM&DEV_0A28) enumerated yet.** Only QCOM06E5 (thermal) still Error.
- Next: full restart -> fastboot boot uefi-wifi-e2b.img -> check for the child; then qcwlan7280 install (2b-5).

### 2026-12-04 ~17:10 WLAN child gate found (device)
- Clean boot 16:43 (e2b): all QCOM base devices OK, WPSS OK/D0, still no WLAN child.
- RE (wifi-port.md 15): child is created only after the WPSS state machine has opened the TFTP + PIL_TZ + GLINK interfaces (wait has no timeout).
- Device: TFTP {107A41BF} Enabled, GLINK {F9D15453} Enabled, **PIL_TZ {E2EB84C1} does not exist**. qcpil (QCOM06E0, Started) registers only {20e0709d}. So the gate = qcpil not publishing PIL_TZ. RE of qcpil running (15b).
- Note: PIL SubsystemLoad\WPSS MemoryAddress / PGCM 0x85300000 are lisa values, not ruan's.

### 2026-12-04 17:35 patched qcpil 1.0.4056.4401 on device
- Installed (WHQL oem27 deleted, patched re-added as oem27; loaded file hash 295388f1 = build). Clean boot via e2b 17:31.
- PIL_TZ {E2EB84C1} still absent. One level down: the qcscm interface {ae865c08} does not exist at all (QCOM04DD Started but registers no interfaces; Parameters CryptoSmmuVA=1, SCMF.bin). qcpil's qcscm-arrival callback never fires, so the qcpil patch alone can't help. RE of qcscm gates running (15c).
- Rollback for qcpil: delete oem27 (qcpil.inf .4401), re-add WHQL from /DATA/tank/ruan-win/wifi/e2.pre-pil-*/qcpil. Daily image uefi-daily.img has no PIL device anyway.
- Research agents running: SMMU/PIL prior art (a52s/lisa) -> /DATA/tank/ruan-win/wifi/prior-art-notes/smmu-pil-wifi.md; forks survey -> windows/research/forks-survey.md.

### 2026-12-04 18:00 Wi-Fi gate chain + unclean-shutdown finding
- qcscm never publishes {ae865c08} (TrEE PassThrough service; ruan has no TrEE device), so qcpil can never publish PIL_TZ (15c). QCPILFilter (lisa WHQL, oem29) installed but not attached as upper filter on QCOM06E0 (UpperFilters empty) - not needed for the chosen path.
- Fix chosen (15c): WPSS `Interfaces` (Class\{4d36e97d}\0029\WPSS) = TFTP + GLINK only (drop PIL_TZ). Applied 17:51 -> **lost after reboot**.
- **Every Windows restart is logged as unclean (Kernel-Power 41 right after EventLog 6006)**, and registry writes made after boot are lost (Interfaces + autologger key both gone). pnputil changes survive (pnputil flushes). Workaround: RegFlushKey (.NET RegistryKey.Flush) after writes. Root cause open (late-shutdown reset before hive flush / UFS cache?) - affects any setting changed in a session.
- 18:01: Interfaces fix + autologger RuanSub (qcsubsys WPP {8601dcb7}/{a77e292c} -> C:\ProgramData\ruan\subsysboot.etl) re-applied with flush; rebooting. Parser: windows/tools/wppscan.py (message IDs in wifi-port.md 15 verify step 3).

### 2026-12-04 18:12 shutdown bugcheck found; Interfaces fix via INF
- **Every restart since 12/4 01:06 (first E2b boot) bugchecks: 0x1000007E, 0xC000001D, PC = ntoskrnl RVA 0x26CCE4 (spinlock swpa), x0 = qcrpen .data+0x26368.** Minidumps in C:\Windows\Minidump (copy: /DATA/tank/ruan-win/crash/). This is why registry writes vanish (RuanSub autologger, runtime Interfaces edit). uefi-daily boots of 12/3 had no bugcheck. RE agent on it (wifi-port.md 16).
- Interfaces fix made permanent in qcsubsys_ext_wpss7280.inf (PIL_TZ dropped, DriverVer 2.0.4056.4401), rebuilt + verified, installed as oem30; value present immediately. Markers HKLM\SOFTWARE\RuanMarker, HKLM\SYSTEM\RuanMarker t=181121 to test persistence. Restart 18:11.

### 2026-12-04 18:40 E2b boot with oem30 (no PIL_TZ wait) did not come up
- 18:17 E2b boot never reached EventLog start (no events, no minidump); tablet back in fastboot by 18:31. Only trace: Kernel-Power 41 in the next (daily) boot with bugcheck 0x1000007E, p1 C000001D, p2 ...41388. Unknown whether that belongs to the 18:11 shutdown or the 18:17 boot. Module NOT identified (qcsubsys+0x41388 is only a candidate; bases are 64K aligned).
- Only change vs the last E2b boot that came up (18:06): oem30 (Interfaces without PIL_TZ). Lead: qcsubsys now passes the interface wait and something after it crashes. Not proven.
- Registry loss mechanism: UNKNOWN (flushed writes at 18:01:52 lost; markers written 18:11:21 survived). Don't assume "crash before hive flush".
- Shutdown bugcheck (wifi-port.md 16): PowerState callback -> qcrpen client notify -> after qcglink client 0 (reads TCSR mutex 0x1F40000, same address as ruan DT) the CPU reports UNDEF on an innocent instruction. patch-qcrpen.py staged (skip PowerState callback), NOT built/installed.
- Observability for the next E2b boot: CrashControl AutoReboot=0, DisplayParameters=1 set in daily session 18:39 (verifying persistence with a daily restart). Camera relay 192.168.10.10:8090 unreachable -> the user reads the stop screen.
- Rollback for oem30 if needed: in a daily session `reg add ...\0029\WPSS /v Interfaces /t REG_MULTI_SZ /d {107A41BF-EB76-4FB8-A567-E7EF56968BBE}\0{E2EB84C1-4068-4994-A48F-F3AC0D38DC29}\0{F9D15453-8335-434c-AA72-FCD925F135F3}` (deleting oem30 alone does not rewrite the key).

### 2026-12-04 19:05 E2b boot BSOD identified: qcglink7280 TCSR mutex loop
- E2b boot (oem30 Interfaces=TFTP+GLINK) -> BSOD ~35 s after menu: SYSTEM_THREAD_EXCEPTION_NOT_HANDLED, What failed: qcglink7280.sys (user video windows/testing/IMG_0024.mov; IMG_0021.mov earlier boot). UEFI log photo IMG_0019: WPSS PASS 37 ms.
- Minidump 120426-9453-01.dmp (copy /DATA/tank/ruan-win/crash/): 0x1000007E C000001D, PC qcglink+0x11388, x19=13 (WPSS host), x6='wpss'. Code at 0x140011370: loop over 7 TCSR mutex register pointers (table 0x140036dc8), releases mutexes held by pid 13; fault reported right after the MMIO access. Same 7-register pattern as the shutdown crash (qcglink 0x140011670). Likely: some TCSR mutex register not accessible to HLOS on ruan (inferred).
- So qcsubsys now progresses past its wait (good) and qcglink's remote-state handling crashes. RE agent on fix (wifi-port.md 17).
- Daily image unaffected; CrashControl AutoReboot=0 + DisplayParameters=1 persist; RuanSub autologger set Start=0 (ETL was empty).

### 2026-12-04 19:12 patched qcglink 1.0.4056.4401 (oem23): boot BSOD gone
- E2b boot 19:08 with patched qcglink: Windows boots, no BSOD. All base devices OK. WPSS QCOM0AE2 now CM_PROB_FAILED_POST_START (state machine failure), ProblemStatus 0, no child.
- Live WPP trace (restart-device) decoded with fixed wppscan.py (marker 0x90, flags 0xAA): /DATA/tank/ruan-win/wifi/traces/subsys2.{etl,txt}. Failure: state step 0x29F -> helper modules (msg GUIDs 096f66bf, a4b4ddb2) return 0xC0000225 STATUS_NOT_FOUND -> 0x2A5/0x2A7 -> 0x1DC/0x1DF -> ... 0x27F. RE agent mapping it (wifi-port.md 18).
- Shutdown crash to be re-checked on next restart (patch-glink also skips the shutdown TCSR reads).

### 2026-12-04 19:18 WLAN child appears (P18); shutdown crash gone
- qcsubsys 2.0.4056.4402 (P18, oem31) + E2b boot 19:14: WPSS OK and **child WPSS\VEN_QCOM&DEV_0A28&SUBSYS_IDP07280 enumerated** (no driver yet). The 19:14 restart left no new Kernel-Power 41 -> patched qcglink fixed the shutdown bugcheck too.
- Installed qcwlan7280 (test-signed, oem32): child disappeared, WPSS -> CM_PROB_FAILED_POST_START. No events. restart-device trace (subsys3.txt) shows the reload-via-PIL path (not representative: restart = WPSS treated as stopped).
- 19:18: cold boot trace (autologger RuanSub -> subsysboot2.etl, flush 1 s) with qcwlan installed. Next: find qcwlan WPP control GUIDs for its own trace.

### 2026-12-04 19:30 cold boot with qcwlan: WPSS errors after qcwlan starts
- Boot trace subsysboot2 (traces/subsysboot2.txt): P18 path OK (0x29F -> 0x2A7 status 0), ENUMERATE 0x128 status 0 (child created), then 0x17F-0x183 STATUS_IO_DEVICE_ERROR 0xC0000185 -> unload/reload path: "[HLOS] Emitted DEVICE_EVENT_UNLOAD_IMAGE_FAILED from DEVICE_STATE_UNLOAD_IMAGE (0xC0000225)", reload from qcwlan DriverStore path also needs qcpil -> NOT_FOUND -> FAILED_POST_START.
- Interpretation (I): WPSS reported an error / err-fatal once qcwlan started talking to it. qcwlan logs via DbgPrintEx + registry (MPGlobalDebugLevel/Components, GlobalDebugLogOutput, logLevel). RE agent on qcwlan logging + start-up (wifi-port.md 19).
- Autologger RuanSub set Start=0 after this boot.

### 2026-12-04 19:40 qcwlan cause found; USB PC link built (untested)
- qcwlan asks qcsubsys to restart WPSS (IOCTL 0x81292004 from WlanDoFwVerValidation) because ruan's fw (WLAN.MSL.2.0) != INF fwVersion "00061" (wifi-port.md 19). Fix in qcwlan7280.inf.patch: enableFwVerValidation=0, MPGlobalDebugLevel=8, MPGlobalDebugComponents=0xFFFFFFFF; DriverVer 1.0.4056.4401 (binary unchanged, inf d3b463d4, cat d2e5d90e). Log: ETW {bb6f5b93-635c-47be-816f-e895e77064a8} plain ANSI strings. Next: windows/tools/wifi-next.ps1 on the tablet, cold boot, read wifiboot.etl (strings).
- USER (19:35): no more cable swapping; only the USB cable to this PC. USB PC link (research/usb-pc-link.md, path A KDNET-EEM):
  - BCD set 19:29 over SSH: dbgsettings net hostip 169.254.255.255 port 50005 key 1.2.3.4 busparams 1, dhcp no, loadoptions EEM, debug on.
  - out/uefi-pclink.img (sha 4daa1671...): uefi-wpss tree (E2b: DSDT_WIFI + WPSS start) + RuanTest installs DBG2 (windows/acpi/pclink/DBG2_PCLINK.aml via mkdbg2.py; entry1 0x8003/0x5143 \_SB.USB0) only for MENU_WIN_DEBUG, which is now the default entry. Build baseline OK (51 ignored, 1 warning); RuanTest.efi contains the table + string.
  - PC side: windows/tools/pclink-host.sh (cdc_eem iface -> 10.77.0.1/24, dnsmasq DHCP .10-.50, NAT, NM unmanaged).
  - Gate test (debug on + E2b image without DBG2) 19:29: Windows shut down but the tablet never reached fastboot (no USB events, no adb) - screen state unknown, asked the user (AutoReboot=0 keeps any stop screen up).

### 2026-12-04 20:00 PC link first device runs
- **BCD debug on is GLOBAL (set 19:29) and gate test 2 (debug on + no DBG2 boots normally) was never completed** - effect on normal boots unverified. Rollback: `bcdedit /debug {current} off` + `bcdedit /deletevalue {current} loadoptions` (needs a working link), or offline BCD edit of \EFI\Microsoft\Boot\BCD (ESP, LU0 entry 22) via Android root ADB (ask ROM session first).
- 19:48 uefi-pclink.img (Wi-Fi + DBG2): host saw 045e:064d "KdNet EEM" at +30 s; Linux cdc_eem probe -110 (SET_INTERFACE unanswered); tablet reset to fastboot ~19:50.
- 19:53 second run with windows/tools/eem-bridge.py (pyusb, cdc_eem blacklisted in /etc/modprobe.d/ruan-pclink.conf): SET_CONTROL_LINE_STATE ok, TAP kdeem0 up, 0 IN frames, bridge died on an OUT write timeout (fixed: drop frames); afterwards the device answered no control requests; tablet stuck on the Silicium logo (Windows boot hang with debug on, cause unknown).
- **Hardware rule: with only the PC cable attached, never boot a host-mode entry (OTG 5 V boost into a powered port).** E2b/daily defaults are host; pclink images default to PC link and never enable the boost.
- 20:00 isolation build out/uefi-pclink-basic.img (sha 903731f5): uefi-wpss tree with AcpiTablesTOUCH (DSDT_TOUCH, USB0) + RUAN_WIFI_WPSS 0 + runtime DBG2 for the PC link entry (default). Tree edits (fdf ACPITABLE, RUAN_WIFI_WPSS) must be reverted to rebuild E2b/pclink. If this boot also hangs: next variant = same without DBG2 (gate test 2 safely).

### 2026-12-04 20:10 Windows boot recovery (offline BCD fix via Android)
- 20:00 pclink-basic boot -> "Preparing Automatic Repair" then stuck (WinRE has no ruan drivers). Fixed offline: fastboot reboot -> Android (root ADB over USB, ROM session not running; user OK for ADB use from earlier), mounted only esp (sda22 vfat), BCD backed up (/DATA/tank/ruan-win/backup/bcd-20261204/BCD.orig sha 052eabd6 + /DATA/blue/ruan-win-backup/bcd-20261204), edited with windows/tools/bcdfix.py (python3-hivex): default loader {e87fda84-...} 260000a0 debug 01->00, 16000009 recoveryenabled 01->00 (12000030 loadoptions "EEM" left). Hive seq 162/162 clean before, 163/163 after; pushed, sha 335ca009 verified on device, unmounted.
- Android has no NTFS driver: Windows logs not readable from Android.
- 20:10 booted out/uefi-pclink-basic.img (default PC-link entry = device mode, no boost; debug now off -> no KD, no network expected). Purpose: confirm Windows boots again.

### 2026-12-04 20:25 KDNET dropped; single-cable plan = UEFI maintenance disk + RuanBoot mailbox
- 20:14 pclink-basic (no Qualcomm devices) + BCD debug on -> crashed after boot, grey screen, back to fastboot. => KDNET-EEM itself breaks Windows on ruan (cause unknown). Debug off again via Android (BCD seq 166, sha cbb9b087), Windows boots (user: desktop 20:19).
- New path (no network inside Windows needed): out/uefi-maint.img (sha 1e4be831): RUAN_INSTALL_WRITE 1 (LU0 writes only in GPT areas + unixnu/esp/win span), USB_WINDOW_S 900, default "PC link only" (no Windows boot, no boost, then fastboot). PC: windows/tools/maint/maint.sh mounts esp/win (ntfs-3g; ro if not clean), pulls Minidump/status/boot.log/once outputs/ETL/System.evtx to /DATA/tank/ruan-win/maint/<time>/, pushes ruanboot.ps1 + wifi-next.ps1 + once/*.ps1 + qcwlan4401 package, registers service RuanBoot (SYSTEM, auto; svc_add.py, clean-hive check, SYSTEM.before backup).
- RuanBoot (ruanboot.ps1): every boot runs once\*.ps1, then after 120 s writes status\<time>.txt (QCOM/Net devices, adapters, wlan, IPs, bugchecks, qc drivers). First once task: 10-qcwlan.ps1 (qcwlan .4401 + boot autologger RuanSub incl. qcwlan ETW, sshd auto).
- Tree uefi-wpss is now in maint state (RuanTest.c maint edits; .c.pclink-basic = previous). Revert before building pclink/E2b again.
- Rules: PC cable only -> only images whose default is device mode (pclink*, maint). Never uefi-daily/E2b defaults (host + boost).

### 2026-12-04 20:30 single-cable maintenance WORKS
- uefi-maint.img + windows/tools/ruan-nbd.py: Qualcomm UEFI MSD reports GET MAX LUN 247 (Linux usb-storage only sees LUN0), so ruan-nbd.py speaks Bulk-Only itself (serial <redacted> check, picks the LUN whose GPT has esp+win = LUN 2 = UFS LU0, 30535680 x 4096) and serves it over NBD; `nbd-client -b 4096 127.0.0.1 10809 /dev/nbd0` -> nbd0p22 esp (vfat 300M), nbd0p23 win (ntfs 25.7G). sde on this PC is the user's own 480 GB SSD: never touch (maint.sh selects by PARTLABEL win/esp only).
- First session 20:26: pulled Minidump (no new dumps from KDNET boots), ETLs, System.evtx -> /DATA/tank/ruan-win/maint/20261204-202613/. Pushed ruanboot.ps1, wifi-next.ps1, once/10-qcwlan.ps1, qcwlan4401 (hashes verified on device after drop_caches); RuanBoot service added (ControlSet001, SYSTEM hive seq 631/631 after). reboot.flag=2 (RuanBoot restarts after its status write, counting down).
- windows/tools/maint/cycle.sh pclink pclink maint started 20:28: boot 1 installs qcwlan .4401 + arms the trace, boot 2 traces Wi-Fi start, then maintenance read-back.

### 2026-12-04 20:55 fixed qcwlan hard-resets the tablet on first start
- cycle 20:36: boot 1 (pclink) RuanBoot ran 10-qcwlan.ps1: qcwlan 1.0.4056.4401 installed as oem33 on the WLAN child, autologger armed, status written (WPSS FAILED_POST_START from the old qcwlan, as expected), restart via reboot.flag. Boot 2 (first start of the fixed qcwlan): tablet back in fastboot after ~90 s, RuanBoot never started, no wifiboot.etl, no minidump, NTFS left unclean -> hard reset (likely secure-side/XPU on a qcwlan memory or register access, inferred).
- Maint read-back 20:49 (ruan-nbd needed usb-storage unbind first; cycle.sh to be fixed). Results in /DATA/tank/ruan-win/maint/20261204-204933/.
- Next: Windows journal repair via a normal pclink-basic boot + user restart, then maint: qcwlan Start=4 (svc-pending.txt), once/20-wlantrace.ps1 (start qcwlan after boot under a 1 s flush trace, then Start=4 again), reboot.flag=1, cycle pclink -> maint.

### 2026-12-04 21:05 traced qcwlan start armed
- 21:02 maint push (NTFS clean again after a normal pclink-basic boot): qcwlan Start 3->4 offline (hive 642->643), once/20-wlantrace.ps1 (start qcwlan after boot under 1 s-flush trace C:\ProgramData\ruan\wlan-live.etl, then Start=4), reboot.flag=1. ruan-nbd.py now retries detach+claim (usb-storage race). Never `pkill -f <name>` from a shell whose own command line contains that name (kills the shell).
- cycle.sh pclink maint running (b7os39ja0): Wi-Fi boot when the maint window closes (~21:15), then maint read-back -> look at wlan-live.etl (strings) + status.

### 2026-12-04 21:25 early reset is NOT the qcwlan start
- 21:15 pclink (Wi-Fi image) boot with qcwlan Start=4 (disabled): hard reset again before RuanBoot (no boot.log entry, once/20 not run, empty wifiboot.etl, hive 645/644 and NTFS unclean). Boot 1 (20:36) with the same image worked; changes since: qcwlan .4401 package + autologger RuanSub armed (subsys WPP + qcwlan ETW {bb6f5b93} + {57e95397}).
- Test now (cycle3: pclink-basic -> maint -> pclink -> maint): autologger RuanSub Start=0 (svc_start.py WMI:RuanSub), qcwlan still Start=4, once/20 re-queued, reboot.flag 1. If the Wi-Fi boot survives -> the autologger was the trigger.
- maint.sh: detects ntfs-3g read-only fallback (unclean NTFS) -> pull only.

### 2026-12-04 21:45 reset persists without autologger and without qcwlan
- cycle3: pclink-basic boot ran once/20 (no WPSS, harmless) + restart; maint pushed RuanSub Start=0 (autologger off), qcwlan still Start=4; pclink (Wi-Fi) boot 21:42 -> reset at ~21:43:50 before RuanBoot; NTFS unclean. => neither the autologger nor qcwlan is the trigger.
- Evidence-based reading (I): the 20:36 boot survived because old qcwlan forced the WPSS failure path early; since then qcsubsys keeps WPSS "up" past ENUMERATE and the SoC resets ~60-90 s into boot. Need reset-reason data (PMIC PON/warm-reset reason in UEFI on the next boot) and the reference diff (agent -> research/wifi-reference-diff.md).
- User state: cycle4 pclink-basic x2 (first repairs NTFS + restarts via leftover reboot.flag 1, second stays on the desktop). maint image now 150 s window (sha a3ad6963).

### 2026-12-04 22:00 analyses back; restart-suppression test queued
- wifi-port.md 20 (qcsubsys): no S0-idle/PoFx power-down of WPSS, no heartbeat timers; after ENUMERATE: low-power wait (10 s) -> RPE in-reset/ready to RPE clients (qcglink) -> REQUEST_F1 -> IDLE. Suspect: RPE notification into qcglink.
- research/wifi-reference-diff.md: memory map matches Android (PAS 6, 0x85300000/0x1900000, MSA 0x82A00000, MSI 0x17210040, CE IRQs). Mismatches: WPSSRestartEnabled=1 (restart impossible here), no SMMU bypass call in pclink/e2 images (WifiSmmuBypass() exists, only old PILDxe tree calls it), BDF should likely be bd83uin.elf (India), IPC_REGISTER_PA 0x17C0000C Kodiak-only, rail votes active-only. Renegade/others: nobody runs subsystems without a matching PEP.
- Queued (maint/hive-pending.txt, cycle5 waiting for the user's restart): WPSS RPE_RestartingClientList = empty, Services\qcsubsys\Parameters WPSSRestartEnabled = 0, reboot.flag 1; qcwlan still Start=4. Tool: maint/hiveset.py (tested on a hive copy).

### 2026-12-04 22:05 EARLY RESET FIXED: Wi-Fi image boots stable with WPSS up
- cycle5: maint applied (hive 669->671) WPSS RPE_RestartingClientList = empty + Services\qcsubsys\Parameters WPSSRestartEnabled = 0. pclink (Wi-Fi) boot 22:01: RuanBoot ran (tablet clock 19:53), status 19:55, clean restart; NTFS clean at read-back (maint 20261204-220517).
- Status: QCOM0AE2 WPSS OK; WLAN child "Qualcomm WCN6750 Wi-Fi 6E WiFi..." CM_PROB_DISABLED_SERVICE (qcwlan Start=4 on purpose). Which of the two settings mattered is not isolated (both stay: restarts cannot work on ruan).
- research/wifi-pep.md: RWPS.bin decoded (F0 cx/mx 384, xo 128, 2 bus votes; F1 all 0); missing PEP not the reset cause; UEFI RPMh votes survive ExitBootServices (I). Tip: display timeout "never" during tests (qcsubsys/qcwlan register display-state callbacks).
- Next: start qcwlan after boot under the live trace (once/20), with WifiSmmuBypass() called in the Wi-Fi image (reference-diff row 14) and check which BDF the firmware requests (bd83uin.elf likely).
- 22:10 out/uefi-pclink.img rebuilt (sha see git log msg) = Wi-Fi pclink + WifiSmmuBypass() after WifiWpssRun (streams 0x1C00/0x1C01); previous image kept as out/uefi-pclink-nosmmu.img (4daa1671). Tree uefi-wpss now in pclink-Wi-Fi state; maint variant source saved as RuanTest.c.maint (fdf must be AcpiTablesTOUCH for maint). NOTE: cycle.sh boots out/uefi-maint.img (still the maint build, a3ad6963) - unaffected.
- Queued: once/20-wlantrace.ps1 (start qcwlan after boot under 1 s-flush trace wlan-live.etl, then Start=4) + reboot.flag 1; cycle maint pclink maint on the user's next restart.

### 2026-12-04 22:20 qcwlan talks to the firmware; fails at SAR (BDF)
- cycle6 (pclink with SMMU bypass, once/20 traced start): no reset. qcwlan log (maint 20261204-221648/wlan-live.etl, strings): QMI WLFW attach, host cap, regdb loaded, BDF download (bdwlan.elf, board_id 0xff), QMI_WLFW_FW_INIT_DONE_IND, "wait fw ready pass", chip_id 0x1 family 0xb soc_id 0x40140110 fw build 2024-06-03; HTC services connect. Then "SarInit: SARv2 is not supported for now. possibly wrong BDF configuration.." -> "failed to init SAR" -> ol_ath_nic_remove -> MPInitialize 0xc0000001 -> qcsubsys LOAD_IMAGE path -> WPSS FAILED_POST_START.
- Next test queued: maint files-pending.txt puts fw/rom/qca6750/bd83uin.elf over DriverStore qcwlan7280.inf_arm64_*/bdwlan.elf (original kept as .orig), once/20 again, reboot.flag 1. If SAR still fails: find a qcwlan registry switch to skip SAR (RE) or the SAR2 BDF fields.
- 22:35 wifi-port.md 19b: SarInit fails only for BDF SAR value 1 (v2); no registry/ACPI bypass. qcwlan 1.0.4056.4402 built: patch-qcwlan.py (0x12C428 80040054 -> c0070054: value 1 returns success like v1; disasm checked: -> 0x14012D120 return w19=0) + bdwlan.elf = fw/rom/qca6750/bd83uin.elf (India) inside the signed package (catalog verified). once/20-wlantrace.ps1 now installs the mailbox package (qcwlan4401 folder, .4402 check) under the trace, then Start=3/restart, Start=4 after 60 s. cycle7 (maint pclink maint) waiting for the user's restart.

### 2026-12-04 22:28 WI-FI WORKS (user connected to home Wi-Fi; verified in tablet status)
- Wi-Fi boot 22:23 with qcwlan 1.0.4056.4402 (SarInit v1-accept patch + bd83uin.elf as bdwlan.elf), installed under trace by once/20. User saw networks, connected to home Wi-Fi. Status 20261204-222727: "Qualcomm WCN6750 Wi-Fi 6E WiFiCx Network Adapter" Up, MAC <redacted>, IP 192.168.10.107 (DHCP). Extra Wi-Fi 2/3/4 adapters = leftovers from test restarts.
- Working Wi-Fi recipe: UEFI uefi-pclink.img (DSDT_WIFI, WpssRun + WifiSmmuBypass, PC link default) + patched qcsubsys .4402 (14, 18) + qcpil .4401 (15b, not strictly needed) + qcglink .4401 (17) + ext INF .4401 (Interfaces TFTP+GLINK) + registry WPSS RPE_RestartingClientList empty + qcsubsys\Parameters WPSSRestartEnabled 0 + qcwlan .4402 (fw version check off, SarInit patch, India BDF).
- qcwlan Start 4 -> 3 applied in maint 20261204-222827 (Wi-Fi at every boot). 22:30 booting pclink for the user; SSH over Wi-Fi 192.168.10.107 next.
- TODO: daily image = pclink (Wi-Fi + device mode) or a host-mode variant with Wi-Fi; remove stale Wi-Fi 2/3/4 adapters; RuanBoot keeps writing status each boot (fine); STATE/README update; repo push on request.
- 22:35 SSH over Wi-Fi works: tablet at 192.168.10.109 (DHCP on home Wi-Fi; was .107 in the test boot), `RUAN_IP=192.168.10.109 /tmp/ruan-ssh.sh`. Link 1.2 Gbps. Phantom WCN6750 adapters removed.
- 22:40 charging check (PC cable, pclink device mode): Win32_Battery BatteryStatus 2 (external power) but 76% -> 75% in 3 min (ruanbatt voltage estimate) -> not net charging (PC port likely ~0.5 A default, no PD). Part of the charging/dock track.
- 22:41 audio research agent started -> windows/research/audio-plan.md (ADSP via UEFI like WPSS, lisa/a52s audio stack, ruan codec/amps from DT, staged plan).
- 22:55 research/audio-plan.md: ruan ADSP = AudioReach (GPR/APM), codec WCD937x (SoundWire), 4 I2C smart amps SIA81x9/fs16xx; lisa Windows audio = Elite ADSP (not reusable), no SM7325/SM7435 Windows port has internal audio, no amp drivers. Quick win: USB-C audio dongle (usbaudio2, host mode). Recommended next: ADSP bring-up (uefi-adspboot/adspwin rebuilt on uefi-wpss tree; ADSPRestartEnabled 0 + empty ADSP RPE list; SMMU SID 0x1801/0xF) -> unlocks charging, real battery %, dock DR_Swap, then audio.
- 22:47-22:54 tablet unreachable over Wi-Fi (no reset: LastBootUpTime 22:32), back by 22:55; user had connected the powered dock and opened Ruan Fixes - cause unknown (watch). On the dock: BatteryStatus 2, 75% (no rise) -> dock does not charge in device mode.
- Bluetooth: no BT adapter (bthserv running only). lisa has qcbtfmuart_hsp7280/_ext7280, qcbtaddvscregistry7280; needs UART (QUP SE) ACPI node + BT power.
- USER PRIORITIES (22:58): 1) powered dock with USB devices working (+ charging) = ADSP up + pmic_glink/UCSI DR_Swap; 2) GPU (agent -> research/gpu-plan.md); then Bluetooth, audio.
- 23:05 research/gpu-plan.md: no Qualcomm qcdx supports A7xx Gen1 (A710); spoof route parked (needs parrot TZ zap + PEP). Path = own WDDM grown from ruangpu (OnePlus Open A740 Mesa template). G0 = ruangpu MaxStep=1 read-only probe (built); G1-G4 power/GMU/CP readback/zap; full accel 3-6 months, medium-low odds. Hazards: display-domain RMW -> PMIC cold reset ~11 s; unclocked register reads reset the SoC.
- ADSP stage 1 implementation agent running (tree /DATA/tank/ruan-win/uefi-adsp3 -> out/uefi-adsp-pclink.img, research/adsp-stage1.md).

### 2026-12-04 23:25 ADSP stage 1 built + verified, test queued
- out/uefi-adsp-pclink.img (sha 106347c5) from tree uefi-adsp3 (copy of uefi-wpss): WPSS start + SMMU bypass as pclink, plus ADSP start via raw SMC (PAS 1 at 0x9A200000, GicQuiet, lcx/lmx 384, 12 s SMP2P 443 wait, SMMU bypass stream 0x1801), failures logged and boot continues; DSDT_ADSP (ADSP QCOM0A1B, ABD, PMGK; PMBM _STA 0; no UCSI yet). Verified by me: BUILDLOG 51 ignored/1 warning/success, out image == tree build, RuanTest.efi has adsp:/adsp-smmu/wpss:/DBG2 strings, ext_adsp INF .4401 catalog signed. Commit e926592; procedure research/adsp-stage1.md.
- cycle9 queued (waits for the user's restart ON THE PC CABLE): maint (hive ADSPRestartEnabled 0, once/30-adsp-ext.ps1 stages qcsubsys_ext_adsp7280, reboot.flag 2) -> pclink (installs) -> adsp-pclink -> maint read-back. ADSP RPE list line in adsp-hive.txt still has the 00NN placeholder (fill after first enumeration; INF already sets it empty).
- 23:30 user switched tools: cycle9 STOPPED before it ran (nothing pushed). Queued local state stays: windows/tools/maint/hive-pending.txt (ADSPRestartEnabled 0), once/30-adsp-ext.ps1, reboot.flag (2). To run the ADSP test: tablet on PC cable, restart Windows, then `bash windows/tools/maint/cycle.sh maint pclink adsp-pclink maint` (root, from this PC). Wi-Fi daily boot: `fastboot boot /DATA/tank/ruan-win/out/uefi-pclink.img`; SSH over Wi-Fi: RUAN_IP=192.168.10.109 /tmp/ruan-ssh.sh (sshpass, user ruan).
- 23:40 user (now in Antigravity IDE plugin): start a parallel session -> GPU sub-session agent launched (ownership in AGENTS.md; its state windows/GPU-STATE.md; first deliverable: G0 ruangpu read-only probe test package via the maint mailbox). Main session keeps the tablet + dock/ADSP; GPU tests run through the main session between ADSP tests.

## 2026-12-04 23:58: Wi-Fi IP pinned; ADSP stage 1 first boot
- Session now runs as ayush (Antigravity); maint/cycle.sh need `sudo` (user granted root). First maint attempt 23:25 failed for that reason (nothing pushed).
- Wi-Fi "disconnects" = qcwlan random MAC each boot (new DHCP IP: .109 -> .110) + DC Wi-Fi power saving/S0Idle. Fixed on the tablet:
  NetworkAddress=02037F8E8A5B, class key 0011 S0IdleEnable=0, power plan Wi-Fi DC = max performance. Verified: next boot came back on .110.
- ADSP staging done over SSH instead of maint: ext INF published oem35 (.4401, hashes match), qcsubsys\Parameters ADSPRestartEnabled=0.
- uefi-adsp-pclink.img booted 23:55:58: Windows + Wi-Fi fine, battery 78% (AC). ADSP device ACPI\QCOM0A1B: Code 31, ProblemStatus
  0xC0000182 (STATUS_DEVICE_CONFIGURATION_ERROR) in qcsubsys AddDevice; base oem31 + ext oem35 both applied. Next: qcsubsys trace for the reason.
- maint.sh: copies /DATA/tank/ruan-win/gpu/pkg -> $R/gpu (GPU G0, GPU-STATE.md). G0 not run yet.

## 2026-12-05 00:10: ADSP device OK, ABD + pmic_glink OK (stage A3 drivers in)
- ADSP Code 31 fix: qcsubsys AddDevice returns 0xC0000182 when DynamicallyObtainedImageConfig != 1 and no image path
  (checks at PAGE 0x14007d3e8 / 0x1400bd458; field ctx+0x458 = that value, read at .text 0x140003c1c). Set =1 (HW key) -> now in
  drivers/wifi-e2/qcsubsys_ext_adsp7280.inf.patch (package not rebuilt yet; tablet has the value in Device Parameters).
- Then Code 10 0xC000009E: qcsubsys looks up its PD in PDSR "tms/servreg" (fn 0x1400932d8, _stricmp loop, not found -> C0000225).
  Cause: ext INF only staged, so its PDSR (adsp*.jsn) and PIL (MemoryReservation) parts were never applied to QCOM06DF/QCOM06E0.
  `pnputil /add-driver oem35 /install` + reboot (adsp-pclink) -> QCOM0A1B OK.
- A3: qcabd (oem36, WHQL as is) -> ABD QCOM0427 OK; qcpmicglink7280 is not WHQL-signed (root untrusted): re-signed with ruantest
  (/DATA/tank/ruan-win/adsp/a3/qcpmicglink7280, sys 56c0abc0, cat 5c2ced63) -> oem37 -> PMGK QCOM0A8E OK. Wi-Fi up, battery 78%.
- Copy to tablet: tar-over-ssh stdin hung once; use `sshpass -p ruan scp` (opts as ruan-ssh.sh). Tablet IP 192.168.10.110 (MAC pinned).
- Next: prove the ADSP actually answers (pmic_glink channel PMIC_RTR_ADSP_APPS open, battery props), then PMBM (_STA on) and UCSI (A4).

## 2026-12-05 00:57: GPU G0 pass, G1 refused (script fix ready), UCSI bisect
- GPU G0 PASSED (00:11 boot): step 1 ok, GPU fully off at boot (values in GPU-STATE.md). G1 (00:29) REFUSED by its own hash check
  (checked System32\drivers instead of the DriverStore ImagePath): nothing armed. GPU session fixed gpu-arm.ps1 (215f72f); rerun pending.
- UCSI (tree /DATA/tank/ruan-win/uefi-ucsi = uefi-adsp3 + DSDT_UCSI + mailbox page 0xF7FFF000 split from "XNU Payload"):
  - full (out/uefi-adsp-ucsi.img, MEM_RES/UNCACHEABLE entry): reset after the Silicium logo.
  - A (map split only, DSDT_ADSP): boots. C (UCSI device, _STA Return 0, no mailbox access): boots.
  - D (_STA writes VERS/CCI/MSGI, returns 0): BSOD 0x7E SYSTEM_THREAD_EXCEPTION_NOT_HANDLED in ACPI.sys, P1 C0000005
    (photos testing/20261205_004232.jpg, _004236.jpg) -> ACPI.sys cannot map the MEM_RES page.
  - E (out/uefi-ucsi-e.img): full UCSI + entry as lisa/renoir/qrd8550 use: AddMem, SYS_MEM, SYS_MEM_CAP, Reserv,
    UNCACHED_UNBUFFERED_XN ("USB UCSI Temp"). Waiting for the tablet (stuck after D's BSOD; needs manual fastboot).
- cycle.sh allowlist: + adsp-ucsi, ucsi-a, ucsi-c, ucsi-d, ucsi-e (all device-mode RuanTest defaults, same as adsp-pclink).
- Tablet RTC lags ~6 min behind real time; Windows boot timestamps are RTC-based until time sync.

## 2026-12-05 01:25: UCSI works (variant G); USB role switch next (H)
- E (lisa-style mailbox entry) still BSOD 0x7E ACPI.sys AV (photos IMG_0034-36). Real cause: `Field (USBC, ByteAcc, Lock, ...)`:
  Lock = ACPI global lock, ruan has no FACS -> null deref. lisa/renoir use NoLock. Fixed in DSDT_UCSI.asl + ADSP_SNIPPET.asl.
- Boot Manager then stopped at "Recovery 0xc0000001" (IMG_0037) after the crash series: bcdfix.py now also sets
  250000e0 BootStatusPolicy = 1 (IgnoreAllFailures); applied via maint/nbd on the ESP (backup BCD.pre-ignorefail-*).
- F (NoLock): boots; ACPI\USBC000 appears = PMGK.LKUP set by qcpmicglink LKST = pmic_glink link to the ADSP is UP (first proof the
  ADSP answers). UcmUcsiAcpiClient Code 10 C0000034 -> G adds UCN0 _PLD + _DSM fn 3/4 (as renoir) -> UCM-UCSI ACPI Device OK.
- Mailbox entry now: {"USB UCSI Temp", 0xF7FFF000, 0x1000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, UNCACHED_UNBUFFERED_XN}
  (copy: windows/uefi/MemoryMapLib.ucsi.c). Images: out/uefi-ucsi-g.img (UCSI OK), out/uefi-ucsi-h.img (G + URS0).
- H: lisa URS0 (QCOM0A8B/_CID PNP0CA1 -> in-box UrsSynopsys) replaces the fixed PNP0D10 USB0; children USB0 (_ADR 0, IRQ A5+A2,
  RHUB.PRT1 _PLD = UCN0 _PLD) and UFN0 (_ADR 1); dropped _DEP PEP0/UCS0, GIO0 GpioIo, PDC wake IRQs. Dock idea: the ADSP PD
  stack accepts the dock's DR_Swap, UCSI reports DFP, UCM -> URS switches dwc3 to host; the dock supplies VBUS (no OTG boost).

## 2026-12-05 01:58: variant I = UCSI + USB role switch, all OK (current test image out/uefi-ucsi-i.img)
- H (lisa URS0 copied with its decompiled _DSM, placed mid-DSDT): Windows dropped every device after it (no Wi-Fi/touch/ADSP;
  diag status/diag-20261205-013525.txt, URS0 Code 10 C000009A). I = hand-written minimal URS0 (QCOM0A8B/_CID PNP0CA1, mem
  0x0A600000, USB0 _ADR 0 + UFN0 _ADR 1 with IRQ A5+A2, PRT1 _PLD == UCN0 _PLD, no _DSM) placed LAST in \_SB.
  Boot 01:48 (diag + status 20261205-015156): URS0 OK, Wi-Fi Up (.110), touch OK, ADSP/PMGK/ABD/UCSI OK. URS0 has no child yet
  (no role reported on the PC cable).
- Tools: 60-diag.ps1 once-script (failing devices, errors, Kernel-PnP 411) + reboot.flag 1 = unattended test of a risky image.
  A stuck maint MSD (LUN timeouts) recovers with a pyusb dev.reset() -> it drops to fastboot.
- Next: powered dock test on image I (watch over Wi-Fi SSH): expect DR_Swap by the ADSP PD stack -> UCSI DFP -> URS host child.

## 2026-12-05 02:28: dock tests (I, J, K)
- I on the 2nd powered dock (02:00): UCSI reports a role change -> URS0 host child (URS\...&HOST, usbxhci) + ROOT_HUB30 start, power-source
  events; no device on the port. Dell dock (02:03): its LED lit for the first time (ADSP PD talks to it); still no USB device.
- J (out/uefi-ucsi-j.img) = I + RuanTest RUAN_HOST_NOBOOST 1: every Windows boot does UsbConfig StartController(host) WITHOUT
  UsbVbusOn/PmicOtgOn (compiled out: no otg/vbus strings in RuanTest.efi). Dell: charging 75->80 %, power-source change every ~30 s,
  no USB device.
- K (out/uefi-ucsi-k.img) = J UEFI + DSDT_UCSI.asl.g (UCSI + fixed PNP0D10 USB0, no URS0): root hub OK on the PC cable; Dell: LED on,
  charging, no power-source flapping, but still nothing on the port. Next: read PORTSC/GCTL/GUSB2PHYCFG/qscratch live
  (ruanusbprobe, requested from the GPU sub-session) with the dock attached.

## 2026-12-05 02:42: DOCK USB WORKS (root cause: femto PHY left in charger-detect non-driving mode)
- ruanusbprobe v2 (read-only + EUD/PHY pages) on K + Dell dock: PORTSC1 CCS=0 always; EUD_EN2=0; femto PHY (0x088E3000) CFG0 0x94 = 01
  (UTMI_PHY_DATAPATH_CTRL_OVERRIDE_EN) and UTMI_CTRL0 0x3c = 09 (OPMODE_NONDRIVING|SLEEPM) = phy-msm-snps-hs.c
  msm_hsphy_put_phy_in_non_driving_mode(phy, 1), the PMIC charger-detection state (D+/D- high-Z).
- ruanusbprobe v3 (registry FixPhy=1, only write: CFG0 &= ~3 = non_driving_mode(phy, 0)): CFG0 01->00, PORTSC1 -> 0x00000e03
  (CCS 1, PED 1, HS) within the first second; Windows enumerated the Dell hubs (0BDA:5413, 0BDA:5487, 1D5C:5801), Dell HID
  413C:B06E/B06F and the Logitech mouse 046D:C07E, all OK. Ethernet not seen yet (maybe on the unwired SS lanes).
- Next: do the CFG0 clear in UEFI RuanTest after StartController(host) (image L = K + fix) so no probe is needed; then URS variant.
- 02:49 Dell dock on K + live PHY fix: Logitech mouse works (user), survives a dock re-plug; USB GbE adapter 0BDA:8153 plugged into the
  dock -> "Ethernet 2" Up 1 Gbps, DHCP 192.168.10.104. The Dell's built-in Ethernet never enumerates (likely SuperSpeed-only; ruan's
  QMP SS PHY is disabled in DT = USB 2.0 only). Charging on the dock works (ADSP PD).
- Image L (out/uefi-ucsi-l.img) = K + RuanTest clears femto CFG0 bits 1:0 after StartController(host) (strings checked). Untested.

## 2026-12-05 03:03: USB host fix made permanent in Windows; LG monitor hub works
- Image L (UEFI clears femto CFG0) is NOT enough: read-only probe on L shows CFG0 = 01 again in Windows -> something after RuanTest
  (most likely UsbConfigDxe's ExitBootServices handler) puts the PHY back into charger-detect non-driving mode.
- Permanent fix = ruanusbprobe 1.0.0.4 installed as Root\RuanUsbProbe (ROOT\SYSTEM\0002) with Parameters\FixPhy = 2 (fix only, no
  sampling): clears CFG0 bits 1:0 at every device start (boot). Applied live 03:02: CFG0 01 -> 00.
- LG USB-C monitor (power source + hub): with the fix, enumerates LG 043E:9A39, hub 0BDA:5411, keyboard 04D9:A1CD, mouse 30FA:1440.
  (The earlier "LG not working" was without the fix.) No video: research (subagent, /tmp/ruan-video-out-report.md): ruan's SS lanes
  are not wired (macOS/.planning/research/USB3.md test), SS PHY + fsa4480 disabled, Xiaomi spec USB 2.0 -> no DP alt mode under any
  OS. Workable monitor path: DisplayLink USB graphics adapter (Windows ARM64 drivers exist) on the powered dock.
- Current daily-test image: out/uefi-ucsi-l.img (or K): UCSI + fixed host + UEFI host mode without boost; with the fix driver.
- 03:05 GPU G1 PASSED (plain uefi-pclink, USB fix devnode disabled for the boot, re-enabled after): ruangpu 1.0.0.2, step 2 ok: CX GDSC
  on (after f8228800), GMU branches on, GMU readable (sysreset 1, cm3cfg 4052, rpmh f), SMMU survey id0 4c017e18 id1 40000016, GMU SID 5
  -> bank 1 slot 0, GPU SID 0 -> bank 2 slot 1 (= macOS); release reverted (cx_gdscr 50228801, PWR_ON clear). Report status/gpu-g1-report-20261205-030832.txt.
- 03:15 GPU G2a PASSED (ruangpu 1.0.0.3, Step3Part 1): gmu_gen70000.bin sha ok, TCM write/readback, DMA pool, 8 GMU regions / 65 pt pages,
  SMMU bank 1 slot 0 sid 5, KGSL gen7 register config, CM3_SYSRESET 0 -> fw_init 0x100 after 25 polls, PDC+RSC ucode, "GMU up, HFI ready";
  smmu gmu fsr 00000400 (as macOS). GMU started 1, GX on 0. Report status/gpu-g2a-report-20261205-031749.txt. Next: G2b (rail votes + GX on)
  needs a COLD boot first (GMU keeps running from a never-freed pool).
- USB fix devnode toggling: `pnputil /enable-device` fails ("not connected") on the disabled root devnode; use
  `C:\ProgramData\ruan\usbprobe\devcon.exe disable|enable "@ROOT\SYSTEM\0002"`. Re-enabled after G2a (Status OK).
- GPU sub-session tasked (03:20): research windows/research/gpu-driver-route.md (Qualcomm a7xx Windows KMD reuse vs own WDDM) while G2b
  waits for the user's cold boot.
- 03:41 ruanwddm v0 (render-only WDDM, no GPU access) armed start on the live pclink boot: DxgkInitialize ok (iface 4002), AddDevice ok,
  StartDevice ok (dxgkrnl iface 4003), QueryAdapterInfo type 1 (DRIVERCAPS, 552 B) -> immediate StopDevice -> ROOT\DISPLAY\0000
  CM_PROB_FAILED_POST_START. No crash, desktop unaffected. Fixed wddm-run.ps1 PS5.1 bug ($n = @(Nodes)). v0.1 (DRIVERCAPS fix) asked of the GPU sub-session.
- 03:45 ruanwddm v0.1 caps sweep (7 variants): all FAILED_POST_START; DxgKrnl-Admin id 549 "Adapter start failed for VendorId (0x0) ...
  (Object Name not found.), reason StartAdapter_AddAdapterFailed" -> not DRIVERCAPS; AddAdapter (registry UMD names / vendor id of the
  Root devnode?) -> v0.2 asked of the GPU sub-session.
- 03:50 Greenshot 1.3.328 (signed T. Braun) installed per-user for ruan (C:\Users\ruan\AppData\Local\Programs\Greenshot, HKCU Run), running;
  no Store/winget/Snipping Tool on this Pro 26100 (rg-adguard behind Cloudflare). Win+PrtScn also saves to Pictures\Screenshots.
- 03:52 ruanwddm v0.2: A root devnode props location/bustype/busnumber/address = C0000034 (confirms missing bus info) + same 549;
  B ruanbus child RUAN\VEN_5143&DEV_0710 = CM_PROB_FAILED_ADD (our AddDevice). Fixed Nodes() unrolling bug (,@(...)). v0.3 requested.
- 04:01 ruanwddm v0.3 (per-devnode context): on the ruanbus child our AddDevice succeeds (enumerator RUAN) but dxgkrnl removes it 1 ms
  later -> CM_PROB_FAILED_ADD. Synthetic bus not accepted -> ACPI GPU node (in a uefi-gpu image based on the UCSI/K state) requested (v04).
- 04:15 v0.4 staged: out/uefi-gpu-wddm.img (3c215835; = L + Device GPU0 _HID RUAN0016, mem 0x03D00000/0xE0000, no IRQ, last in \_SB),
  ruanwddm 0.0.0.5 matches ACPI\RUAN0016; pkg + 64-wddm-v04.ps1 pushed to C:\ProgramData\ruan\wddm (run manually after booting that image).
  cycle.sh allowlist + gpu-wddm. Plan for the user's cold boot: PC cable -> boot gpu-wddm -> queue G2b (50-gpu-g2b + 51) -> after its report
  run 64 by hand -> then cold boot again for G3.
- 04:16 INCIDENT: tablet in fastboot but invisible to the PC (no connect on port 3-3 since 03:14). I unbound/rebound PCI xhci 0000:0a:00.3
  (bus 3) to reset the port: that controller also carries the user's SSD sde -> sde1 detached, ext4 "recovery complete", remounted rw.
  Told the user. RULE: never reset/unbind PC USB controllers (sde shares them).
- 04:20 boot uefi-gpu-wddm.img via Windows restart (warm; PMIC reset clears G2a GPU state): all devices OK + ACPI\RUAN0016.
  GPU G2b PASSED: GMU fw + HFI tables + START, GX on (gx_gdscr f8222800), rbbm_status 1, gmu_general10 07010000. Report gpu-g2b-report-20261205-042317.txt.
  ruanwddm v0.4 on ACPI\RUAN0016: AddDevice+StartDevice ok, bus props now ok (bustype/legacybus/busnumber), location/address C0000034,
  549 AddAdapterFailed c0000034 VendorId 0x4E415552 ("RUAN"). Next v0.5: INF software-key values (UserModeDriverName...) / _ADR. USB fix re-enabled.
- 04:26 ruanwddm v0.5 (Procmon trace + UMD-name variant): with UserModeDriverName/Wow + InstalledDisplayDrivers set, AddAdapter PASSED
  (first time): QueryAdapterInfo type 47 -> C00000BB, GetNodeMetadata node 0, then BUGCHECK 0x7E (c0000005 @ fffff802f430231c), black
  screen; user power-cycled; booted uefi-ucsi-l.img (no GPU0) 04:44, fine. Dump: /DATA/tank/ruan-win/crash/120526-10765-01.dmp. v0.6 asked.
- 04:47 boot (L, G3 queued): tablet reset into Android before 150 s (G3 never armed: MaxStep 3, arm log stops at 26 s); cause unknown,
  no event 41. AutoReboot was FALSE (why the v05 0x7E sat on a black screen) -> set CrashControl AutoReboot = 1 (04:56).
- 04:57 GPU G3 PASSED (L image, warm restart): a710_sqe.fw ok, hw_init (hbb 14, CP_PROTECT x45, HWCG x49), stream-0 page tables,
  SMMU bank 2 slot 1 sid 0, CP_SQE_CNTL=1, ME_INIT rptr 10/10, NOP+CP_MEM_WRITE rptr 16/16, scratch[0] = c0ffee01: the GPU executes
  commands and writes RAM under Windows. Report gpu-g3-report-20261205-050025.txt.
- 05:04 ruanwddm v0.6 (0.0.0.7, CreateDevice union fix): no crash; dxgkrnl ran CreateDevice/CreateContext/QAI 5 x2/QAI 10, then 549
  "driver stack doesn't match the expected driver model", reason StartAdapter_PostDeviceIsRenderOnly -> v0.7a = Class=System (staged).
- 05:09 v0.7 (0.0.0.8, gpucore inside ruanwddm): did not arm — script $k null (Parameters key missing after reinstall) and the ACPI node
  kept 0.0.0.7 ("up-to-date"); GPU untouched. Fixes requested.
- 05:12 ruanwddm v0.7 (0.0.0.9, Class=System, fixed scripts): gpucore steps 1-4 INSIDE the WDDM driver at StartDevice pass
  (scratch c0ffee01, GX on). Adapter still 549 StartAdapter_PostDeviceIsRenderOnly (class change did not help). Log windows/logs/wddm-v07-20261205-0512.txt.
- 05:20 *** ruanwddm v0.8a PASS ***: HKLM\...\Control\GraphicsDrivers\DisableAutoAcpiPostDeivce = 1 (dxgkrnl DpiFdoDetectPostDevice rule 3:
  every ACPI-bus display device is POST unless this value is set; POST devices may not be render-only). ACPI\RUAN0016 with ruanwddm
  0.0.1.0 (Class=System): gpucore steps 1-4 (c0ffee01) inside StartDevice, then dxgkrnl's full start (QAI 1/47/5/10/24/25, CreateDevice,
  CreateContext) and the adapter STAYS STARTED (status OK, no 549). Desktop/BasicDisplay unaffected. Log windows/logs/wddm-v08a-20261205-0520.txt.
  Next: v0.8 aperture segment on SMMU bank 2 + CreateAllocation, then v0.9 SubmitCommand on the proven ring, then Vulkan via Turnip.
- 05:30 v0.8b (0.0.1.1, 64 MiB aperture at GPU VA 0x80000000 on SMMU bank 2): adapter stays started; aperture init ok (pt 3->36 of 64);
  self-test CP_MEM_WRITE to 0x80000000 -> SMMU translation fault (fsr 402 far 80000000), test/dummy pages 0 -> C000003E. Fix requested.
- 05:37 v0.8b2 PASS (0.0.1.2): aperture at GPU VA 0x50000000 + 64 MiB, all tables built before the bank goes live (35 of 64 pt pages);
  self-test: map -> CP write a9e7a001 lands in the test page; unmap + TLBIASID/TLBIALL -> same write lands in the dummy page (a9e7b002);
  adapter stays started. Next: v0.8c = CreateAllocation/OpenAllocation/BuildPagingBuffer map-unmap/Render + a user-mode D3DKMT test tool.
- 05:45 SMBIOS Type17 fix (windows/uefi/patches/smbios-ddr-speed.patch, QcomPkg SmBiosTableLib/Utils.c GetDdrSpeeds): Task Manager showed
  speed "3" (uninitialised MaxSpeed: old code only used the LAST freq-table entry) and configured 1709 (clock MHz). Now: max = highest
  enabled entry, both x2 to MT/s. Built into out/uefi-ucsi-l2.img (651800f7, = L + fix; allowlisted in cycle.sh); untested.
  DDR runs at the boot clock 1709 MHz = 3418 MT/s in Windows (no bus-scaling votes; LPDDR4X max 4266). Idea: RPMh BCM MC0/SH0 vote to max.
- 05:47 v0.8c (0.0.2.0 + wddmtest.exe): FIRST USER-MODE USE of our GPU adapter: D3DKMT CreateDevice/CreateContext/CreateAllocation/
  Render/Lock all succeed on ruanwddm (driver logged CreateAllocation 64 KiB, OpenAllocation, Render 8 B). No GPU marker: dxgkrnl never
  called BuildPagingBuffer (no MAP), submissions still complete in software. Next v0.8c2/v0.9 (residency + ring submit).
- 05:56 v0.9 (0.0.3.0, RingSubmit): VidMm paged the test allocation into the aperture (pa 0x50010000), the DMA buffer went on the CP ring as
  an IB, but the CP stalled inside it (rptr 28/32, fence page 0, rbbm 00800005, no cp_hw_fault/SMMU fault). Adapter OK, no TDR. v0.9b (stall dump) asked.
- 06:00 user: use existing projects + the macOS GPU study for the IB stall. macOS/docs/research/GPU-METAL-PORT.md (rbu55) already
  found it: without KGSL _set_secvid (RBBM_SECVID_TSB_CNTL/TRUSTED_BASE/SIZE = 0) unprivileged IB accesses are dropped silently while
  privileged ring writes pass (= v0.9 symptom); rbu58 zap/CP_SET_SECURE_MODE 0; rbu65 1310 IBs executed. Sent to the GPU sub-session for v0.9b.
- 06:04 *** ruanwddm v0.9b PASS ***: wddmtest "allocation dword0 = 600d600d", "RESULT: PASS (the GPU executed a user DMA buffer that wrote
  the allocation; CPU read it via D3DKMTLock)". Summary: patches 1 (segment 1 pa 50010000), ring IBs 1, fence page 1 = completed,
  rptr 32/32, rbbm 1, cp_hw_fault 0, no SMMU fault, adapter OK. Fixes: aperture PTEs user-accessible 0x643 (were privileged 0x603; macOS
  RuanGpuPower.c L1246-1264) + no fake completion on preempt. Full path user D3DKMT -> dxgkrnl -> ruanwddm -> CP ring IB -> GPU write
  works under Windows. Next: v1.0 Vulkan (Turnip on WDDM). Log windows/logs/wddm-v09b-20261205-0604.txt.
- 06:12 *** v0.10 ZAP PASS *** (0.0.4.0, GpuMaxStep 5 + AllowZap; ruanbatt/ruanbuttons Start=4 for the boot, restored to 3 after):
  a710_zap.mbn via SCM PAS 13 (is_supported/init_image/mem_setup 0x89e1a000/auth_and_reset all status 0), CP_SET_SECURE_MODE 0 ->
  scratch[1] 05ec0ff1, trust_cntl 0 (non-secure); aperture + ring + wddmtest 600d600d PASS after it; adapter OK. Log windows/logs/wddm-v10-zap-20261205-0612.txt.
  Toolchain decision for Turnip: llvm-mingw aarch64-w64-mingw32. GPU sub-session on v0.11 (Escape msm core + wddmtest2).
- 06:15 prior-art report windows/research/gpu-prior-art.md (macOS GPU study + online WoA GPU work). CORRECTION to the 06:00 entry: the
  TSB lead did not hold (HwInit zeroes TSB since G3; macOS rbu55 changed nothing). v0.9 stall = privileged PTEs (fixed in v0.9b).
  Traps for v1.0: KGSL ring prologue (BOTH->SET_MARKER->BR), CP_EVENT_WRITE fences, IRQ SPI 300/INTID 332 (needs ACPI Interrupt),
  gpuRestart for TDR, no preemption, per-process TTBR0 switch on bank 2 while idle, WC/cached alias trap, Turnip values hbb 14 / GMEM base 0.

## CHECKPOINT 2026-12-05 06:50 (user: pause here, resume later) — RESUME HERE
Tablet: Windows on out/uefi-gpu-wddm.img (L + ACPI GPU0 RUAN0016), Wi-Fi .110, touch/ADSP/UCSI OK, USB-fix devnode (ruanusbprobe FixPhy=2,
ROOT\SYSTEM\0002) enabled. Daily image for normal use: out/uefi-ucsi-l.img (or -l2 = + SMBIOS DDR-speed fix, untested). Boot via
`sudo bash windows/tools/maint/cycle.sh <name>` (allowlist in cycle.sh); session runs as ayush, sudo needed.
Working today: Wi-Fi; ADSP + pmic_glink + UCSI; powered docks (Dell, LG): charging + USB kbd/mouse/USB-Ethernet (femto PHY fix driver);
Greenshot; AutoReboot=1; BCD BootStatusPolicy IgnoreAllFailures.
GPU (owner: GPU sub-session, windows/GPU-STATE.md + windows/research/gpu-ruanwddm-plan.md, gpu-prior-art.md):
  G0-G3 + zap PASS; ruanwddm 0.0.4.0: adapter accepted (DisableAutoAcpiPostDeivce=1), aperture, user D3DKMT -> CP ring IB -> 600d600d PASS,
  zap (step 5) PASS. v0.11 (0.0.5.0: Escape msm core for Turnip, ring wrap, EOP fences, wddmtest2) installed but NOT yet run armed:
  the wrapper fails to (re)create Services\ruanwddm\Parameters right after the driver install ("The parameter is incorrect" -> last run
  "REFUSED: no Parameters key"). Next: fix that (skip reinstall when the version matches / use HKR Device Parameters), run v0.11 on a fresh
  uefi-gpu-wddm boot, then v0.12 Turnip (llvm-mingw 20261202 in /DATA/tank/ruan-win/buildenv), v1.0 headless Vulkan.
  SPMI-quiet callback packages for ruanbatt 1.0.0.6 / ruanbuttons 1.0.0.3 built (/DATA/tank/ruan-win/gpu/spmiquiet-pkg), not installed.
Rules learned today: never reset PC xHCI (sde shares it); `,@()` in PS functions; ADB reboot bootloader myself when in Android; driver test
boots: fresh warm boot, AutoReboot covers bugchecks.
Other open: SMBIOS fix image L2 untested; DDR max-speed vote idea; video out = DisplayLink only; Bluetooth/audio/battery miniclass later.
- 06:48 checkpoint closed: GitHub F-e-n-y-x/WoA-Redmi-Pad-Pro-5G (PRIVATE) updated 3460dc8 + 307ec38 README (status 2026-12-05); tablet booted into Android on user request.
- 2026-12-05 16:20 (resumed): **v0.11 PASS without the zap** (log logs/wddm-v11-20261205-161136.txt): wddmtest2 msm over D3DKMTEscape
  VERSION msm 1.9.0, chip 0x07010000, GMEM 512 KiB base 0, BOs at 0x54000000, GEM_SUBMIT + EOP fence, 3500-submit wrap loop (ring wrapped 8x,
  0 mismatches, 0 retries), boundary checks all as wanted; wddmtest 600d600d still PASS; adapter OK. Root cause of the 06:40 "no Parameters key":
  PowerShell vars are case-insensitive, the firmware-hash loop's `$p` overwrote `$P` (the key path) -> renamed to `$q`; runner also skips the
  reinstall when the node already has the package version. Zap was skipped: devcon "Disable failed" on ACPI\RUAN0002/0003 (not disableable)
  -> v11z run uses the v0.10 route (ruanbatt/ruanbuttons Start 4 for that boot, once-script restores 3).
- 16:26 **v0.11 + zap PASS** (logs/wddm-v11z-20261205-162213.txt): ruanbatt/ruanbuttons Start 4 for that boot, gpucore 1..5 incl. zap
  (init_image/mem_setup/auth_and_reset 0, scratch[1] 05ec0ff1, trust_cntl 0), adapter OK, wddmtest2 msm PASS (3500 submits, ring wrap 8x),
  wddmtest 600d600d PASS. GPU now non-secure with the full Turnip escape set working. Next: v0.12 Turnip build (background agent,
  windows/drivers/turnip/, research/gpu-turnip-build.md), then v1.0 vktest on the device.
- 16:50 **image L2 PASS** (uefi-ucsi-l2 = L + SMBIOS DDR-speed fix): Win32_PhysicalMemory Speed 4184, ConfiguredClockSpeed 3418 (before: 3 / 1709).
  L2 = new daily image (out/uefi-ucsi-l2.img). The uefi-gpu tree still needs the same patch (windows/uefi/patches/smbios-ddr-speed.patch).
  ROOT\SYSTEM\0002 (ruanusbprobe FixPhy=2) was found disabled (left by a GPU test) -> re-enabled.
- 16:56 **image L3 = daily image** (out/uefi-ucsi-l3.img, sha d8859eda…): L2 + SMBIOS type 17 maker "CXMT" (JEDEC LPDDR vendor 0x13, the
  UEFI name table only knew Samsung/Hynix/Micron) + FormFactor 0x0B Row of chips. Device-checked: Win32_PhysicalMemory Manufacturer CXMT,
  Speed 4184, Configured 3418 (WMI FormFactor stays 0: its enum has no Row of chips; raw SMBIOS byte is 0x0B). No part number exists in
  the DDR info protocol. Same patch in uefi-gpu -> out/uefi-gpu-wddm2.img (sha 98ba252e…, built, not yet booted). Patch:
  windows/uefi/patches/smbios-ddr-speed.patch (speed + maker + form factor). cycle.sh allows gpu-wddm2, ucsi-l3.
- 17:05 **Power key, Android style** (user request): ruanbuttons 1.0.0.4 (power chatter lockout: a press < PowerLockoutMs (default 500,
  Device Parameters, max 5000) after the last raw release is ignored until released; counted as bounced= in RuanButtonsStatus) + Ruan Fixes
  1.2.0 PowerKey (RegNotifyChangeKeyValue on RuanButtonsStatus; new pwr press toggles LockWorkStation + backlight 0 / backlight restore,
  600 ms app guard, HKCU\Software\RuanControl PowerKey=0 disables). PBUTTONACTION set to 0 (Do nothing) AC/DC. Installed on the tablet
  (oem45.inf, app in session 1); waiting for the user's press test. No sleep state exists (powercfg /a: S1-S3 blocked by Graphics, no S0ix).
- 17:20 **Power key PASS (user)**: ruanbuttons 1.0.0.7 + Ruan Fixes 1.2.0: press = lock + backlight off, press = back on. 1.0.0.4-1.0.0.6
  squelched every press (lockout timer refreshed on every released poll); 1.0.0.7 restarts it only on a held->released edge.
  PON RT_STS raw: idle 0x10, power bit 7 / vol-down bit 6 confirmed moving.
- 17:30 power key off = fully dark: ruanbacklight 1.0.0.4 (SET 0xFFFFFFFF = chip level 0; slider still floors at 16) + Ruan Fixes 1.2.1
  (Backlight.Off on lock, restore floor 20 %). Installed. Panel/DSI stays powered (UEFI GOP framebuffer, no display driver): backlight only.
- 17:45 Ruan Fixes 1.2.2: power-key off also disables the touch HID collection(s) HID\RUAN0001\* (CfgMgr32, not persistent; re-enabled
  on the next press and at app start). Installed. Background agents: dual-boot v2 port onto L3 + boot-menu UI redesign (uefi-db2,
  research/dualboot.md, previews windows/testing/bootmenu-preview/), Bluetooth research (research/bluetooth.md), 4G/5G re-evaluation
  (research/modem-5g.md). Done: Turnip v0.12 build (research/gpu-turnip-build.md, /DATA/tank/ruan-win/gpu/turnip-pkg; device test
  waits for the user's OK to reboot), WDDM 2.x/Task Manager plan (research/gpu-wddm2-taskmanager.md; TM-A blocker = the Parameters bug, fixed).
- 17:16 *** v1.0 VULKAN PASS *** (logs/vktest-20261205-171635.txt, wddm-v12-20261205-171256.txt; image out/uefi-gpu-wddm2.img = first boot
  of that image, OK): Turnip "Adreno (TM) 710", Vulkan 1.4.368, Mesa 27.0.0-devel over ruanwddm msm escapes. vkCmdFillBuffer 600df111 and
  a compute dispatch (d[i] = i ^ c0de0000), 16384 dwords each, 0 mismatches, fences 32/31 ms, pipeline compile 15 ms. TU_DEBUG
  sysmem,noubwc,nolrz. Zap via ruanbatt/ruanbuttons Start 4 for that boot (restored 3). Next: back to L3; GPU next = WSI/present or
  TM-A/TM-B (Task Manager), Zink/DXVK later.
- 17:24 back on L3: the first L3 boot after the Vulkan (zap) boot returned to fastboot within ~6 min with no Windows trace (no event 41,
  no 6008, no dump, no boot record) -> died before/at early boot, likely UEFI-side after a warm reset from a zapped GPU/ADSP state
  (cf. adsp-stage1.md: power off fully between subsystem tests). Battery 4.25 V. Second L3 boot fine (SSH at 55 s). Watch for repeats.
- 4G/5G re-evaluation done (research/modem-5g.md "2026-12-05 re-evaluation", a423c80): SIM/SMS/registration possible without IPA via lisa
  MBIM->QMI over QRTR, but lisa's modem adapter hangs under qcipa7280 (IPA v4 only); ruan = IPA v5.2 -> built-in data = own IPA v5 driver,
  2-4 months. Now: tethering / USB MBIM stick on the dock. EFS backup + user OK gate before any modem start. First desk step: RE of
  qcipa7280 <-> IPAB\QCOM0AD7 interface (research/modem-ipab-if.md).
- 17:50 dual-boot v2 built (agent; research/dualboot.md §11, windows/uefi/dualboot2.patch, previews windows/testing/bootmenu-preview/):
  L3 + power-on menu (Windows default 5 s, Android, Fastboot/Recovery pills), Inter AA font, menu_rotate 90 default. out/uefi-db2.img
  (RAM-boot variant, sha 34fbeb31…) in cycle.sh as `db2`. Nothing booted/flashed. Next: RAM test of the menu (look, keys, rotation),
  then boot_a dd backup (Android + adb root, read-only) -> T0-T6 -> flash boot_a only with the user's OK.
- 17:31 **db2 menu RAM test PASS (user)**: menu shown, volume moves, power starts Windows; Windows up (SSH ~50 s after fastboot boot).
  Orientation (menu_rotate 90) to be confirmed by the user. Next: boot_a dd backup from Android (read-only) + T1 flag-byte read.
- Bluetooth research done (research/bluetooth.md, ebdc887/ee45d7f): UART QUP1 SE5 0x0A94000 GSIV 0x186, rails already on via WifiWpssRun,
  BT_EN gpio35 missing; lisa qcuart7280 (patched: no PEP) + qcbtfmuart_hsp7280 + qcbtaddvscregistry7280, staged /DATA/tank/ruan-win/bt/pkg.
  First test B1 = RAM-only UEFI probe out/uefi-bt1.img (ruan-test.sh; pass: proto=2, ver bytes, hci reset answered). Stage 1 = 115200 baud.
- boot_a backup done 17:33: /DATA/tank/ruan-win/dualboot2/boot_a-20261205.img + /DATA/blue/ruan-win-backup/20261205/ (sha 9845921f…,
  equals the live partition), vbmeta_a flags 3. Android cannot read SDAM2 (nvmem empty, no debugfs) -> T1 via db2 "PC link" log.
- 17:50 dual-boot T1 PASS via Windows (ruanbuttons 1.0.0.8 one-shot read-only Sdam2Dump): SDAM2 apid 413, SIZE 04 (0x40..0xBF),
  0x48 = 04 (bootloader mark from the fastboot round trip), 0x5A..0x61 = foreign data, **0x66 = 00**. patched-boot.img built from the
  boot_a backup (sha d33d2e71…), make emu: all 4 flag paths correct. Next T0 (fastboot boot backup -> Android), T2-T6, then flash (user OK).

## CHECKPOINT 2026-12-05 18:20 (user: stop + save) — RESUME HERE
Tablet: in **Android** (adb <redacted>, slot a, boot_a still the ORIGINAL unpatched image; nothing flashed today).
Daily Windows image: out/uefi-ucsi-l3.img (L3) or out/uefi-db2.img (same Windows path + new boot menu, RAM-boot mode); boot with
`echo <pw> | sudo -S bash windows/tools/maint/cycle.sh db2`. NOTE: a Windows that was started by the patched boot image (power-on mode)
restarts into boot_a = plain Android (not fastboot) until boot_a is flashed.
Done today: power key (ruanbuttons 1.0.0.8, ruanbacklight 1.0.0.4, Ruan Fixes 1.2.2: lock + backlight 0 + touch off, chatter lockout 500 ms);
SMBIOS RAM speed/maker (L2/L3); GPU v0.11 + zap PASS, **Vulkan (Turnip) fill + compute PASS**; WDDM2/Task Manager plan; BT + 4G/5G research.
**Dual boot v2** (research/dualboot.md §11, uefi-db2, /DATA/tank/ruan-win/dualboot2/): boot_a backup 9845921f… (also /DATA/blue/ruan-win-backup/20261205),
patched-boot.img d33d2e71…, make emu OK. Device tests (all RAM-only): T0 PASS, T1 PASS (0x66 = 00 via Windows Sdam2Dump),
T2 PASS (menu -> countdown -> Windows, flag 00 after), T3 PASS (user picked Android -> reset -> Android), T4 PASS (flag A5 -> straight
Android, no menu), T5 Fastboot PASS (fastboot after 23 s). **T6 (hold Power in the menu -> fallback Android) NOT clean**: landed in
fastboot after 20 s (user says one of these runs was a mistaken Fastboot pick); a follow-up patched boot ended in Android (path unknown).
Next: redo T6 carefully (hold Power ~15 s while the menu is up, no short press first; expect Android; then patched again -> Android
without menu), optional Recovery pill, then read the flag via Windows (Sdam2Dump) = 00, then **flash boot_a only with the user's explicit OK**:
`fastboot flash boot_a /DATA/tank/ruan-win/dualboot2/patched-boot.img` (rollback: flash boot_a-20261205.img).
Also open: B1 Bluetooth UEFI probe (out/uefi-bt1.img via tools/ruan-test.sh, RAM-only), GPU next (WSI/present or TM-A/TM-B Task Manager),
modem desk step (research/modem-ipab-if.md), first L3 boot after a zap boot once returned to fastboot (power off fully between GPU tests).
- 18:30 **GPU handed over to agy (user decision)**: windows/handover-2026-12-05-gpu/HANDOVER.md (rules, paths, build/test recipe, history,
  next steps TM-A/TM-B, SPMI quiet, robustness, present). Helper scripts saved: windows/tools/ruan-ssh.sh, windows/tools/maint/gpu/diag/*.ps1.

## CHECKPOINT 2026-12-07 03:47 IST (Modem 5G/4G track paused at M2) — RESUME VIA `windows/MODEM-STATE.md`
- **Tablet:** in **Windows 11 ARM64** (`192.168.11.161`, RAM-booted via `potter` `192.168.11.17` with `out/uefi-mpss2.img`, USB quirk `05c6:f000:i` active on `potter`). Display fixed (`BasicDisplay` running, `ruanwddm` disabled `Start=4` + `DisableAutoAcpiPostDeivce=0`). WPSS and ADSP unaffected (`Started`).
- **Done:** R1 RE spec (`research/modem-ipab-if.md`), G0 EFS backup verified (`OK`), **M1 PASS** (`out/uefi-mpss1.img`, MPSS PAS 4 + SMP2P `428`/`435` ready in 36 ms, `out/mpss-logs/m1-log.txt`), M2 ACPI (`DSDT_MPSS.aml` with `AMSS` `QCOM0A1C` + `IPAB` `RUAN0AD7`) + `drivers/modem-m2/` staged & installed (`oem63.inf`/`oem64.inf`) + `qrtr_probe.exe` built, and M4a clean MIT bus driver `drivers/ruanipab/` compiled & signed.
- **Next:** See `windows/MODEM-STATE.md` — patch `AMSS` PEP push (`0xC000003B`) in `qcsubsys7280.sys`, reinstall `qcsubsys`, verify `ACPI\QCOM0A1C` Started + QRTR services, then M3 (with explicit EFS-write OK) -> M4a -> M4b.

- 2026-12-08 00:45: GitHub repo F-e-n-y-x/WoA-Redmi-Pad-Pro-5G (private) updated to b710957: new public README = windows/docs/README.github.md (on-device screenshots in docs/screenshots/, captured with tools/readme-shots.ps1 via an elevated /it scheduled task), windows/README.md -> PLAN.md, testing/ excluded. Push = sudo in /DATA/tank/ruan-win/gh-woa (root has gh auth), author F-e-n-y-x noreply.
- 2026-12-08 01:05: GitHub prepared for public: MIT LICENSE, THIRD-PARTY-NOTICES.md, README security notes; history squashed to one clean commit 6ae9891 (only ref on GitHub; old history kept locally as branch backup-pre-squash-20261208 in /DATA/tank/ruan-win/gh-woa). Future syncs: `GH_EXPORT_SECRET_RE=<regex> bash windows/tools/gh-export.sh` (ids in ~/.config/gh-export-ids, never in repo), then rsync into gh-woa + push as F-e-n-y-x with Claude co-author.

## CHECKPOINT 2026-12-09 23:25 IST (Claude, paused on user request "save and stop")
- **Modem:** handed over — `handover-2026-12-09-modem/HANDOVER.md` (IPA gate: INIT_DRIVER passes the A7 check, then GSI channel
  assert; needs IPA clock + GSI fw PAS 15). Daily boot currently asserts at modem start (likely Airtel auto-activation; see handover §1).
- **Bluetooth:** B1 PASS (chip answers HCI in UEFI); in Windows the HW is up but BTH0 Code 10. Root cause found by RE: qcuart rejects
  UartSerialBusV2 (RevisionID 2). Fix built, untested: `out/uefi-mpss5.img` (= mpss4 + BTH0 `UartSerialBus` V1). Details
  research/bluetooth.md §9.
- **Tablet now:** last action = `fastboot boot uefi-mpss5.img` from Android at ~23:22; result not checked (may be in Windows or fell
  back to Android). Windows task **RuanMpssBoot is DISABLED** (re-enable: `schtasks /change /tn RuanMpssBoot /enable`).
  BT debug registry: class key `{e0cbf06c…}\0000\Parameters` re-filled from the INF + BtLogEnabled 1; `Services\qcbtuart\parameters`
  and `Services\QcBluetooth\Parameters` debug values added (harmless). Leftover one-shot tasks RuanBtProbe/RuanBtDbg/RuanQcuartWpp
  (scheduled 23:59 once: they would re-run the probes; delete with `schtasks /delete /f /tn <name>`).
- 23:30: mpss5 booted to Windows; **BTH0 Status OK** (fix confirmed); radio child not yet seen. Leftover test tasks deleted. Next: btlog.log → radio child → pair (B4). mpss5 is a candidate new daily image (modem side identical to mpss4).

## CHECKPOINT 2026-12-10 00:50 IST (Claude)
- **Bluetooth radio WORKS** on `out/uefi-mpss5.img` (= mpss4 + BTH0 UartSerialBus V1) + class-key `SWInBandSleepEnabled = 1`
  (registry only; INF patch/package not yet updated). Verified on 3 fresh boots: "Qualcomm(R) Bluetooth Radio Driver" + MS BT
  enumerators OK, bthserv Running. Pairing (B4) not tried yet. research/bluetooth.md §9.
- **Ruan Fixes remembers brightness** (app build 2026-12-10 00:41, deployed): every SET writes `C:\ProgramData\ruan\brightness.txt`;
  `--tray` start restores it after 3 s (floor 10 %). Start trail: `C:\ProgramData\ruan\ruancontrol-start.txt`. Verified on a cold logon
  (level 966 = 60 %). The logon start had been killed every boot by MY leftover logon task `RuanShots` (readme-shots.ps1 line 29
  Stop-Process RuanControl) since 12-08 — task deleted, script moved to C:\ruan\old\.
- **Registry writes in SOFTWARE and the user hive do NOT survive a fast reset** [V]: HKCU value, HKLM\SOFTWARE value and scheduled-task
  deletions (RuanShots, RuanIpaA1, RuanOneShot came back) were lost even after flush.ps1 (RegFlushKey) + 15-20 s wait; NTUSER.DAT last
  written 2026-12-08 00:51. SYSTEM-hive values (BT class key) and plain files DID survive. Cause unknown. Rule until fixed: persist
  settings in files; neutralize tasks by moving their script files.
- Tablet: Windows on uefi-mpss5 (192.168.10.108). RuanMpssBoot DISABLED (modem off: Airtel auto-activation crash; see modem handover).
  Leftover test scripts moved to C:\ruan\old\.

## CHECKPOINT 2026-12-10 06:55 IST (Claude, user: "save and stop")
- **Base image: `out/uefi-all4.img`** (BOOT-IMAGE.md): 3/3 boots; IP0-only IPA vote, USB0 host, no DBG2, boost off.
- BCD: agy's `debug on` + `loadoptions EEM` broke all1/all2 boots → fixed offline (backup /DATA/tank/ruan-win/backup/20261210/BCD.before-debugoff).
- Restarts: every restart since 12-08 ends in Kernel-Power 41 (shutdown hangs ~10 min, then hard reset). Clean restart persists all hives;
  fast reset loses SOFTWARE/HKCU. Next: bisect the shutdown hang (modem AMSS/IPAB vs Bluetooth; the GPU-only image restarted in 18 s).
- Modem: ruanipab **1.0.0.12** (pipes UL 2 / DL 18, PipeId diag) installed on the tablet; IPAB cellular adapter ENABLED. With qmi_probe
  ipasvc init: `ipa_sio.c:1751` gone → next assert `ds_rmnet_meta_sm.c:5639: Assertion 0 failed` (~1 min after boot, before Airtel
  provisioning). Research of 5639 started then stopped (next: what WDA/DPM data format Windows' Qualcomm stack sends vs Android).
- Tablet now: Windows on uefi-all4 (192.168.10.151), modem crashed (test), RuanIpaA1 task deleted + script moved to C:\ruan\old\,
  RuanMpssBoot disabled, ruanusbattach Start=4, ruanwddm Start=4. Last test log copy: C:\ruan\stage\ipa-a1-last.txt.
- 2026-12-10 (user): SIM now **Jio only** (no Airtel) → Airtel provisioning dropped; modem targets = Jio SMS + data.

## CHECKPOINT 2026-12-10 ~19:50 IST (Claude, user: "save and stop")
- SIM: Jio only now. Android data reference saved: research/android-data/ (QMAPv5 agg 9, DPM DATA5_CNTL) for modem 5639.
- **Restart hang root cause found**: bugcheck 0xA0/0xF0, endless `KeWaitForSingleObject` in `qcsubsys7280+0x220bc` (4/4 dumps) →
  research/restart-hang.md. T1 (modem never started) still hangs. Next: T2 disable the AMSS instance ACPI\QCOM0A1C and restart.
- Tablet: parked in FASTBOOT (T1 restart took 616 s). Debugger now on the tablet: C:\ruan\dbg (+ C:\ruan\sym).

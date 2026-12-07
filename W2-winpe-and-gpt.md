# W2 prep: WinPE boot recipe and GPT fix for ruan (NOTHING here has been run)

Status 2026-12-02: written from README/W1b/ecosystem notes plus small fetches in /DATA/tank/ruan-win/w2/dl
(nabu fix-gpt guide, ArKT-7 `fixgpt` wrapper; its real logic lives in the recovery's `common` script, NOT read).
**2026-12-02 corrections (verified, see STATE.md "Research results"):** §2.1 gdisk keys are `x j <Enter> k <Enter> w y` per LUN (Aloha GPTErrata.md; nabu `common` fixgpt read). §2.2 sda has 32 entries = 1 sector + 3-sector gap, not 128x128 B; size other LUNs' dumps from their LBA1 header. §2.3 the post-fix diff also changes firstUsable/lastUsable/backup-entries LBA; over USB check `blockdev --getss` = 4096 first. §2.4 9008 repair exists (Aloha repair_9008_gpt.py) but needs a firehose we don't have. §1.5 KEP is already built in; watchdog reset is unconfirmed.

Tags: V = read in a source, I = inference, ? = unverified, check before use.

## Part 1: WinPE for the RAM-booted UEFI (W2)

### 1.1 Where to get ARM64 media (legal)
- Microsoft ARM64 ISO: https://www.microsoft.com/software-download/windows11arm64 (free download, browser needed, license only for activation). (I)
- UUP dump (https://uupdump.net, "Windows 11, ARM64, retail"): downloads from Microsoft servers, the converter package builds the ISO on Linux (needs aria2c, cabextract, wimlib-imagex, chntpw, genisoimage). (I)
- About 5 GB: over the 50 MB rule, NOT downloaded. Target dir when the user OKs it: /DATA/tank/ruan-win/w2/iso/.
- boot.wim index 1 = WinPE (bare cmd), index 2 = Windows Setup (has diskpart/dism UI).

### 1.2 Build the WinPE stick from Linux (no Windows needed)
Tools: `wimlib-imagex` (apt install wimtools, not installed here), `sgdisk`, `mkfs.vfat` (also not installed here). Writing the stick is a host-side disk write: check `lsblk` for the right device first, it only touches the stick.
Steps (commands in prose, run by a human):
1. Partition the stick GPT with one type-0700 partition, format FAT32, label WINPE.
2. Loop-mount the ISO read-only, copy `boot/`, `efi/`, `bootmgr.efi` and `sources/boot.wim` keeping paths.
3. FAT32 files must be under 4 GiB: boot.wim is fine, install.wim usually is not; only if the stick should also install, split it: `wimlib-imagex split install.wim install.swm 3800`.
4. Check that `efi/boot/bootaa64.efi`, `boot/bcd` and `sources/boot.wim` exist. Copying the whole ISO contents also works on FAT32 (V, how the ports' guides do it). `mkwinpeimg` is x86 only, skip.
5. Optional: add a `startnet.cmd` into boot.wim offline with `wimlib-imagex update`.

### 1.3 The problem: USB host does not work in our UEFI (V: garnet "USB host NO")
A stick in the tablet's Type-C will not be read. Options, best first (all RAM-only):
1. **RAM disk (recommended).** The iPadOS image already carries a 56 MiB FAT payload copied by a RamDisk DXE to 0xF4000000 (local-uefi.md item 4, mkxnuimg-ruan.py). Put `\EFI\BOOT\bootaa64.efi` + `sources/boot.wim` in a FAT image, register it as a UEFI RAM disk, let BDS auto-boot it. (I)
   - Open: WinPE boot.wim is hundreds of MB; a boot image that large through `fastboot boot` is untested (? bootloader size limit, RAM left after UEFI). First test only a tiny FAT image with `startup.nsh` in the W1b UEFI Shell and check it appears as `fs0:`.
2. **Disk-resident ESP on a spare UFS partition** (UFS works in our UEFI, V). Needs a partition write, so it belongs to W4 rules, not W2.
3. **Fix USB host in UEFI** (XhciDxe present, Type-C role handled by the ADSP, USB2 only). Real work (W5 level); then a hub-powered stick works. (I)
4. Network boot needs USB Ethernet, so USB host too. No.
5. Wrong direction: UsbMsdDxe (device mode) exposes UFS to a PC. It is the W4 write path, not a way to read a stick.

### 1.4 What other ports did (V from ecosystem.md)
- nabu/Aloha, uke, pipa: no WinPE at all. Boot TWRP/recovery, `msc` exposes UFS LUNs to a PC, DISM applies install.wim from the PC, `bcdboot`, then `fastboot boot <uefi>.img` boots the installed Windows from UFS (first boot ~10 min OOBE).
- No source found where PE was booted from a RAM disk on these ports (not searched in code).
- Consequence: the shortest road to a Windows logo may be skipping PE and doing W4 on a fresh partition. Decide with the user. W2 as planned needs 1.3 option 1.

### 1.5 W2 step list
| # | Step | Needs OK? |
|---|---|---|
| 1 | Download ISO (about 5 GB) to /DATA/tank/ruan-win/w2/iso | yes (size) |
| 2 | Extract boot.wim, build FAT image `w2-pe.img` (host only) | no |
| 3 | Add RAM disk payload to the W1b ACPI UEFI image (host only) | no |
| 4 | Tablet in fastboot, `fastboot boot` the RAM-only image, Shell first, then PE | yes: tablet use/reboot, tell redmi-pad-pro-5g-b4 (AGENTS.md) |
| 5 | Success: Windows logo then WinPE prompt. Likely failures: IORT guessed (W1b), winload needs the KernelErrataPatcher (uke), Gunyah watchdog reset about 30 s in (uke) | n/a |

## Part 2: GPT fix and backup/restore (W4 prerequisite)

### 2.1 Facts
- 24H2+ bug (V): Windows rewrites the GPT of every UFS LUN except LUN0 and bricks the device into 9008/EDL. Fix once on EVERY LUN before installing. nabu does it with the recovery script `fixgpt` (code in `common`, unread).
- Task note says "gdisk x j k w" (Aloha GPTErrata). ? I could NOT verify the letters: Aloha's GPTErrata.md was not found at the guessed URL. Do not run them from memory. First read the real text (Project-Aloha docs, and `common` in ArKT-7/twrp_device_xiaomi_nabu), then write the exact commands here.
- sda uses 4096-byte sectors (V, measured): backup disk.img is 125074145280 bytes = 30535680 x 4096, each GPT blob is 24576 B = 6 x 4096. All offsets must use 4096.
- Existing backups: /root/unixnu-work/gpt-backup/ (same files in macOS/host-work/gpt-backup/): `sda-primary.orig.bin` + `sda-backup-tail.orig.bin` (before 2026-11-19), `*.new.bin` (current macOS layout), `sda-gpt-sgdisk.bak`, `disk.img` (huge, do not copy blindly). They cover sda (LUN0) only. Other LUNs are not backed up and I did not check how many ruan has: on a live adb session list `/dev/block/sd?` and each `queue/logical_block_size`.
- sda is already non-stock (userdata shrunk, sda22 unixnu added), so verify it first (`gdisk -l`, verify menu).

### 2.2 Backup (read-only; tablet in Android root or recovery with adb)
Per LUN X (a b c ...), with N = total sectors (`blockdev --getsz` is in 512-byte units, convert to the real block size):
- Primary: read the first 6 sectors (LBA0 protective MBR, LBA1 header, entries 128 x 128 B = 4 sectors) of /dev/block/sdX into `sdX-primary.bin`.
- Backup tail: read the last 5 sectors (entries 4 + header 1) into `sdX-backup-tail.bin`.
- If `sgdisk` exists on the device or on a PC where the LUN shows up, also `sgdisk --backup=sdX-sgdisk.bak`.
- `sha256sum` everything, store in /DATA/tank/ruan-win/w2/gpt-backup-DATE/ and a second copy on another disk.

### 2.3 Fix (do NOT run, ask first)
1. Read the real recipe (see 2.1) and paste the exact commands here.
2. Per LUN, in a PC with the LUN attached read-write (UEFI UMS or recovery msc): gdisk, expert menu `x`, press `?` to check the letters, apply what the recipe says, `v` verify (must say no problems), `w` write.
3. Alternative: nabu recovery `fixgpt` (adb shell); read it first, it may hard-code nabu's LUN layout. (?)
4. Re-read each GPT and diff against the 2.2 backup: only table location fields and CRCs may differ; all partition entries, GUIDs and LBAs identical.

### 2.4 Restore
- Tablet in fastboot/recovery or the LUN visible on a PC: write `sdX-primary.bin` back to LBA 0 and `sdX-backup-tail.bin` back to LBA N-5 (4096-byte units, no truncation), then `sgdisk -v` and, if needed, `sgdisk --load-backup=sdX-sgdisk.bak`. For sda pick `*.orig.bin` (stock layout) or `*.new.bin` (macOS layout) on purpose.
- If already in 9008/EDL: needs a signed SM7435 firehose programmer and Xiaomi auth; none known to us (ask the ROM session). Treat as a full brick, which is why the fix comes before the install.

### 2.5 Steps and approvals
| # | Step | Risk | Needs user OK |
|---|---|---|---|
| G1 | List LUNs and block sizes (read-only adb) | none | no |
| G2 | Back up every LUN GPT, hash, copy twice | none | no |
| G3 | Read Aloha GPTErrata and nabu `common`, finalize commands | none | no |
| G4 | Apply fix to each LUN | partition write, brick if wrong | **yes, user and redmi-pad-pro-5g-b4** |
| G5 | Re-read and diff vs G2 | none | no |
| G6 | Add ESP + Windows partitions (shrink sda21 / sda22), W4 | partition write | **yes** |
| G7 | Boot installed Windows, re-check other LUNs' GPT unchanged | low | yes (tablet use) |

## Risks
- Fix letters unverified (2.1); acting on remembered gdisk keys is the biggest risk.
- 4096-byte sectors: scripts from the 512-byte world corrupt sda.
- Large boot.wim via RAM disk and `fastboot boot` is untested.
- IORT is guessed (W1b); WinPE may hang before any logo.
- No tablet, flash, or partition action was done for this document.

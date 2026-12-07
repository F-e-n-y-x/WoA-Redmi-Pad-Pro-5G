# Power-on dual boot: Android / Windows menu without a PC

Status 2026-12-03: designed and built. Nothing has been flashed, booted or written on the tablet.
**2026-12-05: v2 (§11) = current build**: on top of the L3 daily tree, default Windows, new anti-aliased landscape menu. §5 and the
§6 output rows describe v1 (uefi-dualboot, superseded).
The flash needs the user's explicit OK and the agreement of the ROM session (redmi-pad-pro-5g-b4 owns boot_a).

## 1. Design

```
power on -> PBL/XBL -> ABL -> boot_a (Magisk ramdisk + our patched kernel)
                                  |
                       Image code1 -> shim  (reads SDAM 2 byte 0x66 over SPMI)
                   flag ANDROID / PENDING / foreign / SPMI error           flag NONE
                                  |                                         |
           Android kernel (original "b primary_entry", x0-x3 from ABL)   write PENDING, copy FD -> 0xA7100000, jump
                                                                            |
                                     Silicium UEFI -> RuanTest: PENDING = power-on menu ("ruan")
                                     Android  -> write ANDROID, reset -> ABL -> shim -> Android
                                     Windows  -> bootmgfw.efi from the ESP (no fastboot mark: a restart comes back here)
                                     Fastboot -> reboot reason 2, reset;  Recovery -> reboot reason 1, reset (ABL -> recovery_a)
```

- Android always gets a clean ABL handoff (its own reset, its own DTB/ramdisk/cmdline). The UEFI never boots Android directly.
- boot_a keeps everything it has: the Magisk ramdisk, the v4 boot signature, the header. Only the kernel blob changes:
  one branch, the arm64 `image_size` field, and the appended shim + FD.
- UEFI entry state: x0 = ABL's DTB, x1-x3 = 0. Silicium's BootShim passed x1 = FD source address; Silicium's SEC
  (`SiliciumPkg/Sec/AArch64/ModuleEntryPoint.S`, Netrani `PlatformAssemblyInitialize` = `ret`) writes x0-x3 before reading them, so it makes no difference.
- Every failure in the shim goes to Android: SPMI error, a flag value we never write, a bad FD (`_FVH`), or an FD copy that overlaps.
  A UEFI crash or hang before a menu choice leaves PENDING, so the next boot goes to Android (no boot loop).
- `fastboot boot uefi-*.img` (RAM boot, no shim) still works as before: RuanTest sees no PENDING and runs in test mode.

## 2. Prior art (read by the research agent 2026-12-03, sources cloned in /tmp/rsrch-db, not durable)

| Project | How it picks the OS | Notes |
|---|---|---|
| Project Aloha DualBootKernelPatcher, https://github.com/Project-Aloha/DualBootKernelPatcher (main 36edd37) | **physical GPIO** read in the shellcode (TLMM; Miatoll reads a PMIC GPIO through the SPMI arbiter) | Kernel + raw FD appended. It overwrites code0 and the PE header with shellcode ("This will break the kernel"), keeps code1 as the Linux path, and does not patch `image_size`. It discards x0 on the UEFI path. The unmerged `feature/2610` branch saves/restores x0-x3 and cleans caches. Docs: Project-Aloha/DocumentWebsite `DualBoot/PatchKernel.md` (magiskboot unpack/repack, test with `fastboot boot`, "do not patch a patched kernel"). |
| WOA-Project SurfaceDuoDualBootKernelImagePatcher | hinge/lid GPIO | The original of the scheme. |
| nabu, https://github.com/erdilS/Port-Windows-11-Xiaomi-Pad-5 | WoA Helper flashes the UEFI to boot ("Quickboot"); DBKP with the case magnet / keys | The guide says DBKP "does not work for 50% of users". |
| Renegade edk2-msm | SimpleInit menu loads the Android boot image itself (SDM845, search summary only) | Android without ABL: no ABL-only setup (DT fixups, cmdline). |
| Flag + reset from a UEFI menu | **not found** in any project | So the flag scheme below is ours. ruan has no lid/hinge GPIO, and a key at power-on fights ABL's own key combos. |

What we take from DBKP: the layout (Image | shim | FD) and the code1 hook. What we do differently:
- we keep code0/MZ and the PE header intact (only code1 changes);
- we raise `image_size` (ABL checks it, below);
- we keep x0-x3 on both paths, add I-cache maintenance, and add a re-patch/unpatch round trip.

## 3. Why this works with ruan's ABL (CodeLinaro LA.VENDOR.1.0.c27 QcomModulePkg; Xiaomi's ABL is closed, strings match)

- Placement (`BootLinux.c` `UpdateBootParams`): the kernel base comes from UEFI's KernelBaseAddr/KernelSize. Our UEFI memory map
  mirrors XBL's: "Kernel" 0xA8000000, 256 MiB. A raw Image with `image_size` != 0 is loaded at base + text_offset (0).
  The ramdisk goes at the top of the region and the DTB 2 MiB + 1 page below it.
- The raw kernel is copied with `CopyMem(KernelLoadAddr, Kptr, kernel_size)`. The only 64-bit size check is
  `ImageSize > DeviceTreeLoadAddr - KernelLoadAddr` ("DTB header can get corrupted due to runtime kernel size").
  mkdualboot.py sets `image_size` = max(original, patched kernel length), so ABL itself guarantees the DTB/ramdisk do not land on the FD.
  Sizes: b40 kernel 50.5 MB -> 53.7 MB, far below 256 MiB.
- The FD target 0xA7100000 is below the Kernel region, so the copy never overlaps the source. The shim also checks this.
- `fastboot boot` of a v3/v4 image is supported on an unlocked device (`CmdBoot`, `ENABLE_BOOT_CMD`). vendor_boot then comes from
  the current slot's partition (`VerifiedBoot.c`). Our UEFI images are v4 and already boot this way. Whether **Android**
  boots from a `fastboot boot` image on ruan is test T0.
- AVB: the ROM's vbmeta has flags 3 (verification off), and Magisk already changed boot_a. The AVB footer is dropped; check
  `vbmeta_a` flags in T0 (below) before flashing.

## 4. The flag

**Not the reboot-reason cell (SDAM 2 byte 0x48).** ABL's `GetRebootReason` (`LinuxLoader.c` L99-101) calls
`RstReasonIf->ClearResetReason()` right after reading it, so the shim would always see 0. This matches our logs: every
`bootloader mark` showed `00 -> 04`. After each mark the tablet went to fastboot, and the next run read 00 again.
IMEM `restart_reason@65c` is also out: it already has XBL/ABL meaning (download mode cookies).

**Chosen: PMK8350 SDAM 2 (SID 0, peripheral 0x7100), byte 0x66**, through the same SPMI APID as the proven bootloader mark.
Evidence and limits:
- ruan-live.dts `sdam@7100` declares only `restart@48` (bits 7:1, `qcom,reboot-reason`). No other ruan DT node
  references SDAM 2. `pmic-pon-log` uses `sdam@7400`, `ufs_dev@94` is in `sdam@7000`, and `scaling@bf` is in `sdam@8600`.
- Other boards use other bytes of sdam@7100: Xiaomi garnet (SM7435) `cl_brake@7c`, Motorola parrot `restart@a0`, AYN
  qcs8550 `rtc-offset@bc`. 0x66 avoids all of them.
- SPMI ownership: SDAM 2's APID is owned by EE 0 (apps). RuanTest checks this before every write. Only apps-side
  software (XBL, ABL, Linux, our UEFI) and the PMIC's own PBS can change it; the ADSP/modem EEs cannot write it.
- Memory range per `qcom-spmi-sdam.c`: 0x40 .. 0x40 + 32*SIZE(reg 0x44) - 1. Never touch 0xE5/0xE6 (PBS triggers).
- **Not provable statically:** closed XBL/PBS code could use 0x66. Hence test T1 (read-only dump in several states), and the
  shim never writes over a value it did not write itself (it boots Android instead). If T1 shows 0x66 non-zero,
  change `DB_FLAG_ADDR` in `windows/tools/dualboot/DualBootFlag.h` to a byte that is 0 everywhere. The private tree's
  RuanTest/DualBootFlag.h is a symlink to it. Then run `make -C windows/tools/dualboot`, rebuild the UEFI, regenerate
  `uefi/dualboot.patch` and re-run mkdualboot.py.
- SDAM keeps its contents across the reset RuanTest uses (`EfiResetCold` -> PSCI SYSTEM_RESET). That is proven for byte 0x48:
  ABL saw the bootloader mark. T3 proves it for 0x66 and shows that ABL/XBL leave 0x66 alone.

| Value | Written by | Shim does |
|---|---|---|
| 0x00 NONE | RuanTest after a menu choice; shim after consuming | writes PENDING, starts UEFI |
| 0x5A PENDING | shim before UEFI | (UEFI never reached a choice) writes NONE, boots Android |
| 0xA5 ANDROID | RuanTest menu "Android", read back before the reset | writes NONE, boots Android |
| anything else | not us | boots Android, writes nothing |

## 5. Menu (RuanTest in the dual boot build) — v1, superseded by §11

Big centred UI on the 1600x2560 portrait panel, dark background:
- title "ruan" (glyphs x16);
- one bar per entry, x8 glyphs, selected bar in blue: Android / Windows / Fastboot / Recovery;
- "Android in 5 s" countdown and "Volume: move   Power: select" (x5).

Vol+/Vol- move, Power selects, any key stops the countdown. Text is portrait like all UEFI output (no rotation).

ruan.cfg (`\ruan\ruan.cfg` on the Windows ESP, read-only) gets two keys, used only in the power-on menu:

| Key | Values | Default | Effect |
|---|---|---|---|
| `boot_default` | `android`, `windows` | `android` | entry the countdown starts |
| `boot_timeout` | 0..60 | 5 | seconds; 0 = start the default at once |

In the power-on menu these are forced: `pc_window=0`, `touch_probe=0`, `fastboot_on_reset=0` (a Windows restart comes back to
the menu), no acpiview Shell run, no 1.5 GiB push disk. All other keys (`usb`, `otg`, `display`, `scale`) apply to Windows as before.

RAM-boot mode (`fastboot boot` of the UEFI image) shows a fifth entry, "PC link" (log/push session). The default stays Windows
after `menu_timeout`, as before. The old "Windows (USB host)" and "Windows (USB debug)" entries are now one "Windows",
whose mode comes from `usb=`; LoadCfg still forces host, a user decision from 2026-12-03.

At start, RAM-boot mode logs a read-only SDAM 2 dump: `dualboot: sdam7100 apid N SIZE reg 0x.. / 40: xx xx ...`.

Not changed: the BDS 3600 s backstop in PlatformBootManager.c still marks fastboot. It only fires if the menu or UEFI sits there for an hour.

## 6. Files (v1; v2 tree, patch and outputs: §11)

| Path | What |
|---|---|
| `windows/tools/dualboot/shim.S`, `shim.c`, `shim.ld`, `DualBootFlag.h` | the shim (4.7 KiB incl. 4 KiB stack); `make` -> `shim.bin`; refuses relocations/adrp |
| `windows/tools/dualboot/mkdualboot.py` | `mkdualboot.py <boot.img> <SILICIUM_UEFI.fd> <out.img>`; `--unpatch <img> <out>`; re-patching a patched image unpatches first; self-check re-parses the output |
| `windows/tools/dualboot/shimtest.c` | `make test`: flag logic against a software SPMI arbiter |
| `windows/tools/dualboot/emutest.c` | `make emu IMG=<patched.img>`: runs the real patched kernel head + shim under qemu-aarch64 for flags 00/A5/5A/33 |
| `windows/tools/dualboot/cfgtest-boot.c` | `make cfgtest`: ruan.cfg parser incl. boot_default/boot_timeout |
| `windows/uefi/dualboot.patch` | RuanTest + fdf changes, private tree vs the shared tree |
| `/DATA/tank/ruan-win/uefi-dualboot` | private UEFI tree (copy of uefi-ruan, Build/ deleted, fdf = AcpiTablesTOUCH.inf = daily ACPI set) |
| `/DATA/tank/ruan-win/dualboot/` | outputs (2026-12-03 19:41): `SILICIUM_UEFI.fd` (sha256 `bff2c8da…89db4`), `uefi-dualboot.img` (RAM-boot UEFI of the same build, `89340c06…99206`), `build.log` |

Build: `cd /DATA/tank/ruan-win/uefi-dualboot && .venv/bin/python3 build_uefi.py -d ruan`, then copy
`Build/ruanPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd` and `Mu-ruan.img` into `/DATA/tank/ruan-win/dualboot/`.

Checked on the PC (2026-12-03), with the b40 release boot.img and the stock Magisk boot image:
- patch, re-patch (byte-identical) and unpatch all work; the unpatched image equals the input payload byte for byte;
- `make emu` takes the right path for every flag value, with x0 (DTB) and x1-x3 intact on both paths;
- PENDING/NONE are written as designed.

## 7. RAM-only test plan (nothing flashed; I do not run these; tablet in fastboot = serial <redacted>)

0. **Back up boot_a first** (read-only on the tablet; streams to the PC, nothing written there). Android up, adb root (Magisk):
   ```
   adb -s <dev> shell getprop ro.boot.slot_suffix                       # expect _a
   adb -s <dev> exec-out su -c 'dd if=/dev/block/by-name/boot_a bs=4M 2>/dev/null' > /DATA/tank/ruan-win/dualboot/boot_a-$(date +%Y%m%d).img
   adb -s <dev> exec-out su -c 'dd if=/dev/block/by-name/vbmeta_a bs=4096 count=1 2>/dev/null' > /DATA/tank/ruan-win/dualboot/vbmeta_a-head.img
   ls -l /DATA/tank/ruan-win/dualboot/boot_a-*.img                       # 134217728 B
   python3 -c "import struct,sys;d=open(sys.argv[1],'rb').read();print(d[:8],struct.unpack_from('>I',d,120)[0])" /DATA/tank/ruan-win/dualboot/vbmeta_a-head.img   # b'AVB0' 3
   sha256sum /DATA/tank/ruan-win/dualboot/boot_a-*.img                   # copy to /DATA/blue/ruan-win-backup/ too
   ```
   Build the test image from that backup:
   `python3 windows/tools/dualboot/mkdualboot.py <boot_a-backup> /DATA/tank/ruan-win/dualboot/SILICIUM_UEFI.fd /DATA/tank/ruan-win/dualboot/patched-boot.img`
   then `make -C windows/tools/dualboot emu IMG=/DATA/tank/ruan-win/dualboot/patched-boot.img`.
   - **T0 control:** `fastboot -s <redacted> boot <boot_a-backup>` → Android boots, Magisk root works.
     This proves Android boots from a RAM image (vendor_boot from flash). Android runs here, so tell redmi-pad-pro-5g-b4 first.
   - **T1 flag byte, read-only:** `fastboot -s <redacted> boot /DATA/tank/ruan-win/dualboot/uefi-dualboot.img`. In the menu pick
     "PC link" (5th entry); `windows/tools/ruan-fetch.py` (or ruan-test.sh) reads the log; `grep '^dualboot:' log.txt`.
     Gate: the SIZE reg must put 0x66 inside the memory (0x40 + 32*SIZE > 0x66, i.e. SIZE >= 2), and the `dualboot: sdam7100 60:`
     row's 7th byte (0x66) must be 00. Also from Android, read-only (`<sdam2>` = the device the first command prints):
     ```
     adb -s <dev> shell su -c 'for d in /sys/bus/nvmem/devices/*; do echo "$d $(readlink -f $d/of_node)"; done' | grep sdam@7100
     adb -s <dev> exec-out su -c 'dd if=/sys/bus/nvmem/devices/<sdam2>/nvmem bs=1 skip=64 count=128 2>/dev/null' | xxd   # whole memory; SDAM 0x66 = xxd offset 0x26
     adb -s <dev> exec-out su -c 'dd if=/sys/bus/nvmem/devices/<sdam2>/nvmem bs=1 skip=102 count=1 2>/dev/null' | xxd   # the flag byte alone ("flag read" below)
     ```
     Repeat once after a normal reboot and once after a fastboot round trip. Non-zero at 0x66: change DB_FLAG_ADDR (§4) first.
   - **T2 chain to Windows:** `fastboot boot patched-boot.img` → Silicium logo → "ruan" menu, "Android in 5 s".
     Vol-down to Windows, Power → Windows from UFS. A Windows restart now boots the *flashed* (unpatched) boot_a, i.e. Android.
   - **T3 Android entry:** `fastboot boot patched-boot.img`, pick Android (or wait 5 s). Flag 0xA5 + reset, then ABL boots the
     flashed boot_a → Android. Flag read (T1): **a5** proves it survived the reset and ABL/XBL.
   - **T4 shim Android path:** `adb reboot bootloader`, `fastboot boot patched-boot.img` → the shim sees A5 and boots the Android
     kernel from the patched image (no menu). Check Magisk root (`su -c id`) and flag read = **00**.
   - **T5 other entries:** `fastboot boot patched-boot.img` → menu → Fastboot (back in fastboot), then again → Recovery
     (recovery_a starts).
   - **T6 fallback:** `fastboot boot patched-boot.img`; while the menu shows, hold Power until the tablet resets. Android
     comes up from flash; flag read = 5a. `fastboot boot patched-boot.img` again → straight to Android (PENDING fallback), flag read 00.

## 8. Flashing (only with the user's OK and redmi-pad-pro-5g-b4's agreement; after T0-T6 pass)

```
fastboot -s <redacted> getvar current-slot          # a
fastboot -s <redacted> flash boot_a /DATA/tank/ruan-win/dualboot/patched-boot.img
fastboot -s <redacted> reboot                       # power-on path: menu -> 5 s -> Android
```
Only boot_a, no slot change, no vbmeta change.

**Recovery plan.** ABL and fastboot do not depend on boot_a: Power+Vol-down at power-on always reaches fastboot.
(After a manual entry, run `fastboot reboot bootloader` once.) Then:
```
fastboot -s <redacted> flash boot_a <boot_a-backup>.img     # the dd backup from step 0, byte for byte
fastboot -s <redacted> reboot
```
- Menu crashes or hangs: hold Power until reset. The next boot goes to Android (PENDING).
- Shim never reaches UEFI (e.g. SPMI refused): Android boots as if unpatched.
- Android does not boot after "Android": Vol-down → fastboot → flash the backup.
- `python3 mkdualboot.py --unpatch patched.img out.img` also gives back the original kernel. The AVB footer is
  not restored, so prefer the dd backup.

## 9. Updates

- **Android OTA / new ROM build:** the new boot_a is unpatched, so the tablet boots straight to Android (safe).
  Re-apply: dd the new boot_a (§7 step 0), run mkdualboot.py, flash. A/B OTAs write the other slot and switch to it:
  patch that slot's partition (`boot_b`), never the inactive one.
- **Magisk update ("Direct install"):** magiskboot repacks the kernel blob as is, so the patch should survive. Check the menu
  after the reboot, and if it is gone, re-apply. Not tested; magiskboot is not installed here.
  "Install to inactive slot", "Restore images" or "Uninstall" bring back an unpatched boot: re-apply.
- **New UEFI (RuanTest/ACPI changes):** rebuild the private tree (v2: `/DATA/tank/ruan-win/uefi-db2`), then
  `mkdualboot.py <current patched boot_a dump> <new SILICIUM_UEFI.fd> <out>`. It unpatches first, so there is no double patch.
- Port shared-tree changes into the private tree with `windows/uefi/dualboot2.patch` (v2, base uefi-ucsi = L3; v1 was `dualboot.patch`). It touches only RuanTest.

## 10. Open / not verified

- **Off-mode charging (decision for the user, test after flashing):** plugging a charger into a powered-off tablet makes ABL boot
  boot_a in charger mode (`androidboot.mode=charger`). The shim cannot see that, so the menu appears and its default (Android) resets.
  After that reset the PMIC power-on reason is a reset, not a charger insert, so the tablet most likely boots fully into Android
  (or Windows with `boot_default=windows`) instead of showing the charging screen. Possible fix once a charger boot has been
  observed on ruan: the shim reads the PMK8350 PON reason and boots Android directly on a charger power-on. Not built: the
  register/bit must come from a real charger boot, not a guess. Test: power off, plug in the charger, watch.

- No device run yet: Power key code in this menu (first ctl runs logged it), whether ABL's ImageSize check passes with
  KernelSize from XBL (expected), byte 0x66 contents (T1), and Android from `fastboot boot` (T0).
- Startup cost for Android: UEFI start + 5 s menu + one extra XBL/ABL pass (estimate 10-15 s more than today).
- Portrait text: if the tablet is held landscape the menu is sideways, like all UEFI output.

## 11. v2 2026-12-05

### What changed
- **Base = L3** (daily image `out/uefi-ucsi-l3.img`, tree `/DATA/tank/ruan-win/uefi-ucsi`, not modified). Private tree
  `/DATA/tank/ruan-win/uefi-db2` = uefi-ucsi + `windows/uefi/dualboot2.patch` (RuanTest only; the patch reproduces the tree byte for byte).
  `diff -rq uefi-ucsi uefi-db2` (no Build) lists only: RuanTest.c, RuanCfg.h, RuanTest.inf, BootResetCore.h (+`br_set_reason`),
  new DualBootFlag.h (identical to `windows/tools/dualboot/DualBootFlag.h`), BootMenuUi.c/.h, BootMenuFont.h, plus Mu-ruan.img/AutoGen id.
- Rejected v1 hunks, ported by hand:
  - ruan.fdf: **not ported**. v1 switched ACPI to AcpiTablesTOUCH. L3 keeps AcpiTablesUCSI.inf, so the fdf is unchanged.
  - RuanCfg.h: L3 has no `otg=`. Its fields are followed by `BootAndroid`, `BootTimeout` and the new `MenuRotate`.
    Defaults: `boot_default=windows`, `boot_timeout=5`, `menu_rotate=90`. LoadCfg logs all three.
  - RuanTest.inf: + DualBootFlag.h, BootMenuUi.c/.h, BootMenuFont.h.
  - RuanTest.c entry: see the mapping below.
- **Menu entries** (Vol+/Vol- order): Windows, Android (cards), then Fastboot and Recovery (small row). RAM-boot (test) mode adds
  "PC link" and "Windows (host)".
  - "Windows" = **L3's default entry**, "USB debug: PC link": WPSS + WifiSmmuBypass + ADSP stage 1 + AdspSmmuBypass, DBG2 installed,
    NOBOOST host switch + femto CFG0 fix + 6 s USB hold, bootmgfw from the UFS ESP. Unchanged code path.
  - "Windows (host)" = L3's "USB host" entry (same path without DBG2).
  - Recovery = reboot reason 1 + reset (ABL -> recovery_a).
- **Flag timing (safety, new):** for Windows, PENDING -> NONE is written in BootEsp after LoadImage of bootmgfw and right before
  PrepareWindows/StartImage. A hang or reset in WPSS/ADSP/DBG2 therefore still leaves PENDING, and the next power-on boots Android.
  - Fastboot/Recovery write NONE before their reset.
  - Android writes ANDROID (read back) and resets. If that fails: fastboot, and PENDING stays (next power-on = Android).
  - bootmgfw returns / no ESP: `BootAndroid()` (§1 "failures -> Android").
- **Screen ownership:** while the drawn menu is up, console lines (key log, menu list) go only to the RAM log, not to the panel.
  - RAM-boot mode: after the choice the screen is cleared and the L3 log lines show again (camera channel).
  - Power-on mode: "Starting Windows…" stays until bootmgfw. The hook is un-muted right before StartImage.

### UI (BootMenuUi.c, portable C, integer-only)
- Drawn into a logical canvas: 2560x1600 for `menu_rotate=90/270`, the panel's 1600x2560 for 0. Then rotated into a portrait
  buffer (W/H from the GOP mode, 1600x2560 32 bpp, PcdFrameBufferWidth/Height) and Blt'd.
  - Countdown ticks (20 Hz) redraw and Blt only the countdown band (host: 0.5 ms vs 25 ms for a full frame).
  - The harness checks that a band redraw gives the same pixels as a full draw.
- `menu_rotate=90`: logical top = the panel's **right** edge (as scanned out); 270: the **left** edge.
  **Which one is "up" in the user's landscape hold is not verified on the device.** If the menu is upside down, set `menu_rotate=270`.
- Design: dark slate background (vertical gradient, 4x4 ordered dither), one blue accent (#5BA2FF).
  - Two 720x560 rounded cards (r 44) with original vector marks: a 2x2 pane mark (blue) and a generic handheld outline (green).
  - Selected = accent ring 5 px + brighter surface + soft glow, so the state is not shown by colour alone. Unselected = 2 px hairline,
    dimmed mark and label.
  - "Default" tag on the boot_default card.
  - "Starting Windows in 5" + a 520 px bar that empties. After any key: "Press Power to start <entry>" (Fastboot/Recovery:
    "restart into").
  - Pill row for Fastboot/Recovery, device name on top, hint "Volume move · Power select" at the bottom (key names brighter).
  - Text >= 4.5:1 on its surface (dimmest text #808B9C on ~#0D1015).
  - The ui-ux-pro-max `--design-system` match was off-topic (landing-page neumorphism) and was not used. Its UX rules were applied:
    contrast, a visible focus indicator, state not by colour alone.
- Text: Inter (SIL OFL 1.1, Debian fonts-inter, `/usr/share/fonts/opentype/inter`). Alpha atlases are made on the PC by
  `windows/tools/dualboot/mkfont.py` (FreeType via Pillow 11.1, GPOS kerning via raqm) and go into `BootMenuFont.h`:
  - SemiBold 84 px (card labels, 12 glyphs);
  - Medium 44 px and Regular 36 px (ASCII + `·` + `…`).
  - Header sha256 `f13ec7e5eab9f679…`; regeneration on this PC is byte-identical.
  - FV impact: FVMAIN_COMPACT 42% -> 44% full.
- **Touch: not added.** RuanTest's UEFI touch code (TouchProbe) only reads the NT36532 chip ID over GENI SPI. Touch selection would
  need a full report/coordinate parser, which is not cheap and not proven, so the menu uses keys only (touch_probe stays forced off
  in power-on mode).

Preview (synthetic host renders of the exact BootMenuUi.c, `make -C windows/tools/dualboot preview`), `windows/testing/bootmenu-preview/`:
`*-held.png` = as held (logical canvas), `*-panel.png` = the portrait panel as scanned out.

| File | State |
|---|---|
| 01-windows-countdown | rotate 90, Windows default + selected, "Starting Windows in 4", bar |
| 02-android-selected | countdown stopped, Android selected |
| 03-countdown-stopped | countdown stopped on Windows |
| 04-fastboot-selected | small row selected |
| 05-starting-windows | after Power: "Starting Windows…" |
| 06-android-default | rotate 270, boot_default=android countdown |
| 07-ram-boot-pclink | RAM-boot mode: 4 chips, PC link selected |
| 08-rotate0-countdown | rotate 0 (portrait, panel only) |

### Outputs (`/DATA/tank/ruan-win/dualboot2/`, built 2026-12-05 17:22 as ayush)
| File | sha256 |
|---|---|
| `SILICIUM_UEFI.fd` (for mkdualboot.py) | `3c1fe9836dd3932571dd810a717828a5e35e4082ee8e347c94160a3f5f509022` |
| `uefi-db2.img` (Mu-ruan.img, RAM-boot `fastboot boot` image) | `34fbeb31380452647efc53a3232b0e79d1dc06eae37c0903537846ccd41debb1` |
| `build.log` | build_uefi.py output |

PC checks 2026-12-05:
- `make test` (shim flag logic): ok.
- `make cfgtest`: ok. cfgtest-boot.c is now standalone, because the old cfgtest.c asserts `otg=`, which L3 does not have.
- `make preview` incl. the rotation self-check: ok.
- RuanTest.efi has no FP/SIMD instructions and no memcpy/memset calls.
- **No boot_a dump exists** (`/DATA/tank/ruan-win/dualboot/` has none; none was fetched). `make emu` therefore ran only on a
  mkdualboot.py image of the **b40 release boot.img** (read from work/release, written to /tmp, then deleted).
  - flag 00 -> UEFI at 0xA7100000 + writes 5A; A5 -> Android + writes 00; 5A -> Android + writes 00; 33 -> Android, no write.
  - x0 (DTB) and x1-x3 are intact on both paths.
  - `--unpatch` gave back the original image bytes (input minus the partition padding).

### Behaviour vs L3 (RAM boot, `fastboot boot uefi-db2.img`)
- New: a read-only SDAM 2 dump (`dualboot:` lines) and the flag read at start.
- New menu UI and entry order. The default after menu_timeout (15 s) is still L3's "Windows (USB debug)", with an identical Windows
  path. "Windows (host)" is now a small-row entry.
- New entries:
  - Android (writes flag A5 + reset; with an unpatched boot_a nothing reads it, and A5 stays until a patched boot_a consumes it once);
  - Recovery.
- Menu text is no longer echoed on the panel during the menu (it is in the RAM log). The cursor is off.
- Two 16 MiB pool buffers exist only while the menu runs.

### RAM-only test steps for v2 (nothing flashed; tablet in fastboot = serial <redacted>; the windows/ session runs these)
- **R1 look + orientation + keys, no shim:** `fastboot -s <redacted> boot /DATA/tank/ruan-win/dualboot2/uefi-db2.img`.
  1. Hold the tablet in landscape. The menu must read upright.
     If it is upside down: `menu_rotate=270` in `\ruan\ruan.cfg` on the ESP (edit from Windows), then repeat.
  2. Vol+/Vol- must move Windows -> Android -> Fastboot -> Recovery -> PC link -> Windows (host).
  3. Pick "PC link", then `windows/tools/ruan-fetch.py` and `grep -E '^(dualboot|menu: key|RuanTest: cfg)' log.txt`:
     - the Power key code;
     - the cfg line shows boot_default/boot_timeout/menu_rotate;
     - this is also T1 (the SDAM 0x66 byte must be 00; see §7 T1).
  4. A second run with no key (15 s): Windows starts exactly as with L3 (Wi-Fi, ADSP, UCSI, DBG2).
  - **Do not pick Android in R1 before the PC-link SDAM dump has been read.** The RAM-boot Android entry writes 0xA5 to 0x66, and with
    an unpatched boot_a nothing clears it. After that, T1 shows a5 (expected, not a foreign value), and the first patched boot
    takes the T4 path (Android once, flag -> 00) instead of showing the menu. Read the flag, or run one patched boot, before T2.
  - For `cycle.sh`, copy the image to `out/uefi-db2.img` and add it to the allowlist (not done here).
  - PC cable only is fine: the default entry is device mode + NOBOOST, as in L3.
- **T0-T6 (§7) unchanged, with these differences:**
  - Use `dualboot2/SILICIUM_UEFI.fd` in mkdualboot.py.
  - The power-on menu defaults to **Windows in 5 s**.
    - T2: just wait 5 s (or press Power) -> Windows.
    - T3: Vol-down once (Android card), then Power.
    - T5: Vol-down to Fastboot / Recovery.
  - New check in T2: after Windows is up, read the flag (§7 T1, from Android later): it must be 00 (written before StartImage).
  - T6: hold Power while the menu shows -> next power-on: Android (PENDING).
- All of T0/T2-T6 need the boot_a dd backup from §7 step 0 first (Android + root).

### Open risks (v2)
- The RAM-boot Android entry writes SDAM 0x66 before T1 has confirmed that the byte is unused (v1 had the same exposure). The
  dump at start is read-only and runs before the menu, so read it (R1 step 3) before anyone picks Android.
- Not run on the device: look on the real panel (gamma, brightness), physical "up" edge, draw speed (host 25 ms per full frame;
  expect a few times slower on the A78 in UEFI, which is fine for key events), and the Power key code in this menu.
- With Windows as default, an AutoReboot bugcheck loop boots Windows again on every restart, but the menu still shows each time and
  Vol-down + Power reaches Android. `boot_timeout=0` with `boot_default=windows` removes that escape: Android is then reachable only
  by editing ruan.cfg or through PENDING (hold Power during UEFI). Do not use it.
- Off-mode charging (§10) gets worse: with default Windows, plugging a charger into a powered-off tablet would most likely boot
  **Windows**. The charger-PON check in the shim is still not built.
- The "Starting Windows…" screen stays for about 6-10 s before bootmgfw (L3's USB host hold + WPSS/ADSP). Unchanged by design.

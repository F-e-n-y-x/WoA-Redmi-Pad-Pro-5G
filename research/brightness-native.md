# Native Windows brightness on ruan: Settings/Quick Settings slider, WmiMonitorBrightness, brightness keys (2026-12-03)

Tags: **V** = read in code, binary or a primary source here; **C** = someone else's claim or result, not re-checked here; **I** = inference.
Nothing was installed on the tablet. Driver built and signed, not loaded.

## 1. Answer: (a), our own display-only driver (KMDOD), root-enumerated first
The smallest path is the one topaz-woa (Redmi Note 12 4G, SM6225, Mu-Silicium, GOP framebuffer) already shipped:
- a KMDOD fork owns the GOP framebuffer;
- it answers `DXGK_BRIGHTNESS_INTERFACE` v1;
- the monitor's driver key gets `BrightnessControl=1`;
- BasicDisplay is disabled with `ConfigFlags=1`.

The user confirmed the slider worked there (C, github.com/MakrSas/topaz-woa `docs/NOTES_brightness.md` at commit 7f46554,
"RESULT (2026-10-02 ~22:50): Windows brightness slider WORKS", `WmiMonitorBrightness` 101 levels).

Prototype: `drivers/ruandisplay/` (section 3). It forwards every SET to `ruanbacklight`'s IOCTL, so it has no I2C code of its own.

### (b) ACPI `_BCL/_BCM` with BasicDisplay: no
- **V** `BasicDisplay.sys` 10.0.26100.1 (from `install-pro.wim` index 1) does not contain the brightness interface GUIDs v1/v2/v3:
  - {FDE5BBA4-...} v1
  - {148A3C98-...} v2
  - {197A4A6E-...} v3

  (byte search of `bytes_le`). `dxgkrnl.sys` from the same image contains all three. So BasicDisplay cannot be the brightness
  provider. Its `QueryInterface` (PDB public `?QueryInterface@BASIC_DISPLAY_DRIVER@@...`) answers something else.
- **V** `basicdisplay.inf` binds only `ROOT\BASICDISPLAY`, so the adapter has no ACPI node. monitor.sys's own ACPI path (it
  contains `_BCL`, `_BCM`, `_BQC`, V) needs a monitor devnode with an ACPI companion. That means an ACPI-enumerated adapter
  whose child has a matching `_ADR`. BasicDisplay on a root devnode never has one.
- **V** BasicDisplay does have ACPI child code (`EnumerateAcpiChildren`, `IsAcpiChildInternal`, `AcpiEdid`,
  `DetermineAcpiId`), for the x64 case where it is the fallback driver of a PCI VGA device with an ACPI node.
  - Rebinding BasicDisplay to an ACPI device through our own INF (`Include/Needs`) is possible in theory (I).
  - But `_BCM` would then have to drive the GENI I2C engine from AML with SystemMemory OperationRegions and polling loops. That is
    fragile, and it would be a second writer next to ruanbacklight.
  - Rejected.

### (c) Monitor-driver or WMI shim on BasicDisplay: no
- **V** monitor.sys 26100 reads `BrightnessControl` (UTF-16 string in the binary) and contains `\DosDevices\LCD`.
- **C** topaz's RE of dxgkrnl/monitor.sys 22621 (NOTES_brightness.md "Research agent report") says `BrightnessControl` bit 0 makes
  monitor.sys create `WmiMonitorBrightness` / `\\.\LCD`, and every SET then goes to the adapter's brightness interface.
- BasicDisplay has no such interface, so the slider would show and do nothing.
- dxgkrnl calls `DxgkDdiQueryInterface` directly, not through an IRP, so a PnP filter cannot add the interface (I).

## 2. What dxgkrnl and monitor.sys require (topaz findings; they apply to us as-is)
| Rule | Tag | Consequence for ruandisplay |
|---|---|---|
| A **root-enumerated** adapter is not the POST device: `DxgkCbAcquirePostDisplayOwnership` returns success with Width 0 | C (topaz log) | fall back to the fixed framebuffer 0xB8000000, 1600x2560, pitch 6400 (gpu.md, MemoryMapLib "Display Reserved") |
| `DpiFdoEnumChildDevices` fails StartDevice with STATUS_NOT_SUPPORTED for INTERNAL/LVDS/eDP/UDI-embedded children of a non-POST adapter | C (topaz RE 22621 + 3 failed boots) | root: child technology OTHER |
| An **ACPI-enumerated** display adapter is POST automatically (unless `GraphicsDrivers\DisableAutoAcpiPostDevice`), gets the real GOP info, and may report INTERNAL | C (topaz RE; their ACPI GPU0 adapter got the GOP info and "Integrated Monitor"). **V** the 26100 dxgkrnl contains the value name, misspelt `DisableAutoAcpiPostDeivce`, and `SoftGPUAdapter` | ACPI route: INTERNAL, no registry hacks (section 5) |
| monitor.sys creates `WmiMonitorBrightness` only for an internal connector **or** `BrightnessControl`=1 in the monitor's driver key | C (topaz RE) + V (value name in 26100 monitor.sys) | root route: `ruan-brightness.ps1` sets it on `DISPLAY\RUA7435` |
| The sample's async Present (worker thread + fake `DXGK_INTERRUPT_DISPLAYONLY_PRESENT_PROGRESS`) returns STATUS_PENDING. Without an interrupt, dxgkrnl stops the adapter (event 4113) | C (topaz v0.5 → v0.6) | Present is always synchronous |
| BasicDisplay + KMDOD both enabled → two monitors on one framebuffer, artifacts, scale flipping | C | BasicDisplay `ConfigFlags=1` (registry, then reboot; never a hot disable) |
| `devcon update/restart` of the adapter DWM holds → PnP hang; a new .sys is picked up only after a reboot | C | install = stage + reboot |
| dxgkrnl asks for brightness v3, then v2, then v1. v1 alone is enough | C | v1 only |
| Windows restores the saved brightness itself at boot (calls SetBrightness) | C | see the boot-write note in section 4 |
| Windows re-applies a saved rotation at boot | C (topaz BSOD, P8_gpu.md) | reset rotation to portrait before any display-driver swap (rotation.md) |

## 3. Prototype: `drivers/ruandisplay/` (built, test-signed, NOT loaded)
- Base: Microsoft `Windows-driver-samples/video/KMDOD`, commit 47e616d (MS-PL, `LICENSE-MSPL.txt`).
  - Upstream files are kept except for the changes listed here.
  - The topaz fixes are re-implemented from their notes, not copied: the topaz-woa repo has no licence of its own.
  - URLs:
    - https://github.com/microsoft/Windows-driver-samples/tree/main/video/KMDOD
    - https://github.com/MakrSas/topaz-woa/tree/main/drivers/TopazDisplay
- Changes vs the sample:
  - `bdd.cxx` StartDevice: if the POST info is real, use it and set `IsInternal` (→ child INTERNAL). If Width is 0 (root device),
    use the `RUAN_FB_*` framebuffer and report OTHER.
  - `bdd.cxx` GetEdid: synthesized EDID (`ruan.cxx`).
  - `blthw.cxx`: always synchronous Present.
  - `bdd_dmm.cxx`:
    - offers Rotate90/180/270 and accepts them in path validation. BltBits already handles all four (V, bltfuncs.cxx). BasicDisplay
      offers all four too (rotation.md), so this is not a regression.
    - native mode only, no extra sample source modes (as topaz).
  - `bdd_ddi.cxx`: `DxgkDdiQueryInterface` = `RuanDdiQueryInterface`.
  - Includes are lower-cased for the Linux build.
- `ruan.cxx`:
  - EDID: "RUA" product 0x7435, giving monitor `DISPLAY\RUA7435`.
    - 1600x2560 at 60 Hz, 163 x 261 mm. The DT gives `qcom,mdss-pan-physical-*` 0x65d/0xa2e in 0.1 mm units, which is 12.1".
    - The DT vfp 2784 does not fit the DTD's 6-bit field, so the vertical blanking moved into the back porch. Windows does not
      drive the link.
    - `edid_check.py` decodes and asserts the table on every build.
  - Brightness interface v1: 101 levels 0..100.
    - `SetBrightness(p)`: open `\??\RuanBacklight` (per call, no reference kept), then `IOCTL_RUANBL_SET` 0x80012004 with `p`.
      ruanbacklight maps it to SY7758 level 16..1600 on both chips. 0 % is still lit.
    - `GetBrightness`: the last level set, or one `IOCTL_RUANBL_GET` at first use.
    - The IOCTL wait is bounded to 1 s, then `IoCancelIrp` (raised to APC_LEVEL so the threaded IRP cannot be freed under it).
      Reason: ruanbacklight's default queue is power-managed, so a request sent before BKL0's D0Entry is held, not failed. An
      unbounded wait in the boot-time SET could hang display start.
  - Status value `HKLM\SYSTEM\CurrentControlSet\Enum\<adapter instance>\Device Parameters\RuanDisplayStatus`. It is written at
    StartDevice and on every SET, e.g. `post=0 fb=B8000000 1600x2560 pitch 6400 fmt 21 child=OTHER; set 40% st=00000000 sets=3`.
    fmt 21 = D3DDDIFMT_X8R8G8B8. That matches the GOP: SimpleFbDxe sets 32 bpp = `PixelBlueGreenRedReserved8BitPerColor`, V,
    SimpleFb.c:224-226.
- `ruandisplay.inf`: Class Display, FeatureScore F9, models `ACPI\RUAN0005` and `Root\RuanDisplay`, service `RuanDisplay`
  (demand start), DriverVer 1.0.0.2.
- `ruan-brightness.ps1 [-Remove]`: sets or removes `BrightnessControl`=1 on `DISPLAY\RUA7435`'s driver key (root route).
- Build: `drivers/ruandisplay/build.sh`. Same toolchain as research/driver-build.md, with these differences:
  - `.cxx` is compiled with `/TP /GR- /EHs-c-`;
  - adds the SDK `um/` include dir;
  - uses its own case-fix dir `buildenv/casefix-disp`;
  - entry is `GsDriverEntry` (from bufferoverflowfastfailk.lib, the WDK default for non-KMDF drivers: it sets the /GS cookie and
    then calls `DriverEntry`);
  - links `displib.lib libcntpr.lib` (libcntpr gives ARM64 `__security_push/pop_cookie` that displib needs) and no WDF libs;
  - `/tsaware:no` and `INIT,erd` are kept.
  - Three clang warnings are off for upstream sample code: MS goto extension, `#pragma prefast`, set-but-unused.
- Result 2026-12-03:
  - `out/ruandisplay.sys` 29688 B, sha256 `fad0780b…03c9c2` (1.0.0.2).
  - DllCharacteristics 0x160, subsystem native.
  - Imports only ntoskrnl.exe: displib reaches dxgkrnl through `ZwLoadDriver` + IOCTL.
  - `.cat` 2 members; osslsigncode verify Succeeded (cat + sys).

## 4. Install / rollback (root route; needs the tablet, the user runs it)
Preconditions. Check every one first:
1. ruanbacklight is installed and its IOCTL test passed (buttons-backlight.md §4 steps 7-8: GET shows `SY7758 ok`; SET 50/10/100
   moves the panel).
   - **Boot-write note:** with ruandisplay, Windows itself writes brightness: the saved level at every boot, and the dimming on the
     idle timeout. That ends buttons-backlight.md's "nothing writes brightness at boot" rule.
   - A boot SET that comes before BKL0 is ready is dropped (`shortcut:` in ruan.cxx). The panel then keeps the bootloader level
     until the next slider move.
2. Rotation is portrait (DMDO_DEFAULT). Reset it in Settings or with Ruan Fixes before the swap (rotation.md).
3. The UEFI image runs in the native mode: **no `display=` / `scale=` in ruan.cfg**. The root fallback hard-codes the native
   1600x2560 buffer, so a letterbox GOP mode would draw at the wrong offset (I).
4. testsigning on, and `ruantest.cer` in Root + TrustedPublisher. Both are already true for the other ruan drivers.
5. SSH works (the rollback path). Note the BasicDisplay instance: `pnputil /enum-devices /class Display`. Expected
   `ROOT\BASICDISPLAY\0000` (topaz; not yet checked on ruan). Use the real ID below.

Install (admin, SSH; `devcon.exe` = `buildenv/x/wdk.arm64/c/tools/10.0.26100.0/ARM64/devcon.exe`, copied next to the package):
```bat
cd /d C:\ProgramData\ruan\drivers\ruandisplay            & rem copy of drivers/ruandisplay/out + devcon.exe
devcon install ruandisplay.inf Root\RuanDisplay          & rem creates + starts the root adapter next to BasicDisplay (artifacts until reboot are expected)
devcon status Root\RuanDisplay                           & rem must say "Driver is running"; if not: STOP, BasicDisplay stays (no harm)
pnputil /enum-devices /class Monitor                     & rem DISPLAY\RUA7435\... must exist
powershell -ExecutionPolicy Bypass -File ruan-brightness.ps1
reg add "HKLM\SYSTEM\CurrentControlSet\Enum\ROOT\BASICDISPLAY\0000" /v ConfigFlags /t REG_DWORD /d 1 /f
shutdown /r /t 5                                         & rem normal reboot; no hot disable of BasicDisplay
```
Expected after the reboot:
- the desktop is on "ruan Display (Redmi Pad Pro 5G)" and Device Manager shows only that adapter;
- `Get-CimInstance -Namespace root/wmi WmiMonitorBrightness` gives 101 levels;
- the slider is in Quick Settings and in Settings > Display;
- moving it changes `RuanBacklightStatus` (level, `se4=`) and the panel;
- keyboard brightness keys (HID consumer 0x6F/0x70 on a USB/BT keyboard) go through the same path (I);
- Settings > Display orientation offers all four.

Then repeat the rotation.md touch-corner check.

If it fails, collect this before rolling back (over SSH):
- `pnputil /enum-devices /class Display /problem`;
- `reg query "HKLM\SYSTEM\CurrentControlSet\Enum\ROOT\DISPLAY" /s /v RuanDisplayStatus` (the root instance is `ROOT\DISPLAY\000n`);
- `RuanBacklightStatus` (did the SETs arrive?);
- System log event 4113 (adapter stopped, "Display driver stopped responding");
- Kernel-PnP 411/219;
- DxgKrnl ETW, topaz's recipe:
  ```bat
  logman create trace dxt -ets -o C:\dxt.etl -p "{802EC45A-1E99-4B83-9920-87C98277BA9D}" 0xFFFFFFFFFFFFFFFF 5
  ```
  then restart or reboot, `logman stop dxt -ets`, and `tracerpt C:\dxt.etl -of CSV`. Event 494 carries the text messages; the
  "StartDevice completed 0xC00000BB" after QueryChildRelations is the INTERNAL rejection.
  - For a boot-time failure, use an autologger instead (`HKLM\SYSTEM\CurrentControlSet\Control\WMI\Autologger\<name>`, as topaz did).

Rollback:
- **Screen stuck on the boot logo / black, SSH up** (topaz's verified recovery, no reboot needed):
  ```bat
  reg add "HKLM\SYSTEM\CurrentControlSet\Enum\ROOT\BASICDISPLAY\0000" /v ConfigFlags /t REG_DWORD /d 0 /f
  devcon enable "@ROOT\BASICDISPLAY\0000"
  ```
  then `reg add HKLM\SYSTEM\CurrentControlSet\Services\RuanDisplay /v Start /t REG_DWORD /d 4 /f` and a reboot. Only after that reboot
  run `devcon remove Root\RuanDisplay` and `pnputil /enum-drivers` → `pnputil /delete-driver oemNN.inf /uninstall /force`: removing
  an adapter DWM still holds can hang PnP (topaz).
  `powershell ... ruan-brightness.ps1 -Remove` is optional: the value is harmless.
- **No SSH (crash loop or no network):** boot the existing WinPE RAM image (the pe-* offline flow that pe-NODEF used) and edit the
  offline hive:
  ```bat
  reg load HKLM\OFF C:\Windows\System32\config\SYSTEM
  reg add HKLM\OFF\ControlSet001\Enum\ROOT\BASICDISPLAY\0000 /v ConfigFlags /t REG_DWORD /d 0 /f
  reg add HKLM\OFF\ControlSet001\Services\RuanDisplay /v Start /t REG_DWORD /d 4 /f
  reg unload HKLM\OFF
  ```
  Safe mode is not a way in: there is no keyboard at the boot menu.
- Sleep: the KMDOD sample bugchecks if the system sleeps ("does not support the sleep power state", sample README, V).
  - ruan has no sleep today (no PEP; PBUTTONACTION 0). Keep it that way while ruandisplay is installed.
  - Monitor-off on idle only dims and blanks; the backlight stays lit (I). Follow-up: SET a low level on child D3.

## 5. Next: the ACPI route (cleaner, not staged)
Add to the DSDT, next to BKL0:
```asl
        Device (DSP0)   // ruandisplay as POST adapter: real GOP info, internal panel
        {
            Name (_HID, "RUAN0005")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
```
- The same `ruandisplay.sys` binds to `ACPI\RUAN0005`, gets the real GOP info, and reports an INTERNAL child (C/I, section 2):
  - "Integrated Monitor";
  - slider without `BrightnessControl`;
  - letterbox `display=` modes drawn right;
  - likely the touch-to-display mapping and a later Windows auto-rotate.
- Whether BasicDisplay yields by itself is not verified (I). BasicDisplay has `FallbackStart`/`FallbackStop` DDIs (V, PDB), which
  points that way. topaz had BasicDisplay disabled already when they tested their ACPI adapter.
- Rollback = boot an image without DSP0: the device is gone and BasicDisplay draws again (if it was not disabled).
- Not done here: it needs a DSDT change and a UEFI rebuild (DSDT_TOUCH/DSDT_WIFI are shared with other running work). Do it after
  the root route has proven the driver.

## 6. Other WoA references
- topaz-woa: `drivers/TopazDisplay` (KMDOD fork, `topaz_bl.cxx`, `topaz_edid.cxx`), `tools/deploy/install-display.cmd`,
  `uninstall-display.cmd` and `topaz-brightness.ps1`, `docs/NOTES_brightness.md`, `docs/P8_gpu.md` (C2: ACPI POST adapter with
  INTERNAL child + brightness).
  - https://github.com/MakrSas/topaz-woa
- WOA-Project Surface Duo KMDOD (MS-PL). Its bdd_ddi.cxx has no QueryInterface or brightness (V, grep):
  - https://github.com/WOA-Project/windows_surface_dual_screen_kmdod_src
- RK3576 Mali WDDM, `drivers/maliwddm/backlight.c` (GPL-2.0, a full WDDM driver, not display-only; not read):
  - https://github.com/gahingwoo/wddm-mali-g52
- Microsoft docs (C, not re-fetched here):
  - https://learn.microsoft.com/windows-hardware/drivers/display/supporting-brightness-controls-on-integrated-display-panels
  - https://learn.microsoft.com/windows-hardware/drivers/display/supporting-brightness-controls-for-external-display-connectors

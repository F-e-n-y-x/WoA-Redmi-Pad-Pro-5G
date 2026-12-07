# Rotation on Windows (ruan): manual now, auto-rotate later (2026-12-03)

Research only. No tablet use. Tags: **V** = read in code/binary/primary source, **C** = third-party claim, **I** = inference.

## 1. Can Microsoft Basic Display rotate 90°/270°? Yes in code; not yet seen on the device
Static RE of the **BasicDisplay.sys that Pro is installed with** (10.0.26100.1 ARM64, `install-pro.wim` index 1, PDB GUID
951969DB-A15B-2AB4-06A1-D674F5C2ED54, public symbols from the MS symbol server):
- **V** `BASIC_DISPLAY_DRIVER::EnumVidPnCofuncModality`, when the path's Rotation is UNPINNED (0xFE), builds RotationSupport at
  0x1C000FD34-FD74. Identity (bit 0) and Offset0 (bit 4) are always set. **Rotate90/180/270 (bits 1-3) are all set** unless bit 0x200 of
  `[this+0x3B4]` is set.
- **V** That bit is set only in `GoToGrayscale` (0x1C000C2F4, the fallback mode) and is cleared at 0x1C000D004. StartDevice's
  `orr #0x200` at 0x1C000D5DC sets a different variable (global +0x280). On a normal GOP framebuffer all four rotations are offered.
- **V** `QueryVidPnHWCapability` writes VidPnHWCaps = 0x9 = DriverRotation | DriverColorConvert (0x1C000CCA8). The driver rotates in
  software at Present. `RotateAndClipRect` and the rotated `BltBits` path are in the binary.
- **V** `IsVidPnPathFieldsValid` (0x1C0010378) checks source/target id, gamma, scaling and colour basis, but **not rotation**. The KMDOD
  sample is stricter: it checks rotation and advertises only Identity + Rotate90
  (github.com/microsoft/Windows-driver-samples/blob/main/video/KMDOD/bdd_dmm.cxx:370-374, :777-782).
  BasicDisplay is the fuller in-box version of that sample.
- **C** Blogs say "Basic Display Adapter can't rotate" (supportyourtech.com/articles/how-to-rotate-screen-in-windows-10-step-by-step-tutorial/,
  technicskeyboard.com/cant-rotate-screen-windows/). They are third-party, untested on 26100, and contradict the RE above. One device test settles it.
- **WoA precedent: no port found that rotated on BasicDisplay itself** (uke/nabu/Silicium tables: no such row; I, not exhaustive).
  **V** topaz-woa (SM6225) rotated manually on its KMDOD fork `TopazDisplay` and dropped it on its GPU driver
  (github.com/MakrSas/topaz-woa README.md:24; docs/P8_gpu.md:1054-1066; docs/ROADMAP.md:77-80).
- **V** topaz P8_gpu.md:1066-1070: with Rotate90, the primary stays at panel size (portrait). DWM pre-rotates, and the
  Present blt carries `Flags.Rotate`. So on BasicDisplay the CPU rotates every Present into the write-combined framebuffer. **I:** column
  writes to WC memory may be slow. Measure the frame rate; topaz used 64x64 tiles for its copy. Not a blocker.
- Reproduce (the scratch files were in /tmp/rotres and won't survive):
  `wimlib-imagex extract /DATA/tank/ruan-win/w3/install-pro.wim 1 '/Windows/System32/DriverStore/FileRepository/basicdisplay.inf_arm64_*' --dest-dir=X`
  PDB: `https://msdl.microsoft.com/download/symbols/BasicDisplay.pdb/951969DBA15B2AB406A1D674F5C2ED541/BasicDisplay.pdb` → `llvm-pdbutil dump -publics`,
  then `llvm-objdump -d` (PAGE section = RVA 0xB000, ImageBase 0x1C0000000).

### Device test (one boot, nothing flashed)
- **It must run on the console session.** Over RDP the call changes the RDP session's display, and the console is locked. Over SSH it
  runs in a non-interactive session. Either gives a false negative.
- So: the user taps Settings > Display > Display orientation or the Ruan Fixes button, or remotely `schtasks /create /tn rot /tr "<cmd>"
  /sc once /st 00:00 /it /ru ruan` + `schtasks /run /tn rot`. Record the return code (0 OK, -2 BADMODE, -1 FAILED) and the panel.
- **Touch is a required check (I).** Windows rotates touch input only if it ties the HID digitizer to this display. On BasicDisplay,
  with no internal-panel identity, touch may stay in portrait coordinates.
  - Tap all 4 corners in each orientation. Fallback: Tablet PC Settings > Setup (MultiDigiMon) maps digitizer to screen; if that
    does not hold, the touch driver reads the orientation itself (today raw portrait coords, research/touch-driver-bb.md:20).
- The same "is this the internal display" question decides whether Windows' own sensor-driven auto-rotate would ever act.
  That argues for app-driven auto-rotate (section 3).

## 2. Where the accelerometer is: behind the ADSP (SSC/SEE), not on an AP bus
- **V** ruan's live DT has no accel/IMU node on any AP QUP bus. It does have `qcom,fastrpc-adsp-sensors-pdr`
  (macOS/staged/accel/README.md:9-21).
- **V** Stock vendor configs (`work/analysis-vendor/stock/vendor_a/etc/sensors/config/`):
  - IMU: **Bosch BMI3x0** (`kailua_bmi3x0_1.json`) or **TDK ICM-4x6xx** (second source). Both sit on **SSC I3C bus instance 1 at
    0x68**, IRQ TLMM 64. The two parts' axis maps differ by 90°, and the SSC applies the orient matrix itself (macOS/staged/accel/README.md:34-41).
  - Fitted part unconfirmed (macOS/handover-2026-11-26/staged/adsp-sensors/README.md:17). The ALS (STK3BCx) and the magnetometer (QMC630x) are on SSC I2C instance 6, also behind the ADSP.
- **V** The SSC QUP is in the LPASS island; the ADSP owns its clocks, rails and SE firmware (macOS/staged/accel/README.md:46-52).
- **Direct access is rejected:**
  - Bit-banging I2C 0x68 needs the island pins, which are not identified.
  - The bus may be XPU-locked to the ADSP (topaz ROADMAP.md:86, same risk).
  - It also skips the SSC orient matrix. So **no SpbCx/HID sensor driver route** like the ADXL345Acc sample.
- **What Windows needs (order from macOS/staged/accel/README.md:55-118 and topaz docs/P9_audio.md):**
  1. **ADSP host side.** Under Windows the ADSP is **already running**: UEFI starts it for ChargerPD (research/battery.md:13,
     research/usb-otg-pmic.md:17). A Windows client must either reuse the GLINK "lpass" state UEFI leaves in SMEM, or
     PAS-restart the ADSP.
     - A restart interrupts charging. topaz also found the next ADSP boot then needs a full power-off (topaz P9_audio.md:45,78).
  2. **GLINK lpass + QRTR (IPCRTR).** **V** topaz has this in a Windows KMDF (`TopazAudio` Pas.c/Glink.c/Qrtr.c, P9_audio.md:11-12,43-49);
     ruan reference: macOS QcomGlink.c/QcomQrtr.c. Shared with the Wi-Fi fallback (research/wifi-port.md:80, 3-4 weeks).
  3. **Service locator/PDR for `msm/adsp/sensor_pd`.**
  4. **FastRPC remote file server (biggest unknown):** the sensors PD pulls `sns_reg_config` + JSON + registry from the AP.
     Reference hexagonrpcd (~3-4k lines); SMMU context bank under Gunyah unverified (macOS/staged/accel/README.md:73-92).
  5. **SSC QMI client**, service 400: SUID lookup "accel" → enable at 10 Hz → reports in m/s². About 150 lines of protobuf
     (macOS/staged/accel/README.md:93-115).
- **Overlap:**
  - Steps 1-2 are the same host stack as battery route B (Qualcomm pmic_glink) and the Wi-Fi GLINK/QRTR.
  - Qualcomm's lisa stack (qcsubsys etc.) wants to load and own the ADSP itself, which clashes with the UEFI-started one (research/battery.md:9).
- **Verdict:**
  - Auto-rotate is **not a separate track**. It rides on the shared ADSP host stack after battery/Wi-Fi. Weeks of work, not days. I
  - topaz's "~1 day via ADSP" (ROADMAP.md:46) assumed ADSP+QRTR were already done, and topaz has not shipped it either.
- **First step (read-only, no risk):** in the next RuanTest/UEFI image, or later from a Windows driver, dump SMEM GLINK items
  478/479/480 (lpass partition) and SMP2P 443/429. That shows whether UEFI leaves an open lpass edge, which channels the ADSP
  opened (IPCRTR? fastrpcglink?), and whether a no-restart takeover is possible.

## 3. Plan
**Now: manual rotation in Ruan Fixes** (Settings tab: four buttons labelled by the result, e.g. "Portrait", "Landscape (USB left)",
"Portrait flipped", "Landscape (USB right)").
- The panel is natively 1600x2560, so DMDO_DEFAULT = portrait. DMDO_n = n·90° **counter-clockwise** from the default
  (learn.microsoft.com/windows/win32/api/wingdi/ns-wingdi-devmodew).
- One device test settles which of DMDO_90/DMDO_270 gives which landscape. Then fix the labels.
```csharp
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] struct DEVMODE {   // Marshal.SizeOf must be 220
  [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmDeviceName;
  public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra; public int dmFields;
  public int dmPositionX, dmPositionY, dmDisplayOrientation, dmDisplayFixedOutput;
  public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
  [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string dmFormName;
  public short dmLogPixels; public int dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency,
    dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight; }
[DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplaySettingsW(string dev, int mode, ref DEVMODE dm);
[DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int ChangeDisplaySettingsExW(string dev, ref DEVMODE dm, IntPtr hwnd, uint flags, IntPtr lp);
static int Rotate(int dmdo) {                                   // 0..3 = DMDO_DEFAULT/90/180/270
  var dm = new DEVMODE { dmSize = (short)Marshal.SizeOf<DEVMODE>() };
  if (!EnumDisplaySettingsW(null, -1 /*ENUM_CURRENT_SETTINGS*/, ref dm)) return -99;
  if (((dm.dmDisplayOrientation ^ dmdo) & 1) != 0) (dm.dmPelsWidth, dm.dmPelsHeight) = (dm.dmPelsHeight, dm.dmPelsWidth);
  dm.dmDisplayOrientation = dmdo;
  dm.dmFields = 0x80 | 0x80000 | 0x100000;                      // DM_DISPLAYORIENTATION | DM_PELSWIDTH | DM_PELSHEIGHT
  return ChangeDisplaySettingsExW(null, ref dm, IntPtr.Zero, 0x1 /*CDS_UPDATEREGISTRY*/, IntPtr.Zero); // 0 = OK
}
```
- An equivalent API is `QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS)`: set `paths[0].targetInfo.rotation` (1 = IDENTITY,
  2 = ROTATE90, 3 = ROTATE180, 4 = ROTATE270), then `SetDisplayConfig(..., SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_SAVE_TO_DATABASE | SDC_ALLOW_CHANGES)`.
  Use it only if CDS fails.
- **Warning:** Windows saves the rotation and re-applies it at boot. That BSODed topaz's new driver (P8_gpu.md:1058-1062).
  Reset to DMDO_DEFAULT before replacing BasicDisplay with a KMDOD (gpu.md Stage 2) or with any new display driver.
- If BasicDisplay refuses, the fallback is gpu.md's KMDOD fork with Rotate90/180/270 added (topaz: ~1 h, ROADMAP.md:79-80).

**Later: auto-rotate** once the ADSP stack (section 2) delivers accel samples.
- Route A (recommended, small): the driver exposes x/y/z through an IOCTL or registry value. Ruan Fixes polls it and calls the same
  `Rotate()`. It reuses the macOS hysteresis: ignore the device when it lies flat, switch only 60° past the centre, and only after the
  reading holds for 400 ms (macOS/handover-2026-11-26/staged/adsp-sensors/README.md:24).
  - Add a "Rotation lock" toggle in Ruan Fixes, since Windows shows none without a sensor driver.
- Route B (Windows-native): a UMDF v2 SensorsCx accelerometer, or a SimpleDeviceOrientation sensor fed by the ADSP client
  (samples: Windows-driver-samples/sensors/ADXL345Acc, sensors/SimpleDeviceOrientationSensor).
  - Windows then auto-rotates and shows Rotation lock, but **only if** it treats the panel as the integrated display (I, see the touch test).
  - Do it only after Route A works.

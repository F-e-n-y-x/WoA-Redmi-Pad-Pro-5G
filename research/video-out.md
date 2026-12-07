# Redmi Pad Pro 5G (ruan, SM7435 "parrot"): external monitor under Windows 11 ARM64

Research date: 2026-12-05. Read-only: no tablet, ADB, fastboot or USB use.

## Verdict

**USB-C DisplayPort alt mode cannot work on ruan, under any OS.** The reason is the board wiring, not the drivers.
DP alt mode carries video on the four USB-C SuperSpeed pairs. On ruan those pairs are not routed to the SoC's
USB3/DP combo PHY. No GitHub project gives this tablet wired DP out, and none could.

The realistic way to get an external monitor in Windows is a **DisplayLink USB graphics adapter**. Synaptics ships
native ARM64 Windows drivers for it. It works over USB 2.0 at reduced quality, and Windows renders through
BasicRender/WARP, so no GPU driver is needed. On ruan it must sit behind the powered dock or a powered hub, because
the tablet does not supply VBUS on its own today.

## 1. Hardware evidence

### 1a. Our own test, which settles it
Source: `/DATA/tower/Projects/Redmi Pad Pro 5G/macOS/.planning/research/USB3.md`, dtbo test of 2026-11-30, user-approved
and reverted.
- dtbo_a was patched to enable `ssphy@88e8000` (QMP USB3/DP combo), set the dwc3 to `maximum-speed = "super-speed"` and
  give it the QMP PHY as `usb-phy`. `msm-usb-ssphy-qmp` bound and the UDC reported super-speed.
- The link stayed at 480M. DWC3 `GDBGLTSSM = 0x41090658` showed LTSSM **SS.Disabled**: receiver detection failed 8 times,
  so there is no far-end termination on the SS lanes.
- The same result held with the plug flipped and lanes A and B forced, so both orientations and both lanes were covered.
- **Conclusion: the SS lanes are not wired to the connector.** DP alt mode (pin assignments C, D and E) uses exactly
  these lanes, so it is impossible on this board.

### 1b. Device tree (`macOS/docs/hardware/private/ruan-live.dts`)
| Node | State | Meaning |
|---|---|---|
| `ssphy@88e8000` `qcom,usb-ssphy-qmp-dp-combo` | `status = "disabled"` (L806-810) | Combo PHY off |
| dwc3 `maximum-speed` | `"high-speed"` (L776) | USB 2.0 only |
| `qcom,dp_display@ae90000` `qcom,dp-display` | no status, so "okay" (L21043-21075) | Needs `usb-phy = <ssphy>` (disabled) and the combo lanes |
| `qcom,dp-aux-switch` → `fsa4480@42` | parent `i2c@988000` is `status = "disabled"` (L15409-15428) | No AUX/SBU switch is active, and none may be fitted |
| `qcom,altmode` (`qcom,altmode-glink`) | okay (L9282) | Generic pmic_glink child that Qualcomm platforms always carry |
| `qcom,sde-intf-type = "dp", "dsi", "dp"` (L17697) | | DPU INTF list of the SoC, not of the board |
| Redriver (nb7vpq904m, ps5170, wcd939x-usbss) | none | |
| Panel | `qcom,dsi-display-primary` (L26645) | DSI only |

The `dp_display` node and the "dp" INTF entries are **inherited from Qualcomm's parrot platform DT**. They show the
SoC has a DP controller, not that the board routes it. USB3.md also notes that every Parrot variant in Qualcomm's own
base DTBs in vendor_boot (Parrot, Parrot 4Gb, Parrot SG, ParrotP, ParrotP SG) disables SS. Montague and Ravelin in the
same image keep it enabled. So USB 2.0 only is Qualcomm's platform choice for SM7435/SM6450, and Xiaomi followed it.

### 1c. Does SM7435 have a DP controller?
Yes. The SoC has an MDSS DP controller at 0xAE90000 and a 5 nm QMP USB3+DP combo PHY at 0x88E8000. LineageOS
`parrot-usb.dtsi` defaults to super-speed with the QMP PHY (cited in USB3.md). Neither is usable on ruan, because
the lanes are not routed.

### 1d. Public sources
- Xiaomi spec page, Redmi Pad Pro 5G: data transfer "USB 2.0", Type-C. https://www.mi.com/global/product/redmi-pad-pro-5g/specs
  (verified earlier via curl, per USB3.md)
- iFixit device page: "USB-C 2.0"; the tablet "does not allow connection to a display or projector directly";
  "Miracast or a dongle like ChromeCast" needed. https://www.ifixit.com/Device/Redmi_Pad_Pro
- Xiaomi's own FAQs point to wireless casting only:
  https://www.mi.com/uk/support/faq/details/KA-517534/ and https://www.mi.com/my/support/faq/details/KA-517526
- GSMArena: POCO Pad 5G is listed as "USB Type-C 2.0". https://m.gsmarena.com/xiaomi_poco_pad_5g-13279.php
- Turbo VS review: POCO Pad, USB 2.0, no wired video out. https://www.turbovs.com/review/xiaomi-poco-pad-5g-39352
- GSMArena user comments disagree; one says a "USB-C to HDMI cable worked". https://www.gsmarena.com/reviewcomm-2718.php
  This cannot be verified and contradicts everything above. If it really worked, the most likely explanation is an
  adapter with a USB display chip (DisplayLink or MacroSilicon) plus an Android app, not alt mode.

## 2. GitHub and community projects

No repository makes wired video out work on ruan or dizi. A GitHub repo search for "redmi pad pro", "sm7435",
"redmi pad pro hdmi" and "redmi pad pro display" returned only ROM, kernel and device trees, and the
NebulaOS/caramel/Evolution-X ports. Below are the candidates for the project the user remembers. Each one relies on
a DP-wired USB-C port that ruan does not have.

| Project | What it really is | Applies to ruan? |
|---|---|---|
| [agcarbajo/Port-Windows-11-Galaxy-Z-Fold3](https://github.com/agcarbajo/Port-Windows-11-Galaxy-Z-Fold3) | Windows 11 on the Galaxy Z Fold3 (SM8350). Own Adreno 660 WDDM driver; README lists **native USB-C DP alt mode** (extend, duplicate, hot-plug) as working. No repo license. | No. The Fold3 has USB 3 + DP-wired lanes, and the DP path runs through their own WDDM driver. **Most likely the "Snapdragon WoA video-out project" the user saw.** Already in `windows/research/forks-survey.md` #5. |
| [saksham-991/xiaomi-pad-7-tv-mode](https://github.com/saksham-991/xiaomi-pad-7-tv-mode) | Android (HyperOS) root script for the **Xiaomi Pad 7 (uke)**. When a monitor is on USB-C DP to HDMI, it forces mirroring at 4K and turns the internal panel off. Watches `card0-DP-1`. | No. The Pad 7 (SD 7+ Gen 3) has DP alt mode; ruan does not. **Likely candidate if the user saw a "Xiaomi pad" project.** |
| Tablet-as-second-monitor apps: [Tidesx3/DisplayMaster](https://github.com/Tidesx3/DisplayMaster), [nezucloud/PadDisplay](https://github.com/nezucloud/PadDisplay), [LibreStatic/ezdisplay](https://github.com/LibreStatic/ezdisplay), [idhamdotdev/FOLD](https://github.com/idhamdotdev/FOLD), [kizfive/PadDrawBoard](https://github.com/kizfive/PadDrawBoard) (Pad 7) | They work in the **opposite direction**: an Android tablet becomes a monitor for a Windows PC. | Not output from ruan. Possible mix-up. |
| [worproject Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers) | RK3588 WoA. Its README lists USB/DP alt mode as not working; DP out only through the UEFI GOP, 1080p, one orientation. | Shows how hard DP alt mode is on WoA even with wired lanes. |

**Ask the user for the link.** The candidates above are best guesses.

## 3. Software routes for Windows on ruan

### 3a. DisplayLink USB graphics: the only realistic wired route
- **ARM64 drivers exist.** The Synaptics DisplayLink Windows 12.2 M2 release notes (package 12.2.2440.0, 2026-06-29)
  list "Windows 10 (x64 & ARM64 edition)" and "Windows 11 (x64 & ARM64 edition)". They state "DisplayLink for Windows on
  Arm64 is available on all packages except MSI", and the release fixes image distortion on select ARM64 systems.
  https://www.synaptics.com/sites/default/files/release_notes/2026-07/DisplayLink%20USB%20Graphics%20Software%20for%20Windows12.2%20M2-Release%20Notes.txt
  - Plugable KB: native ARM64 drivers; use the EXE or Windows Update, not the MSI.
    https://kb.plugable.com/are-displaylink-drivers-available-for-windows-11-on-arm
- **Supported chips:** DL-1x5 (DL-115/125/165/195), DL-3xxx (3100/3500/3700/3900/3950), DL-4100, DL-5xxx, DL-6xxx
  (6910/6350/6700/6950) and DL-7xxx.
  - The notes list "USB 2.0 protocol" compliance for DL-3000 and newer.
  - DL-1x5 chips are native USB 2.0.
  - Plugable says its USB 3 DisplayLink adapters are "backwards compatible with USB 2.0, performance will be reduced"
    (e.g. https://plugable.com/en-ca/products/uga-4kdp).
- **No GPU driver needed.** Microsoft's BasicDisplay/BasicRender page says BasicRender (WARP) "can also be used on
  systems that don't have a render-capable driver installed (for example, display-only devices such as Matrox or
  DisplayLink that don't have a GPU)".
  https://learn.microsoft.com/en-us/windows-hardware/drivers/display/microsoft-basic-display-driver
  So BasicDisplay on the GOP framebuffer, plus WARP, plus the DisplayLink IDD should be a supported Windows setup.
- **Constraints specific to ruan:**
  1. **VBUS.** Per windows/STATE.md, host mode works today only behind the **powered Dell dock**: the dock supplies VBUS
     and UCSI/ADSP does the DR_Swap. The current images J, K and L compile out the OTG boost. A bus-powered
     DisplayLink dongle plugged straight into the tablet will stay dark. Plug it into a **USB-A port on the powered
     dock**, or into a powered hub with PD pass-through.
  2. **Bandwidth.** One USB 2.0 link (~35-40 MB/s real) is shared with everything else on the dock, such as the
     RTL8153 Ethernet. Expect 1080p desktop and office use to be fine. Video and fast motion will stutter or blur
     (DisplayLink compresses adaptively).
  3. **CPU load.** WARP renders the whole desktop in software and the DisplayLink driver compresses it on the CPU,
     both on top of the 1600x2560 panel. Expect noticeable CPU use on the 7s Gen 2.
  4. **Buy DisplayLink-branded parts.** Cheap "USB to HDMI" dongles often use MacroSilicon (MS9132/MS2130),
     Silicon Motion (SM768) or Fresco chips. I found no ARM64 Windows drivers for those. Good choices: a DL-6950 or
     DL-3900 class adapter (e.g. Plugable UGA-4KDP/UGA-4KHDMI, the UD-3900 family), or a USB-2-native DL-1x5
     adapter (DL-165/195).
- **Status: "should work, needs one purchase test".** No public report covers ruan or any phone-class WoA port with
  DisplayLink. The driver, the OS model and USB 2.0 all check out on paper.

### 3b. Miracast (Settings → Display → Connect to a wireless display)
- From Windows 10 (WDDM 2.0) the OS has its own Miracast stack that "can work on any GPU".
  https://learn.microsoft.com/en-us/windows-hardware/drivers/display/wireless-displays--miracast-
  Windows still requires both the graphics driver and the Wi-Fi driver to report support (`netsh wlan show drivers`
  → "Wireless Display Supported: Yes (Graphics Driver: Yes, Wi-Fi Driver: Yes)"). On generic or basic drivers, user
  reports show "Not supported by graphics driver".
  https://windowsreport.com/miracast-not-supported-graphics-drivers/ and
  https://learn.microsoft.com/en-us/windows-hardware/design/device-experiences/wireless-projection-validation-misc
- I found **no source** showing BasicDisplay reporting Miracast support, so this is unverified, likely "No". Wi-Fi
  Direct support in the lisa/SC7280 qcwlan stack on ruan is also unverified.
- **One-minute test on the tablet** (read-only, for the windows/ session to run): `netsh wlan show drivers` and
  `dxdiag /t x.txt` (Miracast line). If the graphics driver shows No, Miracast is blocked until a WDDM driver exists
  (the GPU track).

### 3c. Indirect Display Driver (IddCx) virtual monitor plus streaming (niche)
- [VirtualDrivers/Virtual-Display-Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver) ships a signed
  ARM64 package, `VirtualDisplayDriver-ARM64.Driver.Only.zip`, latest release 26.12.2. Its docs say ARM64 needs
  IddCx 1.10 / build 26100+ and may need test signing on 24H2+.
  - Others: [MolotovCherry/virtual-display-rs](https://github.com/MolotovCherry/virtual-display-rs) and
    [roshkins/IddSampleDriver](https://github.com/roshkins/IddSampleDriver), x64-focused.
- This only adds a *virtual* monitor. To see it, you have to stream it to another device (a PC or TV running
  Moonlight/RDP/VNC) over Wi-Fi. That needs a streaming host that runs on Windows ARM64; Sunshine's ARM64 support is
  unverified. It works as a fallback for "show my screen elsewhere", not as a real monitor output.
- spacedesk server: only x64 builds found, ARM64 **unverified**. https://sourceforge.net/app/spacedesk-windows-driver/
- This is also the base for a custom solution: an own IddCx driver that pushes frames to a USB display chip or over
  Wi-Fi. DisplayLink already does exactly that, so there is no reason to build one.

### 3d. What will NOT show a picture (so the user doesn't try)
- **Any USB-C to HDMI/DP cable or "alt mode" adapter.** The lanes are not routed.
- **The Dell dock's own DP/HDMI outputs** (WD19 family, K20A001). These docks get video through DP alt mode, so the
  dock gives ruan USB 2.0 data and charging only. Its built-in Ethernet also never enumerated, which fits the
  SuperSpeed-only path.
- **An LG USB-C monitor** (STATE.md line 236). USB-C video input is DP alt mode.
- **A WDDM GPU driver alone** (the GPU track). It would bring Miracast and performance, but not wired output.
- **UEFI GOP mirroring.** GOP drives only the DSI panel.

## 4. Ranked recommendation

| # | Option | Works? | Effort / risk |
|---|---|---|---|
| 1 | **DisplayLink adapter** (DL-6950/3900 class or DL-1x5) in a USB-A port of the **powered dock or a powered hub**; install DisplayLink 12.x ARM64 (EXE or Windows Update) | Very likely (all pieces documented, untested on ruan) | Low: buy about €30-80, install the driver. Risk: CPU load, USB 2.0 quality, possible ARM64 glitches |
| 2 | **Miracast** to a TV or dongle | Unknown, probably blocked by BasicDisplay | Test with netsh/dxdiag first. If blocked, it waits for the WDDM GPU driver (months) |
| 3 | **IddCx virtual monitor (VirtualDrivers ARM64) + streaming** to another device | Possible, but not a real monitor output | Medium: test signing on 24H2+, an ARM64 streaming host still has to be found |
| 4 | Custom IddCx driver to a USB/Wi-Fi display | Possible in theory | High, and pointless because DisplayLink exists |
| ✗ | **DP alt mode** (cable, alt mode adapter, Dell dock video, USB-C monitor), on Windows, Linux or Android | **Impossible**: SS lanes not routed (tested 2026-11-30) | — |

Android side, briefly: the same DisplayLink adapter should work under Android with the "DisplayLink Presenter" app over
an OTG plus powered hub. That is unverified on ruan, but it is the same hardware class.

## 5. USB 2.0 video out (follow-up: "someone did it on USB 2")

### What such projects actually do
On a phone or tablet with a USB 2.0-only port, video out always works the same way. A **USB display chip** in the
adapter (DisplayLink, or the cheaper MacroSilicon) receives compressed frames as ordinary USB bulk data and drives
HDMI/VGA itself. The host only needs a driver for that chip; no DP lanes are involved. Every GitHub project found
for "USB 2 video out" on phones, handhelds or tablets uses a **DisplayLink** adapter. On Android the video comes from
the official DisplayLink Presenter app or bindings of it.

| Project | Device | What it does | Fits "USB 2 video out"? |
|---|---|---|---|
| [jqssun/android-display-mirror](https://github.com/jqssun/android-display-mirror) ("Mirror", GPL-3.0, 254 stars, updated 2026-10) | Any Android 8+ | Virtual displays streamed to **DisplayLink USB adapters ("USB 2 or higher for DisplayLink sinks")**, AirPlay and Moonlight. No root; Shizuku optional for input. Uses Android USB host mode with a user-imported DisplayLink vendor driver. | **Best match** and the best-known one |
| [meikendesu/AutoDeck](https://github.com/meikendesu/AutoDeck) | **Redmi Note 7** (USB 2.0, no DP), Android 16 + KernelSU | Automation around DisplayLink Presenter: OTG to DisplayLink dock to HDMI, launches apps, switches launcher | Match (Xiaomi device, USB 2) |
| [gevky/classic-dockmode](https://github.com/gevky/classic-dockmode) | Retroid Pocket Classic (Snapdragon handheld without wired video) | Dock-mode companion for DisplayLink Presenter (tested on a Dell D6000), 1080p/720p profiles, no root (ADB grant) | Match (Snapdragon, no DP) |
| [rhgndf/ms912x](https://github.com/rhgndf/ms912x) (109 stars), [bambinounos/ms91xx-linux-drm](https://github.com/bambinounos/ms91xx-linux-drm) | Linux | Open DRM drivers for **MacroSilicon** dongles: 534d:6021 / 534d:0821 are USB 2; 345f:9132 / 9133 are USB 3 | Linux only, so it would only matter for the linux/ track |

All of these are **Android or Linux**. I found no Windows-on-ARM phone or tablet project for USB 2 video out. On Windows
none is needed: the vendor's driver does the job (below). Most likely the user saw **jqssun/android-display-mirror**,
or one of the DisplayLink-Presenter wrappers above.

### Can it run on Windows 11 ARM64 on ruan?
- **DisplayLink: yes, on paper.**
  - Synaptics DisplayLink 12.x lists Windows 10/11 ARM64, WHQL-signed, from the EXE package or Windows Update (not the
    MSI). It is a normal production driver, so it needs no test signing.
  - Supported chips include DL-1x5 (native USB 2.0) and DL-3xxx/5xxx/6xxx/7xxx; release notes state "USB 2.0 protocol"
    compliance for DL-3000 and newer.
  - Rendering uses BasicRender/WARP, which Microsoft documents for DisplayLink on systems without a render GPU.
  - See §3a for sources.
- **MacroSilicon: uncertain.** A driver database lists MacroSilicon "USB Display" **4.3.4.7 (2025-06-13) as
  x64/x86/arm64**, but only for USB\VID_345F&PID_9133 / PID_9135 (MS9133/MS9135, USB 3 chips). All newer 4.2.x
  releases are x64-only. https://treexy.com/products/driver-fusion/database/display-adapters/macrosilicon/usb-display/
  - The vendor-style package mirror at https://gitee.com/jczfn/USBDisplay claims "Win7/8/10/11 x86/x64/ARM" (MSDisplay
    V2.0.1.7.3). Whether that means ARM64 is unclear, and its signing is unverified.
  - No ARM64 Windows driver was found for the USB 2.0 MS9120/MS912x (534d:6021).
  - Avoid these unless DisplayLink fails.
- **Silicon Motion SM768:** the open drivers are PCIe/Linux (teddywlq/smifb2). There is no ARM64 Windows evidence for
  its USB adapters. Avoid.
- **Raspberry Pi as a "USB display" gadget** (UVC or USB gadget, e.g. hkfuertes/raspberry_pi_UVC_screen_share, marked
  WIP): it needs custom host software that would have to run on Windows ARM64. Not worth it.

### What to buy
- A **DisplayLink-branded** adapter or dock. The package or listing must say "DisplayLink" or "DL-xxxx". Plain
  "USB-C to HDMI" cables are alt-mode cables and will not work.
  - Simplest USB 2.0-native option: a DL-165/DL-195 adapter (single 1080p-class output).
  - Better: a DL-6950 / DL-3900 class adapter (e.g. Plugable UGA-4KHDMI or UGA-4KDP, ~€40-80). Plugable says it is
    backward compatible with USB 2.0 at reduced performance.
  - Or a DisplayLink dock such as the Dell D6000 used by classic-dockmode. Note the D6000 is DisplayLink; the WD19 the
    user has is not.
- **Power:** plug it into a USB-A port of the **powered Dell dock** (or a powered hub with PD pass-through). The
  tablet supplies no VBUS today.

### Expected performance on USB 2.0
- About 35-40 MB/s of real bulk bandwidth, shared with everything else on the dock. Neither Synaptics nor these
  projects publish fps figures for USB 2.0.
- DisplayLink compresses only the changed screen regions. Expect **1080p desktop and office use to be fine**, with
  smooth text and windows.
- Full-screen video or games will drop frames and show compression blur.
- Higher than 1080p on USB 2.0 is not advisable.
- CPU cost on ruan: WARP software rendering plus DisplayLink compression on the CPU.
- Status: **untested on ruan**. One purchase plus a test on the dock would settle it.

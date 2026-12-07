# The ADSP route: dock, fast charging, battery %, accelerometer through the ADSP firmware (2026-12-03)

Tags: **V** = read here in a file, binary, DT or source; **C** = third-party claim or status table, not re-checked on ruan; **I** = inference.
No tablet use for this note. Two RAM-only images staged (§5), **not booted**.

## 0. Verdict
- **The thesis holds for USB-C/PD and charging, partly for the battery, and is the only realistic path for the accelerometer.**
  - On Android, ruan's ADSP firmware (ChargerPD) owns charging, the fuel gauge, Type-C and USB-PD. Linux only talks to it over GLINK (V, §1).
  - Snapdragon Windows machines use the same split with Qualcomm's drivers (V/C, §1).
- **One correction to the thesis:** the pmic_glink *battery* messages are **not** generic.
  - Linux `qcom_battmgr` has two dialects (V): the laptop one (sc8180x/sc8280xp/x1e: BAT_INFO/BAT_STATUS) and the property one
    (sm8350/sm8550 and every unmatched compatible, incl. SC7280-family `qcom,qcm6490-pmic-glink`: opcodes 0x30-0x35).
  - ruan's DT uses downstream `qcom,battery-charger` (V), the property family. Whether lisa's `qcpmicglink7280`/`qcbattminiclass7280`
    speak the same dialect is **I** (Kodiak = SC7280 family, so likely). A3 checks it before the battery node is switched on.
  - UCSI over glink (opcodes 0x11/0x12/0x13, ucsi_glink.c, V) and altmode are the same everywhere.
- **First milestone that may give the dock *without any Windows driver*:** ChargerPD alive under Windows (A2).
  ChargerPD may do the PD contract and DR_Swap by itself. Unknown (I); one boot answers it.
- **Owner decision:** **our UEFI boots the ADSP** (PILDxe + PILProxyDxe's ADSP proxy). Windows' qcsubsys does not load it.
  The PD-PHY-direct plan (usb-pd.md M1-M3) is **shelved**. It comes back only if PAS 1 fails or ChargerPD does not take Type-C (§3).

## 1. Sources for the thesis
| Claim | Tag | Source |
|---|---|---|
| parrot disables the AP-side charger, QG and PD PHY: "supported over ADSP Glink" | V | sm7435 devicetrees `parrot-pm7250b.dtsi` L338-349 (usb-pd.md 2a) |
| ruan: `qcom,pmic-glink` on `PMIC_RTR_ADSP_APPS`, subsys lpass, PD `msm/adsp/charger_pd`, children `qcom,battery-charger` + `qcom,ucsi-glink` | V | ruan-live.dts L9249-9287 |
| ruan kernel: `CONFIG_QTI_PMIC_GLINK`, `UCSI_QTI_GLINK`, `QTI_BATTERY_CHARGER`, `QTI_ALTMODE_GLINK`, `TYPEC_UCSI=y` | V | parrot_GKI.config (usb-dock.md 1b) |
| Linux pmic_glink: channel `PMIC_RTR_ADSP_APPS`, clients BATT/ALTMODE/UCSI, PDR lookup `tms/servreg` + `msm/adsp/charger_pd` | V | torvalds/linux drivers/soc/qcom/pmic_glink.c |
| UCSI over glink: READ_BUF 0x11, WRITE_BUF 0x12, USBC_NOTIFY 0x13 | V | drivers/usb/typec/ucsi/ucsi_glink.c |
| Battery dialects (laptop vs property) | V | drivers/power/supply/qcom_battmgr.c; FP5 (QCM6490 = SC7280 family) dts `qcom,qcm6490-pmic-glink` |
| Windows SC7280 Qualcomm set has qcusbcucsi7280, qcsubsys_ext_adsp7280, qcSensors, qcadsprpc7280, qcglink7280, qcabd | V | WOA-Project/Qualcomm-Reference-Drivers `7280_CLS/CHANGELOG.md` + BOM.csv |
| lisa pack has qcpmicglink7280 (`ACPI\QCOM0A8E`, string `PMIC_RTR_ADSP_APPS`, device `\\.\QCOMBATTMGR`), qcbattminiclass7280 (`QCOM0A2A`, BATTC), qcusbcucsi7280 (`QCOM0AA4`), qcfgbcl7280 (`QCOM0A77`) | V | `/DATA/tank/ruan-win/adsp/lisa-pkgs` (INFs + strings) |
| Windows laptops: X13s DSDT has PMGK `QCOM068E` + PMBM `QCOM062A` + `UCSI` (USBC000/PNP0CA0, mailbox in SystemMemory, `_DSM` → PMGK.UCSI) | V | aarch64-laptops/build `misc/lenovo-thinkpad-x13s/dsdt.dsl` L41508ff |
| Surface/X Elite Windows: `qcusbcucsi8380` on `UCS0`, `UcmUcsiAcpiClient` | C | kairunjp/Surface-Laptop…-Linux docs/windows-power-analysis.md |
| Galaxy Book2 Go (7c+ Gen 3 = SC7280): PMGK and PMBM `_STA 0` (OEM charger instead) | V | aarch64-laptops `misc/samsung-galaxybook2-go/DSDT.dsl` L692-812 |
| **WoA phone with the Android ADSP loaded by Windows:** Galaxy A52s (SM7325 Kodiak): Sensors ✅, USB-C ✅; `qcsubsys_ext_adsp7325` ImagePath `qcadsp7325.mbn`, `UefiLoadedSubsysDetectionStatus 1` (Windows loads it); audio ❌ "requires WP ADSP" | C/V | github.com/woa-a52s/windows_silicon_qcom_kodiak README; windows_oem_samsung_a52sxq INF (V) |
| A52s battery/charger ✅ come from its own SM5714 driver, **not** pmic_glink | V | windows_oem_samsung_a52sxq Drivers/Battery |
| pipa (SM8250, PM8150B on the AP): Type-C/PD via Qualcomm's AP-side `qcpmictcc8250` + `qcusbctcpm8250` (UCM-TCPM) | C (guide, status unclear) | DevEslam1/woa-pipa docs/TYPEC_BATTERY_GUIDE.md |

What that means:
- No WoA phone port was found where **battery + PD through pmic_glink** is confirmed working. A52s proves the ADSP-load and sensors half,
  laptops prove the driver set. ruan would be the first phone combining both (I).
- The pipa route is the AP-side alternative to our own `ruanpd` (usb-pd.md M3): Qualcomm's Kona `qcpmictcc` drives a PM8150B-compatible
  Type-C/PD block from Windows. PM7250B uses the pm8150b register map (usb-pd.md 2a, V). Keep it as the fallback for §3, not the plan.

## 2. Inventory (lisa pack, extracted to `/DATA/tank/ruan-win/adsp/lisa-pkgs/`, untrusted, read only)
| Package | HW ID | ACPI deps (lisa) | ruan change | Milestone |
|---|---|---|---|---|
| qcipcc7280 | QCOM06C2 | — | **already patched** (MMIO 0x0ED10000, wifi-port §9) | A3 |
| qcglink7280 | QCOM0A84 | — | none: edges hard-coded, lpass = host 2 / IPCC client 3 = ruan DT (V, wifi-port §10.2-10.3) | A3 |
| qcabd | QCOM0427 | PEP0 | drop `_DEP PEP0` | A3 |
| qcpmicglink7280 | QCOM0A8E | GLNK, ABD | none (`UsbcPinAssignmentNotifyEn` 1 → stub `UPAN`) | A3 |
| qcbattminiclass7280 | QCOM0A2A | PMGK | `_STA 0` until the dialect check passes | A3b |
| (in-box) UcmUcsiCx + UcmUcsiAcpiClient | USBC000 / PNP0CA0 | ABD, PMGK | mailbox page (lisa has none; X13s pattern) | A4 |
| qcusbcucsi7280 | QCOM0AA4 | PEP0, GIO0 pin 0x23 | **skip** (needs PEP + qcgpio; it drives mux/HPD for DP) | A6 |
| qcfgbcl7280 | QCOM0A77 | PMIC, PM01 GPIO IRQs | skip (needs qcpmic stack) | — |
| qcscm, qcpil, qcpilEXT7280, qcsubsys7280, qcsubsys_ext_adsp7280, qcpdsr, qcrpen, qctftpkmdf | QCOM04DD/06E0/0A1B/06DF/06E1/… | PEP0, PILC, GLNK, IPC0, RPEN, SSDD, ARPC, TFTP, PDSR | as the WPSS E2 set; ext_adsp: `UefiLoadedSubsysDetectionStatus 0`, add `SubsysUefiLoadedImageAction 1`, `UefiLoadedImageTZProcID 1`, ImagePath → ruan's merged image | A5 only |
| qcadsprpc7280 (+d) | ARPC | — | FastRPC for sensor_pd | A5 |
| qcSensors + qcSensorsConfig7280 | (sensors) | ADSP | registry/json from ruan `vendor_a/etc/sensors` instead of lisa's sm7350 set | A5 |

**ACPI snippet:** `windows/acpi/netrani/ADSP_SNIPPET.asl` (iasl: 0 errors, 2 warnings for the deliberately empty `_CRS`).
It holds ADSP (`QCOM0A1B`, wdog GSIV **0x206**, `_STA 0` until A5), ABD, PMGK, PMBM (`_STA 0`) and UCSI.
- wdog GSIV, V: ruan `remoteproc-adsp` `<&pdc 6 EDGE>` and pdc-ranges pin 0 → SPI 0x1E0, so SPI 0x1E6 + 32 = 0x206 (same as lisa).
- To merge into DSDT_WIFI: it already has GLNK/IPCC/IPC0/SCM0/PILC/RPEN/PDSR/TFTP/SSDD.
- The UCSI mailbox uses 0xF7FFF000, the last page of "XNU Payload" (Reserv). A4 splits that page into its own MemoryMapLib entry first.

**Firmware and paths (V, b40 NON-HLOS.bin `/image`):**
- `adsp.mdt` + `.b00-.b42` (no .b41) and `adsp2.mdt` + `.b00-.b42`. Both link at 0x87300000 with size 0x2900000 = ruan's carveout size.
  PILDxe relocates them to 0x9A200000 (`OverrideElfAddr`). That carveout lies inside MemoryMapLib "PIL Reserved", so Windows never maps it.
- PD registry json: `battmgr.jsn` (charger_pd, `tms/servreg`, qmi instance 74), `adspr.jsn`, `adsps.jsn`, `adspua.jsn`, for qcpdsr in A5.
- **adsp vs adsp2:**
  - UEFI rule (V, QcomChargerDxeLA `ChargerLibTarget_LoadChargerFW` 0x10374): ChipInfo GetChipId == **0x24F** → cfg `full_adsp` with
    "2" appended to its ImagePath, then ProcessPilImageExt; otherwise ProcessPilImage(`FULL_ADSP`).
  - Android rule (V, DT adsp-loader): qfprom 0x221C8117 bits[7:2] == 4 → `adsp2.mdt`.
  - The images use the UEFI rule and log the chip id. A Windows-loaded image (A5) needs `tools/merge-mdt.py` on the same variant.

## 3. Who boots the ADSP, and who owns the PD PHY
- **UEFI boots it (chosen).** Reasons:
  - PILProxyDxe installs the ADSP proxy (36FE27E1, V in the dump), so cx/mx proxy votes happen. The WPSS had none.
  - No PEP0 on ruan: lisa/a52s let PEP do those votes for a Windows-side load.
  - Charging starts before Windows, and no qcsubsys/qcpil is needed for battery/PD at all.
- The Windows-side alternative stays the A5 fallback:
  - qcsubsys with the `slave-kernel` check (fn 0x1A is Unsupported on ruan's TZ, so the SMP2P path decides, wifi-port §11).
  - Do not create SMP2P item 429 in UEFI.
- **Today's state (V, dump `logs/20261203-170158`):** UEFI does **not** start the ADSP.
  - No item 443/480; ChargerLib says "Chg Fw Load not required boot to HLOS".
  - Its own load would also fail: `FULL_ADSP` uses PartiGuid EBD0A0A2, which matches modem_a, modem_b and `win`.
  - So battery.md's "ADSP charges under Windows" premise was wrong: the PM7250B charges on hardware defaults today.
- **PD PHY:** with ChargerPD alive, the ADSP owns Type-C + PD PHY (Android's arrangement).
  - `uefi-pddump`/M1 PD writes and ChargerPD must **never run in the same boot**.
  - The A1/A2 images only *read* the PD/Type-C registers (`PdSnapshot`).
  - usb-pd.md M1-M3 are shelved. pddump (M0) stays a read/capture tool, for boots without the ADSP only.
- **Wi-Fi E2 interaction:** once the ADSP has created FIFO 480 and nobody in UEFI read it (desc[0] = 0), qcglink links up **lpass too**
  (wifi-port §10.2 rule). That is wanted for A3. With E2 drivers installed it also happens without PMGK, harmless (I).

## 4. Milestones (honest timeline; each tablet step = RAM-only `fastboot boot`, user runs it)
| # | What | Unlocks | Effort |
|---|---|---|---|
| A0 ✓ | ADSP dump | ADSP off in UEFI, edges idle, fn 0x1A unsupported | done |
| **A1** | `uefi-adspboot.img`: PAS 1 via PILDxe, log, back to fastboot | Xiaomi's ADSP authenticates; ChargerPD takes Type-C/charger (PMIC before/after); FIFO 480 appears | 1 boot |
| A1b | only if A1 hangs/fails in PILDxe (as the WPSS did, coordinator 2026-12-03): own PAS steps (QMP, init_image, mem_setup, segments, auth_and_reset with a log line between each) from the macOS stage (a) code (`macOS/handover-2026-11-26/staged/adsp-sensors`) | same as A1, with the failing step named | 2-4 days |
| **A2** | `uefi-adspwin.img`: same, then Windows with otg forced off | ADSP survives EBS? fast charging on a PD charger (ruanbatt `icl`/`ibat`); **dock hub enumerates without a Windows client?** | 1 boot + checks |
| A3 | Windows: qcipcc (patched) + qcglink + qcabd + qcpmicglink; merge only ABD, PMGK, PMBM (`_STA 0`), UCSI from the snippet (the ADSP node stays `_STA 0` until A5 with the ext_adsp INF edits, else E2's qcsubsys PAS-loads a second ADSP) | `\\.\QCOMBATTMGR` opens, PMIC_RTR up, battery props readable (dialect check), charger control | 1-2 weeks |
| A3b | PMBM `_STA 0x0F` + qcbattminiclass (or ruanbatt reads via QCOMBATTMGR) | real battery % / temperature from the ADSP gauge | days after A3 |
| A4 | UCSI node + mailbox page, in-box UcmUcsiCx | Windows Type-C UI, PD contract info, role swap requests; dock data even if ChargerPD needs a host to ask for DR_Swap | 1-2 weeks |
| A5 | ADSP device + qcsubsys/qcpdsr/qcadsprpc + qcSensors with ruan's sensor registry | accelerometer → auto-rotate (rotation.md route A or SensorsCx) | 3-6 weeks, biggest unknowns (sensor_pd registry/remote FS) |
| A6 | DP Alt Mode (qcusbcucsi/altmode + DP controller + display driver) | external monitor | months, shares gpu.md work |

## 5. Staged images (both NOT booted)
Tree: `/DATA/tank/ruan-win/uefi-adsp2`.
- Built from rsync of uefi-ruan (no .git/Build/.venv), `wpss-e2.patch` applied, ruanPkg `DeviceBuild.py` submodules → [], and the uefi-ruan `.venv`.
- Durable sources: `windows/uefi/RuanTest/{WifiWpss.c,WifiWpss.h,UsbPd.c,UsbPd.h}` and `windows/uefi/adsp-boot.patch`.
  Since wpss4 (38acdb6), WifiWpss.c also needs `RuanTest/Qcom{Mdt,Rpmh,Smp2p}.{c,h}`, `QcomScm.h` and the INF lines in `uefi/wpss4.patch`.
  The patch applies on top of wpss-e2.patch; `RUAN_ADSP_BOOT` defaults to 0.
- uefipil.cfg in the tree:
  - `FULL_ADSP`: PartiLabel modem_a (PartiGuid commented out).
  - New `FULL_ADSP2` (`\image\adsp2`).
  - Both are in `[RETAIL]`.

| Image | sha256 | Build |
|---|---|---|
| `/DATA/tank/ruan-win/out/uefi-adspboot.img` | `6a16e0b5543e301367e2f28423cb58bb906dc02ae3c7455bce353d6b69f476fc` | A1, `RUAN_ADSP_BOOT 1`, chip-id rule, PE ACPI, log `out/adspboot-build.log` |
| `/DATA/tank/ruan-win/out/uefi-adspboot-adsp.img` | `bfdfebcf4dd644c75aa341c4008c386e60d1588868240872f5105070dda17c4a` | A1 with `RUAN_ADSP_FORCE 1` (always `\image\adsp`) |
| `/DATA/tank/ruan-win/out/uefi-adspboot-adsp2.img` | `11b27a19ff51ce67c44bf1f2dd2bf5a436c1bd62d69de3ddad53fed8146f8eee` | A1 with `RUAN_ADSP_FORCE 2` (always `\image\adsp2`) |
| `/DATA/tank/ruan-win/out/uefi-adspwin.img` | `b546c29bdef341b9f75544d2b3584f128abb72737be9bb610652a44abac58d3d` | A2, `RUAN_ADSP_BOOT 2`, TOUCH (daily) ACPI, log `out/adspwin-build.log` |
| `/DATA/tank/ruan-win/out/uefi-wpss3.img` | `2f8e972c7bca3725dcbf53d3eb79ddea922792569cd64e0b070df0259e3dea79` | Wi-Fi E1 again with the same live PILDxe text + watcher (tree uefi-wpss, `RUAN_WIFI_WPSS 1`, log `out/wpss3-build.log`): shows where the WPSS hang sits |

All are 2170880 B, RuanTest.efi checked inside FVMAIN.Fv. A wrong variant may authenticate and then crash (slave-kernel bit0) rather than fail
auth: if the auto image shows that, power off and run the other forced image. Ground truth for free if Android is booted once:
`dmesg | grep -i adsp2` (adsp-loader prints the file it loads).

**Code (WifiWpss.c generalised):**
- `SubsysBoot(tag, cfg, qmp, PAS, pid, smp2p-in, wait)` replaces the WPSS-only body. WifiWpssRun = WPSS values, and log lines stay `wpss: …`.
- RuanTest hook: `PdSnapshot("adsp-before")`, `AdspBootRun`, `PdSnapshot("adsp-after")` (UsbPd.c stays out of WifiWpss.c, so the
  wpss-e2.patch INF still builds WifiWpss.c alone).
- `AdspBootRun`:
  1. ChipInfo → chip id → `FULL_ADSP` or `FULL_ADSP2` (`RUAN_ADSP_FORCE` overrides).
  2. (snapshot by the caller).
  3. QMP `load_state adsp on`, then the modem_a partition record for the call only.
  4. ProcessPilImage, then 12 s watching SMP2P 443 `slave-kernel`.
  5. GLINK lpass 478/479/480 read-only, then `PdSnapshot("adsp-after")`.
- `PdSnapshot` (UsbPd.c) logs, read-only: the APID + owner of TYPEC 815, PDPHY 817, USBIN 813, DCDC 811 and CHGR 810, then their state
  registers (DCDC 07 = ICL, CHGR 06 = charge state).
- **Hang evidence** (from the wpss2 hang inside ProcessPilImage, photo `testing/20261203_225103.jpg`):
  - The bootloader mark is set first.
  - PILDxe's own text is printed **live** (`adsp: pil live| …`) whenever its TPL allows, not only after the call.
  - A 3 s TPL_CALLBACK timer prints `adsp: still in ProcessPilImage t+N ms: smp2p rc … slave-kernel …` while the call has not returned.
  - So a hang photo tells "PILDxe waits on a running ADSP" (slave-kernel ready) from "stuck before auth" (rc −207).
  - If PILDxe raises the TPL for the whole call, neither prints; the last panel line is then `ProcessPilImage(FULL_ADSP…) ...`. Next step: A1b.
- No GLINK write, no SMP2P item creation, no IPCC send except the QMP doorbell, no UFS write. The ADSP keeps running until power-off
  (A1 resets into fastboot; a warm reset may not stop it, so do a **full power-off** after A1 before other tests, I).

### Run A1 (tablet in fastboot on this PC's USB, charger/PC cable attached, vbat ≥ 3.8 V)
```
cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows" && tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-adspboot.img
grep -E '^(adsp|RuanTest: pd): ' logs/<newest>/log.txt
```
When the panel shows `adsp: >>> photograph the panel now` (after `adsp: A1 done`), take the photo **before** the USB window starts: the
USB log window has never run with ChargerPD owning Type-C, and the RAM log is lost if it fails.
| Line | Pass | Otherwise |
|---|---|---|
| `adsp: chip id Success 0x…` | logged; 0x24F → adsp2 | error → adsp (Android may differ: compare with the fuse later) |
| `RuanTest: pd: typec … owner N` (adsp-before) | owners recorded | — |
| `adsp: partition 'modem_a': 1 match(es)` / `record … Success` | as wpss2 | 0 matches: stop |
| `adsp: qmp load_state adsp on: state 4` | AOP took it | 5: continue, note it |
| `adsp: pil live| …` / `still in ProcessPilImage …` | progress | last lines = where it hangs (photo) |
| `adsp: ProcessPilImage(FULL_ADSP) = Success in N ms` | **A1 core pass** | Load Error: `pil|` lines name the step (auth refused = wrong variant?) |
| `adsp: smp2p t+… slave-kernel 0x2` (bit1) | ChargerPD's root PD runs | rc −207 for 12 s = no boot; bit0 = crash |
| `adsp: glink end: … 480 size 16384`, `first unread rx cmd 0` | ADSP queued VERSION, desc[0] 0 → A3 link-up possible | 480 size 0: ADSP never opened lpass |
| `RuanTest: pd: adsp-after …` | compare with before: Type-C mode 0x44 not 02 (no longer sink-only) / PD PHY EN 0x46 = 1 / ICL changes = ChargerPD took over | identical = ChargerPD idle without a host (I) |

### Run A2 (only after A1 passed; full power-off first; ruan.cfg as daily, `fastboot_on_reset=1`)
1. `fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-adspwin.img`, then Windows.
2. Over SSH: `RuanBattStatus`. Expect `usb=1`, `icl`, `ibat` on a PD charger, then on the WD19 and the LG monitor. Also look at Device
   Manager → USB for the dock's hub.
3. Same with the dock plugged in before power-on.

Pass = the dock hub enumerates and/or `ibat` > +1 A on PD. Then A3 is the next step. Fail = ChargerPD idle without a host: A3/A4 first.

## Not checked
- Whether PILDxe returns for the ADSP at all (the WPSS hung). The live text and the watcher are meant to show where it stops.
- The qcpmicglink7280 opcode dialect (RE of `QCOMBATTMGR` IOCTL handlers not done).
- Whether qcpmicglink waits for a PDR "charger_pd up" indication through qcpdsr. If it does, A3 needs PDSR + battmgr.jsn.
- Whether ChargerPD survives ExitBootServices: PILProxyDxe may drop its proxy votes at EBS (I). A2 shows it.
- adsp vs adsp2 against the fuse; whether ChargerPD changes SPMI ownership (the before/after owners answer it).

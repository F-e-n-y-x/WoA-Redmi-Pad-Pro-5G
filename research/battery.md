# Battery + charging on Windows (2026-12-03)

## Route
- **A, chosen: `drivers/ruanbatt`.** It is a KMDF battery miniclass (battc) that reads the PM7250B fuel gauge and charger **read-only** through the SPMI arbiter v7 EE 0 observer channel. That is the same method as macOS `RuanBattery.c`, which worked on the device (macOS logs 2026-11-27/30: APIDs CHGR 389, USB 392, QG 401; "vbat 4230 mV from qg, ibat -143 mA").
  - It is self-contained and writes nothing to the PMIC.
  - It is built and signed. It has **not been loaded on the device yet**.
- **B, rejected for now:** the Qualcomm pmic_glink/UCSI drivers from the SC7280/8cx packs (qcbattminiclass, qcpmicglink, qcucsi).
  - They need the full qcglink/qcipcrouter/qcpil/qcpep/qcsubsys stack plus ACPI.
  - That stack expects to load and own the ADSP itself, which clashes with the ADSP that UEFI already started (same problem as Wi-Fi, see macos-reuse.md §3).
  - Keep B as the fallback if the ADSP stops charging without an HLOS client (see the check below).

## Charging and fast charging
**Correction (ADSP dump 2026-12-03, adsp-route.md §3): UEFI does NOT start the ADSP; under Windows the PM7250B charges on hardware defaults. The route-B plan is now research/adsp-route.md.**
The ADSP (charger_pd, `qcom,pmic_glink`) runs charging, including PD/QC negotiation, by itself once UEFI has started it. Windows has no glink client, and ruanbatt only reports what it reads.
**It is not yet verified that the ADSP keeps charging at full speed under Windows.** To check, put Windows on the fast charger for at least 10 min, then run this over SSH or RDP:
```
reg query "HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\RUAN0002\0\Device Parameters" /v RuanBattStatus
```
The value is rewritten every 10 s, for example `vbat=4012mV ibat=2950mA pct=63(voltage) socreg=160 usb=1 chg=fullon apsd=0x08 icl=3000mA`.

What the readings mean:
- `chg=fullon` or `chg=taper`, with `icl` well above 500 mA and `ibat` above +1000 mA: the ADSP is charging at speed.
- `icl` stuck at about 500 mA, `chg=disabled`/`pause`, or `ibat` negative while plugged in: the ADSP fell back without an HLOS client, so route B (or speaking glink ourselves) is needed.
- APSD (USBIN 0x1308) only shows SDP/CDP/DCP/QC bits, not PD. Judge fast charging by `icl` and `ibat`.

## What the driver reports
| Register (PM7250B SID 8) | Use |
|---|---|
| USB 0x1310 b4 | plugged in (AC online) |
| DCDC 0x1140 b0 | OTG boost on (UEFI host mode) → reported as **not** plugged in, so low-battery warnings and shutdown still work |
| CHGR 0x1006 [2:0] | charging (trickle/pre/fullon/taper), full (terminate) |
| QG 0xC0 | voltage, 194.637 µV/LSB |
| QG 0xC2 | current, 152.588 or 305.176 µA/LSB, sign negated |
| QG 0xBF | SOC_MONOTONIC: diagnostic only (stuck, see below) |
| CHGR 0x1070 | float voltage, 3600 + 10 mV/LSB (pm8150b params; diagnostic `fv=`) |
| SDAM 0xB100 +0x46..0x4B | QG SDAM valid/soc/temp/rbat (diagnostic `sdam=`) |
| DCDC 0x1107 | ICL status, 50 mA/LSB |
| USB 0x1308 | APSD result |

- **Percent (1.0.0.4, `soc.h`):** OCV = vbat − ibat·70 mΩ, averaged over ~40 s, mapped through the 25 °C OCV column of a Qualcomm 4.4 V profile (`qg-batterydata-atl436186020H_3780mAh.dtsi`, top moved so 4367 mV = 100). It moves at most 1 % per minute, only down while discharging and only up while charging or full. Host test: `gcc -o /tmp/t drivers/ruanbatt/test/soc_test.c && /tmp/t`.
  - Why not the gauge's own SoC: the HLOS QG is disabled on ruan (live DT `qpnp,qg` status "disabled"). The ADSP runs the gauge. 0xBF and SDAM 0x47 are written only by Linux qpnp-qg (`qg-util.c` qg_write_monotonic_soc, `qpnp-qg.c` sdam_data[SDAM_SOC]). On the device 0xBF sat at 252 (99 %) at 3.93 V under 1.2 A (1.0.0.3 showed 99 %). BATT_SOC/MSOC are FG-gen4 names and do not exist on QG. A real SoC needs the ADSP (glink, route B).
  - Shortcuts: R and the OCV curve are not ruan's own profile. If `fv=` shows 4450/4480, raise the top of the table. If `sdam=` shows v1 with a moving soc, the ADSP fills SDAM and it can replace the estimate.
- AC online only when the USBIN read succeeds with b4 set and OTG is off. If the gauge is unreadable: capacity unknown, no AC flag.
- 1.0.0.4 status line: `vbat= ibat= ocv= pct= est= usb= chg= apsd= icl= fv= socreg= sdam=v/soc/t/rbat` (pct = smoothed, est = raw estimate).
- Capacity is 38700 mWh (10000 mAh × 3.87 V, from the spec, not measured). Rate = V×I.
- If nothing can be read, capacity is "unknown" and the state is "on AC", so Windows never acts on a fake 0 %.
- Not reported: temperature (the thermistor belongs to the ADSP), cycle count, learned capacity.

## ACPI
`\_SB.BAT0`, `_HID RUAN0002`, `Memory32Fixed 0x0C400000/0x3000` (arbiter core, APID map) and `0x0C440000/0x8000` (EE 0 observer).
- It is in `acpi/netrani/DSDT_TOUCH.asl`. Compiled AML: `drivers/ruanbatt/out/DSDT_TOUCH.aml` (iasl: 0 errors).
- **`DSDT_WIFI.asl`, which is derived from TOUCH, needs the same node.**

**Built 2026-12-03: `/DATA/tank/ruan-win/out/uefi-daily.img`** (TOUCH ACPI with TCH0+BAT0+BTN0+BKL0, USB host + OTG, GOP modes; not booted yet; run order reinstall-pro.md §7). The manual steps, for a rebuild:
1. `cp windows/drivers/ruanbatt/out/DSDT_TOUCH.aml /DATA/tank/ruan-win/uefi-ruan/Silicium-ACPI/Platforms/Xiaomi/ruan/`
2. In `Platforms/Xiaomi/ruanPkg/ruan.fdf`, change the ACPITABLE line to `ruan/AcpiTablesTOUCH.inf`.
3. `. .venv/bin/activate && python3 build_uefi.py -d ruan`, then copy the image to `out/uefi-win-batt.img`.
4. Set the fdf back to `AcpiTablesPE.inf`.

## Install (testsigning on, ruantest.cer already in Root + TrustedPublisher from the touch setup)
```
pnputil /add-driver C:\ProgramData\ruan\drivers\ruanbatt\ruanbatt.inf /install
```
Boot the UEFI image that has BAT0. Device Manager → Batteries → "ruan Battery (PM7250B, SPMI)". The taskbar battery icon and `powercfg /batteryreport` should then work.
Debug output (DbgView/kd, prefix `ruanbatt:`) shows the arbiter version, the APIDs found, and every state change.

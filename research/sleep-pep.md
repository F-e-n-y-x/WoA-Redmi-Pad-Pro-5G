# Sleep and power management without Qualcomm's PEP: what WoA ports do, and safe settings for ruan

2026-12-03, research only. No tablet use, nothing changed in the setup scripts. Tags: **V** = read in a source here (URL or local path), **C** = someone claims it, but not checked here, **I** = inference.
Raw fetches were in /tmp/modemres and are not kept.

## TL;DR
- **In every port checked, Modern Standby works only where Qualcomm's real PEP for that die runs**: Surface Duo 1/2 (8150/8350 BSP) and nabu ("Smart Cover puts device to sleep"). **V**
- Ports without a working PEP (pipa, uke) have **no sleep**. uke's README states that Modern Standby kicked in after ~5 min idle (Kernel-Power 506) and blanked the BasicDisplay screen for good. It fixed this by turning Modern Standby off (`PlatformAoAcOverride=0`, `CsEnabled=0`). **V** (README states it)
- **ruan enables Modern Standby itself:** our `FACP.dsl` sets "Low Power S0 Idle (V5) : 1" (Flags 0x00300000). **V** (local)
  - So without a PEP, ruan should hit the uke failure (idle → standby → black). **I**
- **No cross-die qcpep reuse was found.** Every reuse is the same die or a laptop sibling: 845→850, SM7125→SC7180, SM7325→SC7280. **V**
  - Parrot (SM7435) has no Windows sibling, so there is no binary to borrow. **I**
  - Even the same-SoC retail Kona `qcpep8250` hung on pipa until it was patched. **V**
- **Recommended now:**
  - Modern Standby off, hibernate and fast startup off, display/sleep timeouts 0, power button/lid "do nothing" (§4).
  - Measure idle drain with our battery driver.
  - A real PEP (open QualcommPEP port) comes later, after Wi-Fi/battery.

## 1. What other ports report
| Port | PEP | Sleep / Modern Standby | Tag |
|---|---|---|---|
| Surface Duo 1 (SM8150) | Surface Duo BSP (`SurfaceDuo_pep.inf`, 8150) | Modern Standby ✅, lid hall sleep/wake ✅ | V (SurfaceDuo-Guides Status-SurfaceDuo1.md, Aloha msmnile-Drivers) |
| Surface Duo 2 (SM8350) | Duo 2 BSP | Modern Standby ✅ | V (Status-SurfaceDuo2.md) |
| nabu (SM8150) | 8150 BSP | Smart Cover → sleep ✅ | V (erdilS status.md) |
| pipa (SM8250) | own port of open QualcommPEP (`qcpep8250`) | "sleep/modern standby ⏳ not started / not working" | V (nishant713/woa-pipa-v2 README) |
| uke (SM7675) | none | Modern Standby **disabled** to stop the 5-min black screen | V (katty-projects/uke-woa-dualboot README + scripts 49/50) |
| QualcommPEP (SM8845) | open PEP | CPU idle and core parking work. "Full deep sleep/DRIPS residency and power consumption are unconfirmed", hibernate untested | V (NikkaGames/QualcommPEP docs/STATUS.md) |
| lisa, miatoll, surya, vayu, Silicium tables | 7280/7180/7150/8150 BSP | no sleep row in their status tables | V (absence) |

## 2. qcpep reuse across SoCs
| Phone SoC | PEP used | Relation | Tag |
|---|---|---|---|
| SDM845 (Renegade) | `qcpep.wd850` (SDM850 laptop pack) | same die family | V (edk2-porting/sdm845-drivers) |
| SM7125 (miatoll) | `qcpep.wd7180` (SC7180) | `sm7125.dtsi` includes `sc7180.dtsi` | V (Aloha Atoll-Drivers; torvalds/linux) |
| SM7325 (lisa) | `qcpep.wd7280` (SC7280) | `sm7325.dtsi` includes `kodiak.dtsi` | V |
| SM7150 (surya) | `qcpep.wd7150` / `.wp7150` | own die | V (Aloha windows_silicon_qcom_moorea) |
| SM8150 (Duo, nabu, cepheus) | 8150 BSP | own die | V (msmnile-Drivers file names) |
| SM8250 (pipa) | Kona BSP `qcpep8250` | own die, retail firmware | V: hung (LMh writes, OSM LUT read), display RSC 2 TCS vs 4 expected, 0x14E on QUP clocks. In-memory patches only, then the open QualcommPEP port (docs/PEP_FINDINGS.md) |
- So for ruan the only PEP routes are:
  - **Port the open QualcommPEP to Parrot**: GCC/DISPCC clock tables, RPMh (RSC/TCS/DRV), ICB/BCM from the Lineage `parrot` DT / downstream clk drivers, SCMI/EPSS for CPU DVFS. pipa's port took weeks. **I**
  - **A stub PEP** that only claims PEP0 and acks every device/component request, so `_DEP PEP0` devices can start while UEFI holds rails and clocks. Nobody has published one (none found). **I**
- No inbox generic PEP is known for ARM64. To check on our install: `dir /b C:\Windows\INF\*pep*.inf`. **I**

## 3. What breaks or is missing without a PEP (ruan today)
- Works without it: boot to desktop, UFS on inbox storufs, 8 CPUs (STATE.md). **V**
- **Modern Standby:**
  - The FACP S0-idle bit makes Windows treat the tablet as a Modern Standby device. **V** (local FACP)
  - Without a PEP there is no DRIPS, so "standby" only blanks the display and keeps everything powered.
  - On BasicDisplay the screen may never come back (uke). **C/I**
- **CPU:**
  - No DVFS: the cores stay at whatever clock XBL/UEFI left them at. pipa notes "No CPU DVFS from Windows" after skipping OSM. **V** (pipa) / **I** (ruan)
  - Only WFI idle, no cluster or LPI states. **I**
- **Devices:** no D-state changes, so display, UFS link, USB and touch stay in D0. Idle drain will be well above Android's. **I**
- **Thermal:** Windows has no thermal zones, so no OS throttling. Hardware LMh/TSENS limits still apply. **I**
- **Hibernate / fast startup:**
  - Resume needs our RAM-booted UEFI on every power-on.
  - A hibernated Windows also ignores the offline hive edits our WinPE session makes. **V** (windows/research/config-session.md)
- **`_DEP PEP0`:** a device that depends on PEP0 never starts. Our DSDT_WIFI already drops these. **V** (local)
- **Power button / lid:** there is no button or hall driver yet, so these settings do nothing until one exists. **V** (STATE item 24)

## 4. Minimal safe settings (commands to add; not applied)
Offline in WinPE (reg load/hivexsh on `W:\Windows\System32\config\SYSTEM`), or in `ruan-setup.cmd` (specialize pass). Same style as the script, idempotent:
```bat
echo [pwr] Modern Standby/hibernate/fast startup off >> %L%
reg add HKLM\SYSTEM\CurrentControlSet\Control\Power /v PlatformAoAcOverride /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add HKLM\SYSTEM\CurrentControlSet\Control\Power /v CsEnabled /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add HKLM\SYSTEM\CurrentControlSet\Control\Power /v HibernateEnabled /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add HKLM\SYSTEM\CurrentControlSet\Control\Power /v HibernateEnabledDefault /t REG_DWORD /d 0 /f >> %L% 2>&1
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Power" /v HiberbootEnabled /t REG_DWORD /d 0 /f >> %L% 2>&1
```
"complete" pass, or at every logon (powercfg acts on the live scheme):
```bat
powercfg /hibernate off >> %L% 2>&1
for %%s in (monitor-timeout standby-timeout hibernate-timeout) do (powercfg /change %%s-ac 0 & powercfg /change %%s-dc 0)
rem SUB_BUTTONS 4f971e89-...; PBUTTONACTION 7648efa3-... and LIDACTION 5ca83367-...: 0 = do nothing
for %%v in (setacvalueindex setdcvalueindex) do (
  powercfg /%%v SCHEME_CURRENT 4f971e89-eebd-4455-a8de-9e59040e7347 7648efa3-dd9c-4e3e-b566-50f929386280 0
  powercfg /%%v SCHEME_CURRENT 4f971e89-eebd-4455-a8de-9e59040e7347 5ca83367-6e45-459f-a27b-476b1d01c936 0 )
powercfg /setactive SCHEME_CURRENT
powercfg /a > C:\ProgramData\ruan\powercfg-a.txt 2>&1
```
- Tags:
  - **V:** `/change`, `/hibernate off`, `/setacvalueindex`, `/a` syntax (MS powercfg docs); PBUTTONACTION/LIDACTION GUIDs and values 0–3 (MS power-settings pages); the uke registry values (uke script 50).
  - uke also sets the Group Policy values `HKLM\SOFTWARE\Policies\Microsoft\Power\PowerSettings\{3C0BC021…,29F6C1DB…}` AC/DCSettingIndex=0 (V, script 49). They are left out here on purpose: policy values override `powercfg /change` and grey out Settings, so a later timeout change would silently do nothing. **I**
  - **I:** the SUB_BUTTONS GUID (from memory; check it with `powercfg /aliases`); that `SCHEME_CURRENT` works with `/set*valueindex` on 26100.
  - **C:** `CsEnabled` is ignored on recent builds and `PlatformAoAcOverride` is the value that counts (elevenforum).
- Monitor timeout 0 is because there is no backlight control yet. **I** Once the backlight driver exists, try 10 min and check that the panel comes back.
- **Firmware alternative (I, untested on Win11 ARM64):** clear FADT bit 21 in `FACP.dsl` (Flags 0x00300000 → 0x00100000).
  - Windows then sees no S0-idle capability. HW-reduced with no `\_S3` means no sleep states at all.
  - Try the registry route first: it is uke-proven and needs no UEFI rebuild.
  - Restore the bit once a PEP exists.

## 5. Next experiments (cheapest first)
1. Apply §4. After 30 min idle on the desktop, the screen must still be live. Then `wevtutil qe System /q:"*[System[(EventID=506 or EventID=507)]]" /c:5 /f:text` should return nothing. Check `powercfg /a` and `powercfg /requests`.
2. Idle drain baseline with `drivers/ruanbatt` (RuanBattStatus): 1 h screen-on idle, logged. This is the "no PEP" number to beat. Our own device is the reference.
3. PEP route, only after Wi-Fi/battery:
   - A stub PEP0 first (only if `_DEP PEP0` blocks a device we need).
   - Then the QualcommPEP Parrot port, CPU idle first (`CpuIdleEnable`), DVFS second, Modern Standby last.

## Sources
- github.com/katty-projects/uke-woa-dualboot (README lines 33/52/109; scripts/49_diagnose_50min_and_fix_display_idle.ps1, 50_disable_modern_standby_kernel.ps1)
- github.com/nishant713/woa-pipa-v2 (README, docs/PEP_FINDINGS.md); github.com/NikkaGames/QualcommPEP (README, docs/STATUS.md, docs/PORTING.md on branch sm8845)
- github.com/WOA-Project/SurfaceDuo-Guides (Status-SurfaceDuo1/2.md); github.com/erdilS/Port-Windows-11-Xiaomi-Pad-5 guide/English/status.md; Project-Aloha Atoll-Drivers, windows_silicon_qcom_moorea, windows_silicon_qcom_yupik, msmnile-Drivers; edk2-porting/sdm845-drivers; torvalds/linux sm7125.dtsi, sm7325.dtsi
- learn.microsoft.com: powercfg-command-line-options; power-button-and-lid-settings-power-button-action; …-lid-switch-close-action. Via search only: hardware-requirements-for-soc-based-platforms (FADT "Low Power S0 Idle Capable"), elevenforum "disable modern standby" (C)
- Local: windows/acpi/netrani/FACP.dsl, DSDT_WIFI.asl, winpe/installpro/payload/ruan-setup.cmd, research/config-session.md, STATE.md

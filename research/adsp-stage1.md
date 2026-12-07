# ADSP stage 1: UEFI starts the ADSP (PAS 1) next to the WPSS, then Windows (2026-12-04)

Built only. Nothing has run on the tablet. Base: the working Wi-Fi recipe (STATE.md 2026-12-04 22:28). Goal: the base for dock DR_Swap and charging via pmic_glink (adsp-route.md A2/A3).

## What was built
| Artifact | sha256 |
|---|---|
| `/DATA/tank/ruan-win/out/uefi-adsp-pclink.img` (2174976 B, tree `/DATA/tank/ruan-win/uefi-adsp3`, log `out/adsp3-build.log`: 51 ignored + 1 warning) | `106347c5f703e735429da9a3f551703ae76f937ff0c3878559ac107f3fe4d4bc` |
| `acpi/netrani/DSDT_ADSP.aml` (iasl: 0 errors, 2 warnings for the empty `_CRS`) | `06b69790c4dbcfbdbd3e154601fde2b67d66f1d89c54eb4a35a75c3e3b97619f` |
| `/DATA/tank/ruan-win/wifi/e2/qcsubsys_ext_adsp7280/qcsubsys_ext_adsp7280.inf` (.4401) | `1e74d3e3a2d6087c088a5791f34d55a0cc906b1fbd79aa9db4b0b676c406e5cd` |
| `.../qcsubsys_ext_adsp7280.cat` (test cert; INF, RADS.bin and 3 jsn files are in it) | `058090c21c75d156822a82661deed9f348f9db31c0ede36f11917c08306059bb` |

**UEFI** (`uefi/RuanTest/WifiWpss.c`, `RuanTest.adsp3.c` = the tree's RuanTest.c, `RUAN_ADSP_BOOT 2`). For the Windows entries the order is:
1. `WifiWpssRun` and `WifiSmmuBypass`, unchanged.
2. `AdspBootRun`, which takes the WPSS raw-SMC path, not PILDxe (PILDxe hung for the WPSS). Its steps:
   - chip-id rule: 0x24F loads `adsp2`, any other id loads `adsp`, both from `modem_a:\image`;
   - QMP `load_state adsp on`;
   - RPMh vote lcx/lmx at level 384 (DT `remoteproc-adsp` supplies);
   - GicQuiet, then init_image, mem_setup, segments to 0x9A200000/0x2900000, auth_and_reset;
   - wait up to 12 s on SMP2P 443 `slave-kernel`, then log SMP2P and GLINK.
3. `AdspSmmuBypass`: stream 0x1801 goes to the pass-through bank. It covers the exact SID only, not the DT mask 0xF, because a masked SMR could overlap other entries.
4. The DBG2 PC link and Windows, as before.

Every failure logs `adsp: RESULT FAIL at step N` and Windows still boots. There is no SMEM item 429, and uefipil.cfg is unchanged: FULL_ADSP stays dormant, so ChargerLib cannot load a second ADSP.

**ACPI**:
- `DSDT_ADSP` = DSDT_WIFI plus the snippet:
  - ADSP `QCOM0A1B` with `_STA 0x0F` and the same `_DEP` as WPSS;
  - ABD without PEP0;
  - PMGK;
  - PMBM with `_STA 0`.
- UCSI is left out because its mailbox page is not split yet.
- `AcpiTablesADSP.inf` keeps FILE_GUID 7E374E25-…; the fdf in uefi-adsp3 points to it.

**Windows (staged, not installed)**:
- `drivers/wifi-e2/qcsubsys_ext_adsp7280.inf.patch` is built by `build-e2.sh`. Its settings:
  - UefiLoadedSubsysDetectionStatus 0, SubsysUefiLoadedImageAction 1, UefiLoadedImageTZProcID 1;
  - Interfaces TFTP+GLINK;
  - RPE_RestartingClientList "".
- No ImagePath, as in the WPSS ext INF. Lisa's Elite `qcadsp7280.mbn` and its .so modules are not shipped.
- `tools/maint/adsp-hive.txt` has two lines for `hive-pending.txt`. Line 2 contains `00NN`, a placeholder for the ADSP Class instance; see step 4.
- `tools/maint/once/30-adsp-ext.ps1.staged` runs `pnputil /add-driver` (staging only).
- `maint.sh` now pushes the package to `C:\ProgramData\ruan\adspext`.
- `cycle.sh` now accepts `adsp-pclink`, which defaults to device mode with no boost.

## Test procedure (PC cable only, battery ≥ 60 %, vbat ≥ 3.8 V)
The order matters. qcsubsys7280 is already installed. If the ADSP node appears before the edited ext INF is in the store, qcsubsys binds it with lisa defaults (Windows loads it, restart on). It may then reload or shut down the running ADSP, which stops charging.
1. **Stage the driver, no ADSP yet.**
   - `mv tools/maint/once/30-adsp-ext.ps1.staged tools/maint/once/30-adsp-ext.ps1`
   - Append line 1 of `adsp-hive.txt` (`ADSPRestartEnabled 0`) to `tools/maint/hive-pending.txt`.
   - Run `tools/maint/cycle.sh maint pclink maint`. That is a push, then a normal Wi-Fi boot that runs the once script, then a read-back.
   - Check in the read-back: the status shows `qcsubsys_ext_adsp7280.inf` published as oemNN, version 1.0.….4401, and `ADSPRestartEnabled` is in the hive.
2. **ADSP boot:** `tools/maint/cycle.sh adsp-pclink maint`. RuanBoot needs `reboot.flag` 1 so that it returns to fastboot; queue it as for the Wi-Fi cycles.
3. **Read-back:** `grep -E '^(adsp|adsp-smmu|wpss)' ` the RAM log (USB log window, or `C:\ProgramData\ruan\boot.log` if it is copied). Also check `status/<time>.txt`.
4. Once QCOM0A1B has enumerated, take its Class instance from the status (`Control\Class\{4d36e97d…}\00NN`). Fill it into line 2 of `adsp-hive.txt` and queue it as a backup; the INF already sets the list empty.

## Pass signs
- `adsp: chip id … -> adsp|adsp2`, `adsp[2] lcx/lmx vote rc 0`, init_image / mem_setup / auth_and_reset OK.
- `slave-kernel` bit1 within 12 s, then `adsp: stage1 AdspBootRun = loaded`.
- GLINK lpass FIFO 480 non-zero.
- `adsp-smmu: stream 1801 … ok`.
- Wi-Fi still works, because the WPSS lines are unchanged.
- Windows status:
  - QCOM0A1B ADSP device is OK (not code 10/31);
  - qcsubsys shows the image loaded in UEFI, with no reload;
  - QCOM0427 ABD and QCOM0A8E PMGK (if qcpmicglink is installed) are present;
  - GLINK lpass channels are open (`PMIC_RTR_ADSP_APPS` if the qcpmicglink client binds);
  - Windows stays up for 5 minutes or more with no reset.
- On a PD charger, RuanBattStatus shows `icl`/`ibat`. On the powered dock, the hub may enumerate (adsp-route.md A2).

## Rollback
- Boot `out/uefi-pclink.img`, the last device-proven Wi-Fi image; the ADSP stays off.
- The staged ext INF is harmless without the node. To remove it, run `pnputil /delete-driver oemNN.inf` from a once script.
- After any ADSP boot, power off fully before other tests: a warm reset may not stop the ADSP.

## Risks and unknowns
- **Charging depends on the ADSP once ChargerPD is up.** An ADSP crash or restart stops charging until a cold boot. Restarts are off (hive and INF), but this is unproven for the ADSP.
- No PILProxyDxe proxy votes: only our lcx/lmx vote. Whether the ADSP reaches ready without SMP2P item 429 is unknown.
- An SMC that hangs inside TZ, or an ADSP watchdog bite, cannot be timed out from UEFI. A failed ADSP adds up to 12 s to the boot.
- Not checked on a device:
  - whether the ADSP mdt is relocatable (assumed, since Android loads it at 0x9A200000; a fixed image fails before any SMC);
  - whether qcsubsys accepts an ext INF with no ImagePath;
  - whether `,""` writes an empty multi-sz.
- In the ADSP run, the SMC and GIC log lines still start with `wpss:`. The surrounding `adsp[4x]` lines show which run they belong to.

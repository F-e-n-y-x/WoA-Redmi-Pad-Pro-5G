# 5G / 4G Cellular Modem (MPSS / X62 / IPA v5.2) — Checkpoint 2026-12-07 03:47 IST

## Current Tablet State (at Stop)
- **OS running:** Windows 11 ARM64 (`192.168.11.161`, SSH `ruan`/`ruan`), booted via `fastboot -s <redacted> boot /tmp/uefi-mpss2.img` from USB host `potter` (`192.168.11.17`, `root`/(password: ask the user)). Nothing flashed to UFS; `boot_a` untouched.
- **Display fixed:** Black screen resolved — `DisableAutoAcpiPostDeivce` set to `0`, `Services\ruanwddm` `Start` set to `4` (disabled), and `DSDT_MPSS.aml` omits `RUAN0016`, so `Microsoft Basic Display Driver` (`ROOT\BasicDisplay\0000`, `BasicDisplay` + `BasicRender`) is `STATE: 4 RUNNING` on UEFI GOP.
- **USB fetch note (`potter`):** Added `/etc/modprobe.d/ruan-usb.conf` (`options usb_storage quirks=05c6:f000:i`) and `/sys/module/usb_storage/parameters/quirks` on `potter` so Linux does not stall `RuanTest` `05c6:f000` MSD transfers; `/tmp/ruan-fetch-libusb.py` reads logs cleanly over `libusb-1.0.so.0`.
- **Existing subsystems unaffected:** WPSS (`ACPI\QCOM0AE2`) and ADSP (`ACPI\QCOM0A1B`) both remain `Started`.

---

## Completed Milestones & Artifacts

### Step R1 (`done`): Static RE of `qcipa7280.sys` <-> `IPAB\QCOM0AD7`
- **Spec written:** [`research/modem-ipab-if.md`](file:///DATA/tower/Projects/Redmi%20Pad%20Pro%205G/windows/research/modem-ipab-if.md).
- **Finding:** `qcmbbnetadapter7280.sys` and `qcmbbnetadapterfilter7280.sys` never touch IPA/GSI MMIO directly. Cross-driver contract is:
  - `IF1` `{b38290e5-3cd0-4f9d-9937-f5fe2b44d47a}` (`Size 0x48`, Ver `1`)
  - `IF2` `{7aa6bb80-923e-4a2b-b2a6-972e83bc0021}` (`Size 0xb0`, Ver `1`, 18 slots `+0x20..+0xa8`; `filter` invokes 11 slots)
  - Internal IOCTL `0x00032800` (40 B Selective Suspend idle/wake request)
  - External QCCI dependency on `qcipcrouter7280.sys` interface `{80932dc7-7f69-4040-9312-f9997d587c76}` + optional `\Device\AMSSStats` IOCTL `0x9ca32c00`.
- **Decision:** Two-step `Outcome A` -> `M4a` clean MIT stub bus driver `ruanipab.sys` for cellular control plane, then `M4b` SM7435 IPA v5.2 + GSI v2.11 packet data engine behind the same `IF2` (or `M4b-alt` `NetAdapterCx` + QMI).

### Gate G0 (`done`): Read-Only EFS Backup Verification
- Verified `sha256sum -c SHA256SUMS` (`OK` on all 5 files: `fsc.img`, `fsg.img`, `modemst1.img`, `modemst2.img`, `persist.img`) in both `/DATA/tank/ruan-win/backup/20261203/efs` and `/DATA/blue/ruan-win-backup/20261203/efs`.

### Step M1 (`done`): UEFI MPSS PIL Probe (`out/uefi-mpss1.img`) — **PASS (36 ms)**
- **UEFI tree:** `/DATA/tank/ruan-win/uefi-mpss/` (isolated clone of `uefi-ucsi/`, `RuanTest/` in [`WifiWpss.c`](file:///DATA/tank/ruan-win/uefi-mpss/Platforms/Xiaomi/ruanPkg/Applications/RuanTest/WifiWpss.c), [`WifiWpss.h`](file:///DATA/tank/ruan-win/uefi-mpss/Platforms/Xiaomi/ruanPkg/Applications/RuanTest/WifiWpss.h), [`RuanTest.c`](file:///DATA/tank/ruan-win/uefi-mpss/Platforms/Xiaomi/ruanPkg/Applications/RuanTest/RuanTest.c)).
- **DT/ELF findings applied:**
  - Stock `modem.mdt` + `.bNN` (`31` phdrs, `hash #30`, relocatable `1`) spans `0x8BC00000..0x9A200000` (`0x0E600000` = 230 MiB), matching `ruan-live.dts` `mpss_region@8bc00000` (not `uefipil.cfg`'s oversized `0x13200000`).
  - DT voltage rails for `remoteproc-mss@04080000` are **`cx.lvl`** (`384`) and **`mss.lvl`** (`384`, `init-voltage-level = 0x10`, NOT `mx.lvl`!).
  - MPSS requires Apps outbound SMEM SMP2P item **`428`** (`"master-kernel"`) + IPCC `((2U << 16) | 2)` (`0x20002`) before PAS/during wait — without `428`, inbound `435` stayed at `entries 0` (`rc -400`); with `428`, item `435` transitioned cleanly: `t+25 ms handover (0x4)` -> **`t+31 ms slave-kernel 0x6 (fatal 0 ready 1 handover 1)`**, GLINK items `478/479/480` present with `CMD_VERSION` waiting in RX FIFO, zero crash (`item 626`).
- **Archived log:** `/DATA/tank/ruan-win/out/mpss-logs/m1-log.txt`.

### Step M2 (`in_progress`): Windows AMSS & QRTR Services
- **What is built & working:**
  - `DSDT_MPSS.aml` compiled with `iasl` (0 errors/warnings) adding `Device (AMSS)` (`_HID "QCOM0A1C"`, `Alias (PSUB, _SUB)` -> `IDP07280`, `_STA 0x0F`, IRQ `0x128`) and `Device (IPAB)` (`_HID "RUAN0AD7"`, `_DEP { IPC0 }`, `_STA 0x0F`) into `/DATA/tank/ruan-win/uefi-mpss/Silicium-ACPI/Platforms/Xiaomi/ruan/AcpiTablesMPSS.inf` and `/DATA/tank/ruan-win/out/uefi-mpss2.img` (`RUAN_MPSS_BOOT = 2`).
  - [`drivers/modem-m2/build-m2.sh`](file:///DATA/tower/Projects/Redmi%20Pad%20Pro%205G/windows/drivers/modem-m2/build-m2.sh) built & test-signed `/DATA/tank/ruan-win/modem/m2/{qcsubsys_ext_mpss7280,qcpilext7280}` (no `qcmpss7280.mbn`, `ruan` stock `modemr.jsn`, `UefiLoadedSubsysDetectionStatus=0`, `SubsysUefiLoadedImageAction=1`, `UefiLoadedImageTZProcID=4`, `DynamicallyObtainedImageConfig=1`, `MODEM 0x8BC00000/0xE600000`) and installed on tablet (`oem63.inf`, `oem64.inf`).
  - User-mode lookup tool `C:\ruan\m2\qrtr_probe.exe` (`/DATA/tank/ruan-win/modem/m2/qrtr_probe.exe`, built from `qsocketipcrum.dll` `qsocket(27,2,0)` + `ipcr_find_name`) runs cleanly on the tablet (`qsocket(27,2,0) = 1`; currently returns `-4` for modem services until `AMSS` finishes `AddDevice`/`StartDevice` and `qcipcrouter` opens GLINK to `mpss`).
- **Exact Blocker Next to Fix in M2:**
  - `ACPI\QCOM0A1C\2&daba3ff&0` fails `AddDevice` with **Code 31 (`CM_PROB_FAILED_ADD`), `Problem Status: 0xC000003B` (`STATUS_OBJECT_PATH_SYNTAX_BAD`)**.
  - **Root cause found just before stop** (see [`drivers/wifi-e2/patch-subsys.py`](file:///DATA/tower/Projects/Redmi%20Pad%20Pro%205G/windows/drivers/wifi-e2/patch-subsys.py)): `patch-subsys.py` patched the `RWPS.bin`/`RADS.bin` PEP `{55BECA03-...}` push at `0xBA7E4` (`0x1400BD7E4`) for WPSS/ADSP/CDSP, where missing `PEP0` yields an empty interface string `IoGetDeviceObjectPointer("") = 0xC000003B`. `AMSS` (`QCOM0A1C`) likely executes a separate PEP/resource push call in `qcsubsys7280.sys` `AMSS AddDevice` (using `RAMS.bin`) — inspect `0x1400BD7E4` / other callers of `0x14000D3C0` in `qcsubsys7280.sys`, patch that call too (or bump `qcsubsys7280.inf` version `2.0.4056.4403` and reinstall on tablet), then re-test `ACPI\QCOM0A1C` and `C:\ruan\m2\qrtr_probe.exe`.

### Pre-Built Ahead (Ready for M4a / Next Steps)
- **Clean MIT `ruanipab.sys` (`M4a` bus driver):**
  - Source & INF in [`drivers/ruanipab/`](file:///DATA/tower/Projects/Redmi%20Pad%20Pro%205G/windows/drivers/ruanipab/ruanipab.c) (`ruanipab.inf`, `build.sh`).
  - Compiled (`/WX`, 0 warnings) and Authenticode test-signed in `windows/drivers/ruanipab/out/`: creates `IPAB\QCOM0AD7` child PDO, exposes `IF1`, all 18 `IF2` slots, and manual-queue cancel-safe Internal IOCTL `0x00032800` handler.
- **M3 analysis started (not built/installed yet — still gated on explicit user OK for EFS writes):**
  - `qcremotefs7280.sys` scans `\Device\Harddisk%u\Partition0` GPT (`"EFI PART"`) looking for `/boot/modem_fsg`, `/boot/modem_fs1`, `/boot/modem_fs2`, `/boot/modem_fsc` and uses QCSI over `qcipcrouter` (`{80932dc7-...}`).
  - `lisa-DSDT.dsl` `Device (RFS0)` (`QCOM0A15`) needs 3 `Memory32Fixed` regions (`RMTB`, `RFMB`, `RFAB`; `ruan-live.dts` `qcom,rmtfs_sharedmem@0` size `0x800000`) — inspect `qcremotefs7280.sys` `EvtPrepareHardware` before building M3 ACPI/driver package, and do NOT install M3 without checking `Online`/`Offline` UFS LUN5 safety & user OK for EFS writes.

---

## 2026-12-07 21:50 — Claude (agy out of quota): MPSS crash root cause found — TABLET IN USE BY CLAUDE until ~22:30

**agy: do not reboot/flash/install on the tablet until Claude reports back (user decision: Claude runs this sprint).**

Verified on the tablet (logs: `logs/modem-crash-*.txt`):
- MPSS boots (ruanipab PAS 4 x0=0, SMP2P 435 0x0 -> 0x6, GLINK handshake 88/88 40/40), then goes **fatal**: 435 = 0x107
  (bit0 fatal per `ruan-live.dts` modem node: fatal=0, ready=1, handover=2, stop-ack=3, shutdown-ack=7).
  GLINK then frozen at tx 2536/0, rx 0/1552 (apps side reset), no DMS/NAS/WMS/UIM on QRTR (`tools/modem/qmi_probe.exe`),
  IPAB\QCOM0AD7 Code 43. Deterministic: same on two boots.
- Crash reason (SMEM **421** in the global partition, as Linux `qcom_q6v5_pas` reads it; ruanipab <=1.0.0.5 read 626 = empty):
  `modem_ac.c:281:Access Control Error: Could not protect the region specified:Start:9f000000 End:9f800000, PID:1`
- 0x9F000000/8 MiB = our ACPI `RFS0` RMTB (rmtfs shared buffer). Android (`msm_sharedmem.ko` from ruan vendor_dlkm,
  `setup_shared_ram_perms`, client-id 1) calls `hyp_assign_phys(buf, 8M, {HLOS 3}, {3, MSS_MSA 15}, {RW 6, RW 6})`
  first. Nobody does that on Windows (lisa's stock UEFI fills RMTB placeholders itself; qcremotefs has no SCM path).
- The Windows restart hang = bugcheck 0xA0 (0xF0, ...) at shutdown (minidumps 19:17, 21:22).

Fix in progress: **ruanipab 1.0.0.7** calls SCM MP_ASSIGN (0x42000C16, arginfo 0x1117, Linux qcom_scm_assign_mem layout)
for 0x9F000000/0x800000 right before PAS; result in registry `RmtfsAssignX0/X1`. Expected: X0=X1=0, 435 stays 0x6,
QMI services appear. If the assign is rejected: check SHM-bridge requirement / take Android's real rmtfs address.

### 2026-12-07 22:05 — rmtfs assign WORKS; modem up, QMI answers; next blocker = TFTP root (Claude)
- ruanipab 1.0.0.7: `RmtfsAssignX0/X1 = 0/0`, SMP2P 435 stays 0x6 (no fatal), GLINK moving, **76 QRTR endpoints**,
  DMS/NAS/WMS/UIM on node 0. `qmi_probe`: firmware `MPSS.DE.3.1.1.c1-00021-NETRANI_GENALL_PACK-1.79677.74`,
  **SIM present, USIM app READY** (UIM card status), NAS not registered, **DMS operating mode 3 = OFFLINE**;
  `Set Operating Mode ONLINE` -> QMI error 0x3C INVALID_TRANSITION (logs/modem-assign-*, modem-online-*).
- QcTftpKmdf (TFTP svc 0x1000 on node 1, 12 instances) serves `%SystemRoot%\System32\DriverData\Qualcomm\TFTP\rfs\msm\mpss\...`
  but that folder did not exist -> modem got no MCFG/modem_pr files (inferred cause of OFFLINE).
- Staged Android's layout (`/vendor/rfs/msm/mpss`: readonly/firmware -> modem partition): `modem_pr` from stock NON-HLOS
  (same MPSS build) at /DATA/tank/ruan-win/modem/tftp-root, installed by `tools/modem/tftp-install.ps1`; test = `tftp-cycle4.sh`.
- Privacy: qmi_probe hides UIM TLVs except 0x10/0x11 (ICCID was in TLV 0x17; redacted from logs).

### 2026-12-07 22:20 — TFTP is not the blocker; EFS writes are (Claude)
- tftp-cycle4: modem_pr in place (485 files) but **no file accessed** after boot (last-access tracking on), readwrite empty;
  Android logcat on the same tablet shows only 2 tiny TFTP WRQs per boot -> TFTP not the cause of OFFLINE.
- Android `rmt_storage` (dmesg, same tablet): opens /boot/modem_fs1+fs2 at 16.0 s, reads them, then **writes full 8 MiB
  EFS 4x** (modemst2/modemst1 alternating, 17.2-18.3 s). On Windows Disk 5 is IsReadOnly=True -> those writes fail ->
  inferred cause of DMS mode OFFLINE (Set Online -> INVALID_TRANSITION).
- **Fresh EFS backup 2026-12-07 22:14** (Android, root dd): /DATA/tank/ruan-win/backup/20261207/efs + /DATA/blue/ruan-win-backup/20261207/efs,
  sha256 OK both; fsg/fsc identical to 12-03, modemst1/2 newer. NEVER commit/publish these.
- **Next (needs user OK — EFS write gate):** `Set-Disk -Number 5 -IsReadOnly $false` on Windows, reboot via uefi-mpss4,
  re-run qmi_probe (+online). Restore if needed: from Android root, dd the 20261207 images back to modemst1/modemst2.
- Tablet is in Android now (22:14).

### 2026-12-07 22:50 — EFS disk keeps reverting to read-only; deferred MPSS boot (Claude)
- User OK'd EFS writes (22:2x). `Set-Disk 5 -IsReadOnly $false` works at runtime, but on every boot partmgr
  re-sets `Enum\...\Partmgr\Attributes = 2` (read-only) — SanPolicy = 3 (OfflineAll); flushing the hive did not help.
  Two boots with the modem started early (D0Entry) => EFS still read-only => DMS mode OFFLINE.
- ruanipab **1.0.0.8**: `Services\ruanipab\Parameters\DeferMpssBoot = 1` skips the D0Entry boot; new IOCTL 0x803
  (`tools/modem/ruan_mpss_boot.exe`) boots MPSS. Startup task `RuanMpssBoot` (SYSTEM) runs `mpss-start.ps1`:
  find modemst1 disk by GPT type, make it writable, then boot MPSS; log C:\ruan\mpss-start.log. Rollback: DeferMpssBoot = 0.

### 2026-12-07 23:20 — real blocker: NO PLATFORM (hw) MBN; loaded DSDS hw MBN via PDC (Claude)
- Deferred boot works (1.0.0.8 + RuanMpssBoot task: EFS disk writable 1 s before MPSS boot). Modem now **writes EFS**
  (modemst1/2 hashes changed vs the 22:14 backup; fsg unchanged) — but still DMS OFFLINE => EFS was not the cause.
- Modem never contacts the Windows TFTP server (nothing written under DriverData\Qualcomm; Android does 2 WRQs/boot).
- `qmi_probe pdc`: PLATFORM configs = **0**, Get Selected = error 16 NOT_PROVISIONED; SOFTWARE = 25 configs, 1 active.
  => modem has no hardware/RF config (Android presumably autoselects it from modem_pr/mcfg over TFTP).
- `qmi_probe pdcload` (like qmicli --pdc-load-config but type PLATFORM, id = SHA-1, 0x400 chunks): loaded
  `mcfg_hw/generic/common/Netrani/STANDALONE/LA/DSDS/mcfg_hw.mbn` (27648 B, sha1 c0ed7863...; ruan is dsds per vendor
  build.prop) -> listed, **Pending**; Activate accepted (indication timed out). Needs modem restart: `tools/modem/mpss-cycle9.sh`.

### 2026-12-07 23:45 — hw MBN active, still OFFLINE; RF not configured under Windows only (Claude) — RESUME HERE
- After restart: PDC platform config **active** (c0ed7863 DSDS), modem healthy, but DMS still OFFLINE / Set Online 0x3C.
- `qmi_probe caps` (logs/modem-caps-*): DMS Get Capabilities radio-interface list **empty**, max rates 0; DMS Get Band
  Capabilities **all zero**; NAS RF Band Info = InformationUnavailable => **modem sees no RF hardware** under Windows.
- **Android on the same tablet right after (airplane off): Airtel IN_SERVICE LTE, RSRP -109 dBm** => RF hw, EFS (written by
  Windows tonight) and configs are fine; the gap is in how Windows/our UEFI brings the modem up.
- Ruled out (verified): rmtfs buffer assign (fixed, 1.0.0.7), EFS read-only (fixed via deferred boot, modem writes EFS),
  missing platform MBN (loaded+active), AOSS QMP load_state (UEFI mpss preload sends it), TFTP files missing.
- Open lead (verified difference): Android's modem talks TFTP every boot (persist rfs/msm/mpss/server_check.txt written
  today); on Windows the modem never contacts QcTftpKmdf (svc 0x1000 inst 1..12 on node 1). Next: QRTR lookup on Android
  (small AF_QIPCRTR tool) to compare the TFTP/servreg/pd-mapper services the modem sees; compare Android dmesg/logcat
  around 14.3 s (modem boot) for HLOS-side steps we skip.
- Tablet: in Android, airplane mode restored ON. Windows side unchanged (ruanipab 1.0.0.8, DeferMpssBoot=1, RuanMpssBoot task).

### 2026-12-07 23:50 — Android vs Windows QRTR diff; ruanipab 1.0.0.9 = AOSS QMP load_state before PAS (Claude)
- `tools/modem/qrtr_list_linux` (static arm64; on Android needs `magiskpolicy --live "allow magisk magisk qipcrtr_socket *"`,
  run via su script) -> logs/android-qrtr-20261207.txt (134 endpoints).
- Modem-side services on Android but NOT on Windows (inst 0, so a real gap): IMS 0x12, IMSA 0x21, 0x1001 (v1,v3), 0xffe4.
  Apps-side services Android offers but Windows does not: 0x28 IMSRTP, 0x31, 0x35(inst16), 0x1001 (many), 0x138c, 0x1391,
  0x302, 0x41d, 0x423, 0x42e. Windows apps side: only 0x0e rmtfs, 0x18, 0x34, 0x40 servreg-loc, 0x1000 TFTP x12.
- No modem DTB on ruan (memory-region 0x159 = linux,cma). Android boots MPSS at 14.3 s after rmt_storage/tftp_server start.
- ruanipab 1.0.0.9: sends `{class: image, res: load_state, name: modem, val: on}` via AOSS QMP right before rmtfs assign + PAS
  (registry QmpModemRc: 0 = taken). Test: tools/modem/qmp-cycle10.sh.

### 2026-12-08 00:10 — Android twin proves config is identical; IPA SMP2P handshake is the lead (Claude)
- 1.0.0.9 QMP load_state: `QmpModemRc = 0` (AOP took it) but radio still absent -> not the cause.
- `tools/modem/qmi_linux` on Android (needs `supolicy --live "allow magisk magisk qipcrtr_socket *"`; magiskpolicy failed
  this boot): Android modem **ONLINE**, 4 radio interfaces, band caps non-zero, PDC platform active **c0ed7863 = same as
  Windows**. => configs/EFS identical; the difference is the HLOS bring-up (logs/android-qmi-20261208.txt).
- ruan DT smp2p-modem has an "ipa" entry each way; SMEM 435 has 2 entries (slave-kernel + ipa) but our 428 had only
  master-kernel. Linux ipa_smp2p.c: "The modem will poll the valid bit until it is set" — nobody set it on Windows.
- ruanipab **1.0.0.10**: adds outbound "ipa" = 0x1 (valid, IPA power off) to SMEM 428 + IPCC kick before PAS
  (registry IpaSmp2pRc: 0x2N = added as entry N, 0x1N = existed). Test: tools/modem/ipa-cycle11.sh.
- Android: SIM1 READY/IN_SERVICE, airplane mode left OFF (user wants it off).

### 2026-12-08 00:40 — HANDOVER: windows/handover-2026-12-08-modem/HANDOVER.md (full state, ruled-out list, leads, tools, pitfalls)
- Extra fact: DMS Get IDs returns a 15-char IMEI field on Windows (value not printed) => NV/EFS readable.

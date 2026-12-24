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

### 2026-12-09 17:30 — ROOT CAUSE of "no RF / OFFLINE": the modem needs the HLOS TFTP server (Claude) — VERIFIED on Android
- Android oracle (same tablet; RIL stopped, MPSS restarted via `/sys/class/remoteproc/remoteproc2/state`):
  - RIL + ~40 vendor daemons stopped (ims, data, per_mgr, sensors, thermal, time, loc, diag…; kept qrtr-ns, rmt_storage,
    tftp_server, pd_mapper): modem still has 4 radio interfaces + non-zero band caps -> no Android daemon is needed for RF.
  - **Only `vendor.tftp_server` stopped: modem comes up DMS mode 3 OFFLINE, radio list 0, band caps all 0 — exactly the
    Windows symptom.** Restored after (tftp_server + modem + RIL restarted).
- Likely payload (inferred): `modem_pr/so/*.mbn` (19 files named like RF-card ids 900_0_0 … 971_0_3, 1011_0) and
  `modem_pr/sarnv/N83U_*` (N83U = ruan), fetched by the modem over TFTP at boot. Android persist shows the modem writes
  `rfs/msm/mpss/server_check.txt` + `00029619`/`00030007` there every boot.
- On Windows the modem never reaches QcTftpKmdf (no file accessed, nothing written under DriverData\Qualcomm).
  Next: `tools/modem/tftp_probe.exe` = act as the modem (RRQ to each Windows TFTP instance) to see mapping/errors; then fix
  QcTftpKmdf config or replace it with a user-mode TFTP server on qsocket (tqftpserv-style) that serves modem_pr.

### 2026-12-09 17:50 — TFTP server works; files were in the wrong folder (Claude) — VERIFIED
- `tftp_probe.exe` (acts as the modem, RRQ over QRTR svc 0x1000): QcTftpKmdf answers all 12 instances, but returned
  ENOENT for everything while the tree was in `C:\Windows\System32\DriverData\Qualcomm\TFTP` (my 12-07 staging).
- QcTftpKmdf's root `\DriverData\Qualcomm\TFTP\` = **`C:\Windows\System32\drivers\DriverData\Qualcomm\TFTP`**. After copying
  the tree there: instance 1 (port 4) serves `/readonly/firmware/image/modem_pr/so/900_0_0.mbn` (OACK tsize 505396) and
  `mbn_hw.txt`; `/readonly/x` maps to `rfs\msm\mpss\readonly\x` => **instance 1 = msm/mpss**. Instances 2..12: other prefixes.
- So the modem did reach TFTP before, got ENOENT for its RF modules and stayed OFFLINE. Fix test: `tools/modem/tftp-fix-cycle.sh`.
- `tools/modem/tftp-install.ps1` now installs to the right folder.

### 2026-12-09 18:36 — MODEM ONLINE ON WINDOWS (Claude) — VERIFIED
- With the TFTP tree in `System32\drivers\DriverData\Qualcomm\TFTP`, after a fresh boot: **DMS mode 0 = ONLINE** (by itself),
  DMS caps 4 radio interfaces `04 04 05 08 0a`, band caps `80 01 e8 0c 00 00 02 00` (identical to Android), NAS RF band info
  answers (logs/modem-tftpfix-*.txt).
- Then MPSS went fatal (0x107): `ipa_sio.c:2854: IPA Assert: ipa_ipfltr.init_done == TRUE failed: Init message from A7 not
  yet received, failing SIO config`. = data-port setup without the apps IPA driver's QMI init (Linux `ipa_qmi.c`, host
  service 0x31 — the 0x31 Android offers and Windows doesn't). Likely trigger: Windows' cellular net adapter (qcmbb) once online.
- Mitigation under test: `pnputil /disable-device "IPAB\QCOM0AD7\3&43A47A1&0&0"` (no data path; QMI only).
  Test: tools/modem/online-cycle.sh (watches mode/registration/signal/crash 2 min).
- Real data later needs an IPA v5.2 driver or at least the IPA QMI init handshake (ipa_qmi.c: init_modem_driver).

### 2026-12-09 19:20 — REGISTERED ON THE NETWORK ON WINDOWS (Claude) — VERIFIED
- With the cellular net adapter disabled (no IPA data-port setup), the modem stays healthy (435 = 0x6 for 2+ min, no crash).
- NAS Serving System over 2 min (Airtel SIM; decoded with libqmi enums): t+20 **REGISTERED, CS+PS attached, 3GPP, LTE,
  −92 dBm**; t+40 searching; t+60/80 **REGISTRATION DENIED** (LTE, −74/−71 dBm); t+100 REGISTERED, PS attached, **5G NR**.
  => radio + SIM + network work; registration flaps (next: read reject cause from NAS System Info / indications).
- IP: Windows Wi-Fi IP changes on reconnect; scripts now resolve `RUAN-PAD.local` (mDNS). Don't toggle Wi-Fi off in Windows:
  the WCN6750 adapter disappears until reboot.

### 2026-12-09 19:30 — STABLE 5G NR REGISTRATION ON WINDOWS (Claude) — VERIFIED
- `qmi_probe sysinfo` (decodes NAS System Info, no cell/location ids): before = LTE LIMITED service on forbidden PLMN 404-11
  (not the SIM's home), voice support 0 -> registration flapped (voice-centric UE without IMS drops LTE, inferred).
- `qmi_probe datacentric` (NAS 0x0033 usage=2, change duration=power cycle): SUCCESS, but read-back still usage 1.
- From then on: **NR5G service AVAILABLE (2/2) for 60 s**, and 3 Serving System reads 15 s apart: **REGISTERED, PS attached,
  radio 5G NR** (CS detached: no voice without IMS). Logs: modem-sysinfo-*, modem-datacentric-*.
- Status now: radio ✅, SIM ✅, network registration ✅ (5G NR SA, data attach on the network side); calls ❌ (need IMS),
  data to Windows ❌ (needs IPA driver + IPA QMI init; cellular net adapter disabled to avoid the ipa_sio assert),
  SMS: next (WMS over QMI).

### 2026-12-09 19:50 — SMS/voice need IMS on Jio (Claude)
- SIM in the tablet is **Jio** (5G NR SA registration above = Jio). `qmi_probe sms` (WMS event report armed: SUCCESS) saw no
  MT SMS while the user sent 2 SMS and called; caller heard "switched off". Jio is VoLTE/VoNR-only: voice + SMS go over IMS,
  and the modem's IMS services (0x12 IMS, 0x21 IMSA) are not up on Windows (inferred cause).
- Options: Airtel SIM (2G/CSFB + SMS over SGs, no IMS needed) to prove SMS/calls; or bring up the modem IMS stack (next task).
- Tools: `qmi_probe sms [s]` (arms WMS new-MT events, raw-reads the PDU, prints to stdout only) + `tools/modem/sms_decode.py`
  (SMS-DELIVER decoder, GSM7/UCS2, self-tested on the 3GPP example PDU). Never log message contents.

### 2026-12-09 21:05 — Airtel (dual SIM) => IPA assert; IPA is now the gate (Claude) — VERIFIED
- SIM1 Airtel + SIM2 Jio: UIM slot status: phys 1 ACTIVE (logical 1), phys 2 present but INACTIVE; UIM config
  **automatic selection = 0** => no subscription until the host provisions (Android RIL does it). `qmi_probe provision`
  (UIM Change Provisioning Session, card 1 -> primary GW) = SUCCESS.
- Every time Airtel is activated the modem asserts within 20 s .. 3 min: `ipa_sio.c:2854 IPA Assert: ipa_ipfltr.init_done ==
  TRUE failed: Init message from A7 not yet received, failing SIO config` — also with NAS SSP CS-only + GSM/UMTS applied right
  after activation (`provision cs`; read-back 0x0C / domain 0 confirmed). Jio-only (auto-provisioned at boot) ran 10+ min with
  no assert. => the modem's data-port (SIO) setup needs the AP IPA QMI handshake (Linux ipa_qmi.c INIT_DRIVER, host svc 0x31).
- CS-only on Airtel found no 2G/3G network in 3 min (Airtel 3G is shut down in India; 2G weak here?).
- Tools added: qmi_probe slots|uimcfg|provision [cs]|csonly|msisdn|smsraw <pdu>; sms_decode.py encode_submit (self-tested).
- Next: IPA v5.2 bring-up (AP side init + QMI handshake), the prerequisite for Airtel, SMS and mobile data.

### 2026-12-09 21:20 — IPA QMI handshake step 1 works (Claude) — VERIFIED
- `qmi_probe ipasvc` (task RuanIpaA0, `tools/modem/ipa-a0.sh/.ps1`): published the AP IPA QMI service (svc 0x31, qbind
  instance 0x101 = rc 0) BEFORE booting the modem. Result: the modem (node 0 port 37) sent **IPA INDICATION_REGISTER (msg 0x20,
  txn 1, len 4)** to our Windows service; we answered success; modem stayed healthy (SMP2P 435 = 0x6). Log: modem-ipa-a0-*.
- Caveat: lookups for 0x31 inst 0x201/0x101/0x001 all resolved to our own node 1 server; the modem's own 0x31 (instance 2)
  still needs a separate check.
- Next (research/ipa-v52-bringup.md milestone a): IPA clock/interconnect vote + base read (a1, UEFI), GSI firmware (PAS 15),
  SRAM tables, then INIT_DRIVER 0x21 / INIT_COMPLETE 0x22.

### 2026-12-09 21:40 — IPA SRAM base M = 0 (Claude) — VERIFIED on Android
- Android debugfs (`/sys/kernel/debug/ipa/gen_reg`, root): IPA_VERSION 0x4a, IPA_COMP_HW_VERSION 0x50020000 (v5.2),
  IPA_SHARED_MEM_RESTRICTED 0x0, IPA_SHARED_MEM_SIZE 0x880 (x8 = 0x4400 B SRAM) => **M = 0**, upstream v5.2 layout fits.
  This replaces plan step a1-0's register read for M. The IPA ipc_logging buffer is too small to keep the boot-time
  INIT_MODEM_DRIVER message (flooded by header ops within seconds).
- Next test (ipa-a1.sh): INIT_DRIVER (M = 0, upstream v5.2 offsets) + INIT_COMPLETE from Windows, then activate Airtel.

### 2026-12-09 22:10 — INIT_DRIVER from Windows passes the "A7 init" gate; next gate = real GSI (Claude) — VERIFIED
- `ipa-a1.ps1` (one-shot task): ipasvc published 0x31/0x101, modem sent INDICATION_REGISTER, we answered, then sent
  INIT_DRIVER (0x21, M = 0, upstream v5.2 offsets, 18 TLVs, 158 B) to the modem's server (node 0 port 33) and the
  INIT_COMPLETE ind. No INIT_DRIVER response within 20 s; the modem then asserted at once (before any Airtel activation):
  `ipa_hal.c:8206 IPA Assert: GSI_STATUS_SUCCESS == errval failed: Failed to initialize GSI channel: CHID 1 IPA EPID 8 errval 5`
  Log: logs/modem-ipa-a1-*.
- Meaning: the ipa_sio "Init message from A7" check is passed by INIT_DRIVER; the modem then programs its own GSI
  channels, which fails because IPA/GSI is not powered or has no firmware under Windows (no PAS 15, no IPA clock vote).
  => plan a1-0 (IP0 clock + ICC vote) and a1-1 (PAS 15 ipa_fws, GSI_STATUS.ENABLED) are now required, not optional.
- Side effect (found 22:15): a normal Windows boot with RuanMpssBoot (no ipasvc) now hits the old ipa_sio assert without
  any host provisioning. Likely the earlier Airtel provisioning (UIM Change Provisioning Session) persisted, so Airtel
  auto-activates at boot [I]. Workaround: remove the Airtel SIM (Jio only ran 10+ min without assert) or deactivate it.
- Also: a scheduled task created right before a fast reset is lost (registry not flushed); create tasks, then flush
  again or run them with `schtasks /run` in the same boot.

# Modem (MPSS, 4G/5G) on Windows — handover 2026-12-08 00:35

For: agy or any agent taking over the modem track. Written by Claude after a sprint on 2026-12-07 21:00 → 2026-12-08 00:35.
Earlier context: `windows/MODEM-STATE.md` (agy's M1/M2 + all dated Claude sections), `windows/research/modem-5g.md`,
`windows/research/modem-ipab-if.md`.
Every claim below is marked **[V]** verified on the tablet / in a file, or **[I]** inferred.

## 0. Summary in 10 lines

1. The modem (MPSS) now boots on Windows and stays up. QMI works: DMS/NAS/WMS/UIM/PDC answer, 76 QRTR endpoints. **[V]**
2. The crash at boot is fixed. The rmtfs buffer is now hyp-assigned to HLOS+MSS before PAS (`ruanipab` 1.0.0.7). **[V]**
3. The SIM is detected, card PRESENT, USIM app READY (Jio, then Airtel). NV/EFS is readable: DMS Get IDs returns a 15-char IMEI field. **[V]**
4. EFS is written by the modem on Windows. The deferred boot plus the startup task make the EFS disk writable first (1.0.0.8). **[V]**
5. The DSDS platform (hardware) MBN is loaded and **active** via PDC. Android shows the same active ID `c0ed7863…`. **[V]**
6. **Still broken:** the modem stays in **DMS mode 3 = OFFLINE**, and Set ONLINE returns QMI 0x3C INVALID_TRANSITION. **[V]**
7. The reason, from the modem's own answers: **no radio hardware**. Radio-interface list empty, band capabilities all 0, NAS RF band info unavailable. **[V]**
8. Android on the same tablet with the same firmware, EFS and configs is **ONLINE**: 4 radio interfaces, LTE IN_SERVICE (Airtel, RSRP −109 dBm). **[V]**
9. So the gap is how Windows/our UEFI brings the modem up (HLOS-side setup), not config or EFS. Five fixes are ruled out (§4). **[V]**
10. Not started: Windows cellular UI (WWAN/MBB, "Cellular" settings page, 4G/5G selector), SMS and data. Data needs an IPA v5.2 driver, which is months of work. **[V/I]**

## 1. Rules (unchanged, user's)

- **RAM-boot only:** `fastboot boot`. Nothing flashed, no partition changes. Commit only `windows/` paths, never `git add -A`.
- **Never commit or print identifiers:** IMEI, ICCID or EID. `qmi_probe` hides UIM TLVs except 0x10/0x11, and `ids` prints lengths only.
- **EFS backups** (never commit or publish):
  - `/DATA/tank/ruan-win/backup/20261207/efs/` and `/DATA/blue/ruan-win-backup/20261207/efs/`: modemst1/2, fsg, fsc, persist (Android dd 2026-12-07 22:14, sha256 OK in both). Older copy: `…/20261203/efs`.
  - **Restore** from Android root: `dd` the 20261207 `modemst1.img`/`modemst2.img` back to `/dev/block/by-name/modemst1`/`2`. Ask the user first.
- **EFS writes:** the user OK'd them on 2026-12-07 ~22:25.
- **Android airplane mode:** may be toggled for tests (`adb shell cmd connectivity airplane-mode disable`), but **leave it OFF** (user, 2026-12-08).
- **Tablet access:**
  - potter `root@192.168.11.17` (SSH key of user ayush on tower is installed; never write the password).
  - Windows `ruan@192.168.11.161` (pw `ruan`, test account).
  - Fastboot serial `<redacted>`; image `potter:/tmp/uefi-mpss4.img` (= `/DATA/tank/ruan-win/out/uefi-mpss4.img`, sha256 8f129f5f…).

## 2. What is installed on the tablet's Windows (current state)

| Item | State |
|---|---|
| `ruanipab` | **1.0.0.10**, now loaded from `\SystemRoot\System32\drivers\ruanipab.sys` (ImagePath changed 00:30) |
| `HKLM\SYSTEM\CurrentControlSet\Services\ruanipab\Parameters\DeferMpssBoot` | `1` = D0Entry does not boot MPSS |
| Scheduled task `RuanMpssBoot` (onstart, SYSTEM) | `C:\ruan\ipab8\mpss-start.ps1`: finds the modemst1 disk by GPT type, `Set-Disk -IsReadOnly $false`, then `ruan_mpss_boot.exe` (IOCTL 0x803). Log `C:\ruan\mpss-start.log` |
| QcTftpKmdf root | `%SystemRoot%\System32\DriverData\Qualcomm\TFTP\rfs\msm\mpss\readonly\firmware\image\modem_pr` (485 files from stock NON-HLOS, same MPSS build); empty `readwrite/shared/hlos` |
| qcremotefs, QcSOCPartition | installed by agy (oem66/67); EFS disk = Disk 5 (UFS LUN5: modemst1 p2, modemst2 p3, fsg p4, fsc p5) |
| Desktop | **Fast Restart** shortcut (`C:\ruan\fast-restart.ps1`): flush hives + volumes, then fast reset to fastboot |

Rollback: set `DeferMpssBoot = 0` (MPSS boots in D0Entry as before) and/or `schtasks /delete /tn RuanMpssBoot /f`.

### `ruanipab` version history (source `windows/drivers/ruanipab/ruanipab.c`)

| Ver | Change | Result |
|---|---|---|
| 1.0.0.6 | diag IOCTL reads the MPSS crash reason from **SMEM 421, global partition** (Linux `qcom_q6v5_pas`); ≤1.0.0.5 read 626 = always empty | crash text found |
| 1.0.0.7 | **SCM MP_ASSIGN** (0x42000C16, arginfo 0x1117, Linux `qcom_scm_assign_mem` layout) of 0x9F000000/8 MiB {HLOS} → {HLOS RW, MSS_MSA RW} before PAS. Mirrors Android `msm_sharedmem.ko setup_shared_ram_perms` (client-id 1) | **crash fixed** |
| 1.0.0.8 | `DeferMpssBoot` + IOCTL 0x803 `IOCTL_RUAN_BOOT_MPSS` | modem boots after EFS disk made writable |
| 1.0.0.9 | AOSS QMP `{class: image, res: load_state, name: modem, val: on}` right before PAS (port of uefi-mpss `QcomQmp.c`) | `QmpModemRc=0` (AOP took it), no change |
| 1.0.0.10 | outbound SMP2P entry `ipa` = 0x1 (valid, IPA power off) in SMEM 428 + IPCC kick before PAS (Linux `ipa_smp2p.c`: modem polls the valid bit) | `IpaSmp2pRc=0x21` (added), no change |

Registry diag values: driver key under `Control\Class\{4d36e97d…}\00NN`; read with `tools/modem/regv.ps1`.

## 3. Root-cause chain so far (in order found)

1. **Crash.** `modem_ac.c:281: Access Control Error: Could not protect the region … 9f000000-9f800000` **[V]**
   - That region = ACPI `RFS0` RMTB (rmtfs buffer). Android hyp-assigns it first; Windows didn't.
   - Fixed by 1.0.0.7.
2. **OFFLINE, investigated as EFS read-only.** **[V]**
   - SanPolicy=3 (OfflineAll) re-sets `Enum\…\Partmgr\Attributes=2` (read-only) on every boot; a hive flush doesn't help.
   - Android's `rmt_storage` shows the modem reads modem_fs1/fs2 and then **writes EFS 4×** within 2 s of boot.
   - Fixed by the deferred boot + startup task; the modem now writes EFS (modemst1/2 hashes changed vs backup, fsg unchanged).
   - **Did not fix OFFLINE.**
3. **OFFLINE, investigated as no platform MBN.** **[V]**
   - PDC listed 0 platform configs; Get Selected returned error 16 NOT_PROVISIONED.
   - Loaded `mcfg_hw/generic/common/Netrani/STANDALONE/LA/DSDS/mcfg_hw.mbn` (sha1 c0ed7863…; ruan is `persist.radio.multisim.config=dsds`) with `qmi_probe pdcload` → pending → active after restart.
   - **Did not fix OFFLINE.**
   - Note: Android now shows the same platform config active. It may have been absent before only because the modem had not yet run on Android since the platform list was empty — unknown **[I]**.
4. **OFFLINE now, the real symptom.** The modem has no RF: Capabilities radio list 0, band caps 0, RF band info unavailable. **[V]**

## 4. Ruled out (tested, no effect on OFFLINE)

| Hypothesis | Test | Result |
|---|---|---|
| TFTP files missing (`modem_pr/mcfg`) | staged the tree; last-access tracking ON | modem never reads any file; never contacts the Windows TFTP server (nothing written under DriverData\Qualcomm) **[V]** |
| EFS read-only | deferred boot, disk writable before PAS | modem writes EFS, still OFFLINE **[V]** |
| No platform MBN | PDC load + activate DSDS hw MBN | active, still OFFLINE **[V]** |
| AOSS load_state not sent at PAS time | 1.0.0.9 | AOP took it, still OFFLINE **[V]** |
| IPA SMP2P valid bit never set | 1.0.0.10 | entry added, still OFFLINE **[V]** |
| EFS unreadable / no NV | DMS Get IDs | IMEI field present (15) **[V]** |
| Modem DTB missing | ruan DT memory-region 0x159 = `linux,cma`; Android loads no modem_dtb | n/a **[V]** |
| Bad network (Jio) | Airtel inserted; Android gets LTE | radio never even scans on Windows **[V]** |

## 5. Open leads, ranked (next agent: start at 1)

1. **Apps-side QRTR services Android offers that Windows doesn't** (`logs/android-qrtr-20261207.txt` vs `qmi_probe scan`):
   - The list: 0x28 IMSRTP, **0x31**, **0x35 (inst 16)**, **0x1001** (versions 0–196 × inst 0–2), **0x138c**, 0x1391, **0x302**, 0x41d, 0x423, 0x42e.
   - Windows apps side has only 0x0e (rmtfs), 0x18, 0x34, 0x40 (servreg-loc) and 0x1000 (TFTP).
   - The modem may wait for one of them before RF/online, e.g. a Qualcomm HLOS daemon handshake. **[I]**
   - Identify each owner on Android (which `/vendor/bin` daemon publishes it: `ls -l /proc/*/fd` socket inodes, or stop daemons one by one with Android in airplane-off and watch modem state). Then check if the modem goes OFFLINE without it on Android: that's the oracle.
   - Modem-side services missing on Windows (inst 0): IMS 0x12, IMSA 0x21, 0x1001 (v1,v3), 0xffe4. These may be effects, not causes. **[I]**
2. **Boot flow differs from both Linux and Qualcomm Windows.**
   - Our UEFI preloads MPSS (QMP + RPMh + PAS init/mem_setup/segments) and `ruanipab` only does auth_and_reset ~20–60 s later.
   - Linux holds proxy votes (CX/MX levels 0x180, XO, interconnect `rproc_ddr`/`crypto_ddr`) from PAS until the `handover` irq.
   - Qualcomm's `qcsubsys` does a full state machine: `SMP2P_PWR_CLK_RDY`, RPE state, `IMAGE_LOADED_IN_UEFI`… (strings in `qcsubsys7280.sys`).
   - Try (a) proxy votes during PAS from Windows, or (b) let `qcsubsys` run its normal UEFI-loaded path (`modemr.jsn` / registry in `qcsubsys_ext_mpss7280.inf`), or (c) do auth_and_reset in UEFI right after the preload (agy's M1 did, PASS 36 ms — then RF state was never checked).
3. **Hardware state around RF** (rails, clocks, RFFE/GRFC pins): diff TLMM/PMIC registers between Android and Windows after modem boot.
   - Android root cannot `setenforce` or read `/dev/mem`. `supolicy --live` works for socket rules (`magiskpolicy --live` failed this boot).
4. **Windows shutdown hang** (separate but costly):
   - `shutdown /r` hangs 8–30 min, then bugcheck **0xA0 (0xF0, 6, 0xd, thread holding the PnP lock)**. Minidumps in `C:\Windows\Minidump` (120726-12187/12250/12296-01.dmp).
   - Find the driver from the dump (Microsoft symbols) and fix its D3/teardown.
   - Workaround in place: Fast Restart / `ruan_reboot.exe`. Driver updates no longer need a restart: copy to `System32\drivers\ruanipab.sys`, run `flush.ps1`, then fast reset.

## 6. Tools (all in `windows/tools/modem/`)

| Tool | Use |
|---|---|
| `qmi_probe.exe` (src `qmi_probe.c`) | direct QMI over QRTR via `qsocketipcrum.dll` (ABI from disassembly: `qsendto` addr family 27, type 0 = node/port, addrlen ≥ 0x2c). Modes: *(none)* status 7 queries; `scan` all services incl. 0x1000; `online`; `pdc`; `pdcload <mbn> <sha1>`; `caps`; `ids` (lengths only). Copy at `C:\ruan\m2\` |
| `ruan_diag.exe` | `\\.\RuanIpab` diag: SMP2P 428/435, GLINK FIFO ptrs, Crash (626) + **Crash421** |
| `ruan_mpss_boot.exe` | IOCTL 0x803, boot MPSS now |
| `ruan_reboot.exe` | IOCTL 0x802, `HalReturnToFirmware(3)` → fastboot in ~3 s (does NOT flush; run `flush.ps1` first) |
| `regv.ps1`, `prevboot.ps1`, `flush.ps1`, `mpss-start.ps1`, `fast-restart.ps1`, `install-fast-path.ps1`, `tftp-install.ps1` | see headers |
| `qrtr_list_linux`, `qmi_linux` (static arm64) | Android oracles: QRTR service list; DMS caps + PDC. Run via a su script after `supolicy --live "allow magisk magisk qipcrtr_socket *"` |
| `*-cycle*.sh` | the test cycles used (history); newest pattern `ipa-cycle11.sh`. **Do not copy their `shutdown /r` step**; use the fast path |

Key decode notes:
- **SMP2P 435 bits** (ruan DT modem node): fatal = 0, ready = 1, handover = 2, stop-ack = 3, shutdown-ack = 7. Healthy = 0x6.
- **GLINK item 478:** [tx tail, tx head, rx tail, rx head] (Linux `qcom_glink_smem.c`).
- **QMI header:** u8 type, le16 txn, le16 msg, le16 len.
- **PDC** replies come as indications.
- Error codes are in libqmi `qmi-errors.h`: 0x3C INVALID_TRANSITION, 0x4A INFORMATION_UNAVAILABLE, 0x10 NOT_PROVISIONED.

## 7. Logs (in `windows/logs/`, identifiers redacted)

| Log | Cycle / content |
|---|---|
| `modem-crash-20261207-21*` | crash + SMEM 421 text |
| `modem-assign-*` | rmtfs assign works, QMI 7/7, SIM ready |
| `modem-online-*` | INVALID_TRANSITION |
| `modem-tftp-*` | TFTP tree, still offline |
| `modem-efs*` | read-only revert |
| `modem-defer*` | deferred boot; 1.0.0.8 applied via proper restart |
| `modem-pdc*`, `modem-pdcload-*`, `modem-hwmbn-*` | platform MBN load → active |
| `modem-caps-*` | **no RF evidence** |
| `modem-qmp-*` | 1.0.0.9 |
| `modem-ipa-*` | 1.0.0.10 |
| `android-qrtr-20261207.txt`, `android-qmi-20261208.txt` | Android oracle |

## 8. Commits (current branch `macos` of this repo, all under `windows/`)

0966d93 (agy's work committed), b0ccf5f, ae4403c, a431141, 49d03a2, 201f993, ff8dff3, 252fd3b, 1af16ab, c335ad6, and this handover. Nothing pushed.

## 9. Tablet right now

Windows (RAM-booted `uefi-mpss4`) with `ruanipab` 1.0.0.10. The modem is up but OFFLINE; the Airtel SIM is inserted. Android is untouched (only airplane mode toggled, now OFF).

## 10. How this was done — methods that worked (reuse them)

- **Use Android on the same tablet as the oracle.** It runs the same modem firmware, EFS and SIM, so every "is this normal?" question gets a ground truth:
  - Android `dmesg`/`logcat` via a potter script: `logcat -d -b all`, `dmesg`, both as root.
  - The QRTR list and QMI twin tools.
  - `dumpsys telephony.registry` for service state. Strip cell IDs before saving.
- **Read the code that runs, not memory.** Every format came from primary sources fetched during the session:
  - Linux `qcom_scm.c`/`qcom_scm-smc.c`, `qcom_q6v5_pas.c`, `smem.c`, `smp2p.c`, `ipa_smp2p.c`, `qcom_glink_smem.c`, `qmi.h`.
  - libqmi `data/qmi-service-*.json` and `qmi-enums*.h`, `qmicli-pdc.c`; tqftpserv.
  - Disassembly of ruan's Android `msm_sharedmem.ko`/`secure_buffer.ko`/`qcom-scm.ko` (in `work/analysis-axion29/…/vendor_dlkm` and `kern/vb29/rd/lib/modules`).
  - Disassembly of `qsocketipcrum.dll`.
  - GitHub raw rate-limits (429): use `git.kernel.org/…/plain/…` and `gitlab.freedesktop.org/…/-/raw/main/…`.
- **The modem tells you a lot via QMI.** Check, in order: DMS operating mode, DMS caps, band caps, PDC lists, NAS serving system. The crash reason is SMEM 421 (global partition).
- **One cycle = one question with predetermined outcomes**, logged to `windows/logs/` and committed. Notes go in `MODEM-STATE.md` at each step.

## 11. Pitfalls hit tonight (avoid)

- **ssh + PowerShell quoting breaks** (`''` collapses in bash). Always `scp` a `.ps1` and run `powershell -File`.
- **`pkill -f <script>`** also kills the shell running the pkill if the pattern is in its own command line (exit 144).
- **`pnputil /add-driver … /install` says "reboot needed"** (an old pending op on the device):
  - A fast reset sometimes loses that pending update: 1.0.0.8 did not apply; 1.0.0.7 did.
  - `shutdown /r` applies it but hangs 8–30 min.
  - Now solved: ImagePath points to `System32\drivers\ruanipab.sys`, so copy, `flush.ps1`, fast reset.
- **Disk 5 read-only comes back every boot** (SanPolicy OfflineAll); only runtime `Set-Disk` works, so the startup task is needed.
- **Fast reset (`HalReturnToFirmware`) does not flush.** Run `flush.ps1` (RegFlushKey on SYSTEM/SOFTWARE + volume flush) and wait ~20 s first.
- **First RAM boot right after Android sometimes falls back to Android or hangs** (seen 3×). Just retry `fastboot boot`.
- **After the user forces fastboot with buttons** it still boots fine here, but see memory note "re-fastboot after manual entry".
- **Android root is KernelSU + susfs (domain `magisk`).** `setenforce` is denied; `magiskpolicy --live` worked once then failed with "policy: Permission denied"; `supolicy --live` worked.
- **UIM Get Card Status TLV 0x17 contains the ICCID.** Logs were redacted; `qmi_probe` now hides it. Grep for `TLV 0x17 len 38` before committing.
- **agy's `ruan_diag` "Crash" field reads SMEM 626**, which is always empty. Use the `Crash421` line (ruan_diag from `tools/modem`, needs ruanipab ≥ 1.0.0.6).

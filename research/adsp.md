# ADSP link on ruan: what UEFI leaves behind, and how Windows takes over (2026-12-03)

No tablet use so far. The image below is staged, **not booted**.
Tags: **V** = read in code, a binary or the DT here; **C** = third-party claim; **I** = inference.

The ADSP (LPASS, PAS id 1) runs ChargerPD, and per rotation.md it also hosts the sensor hub. Battery route B (Qualcomm pmic_glink) and
the accelerometer (SEE/QMI) both need a Windows client on the ADSP's GLINK edge "lpass". Two ways to get one:
- **(a) attach:** the client takes over the edge UEFI left open, and the ADSP keeps running.
- **(b) restart:** Windows shuts the ADSP down and loads it again. That interrupts charging, and topaz needed a full power-off before the
  next ADSP boot (topaz P9_audio.md:45,78, via rotation.md; C).

The dump image collects the facts that decide between the two.

## 1. The image: `out/uefi-adspdump.img`
- `/DATA/tank/ruan-win/out/uefi-adspdump.img`, 2170880 B, sha256 `acab2d2e…1de882a2`. Build log: `out/adspdump-build.log` (exit 0).
- **Private tree `/DATA/tank/ruan-win/uefi-adsp`:** an rsync of uefi-ruan without .git/Build, with `DeviceBuild.py` `GetRequiredSubmodules → []`.
  The shared tree `uefi-ruan` is **unchanged**.
- **Code:**
  - The built RuanTest.efi has 40 `adsp:` format strings. Its only "wpss" is the edge name in the GLINK table, and it has no WifiWpss code.
  - Durable copies:
    - `windows/uefi/RuanTest/AdspDump.{c,h}`
    - `windows/uefi/adsp-dump.patch`: the RuanTest.c hook (`RUAN_ADSP_DUMP`, default 0; the private tree sets 1), `RuanLogOnly()`, and the INF
      additions AdspDump/QcomSmem, BaseLib, PeCoffGetEntryPointLib, gQcomScmProtocolGuid.
  - `QcomSmem.{c,h}` is the copy already in windows/uefi/RuanTest.
  - **Merge note:** `adsp-dump.patch` and `wpss-e1.patch` both add QcomSmem.c/h, BaseLib and `gQcomScmProtocolGuid` to RuanTest.inf
    after `UsbOtgPmic.h`. When both go into uefi-ruan, keep one copy of each line. Only `qcom_smem_partition/find/read32` are used.
- **Flow:**
  1. Shell `acpiview -l`, as in every RuanTest.
  2. **PMIC bootloader mark**, then `AdspDump()`.
  3. Seal the log, open the USB log window for 90 s, then mark again, reset, and land in fastboot.
  4. No menu, no Windows, no ruan.cfg, no touch probe, no Gunyah calls, no push disk: same shape as uefi-dpudump.
     - That early-exit path has not run on a device yet.
     - Checked in code (V): `ServeUsb(FALSE, …)` signals `gUsbControllerInitGuid` itself (UsbInitOnce), exposes only LUN 0 = the log
       disk, and with no FindUfs `mUfsCount` is 0. It needs nothing from the menu path.
- **Writes:**
  - The PMIC reboot-reason mark (the existing path).
  - Our own RAM log.
  - Two TZ queries: SCM 0x02000207 (PIL is_supported, PAS 1) and 0x0200021A (the "loaded?" query Windows qcpil sends, wifi-port.md §7). Neither loads,
    shuts down or authenticates anything. For fn 0x1A this is I: it is unnamed, read-only by use.
- **No:**
  - SMEM allocation, hardware mutex, SMP2P or GLINK index write;
  - IPCC send/enable/clear; only words 0x00/0x04/0x08 are read, and RECV_ID is not read;
  - QDSP6 register access (0x03000000 may be unclocked).
  - UFS is not touched (FindUfs is not called, so no UFS LUNs are exposed).

### Run (tablet in fastboot on this PC's USB, vbat ≥ 3.8 V, nothing else running on it)
```
fastboot devices                                    # <redacted>
cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows" && tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-adspdump.img
grep '^adsp: ' logs/<newest>/log.txt | grep -v '^adsp: hex'     # the hex lines are the raw FIFOs, for offline parsing
```
- Expected run time: about 10-20 s of dump, then the 90 s USB window. The 5 s descriptor watch is the longest single step.
- If no log arrives: the mark is set first, so the tablet still ends in fastboot. Photograph the panel; the last `adsp:` line shows the step.

### Log lines, in order
| Line | Tells |
|---|---|
| `adsp: scm is_supported smc 0x02000207 pas 1: Success res 1 …` | TZ PIL knows PAS 1 (raw; field order unverified) |
| `adsp: scm state smc 0x0200021a pas 1: <st> res …` | **Q1** the TZ view of the ADSP. qcpil reads "ok = word 0 == 1, loaded = word 1 > 0" from qcscm's reply (wifi-port.md §7, V); that those are res[0]/res[1] here is I. Error = fn 0x1A unsupported on ruan's TZ |
| `adsp: imem [i] 'adsp' base 0x9a200000 size …` | PILDxe recorded the ADSP load (ImageLoadInfo = Yes in [FULL_ADSP]) |
| `adsp: smem toc … / smem part [i] hosts 0<->2 …` | whether an apps↔ADSP private partition exists (the items live there) |
| `adsp: glink lpass (pid 2): 478 private … words …` | **Q2** UEFI opened the lpass edge. "no item 478" = UEFI never spoke GLINK to the ADSP |
| `adsp: glink lpass: tx(479…) size S tail/head … rx(480…) …` | FIFO sizes (Windows must reuse S; SMEM items cannot be freed) and unread bytes |
| `adsp: glink modem/cdsp/wpss …` | which other edges UEFI touched (expected: none) |
| `adsp: item N uncached/cached size …` | every item in the apps↔ADSP partition |
| `adsp: smp2p 443 (in…) … local 2 remote 0 …` + `[i] 'slave-kernel' = 0x…` | **Q3** the ADSP's own state: bit0 fatal, bit1 ready, bit2 handover, bit3 stop-ack. Also `sleepstate_see`, `rdbg`, `mi_hall_lid` (the hall/lid sensor goes through the ADSP too, DT V) |
| `adsp: smp2p 429 (out…)` | **Q4** whether UEFI created our outbound item. "not there" = it never did; the Windows SMP2P makes it fresh |
| `adsp: ssr item 423 …: '<text>'` | ADSP crash reason; non-empty = it crashed in UEFI |
| `adsp: ipcc 0x00 … 0x04 … 0x08 …` | IPCC block id/config words (only that they read) |
| `adsp: glink lpass t+N ms: …` / `after 5 s: …` | **Q5** live traffic: indices that move = ChargerLib still polling over GLINK at BDS |
| `adsp: fifo 479/480 +off OPEN lcid N 'NAME'` | channel names each side opened (stale opens stay in the ring). Expected from UEFI: `PMIC_RTR_ADSP_APPS`, `PMIC_LOGS_ADSP_APPS` |
| `adsp: fifo … VERSION/_ACK v1 features …` | the handshake happened (if it is still in the ring) |
| `adsp: fifo … str +off '…'` | other text (QMI/battery payloads, IPCRTR if it ever opened) |
| `adsp: proto <name> <guid>: Success first qword …` | **Q6** which Qualcomm protocols exist (named table, §3) |
| `adsp: proto <guid> handles N iface … owner <Driver>.dll` | the full protocol inventory, each interface attributed to the driver image that contains it (from the PE debug path) |
| `adsp: dbg …` | ChargerLib/Glink/PIL text from the shared log buffer (`ProcessPilImageExt = …`, `pmicGlinkProtocol Connect …`, if it lands there) |

## 2. Static facts gathered before the run
- **V:** ruan's UEFI has the whole ADSP charging chain in the FD:
  - drivers (ruanPkg/Include/APRIORI.inc, DXE.inc): IPCCDxe, GLinkDxe, SmemDxe, PILDxe, PILProxyDxe, PmicGlinkDxe, QcomChargerDxeLA, ChargerExDxe, UsbPwrCtrlDxe;
  - uefipil.cfg `[FULL_ADSP]`: PAS 1, `\image\adsp`, carveout 0x9A200000/0x2900000, ProxyGuid 36FE27E1.
- **V** (strings): QcomChargerDxe loads the ADSP itself and then connects:
  - `ChargerLib:: %a ProcessPilImageExt = %r`, `adsp Failed to get pil cfg of %s`;
  - `pmicGlinkProtocol Connect %r`, `PmicGlinkProtocol for ChargerPD Logging Connect`, `Glink Channel is not Open`.
- **No RPM edge:** SM7435 has no RPM. Power goes through RPMh, plus the AOP over QMP message RAM (0x0C300000).
  - **V:** GLinkDxe's own transports, from its strings: `xport_smem.c`, `xport_rpm_uefi.c`, `xport_qmp.c`.
  - **I:** the AOP link lives in QMP RAM, not SMEM, so it is not dumped. The image checks the SMEM GLINK items of modem/lpass/cdsp/wpss.
- **V:** PmicGlinkDxe carries the strings `lpass`, `PMIC_RTR_ADSP_APPS`, `PMIC_LOGS_ADSP_APPS`. These are the same channels Linux uses:
  - ruan-live.dts remoteproc-adsp glink-edge, lines 7646-7700: `IPCRTR`, `fastrpcglink-apps-dsp`, `adsp_apps`, `PMIC_RTR_ADSP_APPS`, `PMIC_LOGS_ADSP_APPS`;
  - IPCC client 3, signal 0 (GLINK) and signal 2 (SMP2P); SMP2P items 443/429; `qcom,no-wake-svc = 400` on IPCRTR (= the SSC QMI service).
- **Exit hooks:**
  - **V:** QcomChargerDxe also has `ChargerLib_Exit`, `ChargerLibTarget_SendShdnNotification`, `Send Shutdown Notification failed` and
    `Saving Exit VBat`.
  - **I:** UEFI tells ChargerPD something when it leaves. When that fires (ExitBootServices or reset) is not traced.
  - **V:** the EFI event group GUID for ExitBootServices (27ABF055-…) is in **ScmDxe only**. It is not in GLinkDxe, PmicGlinkDxe,
    QcomChargerDxe, PILDxe, PILProxyDxe or IPCCDxe.
  - **I:** a `CreateEvent(EVT_SIGNAL_EXIT_BOOT_SERVICES)` cannot be excluded this cheaply. The two extra `0x201` immediates found are an
    SMC id (PILDxe 0x2484 = 0x02000201, PAS init_image) and an ASSERT line (PILProxyDxe 0x12b0), not event types.
- **V** (lisa, `qcsubsys_ext_adsp7280.inf`):
  - `UefiLoadedSubsysDetectionStatus = 1` (skip the check). ImagePath is Kodiak's `qcadsp7280.mbn`; ruan needs its own `\image\adsp` (one image,
    no adsp_dtb on parrot, macOS RuanAdsp.cpp:5-6).
  - qcsubsys maps subsystem type 1 → PAS 1 (wifi-port.md §7 table).
  - So the **same detection as WPSS applies to the ADSP**:
    - fn 0x1A value > 0 (or the fall-through SMP2P "slave-kernel" bit0 clear) → `IMAGE_LOADED_IN_UEFI`;
    - `SubsysUefiLoadedImageAction` 1 = keep running, 2 = Windows restarts it.
- **V:** lisa's pmic_glink is `qcpmicglink7280.sys`, ACPI `QCOM0A8E` (`\_SB.PMGK`, `_DEP {GLNK, ABD}`, UCSI fields).
  - No battery miniclass is in **our sparse lisa clone** (no `*batt*`/`*charg*` files under components/QC7325; I, the clone is partial).
  - battery.md names `qcbattminiclass` from the SC7280/8cx packs; it is not fetched yet. Until it is, plan the battery on ruanbatt
    (route A) or our own pmic_glink battery client.

## 3. Protocol GUIDs (logged by the image; the owner column settles the "?" rows)
| Name | GUID | Evidence |
|---|---|---|
| SMEM | F4E5C7D0-D239-47CB-AACD-7F66EF763238 | QcomPkg.dec (V) |
| SCM | 77ED108D-8524-4B8B-9D2E-34987AECB9C1 | QcomPkg.dec (V) |
| IPCC | 52858AD7-8B16-4137-9C64-DFE04D942E80 | in IPCCDxe .data and in GLinkDxe's depex (V) |
| GLINK? | 3BFCF64D-00CD-41CB-BEA5-A76C3A243DED | .data of GLinkDxe, PmicGlinkDxe and ClockDxe only (QMP rides GLINK; I) |
| PmicGlink? | 7429EB07-F2E3-4A6B-AA96-C909CD956EF7 | .data of PmicGlinkDxe and QcomChargerDxe only (I) |
| ChargerEx | 6EDC8A6D-2663-43CD-90FF-4621FFD10DF5 | QcomPkg.dec (V) |
| UsbPwrCtrl | E07DF17E-E79E-4150-9378-50623A14994A | RuanTest.c (V, already used) |
| PIL | 1F4F1DA3-4D8D-4894-BA2A-13D3207F9739 | wifi-port.md §8 (V) |
| PIL proxy ADSP | 36FE27E1-33E9-45AD-98DA-C88438CA8816 | uefipil.cfg ProxyGuid (V; installed by PILProxyDxe, which per §8 has ADSP/CDSP/MODEM proxies) |
- The inventory also lists every other installed GUID. Unknown ones can be attributed on the PC by exact byte search of the stock `.efi`
  files in `Binaries/ruan/QcomPkg/Drivers`.
- What the protocols are good for: a **clean handover** (variant a′). Just before Windows, RuanTest could ask PmicGlink/GLINK to close
  the channel. The ADSP then sees an orderly close instead of a silent host. It needs RE of that protocol's function table. Do it only if the
  dump shows a live edge.

## 4. How each answer decides (a) vs (b)
| Dump result | Meaning | Decision |
|---|---|---|
| Q1: fn 0x1A "loaded", imem 'adsp', 443 slave-kernel bit1 set and bit0 clear | ADSP runs and is healthy at BDS (expected) | Both routes possible. Prefer (a); keep (b) as the fallback |
| Q1: not loaded / no 443 | UEFI did not start the ADSP on this boot (e.g. ChargerLib skips it with no charger attached?, I) | No charging to protect. **(b) is free**: Windows loads it (own PAS loader or qcsubsys Action-default), no takeover problem |
| Q1: bit0 fatal set or item 423 text | ADSP crashed in UEFI | (b) is mandatory; also find why (ChargerPD config?) before Windows work |
| Q2: no item 478 | UEFI never opened GLINK to the ADSP; ChargerPD charges on its own | **(a) is clean**: the first Windows client makes the edge fresh (VERSION handshake from zero) |
| Q2: 478 present, opens `PMIC_RTR_ADSP_APPS` (+ LOGS) | the ADSP holds link state (lcids, intents, negotiated version) with UEFI | (a) needs the ADSP's GLINK to accept a new VERSION on the same FIFOs after the UEFI host goes silent. A new host also resets its own indices (Linux glink_smem does tx head / rx tail = 0, I). Unknown (I) → test from Windows with our client (§5 step 2); if the ADSP ignores us, use a′ (close before EBS) or (b) |
| Q4: 429 present | UEFI created our outbound SMP2P item | Windows SMP2P must **reuse** it (entries and bits as they are), not allocate a second one |
| Q5: indices move during the 5 s | ChargerLib is polling at BDS | Expect the same until EBS. The Windows client must start from the *current* indices, not 0 |
| Q6: GLINK/PmicGlink protocols present with owners | a′ is possible (protocol close call) | RE the function table only if Q2 says "live" |
| fn 0x1A Error | ruan's TZ lacks the query | The qcsubsys route falls back to the SMP2P check (as WPSS, wifi-port.md §7). Unchanged otherwise |

**The gap the dump cannot close:** it snapshots BDS, not the state after ExitBootServices.
- The same reads have to be repeated from Windows to see whether UEFI closed the channel or shut the ADSP down at EBS.
- **Cheapest confirm:** a read-only debug path in `drivers/ruanbatt`:
  - map SMEM 0x80900000 (2 MiB) uncached, which is already reserved in the UEFI map;
  - log items 478/443/429, plus the slave-kernel bits, in the RuanBattStatus style.
- No new driver is needed (I).

## 5. Shortest path
**(1) Battery, route B**
0. Fast-charge check with ruanbatt (battery.md):
   - If the ADSP charges at full speed with no HLOS client, route B is only for UCSI/altmode and nicer data, so it drops in priority.
   - If it falls back to 500 mA, route B is needed.
1. Run this dump. Then do the Windows-side re-read (§4 gap).
2. **Own client (smaller than the Qualcomm stack, I: 1-2 weeks):**
   - a KMDF "ruanglink" that maps SMEM + IPCC and runs macOS `QcomGlink.c` (event-driven, allocation-free C; ports as is) on the lpass
     edge, reusing UEFI's items 478/479/480 at their logged sizes;
   - it opens `PMIC_RTR_ADSP_APPS` and speaks the pmic_glink battery manager protocol (Linux `qcom_battmgr.c` opcodes);
   - it feeds ruanbatt through an internal IOCTL;
   - doorbells: IPCC 0x0ED18000 SEND id (3 << 16 | 0) from the kernel; receive by polling first (no IRQ wiring needed for a battery at
     1 Hz).
3. **Qualcomm stack (only if UCSI/altmode is wanted):**
   - the Wi-Fi E2 set (qcscm, qcpil, patched qcipcc, qcglink, qcipcrouter) + `qcsubsys_ext_adsp7280.inf` edited
     (`UefiLoadedSubsysDetectionStatus = 0`, `SubsysUefiLoadedImageAction = 1`, ImagePath → ruan adsp) + qcpmicglink7280 (`QCOM0A8E`, `_DEP` on GLNK) in DSDT;
   - it shares all risk with Wi-Fi E2, so do it after E2 shows whether qcglink attaches to a UEFI-loaded WPSS.

**(2) Accelerometer via SEE/QMI (auto-rotate)**
1. Same client as (1) step 2, plus open `IPCRTR` on the lpass edge and run QRTR (macOS `QcomQrtr.c`). Send NEW_LOOKUP for all services
   and log the list.
2. **If service 400 (SSC, DT `qcom,no-wake-svc = 400`) is listed:** the sensors PD is up on the UEFI-started ADSP. Write the ~150-line
   SNS client: SUID lookup "accel", enable 10 Hz, read m/s². Then Ruan Fixes route A (rotation.md §3).
3. **If it is missing:** sensor_pd needs FastRPC + the remote file server for its registry (rotation.md §2 step 4, the biggest unknown).
   Weeks; probably only with (b), since the PD starts at ADSP boot (I).
4. **What the dump already tells here:**
   - `OPEN 'IPCRTR'` in fifo 480 = the ADSP offered QRTR to UEFI. Expected: absent (UEFI only uses PMIC_RTR).
   - A live edge (Q5) means the GLINK takeover has to work before step 1 can.

Order: dump → Windows re-read → own GLINK client with PMIC_RTR (battery) → IPCRTR lookup (accel go/no-go).
Restart (b) only if attach fails, and then accept a charging gap plus a possible cold boot.

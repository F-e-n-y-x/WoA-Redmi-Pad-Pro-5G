# Wi-Fi + Bluetooth (WCN6750 / WPSS) on Windows 11 ARM64 on ruan: staged implementation

2026-12-03. No tablet use. Builds on `wifi.md` (feasibility) and `macos-reuse.md` §3 (the iPadOS sequence that reached DHCP).
Tags: **V** = checked here in a file or binary, **I** = inference.

## TL;DR
- **Hybrid route recommended:** start WPSS in **our UEFI** (port of the iPadOS steps 1-6), then let lisa's SC7280 Windows drivers
  attach. qcsubsys7280.sys has an "image loaded in UEFI" code path (V: strings `DEVICE_EVENT_IMAGE_LOADED_IN_UEFI`,
  `UefiLoadedImageTZProcID`, `SubsysUefiLoadedImageAction`; the WPSS ext INF sets `UefiLoadedSubsysDetectionStatus=1`). That a
  UEFI-started WPSS is accepted only with INF changes: **detection is now V** (section 7): a TZ PAS query (SCM 0x0200021A, PAS 6)
  plus the WPSS's SMP2P "slave-kernel" entry; no IMEM/SMEM/variable marker. lisa's INF value `=1` means *skip* the check.
  This supersedes the "would clash" note in macos-reuse.md §3. E1 image staged: `out/uefi-wpss.img` (section 8).
  E2 staged (section 9): `out/uefi-wifi.img` (daily + DSDT_WIFI + WPSS started) + driver set `/DATA/tank/ruan-win/wifi/e2/`.
- **E1 ran 2026-12-03 17:08: Load Error in 2 ms**, before any SCM call: PILDxe's PartiLabel lookup needs Qualcomm's partition
  record protocol, which our Mu PartitionDxe never installs. Fixed in `out/uefi-wpss2.img` (staged, NOT run); TZ fn 0x1A is
  Unsupported on ruan, so E2's "already loaded" decision falls to the SMP2P check. Section 11.
- Static check of lisa's drivers: **no SoC-ID gate found** in qcscm/qcpil/qcipcc/qcglink/qcipcrouter/qcsubsys/qcwlan/qcbtfmuart
  (lisa runs with `SOID=0xFFFFFFFF` unpatched). **One hard Kodiak constant found:** qcipcc7280.sys maps IPCC at **0x00400000**
  (table at file offset 0x44F0, size 0xFD000); ruan's IPCC is 0x0ED18000 → binary patch to 0x0ED10000 + re-sign (testsigning).
- `DSDT_WIFI.asl` written + compiled (0 errors): lisa's WPSS device set with ruan values, no PEP0/MMU0.
- Firmware staged (`/DATA/tank/ruan-win/wifi/fw/windows/`): ruan's merged `wpss.mbn` (WLAN.MSL.2.0-01183), `bdwlan.elf`,
  `regdb.bin`, BT `msbtfw11.tlv`/`msnv11.bin` (BTFW.MOSELLE.1.1.1-00218).
- Own NDIS/WiFiCx driver (alternative): **~3-5 months** for an Ethernet-style adapter (no Windows Wi-Fi UI), more for WiFiCx.
  Use only if the lisa chain dies at GLINK/QMI.

## 1. lisa driver chain: static inspection (V unless tagged)
Repo: github.com/AistopGit/windows_oem_xiaomi_lisa, sparse clone at `/DATA/tank/ruan-win/wifi/lisa-src` (196 MB, untrusted, read only).
lisa DSDT decompiled: `/DATA/tank/ruan-win/wifi/acpi-ref/lisa-DSDT.dsl`. Helper: `/DATA/tank/ruan-win/wifi/tools/dsl-dev.py`.

| Driver (HID) | Chip gate? | ruan-specific problem |
|---|---|---|
| qcscm.sys (QCOM04DD) | none found | has `ScmShmbridgeAlloc`: if PIL uses an SHM bridge for PAS init_image, that failed under Gunyah in the macOS zap test (I) |
| qcpil.sys + qcpilEXT7280.inf (QCOM06E0) | none | INF hard-codes Kodiak carveouts: `CAMERA 0x85300000/0x500000` = ruan's **wpss_region**; `PGCM 0x85800000/0x18D00000`, `IMEM 0x146AA000+0x94C` (Linux pil-reloc offset; ruan's IMEM is also `qcom,msm-imem@146aa000`, DT line 7559, no pil-reloc subnode listed). `HypProtectionEnabled=1` → PIL asks for hyp mem-assign; set **0** for Gunyah (I). Edit INF. |
| qcrpen.sys (QCOM06E1) | none | — |
| qcipcc7280.sys (QCOM06C2) | none | **MMIO base not from ACPI**: 0x00400000 hard-coded (Kodiak IPCC 0x408000). Patch qword at file 0x44F0 → 0x0ED10000 (I: field meaning inferred from the MmMapIoSpaceEx(…, 0xFD000) call). |
| qcglink7280.sys (QCOM0A84) | none | INF: HWMutex 0x1F40000 (= ruan), SMP2P WPSS host 13 / IPCC client 0x18 / signal 2 (= ruan DT). `IPC_REGISTER_PA 0x17C0000C`, `TZ_WONCE_PA 0x1FD4000` are Kodiak; ruan equivalents unknown (only used for non-IPCC edges, I). SMEM 0x80900000 is the same on both. |
| qcipcrouter7280.sys (QCOM0A0D) | none | — |
| qcsubsys7280.sys + ext_wpss (QCOM0AE2) | none | needs `RWPS.bin` (AeoB PEP resource blob: `/arc/client/rail_cx`… for `\_SB.WPSS`), consumed by PEP. Without PEP0 its effect is unknown (I). |
| qcwlan7280.sys (child QCOM0A28) | none (only logs `chip_id/soc_id` from firmware) | firmware branch MSL.2.0 (ruan) vs lisa's MSL.1.0.1 → QMI/WMI ABI risk (I) |
| qcsmmu7280.sys (QCOM0A09) | `ChipSetVersion` read | programs apps SMMU (SMMC.bin = PEP blob for `gcc_hlos1_vote_mmu_tcu_clk`), CB maps in INF. Skip: UEFI bypass for SID 0x1C00 instead. **Risk #2 after PEP:** if qcwlan opens qcsmmu's interface for its DMA domain (not plain DMA), W3 fails whatever the bypass does. |
| qcpep7280.sys (QCOM0A17) | "Invalid Chip Id" only in a bus-config test | Kodiak clock/RPMh/ICB tables. Skip: no PEP0 in stage W2 (UEFI powers WCN). |
| qcbtfmuart_hsp7280.sys (QCOM0A6B) + qcuart7280.sys (QCOM0A16) | none | needs GIO0 (qcgpio), PEP for SE clocks, SE5 not GSI-only |
Method: `strings` (ASCII+UTF-16) for SOID/SIDV/chip/socid/Kodiak/7280, PE import table, llvm-objdump around MmMapIoSpaceEx,
byte search for Kodiak/ruan base addresses. WPP hides most messages, so "none found" is not proof (I).
Side finds in the same repo: **qcgpio.sys** (TLMM GpioInt/GpioIo provider) and **qcgpi7280.sys** (GPI DMA): relevant for touch IRQ and BT.

## 2. ACPI: `windows/acpi/netrani/DSDT_WIFI.asl`
= DSDT_TOUCH (UFS0, USB0, TCH0) + `PSUB "IDP07280"` (every ext INF binds on `SUBSYS_IDP07280`) + SCM0, RPEN, PILC, IPCC,
GLNK, IPC0, QSM, SSDD, PDSR, SBTD, TFTP, WPSS{QWLN{WRST}} + BT UAR8/BTH0 (`_STA 0`). `iasl` 0 errors, 2027 B.
| Node | ruan value (ruan-live.dts) | lisa |
|---|---|---|
| WPSS `_CRS` | wdog SPI 0x24B edge → GSIV 0x26B | same |
| QWLN MSI | 0x17210040/0x10 | 0x17A10040 |
| QWLN MSA | wlan_fw_region 0x82A00000/0xC00000 | 0x80C00000 |
| QWLN IRQs | SPI 0x300-0x31F → GSIV 0x320-0x33F edge | same |
| IPCC IRQ | SPI 0xE5 → 0x105 + 0x106/0x107/0x2EA (V: garnet SM7435 IPCCDxe table, section 9) | same |
| BT UART | QUP1 SE5 0x00A94000/0x4000, SPI 0x166 → GSIV 0x186 level; BT_EN gpio 35, SW_CTRL 61, wake 17 | SE at own addr, BT_EN 85 |
Dropped from lisa on purpose: PEP0 (and every `_DEP` on it), MMU0, TLOG, ARPC, ADSP/NSP0/AMSS. Not yet wired into an
AcpiTables*.inf / UEFI image (do that in W2).

## 3. Firmware (`/DATA/tank/ruan-win/wifi/fw/`, SHA256SUMS inside `windows/`)
- `rom/qca6750/` = all 43 files of `image/qca6750` from b40 `NON-HLOS.bin` (mcopy from a read-only temp copy); `rom/btfm/image/` from `BTFM.bin`.
- `windows/wpss.mbn` 7,885,080 B = `wpss.mdt` + b00-b10, b12 (b11 is memsz-only), made by `windows/tools/merge-mdt.py`
  (pil-squasher logic + read-back self-check). ELF32, 13 phdrs, first load segment at **0x85300000** (= ruan wpss_region).
  Version `WLAN.MSL.2.0-01183-QCAMSLSWPLZ-1`, Xiaomi-signed: only this image will pass TZ auth on ruan.
- `bdwlan.elf` (generic; region files `bd83u*.elf` in rom/ if needed), `regdb.bin`, `Data.msc`, `wpss.qdb`.
- From lisa (not device-specific, I): `qdss_trace_config.bin`, `RWPS.lisa.bin` (PEP blob, Kodiak rail names).
- BT: `msbtfw11.tlv` + `msbtfw11.mbn` + `msnv11.bin` (same names lisa ships for qcbtfmuart → same chip family WCN6750 "Moselle").

## 4. Stages
| # | Stage | Where | Pass |
|---|---|---|---|
| **W1** | **UEFI starts WPSS** (iPadOS steps 1-6): AOSS QMP `wpss` load_state, RPMh cx/mx proxy votes + WCN VRMs (smpb7 880 mV, smpe8 1872, smpb8 1256, smpb9 2200, ldob22 1800), WL_EN gpio36 high, PAS 6 (init_image metadata, mem_setup, copy segments, auth_and_reset; Linux order, no SHM bridge), SMP2P wait for "slave-kernel ready". Port `QcomQmp/QcomRpmh/QcomMdt/QcomSmem/QcomSmp2p.c` + `RuanWifiWpss.cpp` logic (plain C, polled) into RuanTest as `WifiWpss.c`. Firmware: `\ruan\wpss.mbn` on the ESP. | RuanTest | log `wpss: pas6 rc=0 … smp2p ready bit1=1 in N ms` |
| W2 | Same boot continues to Windows with `DSDT_WIFI` + SMMU bypass for SID 0x1C00 (port `SmmuBypass.h`) + lisa drivers (IPCC patched, PIL INF edited) installed with pnputil. | Windows | `pnputil /enum-devices /problem` codes per node; WPSS without code |
| W3 | qcwlan binds `WPSS\VEN_QCOM&DEV_0A28`, loads bdwlan/regdb over QMI | Windows | "Qualcomm WCN6750 … WiFiCx Network Adapter" OK, `netsh wlan show networks` |
| W4 | BT: GIO0 (qcgpio; move TCH0 to GpioIo), UAR8 (qcuart7280), BTH0 (qcbtfmuart_hsp); BT_EN gpio35 + SE5 clocks from UEFI | Windows | BT radio in Settings, a scan |
| W5 | Fallbacks: PEP stub (KMDF PEP answering PoFx no-ops) if `_DEP`-less nodes fail; own driver (§5) if GLINK/QMI fails | — | — |
Rollback for every stage: it is all RAM-only `fastboot boot` + pnputil; `pnputil /delete-driver` over SSH/RDP (USB Ethernet works).

## 5. Alternative: own Windows driver (effort, I)
| Piece | Source to port | Effort |
|---|---|---|
| UEFI WPSS start (W1) | RuanWifiWpss.cpp + Qcom*.c (C, polled) | 1-2 weeks (needed by both routes) |
| KMDF: GLINK-over-SMEM + QRTR + QMI WLFW (BDF, regdb, FW_READY) | QcomGlink/QcomQrtr.c, WpssProbe.cpp, RuanWifi.cpp | 3-4 weeks |
| ath11k WCN6750 data path: CE pipes, HTT, HAL TCL/REO/WBM rings, WMI scan/connect, MSI 0x17210040 | RuanWifi.cpp (58 KB) + WifiNet.cpp (77 KB), Linux ath11k | 6-10 weeks |
| Windows face, cheapest: **NDIS 802.3 miniport** + user-mode wpa_supplicant over a private IOCTL backend, set from Ruan Fixes | wpa_supplicant (new driver backend) | 3-4 weeks; no Windows Wi-Fi UI |
| Windows face, proper: **WiFiCx** (scan/connect/keys OIDs, EAPOL via data path) | WDK WiFiCx samples | +6-8 weeks |
| BT: serial HCI transport (WDK `bluetooth/serialhcibus` sample) on GENI SE5 registers + btqca rampatch/NVM download | RuanBluetooth.cpp, qbt*.c | 3-5 weeks |
Total ≈ 3-5 months to an Ethernet-style Wi-Fi + BT, all on a Windows VM with the WDK (not set up yet). Proven parts: iPadOS reached
WPA2 connect + DHCP with this code (macos-reuse.md §3), so the hardware side is known; the Windows side is all new.

## 6. First on-device experiment: E1 = W1 (UEFI-only WPSS boot), RAM-only
Build (PC): RuanTest gets `WifiWpss.c` behind `RUAN_WIFI_WPSS 1`, run before the USB log window; reads `\ruan\wpss.mbn` from the
ESP (copy `/DATA/tank/ruan-win/wifi/fw/windows/wpss.mbn`; ESP is already written by our WinPE flow) or from a pushed RAM disk.
(Correction 2026-12-03: no extra mapping needed, MemoryMapLib.c already maps "PIL Reserved" 0x84B00000+0x1C900000 and "SMEM"
uncached, IMEM and AOSS as device.) Superseded by section 8 (PILDxe route). Steps and log line each: QMP open → load_state → TCS1 cx/mx vote → TCS2 VRMs → gpio36=1 →
`scm 0x42000201/0x42000202/0x42000205` x0/x1 → SMP2P in-item 617 bits every 10 ms for 2 s → GLINK channel list from SMEM.
Run: `windows/tools/ruan-test.sh out/uefi-wifi1.img`, read `windows/logs/<run>/log.txt` with ruan-fetch.py; Windows not started
(boot option = RuanTest only, then PMIC bootloader mark → fastboot).
Pass: `pas6 err 0` and SMP2P `slave-kernel` bit set; WPSS services visible (QRTR svc 69 = WLFW) is a bonus.
Fail meanings: auth_and_reset x0≠0 → signature/metadata (try segment-first order, `ruan-wifi-order=1` equivalent);
SoC reset during mem_setup → segment write order; no SMP2P bit → rails/QMP (compare with iPadOS rbu169p log).
Risk: a stray PAS can reset the SoC; RAM-only, nothing written to UFS; battery check first (vbat ≥ 3.8 V).
Then E2 = W2 in the same image with Windows started and DSDT_WIFI. **Gate before E2:** answered in section 7 (INF changes,
no marker to write); E1 (section 8) logs the TZ query before/after so E2 knows whether it will pass.

## 7. qcsubsys already-loaded detection (2026-12-03, static RE, no device)
Binaries: lisa `qcsubsys7280.sys` (sha256 a53897d4…05e8, PE ARM64, base 0x140000000), `qcpil.sys` (BASE_MINIMAL/SOC/HexagonLoader).
Tools: llvm-objdump + Python xref/table scripts (`/tmp/qcre`, not kept); no decompiler. Addresses are VAs. V = read in the code, I = inferred.
State/event names come from the driver's own name tables (.rdata 0x140062fc0 events, 0x1400637a0 states; entries are
{value, char *name}, value first). Handler table (.data 0x14006f3d0…, entries {state, handler, …} 0x28 bytes):

| State | Handler | Does |
|---|---|---|
| 0x10033 QUERY_SUBSYSTEM_LOAD_STATUS | 0x1400da5d0 | decides; writes ctx+0xf70 |
| 0x10032 CHECK_AND_MARK_IMAGE_AS_PRELOADED | 0x1400da070 | turns f70/f74 into an event |

**Per-subsystem fields** (V, set up at 0x1400b2030-0x1400b2058, read from the registry at 0x1400b26a4/0x1400b274c/0x1400b27e0 via
0x14009a830, same subkey as the INF's existing value: `HKR,WPSS,…` in the WPSS ext INF's `[SUBSYSReg]`, subkey I):
- ctx+0xf74 `SubsysUefiLoadedImageAction`, default **0**
- ctx+0xf78 `UefiLoadedImageTZProcID`, default from 0x14001bd60 (subsystem type → PAS id: 0→4, 1→1, **2→6**, 3→12, 4→18, 5→14; WPSS = type 2 is I)
- ctx+0xf7c `UefiLoadedSubsysDetectionStatus`, default 0. **lisa's INF sets 1 = skip** (its own comment: "1 - Skip the check").

**QUERY_SUBSYSTEM_LOAD_STATUS, 0x1400da5d0** (V):
1. 0x1400da8e0: f7c == 1 → f70 = 0 ("not loaded") and leave. This is what stock lisa does: WPSS is always loaded by Windows.
2. 0x1400da96c: only if a per-subsystem capability byte (typed context +0x44, set at 0x1400e52e8 when ops slot +0x48 is overridden; I)
   is set: 0x140098910 asks qcpil (interface GUID_DEVINTERFACE_PIL_TZ E2EB84C1-…) with IOCTL **0x9C412460**, in = DWORD f78, out = QWORD;
   "loaded" = out > 0 (0x140098efc). Not loaded → f70 = 0, leave. IOCTL failure → falls through to step 3.
   - qcpil side (V): dispatch at 0x14004995c → handler 0x140049d34 → worker 0x14000ee10, which sends qcscm IOCTL **0x568004** with an
     SCM arg block {u32 SmcId **0x0200021A**, u32 ParamId **1**, u64 args[10] = {PAS id}}, 0x58 bytes; reply ok when rsp[0] == 1, value = rsp[1].
   - 0x0200021A = TZ_SYSCALL_CREATE_SMC_ID(SIP 2, TZ_SVC_PIL 2, fn **0x1A**), one value arg. Fn 0x1A is not named in our
     scm_sip_interface.h (which stops at 0x0B) nor in mainline Linux: a "PAS state/load query" by use (I). Whether ruan's TZ answers it: **unknown**, E1 logs it.
3. 0x1400dabe0: ctx+0xf69 must be set (initialised 1 at 0x14007ce08; I) else leave with f70 = 0.
4. 0x1400dac64: open the GLINK driver's interface (F9D15453-…), then SMP2P open of the **inbound entry "slave-kernel"** (string 0x1400fee88)
   on remote host ctx+0x5e8 (WPSS: SMP2P pid 13, items 617 in/616 out on ruan). rc not 0/-6 → f70 = 2.
5. Wait ≤ **1 s** (KeWaitForSingleObject, timeout 0x1400dba20 = -10,000,000) for the entry; timeout → f70 = 2.
6. 0x1400db314: read the entry value: **bit0 (err-fatal) clear → f70 = 1**, set → f70 = 2. Then it opens the outbound "master-kernel" entry.

**CHECK_AND_MARK_IMAGE_AS_PRELOADED, 0x1400da070** (V): f70 0 → DEVICE_EVENT_IMAGE_NOTLOADED_IN_UEFI (0x57, normal load);
f70 2 → IMAGE_CRASHED_IN_UEFI (0x55); f70 1 and f74 1 → **IMAGE_LOADED_IN_UEFI (0x56)**; f70 1 and f74 2 → LOADED_IN_UEFI_NEED_RESTART
(0x58); f70 1 with f74 0 → error path (0x1400da2f0, internal error). What the state machine does after 0x56/0x58 (attach to the running
WPSS / shut down and reload) was not traced (I).

**What E2 needs** (no marker for our UEFI to write; no IMEM, SMEM item or UEFI variable is read by this decision, V):
- WPSS ext INF `[SUBSYSReg]`: `UefiLoadedSubsysDetectionStatus` **0** (was 1), add `SubsysUefiLoadedImageAction` **1** (keep running;
  2 = Windows restarts it), optional `UefiLoadedImageTZProcID` 6. The INF edit breaks the catalog → testsigning install (already planned for IPCC).
- Our UEFI must start the WPSS **through TZ PAS** (so TZ itself reports PAS 6 as loaded to SCM 0x0200021A) and leave it running with its
  SMP2P item 617 alive and "slave-kernel" bit0 clear. Do **not** create item 616 (apps outbound) in UEFI: qcglink should make its own (I).
- If ruan's TZ does not support fn 0x1A, the capability path fails and step 3-6 (SMP2P only) decides (V for the fall-through, I for the outcome).
- Open: whether PILDxe/PILProxyDxe shut subsystems down at ExitBootServices (strings "pil-%s Failed to shutdown" exist; I). E2 shows it.

## 8. E1 staged: `out/uefi-wpss.img` (2026-12-03, NOT run)
**Route:** ruan's own **PILDxe.efi** (already in our FD and APRIORI) instead of new SCM code. RE of `Binaries/ruan/QcomPkg/Drivers/PILDxe/PILDxe.efi` (V):
protocol GUID **1F4F1DA3-4D8D-4894-BA2A-13D3207F9739** (InstallMultipleProtocolInterfaces at 0x1660, table .data 0x18198):
Revision 0x10003, then `ProcessPilImage(CHAR16 *FwName)` (0x16f8, **no This pointer**; EFI_SUCCESS if load rc 0 or 9, else EFI_LOAD_ERROR),
`ProcessPilImageExt(cfg)` (0x171c, 0x118-byte cfg, "Overriding PIL cfg by caller"), three more not used. The loader (0x1828) refuses any image
not listed in uefipil.cfg `[RETAIL]` (0x18d0-0x1910, "not supported in retail"), then does mdt/metadata, PAS init_image, mem_setup, segment load,
auth_and_reset via TZ, and fills the IMEM load-info table (`ImageLoadInfoBase 0x146AA94C`, 200 B = Windows qcpil's IMEM 0x146AA000+0x94C).
Proxy votes go to the protocol named by the cfg's ProxyGuid; WPSS's `45654140-…` is **not** installed by PILProxyDxe (it has only ADSP/CDSP/MODEM),
and PILDxe silently skips a missing proxy (0x452c). So **no RPMh cx/mx or WCN rail votes happen** in E1.
Firmware source: the tablet's own `modem_a` FAT (NON-HLOS), `\image\qca6750\wpss.mdt` + `.b00-.b10,.b12` (checked in b40 NON-HLOS.bin with mdir).
Nothing to copy to the ESP.

**Changes (build copy only):** private tree `/DATA/tank/ruan-win/uefi-wpss` (rsync of uefi-ruan without .git/Build, `GetRequiredSubmodules`
returns [] there, display agent's WIP DpuScale calls stubbed there). The shared tree `uefi-ruan` is **unchanged** (my first attempt there was reverted
because the display agent was editing RuanTest at the same time). Durable copies: `windows/uefi/RuanTest/{WifiWpss,QcomSmem,QcomQmp}.{c,h}`
(Smem/Qmp copied from macOS/unixnu-ruan/package with a stdint shim) and `windows/uefi/wpss-e1.patch` (RuanTest.c hook + INF + uefipil.cfg:
`FULL_WPSS` added to `[RETAIL]`, its ImagePath `\image\wpss` → `\image\qca6750\wpss`). To merge later: `patch -p1` in uefi-ruan, keep `RUAN_WIFI_WPSS 0`.
Image: `/DATA/tank/ruan-win/out/uefi-wpss.img` 2166784 B, sha256 `8ddfc829…6eaf3640a`, build log `out/wpss-build.log`.

**What the image does** (RuanTest with `RUAN_WIFI_WPSS 1`): Shell `acpiview -l`, ruan.cfg, touch probe if enabled (as usual), Gunyah wdt off,
then **no menu, no Windows**: PMIC bootloader mark → `WifiWpssRun()` → seal log → USB log window 90 s → mark + reset → fastboot.
Writes: one QMP message to the AOP, one IPCC doorbell, whatever PILDxe/TZ do for PAS 6. No UFS writes, SMEM read-only (616 not created).

**Test procedure** (tablet on this PC's USB, in fastboot; vbat ≥ 3800 mV; nothing else running on the tablet):
```
fastboot devices                                   # <redacted>
fastboot -s <redacted> getvar battery-voltage
cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows" && tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-wpss.img
grep '^wpss' logs/<newest>/log.txt               # also read the panel/camera if the log never arrives
```
Log lines, in order, and what they mean:
| Line | Pass | Otherwise |
|---|---|---|
| `wpss: scm protocol Success rev …` / `pil protocol Success rev 0x10003` | both Success | no PIL protocol → nothing loads (PILDxe not started) |
| `wpss: smp2p before: rc -207` (or -102) | item 617 absent before load (expected) | rc 0 before load = WPSS already running (someone else loaded it) |
| `wpss: imem before [i] '…'` | lists what XBL/PIL already recorded (ADSP etc.) | — |
| `wpss: scm is_supported smc 0x02000207 …` | Success; raw res logged (a 1 = TZ PIL supports PAS 6; field order not verified) | error = SCM path problem, read raw res |
| `wpss: scm query(before) smc 0x0200021a …` | Success with "not loaded" value (0) | Error = **fn 0x1A unsupported on ruan's TZ** → E2 relies on the SMP2P-only path |
| `wpss: qmp open state 4` / `qmp load_state wpss on: state 4` | AOP took load_state | -1 bad descriptor / 5 not taken: QMP RAM or doorbell wrong, PAS may still pass |
| `wpss: ProcessPilImage(FULL_WPSS) = Success in N ms` | **E1 core pass**: PAS init/auth_and_reset accepted Xiaomi's signed WPSS | `Load Error`: see `wpss: dbg` lines (PILDxe's own text if its log lands in the Log Buffer) and the cases below |
| `wpss: imem after [i] 'wpss' base 0x85300000 size 0x…` | PILDxe recorded the image | missing = load failed before post-load |
| `wpss: scm query(after) …` | value > 0 → **qcsubsys TZ check will say "loaded"** | 0/error → E2 needs the SMP2P path |
| `wpss: smp2p t+N ms: rc 0 slave-kernel 0x2` (bit1 ready) | WPSS firmware runs and created item 617; bit0 clear = **qcsubsys SMP2P check passes** | rc -207 for 3 s: WPSS did not boot (no rails: expected risk, then port RPMh cx/mx + WCN VRMs from macOS), bit0 set = WPSS crashed (fatal) |
| `wpss: E1 done`, then `bootloader mark rc=0`, back in fastboot | run complete | no log + reset to fastboot = SoC reset during PAS (mark was set first); read the panel photo for the last `wpss:` line |
Load Error causes to tell apart (no device data yet, I): "not supported in retail" (cfg edit missing), "Mount partition" (no `modem_a` label: slot b
active → change PartiLabel), "Failed to load ELF/metadata" (path), "Failed to PAS authenticate" (TZ refused: signature/region), "Resv start … does not
match ELF" (carveout). PILDxe returns only EFI_LOAD_ERROR, so the dbg lines are the only detail.
(Corrected in section 11: "Image load region in IMEM is full" is not fatal, and the IMEM table is never read by PILDxe; the
`wpss: dbg` scan could never see PILDxe's text in a RELEASE build. wpss2 replaces it with `wpss: pil|` lines.)
Hang at `wpss: ProcessPilImage(FULL_WPSS) ...` (no further line for > 1 min): RuanTest has the BDS watchdog off, so hold Power (or wait for the
BDS 3600 s backstop); the bootloader mark is already set, so the tablet lands in fastboot. Photo the panel first: it is the only log.
Build hygiene (V): the shared tree carried `RUAN_WIFI_WPSS 1` + the cfg edit only 09:03-~09:06; the display agent's images (uefi-dpudump 09:10,
uefi-scale-touch 09:12) were built after the revert and the shared RuanTest.efi (09:11:58) has no `wpss: E1` string. uefi-wpss.img came from a
fresh Build in the private tree at 09:15 (RuanTest without the DPU code). `patch -p1 --dry-run` of wpss-e1.patch in uefi-ruan: clean (09:2x).
Rollback: none needed (RAM only); a power-off clears the WPSS.

## 9. E2 procedure (staged 2026-12-03, NOT run; run only after E1 passed)
**Gate:** E1 (section 8) showed `ProcessPilImage(FULL_WPSS) = Success` **and** a `slave-kernel` value with bit0 clear. If E1's
`query(after)` was 0/error **and** no ready bit came, do not run E2: qcsubsys would then decide "not loaded" and ask qcpil to PAS-load
the WPSS a second time on top of the running one (TZ refusal or SoC reset, I).
**Second gate (§10.2, lpass side effect):** read the ADSP dump (session step 2b) first. `adsp: glink lpass … no item 478` = harmless.
Item 478 with a non-zero tx tail = qcglink will reset our indices under a live ADSP session: E2 is still fine as a RAM-only
experiment, but note battery/charging values (Ruan Fixes) before and after, so an ADSP problem is not mistaken for a WPSS one.
Not acceptable for a daily image until the edge-skip patch of §10.2 is verified.

**What is staged**
- Image `/DATA/tank/ruan-win/out/uefi-wifi.img` (2170880 B, sha256 `b05c43e3…bfbf6747b`, rebuilt 2026-12-03 17:15 with BKL0's SE4 range (second SY7758), log `out/wifi-build3.log`; before: 11:46 with the §10 additions, `4cd3d272…ec72ca7`) = uefi-daily (same
  shared-tree sources: TOUCH+BAT0+BTN0+BKL0 nodes, USB host + OTG, GOP modes, DPU scale) + **DSDT_WIFI** (`AcpiTablesWIFI.inf`, same
  FILE_GUID …06CD) + RuanTest `RUAN_WIFI_WPSS 2`: after FindUfs it sets the bootloader mark (if `fastboot_on_reset`), runs the E1
  `WifiWpssRun()` (log lines still say "E1"), then the normal menu → Windows. uefipil.cfg as E1 (`FULL_WPSS` in `[RETAIL]`, path
  `\image\qca6750\wpss`). Private tree `/DATA/tank/ruan-win/uefi-wifi` (rsync of uefi-ruan without .git/Build/.venv, DeviceBuild.py
  `GetRequiredSubmodules` → [], built with uefi-ruan's .venv). Shared tree untouched. Durable copy: `windows/uefi/wpss-e2.patch`
  (supersedes wpss-e1.patch: E1 = `RUAN_WIFI_WPSS 1`, E2 = 2, default 0; `patch -p1 --dry-run` in uefi-ruan is clean) + AcpiTablesWIFI.inf
  = AcpiTablesTOUCH.inf with DSDT_WIFI.aml.
  SMMU pass-through for SIDs 0x1C00/0x1C01 is in the image but **off** (ruan.cfg `wifi_smmu=1` turns it on for W3, §10.4); not in it:
  RPMh/WCN rail votes (E1 shows if needed). Extra log lines `wpss: glink before/end` (§10.2).
  Memory map (V, MemoryMapLib.c): "WLAN FW" 0x82A00000+0xC00000 (QWLN MSA) and "PIL Reserved" 0x84B00000+0x1C900000 (wpss_region) are
  both reserved, uncached: Windows never gets those pages.
- Drivers `/DATA/tank/ruan-win/wifi/e2/` (13 packages, 16 MB, SHA256SUMS), rebuilt by `windows/drivers/wifi-e2/build-e2.sh`:
  unchanged with Qualcomm's WHQL catalogs: qcscm, qcrpen, qcpil, qcglink7280, qcipcrouter7280, qctftpkmdf, qcpdsr, qcsubsys7280;
  test-signed new catalogs: **qcipcc7280** (patched .sys), **qcpilext7280**, **qcsubsys_ext_wpss7280**, **qcwlan_ext_wpss7280**
  (3 INF patches in windows/drivers/wifi-e2/*.inf.patch), **qcwlan7280** (lisa .sys, INF + `enableSMMU 0` (§10.4), ruan wpss.mbn/bdwlan.elf+.e01-.e07/regdb.bin/
  Data.msc). `ruantest.cer` at the top.

**qcipcc7280.sys patch** (`patch-ipcc.py`, all V by disassembly unless tagged): table at .data 0x1400060E0 = {entries ptr, count 4,
self client 8, base qword (file 0x44F0), mapped VA, offset}; MmMapIoSpaceEx(base, 0xFD000, 0x204) at 0x140003B60; register address =
base + ((proto<<6) + client)<<12 + reg, regs SEND 0xC / RECV_ID 0x10 / CLEAR 0x1C as Linux qcom-ipcc. Entries 0x18 B {u16 proto,
u16 signals 0x20, u8 clients 0x19, u8 enabled, …}; Attach fails (-7) if `enabled` = 0 (0x140002944). The driver creates exactly 4
interrupts (loop to 4 at 0x140002648), IRQ numbers come from ACPI. Init (0x140002EA8) drains only protocol 0 for clients 0-0x18.
**garnet's own IPCCDxe** (`Binaries/garnet/…/IPCCDxe.efi`, SM7435 = ruan's SoC, table at file 0x9130): protocol 0 MPROC base
**0x0ED10000** IRQ 0x105, protocols 1-3 at **0x400000 (+0, +0x40000, +0x80000)** IRQ 0x106/0x107/0x2EA, 0x1B clients; no HW-version
read. lisa's IPCCDxe (Kodiak) reads base+0xFC000 for the version, like the Windows driver. Patches:
| File off | Old → new | Why |
|---|---|---|
| 0x44F0 | 0x400000 → 0x0ED10000 | MPROC base (APSS 0xED18000 = DT ipcc) |
| 0x2F8C | `cbnz w9` → `b` (0x140003B8C → 0x140003BC0) | skip the version read at base+0xFC000 = 0xEE0C000 (not IPCC on parrot, I); same path as the driver's own "no HW" flag, sets entry+0x12 = 1 |
| 0x452D/0x4545/0x455D | enabled 1 → 0 | protocols 1-3 live at 0x400000 on parrot, one base cannot express it; nothing on the WPSS path uses them |
Then remove the Qualcomm signature, test-sign (PE checksum rewritten, checked 0x10039), new catalog. The 4 ACPI IRQs stay (0x106/0x107/
0x2EA now V from garnet). Residual risk (I): an IRQ on 0x106/0x107/0x2EA would make the DPC read base+(p<<18)… (not parrot IPCC); no
signal on those protocols is enabled by anyone, so it should not fire.

**INF changes** (I = meaning from names/comments, not traced in code):
- qcpilEXT7280: Kodiak SubsystemLoad entries removed (lisa ADSP 0x85800000 is inside ruan's wpss_region, VENUS 0x89800000 inside
  cdsp_region, …); **PGCM = 0x85300000/0x1900000** (only wpss_region); `HypProtectionEnabled 0` (Gunyah); `DoNotReturnMemoryToHLOS 1`
  (qcpil imports MmAddPhysicalMemory, I); IMEM 0x146AA000+0x94C kept (= PILDxe's ImageLoadInfoBase, V in section 8).
- qcsubsys_ext_wpss7280 `[SUBSYSReg]`: `UefiLoadedSubsysDetectionStatus 0`, `SubsysUefiLoadedImageAction 1`, `UefiLoadedImageTZProcID 6`.
- qcwlan_ext_wpss7280: `SubsystemLoad\WPSS MemoryAddress 0x85300000` (lisa 0x9AE00000), ruan wpss.qdb.
- Not changed: qcglink7280 `TZ_WONCE_PA 0x1FD4000` is ruan's value too and `IPC_REGISTER_PA` is only mapped (V, §10.3); qcsubsys
  `WaitForVolStartupAppComplete 1`; RWPS.bin (lisa PEP blob, no PEP0 here). SBTD (QCOM06E5 = qcSubsysThermalMgr) has no driver: stays "Unknown device".

**Run** (tablet on this PC's USB; Pro installed, SSH works, testsigning on, ruantest.cer already in Root + TrustedPublisher from the
touch/battery setup; vbat ≥ 3800 mV):
1. Boot the daily image as usual (`fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-daily.img`). It has no Wi-Fi ACPI nodes, so
   staging is inert there.
2. Copy and stage (from this PC; `<ip>` from Ruan Fixes → Remote access):
   ```
   scp -i /DATA/tank/ruan-win/ssh/ruan_ed25519 -r /DATA/tank/ruan-win/wifi/e2 ruan@<ip>:C:/ProgramData/ruan/wifi-e2
   ssh -i /DATA/tank/ruan-win/ssh/ruan_ed25519 ruan@<ip>
   cd C:\ProgramData\ruan\wifi-e2
   certutil -addstore Root ruantest.cer & certutil -addstore TrustedPublisher ruantest.cer
   rem sshd's default shell is cmd. Extensions first, then the base drivers bottom-up. qcwlan7280 NOT yet (step 5).
   for %d in (qcpilext7280 qcsubsys_ext_wpss7280 qcwlan_ext_wpss7280 qcscm qcrpen qcipcc7280 qcglink7280 qcipcrouter7280 qctftpkmdf qcpdsr qcpil qcsubsys7280) do pnputil /add-driver %d\*.inf
   pnputil /enum-drivers > C:\ProgramData\ruan\wifi-e2\staged.txt
   ```
   Every line must say "Driver package added successfully" (12 times). A signature error on one of the test-signed five = cert
   missing; on a WHQL one = a broken copy (check SHA256SUMS).
3. Restart Windows (lands in fastboot with `fastboot_on_reset=1`), then `fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-wifi.img`.
   The panel shows the `wpss:` lines (≈4 s), then the menu; take "Windows (USB host)". PnP installs the staged packages on the new
   ACPI devices during this boot (IPCC is boot-start: it may ask for one more restart → again with uefi-wifi.img).
4. Over SSH:
   ```
   pnputil /enum-devices /problem
   pnputil /enum-devices /class System /drivers | findstr /i "QCOM 0AE2 06C2 0A84 Status Problem"
   powershell "Get-PnpDevice | ? InstanceId -match 'QCOM|WPSS' | ft -a Status,Class,FriendlyName,InstanceId"
   ```
5. Only when step 4 shows WPSS without a problem code (E2 pass): `pnputil /add-driver qcwlan7280\qcwlan7280.inf /install`
   (W3: binds the QWLN child; boot uefi-wifi.img with ruan.cfg `wifi_smmu=1` for it, §10.4/§10.5; a DMA fault here is a W3 result, not E2), then
   `netsh wlan show drivers`, `netsh wlan show interfaces`, `netsh wlan show networks`.

**Success looks like:** Device Manager → System devices: Qualcomm IPCC, GLINK, IPC Router, PIL, SCM, RPEN, "Qualcomm(R) Wireless
Processor Subsystem Device" all **without** a yellow mark (`pnputil /enum-devices /problem` lists none of them; SBTD may stay
unknown); a child `WPSS\VEN_QCOM&DEV_0A28` ("WLAN Device") appears; then (W3) Network adapters shows the Qualcomm WCN6750 WiFiCx
adapter and `netsh wlan show drivers` prints a Qualcomm driver with "Radio types supported", `netsh wlan show networks` lists SSIDs.
WPSS OK but no QWLN child, or QWLN with Code 10 = W3 problem (SMMU bypass, MSA region, firmware branch), not E2.

**Capture on failure** (copy back with scp):
- `pnputil /enum-devices /problem /drivers > C:\ProgramData\ruan\wifi-e2\problem.txt`; per failing device
  `powershell "Get-PnpDeviceProperty -InstanceId '<id>' DEVPKEY_Device_ProblemCode,DEVPKEY_Device_ProblemStatus | fl"`.
- `C:\Windows\INF\setupapi.dev.log` (the part after the uefi-wifi boot), `wevtutil qe System /c:200 /rd:true /f:text > sys.txt`
  (Kernel-PnP 411/219, qcsubsys events).
- Bugcheck: `C:\Windows\Minidump\*.dmp` and `C:\Windows\LiveKernelReports\` (read the stop code + faulting module; qcipcc7280 →
  IPCC patch; qcpil → INF regions; qcsubsys → detection path). A bugcheck before the desktop: the panel photo, then rollback.
- The UEFI side: choose "PC link only" in the uefi-wifi menu once, fetch the RAM log (`tools/ruan-fetch.py`) and keep the `wpss:` lines.
Meanings: IPCC Code 10 = interrupt/patch problem; GLNK Code 10/hang = SMEM/IPCC (check IPC_REGISTER_PA); WPSS event
IMAGE_CRASHED_IN_UEFI = slave-kernel bit0 set; IMAGE_NOTLOADED_IN_UEFI = TZ query and SMP2P both said "not loaded" (then qcpil tries
its own PAS load: look for a reset). WPSS needing a restart (LOADED_IN_UEFI_NEED_RESTART) = Action value not read: check
`HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\VEN_QCOM&DEV_0AE2&SUBSYS_IDP07280\0\Device Parameters` vs the driver's software key.

**Rollback:** boot `uefi-daily.img` again: its DSDT has none of the Wi-Fi devices, so no device of the set starts. But after one
uefi-wifi boot the services exist and **qcipcc (Start 0, boot) and qcscm (Start 1, system) still load their DriverEntry** under daily
(the other 11 are demand-start). qcipcc maps/drains IPCC only from the device path (0x140002860 is called from 0x140001A74/0x140002228 in
.text, not INIT; I = those are EvtDeviceAdd/PrepareHardware), so a daily boot should not touch IPCC. If a boot still bugchecks in one
of them: over SSH `sc config qcipcc start= disabled` (same for the qcscm service), or offline from WinPE `reg load HKLM\o
W:\Windows\System32\config\SYSTEM` + `reg add HKLM\o\ControlSet001\Services\qcipcc /v Start /t REG_DWORD /d 4 /f` + `reg unload HKLM\o`.
To remove the packages: `pnputil /enum-drivers` → for each oemNN.inf whose Original Name is one of the 13
(qc*.inf, QcTftpKmdf.inf): `pnputil /delete-driver oemNN.inf /uninstall /force`. RAM-only on the UEFI side: a power-off clears the WPSS.

## 10. E2 unknowns resolved by static analysis (2026-12-03, no device)
Tags: **V** = read in code/data here, **C** = consistent across two independent sources, **I** = inference. File offset = VA − 0x140000C00
for `.text` of the lisa drivers (raw 0x400 ↔ VA 0x140001000); ruan UEFI .efi: file offset = VA. Tools: llvm-objdump, `/tmp/qcre*` (not kept).

### 10.1 qcpil.sys: does it clear or re-protect its pool at start? **No** (V). The value that matters is `DoNotReturnMemoryToHLOS`.
lisa `qcpil.sys` (sha256 c221263c…1dc6).
- Registry: table built at 0x140014788 (`HypProtectionEnabled` → ctx+0x98, `DoNotReturnMemoryToHLOS` → ctx+0xb0); PGCM/IMEM values go to
  callback 0x140014300. Per-subsystem `SubsystemLoad\<name>` readers 0x14004b030/0x14004b970 (Reservation/Alignment/Address/Attribute).
- **PGCM is bookkeeping only** (V): 0x140014444-0x140014540 stores {base, size} and adds a free-list node (0x140007448). No map, no
  zeroing, no SCM. Every SCM wrapper (PAS 0x02000201/202/205/206, hyp-assign 0x02000C16, query 0x0200021A) is reachable only from
  EvtIoDeviceControl 0x1400488f0 (V for direct calls; calls through WDF pointers not traced).
- **The only start-time path that touches the WPSS carveout:** `DoNotReturnMemoryToHLOS 0` → 0x140007c7c → 0x140007628 hands the
  *free* PGCM ranges to Windows with MmAddPhysicalMemory (0x140007868, file 0x6c68). With PGCM = 0x85300000/0x1900000 that would give the
  live WPSS image to the Windows allocator. **Our INF sets 1: keep it** (V).
- **IMEM is wiped at start** (V): 0x1400145d4 maps IMEM 0x146AA000 (MmMapIoSpaceEx 0x1000), 0x140015b98 (file 0x14f98) clears
  10 × 20 B at +0x94C. That erases PILDxe's `wpss` load record. §7 showed the qcsubsys decision reads no IMEM, so harmless (I). Do not
  drop the IMEM keys: the load path uses the pointer they set (ctx+0x88; I).
- `MemoryAttribute` (V): 0/absent = normal loadable entry; non-zero = carved out of the PGCM free list (0x14004c5c0); 2 = also
  MmAddPhysicalMemory (0x14004cb98). Do **not** add it to WPSS. Init fails if no SubsystemLoad key exists (0x140008504); ours has
  one (`SubsystemLoad\WPSS`, written by qcwlan_ext into the PIL device's key).
- Verdict: staged qcpilEXT INF is safe (no change). The only writer of 0x85300000 is a qcsubsys-requested PAS load = the §9 gate.

### 10.2 GLINK attach to a running WPSS
lisa `qcglink7280.sys` (sha256 5feb0c8e…2e4a, "Qualcomm(R) Memory and File System Device": SMEM + SMP2P + GLINK in one driver).
- **Edges are hard-coded, not from the INF** (V): `.data` 0x140021560 (file 0x20160), 4 × 0x38 B: `mpss` host 1 / IPCC client 2,
  `lpass` 2/3, `cdsp` 5/6, `wpss` 13/0x18, FIFO 0x4000 each. The INF only gives SMP2P interrupts.
- **Init, per edge** (loop 0x14000cb54-0x14000cd60, V): 0x14000b850 = SMEM alloc-ex of item **478** (32 B descriptor) and our TX FIFO
  **479** (0x4000) in the apps↔host partition (an existing item is reused); then **zero our tx head (desc[1], 0x14000cbb4) and our rx tail
  (desc[2], 0x14000cbac)** (= Linux glink_smem); IPCC setup; then 0x14000c200: get the remote's FIFO **480**; **link up only if 480
  exists and desc[0] (tx tail = the remote's read index of our FIFO) is 0** (check at 0x14000c284, file 0xb684). Otherwise it waits; the
  RX/IPCC path 0x14000c300 retries the same check. No wait for SMP2P "slave-kernel" here (that is qcsubsys, §7). After link-up the GLINK
  core sends VERSION (I, standard core; the cmd builders are 0x14000b9b0 VERSION, 0x14000b9e0 VERSION_ACK).
- **ruan's own UEFI GLinkDxe uses the same library** (V): edge table file 0xd2a8 (`lpass`, `dsps`, `wpss`, `cdsp`, `mpss`, count 5 at
  0xb824), init loop 0x66f0-0x6ab8 allocs 478/479 and zeroes the same two indices for all 5 edges, incl. **wpss**, at driver start.
  GLinkDxe has no timer event (no EVT_TIMER constant, V), so it reads an edge only when a UEFI client polls a channel on it; no UEFI client
  has a wpss channel (I: PmicGlinkDxe uses lpass only). E1/E2's WifiWpss.c reads SMEM only.
- **Consequence:** when PILDxe boots the WPSS, it finds our FIFO and may queue its VERSION (I); nobody in UEFI reads it, so desc[0] stays
  0 and Windows qcglink links up and handshakes from scratch. **No re-handshake of an old session is needed**, and the WPSS never has to
  restart. Late host: Linux (remoteproc subdevices start after the handover IRQ) and our iPadOS code (RuanWifiWpss.cpp stage 2: PAS 6 →
  SMP2P ready → GLINK IPCRTR, reached DHCP, macos-reuse.md §3) both attach after the WPSS runs (C). Whether the WCN firmware tolerates the
  ~30-60 s gap until Windows loads qcglink is untested (I; nothing in the firmware is known to time out waiting for a host).
- **Failure mode to watch:** desc[0] ≠ 0 before Windows ⇒ qcglink never brings the wpss edge up (IPCRTR/QMI dead, qcwlan fails) unless
  qcsubsys restarts the WPSS (Action 2). **New E2 log lines** (`uefi-wifi.img` only, `LogGlink()` in WifiWpss.c):
  `wpss: glink before: …` (expect "no item 478" only if GLinkDxe skipped the edge, else zeros) and `wpss: glink end: tx tail T head H,
  rx tail t head h, 479 size, 480 size` (+ `first unread rx cmd 0` = the WPSS's VERSION). **Pass: tx tail 0 and 480 size > 0.**
- **Side effect on the ADSP (I, new E2 risk):** the same loop also zeroes our indices on the **lpass** edge, where UEFI's PmicGlinkDxe
  already talked to the ADSP (adsp.md Q2). There desc[0] ≠ 0, so qcglink does **not** link up (no VERSION sent), but the ADSP now sees our
  head/tail reset under a live session. Watch after the E2 boot: charging indicator / Ruan Fixes battery values, and any ADSP crash
  (charging stops). This is the attach-vs-restart question of adsp.md, now forced by qcglink. Fix candidate (not staged, I): start the
  init loop at entry 3 (wpss) so mpss/lpass/cdsp look like an alloc failure (0x14000cb8c → 0x14000cd50: cfg pointer 0, no IPCC):
  0x14000cb38 `add x21,x8,#0x560` → `#0x608`, 0x14000cb44 `mov w24,#0` → `#3`, 0x14000cb48 `mov x19,#0` → `#0x450`. Before staging:
  every reader of ctx+0xb8 must null-check it (c200 does; ISR/SSR paths not checked) and SMP2P init's writes for ADSP/CDSP/modem
  must be known. Do not change host ids instead (SMEM alloc-ex may fall back to the global heap, I).

- 2026-12-03 (adsp-route.md §3): once our UEFI boots the ADSP (uefi-adspboot/adspwin), FIFO 480 exists with desc[0] 0, so qcglink also links up the lpass edge. Wanted for A3, harmless for E2 (I).

### 10.3 SoC physical addresses in the GLINK/SMP2P/SMEM INF (qcglink7280.inf `[Glink_Reg]`)
| Value | lisa | ruan | How used (V) | Verdict |
|---|---|---|---|---|
| `HWMutexReg_PA/Size` | 0x1F40000 / 0x20000 | `syscon@1f40000` 0x20000, hwlock stride 0x1000 (DT 6238-6247) | MmMapIoSpaceEx 0x1400123d0 | same (V) |
| `TZ_WONCE_PA/Size` | 0x1FD4000 / 8 | **0x1FD4000**: ruan SmemDxe (Binaries/ruan, APRIORI) reads the target-info pointer from TCSR 0x01F00000 (file 0x70d0) + 0xD4000/0xD4004 (file 0x70f4/0x70f8), checks magic `SIII` 0x49494953 (0x355c), dead-loops otherwise; UEFI boots ⇒ XBL publishes it there | map 8 B 0x140012504, 64-bit load 0x14001251c = phys of smem_targ_info, map 0x18 B, `SIII` check 0x140012564 (literal file 0x11c44), SMEM base = info+8, size = info+4, map 0x140012598 | same (C) |
| `IPC_REGISTER_PA/Size` | 0x17C0000C / 4 | nothing at 0x17C00000 in ruan-live.dts | size must be 4 (0x14001266c) else init fails; mapped 0x1400126b8 into a {PA,VA} table read only by the exported PA→VA lookup 0x140012850 (SMEM interface table 0x140039bac-0x140039bf0) and unmap; no lisa driver contains the literal 0x17C0000C | mapping only, never read/written by qcglink: **leave** (V; a client asking for this PA would get a VA, I: none does) |
| SMP2P_interrupts 0-3 | modem 1/2, adsp 2/3, cdsp 5/6, wpss 13/0x18, signal 2 | DT smp2p-modem/adsp/cdsp/wpss: same pids and IPCC clients, signal 2 (DT 6256-6400) | — | same (V) |
| SMEM base | (from target info) | 0x80900000/0x200000 (DT 98, uefiplat.cfg 13) | — | found at run time (V) |
Result: **no GLINK/SMP2P INF change needed.** Sweep of all 13 E2 INFs for 7-8 digit hex (V): besides the rows above only qcpilEXT
(PGCM/IMEM, §9/§10.1), qcwlan_ext (WPSS 0x85300000, §9) and **qcsubsys7280.inf `QSM\DHMSS MemClientInfo` "Diag" 0x8B200000/0x600000**
(Kodiak DHMS diag carveout for the QSM device QCOM0A1E, which DSDT_WIFI has). ruan has no reserved-memory node there (Android HLOS
gap between gpu_microcode 0x89E1C000 and mpss 0x8BC00000, V) and it lies inside UEFI's "PIL Reserved" 0x84B00000+0x1C900000 (V,
MemoryMapLib.c 18), so Windows never owns it and no running firmware uses it: left as is (I: QSM only offers it as a diag buffer;
if QSM fails with Code 10 it is not on WPSS's _DEP). IPCC base was patched in the binary (§9).

### 10.4 SMMU for Wi-Fi DMA (W3)
- ruan DT (V): `qcom,wcn6750` (ruan-live.dts 26315-26341) `iommus = <&apps_smmu 0x1c00 0x1>` = **SIDs 0x1C00 and 0x1C01**, `dma-coherent`,
  `qcom,iommu-dma = "fastmap"`, `iommu-dma-addr-pool 0xa0000000/0x10000000`, `smmu_iova_ipa 0xb0000000/0x10000`. The WPSS remoteproc
  (7807-7840) has no iommus. apps-smmu@15000000 (16932): `qcom,skip-init`, 78 context banks, 120 SMRs, handoff SMR 0x800/0x402
  (display). UFS SID 0x20 (7446), USB 0x80 (760).
- lisa (V): its Silicium ACPI set loads Kodiak `IORT.aml` with a named component `\_SB.WPSS.QWLN` → SID 0x1C00 on the SMMUv2 at
  0x15000000, 36-bit; MMU0/qcsmmu7280.inf maps SID 0x1C00 mask 1 to CB 0x35 with stage 1 off ("WLAN driver has S1disabled for BU").
  So WLAN DMA on lisa is untranslated too.
- qcwlan7280.sys (V): NDIS keyword `enableSMMU` (file 0x2aa470, default 1). `SmmuInterfaceRegister` 0x140129e40: with 1 it waits for
  qcsmmu's device interface {36079AE4-78E8-452D-AF50-0CFF78B2F1CA} (KeWaitForMultipleObjects, 60 s at 0x14012a050) and fails; the
  caller (0x140388b0c) logs and continues. With 0 it returns at once. Imports MmAllocateContiguousMemorySpecifyCache +
  MmGetPhysicalAddress = physical-address DMA. The GUID is not in qcsubsys/qcpil.
- **What we provide** (no IORT, no MMU0/qcsmmu, no PEP):
  1. `qcwlan7280.inf` `[roam.reg]`: `HKR, , enableSMMU, 0x00010001, 0` (new `drivers/wifi-e2/qcwlan7280.inf.patch`, build-e2.sh,
     `/DATA/tank/ruan-win/wifi/e2` rebuilt, test-signed catalog).
  2. UEFI pass-through for 0x1C00 and 0x1C01: `WifiSmmuBypass()` in WifiWpss.c with macOS `SmmuBypass.h` (top context bank as an
     S1-bypass bank, lowest free SMR, S2CR before SMR, read-back; refuses a masked/conflicting existing match, so the UFS/USB/display
     SMRs cannot be touched; single LDR/STR per access because Gunyah emulates them). iPadOS ran this sequence for the same SIDs and reached
     DHCP (macos-reuse.md §3, C). Logs `wifi-smmu: idr…`, `wifi-smmu before/after: smr[i]=… s2cr=…`, `wifi-smmu: stream 1c00 slot … : ok`.
     **Opt-in:** ruan.cfg `wifi_smmu=1` (default 0), so E2 runs exactly as staged; W3 adds the key, no rebuild. Durable copies:
     `windows/uefi/RuanTest/{WifiWpss.c,WifiWpss.h,SmmuBypass.h}` + `windows/uefi/wifi-smmu.patch` (RuanCfg.h key, RuanTest.c call,
     .inf; applies after wpss-e2.patch).
- Not checked (I): what XBL leaves in the SMRs for 0x1C00/0x1C01 (logged by the image; a masked boot mapping makes the planner refuse
  with "conflicting stream mapping"), whether the top bank is one Gunyah reserves, and whether the WCN firmware still expects the
  `smmu_iova_ipa` window. Risk: an SMMU access Gunyah rejects resets the SoC before Windows (RAM-only; lands in fastboot).

### 10.5 What changed for the next session
- `out/uefi-wifi.img` rebuilt (sha256 `4cd3d272fe5ba5058d5c210399ccb7058f254dad0c0905324b187c5d9ec72ca7`, log `out/wifi-build2.log`; superseded 17:15 by `b05c43e361417e677d37c2c0084d687fc8d2648fce610bc8787c4dcbfbf6747b` = same + BKL0 SE4 range):
  + `wpss: glink` lines, + `WifiSmmuBypass()` behind `wifi_smmu=1`. E1 image (`uefi-wpss.img`) unchanged.
- E2 driver set rebuilt: only `qcwlan7280.inf` changed (enableSMMU 0); all catalogs re-signed (signatures carry a timestamp).
- E2 reading adds: `wpss: glink end` tx tail must be 0 (else stop: GLINK will not come up, §10.2). After Windows is up: battery/charging
  still alive (lpass side effect, §10.2).
- ruan.cfg parses per line (RuanCfg.h `Bad++` per unknown key, rest applies, V): other images just log "1 bad line(s)" for
  `wifi_smmu`, so the key can stay on the shared ESP.
- W3 (step 5 of §9): put `wifi_smmu=1` into ruan.cfg on the ESP before the uefi-wifi boot that installs qcwlan7280; check the
  `wifi-smmu: stream 1c00 … ok` and `1c01 … ok` lines in the panel/RAM log.

## 11. E1 result and `uefi-wpss2.img` (2026-12-03, wpss2 staged, NOT run)
**E1 result** (`logs/20261203-170836`): `ProcessPilImage(FULL_WPSS) = Load Error in 2 ms`, is_supported(6) = 1, SCM 0x0200021A
**Unsupported** (also for PAS 1 in the ADSP dump `logs/20261203-170158`), QMP load_state taken (state 4), IMEM table random, no
SMP2P item 617, 0 PILDxe lines.

**Why 2 ms** (V, disassembly of `Binaries/ruan/.../PILDxe.efi`, sha256 87e26b18…e2ee, file offset = VA):
- The cfg lookup (0x3a8c) and the `[RETAIL]` check pass. A retail name without a cfg dead-loops PILDxe's entry (0x3f40), and the
  protocol was installed.
- `elf_split` = type 2 → ops table 0x135d0. Mount 0x7338 with PartiLabel `modem_a` → Qualcomm GetBlkIOHandles 0x69c0, flags 0x606.
  The label test (0x6d10) does HandleProtocol(**gEfiPartitionRecordGuid FE2555BE-D716-4686-…**) and compares the name at +0x38
  (EFI_PARTITION_ENTRY.PartitionName).
- Our FD builds Mu's PartitionDxe (`Include/DXE.inc`). It installs PartitionInfo and the type-GUID protocol, never that record.
  (Qualcomm's PartitionDxe.efi in Binaries/ruan has it but is not in the FD.) So no handle matches, "Mount partition return …" is
  only logged, op 2 (0x2d8c) fails with "Failed to get MDT size", rc 3, EFI_LOAD_ERROR.
- PartiGuid would not help. Type EBD0A0A2 also matches modem_b and the NTFS `win` partition, and 0x73e8 mounts only if exactly
  one handle matches.
- **IMEM is not the cause.** The base is right (DT `msm-imem@146aa000`, `pil@94c reg 0xc8` = the cfg). The contents are SRAM
  power-on noise: a few bits differ between the two runs. PILDxe counts slots itself (.data 0x183f0, starts at 0) and never reads
  the table. "Image load region in IMEM is full" (0x3648) is post-load and falls through to success.
- **Why no PILDxe text.** DebugPrint 0x92cc (fixed mask 0x80000400) writes through the "SerialPort Lib" shim from the ShimLibrary
  HOB. That is Silicium PlatformPeiLib's SioLib, and it is SerialPortLibNull in our RELEASE build. No PCD or variable turns it on.
- Safe to mount (V): after the match PILDxe ConnectController's the handle (Fat binds; files opened read-only, mode 1). The
  logfs black-box writer (0x72ac) runs only for the label `logfs`.
- Firmware (V, `wifi/fw/rom/qca6750/wpss.mdt`): PT_LOAD span 0x85300000-0x86C00000 = the cfg carveout exactly. Segment 11 has
  filesz 0 (no .b11 needed); b00-b10 and b12 exist.

**wpss2 changes** (`windows/uefi/RuanTest/WifiWpss.c`, copied with WifiWpss.h + SmmuBypass.h into the private tree
`/DATA/tank/ruan-win/uefi-wpss`; `RUAN_WIFI_WPSS 1`, uefipil.cfg as E1):
1. `PartRecordAdd(L"modem_a")`: the one GPT partition named modem_a gets gEfiPartitionRecordGuid (interface = its
   EFI_PARTITION_ENTRY) for the ProcessPilImage call only, removed right after. Only this handle, because other Qualcomm drivers
   also look up partitions by label (FE2555BE consumers in Binaries/ruan: TzDxeLA, EnvDxe, UFSDxe, SPSSDxe, QcomChargerDxeLA,
   GpiDxe, UsbMsdDxe, PILDxe). It refuses (no record) unless exactly 1 match.
   No side effect on install (V): in all 8 FD consumers (UFSDxe/UsbMsdDxe = the .patched.efi) every reference to the GUID feeds
   HandleProtocol (gBS+0x98); none registers a protocol notify (gBS+0xA8) on it.
2. PILDxe's own text: base = ProcessPilImage − 0x16F8, checked (protocol at base+0x18198, "PILDxe" at base+0x134C0). Its cached
   SerialPort Lib pointer (base+0x1B080) points at a buffer writer for the call and is restored after. Lines print as `wpss: pil| …`.
3. The 200 B IMEM table is zeroed before the load, so `imem after` shows only PILDxe's record.
Image `/DATA/tank/ruan-win/out/uefi-wpss2.img`, 2166784 B, sha256 `85e1fc6cd753fce5e37c55496c1120f1dab12fa1f8c76cde23f1e142610f6ac4`,
log `out/wpss2-build.log`. RAM-only as E1; the bootloader mark is set before WifiWpssRun.

**Run:** `tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-wpss2.img`, then `grep '^wpss' logs/<newest>/log.txt`.
- `partition 'modem_a': 1 match(es)` and `partition record on 'modem_a': Success`. 0 matches = the label differs (stop, report).
- `pil|` lines name any failing step: "Resv start …" (carveout), "Failed to read …" (path), "Failed to PAS authenticate and reset
  subsys <status>" (TZ refused the image).
- Pass as section 8: `= Success`, `imem after [0] 'wpss…' base 0x85300000`, then a slave-kernel ready bit. Reading ~6 MB from UFS
  takes hundreds of ms, so a 2 ms result again means the mount still failed.
- `pil|` text is buffered and printed after the call. If PILDxe dead-loops inside (its ASSERTs are `b .`, e.g. 0x3508, 0x3f40), the
  panel stops at `ProcessPilImage(FULL_WPSS) ...`: section 8's hang procedure, the photo is the only evidence.

**E2 with SCM fn 0x1A Unsupported** (decision tree):
- qcpil worker 0x14000ee10 (V): succeeds only when the qcscm reply word 0 is 1 (0x14000f15c); the value is word 1. Any other reply
  or an IOCTL error returns a failure status (0x14000f214, 0x14000f258). So "success, value 0" needs Windows qcscm to pass back
  stale registers with word 0 = 1 and word 1 = 0 (I; not checkable without the device).
- qcsubsys 0x1400da9f4 (V): qcpil failure → 0x1400daaf8 → the SMP2P-only check (section 7, steps 3-6). Success with value 0 →
  f70 = 0, "not loaded", and qcpil PAS-loads a second time. Step 2 runs only if capability byte +0x44 is set (an ext-driver override
  of ops slot +0x48, 0x1400e52e8; whether the WPSS ext overrides it was not traced).
- **Case A (expected):** the SMP2P "slave-kernel" check decides (bit0 clear within 1 s → IMAGE_LOADED_IN_UEFI). The staged E2 INFs
  (DetectionStatus 0, Action 1, TZProcID 6) stay. **No INF change now.**
- **Case B** (E2 logs IMAGE_NOTLOADED_IN_UEFI although wpss lines showed the WPSS running): qcpil's second PAS init for a running
  PAS 6 should be refused by TZ, giving Code 10 rather than a reset (I). RAM-only; a power-off clears it.
- **Plan B: Windows loads the WPSS itself** (stock lisa: DetectionStatus 1, RUAN_WIFI_WPSS 0). In place: PGCM 0x85300000/0x1900000,
  `SubsystemLoad\WPSS` 0x85300000, HypProtectionEnabled 0, wpss.mbn in the qcwlan7280 package (section 9; which INF value qcpil
  reads the image path from is not traced, I). Missing: the proxy votes lisa gets from PEP (cx/mx; RWPS/qcppx, no PEP0 on ruan) and
  the WCN rails/WL_EN; whether UEFI's cx/mx votes survive ExitBootServices is unknown. Use only if E1 passes and the hand-over fails.
- E2 still waits for an E1 pass. `out/uefi-wifi.img` has the old WifiWpss.c: rebuild it from the durable copy before E2.

## 12. wpss4: the iPadOS WPSS start without PILDxe (`out/uefi-wpss4.img`, 2026-12-03, built, NOT run)
**Why:** wpss2/wpss3 hung inside PILDxe `ProcessPilImage(FULL_WPSS)` after the modem_a mount worked (photo testing/20261203_225103.jpg).
PILDxe sends no WPSS rail votes (section 8). wpss4 drops PILDxe for the WPSS and runs the sequence that reached WPA2 + DHCP on this tablet
in iPadOS rbu185u (macos-reuse.md section 3), with a screen line before each step.
**Source (V):** `macOS/unixnu-ruan/package` RuanWifiWpss.cpp (scm, pasBoot, voteResources), WpssProbe.cpp `start()`, RuanWifi.cpp
`voteVrms` (~318), Qcom{Mdt,Rpmh,Smp2p,Smem,Qmp}.c and QcomScm.h. These files are byte-identical to `/root/unixnu-work/UniXNU-ruan/package`,
and dated 11-21 12:28/16:44, before the rbu185u build at 18:18. There is no QcomScm.c: the SMC is RuanZap.h `ruan_smc_call` (x0-x7),
ported as `ArmCallSmc`. Code: `windows/uefi/RuanTest/WifiWpss.c` `WifiWpssRun` plus the helper copies with an EDK2 stdint shim,
and the INF additions in `windows/uefi/wpss4.patch`. AdspBootRun still uses the PILDxe path (`SubsysBoot`).
**Rebuild note:** any tree that builds this WifiWpss.c (uefi-adspboot/-adspwin, uefi-wifi E2) now also needs
Qcom{Mdt,Rpmh,Smp2p}.{c,h} + QcomScm.h copied and the `wpss4.patch` INF lines, or it will not compile.
**Build:** private tree `/DATA/tank/ruan-win/uefi-wpss` (`RUAN_WIFI_WPSS 1`, built with uefi-ruan's .venv). Log `out/wpss4-build.log`:
0 compiler/linker diagnostics (wpss3 baseline is also 0; the 51 "Error 1 (ignored)" lines and 1 DSC note are in both).
Image `/DATA/tank/ruan-win/out/uefi-wpss4.img` is 2170880 B (= wpss3), sha256 `5a444dbf439c3296e2453586bb8b32236b4ee0d46764d6c17fd58fac2ac65463`.
It holds the 112 B BootShim plus the fresh FD (byte-compared), and FVMAIN's RuanTest.efi has the 36 `wpss[N]` strings.
**Host check (V):** QcomMdt over the PC copy of the modem_a files `wifi/fw/rom/qca6750/wpss.b00-.b12`:
- the metadata (headers + hash, 4844 B) equals `wpss.mdt` byte for byte;
- relocatable, span 0x1900000;
- 11 load segments (7,856,509 B) all fit the carveout.

**Flow** (RuanTest `RUAN_WIFI_WPSS`): PMIC bootloader mark, `WifiWpssRun`, seal log, USB log window 90 s, mark + reset to fastboot.
There is no Windows boot and no menu. RAM-only: modem_a is only read (FAT opened read-only, which writes nothing), and nothing else touches UFS.

**Steps in execution order.** Numbers are the task's; 5 runs before 4 because `start()` makes the SMP2P out item before PAS.

| Screen line (before) | Does | Result line / pass |
|---|---|---|
| `wpss: smp2p before: rc -207` | item 617 absent | rc 0 = something already started the WPSS |
| `wpss[1] AOSS QMP load_state wpss on ...` | E1's QmpLoadState (0xC300000, IPCC client 0 signal 0) | `qmp load_state wpss on: state 4` |
| `wpss[2] cmd-db 0x80860000 copy, RSC DRV2 id 0x…` | 128 KiB cmd-db copy | `wpss[2a] cmd-db rc 0: cx.lvl 0x… idx N, mx.lvl …` |
| `wpss[2a] RPMh TCS1 vote cx/mx ...` | one active request on TCS 1: cx.lvl + mx.lvl at the index of level 384 | `cx/mx vote: rc 0 in N us` (-16 TCS busy, -60 no completion in 100 ms) |
| `wpss[2b] RPMh TCS2 <rail> (0x…) mode 7, <mV> mV, on ...` x5 | smpb7 880, smpe8 1872, smpb8 1256, smpb9 2200, ldob22 1800: writes addr+8 = 7, addr = mV, addr+4 = 1 | `wpss[2b] <rail>: rc 0/0/0` (a failing rail is logged; the run goes on, as iPadOS) |
| `wpss[3] WL_EN gpio36 high: cfg/io before …` | TLMM 0xF124000: io = 2, then cfg = 0x200; 50 ms | `WL_EN after: cfg/io 0x200/0x3` (io bit 0 = input level) |
| `wpss[5] SMEM partition apps<->13, alloc item 616 (340 B) ...` | allocates SMEM item 616 in the apps<->13 partition | `SMEM rc 0, item 616 at +0x… size 340` |
| (no line before) | SMP2P out item: master-kernel, wlan, wlan_soc_wake, wlan_ep_power_s(ave), then IPCC 0x180002 | `wpss[5] SMP2P out 616: 4 entries, doorbell 0x180002 rung` |
| `wpss[4a] …` (several lines) | modem_a by GPT name, FAT, `\image\qca6750\wpss.b00`..`.b12`, split, parse | `modem_a: 1 match(es)`, `open … Success`, `parse rc 0: 13 phdrs, hash #12, load 0x85300000-0x86c00000, relocatable 1, metadata 4844 B` |
| `wpss[4b] SMC 0x42000201 init_image(pas 6, meta 0x…, 4844 B) ...` | x1 0x82 (VAL, RW); metadata is contiguous below 4 GiB, cleaned to PoC | `init_image: x0 0 x1 0x0 OK` |
| `wpss[4c] SMC 0x42000202 mem_setup(pas 6, 0x85300000, 0x1900000) ...` | x1 3 | `mem_setup: x0 0 x1 0x0 OK` |
| `wpss[4d] copy segments to 0x85300000 (+0x1900000) ...` | CPU copy through a 256 KiB bounce buffer (no UFS DMA into the carveout), bss zeroed | `segments copied in N ms` |
| `wpss[4e] SMC 0x42000205 auth_and_reset(pas 6) ...` | x1 1 | `auth_and_reset: x0 0 x1 0x0 OK` |
| `wpss[6] wait for SMP2P in 617 slave-kernel ready (5 s) ...` | polls SMEM every 5 ms; feature/SSR-ack answers ring 0x180002 | `item 617 appeared`, `slave-kernel 0x2 (fatal 0 ready 1 …)`, then the GLINK 478 line |
| `wpss: RESULT PASS: WPSS ready in N ms` / `RESULT FAIL at step X`, then `wpss: wpss4 done` | summary | — |

All SMCs use the same layout as iPadOS `scm()`:
- x0 = fn (SMC64, SiP, svc 2), x1 = arginfo, x2-x4 = args, x6 = session.
- If x0 is 1 (INTERRUPTED), the call resumes with fn 1 and the returned x6.
- If x0 is -12 (EBUSY), it retries up to 20 times at 30 ms.
- OK means x0 0 and x1 0.

This matches Linux `qcom_scm_pas_*` (init_image ARGS(2, VAL, RW), mem_setup ARGS(3), auth_and_reset ARGS(1)).

**Deviations from iPadOS** (polled UEFI with live interrupts):
- No IPCC RECV_ENABLE: SMEM is polled, and an unhandled IPCC SPI 229 could storm.
- No TCSR mutex for the 616 alloc: 0x1F43000 is not in MemoryMapLib, and nobody else writes apps<->13 while the WPSS is off.
- RPMh is sent at TPL_HIGH_LEVEL. It waits for the TCS to be idle first, as RuanTouch.c does. The TCS IRQ_ENABLE bit is set only for the request, then restored.
- VRMs are voted before PAS (iPadOS voted them after ready).
- No PAS shutdown and no cx/mx unvote on failure or handover: the reset that follows clears everything.
- Item 616 is now created by UEFI. For E2, qcglink/qcsmp2p must accept an existing 616, as Linux does for -EEXIST (I).

**Run:** tablet in fastboot on this PC's USB, vbat ≥ 3800 mV, nothing else running on it:
```
fastboot -s <redacted> getvar battery-voltage
cd "/DATA/tower/Projects/Redmi Pad Pro 5G/windows" && tools/ruan-test.sh /DATA/tank/ruan-win/out/uefi-wpss4.img
grep '^wpss' logs/<newest>/log.txt
```
**Reading a failure:**
- **Hang:** photograph the panel; its last `wpss[N] ... ...` line is the step that hung. Then hold Power: the bootloader mark is already set, so the tablet lands in fastboot (section 8). A hang in 4b/4c/4e is inside TZ. In 2a/2b it is RPMh (the 100 ms timeout makes a hang unlikely there).
- **Reset with no log:** the bootloader mark is set first, so the tablet lands in fastboot; read the camera frames for the last line.
- **Non-zero x0 in 4b:** the signature or metadata was refused (try iPadOS `ruan-wifi-order=1`: segments before init_image).
- **Non-zero x0 in 4e:** auth failed or the rails are not right.
- **`no item 617 in 5 s`:** the WPSS did not start (compare rails and QMP with rbu169p).
- **`fatal 1`:** the `wpss[6] crash:` line has the SMEM 626 reason.
**Unverified:** everything on the device. No step of this UEFI port has run yet, including whether RpmhDxe is idle on TCS 1/2, whether
TZ accepts PAS from UEFI EL1 after PILDxe has loaded, and whether FAT binds modem_a without PILDxe's ConnectController.

## Sources
lisa repo + Silicium-ACPI lisa DSDT (above); ruan-live.dts lines 116-131, 6222, 6394, 7807-7840, 16073, 26288-26360;
macOS/unixnu-ruan/package/{RuanWifiWpss.cpp, RuanBluetooth.cpp, BluetoothFirmware.c, SmmuBypass.h, Qcom*.c};
b40 `NON-HLOS.bin`, `BTFM.bin` (work/release/OneUI8.5-ruan-v2.5-b40-20261110/images).

## 13. W1 PASS on the device (2026-12-04 00:25, `out/uefi-wpss6.img`, sha256 4b5c7097…)
Log `windows/logs/20261204-002454/log.txt`. iPadOS rbu185u sequence in RuanTest (QMP load_state, RPMh cx/mx 384 + 5 WCN VRMs, WL_EN gpio36,
SMEM 616 + SMP2P out, PAS 6 raw SMC) → `slave-kernel 0x6` (ready + handover, no fatal) **39 ms** after auth_and_reset; WPSS already queued a
GLINK VERSION on rx (head 8).
**Root cause of every earlier PAS hang (PILDxe wpss2, ScmDxe wpss5, raw SMC wpss4 = INTERRUPTED forever):** SPI 229 (INTID 261) was
enabled and pending at the GIC distributor with no UEFI handler, so TZ yielded on every resume. wpss6 masks enabled+pending SPIs at GICD
0x17200000 only around the PAS calls and re-enables them after (WifiWpss.c `GicQuiet`). Identify INTID 261 later (likely IPCC/AOSS from the
QMP reply). The same applies to the ADSP boot (adsp-route.md) and the GPU zap (SCM) path.
Durable source: `windows/uefi/RuanTest/WifiWpss.c` (+ RuanTest.wpss.inf). Private tree /DATA/tank/ruan-win/uefi-wpss.
Next: E2 (Windows side) — boot Windows with WPSS left running (uefi-wifi image rebuilt from this code), then the lisa driver chain (§9).

## 14. E2b: WPSS Code 31 / 0xC000003B = qcsubsys needs Qualcomm's PEP (2026-12-04, static RE, no device)
Device result: every base device Started, `ACPI\QCOM0AE2` Code 31 (CM_PROB_FAILED_ADD), status 0xC000003B (STATUS_OBJECT_PATH_SYNTAX_BAD).
Binary: lisa `qcsubsys7280.sys` sha256 a53897d4…6305e8. Tools: llvm-objdump + Python call-graph/xref scripts over `.pdata` ranges (/tmp/qcs14, not kept).
VAs; `.text` file = VA − 0x140000C00, PAGE file = VA − 0x140003000. V = read in code, C = consistent across sources, I = inferred.

**Path to the failure (V):**
- DriverEntry 0x140100000 → WdfDriverCreate (table +0x3A0): EvtDriverDeviceAdd = **0x1400C3490**. It queries a device property (WDF table
  +0x3F8, property 0) and compares it (RtlCompareUnicodeString, case-insensitive) with the device descriptions in the table at .data 0x140072200: "Qualcomm Wireless Processor Subsystem
  Device" (also ADSP, CDSP, Sensor) → **0x1400BBE80**; Service Manager (QCOM0A1E) → 0x1400A6640; Dependency Device (QCOM0A20) → 0x1400B3600.
- 0x1400BBE80 calls **0x14000D3C0 at 0x1400BD7E4** unconditionally (no registry/context flag before it, only the success of the
  preceding WDF call); a negative status jumps to the AddDevice fail path 0x1400BC028 (`tbz w0,#31` at 0x1400BD7EC, trace msg 0x2F).
  The QSM and SSDD handlers do not reach 0x14000D3C0 (call-graph walk), which is why QCOM0A1E/0A20 Started and WPSS did not.
- 0x14000D3C0 = "push RWPS.bin to PEP": 0x14000C8C8 opens the PEP, 0x14000CB50 makes an I/O target, 0x14000D0B8 queries interface
  {A0E1DD36-DFB9-4C0E-BBAA-78F0746BE181}, 0x14000BFE0 reads `Resources\BinaryPath`, 0x140009C48 + 0x14000C220 prefix `\DosDevices\`
  (string 0x140053BC0, used at 0x14000C2EC), ZwCreateFile/ZwReadFile and send it to the target. Everything lives on the stack and the
  target is deleted at the end (0x14000D7B8-0x14000D804): no device-context state, so nothing later depends on this call.
- **0x14000C8C8:** `IoGetDeviceInterfaces({55BECA03-BA2C-4FBC-9EFC-EE8ECA56F0C7}, NULL, DEVICE_INTERFACE_INCLUDE_NONACTIVE, &list)`
  (0x14000C97C-0x14000C98C) → `RtlInitUnicodeString(first entry)` (0x14000CA14) → `IoGetDeviceObjectPointer(name, 0x1F01FF, …)` (0x14000CA34).
  This GUID is published by **qcpep7280.sys** only: `WdfDeviceCreateDeviceInterface` (WDF table +0x268) with this GUID at 0x14024E2F0 (V);
  qcscm/qcuart/qcbtfmuart/qcsmmu only consume it. ruan has no PEP0 (DSDT_WIFI drops it on purpose), so the list is empty, the name is "",
  and the object manager rejects an empty name with no root directory as **STATUS_OBJECT_PATH_SYNTAX_BAD** (ObpLookupObjectName, WRK/ReactOS: I).
  qcsubsys contains no 0xC000003B literal (V), and this is the only fatal path in AddDevice that reaches a path-taking API (others: ZwOpenFile/
  IoQueryFileDosDeviceName under 0x1400C0E28, whose failure AddDevice only logs at 0x1400BD350).
- lisa vs ruan (V): lisa DSDT has `Device (PEP0)` `_HID "QCOM0A17"` (+ `_CID PNP0D80`), WPSS `_DEP` lists `\_SB.PEP0` first, QWLN `_DEP`
  PEP0/MMU0/IPC0. Ours: WPSS `_DEP` = PILC GLNK IPC0 RPEN SSDD TFTP PDSR, QWLN `_DEP` IPC0. Bringing qcpep7280 over is not an option
  (Kodiak clock/RPMh tables for the whole SoC).
- **Not the cause:** `BinaryPath = C:\…\RWPS.bin` (DOS path). The driver prefixes `\DosDevices\` itself (above), lisa ships the same `%13%` line,
  and it is read only after the PEP open. RWPS.bin's only consumer is 0x14000D3C0 (sole callers of 0x14000BFE0/0x14000C220, V) = PEP; with the
  patch below it is copied but never read.
- `[SUBSYSReg]` (UefiLoaded*, IgnoreWdog, RPE lists, Interfaces) is an AddReg of `SUBSYS_Device_WPSS_ext.NT`, so it lands in the **driver
  software key** `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e97d-e325-11ce-bfc1-08002be10318}\<NNNN>\WPSS`, not in Device
  Parameters (= `.NT.HW`). **qcsubsys reads them from exactly there (V):** the WPSS config reader is **0x1400C0E28** (called from AddDevice at
  0x1400BD348; its failure is only logged), not 0x1400B1DF0 as §7 assumed (that one belongs to the SPSS handler 0x1400AD780; same context
  fields). 0x1400C1004 `bl 0x14009B998` → 0x14000F378 with **w1 = 2** (0x14009BA2C) → 0x1400E9228 → 0x1400E7650 → WDF +0x180
  (WdfDeviceOpenRegistryKey: device, type, 0x80000000) = PLUGPLAY_REGKEY_DRIVER; handle at [sp+0x18]. 0x1400C1984 loads that handle and
  reads, with subkey = context+4 (the subsystem name, I = "WPSS"): IgnoreWdogEnabled 0x1400C1990, SubsysUefiLoadedImageAction 0x1400C1A28,
  UefiLoadedImageTZProcID 0x1400C1AC0, UefiLoadedSubsysDetectionStatus 0x1400C1B54 (into ctx+0xF74/0xF78/0xF7C, set up 0x1400C10F0-0x1400C1110).
  The device key (0x14009BAD0, w1 = 1, at 0x1400C1870) is used for root values such as IsBugCheckEnabled/DynamicallyObtainedImageConfig.
  So the staged INF is right and needs no move. Check on the device: `reg query "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e97d-e325-11ce-bfc1-08002be10318}" /s /f UefiLoadedSubsysDetectionStatus`.

**Fix (smallest): patch the call, no INF value or DSDT change, no new UEFI image (`uefi-wifi-e2b.img` stays; do not build e2c for this).**
- `drivers/wifi-e2/patch-subsys.py`: file 0xBA7E4 (VA 0x1400BD7E4) `f73efd97` (`bl 0x14000D3C0`) → `00008052` (`mov w0,#0`). Applies to the
  shared WPSS/ADSP/CDSP handler only (AMSS 0x14007D968 and SPSS 0x1400AEC2C call sites untouched).
- `drivers/wifi-e2/qcsubsys7280.inf.patch`: DriverVer 2.0.4056.4400 → **.4401** (only a marker: a WHQL package outranks a test-signed one regardless of
  version, so the WHQL oem28 must be deleted first, see the apply steps).
- `build-e2.sh`: qcsubsys7280 now = stripped signature → patch → test-sign → new catalog (like qcipcc7280). Rebuilt 2026-12-04 01:14:
  `/DATA/tank/ruan-win/wifi/e2/qcsubsys7280/` `.sys` sha256 `f4c6ac8d…6a22abb`, `.inf` `45b017c1…0fb832ab`, `.cat` `4a3a664c…215372dc5`;
  `osslsigncode verify -CAfile ruantest.crt` = Succeeded for .sys, .cat and .sys-against-catalog; unsigned diff vs original = PE checksum
  (0x158-0x159) + the 4 patch bytes only; SHA256SUMS regenerated and checked. Previous set kept in `/DATA/tank/ruan-win/wifi/e2.e2b-12040114`.
  (The other test-signed catalogs were re-signed by the rebuild; content unchanged, the installed copies on the tablet stay valid.)

**Apply over SSH** (Windows booted from `uefi-wifi-e2b.img`; `<ip>` from Ruan Fixes → Remote access):
```
scp -i /DATA/tank/ruan-win/ssh/ruan_ed25519 -r /DATA/tank/ruan-win/wifi/e2/qcsubsys7280 ruan@<ip>:C:/ProgramData/ruan/wifi-e2/
ssh -i /DATA/tank/ruan-win/ssh/ruan_ed25519 ruan@<ip>
pnputil /enum-drivers | findstr /i /c:"qcsubsys7280.inf" /c:"Published"     & rem confirm the WHQL one is oem28.inf
pnputil /delete-driver oem28.inf /uninstall /force
pnputil /add-driver C:\ProgramData\ruan\wifi-e2\qcsubsys7280\qcsubsys7280.inf /install
shutdown /r /t 0
```
`pnputil /restart-device` on QCOM0AE2 alone would not reload the image while QSM/SSDD keep qcsubsys.sys loaded, so restart Windows (lands in
fastboot) and `fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-wifi-e2b.img` again so the WPSS is UEFI-started. Then §9 step 4:
`pnputil /enum-devices /problem`, `powershell "Get-PnpDevice | ? InstanceId -match 'QCOM' | ft -a Status,FriendlyName,InstanceId"`; the
driver version must read 2.0.4056.4401. Rollback: delete the new oemNN (Original Name qcsubsys7280.inf) and re-add the WHQL copy from
`/DATA/tank/ruan-win/wifi/e2.e2b-12040114/qcsubsys7280`.
Next things that can fail (not checked here, I): the UEFI-loaded decision (§7: SCM 0x0200021A was Unsupported in E1, so the SMP2P
"slave-kernel" fallback decides), the Interfaces wait (TFTP/PIL/GLINK, all Started), and PoFx without a Qualcomm PEP (Windows' default handling).

## 15. WPSS Started but no WLAN child (2026-12-04, static RE, no device)
Binary: patched `qcsubsys7280.sys` sha256 f4c6ac8d…6a22abb (identical to a53897d4… except §14's 4 bytes); `qcpil.sys` sha256 c221263c….
Tools: llvm-objdump + Python call-graph/xref/table scripts (`/tmp/qcs15`, not kept). VAs; PAGE file offset = VA − 0x140003000.
V = read in code, C = consistent across sources, I = inferred. WDF table offsets come from the public `wdffuncenum.h` (+0x180 OpenRegistryKey,
+0x268 CreateDeviceInterface, +0x3A0 DriverCreate all match §14, V).

**The gate (V): the child PDO exists only once the WPSS state machine reaches DEVICE_STATE_ENUMERATE_CHILDREN.** It is not created at
AddDevice/PrepareHardware/D0Entry.
- `Desktop\N` is parsed in AddDevice: 0x1400BDB0C → 0x140084048. It opens the device HW key (0x14009BAD0) and then `Desktop`, or `Mobile` when
  `\Registry\Machine\System\ControlSet001\Services\RILAdaptation` exists (0x1400FDBA0; ruan: absent, I). Next 0x1400827C8: WdfCollectionCreate
  into ctx+0x6C8 (0x140082A94), and 0x1400E8CE0 enumerates the subkeys with the per-child parser 0x1400810B0. The parser reads DeviceObjectName,
  then evaluates `QWLN._ADR` (must succeed: 0x140081670) and `QWLN._STA` (0xC0000034 "no _STA" accepted, 0x1400817D0) through
  IOCTL_ACPI_EVAL_METHOD_EX 0x32C018 (helper 0x1400906E0, path "%s.%s"). After that come _HID, DeviceType, SupriseRemoval, SurpriseRemovePD,
  ChildRemoval, WaitForD0Entry, SkipDeviceResetConfig and _UID, then WdfCollectionAdd (0x140082424).
- **Every failure in that chain is silent (V):** the per-child parser always returns 1 (0x140082788). An empty collection is deleted and
  ctx+0x6C8 set to NULL (0x140082BD0-0x140082C24) with STATUS_NOT_FOUND, and 0x140084048 turns that into success (0x140084460). lisa's DSDT
  has the same `QWLN { _ADR Zero }` without _STA (C), so this step should behave the same on ruan (I).
- The children are created by the handler of ENUMERATE_CHILDREN (0x1400CDA20, WPSS handler table 0x140074250 entry 0x1400749D0):
  ctx+0x6C8 NULL → CHILDREN_NOTFOUND (0x13, 0x1400CDC34). Otherwise 0x140089E20 → for each collection item (all of them while the GUID at
  ctx+0x478 is zero) 0x14008A420 → **WdfChildListAddOrUpdateChildDescriptionAsPresent (0x14008A64C)** on the default child list. That list is
  set up in AddDevice 0x1400BC704 → 0x140080E50 (WdfFdoInitSetDefaultChildListConfig, EvtChildListCreateDevice = 0x14008A810).
  This is the only AddOrUpdate call in the binary. A failure inside 0x140089E20 is also swallowed and still reported as ENUMERATED (0x1400CDCC0).

**Which machine WPSS runs (V).** AddDevice selects the descriptor entry by device description from the 4-entry array 0x140071F40 (stride 0xB0;
WPSS = 0x140072150) and stores it at ctx+0xF60 (0x1400BCD10). Fields:
- +0x38/+0x40/+0x48: 3 GUID pointers.
- +0x88 → ctx+0xF69 (= 1).
- +0x90: handler table, WPSS only: 0x140074250 (others use the default 0x140073320).
- +0x98: transition table, 0 → default 0x140072C90 (0x1400BD4D8-0x1400BD508 → 0x1400C4DA8).
- +0xA0: per-subsystem DMF modules-add (0x1400A5A30).

Transition triples are {state, event, next}; compound states have their own sub-tables. State/event names come from the driver's tables
(§7). Path for the WPSS, given ruan's registry (DynamicallyObtainedImageConfig=1, UefiLoadedSubsysDetectionStatus=0, SubsysUefiLoadedImageAction=1):

| # | State (handler) | Needs | On ruan |
|---|---|---|---|
| 0 | EvtDeviceSelfManagedIoInit 0x1400BE0D0 posts START_STATE_MACHINE (0x1400BE86C) | every earlier step OK, otherwise start fails | done: the device is Started (V+device) |
| 1 | COMP_PRELOADING (sub-table 0x140072430) → CHECK_AND_WAIT_FOR_INTERFACES 0x1400CBF10 | every `Interfaces` entry (TFTP 107A41BF, PIL_TZ E2EB84C1, GLINK F9D15453) opened; INTERFACE_OPENED is posted by the DMF interface-target modules 0x1400A21F0/0x1400A2A90/0x1400A2F50/0x1400A3B50; all opened → ALL_INTERFACES_OPENED (0x1400CC2C8) | **untimed** wait. Providers Started; whether each interface is *enabled* is unknown (I) |
| 2 | CHECK_AND_WAIT_FOR_RPEN_READY 0x1400D59E0 | ctx+0xF24 ≠ 0. It is set, and RPEN_CONNECTION_READY posted (0x14009D19C), by the RPEN client callback 0x14009CE80 when it reports state 2. Registered in SelfManagedIoInit 0x1400BE2D8 → 0x14009BCF0 → 0x14003FE68 → 0x1400430F0 (name "WPSS", entry GUID +0x38) | **untimed** wait; what qcrpen needs to report state 2: unknown (I) |
| 3 | WAIT_FOR_VOL_STARTUPAPP_COMPLETE 0x1400D6910 | ctx+0xF44 (`WaitForVolStartupAppComplete`, read at 0x1400C1908) = 0 → EXIT at once. Otherwise it polls ntoskrnl `FsRtlAreVolumeStartupApplicationsComplete` every 500 ms (KeDelayExecutionThread −5,000,000) until TRUE; ctx+0xAD0 = 1 gives SHUTDOWN_DETECTED | value 1; the kernel signals this after the BootExecute/startup apps, so it should be TRUE on a booted desktop (I) |
| 4 | QUERY_SUBSYSTEM_LOAD_STATUS 0x1400DA5D0 (§7) | f7C = 0 → if the PIL interface-target object flag (+0x44) is set, it sends qcpil IOCTL 0x9C412460. **qcpil 0x14000EE10 returns 0xC0000190 unless SCM rsp[0] == 1** (0x14000F158-0x14000F214, V). qcsubsys treats any IOCTL error as "ask SMP2P" (0x1400DA9FC → 0x1400DAB70 → 0x1400DABE0, V): GLINK interface + SMP2P "slave-kernel" from pid ctx+0x5E8, wait ≤ 1 s, bit0 clear → f70 = 1 | TZ fn 0x1A unsupported → the SMP2P path decides (V). E1 saw slave-kernel ready with bit0 clear in UEFI, and qcglink's INF has wpss 13/0x18/2 (§10.3), so f70 = 1 is expected (C). Not observed under Windows |
| 5 | CHECK_AND_MARK_IMAGE_AS_PRELOADED 0x1400DA070 (§7) | f70 = 1 and f74 = 1 → IMAGE_LOADED_IN_UEFI → COMP_OPERATING. f70 = 0 → COMP_LOADING; f70 = 2 → COMP_APSS_INITIATED_SSR (table 0x140072AE0: remove children, UNLOAD_IMAGE, then CHECK_SKIP_RELOAD → COMP_LOADING) | expected 0x56 (C) |
| 6 | COMP_OPERATING (0x14006FD60) → CHECK_MAIN_FW_PATH_AVAILABLE 0x1400DC690 | UNICODE_STRING ctx+0x48 empty → MAIN_FW_PATH_NOT_AVAILABLE → CHECK_AND_SIGNAL_RESUME_PROCESSING_COMPLETE (0x1400C7960, returns 0x72/0x73) → **ENUMERATE_CHILDREN**. QMI, SYSMON, RPE and PD are all skipped. AddDevice *requires* ctx+0x48 to be empty when DynamicallyObtainedImageConfig = 1 (0x1400BD3E0-0x1400BD45C, else fail), and only READ_WLAN_PATH (COMP_LOADING) fills it | on the preloaded path children follow immediately (V for the transitions, I that nothing else fills ctx+0x48) |
| 7 | ENUMERATE_CHILDREN 0x1400CDA20 | ctx+0x6C8 ≠ NULL (Desktop parse above) | same values as lisa; only silent failures are possible (V/C) |

**Failure routes are visible, so they did not happen (V).** Any INTERNAL_ERROR/LOAD_IMAGE_ERROR/timeout ends in READ_BUGCHECK_FLAG → (NO_BUGCHECK)
YELLOW_BANG_PREP → CHECK_SKIP_YELLOW_BANG 0x1400DD9C0. That state takes TRUE → IDLE only if `SubsysErrorHandlingPolicy` bit1 is set (ctx+0x2090,
read at 0x1400C1BD8; bit0 = skip reload, 0x1400DD710). The default is 0, so the route ends in TRIGGER_YELLOW_BANG 0x1400D4960 →
**WdfDeviceSetFailed** (0x1400D4B78). The device is OK, so the machine is either **parked in an untimed wait** or **reached IDLE through
CHILDREN_NOTFOUND**. The untimed waits (handler-table field +0x20 = 0xFFFFFFFE; timed states carry 7/10/30 there and have a
TIMER_EXPIRY transition, so "0xFFFFFFFE = no timer" is I) are:
- PRELOADING: steps 1, 2 and 3.
- COMP_LOADING REQUEST_F0 (0x1400CCA20; F0 comes from PoFx, and ruan has no PEP). This one is reachable only if step 4 does *not* give f70 = 1.

**What 0x0200021A failing does (V):** no abort, no PIL load. qcpil turns it into an error status, and qcsubsys falls back to SMP2P (step 4). Only
f70 = 0 ("not loaded") would start a PIL load of the running WPSS (COMP_LOADING → LOAD_IMAGE). That happens only if qcpil *succeeds* with
value 0, which needs SCM rsp[0] == 1, i.e. TZ answering the call. **WaitForVolStartupAppComplete** waits on the kernel's own
volume-startup-apps flag; no Qualcomm component signals it (V). No SMP2P bit, QMI service or GLINK channel is needed *after*
IMAGE_LOADED_IN_UEFI (step 6, V). Before it, only the SMP2P probe of step 4 is needed, and GLINK must be open as one of the Interfaces.

**The WPSS device interface {ce6aaf07-9cd9-48b9-9917-19dd8c8b11bd} (coordinator's anchor question): not a "subsystem up" marker (V).**
- It is entry+0x40 (0x140072190 → 0x140062EF0), copied to ctx+0x18 (0x1400BCCB4-0x1400BCCC0).
- The WPSS-only modules-add 0x1400A5A30, called from DMF EvtDmfDeviceModulesAdd 0x140020090 at 0x1400204A0, builds a DMF IoctlHandler config:
  that GUID (0x1400A5CDC), 5 IOCTLs at 0x1400758C0 (0x81290800, 0x81292002, 0x81291000, 0x81298000, 0x81292004), config+0x2C ManualMode = 0
  (zeroed 0x1400A5A60). Create function 0x1400E48F0, Open 0x1400E4510 → 0x1400E3B70 → WdfDeviceCreateDeviceInterface (0x1400E3C44).
- The module is opened during DMF_ModulesCreate in AddDevice (0x1400BD188). That it opens at Create is I: descriptor fields = 1/1 at
  0x1400E4A64, DMF OPEN_Create.
- The only explicit WdfDeviceSetDeviceInterfaceState calls are both hibernate paths:
  - TRUE at 0x1400B88B8 (0x1400B85A0), reached from D0Entry 0x1400BFE60 → 0x1400BFC28 only when PreviousState == WdfPowerDeviceD3 (4)
    (`cmp w23,#4` 0x1400C001C, w23 = w1). That is resume from hibernate; cold start is D3Final = 5.
  - FALSE at 0x1400B8B1C (0x1400B8958), from D0Exit 0x1400C03A0 for target D3.
  - The other 0x270 loads (0x14001D544/0x14001D5E0) are the IAT (RtlAppendUnicodeToString), not WDF.
- So on a cold boot the interface is enabled by WDF's automatic enable at the end of start (I, KMDF behaviour), independent of the WPSS state.
- The reported "no Control\Linked" conflicts with that. `Linked` lives in the per-reference-string subkey `…\{ce6aaf07…}\##?#ACPI#QCOM0AE2#…\#\Control`,
  not in the instance's `Control` key (I). Check with `pnputil /enum-interfaces /class {ce6aaf07-9cd9-48b9-9917-19dd8c8b11bd}`.

**Proposed fix (P15a, staged in `drivers/wifi-e2/patch-subsys.py`, NOT built/signed):** remove the only ruan-specific link in the chain
(step 4: TZ fn 0x1A missing, SMP2P probe under Windows unproven, and a wrong answer leads into the untimed REQUEST_F0 or a PIL reload).
- File 0xD78F0 `0a9f41f9 482d40b9` → `88720fb9 d1ffff17`, i.e. at 0x1400DA8F0 `str w8,[x20,#0xF70]; b 0x1400DA838`.
- It sits in the `f7C == 1` branch (w8 = 1 there). x19/x24/x25 are already the values the shared exit 0x1400DB0B4 needs (V).
- The exit sees f70 == 1 and leaves through 0x1400DB980 (0x1400DB0CC), returning EXIT (w21 = 0, w22 = 2).
- **Inert until the registry value is 1**, so the next `build-e2.sh` run may include it safely. Enable it on the device with
  `reg add "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e97d-e325-11ce-bfc1-08002be10318}\0029\WPSS" /v UefiLoadedSubsysDetectionStatus /t REG_DWORD /d 1 /f`,
  or set it in the ext INF.
- Optional, registry only: `WaitForVolStartupAppComplete` = 0 in the device's `Device Parameters` removes step 3 (V).
- Untouched: steps 1, 2 and 7. If they are the gate, P15a does not help, and the test below shows that.
- **Safety (V unless marked):**
  - No branch in the binary targets 0x1400DA8F0/0x1400DA8F4.
  - The exit 0x1400DB980 dereferences only x0 = [x29+0x20], which is NULL on this path (prologue 0x1400DA61C), so the GLINK close at
    0x1400DB988 is skipped.
  - The SMP2P fields that step 4 would fill (ctx+0x5B0/0x5B8, fetched lazily at 0x1400DAD00) have only two readers outside QUERY:
    - the SMP2P thread 0x140013870/0x140014F20, started only by START_SMP2P_THREAD inside COMP_LOADING. That is lisa's normal path,
      where QUERY never ran (C);
    - WAIT_FOR_SHUTDOWN_ACK_SYNC 0x1400DBC60, which occurs in no WPSS transition table.
  - The other `#0x5b8` loads are WDF-table calls.
- **Trade-off:** step 4 is probably open already (C, above), so P15a may fix nothing. It also gives up the "WPSS crashed before Windows"
  detection (IMAGE_CRASHED_IN_UEFI). Use it only if the trace below shows the machine parked at or after QUERY, or as the cheap
  A/B test when no trace is possible.
- Packaging note: the next `build-e2.sh` run makes a .sys whose sha256 and diff differ from §14's record (8 more bytes at 0xD78F0).

**Verify (in this order; the first two are read-only):**
1. `pnputil /enum-interfaces /class {107A41BF-EB76-4FB8-A567-E7EF56968BBE}`, then the same for `{E2EB84C1-4068-4994-A48F-F3AC0D38DC29}`,
   `{F9D15453-8335-434c-AA72-FCD925F135F3}` and `{ce6aaf07-…}`. Each must show "Enabled". A disabled or missing one = step 1 is the gate (C).
2. `reg query "HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\QCOM0AE2" /s` (Desktop\0 types: REG_SZ for DeviceObjectName/_HID, DWORD for the rest)
   and `reg query HKLM\SYSTEM\CurrentControlSet\Services\RILAdaptation` (must not exist).
3. No rebuild: a boot trace that shows the last state reached.
   - Set up a WPP autologger (`HKLM\SYSTEM\CurrentControlSet\Control\WMI\Autologger\<name>`, one subkey per provider, EnableFlags 0xFFFFFFFF,
     EnableLevel 5) for the two control GUIDs at 0x1400769E0: `{8601dcb7-ca1a-48b7-91b4-e113b7d2a655}` and `{a77e292c-44cf-4821-907a-93ac09231a2d}` (V).
   - There are no TMFs, so `tracefmt` shows only the message GUID and number. Taking the number = the `w6` immediate before the trace call is I.
   - Message GUID `{c1d4df4a-f149-35e2-5355-a166e5024b89}` (state handlers, 0x140066E60):
     - 0xF4: one per interface still unopened (step 1);
     - 0x21C-0x21E: RPEN check (step 2);
     - 0x235: VolStartup skipped (step 3);
     - 0x2AD: QUERY f7C == 1 branch; 0x2B0: qcpil says not loaded (step 4);
     - 0x2EA: CHECK_MAIN_FW_PATH (step 6);
     - 0x125: ENUMERATE found no children; 0x128: ENUMERATE exit (step 7).
   - Message GUID `{909a1cea-3f72-3f03-ebb0-44a475f07823}` (Desktop reader, 0x1400643E0): 0x5A = no Desktop key; 0x5B = child parse failed.
   - Reading the result: last ID 0xF4 or 0x21C-0x21E = parked in step 1/2 (P15a will not help); 0x125 = reached ENUMERATE with an empty list
     (step 7); no 0x2EA = stuck at or before step 4/5.
4. Rebuild with P15a (build-e2.sh, re-sign), install as in §14, set the value above, cold boot from `uefi-wifi-e2b.img`. Then:
   `powershell "(Get-PnpDeviceProperty -KeyName DEVPKEY_Device_Children -InstanceId (Get-PnpDevice | ? InstanceId -match 'QCOM0AE2').InstanceId).Data"`
   and `pnputil /enum-devices /deviceid "WPSS\VEN_QCOM&DEV_0A28"`. A child now = step 4/5 was the gate. Still none → steps 1/2/7.
5. Rollback: value back to 0 (P15a is inert then), or reinstall the §14 package.

Unknowns: whether qcrpen reports state 2 without its lisa peers; whether the three interfaces are enabled; the exact KMDF/DMF open timing
behind the ce6aaf07 observation; the event F0_ACTIVE without a PEP (only on the COMP_LOADING path). Not traced: EvtChildListCreateDevice
0x14008A810 internals (hardware ID built from "\VEN_"/"&DEV_" strings at 0x1400FDD88) and the WAIT_FOR_LOW_POWER_READINESS that follows.

## 15b. PIL_TZ interface missing: qcpil waits for an SMMU interface ruan never has (2026-12-04, static RE, no device)
Device (17:xx): TFTP {107A41BF} and GLINK {F9D15453} are enabled; ce6aaf07 is enabled too (so the §15 "Linked" worry is gone).
**PIL_TZ {E2EB84C1} has no interface at all.** qcpil (ACPI\QCOM06E0, Started) registers only {20e0709d-af59-4ce8-9d91-39e11b4c0231}.
That leaves §15 step 1 (CHECK_AND_WAIT_FOR_INTERFACES, no timeout) waiting forever.
Binary: `qcpil.sys` 1.0.4056.4400 sha256 c221263c… (= lisa). PAGE file offset = VA − 0x140006E00. WDF table pointer [0x14003FC98], driver
globals [0x14003FCC8], device context type 0x14003F3A0. V/C/I as in §15.

**Where PIL_TZ is made (V).**
- 0x14004AC38(device, mode) is the only code touching the GUID (0x14003BD10, xrefs 0x14004AD88/0x14004AF20).
- ctx+0x30 == 2 → it does nothing (0x14004AD14).
- mode 2: WdfDeviceCreateDeviceInterface (0x14004AE08) unless already created (ctx+0x2C), then WdfDeviceSetDeviceInterfaceState TRUE (0x14004AEB4).
- mode 1: state FALSE (0x14004AF30).
- Callers: the enable wrapper 0x140010898 (mode 2; first time it also calls 0x14004FAA0, whose result is only traced) and the disable
  wrapper 0x140010A08 (mode 1).
- {20e0709d} is made separately, in AddDevice 0x140046D30 → 0x14004A940 (0x140048088), whenever ctx+0x30 ≠ 2. The device has
  {20e0709d}, so ctx+0x30 ≠ 2 here and the 0x14004AD14 gate is open (C).

**What calls the enable (V).** qcpil's DMF modules-add 0x140002460 (referenced from AddDevice 0x140047388) creates DMF interface-target
modules with {arrival, removal} callbacks. Two of them matter:
- Target {ae865c08-4a07-404d-be51-d9a0465e23e5} (0x14003BC70) = **qcscm's interface** (only qcscm.sys and its clients contain it).
  Arrival callback 0x14004DF80:
  - needs 0x140010618 (query the qcscm target for its interface, 0x140013F28) and 0x14000A800 (qcscm IOCTL 0x560000) to succeed;
  - then sets **ctx+0xA4 = 1** (0x14004E33C) and calls IoInvalidateDeviceRelations;
  - then enables PIL_TZ **only if ctx+0xA8 == 1** (0x14004E380-0x14004E390).
- Target {b726cd96-88c9-4562-af45-45dd2b96e32e} (0x14003BCA0). Arrival callback 0x14004E700 needs 0x140010400 to succeed, then sets
  **ctx+0xA8 = 1** (0x14004E828) and enables PIL_TZ only if ctx+0xA4 == 1 (0x14004E86C-0x14004E878).
  - Among all lisa .sys files only **qcsmmu7280.sys, qciommu.sys, QCPILFilter.sys** and qcpil contain this GUID, so it is the SMMU/IOMMU
    interface (V for the file search; which of them publishes it is I).
  - ruan has neither: no MMU0 in DSDT_WIFI (§14) and no SMMU driver in the E2 set.
- Result: PIL_TZ needs **both** qcscm and the SMMU interface (V). On ruan ctx+0xA8 stays 0, so PIL_TZ is never created. That matches the
  device exactly (C).
- Not gates here, for this interface: IMEM/PGCM (`Device Parameters` 0x146AA000/0x85300000), PilConfig, and SubsystemLoad\WPSS
  MemoryAddress (lisa's 0x85300000 carveout, not ruan's). None of them is on this path. They matter only when qcpil really loads an image
  (COMP_LOADING); with the UEFI-started WPSS that path is not taken (I).
- The other two DMF targets (GUID 0x14003BC60 with flags ctx+0xD8/0xDC, and the first module) do not feed 0x140010898 (V: the only callers
  are 0x14004DF80/0x14004E700).

**Fix (staged, NOT built/signed): `drivers/wifi-e2/patch-pil.py`.**
- File 0x47588 `61000054` (`b.ne 0x14004E394` at 0x14004E388) → `1f2003d5` (nop). The qcscm arrival now enables PIL_TZ without waiting
  for the SMMU flag. No other path changes (no branch targets 0x14004E388/0x14004E38C, V).
- No registry or INF value can stand in: both flags are plain context fields, set only by those callbacks (V).
- Faking the SMMU interface would mean porting qcsmmu7280 (the Kodiak SMMU tables).
- Packaging: qcpil is currently shipped unchanged with its WHQL catalog (build-e2.sh line 34). Move it to the qcsubsys pattern:
  `pkg qcpil …` without the .cat, `osslsigncode remove-signature`, `patch-pil.py`, `sign`, a new catalog via `cat_sign`, and DriverVer
  1.0.4056.4400 → .4401 in qcpil.inf (marker only). On the device, delete the WHQL oemNN of qcpil.inf before `pnputil /add-driver …
  /install`, as in §14. qcpil is a boot-critical "Core" driver per its INF comment, so keep the e2b rollback package ready.
- Risk (I): anything in qcpil that later uses the SMMU target (image load/unload of SMMU-mapped subsystems) now runs with that target
  closed. Usually that means DMF errors rather than a crash. The preloaded WPSS path (§15 steps 4-7) only uses the PAS query IOCTL
  0x9C412460, which needs only qcscm (§7, V).

**Verify (after install, cold boot from `uefi-wifi-e2b.img`):**
1. `pnputil /enum-interfaces /class {E2EB84C1-4068-4994-A48F-F3AC0D38DC29}` shows ACPI#QCOM06E0 "Enabled". If not, 0x14000A800 (qcscm
   IOCTL 0x560000) or 0x140010618 failed (I: not expected, SCM QCOM04DD is OK).
2. Then the §15 child check (DEVPKEY_Device_Children of QCOM0AE2, `WPSS\VEN_QCOM&DEV_0A28`). If still no child, the §15 WPP trace decides between
   RPEN (step 2), QUERY (step 4; P15a is staged for that) and the Desktop parse (step 7).

## 15c. qcscm does not publish {ae865c08}: it is the TrEE "PassThrough" secure service, and ruan has no TrEE device (2026-12-04, static RE)
Device (after P15b): the patched qcpil (.4401) still has no PIL_TZ. **{ae865c08-4a07-404d-be51-d9a0465e23e5} does not exist anywhere**;
qcscm (ACPI\QCOM04DD, Started, WHQL 1.0.4056.4400) registers no interfaces at all.
Binary: `qcscm.sys` sha256 c74d676f… (WDF table [0x140032E68], .text file = VA − 0x140002800, PAGE file = VA − 0x140005200).
Inbox reference: `QcTrEE_i.inf/.sys` from `w3/install-pro.wim` (DriverStore `qctree_i.inf_arm64_b082dd42c9d43a14`, extracted to /tmp, not kept).

**What {ae865c08} is (V).**
- The inbox Qualcomm TrEE INF defines `PassThroughService.RegKey = "Parameters\SecureServices\{AE865C08-4A07-404D-BE51-D9A0465E23E5}"` (Enabled=1).
- The same list has MemSharingService {EB3C7242-…}, WinSecAppService {16A1AB50-…}, OsServices OpsListener {125B2457-…} and others.
- So {ae865c08} is a **TrEE secure-service interface**, published by the TrEE stack: a TrEE driver bound through WdfVersionBindClass to
  the TrEE class extension. The publishing mechanism is I.
- No Qualcomm driver in the lisa set or the E2 set creates it. qcscm, qcpil, QCPILFilter, qcsmmu7280, qciommu, qccdi7280, qcsecapp and
  QcSOCPartition all only *consume* it (DMF interface targets, V for qcscm/qcpil). Our IOCTLs fit: qcpil sends 0x560000, and device type
  0x56 = FILE_DEVICE_TRUST_ENV.
- lisa's DSDT has `Device (TREE) { _HID "QCOM04DE" … _CRS GpioInt pin 0x68 + Memory32Fixed TCMA/TCML }` next to SCM0 (lisa-DSDT.dsl
  20296), and TREE is in several _DEP lists.
- Its driver (Qualcomm TrEE for 7280) is **not in lisa-src**. The inbox QcTrEE_i binds only `ACPI\QCOMFFEC`.
- **ruan's DSDT_WIFI has SCM0 but no TREE**, so nothing can ever publish {ae865c08} (C).

**qcscm gates (V).** qcscm's DMF modules-add 0x140009400 creates 4 interface targets ({arrival, removal}):
- {ae865c08} PassThrough: arrival 0x140037060 sets flag bit 0x10 (0x140037134);
- {742e7313-2543-4eb8-bbeb-c5b75945063c}: 0x140036D80/0x140036C70;
- {16a1ab50} WinSecApp: 0x140036B60/0x140036A50;
- {eb3c7242} MemSharing: arrival 0x1400367E0 sets bit 0x100 (0x140036918).

Bit 0x1 is set at 0x14003792C (0x140037260, reached from a callback registered in INIT, 0x1400570D0; presumably start, I). Only when
`(ctx+8 & 0x111) == 0x111` (0x14003716C, and the same in 0x1400367E0) does qcscm call 0x1400090B0. That creates and enables its own
interfaces **{41c66d2a-a9f1-40ca-a329-ae096c03ee68}** (0x140009190/0x1400091D0, reference string at 0x14002FD60) and
**{125b2457…} OpsListener** (0x1400092B8/0x140009340). On ruan bits 0x10 and 0x100 never come, so qcscm publishes nothing. That matches
the device (C).
- Not gates on this path: PEP {55BECA03} (referenced only at 0x140011BE8, the SCMF.bin/BinaryPath side, not in 0x1400090B0's chain),
  CryptoSmmuVA, UsrShmMem*, and the TZ version queries.
- qcscm's interfaces would not help qcpil anyway. qcpil waits for {ae865c08} itself (§15b; its callback 0x14004DF80 issues IOCTL 0x560000
  to that target, 0x14000A800).

**Who in our chain uses these GUIDs (byte search over every E2 .sys, V for presence).**
- {ae865c08}: qcpil and qcscm (and QCPILFilter, not installed). qcsubsys, qcpdsr, qctftp, qcglink, qcrpen, qcipcc, qcipcrouter and
  qcwlan do not reference it.
- qcglink7280 references qcscm's **{41c66d2a}**. If a TrEE stack ever appeared, qcscm would publish {41c66d2a} and qcglink's behaviour
  could change. What qcglink does with it was not traced (I). Today GLINK works without it.
- If {ae865c08} appeared: qcpil runs 0x14004DF80 (IOCTL 0x560000, then sets ctx+0xA4, IoInvalidateDeviceRelations). With patch-pil.py
  that alone publishes PIL_TZ. Without the patch it still also needs the SMMU flag (§15b).

**Fix (no new driver, no binary patch, V for the mechanism): drop PIL_TZ from the WPSS wait list.**
- `Interfaces` (driver key `…\Class\{4d36e97d…}\<NNNN>\WPSS`) is read in EvtDeviceSelfManagedIoInit (0x1400BE490 → 0x14009FDA8; value
  name 0x1400FDFF8, parse 0x14009B310).
- It builds the array that CHECK_AND_WAIT_FOR_INTERFACES counts (§15 step 1, ctx 0x2D8 +0x40/+0x48). The DMF targets made in
  modules-add 0x140020090 use other, fixed GUIDs (0x140062F30/0x140062F40), so the list is the only thing tying PIL_TZ to step 1.
- With only TFTP and GLINK in the list, step 1 completes (both are Enabled on the device).
- QUERY (§15 step 4) then cannot reach qcpil: 0x140098910 finds no PIL target. qcsubsys treats any error there as "ask SMP2P"
  (0x1400DA9FC → 0x1400DAB70). It does that anyway, because TZ fn 0x1A is unsupported (§7).
- On the tablet (driver key `0029`):
  `reg add "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e97d-e325-11ce-bfc1-08002be10318}\0029\WPSS" /v Interfaces /t REG_MULTI_SZ /d "{107A41BF-EB76-4FB8-A567-E7EF56968BBE}\0{F9D15453-8335-434c-AA72-FCD925F135F3}" /f`
  then a cold boot from `uefi-wifi-e2b.img`.
- Permanent: `qcsubsys_ext_wpss7280.inf` line `HKR,WPSS,"Interfaces",…` without `%GUID_DEVINTERFACE_PIL_TZ%`. The catalog changes, so
  build-e2.sh re-signs as already done for this INF.
- patch-pil.py (§15b) becomes unnecessary. Reinstalling the WHQL qcpil removes one test-signed boot driver.
- Risk (I): qcsubsys paths that really use qcpil (UNLOAD_IMAGE on shutdown/SSR, COMP_LOADING) now fail. On a shutdown that ends in
  IN_SHUTDOWN/END_STATE_MACHINE; on a WPSS crash the yellow bang shows. Neither happens on the preloaded path to ENUMERATE_CHILDREN (§15).
- **No `patch-scm.py`.** qcscm needs the TrEE PassThrough service as its SCM transport. Faking the arrival bit would publish {41c66d2a}
  with no working back end, and qcpil would still have nothing to send IOCTL 0x560000 to.
- The real fix for TZ services (only needed later, for a Windows-side PIL load) is a TrEE stack:
  - an ACPI `TREE` device;
  - a TrEE driver that fits ruan's QSEE (the inbox QcTrEE_i, `ACPI\QCOMFFEC`, is the only candidate at hand);
  - lisa's TCMA/TCML carveout and GPIO 0x68 mapped to ruan equivalents.
  All unknown (I); out of scope here.

**Verify:**
1. Run the `reg add` above (Linked/opened interfaces unchanged) and cold boot.
2. Check DEVPKEY_Device_Children of QCOM0AE2 and `pnputil /enum-devices /deviceid "WPSS\VEN_QCOM&DEV_0A28"`.
3. No child → the §15 WPP trace (next stop: step 2 RPEN, IDs 0x21C-0x21E).

## 16. Shutdown bugcheck 0x7E (qcrpen spinlock) (2026-12-04, static, no device)
Dump `/DATA/tank/ruan-win/crash/120426-9843-01.dmp` (PAGEDU64 triage), the tablet's `ntoskrnl.exe` (TDS 1149C62D), public
`ntkrnlmp.pdb` {9B3C83B5-8057-5E71-9D55-92619E29C053}/1 and `Wdf01000.sys` TDS 894EFBD8 + `Wdf01000.pdb` from msdl.
Parser + symbol files: `/tmp/crashwork/` (scratch, not kept).

**Corrections to the first header read (V):**
- The CONTEXT is at triage ContextOffset **0x348**. It is byte-identical to p4's record (0xffffe5813218aa90).
- **x0 = x19 = 0xffff8e844af5f5e0** is a pool address, not qcrpen .data. The qcrpen addresses sit in x22 (+0x26368), x24 (+0x21fb8),
  x25 (+0x23da8) and x27 (+0x267e0).
- x10 = 0x100e, not the PC.
- The `Z:\b\WP\Glink\...driver.c` ASCII is a stale stack string at …22b0, not a register.

**Trap frame (V).** KTRAP_FRAME is at 0xfffff6847b0a2150; its layout comes from the PDB: Spsr +0x90, Esr +0x94, X0 +0xA0, Lr +0x138,
Pc +0x148. All of those match the CONTEXT.
- **Esr = 0x02000000 (EC=0 "unknown", IL=1)**, Spsr 0x40001144 (EL1t, Z set).
- **ELR = nt+0x26CCE4 is the `cbz x8` *after* the `swpa`**, and **x8 = 0**.
- So the `swpa x8,x8,[x0]` ran and read "lock free" (0). The exception was taken one instruction later.
- p3's EXCEPTION_RECORD: code C000001D, 0 parameters. The 0xb4000048 next to it is the opcode at ELR (`cbz`), read by
  KiPreprocessInternalInvalidOpcode64 (0x1402898E8).

**Call stack (FP chain, V).**
- ntoskrnl: KiStartSystemThread → PspSystemThreadStartup → ExpWorkerThread+0x158 → PopPolicyWorkerThread+0xb8 → PopPolicyWorkerAction+0x70
  → PopIssueActionRequest+0x290 → (2 PAGE frames nt+0xa6a288/0xa6a444) → PopNotifyCallbacksPreSleep+0x34 → ExNotifyCallback+0xc8
  (`\Callback\PowerState`).
- qcrpen: **0x14000F650** (Arg1=3 PO_CB_SYSTEM_STATE_LOCK, Arg2=0 = going down; ret 0x14000F760) → **0x14000D1E0(2)**
  (client notification loop) → `blr` WdfFunctions[18] at 0x14000D7AC (ret 0x14000D7B0).
- WDF: **Wdf01000!imp_WdfCollectionGetItem+0x64** (x15 = +0x23570 = its entry) → KeAcquireSpinLockRaiseToDpc+0x30 → KxAcquireSpinLock+0x2c.
- The WDF indices (14 = WdfCollectionGetCount, 18 = GetItem, 202 = WdfObjectGetTypedContextWorker) are checked against wdffuncenum.h 1.15.

**What the loop was doing (V, from the stack and registers).**
- The lock is FxCollection+0x70: the object is 0xffff8e844af5f570 (saved x19 at …24d0/…2508), and the handle in x21 is 0x717bb50a0a88 = ~obj.
- Count = **8** ([fp+0x14]). The fault is at **index 1** (x2 = x23 = 1).
- Wdf01000 GetCount (0x1C0023510) and GetItem (0x1C00235C8) both lock `obj+0x70`, so **the same lock word was swapped successfully
  twice just before**: once in GetCount, once in GetItem(0).
- Between those two locks, qcrpen called client 0's callback at 0x14000DA28: `ctx+0xD8(ctx+0x110, 2, &state)`. Stale frames show that
  callback was **qcglink7280 0x140011670** (frame record at …2530 → ret qcrpen+0xDA2C; its WPP call ret 0x1400116B0 at …24e8; x12/x13 =
  qcglink+0x36cb8/0x36dc0, its loop end state).
  - qcglink 0x10278 registers 0x11670 as its RPEN client callback.
  - It ignores the state. It only copies `*(u32*)HWMutex[i]` for i=1..7 (TCSR mutex 0x1F40000 + i·stride, mapped at 0x1400123D0, INF
    `HWMutexReg_PA`) to 0x140036CA0 and returns 1.

**Why 0xC000001D.**
- **Ruled out (V):**
  - LSE is not missing. The `swpa` completed, and the earlier locks on the same word worked.
  - The lock is not corrupt or held. x8 = 0, so the CPU would not even spin.
  - A stale or unmapped pointer would give a data abort / 0xC0000005, not EC=0.
  - Windows emulation did not advance the PC. The EC=0 path (KiPreprocessInternalInvalidOpcode64) only emulates CASP and one sysreg form.
    The other source of C000001D, KiPreprocessHardwareError 0x1404DB1B0, only rewrites 0xC0000709 for LDXR/STXR opcodes at PC. ELR here is a `cbz`.
- **I:** a `cbz` cannot be UNDEFINED, so EL2 (Qualcomm's hypervisor; HLOS runs at EL1 on SM7435) delivered an "unknown" synchronous
  exception at the current PC. Two candidates:
  - (a) An asynchronous error. The likeliest trigger is client 0's register reads (TCSR mutex 1..7) or something WPSS/AOSS does once
    it is told "going down". EL2 took it and injected it after the next atomic.
  - (b) A stage-2 trap on the lock's PA at that moment, with the PC skipped.
  The dump has no PTE or PA for 0xffff8e844af5f5e0, so this stays I.
- It is deterministic (7/7, same PC, same index). That fits "the first lock after client 0's callback" better than a random pool page.

**Fix (smallest, V for the code path): make qcrpen's PowerState callback a no-op.**
- `windows/drivers/wifi-e2/patch-qcrpen.py`: file 0xEA78 `c1140054` → `a6000014`, i.e. 0x14000F678 `b.ne 0x14000F910` (Arg1≠3) →
  `b 0x14000F910` (the plain epilogue at 0x14000F910). The input is qcrpen.sys 1.0.0.2733, sha256 b90333c2…bf290d08. The script self-checks;
  tested on a copy: 1 instruction changed (3 bytes differ).
- 0x14000F650's only reference is the ExRegisterCallback at 0x14002B804. The RPEN client registration / connection-ready path that
  qcsubsys waits for (§15 step 2) does not go through it. **Wi-Fi bring-up is not affected (V for the call graph).**
- The loop 0x14000D1E0(2) has a second caller, 0x140003388, in **IOCTL 0x01002144** (`\DosDevices\RPEN` dispatch table .data
  0x1400265C0, handler 0x1400031F0). That code appears **only in qcrpen itself**: no literal and no movz in any e2 .sys (V). So in our
  kernel-only chain nothing sends it at shutdown (I: a Qualcomm user-mode service would). If a new dump ever shows 0x140003388 in the
  chain, patch the loop entry instead. 0x14000338C uses d1e0's return value, so that patch needs a chosen return value.
- What is lost (I): RPEN no longer tells its 8 clients "going down" (state 2), and no longer waits `SubsystemNotificationTimeout`
  (0x14000F7C8) on sleep, shutdown or resume. On a power-off or warm reset nothing needs that, because our UEFI restarts WPSS on every boot.
- No registry value gates this callback. The only qcrpen registry value is `SubsystemNotificationTimeout`, which is the wait after the loop.
  So there is no INF-only fix. Disabling QCOM06E1 would also remove RPEN for qcsubsys (§15 step 2), so it is not used.
- Deploy: like patch-pil.py in build-e2.sh. Move `qcrpen` out of the WHQL `pkg` list, remove its signature, patch, `sign`, add a DriverVer
  +1 INF patch, then `cat_sign qcrpen qcrpen.cat`. **Not wired into build-e2.sh yet.**
- It is a mitigation. If (a) holds, the same EC=0 can move to the next shutdown step (qcglink or qcsubsys D0Exit). If it does, the new
  dump's FP chain names the step.

**Verify:**
1. Install the patched qcrpen and do a session-registry change.
2. Restart. Expect no 0x7E and the registry change kept.
3. Then shut down cold and check `C:\Windows\Minidump` is empty.

## 17. Boot BSOD in qcglink7280: TCSR mutexes 1..7 are not HLOS's (2026-12-04, static, no device)
Dump `/DATA/tank/ruan-win/crash/120426-9453-01.dmp`. qcglink base 0xfffff8008bed0000, sha256 5feb0c8e…02f52e4a (1.0.0.6409).

**Fault (V, dump).**
- Trap frame at 0xffff9a09deb204c0: **Esr 0x02000000 (EC=0)**, ELR = qcglink 0x140011388. Same signature as §16.
- Registers: x10 = 7 and x11 = 0x140036DD0, so this is the **first** iteration, entry 0x140036DC8 = mutex **1**.
- x9 = 0: the `ldr w9,[x8]` at 0x140011374 returned 0. w12 = 0xE (pid 13 + 1) ≠ 0, so `b.ne` jumped to 0x140011388. **No store ran.**
- So a *read* of mutex 1 (VA x8 = 0xffffef05fbfab000, i.e. mapping base 0xffffef05fbfaa000 + 0x1000, C) returned 0 and raised EC=0
  at the next instruction.
- qcglink .data (0x1400370E0) is not in the dump, so the base VA comes from x8 and the index only.

**Call chain (V, FP chain).**
- ExpWorkerThread → Wdf01000+0x1bdb0/+0x1bbe4 (work item) → qcrpen 0x14000BE74 `blr` client callback → **qcglink 0x140011250**.
- 0x140011250 is the RPEN per-remote callback, registered at 0x1400177D4/0x140017898. It takes x0 = remote index (≤7) and x1+0x18 = state
  (4/6/8).
- **State 8 → 0x1400112E8** for remote WPSS: pid 13 is read from the 0x14001F6F0 table, then the loop releases every mutex whose value
  is pid+1. This is the "free the locks a dead remote held" step.

**Where the table points (V).**
- 0x1400123B4: stride = `HWMutexReg_Size >> 5` = 0x20000>>5 = **0x1000**.
- 0x1400123D0: MmMapIoSpaceEx(`HWMutexReg_PA` 0x01F40000, Size 0x20000) → 0x1400370E0.
- 0x140013CC0: table 0x140036DC0[i] = base + i·0x1000, for i = 0..7.
- Loop 0x140011370 and snapshot 0x140011670 use entries 1..7 = **PA 0x01F41000..0x01F47000** (mutex 1..7).
- The SMEM lock is entry 3 (0x01F43000; acquire 0x140013DF8, release 0x140013C38). That matches ruan DT hwlock 3.
- The address and stride are right for SM7435 (DT syscon 0x1F40000/0x20000, 0x1000 per mutex), so it is not a Kodiak constant.

**Why (I).**
- HLOS runs as a VM under Qualcomm's hypervisor. Linux on ruan uses only mutex 3, so the hypervisor's stage-2 map most likely gives HLOS
  only that page (C: Linux SMEM works).
- An access to 0x1F41000 (and the other non-HLOS mutex pages) traps to EL2. EL2 answers the read with 0, steps the PC, and injects an
  "unknown" exception. That explains x9 = 0, ELR = next instruction and EC = 0. It is the same pattern as §16.
- **§16 is very likely the same cause.** qcglink 0x140011670 (RPEN client 0, shutdown) reads mutexes 1..7 just before qcrpen's GetItem(1),
  and the exception landed there. Unlike here, the delivery was delayed (I).

**Fix options.**
1. **Registry only (no binary change, WHQL stays): not recommended.**
   - Setting `Parameters\HWMutexReg_PA` = 0x01F43000 and `HWMutexReg_Size` = 0x10 gives stride 0. A stride of 0 passes the check at
     0x140012414 (V), and all 8 entries then point at mutex 3.
   - The SMEM lock stays correct, but the state-8 loop would **write 0 to the SMEM lock whenever WPSS holds it** (value 14). That would
     break a WPSS SMEM allocation in flight. Small window, real risk, so not used.
2. **Recommended: `windows/drivers/wifi-e2/patch-glink.py` (self-check; tested on a copy: 2 instructions, 6 bytes).**
   - file 0x1075C `b3010034` → `0d000014`: 0x14001135C `cbz w19` → `b 0x140011390`. The release loop is skipped. The 0x1400370C0
     lock taken at 0x140011358 is still released at 0x140011394.
   - file 0x10AB0 `280100b0` → `0c000014`: 0x1400116B0 → `b 0x1400116E0`. The snapshot loop is skipped and the callback still returns 1.
   - Deploy like patch-pil.py: remove the signature, patch, test-sign, bump DriverVer, new catalog. Not in build-e2.sh yet.

**Safety (I).**
- The release loop only matters after a remote crashes while holding a mutex (SSR).
- WPSS here is started by our UEFI and alive, and ADSP/CDSP/modem are not running. So nothing holds mutexes 1..7, and HLOS cannot touch
  them anyway.
- The snapshot loop is diagnostics only: it writes into 0x140036C9C..0x140036CB7 and nothing reads it back (only xref is the loop itself; 0x140036CB8, used at 0x140014310/0x140014884, is a separate variable).
- The SMEM lock path (entry 3) is unchanged.
- Without SSR cleanup, a WPSS crash that holds the SMEM lock would hang SMEM allocations until reboot. Acceptable.

**Order.**
- Use patch-glink.py first. It probably also cures §16.
- Keep patch-qcrpen.py (§16) in reserve: deploy it only if a shutdown dump still shows the qcrpen chain.

**Verify.**
1. Boot: no 7E, and qcglink + qcsubsys WPSS Started.
2. Restart: no 7E.
3. Check `C:\Windows\Minidump` is empty.

## 18. WPSS yellow bang after "UEFI loaded": the qcpil "mark preloaded" call finds no PIL_TZ (2026-12-04, static RE + device WPP trace)
Device: Interfaces = TFTP+GLINK (§15c), qcglink patched (§17), Windows boots. QCOM0AE2 ends CM_PROB_FAILED_POST_START (WdfDeviceSetFailed),
still no child. Trace: `/DATA/tank/ruan-win/wifi/traces/subsys2.txt` (live WPP over `pnputil /restart-device`, 1221 records).
Binary: deployed `qcsubsys7280.sys` sha256 74c5a025… = §14 patch only (P15a is not in it). PAGE file = VA − 0x140003000.

**Message GUID → code (V, by GUID VA xref + `w6` immediate before the trace call; script `/tmp/qcs15/msgmap.py`, not kept).**
- c1d4df4a (0x140066E60) = state handlers.
- 096f66bf (0x140064430) = 0x140098298 (qcpil requests).
- a4b4ddb2 (0x140064480) = interface-target helpers:
  - 0x140010180: find the target for a GUID in the WPSS `Interfaces` list;
  - 0x140011008/0x140011860: GLINK interface open/close;
  - 0x1400A1B20: interface lookup by GUID.
- Engine records: 0x40 = event posted (2nd DWORD = event: 0x05 ALL_INTERFACES_OPENED, 0x2E RPEN_CONNECTION_READY, 0x02 EXIT,
  0x1A INTERNAL_ERROR); 0x41/0x50/0x52/0x1D/0x1F = dispatch/transition bookkeeping (I).

**Run decoded (V for the sites, args read from the trace).** §15 steps 1-3 now pass:
- 0x21C (RPEN check) → event 0x2E;
- 0x232/0x236/0x239 (VolStartup handler 0x1400D6910) → EXIT.

QUERY_SUBSYSTEM_LOAD_STATUS (0x1400DA5D0):
- 0x2A8 entry; 0x2B2 (0x1400DABC8) = the qcpil capability flag is 0, so no TZ query.
- a4b4ddb2 0x60 with GUID F9D15453 + 0xE0 status 0 = GLINK interface opened (0x140011008).
- 0x2B7-0x2BD = SMP2P open/wait OK.
- **0x2BF (0x1400DB300) logs the "slave-kernel" value = 0x6** (bit1 ready, bit2 handover, bit0 err-fatal clear).
- 0x2C0/0x2C1 = master-kernel opened, rc 0; 0x2CD (0x1400DB9E0) status 0; then EXIT.
- **So the loaded check said "UEFI loaded": f70 = 1** (V, bit0 test at 0x1400DB320).

CHECK_AND_MARK_IMAGE_AS_PRELOADED (0x1400DA070, entry trace 0x29F at 0x1400DA120):
- f70 = 1 and f74 = 1 → w22 = 0x56 IMAGE_LOADED_IN_UEFI (0x1400DA2D4).
- For every preloaded result (f70 1 or 2; w24 = 0 only for f70 = 0) it **first calls 0x140098298** (0x1400DA47C).
- 0x140098298 (096f66bf 0x26 entry) looks up the PIL_TZ target **{E2EB84C1}** (GUID 0x140061440) in the WPSS `Interfaces` list via
  0x140010180 (0x14009862C). The list is held under lock ctx 0x2D8 +0xA58/+0x40.
- Not in the list → **STATUS_NOT_FOUND 0xC0000225** (constant 0x140010834; trace a4b4ddb2 0x4A/0x4B, then 096f66bf 0x2B/0x2E).
- Had it been found, it would send qcpil **IOCTL 0x9C41245C** (0x140098720; 0x14-byte input with the PAS id from f78/0x14001BD60),
  i.e. "image already loaded by UEFI".
- Negative status → 0x2A5/0x2A7 → event **0x1A INTERNAL_ERROR** (0x1400DA524) → COMP_FAILING_BEFORE_FATAL_ERROR (entry 0x1400D8FA0,
  trace 0x27F) → READ_BUGCHECK_FLAG → yellow bang → WdfDeviceSetFailed (§15). That is the CM_PROB_FAILED_POST_START seen (C).

So the "NOT_FOUND at 0x29F" is not a registry value, file, SMEM item, QMI service or PD. It is the **PIL_TZ device-interface target
missing from qcsubsys's own Interfaces list**. §15c removed it from the list on purpose; even listed, it could not exist without a
TrEE stack (§15c). Expected on ruan: not present, so the notification can never succeed.

**Fix (no registry way: w24 depends only on f70, V): P18 in `drivers/wifi-e2/patch-subsys.py` (staged, NOT built/signed).**
- File 0xD747C `87f7fe97` (`bl 0x140098298` at 0x1400DA47C) → `00008052` (`mov w0,#0`).
- The handler then returns IMAGE_LOADED_IN_UEFI → COMP_OPERATING. Per §15 step 6 the empty FW path goes straight to
  CHECK_AND_SIGNAL_RESUME_PROCESSING_COMPLETE → ENUMERATE_CHILDREN.
- No branch in the binary targets 0x1400DA47C/0x1400DA480 (V). Dry run on the original a53897d4… applies both entries cleanly.
- Note: patch-subsys.py no longer contains P15a (removed after §15); P18 is added after the §14 entry.
- Side effect (I): qcpil is never told the WPSS is UEFI-loaded. That only matters for qcpil-driven unload/reload (shutdown, SSR), which
  cannot work on ruan without TrEE anyway (§15c).

**Verify:** rebuild qcsubsys (build-e2.sh), install as in §14 (driver version check), cold boot from `uefi-wifi-e2b.img`, repeat the
WPP capture. Expected after 0x29F:
- no 096f66bf records;
- an engine 0x40 record with event 0x56;
- then ENUMERATE_CHILDREN traces 0x128 (enumerated) or 0x125 (no children; then the Desktop parse, 909a1cea 0x5A/0x5B).

Then check DEVPKEY_Device_Children of QCOM0AE2 and `WPSS\VEN_QCOM&DEV_0A28`.

## 19. qcwlan start-up and logging (2026-12-04, static RE + subsysboot2 trace, no device)
Binary: `qcwlan7280.sys` 1.0.4056.4400, sha256 09dd99c2…, WiFiCx (WdfVersionBindClass), KMDF 1.33. Cross-checked against patched
`qcsubsys7280.sys` (IOCTL table) and `traces/subsysboot2.txt`. Tools: llvm-objdump + pefile, with Python xref/table scripts in `/tmp/qw19`
(not kept). File offset = VA − 0x140000C00 for .text. V = read in code, C = consistent across sources, I = inferred.

**Headline: qcwlan itself asks qcsubsys to restart the WPSS (V for the code path, C for the trace).**
- **qcsubsys side.** The WPSS IoctlHandler table 0x1400758C0 has 5 entries. The 5th is **IOCTL 0x81292004 → handler 0x140022290**, whose
  WPP message GUID is 89460c97 (x22 = 0x140064AF0); its records are 0xE0 entry, 0xE4, 0xE8 and 0xE9 exit.
- **The trace.** subsysboot2 has exactly that sequence at ts 171674090. It is followed at once by engine event 0x50 (baf9b0ec 0xE "0x50")
  and the APSS-initiated-SSR path: remove children (0x186/0x18A), the unload states, and later the 0x17F-0x183 0xC0000185 unload failure.
  The earlier pair 0xBB/0xBF/0xC0 (ts 165945999 and 165957990, args 0x81290800 "WPSS", status 0) is the 0x81290800 handler 0x140020CD0,
  i.e. qcwlan's two opens below.
- **qcwlan side.** The only 0x81292004 user is **WlanRestartRequest 0x14012DDA8**: WdfIoTargetOpen `\Device\SUBSYS_WPSS`, then
  "Send request to reset the modem", WdfIoTargetSendIoctlSynchronously with the literal 0x14012E1B0. It has two callers:
  - 0x1400FD678, inside the MPDEV debug-command dispatcher 0x1400FB900 (user-mode tool only);
  - **WlanDoFwVerValidation 0x14012DA40**.
- **WlanDoFwVerValidation** is called from WlanStartCnssTarget 0x140040090 on **both** branches:
  - 0x14004012C after "wait fw ready pass";
  - 0x14004022C after "start fw fail" / "wait fw ready fail".
- How the check runs:
  - `params+0x2E8` = `enableFwVerValidation` (default **1**; the INF does not set it). If it is 0, it returns 1 at once (0x14012DA64-0x14012DAAC).
  - Otherwise 0x14012DBA8 compares `(fw_version from the WLFW cap response, [0x1402F0408]) & 0x7FFF` with the parsed registry `fwVersion`.
    That value is "00061" = 61, lisa's number; lisa ships WLAN.MSL.1.0.1-01277, ruan WLAN.MSL.2.0-01183.
  - No cap response gives build 0 = fail ("cannot get build num").
  - On a failure the SSR counter, byte +4 of the qcsubsys "vermgr" buffer, goes 0 → 1, is written back, and WlanRestartRequest is
    called (0x14012DB98).
  - A second failure only logs "fw version already checked". So the first start always kills the WPSS unless the versions match or the
    FW was already ready (return 2 → 0x140040170 skips the check), and qcsubsys cannot reload it on ruan (§15c, no TrEE).
- **Timing.** The ETL header gives PerfFreq 19.2 MHz and ClockType 1 (QPC), so ts / 19.2 M = seconds: the trace starts at 8.53 s.
  - The 0x81290800 opens are at 8.64 s and the restart IOCTL at 8.94 s, **≈0.3 s later** (C).
  - That is far below `waitWlfwSvcTimeout` (6 s: KeWaitForSingleObject at 0x1401219BC, 0x102 = timeout) and the 60 s fw-ready wait (0x1400400F0).
  - So the restart came either from a **fast failure in wlan_service_request_cnss 0x140121898** (QMI client/service-object setup, before
    any long wait) or from a fw-ready + version mismatch. Which one is I; the qcwlan log decides.
- **Not the RPE path (V).** {E5BDC46A-7C8C-441D-BDC7-0093BEC8DA70} (ext INF `RPE_PreShutdownClientList`) is at 0x140277E20 in qcwlan.
  MpRegisterRPE 0x14003A040 ("CNSS_WLAN") uses it to register for WPSS state notifications. WlanOnRpePreShutdownWorkItem 0x14003ED00 is
  the receiving side: qcsubsys tells qcwlan before a shutdown. The restart *request* is the direct IOCTL above, not RPE.
- BugCheckOnWlanInit (`params+0x2E4` → ctx+0x9578, 0x140038060/0x140038068) gates `KeBugCheckEx(0x1E0, …)` on the fail path
  (0x140040250). Default 0, INF unset: leave it at 0.

**Logging (task 1).**
- **Where the values are read (V).** WdiAllocateAdapter 0x14003B7B0 → 0x140046268 opens the key with **WdfDeviceOpenRegistryKey (WDF +0x180)
  and w2 = 2 = PLUGPLAY_REGKEY_DRIVER** (0x1400462C4). That is the adapter's software key
  `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\NNNN` itself: not Parameters, not Services.
- **The tables (V).** Seven tables are listed at 0x14027CA30 as {offset, ptr, count}. Each entry is 0x48 bytes:
  UNICODE_STRING name, type, offset, size, default, min, max.
- This runs at 0x14003B9CC, **before** WlanOpenSubsysInterface 0x14003EEA8 and WlanStartCnssTarget, so the values apply to the failing path (V).
- **Host-log values (V).** 0x140037DC0 copies them to globals:
  - `MPGlobalDebugLevel` (params+0x24, default 2, max 100) → [0x1402A4048]. The logger 0x140013CA8 drops a message whose level is ≥ this
    (0x140013D10). Before the registry read the .data default is 5.
  - `MPGlobalDebugComponents` (+0x28, default 0x3D080986) → [0x1402A404C]. Call sites test bits of it, e.g. bit 1 for most WLAN/subsys lines.
  - `GlobalDebugLogOutput` (+0x2C, 0..2, default 0) → [0x1402EF7EC]. **1 = DbgPrintEx instead of ETW** (0x140013F7C). 0 or 2 = ETW.
- **Not host-log values.** `logLevel`, `module1..3Enabled`, `reportEnable`, `WOW*` and `diag*` (table 6, params+0x2500…) are the
  **firmware** dbglog config: string "input para: logLevel…moduleEnabledType". `oidDebugLevel` is for OIDs. `PktLogEnable`/`EnablePktlog`
  are packet logs. `UtfTraceLevel` is UTF/FTM. `qdssTraceEnable` (+0x338, default 0) is FW QDSS via qdss_trace_config.bin. None of
  them helps before fw ready.
- **No host log file (V).** The ZwWriteFile users are do_ramdump 0x140120548, wlfw_write_bin_file 0x1401274B0 and the macaddress.txt
  writer 0x14014D510 only.
- **ETW (V).** DriverEntry 0x140033590 (called from the GsDriverEntry stub 0x1401ECD08) registers first thing (0x140033630) a
  **manifest-style (McGen) provider {bb6f5b93-635c-47be-816f-e895e77064a8}** (GUID 0x140276B30; context and handle 0x1402A4000).
  - Its enable callback 0x140035A10 → McGenControlCallback 0x140001550 sets enable bits at 0x140312C9C.
  - The logger writes **one ANSI string** (strlen+1, 0x1400016F0 → EventWriteTransfer), i.e. **plain text, no TMF and no manifest needed**.
  - Messages of level ≤1 → event 1 (descriptor 0x140276B40: level 1, keyword 0x8000000000000000), enable bit 0.
  - Levels 2..7 → event 0x13 (descriptor 0x140276B50: level 0x13, keyword 0x2000000000000000), bit 6.
  - Levels >7 are dropped.
  - The callback's "repro mode" (EnableLevel 0xFF → level 0xFE, all components) needs g_pAdapter ([0x1402EFAE8]/[0x1402EF8C8]), so
    it is inert at cold boot (V). The registry values are what count.
  - The ETL has no provider name, and there is no WEVT resource (.rsrc is 0x438 bytes, version only).
- **Other providers (V for the GUIDs).**
  - {9edeb0ab-991a-4ed4-9672-8d5f3d3adf8b}: 2nd McGen provider, registered at 0x140033650; purpose not traced.
  - {57e95397-c84e-4f53-9473-56207aaa5938}: the RPE client library built into qcwlan (`\Device\RPEN`, 0x140005218, "_RpeInitInternal").
  - {5412704e-b2e1-4624-8ffd-55777b8f7373}: "MpRegisterMS_WPR_ETW" (0x140039FD0).
- **DbgPrintEx (only with GlobalDebugLogOutput = 1).**
  - The call is `DbgPrintEx(ComponentId = [0x1402A4A50] = 0x50, Level = [0x1402EF89C], "%s", msg)` (V).
  - 0x50 = 80 = DPFLTR_IHVNETWORK_ID, filter key "IHVNETWORK" (I, from memory of dpfilter.h; header not checked).
  - The Level global is in .bss, and no writer was found, so it is 0 = DPFLTR_ERROR_LEVEL. That level passes the default filter, so
    no Debug Print Filter change should be needed (I).
  - Without a debugger it needs DebugView "Log Boot" or a kernel-logger DbgPrint flag (I). ETW is simpler, so it is not proposed.

**Start-up path (task 2; V for the order of calls in 0x14003B7B0/0x140040090/0x140121898, C for message names from strings).**
1. **WdiAllocateAdapter 0x14003B7B0:**
   - QMI framework init (0x1401276B0), then registry tables, then logging globals.
   - **WlanOpenSubsysInterface 0x14003EEA8**: `\Device\SUBSYS_WPSS`, IOCTL 0x81290800, called twice:
     - with {be660868-4767-4c20-bcdb-7c4d925bbd84}: "MEMLOG", 0x80000 B;
     - with {96d894f1-9356-4864-abb3-4ac65104cd42}: "vermgr", 0x18 B, kept at ctx+0x9D58 and magic-checked against 0xAABBCCDD.
     Both returned status 0 in the trace.
   - Then the DMA enabler, `fwVersion` parse (0x14012DC98, "%d.%d"), the cnss context (0x140121410) and the TMD QMI server.
2. **PrepareHardware (PAGE 0x140388A70):**
   - CM resources: Memory #1 = MSI target, page-aligned and mapped; Memory #2 = **MSA / FW region → wlan_update_msa0_addr 0x140121D18**
     (calls at 0x140389418/0x140389444); interrupts through WdfInterruptCreate. C: the values come from _CRS, not constants.
   - ruan's `DSDT_WIFI.asl` QWLN already supplies 0x17210040/0x10, 0x82A00000/0xC00000 and GSIV 0x320-0x33F (lisa: 0x17A10040,
     0x80C00000). So the "software PDO has no _CRS" worry only holds if ACPI does not attach to the qcsubsys child by `_ADR` (I; verify below).
   - `enableSMMU` = 0 from the INF → "SMMU disabled by Registry" (SmmuInterfaceRegister 0x140129E40), so DMA uses PAs.
     Ruan's UEFI bypasses SID 0x1C00 (C, DSDT comment).
3. **WlanStartCnssTarget 0x140040090 → wlan_service_request_cnss 0x140121898**, in this order:
   - WLFW service object (0x140128CA8(1,1,6));
   - notifier on the IPC router {80932dc7-7f69-4040-9312-f9997d587c76} (0x14029E268; the GUID is in qcipcrouter7280.sys);
   - wait up to `waitWlfwSvcTimeout`·1 s;
   - client init → error callback → ind_register;
   - "fw already in ready status" → returns 2;
   - otherwise host cap → target cap (logs chip_id/board_id/soc_id/fw_version/fw_build_id) → **device info: register BAR address and size
     from FW** ("Fail to get bar address", "Bar size is not proper") → attach HAL → map BAR (MmMapIoSpaceEx) → regdb download (regdb.bin)
     → BDF download (`bdwlan` + `.e%2.2x` by board_id, else bdwlan.elf) → "pass, do calibration".
   - Then it waits for FW_READY_IND (60 s) → WlanDoFwVerValidation → cnss_wlan_enable 0x140120868 (wlan_cfg/wlan_mode).
   - Request-mem, M3-dump, cal and QDSS indications are handled asynchronously (wlfw_clnt_ind).
   - SMP2P goes through the GLINK interface {f9d15453-…} (Smp2pInterfaceRegister 0x14012BD38, GUID 0x140287188). No IPCC import.
4. **What can err-fatal the WPSS from the host side (I):**
   - a wrong BDF (ruan files are in the package, C);
   - a wrong MSA/MSI resource;
   - host memory from request_mem that WPSS cannot reach;
   - the FW-reported BAR not being HLOS-mapped in stage 2. That would show the §16/§17 EC=0 pattern on the host instead.
   `ForceSOCResetOnInit` (default 1) and `RecoveryPolicy` (default 2) were not traced.
   **The restart we see is not a FW crash: it is qcwlan's explicit 0x81292004 (above).**

**Next steps (task 3).**
1. **Registry, no rebuild** (V that each is read before the failing path).
   - Find NNNN: `reg query HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318} /s /f WCN6750 /d`.
   - Then `reg add …\NNNN /v <name> /t REG_DWORD /d <value> /f` with:
     - `enableFwVerValidation` = 0 (stops the SSR request on both branches);
     - `MPGlobalDebugLevel` = 8;
     - `MPGlobalDebugComponents` = 0xFFFFFFFF;
     - optionally `waitWlfwSvcTimeout` = 30.
   - Leave `GlobalDebugLogOutput` absent or 0, and `BugCheckOnWlanInit` at 0.
   - The INF variant (`HKR,,enableFwVerValidation,0x00010001,0` next to enableSMMU in `[roam.reg]`) needs a re-sign, so registry first.
2. **Log capture.** Add provider subkeys to the existing autologger `…\WMI\Autologger\RuanSub`, so one ETL carries both drivers on a
   single QPC clock:
   - `{bb6f5b93-635c-47be-816f-e895e77064a8}`: Enabled=1, EnableLevel=0xFF, MatchAnyKeyword (REG_QWORD) = 0xFFFFFFFFFFFFFFFF;
   - `{57e95397-c84e-4f53-9473-56207aaa5938}`: same values.
   - Set Start=1, cold boot from `uefi-wifi-e2b.img`.
   - Decode: wppscan.py only parses WPP headers. For these events the record is an EVENT_HEADER (provider GUID at +0x18, timestamp at
     +0x10) followed by a NUL-terminated ANSI string at +0x50 (I). A quick check is `strings -n 8` on the ETL.
3. **Expect.** No 89460c97 0xE0 record in the qcsubsys part, and the WPSS stays Started.
   - The qcwlan text then names the real gate: "wlan_service_request 0 failed" / "Failed to get service instance" (QRTR/GLINK side),
     "Failed to send host cap/target cap/device info msg", "Fail to get bar address", BDF/regdb lines, "wait fw ready fail".
   - With enableFwVerValidation = 0, a failed start still returns 0xC0000001 (0x140040258). That gives a yellow bang on the WLAN device,
     but no restart.
4. **Device checks.**
   - `Get-PnpDeviceProperty -InstanceId <WPSS\VEN_QCOM&DEV_0A28…> -KeyName DEVPKEY_Device_LocationPaths`: expect an ACPI(QWLN) path.
   - Device Manager → Resources: expect 0x17210040, 0x82A00000 and IRQs 0x320+. No resources = ACPI did not bind `_ADR` (then the
     _CRS route needs another fix).
   - Nothing in ACPI or the INF is justified yet beyond item 1.

## 20. Hard reset ~60-90 s after boot with WPSS "up": the S0-idle/PoFx hypothesis, checked statically (2026-12-04, no device)
Binary: qcsubsys7280 (§14 + P18). Same tools as §15/§18. V/C/I as before.

**S0-idle / PoFx in qcsubsys (V).**
- `WdfDeviceAssignS0IdleSettings` has exactly one call site, 0x1400B3AFC, in the **SSDD** AddDevice 0x1400B3600 (QCOM0A20,
  "Subsystem Dependency Device"). Its settings (x26+0xF0):
  - IdleCaps 1 = IdleCannotWakeFromS0; DxState 4 = D3; IdleTimeout 0xFFFFFFFF;
  - UserControl / Enabled / PowerUpIdleDeviceOnSystemWake / ExcludeD3Cold = 2 (WdfUseDefault);
  - **IdleTimeoutType 2 = SystemManagedIdleTimeoutWithHint**.
  So SSDD may drop to D3 after a system-chosen idle time.
- SSDD power callbacks: D0Entry 0x1400B4050 only does a one-time `WdfDeviceStopIdle` (0x1400B4290, when ctx+8 == 1). **D0Exit
  0x1400B4330 only traces and returns 0.** Nothing in it touches a subsystem.
- WPSS (and the AMSS/ADSP/CDSP family) never call WdfDeviceAssignS0IdleSettings. WDF therefore never idles QCOM0AE2 to D3.
- WPSS's own D0Exit (0x1400C03A0) acts only for TargetState D3 (hibernate path, §15). Nothing in qcsubsys asks for D3 on the WPSS.
- WPSS registers with PoFx directly: PoFxRegisterDevice in 0x140099C20 (0x14009A1A8), called from PrepareHardware 0x1400BE980.
  Its callbacks are passive:
  - active condition 0x14000DE00 → trace;
  - idle condition 0x14000DBF0 → PoFxCompleteIdleCondition (0x14000DD74);
  - idle state 0x14000D9E0 → PoFxCompleteIdleState;
  - DevicePowerNotRequired 0x14000E000 → PoFxCompleteDevicePowerNotRequired (0x14000E174), no D3 request;
  - DevicePowerRequired 0x14000E200 → PoFxReportDevicePoweredOn.
  REQUEST_F0/F1 (0x1400CCA20/0x1400CCEB0) only call PoFxActivateComponent/PoFxIdleComponent.
- **No ~30-90 s driver timer.** The 7 WdfTimerStart sites are:
  - the state-machine wait timer (0x1400190C0, from 0x1400C5AE0; ms × 10000 = the handler-table field +0x20, e.g. 10 s for
    WAIT_FOR_LOW_POWER_READINESS, 30 s for CHECK_PDS);
  - the "Test Device" handler 0x1400B4AE0;
  - library helpers 0x14003E1A8/0x14003E310/0x1400FB850/0x1400E81E8 (DMF/QMI style).
  No heartbeat, ping or SSCTL strings exist. The registry names present are ChildRemovalTimeout, TestTimeout and
  **DisableTimeoutForWaitStates** (read in DriverEntry 0x140100070 next to DebugSS and UseOldSFRFormat, most likely from
  `Services\qcsubsys\Parameters`, I).
- Conclusion (C): S0-idle cannot touch the WPSS. The only WDF-idled device is SSDD, and its D0Exit is a no-op. PoFx callbacks never
  stop or unvote the subsystem. The 60-90 s reset is not a qcsubsys idle action.

**What the "stays up" boot does that the surviving boots did not (C from STATE.md + §15 tables).**
- E2a/E2b: qcsubsys died in AddDevice, so the WPSS ran for hours under qcglink/IPC router alone. The WPSS without a WLFW client is fine.
- Old-qcwlan boot: ENUMERATE was reached, then qcwlan forced the failure path. So ENUMERATE itself is fine.
- Now: after ENUMERATE the WPSS sub-machine goes on: WAIT_FOR_LOW_POWER_READINESS (10 s timer, or the child's READY_FOR_LOW_POWER)
  → RPE_PDR_IN_RESET → RPE_PDR_READY_FOR_COMMANDS (RPE state sent to the RPE clients; the INF lists the GLINK client
  {D76545C4} as RPE_RestartingClientList) → REQUEST_F1 → CHECK_AND_COMPLETE_PENDING_FWUPDATE_REQ → IDLE.
- The reset falls in that window, about 10-30 s after qcsubsys starts (I). Suspects, in order (I):
  1. the RPE notification to qcglink (with the §17 TCSR-mutex skip, an edge re-init racing the WPSS on SMEM is possible);
  2. REQUEST_F1 through PoFx with no PEP;
  3. something outside qcsubsys acting once the child exists.

**Smallest tests (registry, offline-writable, one per boot).**
1. Park the machine right after ENUMERATE.
   - `HKLM\SYSTEM\ControlSet001\Services\qcsubsys\Parameters` `DisableTimeoutForWaitStates` REG_DWORD 1.
   - With qcwlan at Start=4 the child never sends READY_FOR_LOW_POWER, so the machine should stay in WAIT_FOR_LOW_POWER_READINESS.
   - Survives → the trigger is in RPE_PDR_*/REQUEST_F1/IDLE; resets → something before or outside (I: the value's effect is inferred
     from its name and DriverEntry position; confirm with a trace, the timer-expiry event is 0x4C).
2. Rule out the S0-idle hypothesis directly: `HKLM\SYSTEM\ControlSet001\Enum\ACPI\QCOM0A20\<instance>\Device Parameters\WDF`
   `IdleInWorkingState` REG_DWORD 0. WDF honours it because UserControl is WdfUseDefault (I for the WDF detail). The same value on
   QCOM0AE2/QCOM0A1E has no effect: they have no WDF S0-idle (V).
3. If test 1 survives: clear `WPSS\RPE_RestartingClientList` (driver key, empty REG_MULTI_SZ) to keep the RPE state change away
   from qcglink.
- Also read the PMIC PON/reset reason in UEFI on the next boot: watchdog vs PS_HOLD vs AOP tells TZ/AOP apart from a bite.
- Prior art: `prior-art-src` has only INFs (a52s 7325 and kodiak_iot 6490 ext INFs; both the lisa layout with PIL_TZ and
  UefiLoadedSubsysDetectionStatus=1). No other qcsubsys binary to diff; not done online here.

### 19b. SarInit failure "SARv2 is not supported" (2026-12-04, static + device log /tmp/wlanlog.txt)
**Not a firmware-version match (V).** The device log shows the cap response `fw_version: 0x2001ffff`. The check uses `& 0x7FFF` =
0x7FFF ≠ 61, so with `enableFwVerValidation` = 1 the restart of §19 would always fire on ruan.

**SarInit 0x14012D000 (V).**
- It switches on `SarGetVersion` 0x14012CF90, a u16 at scn+0x17358:
  - 0 → "SARv1 does not need any initialization" → OK;
  - **1 → "SARv2 is not supported for now" → 0xC0000001** (0x14012D0B8-0x14012D0E8);
  - 2 → Sar2Init 0x14012C360 (the MS SAR interface, whose DPP read is gated by `enableSAR2DPPRead`); if that fails, Sar3Init 0x14012CD68;
  - anything else (0xFF) → "no SAR limit feature version enabled" → OK.
- There is no registry, ACPI or DPP test before the fatal case 1. The ACPI SAR readers (MPReadSarPowerLimitByACPI, MPReadGeoOffsetACPI,
  MPRead6GHzBitmapByACPI) fail as non-fatal, and the log continues past them.
- **Where the value comes from (V).** 0x140146490-0x1401464B0 takes the SAR-capability TLV of the FW service-ready/soc-caps WMI
  event (`[x22+0x90]+4`):
  - value < 3 → stored as is;
  - value ≥ 3 or no TLV → 0xFF.
- ol_print_populate_soc_caps 0x140148344 prints it as "v(value+1)", or "SAR limit feature is not supported from BDF" for 0xFF.
- So the log's "from BDF - v2" means **the BDF/FW reports SAR version value 1**. The only other reader of the field is the MPDEV path at
  0x1400FD368.
**Ways to pass.**
- **(a) A BDF without SAR v2.** The soc-caps line must read v1, v3 or "not supported". Check the bd83uin.elf run for that line first (I:
  the regional BDF may carry the same SAR config).
- **(b) No registry value can do it (V).**
- **(c) One-instruction patch (V for the encoding).** In qcwlan7280.sys at file 0x12C428 (VA 0x14012D028), replace `80040054` (`b.eq 0x14012D0B8`)
  with `c0070054` (`b.eq 0x14012D120`). Version 1 then returns w19 = 0, i.e. it is treated like v1/none.
  - Later SAR calls hit the "Sar2 is not enabled" guards in Sar2Get/SetState (C, from strings).
  - Deploy like the other patches: strip the signature, patch, test-sign, bump DriverVer, new catalog.

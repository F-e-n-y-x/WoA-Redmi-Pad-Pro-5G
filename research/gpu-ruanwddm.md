# ruanwddm: our own WDDM driver for the Adreno 710 (route (c) of gpu-driver-route.md)

2026-12-05. Code: `windows/drivers/ruanwddm/`. Tags: V seen, I inference.

## v0 shape: render-only, and why it differs from what was agreed
The agreed v0 was "display + render on the GOP framebuffer, desktop still showing". I built **render-only** instead:
- **A display-owning WDDM adapter without a user-mode driver very likely breaks the desktop (I).** DWM composes on the display
  adapter through its UMD; OnePlus, topaz-woa and Fold3 all ship one. v0 has no UMD, so taking the display from BasicDisplay would
  most likely leave DWM failing on the only display adapter, with recovery only through a maint boot.
- **Render-only is allowed and contained (V, learn.microsoft.com "WDDM Driver and Feature Caps"):** "Render-Only: implement all the
  Render-specific DDIs and return a null pointer for all the Display-specific DDIs". WDDM 1.2+ does not allow a render-only adapter
  as the primary graphics device on client systems (V, "WDDM 1.2 and Windows 8"). So BasicDisplay + Basic Render keep the desktop,
  and a broken DDI only gives Code 10/43 on a second adapter (I).
- Display ownership (VidPN on the GOP buffer, one fixed mode, present by CPU copy) comes in **v1, together with a UMD**.
- **No GPU access in v0.** ruangpu stays frozen for G2b/G3; the GPU bring-up moves into ruanwddm (v0.1) after G3 passes, through a
  shared source split of ruangpu's step code (not done now, to keep the G2b/G3 package unchanged). So there is no devnode conflict
  with Root\RuanGpu in v0; from v0.1 on, Root\RuanGpu must be disabled in every ruanwddm boot (both would claim SMMU banks and the GMU).

## What v0 is (V, `ruanwddm.c`)
- Own code, MIT. DDI plumbing from the WDK headers (dispmprt.h, d3dkmddi.h) and the Microsoft docs. No OnePlus `ddi.c` (unlicensed),
  no sample code copied. OnePlus MIT pieces (`topazgpu_wdm.c` escape channel, `tu_knl_wddm.cc`) come later with attribution.
- WDDM 1.3 interface (`DXGKDDI_INTERFACE_VERSION` 0x4002 = WDDM1_3; WDDMVersion DXGKDDI_WDDMv1_3: the version OnePlus ran on Win11).
- DDIs: general (AddDevice … ControlEtwLogging) + render (QueryAdapterInfo, Create/DestroyDevice, allocations, Patch, SubmitCommand,
  PreemptCommand, BuildPagingBuffer, TDR set: ResetFromTimeout/RestartFromTimeout/QueryDependentEngineGroup/QueryEngineStatus/
  ResetEngine, CancelCommand, CreateContext, GetNodeMetadata "Adreno 710 3D", ControlInterrupt2, CalibrateGpuClock). Display DDIs NULL.
- QueryAdapterInfo: DRIVERCAPS (40-bit addresses, 1 node, FlipOnVSyncMmIo, PreemptionAware, DMA-buffer-boundary preemption,
  SupportPerEngineTDR = the WDDM 1.2 render mandatories), QUERYSEGMENT3 (one 256 MiB aperture segment at GPU 0x80000000, paging buffers
  in system memory), UMDRIVERPRIVATE (zeros), NUMPOWERCOMPONENTS 0; every other type is logged once and refused.
- Work it is given "completes" instantly in software (DPC -> DxgkCbSynchronizeExecution -> DxgkCbNotifyInterrupt DMA_COMPLETED ->
  DxgkCbQueueDpc). CreateAllocation is refused. Without a UMD nobody should submit anything (I).
- **Guards:** StartDevice runs only with Parameters\Arm = 1 and >= 2 min after boot; Arm is cleared and flushed first. Every other start
  (each boot) returns STATUS_UNSUCCESSFUL = **Code 10 by design**. Status lines: `Parameters\Status` (last armed run), `LastBoot`
  (this boot's unarmed lines), flushed per line at PASSIVE_LEVEL.
- Build: `build.sh` (clang-cl /WX /W3, lld-link /entry:GsDriverEntry, displib.lib + libcntpr.lib, no KMDF, /tsaware:no), test-signed,
  catalog (2 tags sorted), package `/DATA/tank/ruan-win/gpu/wddm-pkg`.

## Test (windows/ session): procedure, pass signs, rollback
1. Plain `uefi-pclink.img` boot, nothing else queued (can share nothing with G2b/G3 boots: run it in its own boot).
2. Push: copy `/DATA/tank/ruan-win/gpu/wddm-pkg/*` to `C:\ProgramData\ruan\wddm\`; copy `windows/drivers/ruanwddm/60-wddm-v0.ps1`
   into `once/`. (maint.sh: one more line like the gpu pkg one, or scp over Wi-Fi.)
3. 60 installs Root\RuanWddm (unarmed: Code 10), checks the service image hash, marks `RuanWddmTest=v0` (flushed), moves itself to
   done\, waits for 150 s uptime, sets Arm 1, restarts the device, reports to `status\wddm-v0-<time>.txt` (+ `wddm-v0-dxdiag.txt`).
**Pass:** `after: … device status OK problem 0`; Status lines `DriverEntry: … DxgkInitialize 00000000`, `AddDevice ok`,
`ruanwddm 0.0.0.1 StartDevice (render-only v0 …)`, `StartDevice ok: 0 sources, 0 children`, then the `QueryAdapterInfo type N` lines
dxgkrnl asked for (1 = caps, 5 = segments, …); `display:` lines show BasicDisplay still OK; `dwm:` has a PID; the desktop looks
unchanged; dxdiag lists a second adapter "ruan Adreno 710 (WDDM v0 …)" (any D3D features "Not Available" is expected: no UMD).
**Useful fails (no reset expected):** Code 43 / `problem 43` after Arm = dxgkrnl rejected something: the Status lines show the last
DDI it called (e.g. a refused QueryAdapterInfo type); DxgkInitialize != 0 = a DDI table problem. A bugcheck (0x116/0x119/0x10E VIDEO_*)
during the armed start is possible (I): Arm is already 0, so the next boot is Code 10 again; read the minidump.
**Rollback:** `windows/drivers/ruanwddm/69-wddm-remove.ps1` into once/ (removes devnode + package), or maint svc-pending `ruanwddm 4`.
Leaving it installed is harmless: unarmed it never starts.

## Next
- v0.1 (after G3): ruangpu steps 1-4 at StartDevice behind the same guards (MaxStep knob, default 0), GPU SPI 332 via an ACPI node later.
- v1: UMD (Mesa: Turnip WDDM backend from OnePlus `tu_knl_wddm.cc`, MIT, + Zink; report **hbb 14**, see GPU-STATE), real aperture
  mapping through SMMU bank 2 in BuildPagingBuffer, SubmitCommand onto the ring, polled fences; then display ownership.

## 2026-12-05 v0 result and v0.1 (caps sweep)
**v0 on the device (03:41, reported by the windows/ session; V):** `DxgkInitialize 00000000 (interface 4002)`, `AddDevice ok`, armed restart
-> `StartDevice ok: 0 sources, 0 children, dxgkrnl interface size 264 version 4003`, `QueryAdapterInfo type 1 (out 552)`, then at once
`StopDevice`, `RemoveDevice`, `Unload`; devnode ROOT\DISPLAY\0000 CM_PROB_FAILED_POST_START. No crash, desktop and DWM unchanged.
So the DDI table was accepted, and dxgkrnl dropped the adapter right after our DRIVERCAPS answer (or a check of caps vs DDIs).
**Why (inference from Microsoft docs, V for the quotes):**
- "if a driver reports WDDM 2.1, Dxgkrnl checks that the required caps or DDIs are present and fails adapter creation if they aren't"
  (DXGK_DRIVERCAPS docs). The same rule applied to our WDDMVersion 1.3 explains the stop.
- WDDM 1.2 caps table: **GDI Hardware Acceleration = M for render-only** (`PresentationCaps.SupportKernelModeCommandBuffer`, i.e. a
  DxgkDdiRenderKm). v0 reported 0 and had no RenderKm: the prime suspect.
- `PresentationCaps.AlignmentShift` "Must be >= 2" (d3dkmddi.h); v0 left 0.
- MCDM guidelines (Microsoft's current spec for a non-display WDDM adapter): MultiEngineAware TRUE, PreemptionAware TRUE,
  SupportPerEngineTDR TRUE, CancelCommandAware "as appropriate" (we provide CancelCommand), HighestAcceptableAddress >= the highest RAM
  address (ours 40-bit covers ruan's 0x9xxxxxxxx), MCDM itself needs WDDM 2.6 + GPUVA + QUERYSEGMENT4 (not our model; noted for v1).
**v0.1 (driver 0.0.0.2):** `Parameters\Caps` bits pick the DRIVERCAPS variant at each armed start: 1 GDI kernel-mode command buffer
(+ RenderKm stub, texture shifts), 2 CancelCommandAware, 4 WDDM 1.2 instead of 1.3, 8 DriverSupportsCddDwmInterop, 0x10 no preemption,
0x20 no FlipOnVSyncMmIo; AlignmentShift 2 always. Every QueryAdapterInfo call is logged with its return status, the DRIVERCAPS values
are logged, GetNodeMetadata/CalibrateGpuClock/RenderKm/DestroyContext calls are logged.
**Run:** `61-wddm-v01.ps1` (test name v01; the old 60 is in `drivers/ruanwddm/done/`). It updates 0.0.0.1 -> 0.0.0.2, then sweeps
Caps 0x3, 0xB, 0x7, 0x13, 0x23, 0x1, 0x0 with one armed restart each in the same boot (v0.x touches no GPU hardware, so this is safe
even with G2a's GMU running), stops at the first variant where the device stays `OK`, and dumps the `Microsoft-Windows-DxgKrnl-Admin`
and `-Operational` logs plus Display/DxgKrnl System events (they may name the rejected cap directly).
**Pass:** a `PASS with Caps 0x…` line, then (after it) `QueryAdapterInfo type 5 …` (segments) and type 0/6 lines and CreateDevice/GetNodeMetadata
calls. **Fail:** every variant ends `problem 43` -> the event-log section and the last `QueryAdapterInfo` line are what I need back.

## 2026-12-05 v0.1 result and v0.2 (enumeration test)
**v0.1 on the device (03:44, V):** every Caps variant failed the same way. The DxgKrnl-Admin log gives the reason for each armed start:
`id 549 Adapter start failed for VendorId (0x0) failed with the status (Object Name not found.), reason (StartAdapter_AddAdapterFailed)`
(the unarmed boot start: `StartAdapter_DdiStartDeviceFailed`, by design). So DRIVERCAPS is not the problem: dxgkrnl's own AddAdapter step
fails with STATUS_OBJECT_NAME_NOT_FOUND (c0000034) after our StartDevice + caps.
**Evidence and inference:**
- Inbox `basicrender.inf` / `basicdisplay.inf` (V, local copy `research-src`-like `/DATA/tank/ruan-win/wifi/prior-art-src/inbox-inf/`) are
  root-enumerated **Class=System** and write no software-key values (no UMD names); `wvmbusvideo.inf` (Hyper-V) none either. So missing
  UMD registry values are unlikely to be the cause (I).
- Every community WDDM driver that started on ARM (topaz-woa, OnePlus Open, Fold3) is **ACPI-enumerated** (V: forks-survey). OnePlus
  `ddi.c` (read for facts, nothing copied; unlicensed) notes that dxgkrnl failed their start with **c0000034** when their device's
  resource requirements were changed, i.e. dxgkrnl's start depends on what the bus reports.
- Root-enumerated PDOs have no bus address/number/type GUID; IoGetDeviceProperty returns STATUS_OBJECT_NAME_NOT_FOUND for those (I).
  Prime suspect: AddAdapter reads one of them.
**v0.2 (driver 0.0.0.3 + new ruanbus):**
- StartDevice logs IoGetDeviceProperty status for enumerator/hwid/location/bustype/legacybus/busnumber/address/uinumber and
  DxgkCbGetDeviceInformation (registry path, resources, memory) -> shows which ones a root PDO lacks.
- `bus/ruanbus` (KMDF, MIT, own code): Root\RuanBus with one static child PDO `RUAN\VEN_5143&DEV_0710` (own bus type GUID, PNPBus,
  bus number 0, address 0; 0x5143 = Qualcomm's PCI vendor id, in case dxgkrnl parses VEN_ from the id). ruanwddm.inf matches it too.
- `62-wddm-v02.ps1` (test v02): A = armed start on Root\RuanWddm (diagnostics), then disable it; B = install ruanbus, armed start on the child;
  then the DxgKrnl-Admin log. No GPU access in either.
- If B also fails with 549/c0000034: next is an ACPI node (own UEFI tree /DATA/tank/ruan-win/uefi-gpu, Device GPU0 with _HID and a _CRS
  memory window + SPI 332), which is the shape the working community drivers use.

## 2026-12-05 v0.2 result and v0.3
**v0.2 (03:51, V):** A (Root devnode): props enumerator 'ROOT', hwid ok; **location, bustype, legacybus, busnumber, address, uinumber
all C0000034**; DxgkCbGetDeviceInformation ok (regpath …Class\{4d36e968…}\0001, 0 resources, mem 180b92000, highest 980000000);
then 549 AddAdapterFailed c0000034 again. B: Root\RuanBus OK, child `RUAN\VEN_5143&DEV_0710\1&2D12BED1&0&0` = **CM_PROB_FAILED_ADD**
(AddDevice failed; no StartDevice). Likely our own v0.x single-adapter guard (`ad` global: "second adapter refused", logged only to
LastBoot), because the disabled root devnode's context was still allocated (I).
**v0.3 (driver 0.0.0.4):** one adapter context per devnode (no global slot; CreateDevice/CreateContext use the adapter handle), and an
`AddLog` value appended across driver loads (DriverEntry, DxgkInitialize, AddDevice enter/exit with enumerator and live count,
StartDevice, StopDevice, RemoveDevice, Unload). `63-wddm-v03.ps1` (test v03): works from the current tablet state (root devnode
disabled, ruanbus + child present), updates the child to 0.0.0.4 (one restart if needed), logs AddLog, one armed start on the child,
then AddLog/LastBoot/DxgKrnl-Admin. PS rule from now on: functions return arrays with `,@(…)` (windows/ session fix).
**Next if the child fails at dxgkrnl again (549 / c0000034):** the ACPI GPU node in an own UEFI tree (uefi-gpu): Device GPU0 with
_HID/_UID, memory windows and SPI 332, then the INF matches that ACPI id.

## 2026-12-05 v0.3 result and v0.4 (ACPI GPU0)
**v0.3 (04:01, V):** AddLog: DriverEntry, DxgkInitialize 0, our AddDevice ok on the ruanbus child (enumerator 'RUAN'), RemoveDevice 1 ms later,
Unload; child stays CM_PROB_FAILED_ADD, no 549. So dxgkrnl's own AddDevice path rejects the synthetic-bus PDO right after our callback
(on the Root PDO it got further: StartDevice, then AddAdapter c0000034). A synthetic bus is not enough.
**v0.4:** ACPI enumeration, the shape every working community WDDM driver on ARM uses.
- `out/uefi-gpu-wddm.img` (sha256 3c215835f9b32f7e…) from tree uefi-gpu = uefi-ucsi L + DSDT_GPU (acpi/README.md). Verified (V): build rc 0,
  1 warning:-line as L (ArmPsciResetSystemLib LIBRARY_CLASS); the DSDT section in the AcpiTablesGPU FFS == DSDT_GPU.aml (3352 B, RUAN0016);
  RuanTest.efi has the L strings (femto CFG0 fix, host mode); uefi-ucsi untouched (its image/log still 02:43).
- ruanwddm 0.0.0.5: INF also matches ACPI\RUAN0016 (code unchanged except the version string).
- `64-wddm-v04.ps1` (test v04): refuses unless ACPI\RUAN0016 exists; removes the ruanbus child, Root\RuanBus and the ruanbus package; binds
  0.0.0.5 to the ACPI node (unarmed: Code 10), checks version + service image hash, one armed start, then AddLog/Status/DxgKrnl-Admin/
  display adapters/Win32_VideoController.

## 2026-12-05 v0.4 result and v0.5
**v0.4 (V):** on ACPI\RUAN0016 the bus props are fine (bustype, legacybus 0x11, busnumber 0; location/address/uinumber still C0000034),
VendorId now 0x4E415552 from the HID; AddAdapter still fails c0000034. STATUS_OBJECT_NAME_NOT_FOUND is what ZwOpenKey/ZwQueryValueKey
return for a missing key/value (I).
**v0.5:** measure instead of guess: Process Monitor (ARM64) captures the System process's registry lookups during one armed start; the
NOT FOUND paths name what dxgkrnl wanted. Plus the registry dumps (software key, VideoID, Control\Video, Basic Display/Render for
comparison) and one variant with UMD names set live (placeholder ruanumd.dll in the DriverStore). If the trace points at something
ACPI-side (location/address), the next image adds `Name (_ADR, 0)` to GPU0.

## 2026-12-05 v0.5 result, the bugcheck, and v0.6
**v0.5 (04:26, V):** Process Monitor worked. The System process's registry misses during the armed start included the adapter's software
key `Class\{4d36e968…}\0002\UserModeDriverName/Wow/Wow2/X64/WSL, DisplayUserModeDriverName*, OpenGLDriverName*, Features` and
`Enum\ACPI\RUAN0016\0\Devices`, `LocationInformation`. Armed start #1 with UserModeDriverName/Wow + InstalledDisplayDrivers set got **past
AddAdapter for the first time**: QueryAdapterInfo 1 -> 0, type 47 (64BITONLYCAPS) -> C00000BB, GetNodeMetadata node 0, then bugcheck
0x7E (c0000005, fffff802f430231c, ffffc40feb1ffa48, ffffc40feb1ff4d0).
**Dump analysis (V, /DATA/tank/ruan-win/crash/120526-10765-01.dmp, own parser of the triage driver list):** PC fffff802f430231c =
**ruanwddm.sys + 0x231c** (base fffff802f4300000, size 0x1d000); 0.0.0.6 disassembly there = `str w9,[x1]` in CreateDevice =
`cd->pInfo->DmaBufferSize = …`. `DXGKARG_CREATEDEVICE.pInfo` is a **union with the input Flags** ("obsolete: backward compatibility only",
d3dkmddi.h L1488-1492), so the write went through the flag bits as a pointer. Our bug alone; ruangpu (loaded, GMU+GX on from G2b) is not
involved, and no GPU register was touched. dxgmms1.sys (the WDDM 1.x memory manager) was loaded for our adapter.
**v0.6 = ruanwddm 0.0.0.7:** CreateDevice no longer touches pInfo (verified in the disassembly: reads Flags, stores hDevice); the INF writes
UserModeDriverName (4 x %13%\ruanumd.dll), UserModeDriverNameWow and InstalledDisplayDrivers into the software key; HISTORYBUFFERPRECISION
answered (64 bits); BuildPagingBuffer operations logged (first 20). Everything else unchanged; still render-only, no GPU access.
`66-wddm-v06.ps1` (test v06): needs out/uefi-gpu-wddm.img; update, dump the software key (the INF values must be there), one armed start,
20 s later the device state and Status again, AddLog, DxgKrnl-Admin, adapters, Win32_VideoController, dxdiag.

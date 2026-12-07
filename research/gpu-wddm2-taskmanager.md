# ruanwddm in Task Manager + Device Manager "Display adapters": what it takes (research, 2026-12-05)

Research and plan only: no tablet use, no build. Tags: **[V]** = seen (header line, Microsoft doc, binary/disassembly),
**[G]** = guess/inference. Binaries read here (read only, host side): `dxgkrnl.sys` + public PDB (10.0.26100, WinPE boot.wim,
PDB GUID 508CE9C1-85F9-2B13-B2E2-5D432D6C0956, the same copy as `/tmp/gpuroute/dxg`), `dxgmms2.sys` (same boot.wim),
`Taskmgr.exe` and `DXCore.dll` (`/DATA/tank/ruan-win/w3/install-pro.wim`, Win11 Pro 26100.1). The tablet may run a newer build: the
addresses below belong to these copies only.

## Short answer
1. Task Manager shows GPU data only for **WDDM 2.0+** drivers [V, MS DirectX blog]. In dxgkrnl, "WDDM 2" means the driver's
   `DXGK_DRIVERCAPS.WDDMVersion` >= 0x2000. That value picks dxgmms2 (`DXGADAPTER::IsDxgmms2`) and becomes the KMT driver version 2000 [V, disasm].
2. Render-only is fine: Task Manager enumerates through DXCore + PDH "GPU Engine" counters, not through the display stack [V, Taskmgr strings].
   DXCore lists adapters that have no D3D UMD through the hardware-type attributes; an INF can declare `DXCoreAttributes` [V doc, V third-party INF].
3. The usage graph = VidSch running time per node/engine (`\GPU Engine(*)\Running Time`, `engtype_3D` from our GetNodeMetadata). Memory =
   VidMm segment usage (`\GPU Adapter Memory(*)\Dedicated/Shared Usage`). **Turnip work over D3DKMTEscape bypasses both: it shows 0 %** [V/G].
4. Memory model: **neither GpuMmu nor IoMmu is needed.** WDDM v2 keeps "No GPU virtual address support (require patching, default)" engines:
   allocation + patch lists stay, but residency moves to MakeResident [V, residency-overview]. Our aperture segment + Patch model carries over.
5. The cost of WDDM 2.0 physical mode: interface 0x5023 + `WDDMVersion = DXGKDDI_WDDMv2` + QAI 11 (QUERYSEGMENT4) + QAI 15
   (PHYSICALADAPTERCAPS) + a `DxgkDdiSetStablePowerState` stub, plus `D3DKMTMakeResident` in wddmtest. FlipOnVSyncMmIo + MultiEngineAware are
   already set [V].
6. GpuMmu (later, optional) fits Adreno + its own SMMU. IoMmu needs Windows to own the GPU SMMU (IOMMU interface, PASID). On ruan Windows has no
   driver for it; our KMD programs SMMU bank 2 itself. So IoMmu is out [V/G].
7. "Display adapters" in Device Manager = INF `Class=Display` {4d36e968-...}. v0.6 failed in Display class, but v07 failed the same way in System class.
   The cause was the ACPI auto-POST rule, fixed by `DisableAutoAcpiPostDeivce=1` (v0.8a). So Class=Display is a one-variable change now [V, our logs].
8. POST/boot display: `DpiFdoDetectPostDevice` looks at VMBus, the boot-framebuffer resource and the ACPI bus. It does **not** look at the WDDM version.
   Keep `DisableAutoAcpiPostDeivce=1` and no framebuffer range in GPU0 `_CRS`, and BasicDisplay stays POST [V, earlier RE].
   Do not set HybridDiscrete (needs cross-adapter resources) or MiscCaps.ComputeOnly (switches to the MCDM rules) [V doc].
9. Smallest path: **TM-A** Class=Display only (Device Manager goal). **TM-B** WDDM 2.0 physical mode + DXCoreAttributes (Task Manager goal).
   **TM-C** a VidSch-scheduled Render loop (graph moves). **TM-D** later: Turnip submits/BOs through VidSch/VidMm so real work shows.
10. Arm gating keeps every step reversible: a rejected start = 549 / Code 43 on the armed run, Code 10 on unarmed boots, no boot loop.

## 1. What Task Manager needs

### 1.1 WDDM version gate
- [V] "The Task Manager's GPU performance data requires a GPU driver that supports WDDM version 2.0 or above." "if you are running on an older
  WDDMv1.x GPU, the Task Manager will not be displaying GPU data". "The data in the Task Manager is gathered directly from VidSch and VidMm."
  https://devblogs.microsoft.com/directx/gpus-in-the-task-manager/
- [V] Where dxgkrnl gets the version (disasm, dxgkrnl 26100):
  - `DXGADAPTER::Initialize`: if the DDI interface version is <= 0x3000, the WDDM version is forced to 0x1000. Otherwise the
    `DXGK_DRIVERCAPS.WDDMVersion` returned by the driver must be one of 0x1000/0x1200/0x1300/0x2000/0x2100/0x2200/.../0x3200. Any other
    value fails with "Miniport returned unknown WDDM version 0x%I64x" (`1c00d975c..1c00d9808`).
  - WDDMVersion > 0x2500 also requires interface > 0xA00B (WDDM2_5), else "Miniport returned incorrect WDDMVersion" (`1c00d8cb4..`).
  - `DxgkConvertWddmVersionToD3DKMTDriverVersion` (`1c005fa18`) maps 0x1300 -> 1300 and 0x2000 -> 2000 (= KMT_DRIVERVERSION_WDDM_2_0). The result is
    stored in the adapter (`str w0,[x19,#0xc1c]`). This is what D3DKMT/dxdiag "Driver Model" report [G for the dxdiag part].
  - `DXGADAPTER::IsDxgmms2` (`1c0005ed8`): `WDDMVersion >= 0x2000`. So WDDMVersion selects dxgmms1 (WDDM 1.x VidMm/VidSch) or dxgmms2.
  - The Learn page for DXGK_DRIVERCAPS calls `WDDMVersion` "reserved, set to zero" for Win7+ drivers. That is stale: dxgkrnl reads and validates it
    (string "Miniport returned unknown WDDM version"). Set it.
  - Today ruanwddm reports `DXGKDDI_WDDMv1_3` with interface 0x4002 (`ruanwddm.c` DRIVERCAPS, `build.sh -DDXGKDDI_INTERFACE_VERSION=0x4002`).
    That is why no Task Manager entry exists now.

### 1.2 How Task Manager enumerates and what feeds the graphs
- [V] `Taskmgr.exe` (26100.1) strings: `base\diagnosis\pdui\atm\main\dxcoreadapterutilization.cpp`, `DXCoreCreateAdapterFactory`,
  `D3DKMTOpenAdapterFromLuid`, `D3DKMTQueryAdapterInfo`, and the PDH paths `\GPU Engine(*)\Running Time`,
  `\GPU Engine(*)\Utilization Percentage`, `\GPU Adapter Memory(*)\Dedicated Usage`, `...\Shared Usage`, `...\Total Committed`,
  `\GPU Process Memory(*)\Dedicated/Shared/Local/Non Local Usage`, plus `engtype_`. Telemetry names `DXCoreAndCountersComparison`
  and `DedicatedMemoryAverage_DXCore/_Counters` suggest both sources are read and compared [G].
- [V] Taskmgr embeds all DXCore attribute GUIDs, including the four hardware-type GUIDs (GPU b69eb219…, COMPUTE_ACCELERATOR, NPU, MEDIA).
- [V] Microsoft: the hardware-type GUIDs "allow DXCore to support devices that don't have a Direct 3D user-mode driver; and enable Task Manager
  to accurately label adapters without needing to infer the hardware type based on Direct 3D runtime support. Exactly one of these GUIDs will be
  reported by a driver, or inferred by DXCore." https://learn.microsoft.com/en-us/windows/win32/dxcore/dxcore-adapter-attribute-guids ;
  "DXCore supports enumeration of MCDM/WDDM devices that don't provide a Direct 3D user mode driver … through CreateAdapterList by using the
  new hardware-type attributes." https://learn.microsoft.com/en-us/windows/win32/dxcore/dxcore-enum-adapters
- [V] `DXCore.dll` strings: registry value names `DXCoreAttributes` and `DXAttributes`; it queries `KMTQAITYPE_DRIVERVERSION_RENDER`,
  `_DRIVER_DESCRIPTION_RENDER`, `_GETSEGMENTSIZE`, `_QUERY_ADAPTER_UNIQUE_GUID`, `_UMD_DRIVER_VERSION`, `_WDDM_1_2_CAPS`, `_QUERYREGISTRY`.
- [V, third-party copy, unverified] An Intel NPU INF declares the type in the adapter software key:
  `HKR,, DXCoreAttributes, %REG_MULTI_SZ%,{D46140C4-ADD7-451B-9E56-06FE8C3B58ED},{248E2800-…},{B71B0D41-…}`
  (https://download.lampertheim.de/Treiber/alt/temp/npu.inf_amd64_cd8a5d1433d600f9/npu.inf). For us:
  `HKR,,DXCoreAttributes,0x00010000,"{B69EB219-3DED-4464-979F-A00BD4687006}"` (= DXCORE_HARDWARE_TYPE_ATTRIBUTE_GPU,
  sdk `dxcore_interface.h:238`). Whether DXCore would infer "GPU" without it for a Display-class render adapter with a placeholder UMD is a guess. Add the key.
- **Usage graph [V blog + G mechanism]:** VidSch accounts running time per node for packets it schedules (DxgkDdiSubmitCommand -> our
  DMA_COMPLETED notify). Engine names/types come from `DxgkDdiGetNodeMetadata` (ours: `DXGK_ENGINE_TYPE_3D`, "Adreno 710 3D").
  dxgkrnl validates node metadata ("Driver reports WDDM 1.3 driver, but does not support node metadata", `ADAPTER_RENDER::CreateRenderCore`).
  **msm escapes (`GEM_SUBMIT` -> ring in `msm.c`) never pass VidSch, so Turnip work shows 0 %.**
- **Memory figures [V doc + G]:** "Dedicated memory … exclusively reserved for use by the GPU and is managed by VidMm"; "Shared memory represents
  normal system memory" (blog). Segment flags `LocalBudgetGroup` / `NonLocalBudgetGroup` (`d3dkmddi.h:2559-2603`, WDDM2+) assign segments
  to the two budgets. With only our 64 MiB aperture segment: Dedicated ≈ 0, Shared = the WDDM2 system-memory budget (about half of RAM) [G].
  Escape BOs (msm BO window) are not VidMm allocations and are not counted.
- NODEPERFDATA (24) / ADAPTERPERFDATA (25) / ADAPTERPERFDATA_CAPS (26) feed clocks, power and temperature. dxgkrnl already asks for 24/25 and accepts
  C00000BB (v0.8a and the v11z log, lines 51-58). Optional, not needed for listing [V/G].

### 1.3 Is a render-only adapter listed?
- [V] The blog lists "all of your WDDMv2 capable GPUs". Hybrid-laptop dGPUs (no display outputs) and MCDM/NPU devices appear in Task Manager.
  Render-only is not excluded [G that ours behaves the same; nothing in Taskmgr strings mentions display ownership].
- [V] Microsoft's own render-only sample (graphics-driver-samples `render-only-sample/rosdriver/Ros.inf`: `Class=Display`,
  `ACPI\BCM2850`, WDDM 1.3) and virtio-win viogpu3d (`viogpu3d.inx: Class=Display`, `DXGKDDI_INTERFACE_VERSION_WDDM1_3`) are both WDDM 1.x.
  VirtualBox VBoxWddm sets WDDMv1_2 (`VBoxMPWddm.cpp`). No public WDDM 2.x KMD was found to copy. OnePlus Open's KMD is WDDM 1.3 too
  (prior-art.md). So this plan builds on the WDK headers + dxgkrnl behaviour, not on a sample.

## 2. Smallest WDDM 2.x memory model

### 2.1 Physical mode (keep our 1.3 model) is a valid WDDM v2 mode [V]
- "Individual engines of a GPU can operate in either physical or virtual mode: In physical mode, the scheduling model remains the same as it is
  with WDDM v1.x. The UMD continues to generate the allocation and patch location lists." https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpu-virtual-memory-in-wddm-2-0
- "To express support for GPU virtual memory addressing, the driver should set the VirtualAddressingSupported cap and GpuMmuSupported or
  IoMmuSupported" (opt-in). https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_vidmmcaps
- Residency table, "No GPU virtual address support (require patching, default)": allocation list "full size, but purely used for patching
  purposes. Any reference to allocation that is not resident will result in the submitting device being put in error (lost)". "Residency in the
  WDDM v2 is controlled exclusively by the device residency requirement list." https://learn.microsoft.com/en-us/windows-hardware/drivers/display/residency-overview
  -> **wddmtest needs the WDDM2 residency sequence** before `D3DKMTRender`: `D3DKMTCreatePagingQueue` (`d3dkmthk.h:6021`) ->
  `D3DKMTMakeResident` (`D3DDDI_MAKERESIDENT`, `d3dukmdt.h:1475`: `hPagingQueue` in, `PagingFenceValue` out) -> if pending, wait on the
  paging queue's sync object for that fence value (`D3DKMTWaitForSynchronizationObjectFromCpu`). Then Render. KMD side unchanged.
  [G] The paging queue's monitored fence on a physical-mode adapter is unproven; a failure here is a wddmtest issue, not a KMD rejection.
- dxgmms2 keeps the physical-mode machinery [V strings]: "Couldn't allocate memory for the DMA buffer patch location list", "DMA buffer can
  only be allocated from an aperture segment" (ours: DmaBufferSegmentSet = 1 = aperture), "DXGKQAITYPE_QUERYSEGMENT4: Driver must provide
  at least one segment".
- dxgkrnl distinguishes physical and virtual nodes [V, disasm `CheckMcdmDdiSubmission` 1c0053028]. Per node, it reads `DXGK_NODEMETADATA.GpuMmuSupported/IoMmuSupported`
  (`d3dkmdt.h:2015-2018`, offsets 0x48/0x49) and adapter VidMmCaps bits 0xC0. Physical nodes -> Patch/Render/SubmitCommand required.
  Virtual nodes -> CreateProcess/DestroyProcess/SetRootPageTable/GetRootPageTableSize/SubmitCommandVirtual required. **That routine runs only for MCDM
  (flag bit 3 of adapter+0xc00, likely ComputeOnly)**. It shows the model; it is not the general WDDM 2 rule list.

### 2.2 What WDDM 2.0 physical mode needs from ruanwddm (exact)
| Item | Evidence | Ours today |
|---|---|---|
| Interface `DXGKDDI_INTERFACE_VERSION_WDDM2_0` = 0x5023 | `d3dukmdt.h:40` | 0x4002 (`build.sh`) |
| `DRIVERCAPS.WDDMVersion = DXGKDDI_WDDMv2` (0x2000) | `d3dkmddi.h:2388`; dxgkrnl list check | 0x1300 |
| `MemoryManagementCaps`: VirtualAddressingSupported/GpuMmu/IoMmu = 0 | VIDMMCAPS doc | 0 |
| `FlipCaps.FlipOnVSyncMmIo = 1` | "Driver reports WDDM version 2.0 or higher but does not support FlipOnVSyncMmIo cap" (CreateRenderCore) | 1 unless Caps bit 0x20 -> retire that bit |
| `SchedulingCaps.MultiEngineAware = 1` | "SchedulingCaps.MultiEngineAware is not set by WDDMv2 driver" (DXGADAPTER::Initialize) | 1 |
| `DxgkDdiCalibrateGpuClock` **and** `DxgkDdiSetStablePowerState` | "Driver is compiled against …WDDM2_0_M2_2_1 or greater, but does not fill in the pfnCalibrateGpuClock or pfnSetStablePowerState DDI"; check at 1c00da8bc..da914 = IsDxgmms2 && !(adapter+0x1bc bits 2/3) && adapter+0xc98 != 0 && interface >= 0x5008 | Calibrate yes, **SetStablePowerState missing** (slot `dispmprt.h:2886`) -> add stub |
| QAI 11 `QUERYSEGMENT4` (`DXGK_QUERYSEGMENTOUT4` / `DXGK_SEGMENTDESCRIPTOR4`, stride-based) | dxgmms2 string; `d3dkmddi.h:2720-2762` | only QAI 5 -> add (same aperture segment) |
| QAI 15 `PHYSICALADAPTERCAPS`: NumExecutionNodes 1, PagingNodeIndex 0, DxgkPhysicalAdapterHandle = `DXGKRNL_INTERFACE::DeviceHandle`, Flags 0 | "Invalid buffer size for DXGKQAITYPE_PHYSICALADAPTERCAPS" (dxgkrnl); VIDMMCAPS doc: "In WDDM 2.x, PagingNode was moved to DXGK_PHYSICALADAPTERCAPS"; struct `d3dkmddi.h:2205` | missing -> add |
| Node metadata GpuMmuSupported/IoMmuSupported = 0, matching adapter caps | "Driver reported GpuMmu support for a node, but the adapter caps do not match" (ADAPTER_RENDER::Initialize) | RtlZeroMemory covers the larger WDDM2 struct once recompiled |
| CreateAllocation: `FlagsWddm2.CpuVisible` (bit 0, same position), `PhysicalAdapterIndex = 0` (union with MaximumRenamingListLength) | `d3dkmddi.h:3798-3847, 3935-3945` | uses `Flags.CpuVisible`/0: same bits, but switch to the WDDM2 names |
| CreateDevice gains input `Pasid`, `hKmdProcess` | `d3dkmddi.h:1485-1496` | we read only Flags: no change |
| `DXGKQAITYPE_QUERYSEGMENT3` | keep (harmless) | yes |
| Unknown QAI types return C00000BB | v0.8a precedent | yes; raise the 60-line QAI log cap so new types show |

Build note [V]: `build.sh` passes `-DDXGKDDI_INTERFACE_VERSION` only to `ruanwddm.c`. `msm.c` and gpucore use no WDDM structs (only `ruanmsm.h`,
`gpucore.h`, `ntifs.h`), so the version mismatch between translation units is harmless.

### 2.3 GpuMmu vs IoMmu (for later; not needed for Task Manager)
- **IoMmu** [V doc]: "both the CPU and GPU share a common address space and CPU page tables … The GPU sends a data request to a compliant IOMMU …
  shared virtual address and a PASID." VidMm "automatically registers any process using the GPU with the IOMMU and obtains a PASID". It needs Windows'
  IOMMU stack (dxgkrnl imports `IoGetIommuInterfaceEx`, SysMm* routines) to own the GPU's SMMU. On ruan the GPU SMMU (0x3DA0000) has no
  Windows driver; ruanwddm/gpucore program context bank 2 directly. **Not viable** [G: no Qualcomm SMMU driver in our image].
- **GpuMmu** [V doc + header]: VidMm owns per-process GPU VA spaces and page-table allocations. The PTE format is abstracted
  (`DXGK_GPUMMUCAPS` `d3dkmddi.h:2113`: PageTableLevelCount, VirtualAddressBitCount, PageTableUpdateMode CPU_VIRTUAL/GPU_VIRTUAL/GPU_PHYSICAL
  `:2055`). DDIs/QAIs it adds: QAI 13 GPUMMUCAPS, QAI 14 PAGETABLELEVELDESC, `DxgkDdiCreateProcess/DestroyProcess`,
  `DxgkDdiGetRootPageTableSize`, `DxgkDdiSetRootPageTable`, `DxgkDdiSubmitCommandVirtual` (`dispmprt.h:2874-2881`), and the paging ops
  UPDATE_PAGE_TABLE(11)/FLUSH_TLB(12)/UPDATE_CONTEXT_ALLOCATION(13)/COPY_PAGE_TABLE_ENTRIES(14)/NOTIFY_RESIDENCY(15) (`d3dkmddi.h:4611-4615`).
  dxgmms2 validates the config ("GpuMmu.PageTableUpdateMode is invalid", "BaseAddress must be aligned to the leaf page table coverage size"). This
  matches Adreno + its own SMMU: CPU-mode PTE writes into LPAE tables, per-context root switch via CP_SMMU_TABLE_UPDATE. That is KGSL's
  per-process pagetable model; GPU-STATE lists "per-process page tables" as deferred. [G] Qualcomm's qcdxkm8380.sys has strings
  "CreatePageTableEngine%d"/"ActivatePageTableEngine%d" (suggests GpuMmu, unconfirmed). Effort: large. Only worth it for D3D12/WSL-class clients.

## 3. Display class and the POST device
- [V, our runs] v0.6 (Class=Display, ACPI GPU0): 549 StartAdapter_PostDeviceIsRenderOnly. v07 (Class=System): same reason. v0.8a: same
  driver + `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\DisableAutoAcpiPostDeivce = 1` -> adapter accepted
  (gpu-ruanwddm-plan.md "v07 result and the POST-device rule"). So the class was never the cause.
- [V, earlier RE] `DpiFdoDetectPostDevice`: VMBus or internal flag -> POST; a memory resource covering the boot framebuffer (from bgfx) -> POST; ACPI
  bus -> POST unless DisableAutoAcpiPostDeivce != 0. The WDDM version is not an input. A WDDM2 bump therefore does not make GPU0 the POST device,
  as long as the INF keeps writing the value (it does: `ruanwddm.inf` HKLM AddReg) and GPU0's `_CRS` has no framebuffer range.
- [V] Precedent for render-only + Class=Display + ACPI: Microsoft ROS (`ACPI\BCM2850`), qcdx8380 (`Class=Display`, `ACPI\VEN_QCOM&DEV_0C36`).
- DRIVERCAPS fields: `SupportNonVGA` concerns releasing POST ownership (leave 0). `HybridDiscrete` requires cross-adapter resources + WDDM 1.3 caps
  (leave 0). `MiscCaps.ComputeOnly` (WDDM 2.6) moves the adapter onto the MCDM checks and is meant for Class=ComputeAccelerator (leave 0)
  [V DRIVERCAPS doc; MCDM INF class: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/mcdm-implementation-guidelines].
- Risks [G]: with Class=Display, DXGI/DWM may enumerate the new render adapter. The placeholder `ruanumd.dll` has no OpenAdapter, so the D3D
  runtime should skip it (v0.5 note), but this is unproven. The unarmed boot-time Code 10 will now show as a yellow bang under Display adapters
  (cosmetic). The devnode's driver key already lives under `{4d36e968…}\0001` in the v11z log while the class reads System. A class change needs
  the devnode reinstalled (remove + install), not an in-place update.
- `DisableNonPOSTDevice` (read per device in `DpiFdoHandleStartDevice`, [V]) would stop non-POST adapters. We never set it.

## 4. Staged plan (each step: one variable, Arm-gated, device run by the windows/ session)

### TM-A: Class=Display, nothing else (goal: Device Manager > Display adapters)
- Change: `ruanwddm.inf` `Class = Display`, `ClassGuid = {4d36e968-e325-11ce-bfc1-08002be10318}`, DriverVer/DRV_VERSION bump (hash check). No code change.
- Install: remove the old devnode/package first (`wddm-remove.ps1`), then install. The class comes from the INF at install time.
- **Prerequisite:** this remove+install path is the one that hit GPU-STATE "RESUME HERE" (`REFUSED: no Parameters key`: setup holds or recreates
  `Services\ruanwddm\Parameters` right after install). Fix that first (wait for setup to finish, or read Arm + knobs from the device's HKR key
  via IoOpenDeviceRegistryKey). Otherwise TM-A ends in REFUSED, which has nothing to do with the Display class.
- Pass: armed start as v0.11 (step 5 ok, aperture/ring self-tests), adapter `Status OK`, no new 549. `Get-PnpDevice -Class Display` lists
  "ruan Adreno 710" next to "Microsoft Basic Display Adapter" (both OK). DWM/desktop unchanged, `Win32_VideoController` shows 2 entries.
  Task Manager: still no GPU (WDDM 1.3), as expected.
- Fail readings: 549 PostDeviceIsRenderOnly again = DisableAutoAcpiPostDeivce missing/ignored (check the value). Desktop black / DWM restart =
  DXGI paired the adapter (read the DWM events; roll back).
- Rollback: `wddm-remove.ps1`, reinstall the 0.0.5.0 System-class package. Unarmed boots stay Code 10 by design.

### TM-B: WDDM 2.0 physical mode (goal: Task Manager Performance tab lists the GPU)
- KMD: `build.sh` interface 0x5023. DRIVERCAPS WDDMVersion `DXGKDDI_WDDMv2`, FlipOnVSyncMmIo forced 1 (drop Caps bits 0x4/0x20).
  QAI 11 + QAI 15 (2.2 table). `DxgkDdiSetStablePowerState` stub (STATUS_SUCCESS). CreateAllocation via `FlagsWddm2`/`PhysicalAdapterIndex`.
  QAI log cap 60 -> 200.
- INF: `HKR,,DXCoreAttributes,0x00010000,"{B69EB219-3DED-4464-979F-A00BD4687006}"` in `[Wddm_SoftwareKey]`.
- wddmtest: CreatePagingQueue -> MakeResident -> wait for the paging fence -> Render (2.1). Print `KMTQAITYPE_DRIVERVERSION` (expect 2000).
- Pass signs, in bisect order:
  1. Status: `DRIVERCAPS … wddm 2000`, `QueryAdapterInfo type 11 … -> 0`, `type 15 … -> 0`, no 549, adapter OK a minute later. Every C00000BB type is logged.
  2. wddmtest: `driver version 2000` and `600d600d RESULT: PASS` (with MakeResident).
  3. `Get-Counter '\GPU Adapter Memory(*)\Shared Usage'` has an instance `luid_0x…_phys_0` for our LUID (per adapter, exists without clients).
     `GPU Engine` instances are per process (`pid_…_luid_…_engtype_3D`) and appear only while a process holds a context on the engine [G]:
     check them in TM-C, not here.
  4. dxdiag Display/Render tab "Driver Model: WDDM 2.0" [G that dxdiag shows the render adapter].
  5. Task Manager > Performance shows "GPU n / ruan Adreno 710 (WDDM v0, render-only test)" with a "3D" engine graph. The user sees it; screenshot on request.
- Fail readings: "Miniport returned unknown WDDM version" = wrong constant. 549 right after DRIVERCAPS/QAI = a missing caps item/DDI (match against
  the dxgkrnl strings in 2.2; dxgkrnl logs its reason to DxgKrnl-Admin). Device lost in wddmtest = missing MakeResident. Counters present but no
  Taskmgr entry = DXCore filter (check DXCoreAttributes in the adapter key; try DXCore enumeration from a small tool).
- Rollback: same as TM-A. Keep the 0.0.5.x WDDM1.3 package as the known-good.

### TM-C: the graph moves
- A wddmtest(2) mode that loops `D3DKMTRender` of a small IB (e.g. CP_NOP/CP_MEM_WRITE) for ~20 s on the 3D context (VidSch-scheduled, Patch
  path proven in v0.9b).
- Pass: `GPU Engine` instances `pid_<wddmtest>_luid_<ours>_…_engtype_3D` exist and `Utilization Percentage` > 0 during the loop; Task Manager 3D
  graph rises, falls after. No KMD change.
- Known limit (not a failure): Turnip/msm-escape work keeps showing 0 %, and Dedicated memory ≈ 0.

### TM-D (later, bigger): make real Turnip work visible
- Either submit Turnip's cmdstream through WDDM (UMD-side D3DKMTRender of a DMA buffer holding an IB to the Turnip BO, so VidSch accounts it),
  or back msm BOs with VidMm allocations (they then count in GPU memory). It touches tu_knl_wddm.cc + msm.c. Decide after TM-C.

### TM-E (optional, much later): GpuMmu
- Only if a client needs per-process GPU VA (D3D12/WSL). DDIs/QAIs listed in 2.3. Not needed for Task Manager.

## 5. Rejected shortcut
- Reporting WDDMVersion 0x2000 while keeping interface 0x4002 passes the version list check (only > 0x2500 is cross-checked against the interface
  [V]). But it puts a 1.3-sized DDI table under dxgmms2 and skips the SetStablePowerState check by accident. Untested combination, so not
  recommended [G]. TM-B does it properly for about the same code size.

## Sources
- MS DirectX blog, GPUs in the Task Manager: https://devblogs.microsoft.com/directx/gpus-in-the-task-manager/
- GPU virtual memory in WDDM 2.0: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpu-virtual-memory-in-wddm-2-0
- GpuMmu model: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpummu-model
- IoMmu model: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/iommu-model
- Residency overview: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/residency-overview
- DXGK_VIDMMCAPS: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_vidmmcaps
- DXGK_DRIVERCAPS: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_drivercaps
- DXGK_PHYSICALADAPTERCAPS: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_physicaladaptercaps
- KMTQUERYADAPTERINFOTYPE: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/ne-d3dkmthk-_kmtqueryadapterinfotype
- DXCore attribute GUIDs / enumeration: https://learn.microsoft.com/en-us/windows/win32/dxcore/dxcore-adapter-attribute-guids ,
  https://learn.microsoft.com/en-us/windows/win32/dxcore/dxcore-enum-adapters
- MCDM INF class: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/mcdm-implementation-guidelines
- Microsoft render-only sample (ROS): https://github.com/microsoft/graphics-driver-samples/tree/master/render-only-sample
- virtio-win viogpu3d (PR #943, head max8rr8@9ed3aab1): https://github.com/virtio-win/kvm-guest-drivers-windows/pull/943
- VirtualBox VBoxMPWddm.cpp: https://github.com/VirtualBox/virtualbox/tree/main/src/VBox/Additions/win/Graphics/Video/mp/wddm
- Intel NPU INF (third-party mirror, unverified): https://download.lampertheim.de/Treiber/alt/temp/npu.inf_amd64_cd8a5d1433d600f9/npu.inf
- Local: WDK/SDK 10.0.26100 headers in /DATA/tank/ruan-win/buildenv/x (`shared/d3dkmddi.h`, `shared/d3dkmdt.h`, `shared/d3dukmdt.h`,
  `km/dispmprt.h`, `um/dxcore_interface.h`); qcdx8380 200.0.57.0 in /DATA/tank/ruan-win/research-src/gpu.

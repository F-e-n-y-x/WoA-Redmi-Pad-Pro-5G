# IPAB Bus Interface (`qcipa7280.sys` <-> `IPAB\QCOM0AD7`) — Static RE Spec (Step R1)

Target source binaries analyzed (from `/DATA/tank/ruan-win/wifi/lisa-src`, `AistopGit/windows_oem_xiaomi_lisa` `HEAD`, `SC7280` sibling):
- `qcipa7280.sys` (ImageBase `0x140000000`, DriverVer `06/12/2024,1.0.4056.4400`, KMDF 1.33) — FDO on `ACPI\QCOM0A6A`, enumerates child PDO `IPAB\QCOM0AD7` (`IpaBusAddQcNetAdapterChild`).
- `qcmbbnetadapterfilter7280.sys` (ImageBase `0x140000000`, KMDF 1.33) — `LowerFilters` (`QcMbbNetAdapterFilter`) on `IPAB\QCOM0AD7`, embeds QBI (`qbi_hc_*` / `qmi_cci_xport_ipc_wdf.c`).
- `qcmbbnetadapter7280.sys` (ImageBase `0x140000000`, KMDF 1.33 + MBBCx/NetAdapterCx) — FDO (`QcMbbNetAdapter`) on `IPAB\QCOM0AD7`.
- `qcipa7280.inf`, `qcipaext7280.inf`, `qcmbbnetadapter7280.inf`, `qcmbbnetadapter_ext7280.inf`, `mbbntad_resources.bin` (`\_SB.IPA.NTAD`, `/arc/client/rail_cx`).

---

## 1. Driver Stack & Responsibility Split

```
Windows WwanSvc / NDIS / TCPIP (ppip <-> flpp4, flpp6)
   │
   ▼
qcmbbnetadapter7280.sys  (FDO on IPAB\QCOM0AD7, NetAdapterCx + MBBCx + QMAP)
   ├── queries mbb_460 {1403c86e-a970-488e-b07a-8ca481247057} (0x50 B)  [MBIM/QBI ctrl]
   ├── queries mbb_2e8 {cd3157e5-cc62-4967-aa23-7191685c9419} (0x88 B)  [Data plane]
   └── sends internal IOCTL 0x00032800 down PDO stack                  [Idle/Wake IRP]
   │
   ▼
qcmbbnetadapterfilter7280.sys  (LowerFilter on IPAB\QCOM0AD7, QBI engine)
   ├── publishes mbb_460 (0x50 B) & mbb_2e8 (0x88 B) up to qcmbbnetadapter7280
   ├── talks directly to qcipcrouter via interface {80932dc7-7f69-4040-9312-f9997d587c76} (QCCI)
   ├── opens \Device\AMSSStats + sends IOCTL 0x9ca32c00 (buf tag 0x412, opt)
   ├── passes internal IOCTL 0x00032800 down to PDO
   └── queries IF2 {7aa6bb80-923e-4a2b-b2a6-972e83bc0021} (0xb0 B) from qcipa7280 PDO
   │
   ▼
qcipa7280.sys  (PDO IPAB\QCOM0AD7 created by ACPI\QCOM0A6A FDO)
   ├── publishes IF1 {b38290e5-3cd0-4f9d-9937-f5fe2b44d47a} (0x48 B)
   ├── publishes IF2 {7aa6bb80-923e-4a2b-b2a6-972e83bc0021} (0xb0 B)
   ├── handles internal IOCTL 0x00032800 (forwarded to parent queue @ 0x1400284e0 -> 0x140005b00)
   └── owns ALL IPA HW / GSI microcode (`ipa_fws.elf`), BAM/MMIO, doorbells, DMA rings
```

**Core Finding:** `qcmbbnetadapter7280.sys` and `qcmbbnetadapterfilter7280.sys` **never** touch IPA MMIO, GSI rings, `ipa_fws.elf`, or physical doorbells. Every interaction across `IPAB\QCOM0AD7` is a packet-buffer-level virtual pipe API (`IF2`) plus one `0x00032800` idle/wake internal IOCTL. `qcipa7280.sys` copies TX/RX QMAP packet buffers into its own DMA descriptors inside `IPATransferData`.

---

## 2. Child PDO Interfaces Exposed by `qcipa7280.sys`

### 2.1 `IF1` — `{b38290e5-3cd0-4f9d-9937-f5fe2b44d47a}` (Size `0x48` = 72 B, Version `1`)
Registered on child PDO at `0x140005300` (`WdfDeviceAddQueryInterface`), struct initialized at `0x14000520c`:

| Offset | Addr (`qcipa7280`) | Behavior observed |
|---|---|---|
| `+0x00` | — | `Size = 0x48`, `Version = 1` |
| `+0x08` | — | `Context = PDO` (`[sp+0x8]`) |
| `+0x10` | `0x140004090` | `InterfaceReference` (`ret`) |
| `+0x18` | `0x140004090` | `InterfaceDereference` (`ret`) |
| `+0x20` | `0x140006dd0` | WPP trace only (`void ret`) |
| `+0x28` | `0x140006e10` | Sets `*(uint32_t *)arg3 = 6`, returns `0` |
| `+0x30` | `0x140006e80` | Sets `*(uint8_t *)arg2 = 1`, returns `0` |
| `+0x38` | `0x140006ef0` | Sets `*(uint8_t *)arg2 = 1`, returns `0` |
| `+0x40` | `0x140006f60` | WPP trace only (`void ret`) |

Not queried by `qcmbbnetadapter7280.sys` or `qcmbbnetadapterfilter7280.sys`; standard PNP/D3Cold capability queries (`GetIdleWakeInfo=6`, `SetD3ColdSupport`, `GetD3ColdCapability=1`).

---

### 2.2 `IF2` — `{7aa6bb80-923e-4a2b-b2a6-972e83bc0021}` (Size `0xb0` = 176 B, Version `1`)
Registered on child PDO at `0x140005644` (`WdfDeviceAddQueryInterface`), struct initialized at `0x140003fb8`. Queried by `qcmbbnetadapterfilter7280.sys` at `0x140003364` (`WdfFdoQueryForInterface` with `Size = 0xb0`, `Version = 1`).

| Offset | Addr (`qcipa7280`) | WPP / Function Role | Used by `filter`? | Calling Convention / Notes |
|---|---|---|---|---|
| `+0x00` | — | `Size = 0xb0`, `Version = 1` | Yes | Header |
| `+0x08` | — | `Context` (`x1` from PDO) | Yes | Passed to `InterfaceRef` |
| `+0x10..0x18` | `NULL` / zeroed | `InterfaceReference` / `Dereference` | WDF | Zeroed before `0x140003fb8` (`stp xzr` at `0x140005594`) |
| `+0x20` | `0x140002490` | `IPARegisterClient` | **Yes** (`0x1400028c4`) | `(uint32_t pipeType, PVOID cbFn, PVOID cbCtx, HANDLE *outHandle)` — `filter` calls for idx `0` (`pipeType=0`, `cb=0x1400024f0`) and idx `1` (`pipeType=2`, `cb=0x1400024a0`) |
| `+0x28` | `0x140002d10` | `IPASetupConnection` | **Yes** (`0x140002c24`) | `(HANDLE hPipe, PVOID cfg130)` — `0x130`-byte pipe/QMAP/EP config; `[cfg+0x118] = uint16 ep_id`, `[cfg+0x120] = PFN_DATA_CB` (`0x140002660` UL comp, `0x140002710` DL rx) |
| `+0x30` | `0x140002f00` | `IPAConnect` | **Yes** (`0x140002cf0`) | `(HANDLE hPipe)` -> `NTSTATUS` |
| `+0x38` | `0x140002a40` | `IPAAllocateMemoryBuffer` | **Yes** (`0x140003914`) | `(HANDLE hPipe, uint32_t len, uint32_t count /* 1 */, void **outVa, void **outHMem)` |
| `+0x40` | `0x140002820` | `IPADeallocateMemoryBuffer` | **Yes** (`0x14000396c`) | `(HANDLE hPipe, void *hMem)` |
| `+0x48` | `0x1400031a0` | `IPAModifyEndPointSettings` | No | — |
| `+0x50` | `0x140003300` | `IPAGetPipeId` | **Yes** (`0x14000323c`) | `(HANDLE hPipe, uint32_t *outEpId)` -> writes `*outEpId = *(uint32_t *)hPipe`; used by `qbi_hc_get_ep_id` for pipes 0 & 1 |
| `+0x58` | `0x140003510` | `IPADisconnect` | **Yes** (`0x140002e9c`) | `(HANDLE hPipe)` |
| `+0x60` | `0x140003800` | `IPATransferData` | **Yes** (`0x140003be0`) | `(HANDLE hPipe, void *buf, uint16_t len, uint32_t dir /* 2 */, void *userCtx)` — returns `0` sync or `STATUS_PENDING (0x103)`, completes via `[cfg+0x120](&evt)` |
| `+0x68` | `0x1400039b0` | (helper) | No | Calls `0x14000a328` / `0x14000fc20` |
| `+0x70` | `0x140003a20` | `IPAGetBAMIPAPhysicalAddr` | No | — |
| `+0x78` | `0x140003330` | `IPAGetSupportedTransferModes` | No | Not called by `filter` (`qcipa` returns `1` or `{1, 3}`) |
| `+0x80` | `0x140003ac0` | `IPAUpdataXferRsrcIdx` | No | — |
| `+0x88` | `0x140003bb0` | `IPAGetDoorBellAddress` | No | — |
| `+0x90` | `0x140003d00` | `TryAcquirePipeLock` | **Yes** (`0x140003d20`) | `(HANDLE hPipe)` -> calls waitlock acquire `(pipe->lock, 1)` |
| `+0x98` | `0x140003d10` | `ReleasePipeLock` | **Yes** (`0x140003d70`) | `(HANDLE hPipe)` -> calls waitlock release `(pipe->lock); return 0` |
| `+0xa0` | `0x140003e00` | `QueueWakeWorkItem` | **Yes** (`0x140003dc4`) | `(HANDLE hPipe)` -> queues WDF workitem (`0x140003d40`) invoking stored callback `[pipe+0x2a8](1, [pipe+0x2b0])` |
| `+0xa8` | `0x140003f90` | `IsPipeStarted` | No | Checks `*(uint32_t *)(ep + 0x3500) == 9` |

**Only 10 of 18 slots of `IF2` are ever invoked by `qcmbbnetadapterfilter7280.sys`:** `+0x20`, `+0x28`, `+0x30`, `+0x38`, `+0x40`, `+0x50`, `+0x58`, `+0x60`, `+0x90`, `+0x98`, `+0xa0` (11 functions; `+0x90`/`+0x98` are lock acquire/release).

### 2.3 Data Transfer & Callback Structures
- **`mbb_2e8+0x58` (`0x140003b60`) / `IF2+0x60` (`IPATransferData`) request:**
  - `qcmbbnetadapter7280` passes struct `pXfer`: `{ int32_t pipeIdx; void *buf; uint16_t len; void *userCtx; }` (`+0x00, +0x08, +0x10, +0x18`).
  - **UL TX (`pipeIdx = 0`):** seen at `qcmbbnetadapter7280` `0x140008f88..0x140008fd0` (`pipeIdx=0`, `buf=x8`, `len=w27`, `userCtx=x22`).
  - **DL RX buffer post (`pipeIdx = 1`):** seen at `qcmbbnetadapter7280` `0x140005ae8..0x140005b48` (`pipeIdx=1`, `buf=x25`, `len=0x7800` (30720 B max QMAP NTB), `userCtx=x23`).
- **`IF2+0x28` `[cfg+0x120]` completion/indication callback (`0x140002660` for pipe 0, `0x140002710` for pipe 1):**
  - Input struct `[x20]` (`0x20` bytes): `{ uint32_t status_or_pipe; void *buf; uint16_t len; void *userCtx; }` (`+0x00, +0x08, +0x10, +0x18`).
  - Filter repackages into `0x20`-byte struct `{ uint32_t field0, 0; void *buf; uint16_t len; uint16_t 0; uint32_t 0; void *userCtx; }` and calls `[filter_ctx + 0x1e8]` (registered by `qcmbbnetadapter7280` via `mbb_2e8+0x20`).

---

## 3. Internal IOCTL `0x00032800` (Only Bus IOCTL)

- **Sender:** `qcmbbnetadapter7280.sys` at `0x14000faac` (`WdfIoTargetFormatRequestForInternalIoctl` with `IoControlCode = 0x00032800`), linked to `SelectiveSuspend` / `WdfDirectedPowerTransitionEnable = 1` (`qcmbbnetadapter7280.inf`).
- **Receiver:** `qcipa7280.sys` child PDO `EvtIoInternalDeviceControl` (`0x140006880`) forwards all requests via `WdfRequestForwardToParentDeviceIoQueue` to parent queue `0x1400284e0`.
- **Parent queue `0x1400284e0`:** compares `IoControlCode == 0x00032800` (no other IOCTL codes exist in the switch). `0x140005b00` calls `WdfRequestRetrieveInputBuffer(Req, 0x28, &buf, NULL)` (40-byte wake/idle callback context) and holds/processes the pending wake request (`IpaBusProcessWakeRequest`), failing if missing with `0xC0000010` / completing on wake/D0. Returning `STATUS_PENDING` (or completing on cancel/wake) satisfies Selective Suspend.

---

## 4. External Interface Dependencies of the `IPAB\QCOM0AD7` Function Stack

Observed in `qcmbbnetadapterfilter7280.sys` (beyond `qcipa7280.sys` `IF2`):
1. **`qcipcrouter` device interface `{80932dc7-7f69-4040-9312-f9997d587c76}`** (queried at `0x1400726d0` via `WdfIoTargetQueryForInterface`): QMI `QCCI` transport (`qmi_cci_xport_ipc_wdf.c`) used by QBI for control-plane QMI services (WDS, DMS, NAS, UIM, etc.).
2. **`\Device\AMSSStats`** (optional? opened via `qbi_os_win_io_target_create` at `0x14000d198`, sends `IOCTL 0x9ca32c00` at `0x14000d4a4` with `w9 = 0x412`, same IOCTL as `qcipa7280.sys` `0x140023390`).

---

## 5. Architecture Decision (`Outcome A` vs `Outcome B`) for `ruan` (SM7435 / IPA v5.2)

- **Why stock `qcipa7280.sys` (`SC7280` / IPA v4.11) is NOT directly usable for data plane without careful porting:** `qcipa7280.sys` embeds SM7325 IPA v4.11 register/pipe layout and loads `lisa`'s `ipa_resources.bin` + `ipa_fws.elf`, whereas `ruan` (SM7435) uses **IPA v5.2 / GSI v2.11**.
- **Decision — Clear 2-Step Split (`Outcome A` first for `M4a`, then `Outcome B` for `M4b`):**
  1. **`M4a` (Control plane first: SIM, IMEI, signal bars, carrier scan, SMS, radio state):**
     Write a minimal clean MIT KMDF bus driver **`ruanipab.sys`** (bound to a software/ACPI node creating `IPAB\QCOM0AD7`) that implements **only**:
     - `IF1` (`{b38290e5-...}`, trivial 5 callbacks)
     - `IF2` (`{7aa6bb80-...}`, the 11 callbacks `filter` actually uses — register/connect/alloc/free/get_ep_id/transfer/lock/wake — **stubbing TX/RX packet flow as no-op / complete** with valid EP handles `0` and `1`)
     - Pending/cancellable handler for Internal IOCTL **`0x00032800`** (40-byte wake request)
     - Wait: once `M1` (MPSS PIL) + `M2` (`qcipcrouter` `80932dc7-...` + `GLINK`/`SMEM`) + `M3` (`qcremotefs` EFS) are alive, stock `qcmbbnetadapter7280.sys` + `qcmbbnetadapterfilter7280.sys` + inbox `WwanSvc` can initialize full QBI/MBIM control plane over `qcipcrouter` **without any IPA v5.2 MMIO/GSI code**.
  2. **`M4b` (Real 5G/4G packet data plane):**
     Upgrade **`ruanipab.sys`** behind the exact same `IF2` (`IPARegisterClient`, `IPASetupConnection`, `IPAConnect`, `IPATransferData`, `IPADisconnect`) with our own clean MIT **SM7435 IPA v5.2 + GSI v2.11** engine (informed by Linux `drivers/net/ipa/` + `ruan` DT `ipa@1e00000` + `ruan` `ipa_fws.elf` GSI firmware), OR swap `NetAdapterCx` + QMI directly (`M4b-alt`) if QBI refuses a synthetic EP config. Either way, **zero throwaway work** and `WwanSvc` + Windows cellular UI stay inbox!

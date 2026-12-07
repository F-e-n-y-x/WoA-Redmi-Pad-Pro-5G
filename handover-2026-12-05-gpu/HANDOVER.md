# Handover: Windows on ruan, GPU track first (Claude → agy, 2026-12-05 18:30)

The user wants agy to take over the **GPU work** first. This file gives you what you need to keep going without asking: where things are,
how to build, how to test on the tablet, what is proven, what is next, and the rules. Newest state wins: if `windows/STATE.md`
(newest entries at the end) or `windows/GPU-STATE.md` say something newer than this file, trust them.

Tags: **V** = seen on the device or in a build, **I** = inference, not yet proven.

---

## 0. Ten-line summary
1. Device: Redmi Pad Pro 5G "ruan", SM7435 (Snapdragon 7s Gen 2), Adreno 710 (chip id 0x07010000, KGSL gen7_0 family), 8 GB LPDDR4X (CXMT).
2. Windows 11 Pro ARM64 26100 runs from UFS (LU0 partition `win`, ESP `esp`). It boots from our Mu-Silicium UEFI, which is **RAM-booted with `fastboot boot`**. Nothing is flashed.
3. Our GPU kernel driver is **ruanwddm**: a WDDM 1.3 *render-only* miniport on `ACPI\RUAN0016` (DSDT node GPU0). It includes **gpucore** (`drivers/ruangpu/ruangpu.c` built with `RUANGPU_CORE_ONLY`), which powers the GPU up on its own: GMU firmware, HFI, GX on, CP + SQE, ring, SMMU tables, zap shader through SCM PAS 13.
4. Proven on the device today (V):
   - full bring-up incl. the zap (trust_cntl 1 → 0);
   - the D3DKMT path (user DMA buffer → CP IB → 600d600d);
   - the msm escape interface Turnip uses (3500 submits, ring wrap, 0 mismatches);
   - **Mesa Turnip Vulkan 1.4: vkCmdFillBuffer + a compute dispatch, PASS** (`logs/vktest-20261205-171635.txt`).
5. Turnip does **not** go through WDDM scheduling or VidMm. It sends one `D3DKMTEscape` per msm DRM ioctl; the KMD implements a small msm/KGSL-like model (`drivers/ruanwddm/msm.c`, ABI `ruanmsm.h`).
6. The GPU is **not shown in Task Manager**, because the driver is WDDM 1.3 and Task Manager needs WDDM ≥ 2.0. It is **not under Display adapters**, because the INF class is System. The plan to fix both is `research/gpu-wddm2-taskmanager.md` (stages TM-A..TM-E).
7. The desktop still runs on BasicDisplay (UEFI GOP framebuffer, CPU rendering). There is no WSI/present path yet; Vulkan runs headless only.
8. The zap (GpuMaxStep 5) needs **no SPMI traffic** during its SCM calls. Today that means the battery and buttons drivers (`ruanbatt`, `ruanbuttons`) are set to Start=4 for the test boot and back to 3 afterwards. The in-boot "SPMI quiet" callback is built but not installed (§6).
9. Every GPU test is **Arm-gated and one-shot**. An unarmed boot never touches the GPU; the devnode then shows Code 10 / FAILED_POST_START, which is normal.
10. Suggested next GPU steps, in order: (a) TM-A/TM-B: Display class + WDDM 2.0 physical mode, which makes the GPU visible in Task Manager. (b) Install the SPMI-quiet packages so the zap works without the Start=4 reboot dance. (c) Present path / Zink later.

---

## 1. Rules (from the user, `AGENTS.md`, and memory — do not break them)

**Tablet and PC**
- **Nothing gets flashed** and **no partitions are changed** without the user's explicit OK. Every test is RAM-only `fastboot boot`.
- **boot_a is still the original.** The dual-boot work in §9 waits for the user's OK to flash.
- **Never reset or unbind the PC's USB controllers** (xhci). The user's SSD (sde) is on the same controller; it happened once and forced an ext4 journal recovery. If the tablet doesn't enumerate, ask the user to reseat the cable.
- **Never touch the sde disk.**
- **No LAN scanning.** The tablet's Windows IP is 192.168.10.110 (MAC pinned). If it is unreachable, ask the user.
- **Tablet in Android on USB:** send it to fastboot yourself with `adb -s <redacted> reboot bootloader`. Don't ask the user to press buttons.
- **Check the battery before calling a reset a crash:** in fastboot, `fastboot -s <redacted> getvar battery-voltage`.
- **Do not hard-power-cycle** without reason. AutoReboot=1 and BCD IgnoreAllFailures are set, so a bugcheck reboots by itself.

**Git and GitHub**
- **Main repo commits:** only paths under `windows/`, with an explicit `git add <paths>`. Never `git add -A`; other sessions own `macOS/`, `port/`, `live-changes/`, `work/`. The branch is `macos`.
- **GitHub:** push only when the user asks. The WoA repo `F-e-n-y-x/WoA-Redmi-Pad-Pro-5G` is **PRIVATE**. Its staging clone is `/DATA/tank/ruan-win/gh-woa` (root-owned; run git with `-c safe.directory=...`).
- **Never publish or commit:** EFS/modem partition dumps, IMEI or other per-device IDs, DroidCam/relay frames, the PC root password.

**PC sudo**
- The session runs as user `ayush`. `cycle.sh` / `maint.sh` need root (`sudo`).
- **Ask the user for the sudo password.** It is not stored in any file and must never be written into one.

**Firmware and tests**
- Firmware blobs (GMU/SQE/zap) stay out of git, in `/DATA/tank/ruan-win/gpu/fw`. `build.sh` checks their sha256.
- **After a zap boot, prefer a full power-off before the next non-GPU boot.** Once today, the first L3 boot after a Vulkan/zap boot dropped back to fastboot with no Windows trace (I). The second boot was fine.

---

## 2. Machine, paths, tools

| What | Where |
|---|---|
| Main repo (branch `macos`) | `/DATA/tower/Projects/Redmi Pad Pro 5G` — Windows work in `windows/` |
| Master log | `windows/STATE.md` (newest at end; CHECKPOINT 2026-12-05 18:20 block) |
| GPU log | `windows/GPU-STATE.md` (RESUME HERE section, history G0→v0.11) |
| GPU plans/research | `windows/research/gpu-ruanwddm-plan.md` (v0.x milestones, design), `gpu-turnip-build.md`, `gpu-wddm2-taskmanager.md`, `gpu-prior-art.md`, `gpu-plan.md`, `gpu-windows-step1.md` |
| Big files (not in git) | `/DATA/tank/ruan-win/` — `gpu/` (fw, wddm-pkg, turnip-pkg, spmiquiet-pkg), `buildenv/` (llvm-mingw, WDK/SDK headers, cert, Mesa tree, venv), `out/` (UEFI images), `uefi-*/` (UEFI trees) |
| macOS GPU study (same GPU, earlier port) | `macOS/docs/research/gpu-adreno710.md`, `GPU-METAL-PORT.md`, `gpu-metal-turnip-roadmap.md`, `gpu-irq/`, `gpu-dev/` (read-only for you) |
| Toolchain | clang-cl + lld-link via `windows/tools/kmdf/env.sh` (kernel drivers), llvm-mingw 20261202 `aarch64-w64-mingw32` (user mode, Turnip), osslsigncode + test cert `/DATA/tank/ruan-win/buildenv/cert/ruantest.*` (cert is trusted on the tablet: Root + TrustedPublisher, testsigning on) |

### Tablet access
- **USB (fastboot/adb):** serial `<redacted>`. In fastboot it shows as `18d1:d00d`, in Android as `2717:ff48`, in UEFI PC-link mode as `05c6:f000`.
- **Windows SSH over Wi-Fi:** `RUAN_IP=192.168.10.110 windows/tools/ruan-ssh.sh '<cmd>'` (password auth, user `ruan`). The user is an admin, so commands run elevated.
  - Copy files: `sshpass -p ruan scp -o UserKnownHostsFile=/DATA/tank/ruan-win/ssh/known_hosts -o PubkeyAuthentication=no <files> ruan@192.168.10.110:C:/ProgramData/ruan/...`
  - Run PowerShell from a pushed `.ps1` (`powershell -NoProfile -ExecutionPolicy Bypass -File C:\...\x.ps1`). Quoting through cmd is fragile: `%%`, `$_`, and `if … & cmd` swallows the rest of the line.
  - Diagnostic scripts used today: `windows/tools/maint/gpu/diag/*.ps1` (gpu-state, wddm-v11-log, vk-log, buttons-app, smbios).
- **Booting an image:** `sudo bash windows/tools/maint/cycle.sh <name>` waits for fastboot, then runs `fastboot boot out/uefi-<name>.img`.
  - The allowlist is in cycle.sh: `gpu-wddm`, `gpu-wddm2`, `ucsi-l3`, `db2`, …
  - From Windows, restart into fastboot with `shutdown /r /t 2`. The UEFI marks fastboot on reset, **except** in a boot started by the patched boot image (§9); that one restarts into Android.
- **Once-scripts:** `C:\ProgramData\ruan\once\*.ps1` run as SYSTEM at boot through the RuanBoot service, then move themselves to `once\done\`.
  - Status files go to `C:\ProgramData\ruan\status\`.
  - For one-off SYSTEM runs in the current boot, `schtasks /Create /RU SYSTEM … /TR "powershell … -File x.ps1"` + `schtasks /Run` works.
- **Camera:** the DroidCam relay (`http://192.168.10.10:8090/latest.jpg`) was down today. Ask the user what the screen shows.

### UEFI images (`/DATA/tank/ruan-win/out/`)

| Image | Use |
|---|---|
| `uefi-ucsi-l3.img` | **Daily**: Wi-Fi, ADSP, UCSI/docks, femto PHY fix, SMBIOS RAM fixes. No GPU0 node. |
| `uefi-gpu-wddm2.img` | **GPU tests**: L-series + ACPI GPU0 `RUAN0016` + the SMBIOS fixes. Tree `/DATA/tank/ruan-win/uefi-gpu`. Used for the Vulkan PASS. |
| `uefi-gpu-wddm.img` | Older GPU image without the SMBIOS fix; also proven. |
| `uefi-db2.img` | L3 + the new boot menu, RAM-boot mode (§9). Starts Windows like L3. |

- **Building the GPU UEFI:**
  ```
  cd /DATA/tank/ruan-win/uefi-gpu
  source /DATA/tank/ruan-win/uefi-ruan/.venv/bin/activate
  python3 build_uefi.py -d ruan      # run as root if Build/ is root-owned (it fails silently in 3 s otherwise)
  cp Mu-ruan.img ../out/uefi-gpu-wddmN.img
  ```
  Then add the new name to the cycle.sh allowlist.
- **Never** use `macOS/uefi/build-ruan.sh`: it does an `rsync --delete` of ruanPkg.
- The GPU ACPI node lives in that tree's DSDT. Its source is in `windows/acpi/netrani/` (DSDT_UCSI* + GPU0 snippet); the GPU sub-session added GPU0 to uefi-gpu's copy.

---

## 3. GPU driver architecture (what exists)

### Kernel: `windows/drivers/ruanwddm/` (build: `bash build.sh` → `out/`, then the package `/DATA/tank/ruan-win/gpu/wddm-pkg/`)

**Version:** 0.0.5.0 (v0.11), installed on the tablet as `oem46.inf`.

**Main file `ruanwddm.c`:**
- DxgkInitialize, WDDM 1.3 render-only (`DXGKDDI_INTERFACE_VERSION 0x4002`). Caps/QueryAdapterInfo; one aperture segment at **GPU VA 0x50000000** on SMMU context bank 2.
- CreateDevice/Context/Allocation, BuildPagingBuffer (MAP/UNMAP_APERTURE), Render/Patch/SubmitCommand. DMA buffers go onto the CP ring as `CP_INDIRECT_BUFFER_PFE`.
- Fence page; 1 ms poll, **no interrupts**; no preemption; no TDR reset.

**msm escape core `msm.c` + ABI `ruanmsm.h`:**
- Envelope: magic `'TGPU'` (0x55504754), `nr`, `size`, `ret` (0/-errno), `data[1024]`.
- Supported calls:
  - VERSION ("msm" 1.9.0);
  - GET_PARAM: CHIP_ID 0x07010000, GPU_ID 0, GMEM_SIZE 524288, GMEM_BASE 0, TIMESTAMP = CP always-on counter at 19.2 MHz, plus ruan RING/FENCE diagnostics;
  - SUBMITQUEUE_NEW/CLOSE;
  - GEM_NEW / GEM_INFO / GEM_CLOSE;
  - MMAP / MUNMAP: maps BO pages into the caller, non-cached;
  - GEM_SUBMIT (IBs) and WAIT_FENCE.
- BO window at **0x54000000** (64 MiB). Limits: 64 IBs per submit, 1024 BOs, 32 MiB per BO, 4096 handles.
- PTEs:
  - user RW 0x643, RO 0x6c3 (user-accessible: the CP runs IBs unprivileged);
  - kernel 0x603.
- Page tables are **built before the bank goes live**; changing a live bank caused translation faults in v0.8b.

**gpucore (`../ruangpu/ruangpu.c`, `RUANGPU_CORE_ONLY`):** steps 1–5, run inside DxgkDdiStartDevice when armed.
1. Probe.
2. CX GDSC + GMU clocks.
3. GMU firmware, HFI, GX on.
4. CP: hw_init with hbb 14, SQE, ME_INIT, CP_MEM_WRITE c0ffee01.
5. Zap: SCM PAS 13 into 0x89E1A000, then `CP_SET_SECURE_MODE 0` → scratch 05ec0ff1, trust_cntl 0.

Its status lines are flushed to the registry before each risky access, so after a reset the last line names the access.

**Other files:**
- `umd/ruanumd.c`: placeholder UMD. dxgkrnl requires a UserModeDriverName; it is never really used.
- `bus/`: the old root-bus experiment, unused now.
- `tools/wddmtest.c` (D3DKMT path) and `tools/wddmtest2.c` (Turnip's msm escape sequence, ring wrap, boundary checks). Both built with llvm-mingw.

### Registry knobs (`HKLM\SYSTEM\CurrentControlSet\Services\ruanwddm\Parameters`)

| Value | Meaning |
|---|---|
| `Arm` | 1 = the next StartDevice runs gpucore. Cleared and flushed before the run (one-shot). |
| `GpuMaxStep` | 1..5. 5 = includes the zap. |
| `AllowZap` | Must be 1 for step 5. |
| `RingSubmit` | 1 = DMA buffers go on the CP ring. |
| `MapWriteTest` | Old v0.8c knob, keep 0. |
| `Caps` | 3. |
| `SpmiPaused` | One-shot "pollers are paused" flag for step 5 (see §6). |
| `RuanWddmTest` | Name of the last armed test. The runner **refuses a test name that was already used**; pick a new one each run. |
| `Status`, `RuanGpuStatus`, `AddLog` | Output (multi-sz). |

**Also required (set by the runner):** `HKLM\...\Control\GraphicsDrivers\DisableAutoAcpiPostDeivce = 1` (sic, misspelled in dxgkrnl). Without it, dxgkrnl makes the ACPI adapter the POST device and fails `StartAdapter_PostDeviceIsRenderOnly`.

### Test runner: `windows/drivers/ruanwddm/wddm-v07.ps1` (copied to `C:\ProgramData\ruan\wddm\` by the package)

- **Usage:** `wddm-v07.ps1 <self> <GpuMaxStep> <testname> noacpipost tool`
- **What it does:**
  1. Refuses if `RuanWddmTest` already equals testname, if the cert is missing, or if ruangpu is armed.
  2. Skips the reinstall when the node already has the package version.
  3. Waits for 150 s uptime.
  4. Disables Root\RuanGpu.
  5. Sets the knobs and does one armed `pnputil /restart-device`.
  6. Runs wddmtest2 then wddmtest ("tool").
  7. Dumps Status / RuanGpuStatus / AddLog / DxgKrnl events → `status\wddm-<test>-<time>.txt`.
- **Wrappers:** `71-wddm-v11.ps1` (no zap), `71-wddm-v11z.ps1` (zap, restores Start 3), `72-vk12.ps1` (zap + wddmtest + Turnip vktest; restores Start 3 before vktest).
- **Bug fixed today:** PowerShell variables are case-insensitive, so a loop's `$p` overwrote the key path `$P`. That was the "REFUSED: no Parameters key" error. Never reuse a name that differs only in case.

### User mode: Turnip (`windows/drivers/turnip/`, `research/gpu-turnip-build.md`)

**Build:** `bash windows/drivers/turnip/build.sh all` (fetch | patch | configure | build | vktest | package). Output goes to `/DATA/tank/ruan-win/gpu/turnip-pkg/`.

**Inputs:**
- Mesa main 7841ff3a (27.0.0-devel). The tree is in `/DATA/tank/ruan-win/buildenv/src-turnip/`.
- `tu_knl_wddm.cc`: a port of OnePlus/kevinshroff's MIT backend to current Mesa, credit kept.
- The patch `patches/0001-turnip-windows-arm64-wddm.patch` (10 files, `_WIN32`/meson only).
- The cross file `aarch64-w64-mingw32.cross`; meson/mako from the venv; glslang 16.7.0.

**Fixes baked into the backend:**
- hbb 14, 4-channel macrotile, swizzle 6 (they match ruangpu's hw_init);
- GMEM base 0 (OnePlus used 0x100000, which overlapped the SQE IOVA);
- UCHE trap base 0x1fffffffff000;
- -EBUSY handled as a timeout;
- every live BO is listed in each submit;
- `dsb sy` before each submit;
- `TU_WDDM_TRACE=1` logs each submit.

**Outputs:**
- `vulkan_freedreno.dll`: imports only system DLLs (static libc++/winpthread/zlib).
- `freedreno_icd.aarch64.json`.
- `vktest.exe`: loads the ICD directly, no Vulkan loader on the tablet. Runs fill 0x600DF111 + compute `d[i]=i^0xC0DE0000` and prints RESULT.
- `run-vktest.ps1` → `status\vktest-*.txt`. Default `TU_DEBUG=sysmem,noubwc,nolrz,startup`.

On the tablet the package lives in `C:\ProgramData\ruan\turnip\`.

---

## 4. Device history (all V; logs in `windows/logs/`)

| Step | Result | Log |
|---|---|---|
| G0–G3 (ruangpu KMDF test driver) | probe, clocks, GMU boot + GX, CP c0ffee01 | GPU-STATE.md |
| v0.5–v0.8a | AddAdapter OK after UserModeDriverName; CreateDevice union bug fixed; PostDeviceIsRenderOnly fixed by DisableAutoAcpiPostDeivce | wddm-v07/v08a |
| v0.8b/b2 | aperture map/unmap (tables before bank live, VA 0x50000000) | wddm-v08b, wddm-v08b2 |
| v0.8c | user D3DKMT calls | wddm-v08c |
| v0.9b | **GPU executes a user DMA buffer (600d600d)**. User PTEs 0x643 fixed the stall. | wddm-v09b |
| v0.10 | zap inside WDDM: scratch 05ec0ff1, trust_cntl 0 | wddm-v10-zap |
| v0.11 | msm escapes: VERSION/GET_PARAM/BOs/submit/fences, 3500-submit ring wrap (8 wraps), 0 mismatches | wddm-v11-20261205-161136 (no zap), wddm-v11z-20261205-162213 (zap) |
| **v1.0** | **Turnip Vulkan 1.4.368 "Turnip Adreno (TM) 710": fill + compute PASS, fences 31–32 ms, pipeline compile 15 ms** | vktest-20261205-171635, wddm-v12-20261205-171256 |

---

## 5. How to run a GPU device test (the exact recipe used for the Vulkan PASS)

1. Tablet in Windows (any image). Push the files:
   - Turnip: `scp turnip-pkg/* → C:/ProgramData/ruan/turnip/`.
   - New KMD build: copy `wddm-pkg/*` to `C:\ProgramData\ruan\wddm\`. The runner reinstalls when the version differs: bump `DriverVer` in `ruanwddm.inf`, and keep in mind the old 0.0.5.0 is installed.
2. Write a once-wrapper with a **new test name** (copy `72-vk12.ps1`, change `v12`) to `C:\ProgramData\ruan\once\`.
3. For a zap run (GpuMaxStep 5), set the pollers off for the **next** boot:
   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Services\ruanbatt /v Start /t REG_DWORD /d 4 /f
   reg add HKLM\SYSTEM\CurrentControlSet\Services\ruanbuttons /v Start /t REG_DWORD /d 4 /f
   ```
   The wrapper must set them back to 3, as 72-vk12.ps1 does.
4. Restart and boot the GPU image:
   ```
   shutdown /r /t 2
   # wait for fastboot, then:
   sudo bash windows/tools/maint/cycle.sh gpu-wddm2
   ```
5. RuanBoot runs the wrapper at boot. It waits for 150 s uptime, arms, runs, and logs. About 3 min after boot, read:
   ```
   C:\ProgramData\ruan\status\wddm-<test>-*.txt
   C:\ProgramData\ruan\status\vktest-*.txt
   ```
   You can use `windows/tools/maint/gpu/diag/vk-log.ps1` (edit its glob for your test name). Copy the logs into `windows/logs/` and commit them.
6. Afterwards: restart → fastboot → `cycle.sh ucsi-l3` (or `db2`) for daily use. Prefer a full power-off first after a zap boot (§1).

**Pass signs:**
- `PASS (ACPI GPU0 + gpucore 1..5): adapter stays started`
- `scratch[1] = 05ec0ff1 … trust_cntl 00000000`
- `RESULT: PASS` from wddmtest2 / wddmtest / vktest
- `10 s later: status OK`

**Fail clues:**
- An `st:`/`gpu:` post-mortem with `cp_hw_fault`, `cp_protect`, SMMU `fsr/far`.
- A fence timeout = a GPU hang. There is no reset, so it needs a reboot.
- If the SoC resets, the last `gpu:` line names the access that caused it.

---

## 6. Open items and next steps for the GPU (pick in this order unless the user says otherwise)

### A. Task Manager + Device Manager (user asked "when will I see the GPU in Task Manager")
Plan: `research/gpu-wddm2-taskmanager.md`, from research only; none of it has been tested.

- **TM-A: INF `Class=Display`.** This puts the GPU under Display adapters. It is a one-variable change now that DisableAutoAcpiPostDeivce is set.
  - Risk: DXGI/DWM might try the render adapter (I).
  - Cosmetic: the Code 10 on unarmed boots will show as a yellow mark.
  - The class change forces a reinstall. The runner's reinstall path works since today's `$p`/`$P` fix, but test it.
- **TM-B: WDDM 2.0 "physical mode"** (no GPU VA; "No GPU virtual address support (require patching)" is a valid WDDMv2 mode), so our aperture + Patch model stays. Changes:
  - interface 0x5023, `DriverCaps.WDDMVersion = DXGKDDI_WDDMv2`;
  - new QueryAdapterInfo types 11 (QUERYSEGMENT4) and 15 (PHYSICALADAPTERCAPS, paging node);
  - a `DxgkDdiSetStablePowerState` stub;
  - WDDM2 allocation flags;
  - wddmtest must use paging queue + MakeResident + wait on the paging fence before Render;
  - drop caps bit 0x20;
  - INF `HKR,,DXCoreAttributes,0x00010000,"{B69EB219-3DED-4464-979F-A00BD4687006}"` (hardware type GPU; the source is unverified (I)).
  - Pass: Status shows wddm 2000; types 11/15 return 0; wddmtest PASS; a `GPU Adapter Memory` counter instance exists; Task Manager lists the GPU.
- **TM-C:** a Render loop so the engine graph moves.
- **TM-D (later):** route Turnip work through the scheduler so Task Manager shows it. Escape-only work shows 0 %.
- **TM-E (optional):** GpuMmu.

The doc also covers the POST-device risk: a WDDM version bump does not make GPU0 the POST device; keep no framebuffer in GPU0's `_CRS`.

### B. Zap without the Start=4 reboot dance
- The "SPMI quiet" callback (`\Callback\RuanSpmiQuiet`): gpucore 1.0.0.10 notifies around the zap's SCM calls, and ruanbatt/ruanbuttons pause their SPMI polling and ack.
- **Source:** ruangpu.c (gpucore 1.0.0.10, not yet in a ruanwddm build — bump ruanwddm to 0.0.5.1+).
- **Driver packages:** ruanbatt 1.0.0.6 / ruanbuttons callback build in `/DATA/tank/ruan-win/gpu/spmiquiet-pkg`.
- **Careful:** the installed ruanbuttons is now **1.0.0.8**, which already contains the callback code plus today's power-key fixes. Do not install the older spmiquiet ruanbuttons 1.0.0.3 over it. Rebuild ruanbatt from the current source if needed.
- `devcon disable` of ACPI\RUAN0002/0003 does **not** work ("Disable failed": not disableable), so the old in-boot pause is dead. The callback is the way.
- **Pass sign:** with the pollers at Start 3, the zap run logs `acks 3` + `step 5 ok`.

### C. Robustness the prior-art report calls out (`research/gpu-prior-art.md`)
- IRQ: SPI 300 / INTID 332 needs an ACPI Interrupt in GPU0 `_CRS`. Today the fence poll runs every 1 ms.
- TDR/hang recovery (KGSL gpuRestart sequence).
- SMMU fault reporting (today a fault only shows as a fence timeout).
- Per-process page tables (TTBR0 switch on bank 2 while idle).
- The KGSL ring prologue and CP_EVENT_WRITE fences for 3D.
- The WC/cached alias trap.

### D. Present / desktop (bigger)
- There is no VidPN/display path; DWM stays on BasicDisplay.
- Options:
  - WSI through a CPU copy into a GDI/DXGI swapchain (Turnip WSI for Windows);
  - Zink for GL apps;
  - DXVK later.
- A real display driver (DPU) is a separate, much bigger track: `macOS/docs/research/dpu-scanout-sm7435.md`.

### E. Turnip coverage
- Next tests: render pass in sysmem, then GMEM (drop `TU_DEBUG=sysmem`), then UBWC (needs a check of hbb 14 against the live KGSL value), then vkcube offscreen.
- Watch the KMD limits (§3).

---

## 7. State of the rest (so you don't break it)

**Working in Windows (V):**
- Wi-Fi: WPSS loaded by UEFI, lisa qcwlan; IP .110 pinned.
- ADSP + pmic_glink + UCSI: powered docks, charging + USB. Needs the femto PHY fix driver ruanusbprobe FixPhy=2, which must be **enabled** (ROOT\SYSTEM\0002). A GPU test once left it disabled.
- Touch: ruantouchbb, bit-bang SPI.
- Brightness: ruanbacklight 1.0.0.4.
- Battery: ruanbatt.
- Buttons: ruanbuttons 1.0.0.8. Power-key chatter lockout 500 ms (Device Parameters `PowerLockoutMs`); diagnostics `RuanButtonsStatus`; one-shot `Sdam2Dump`.
- Ruan Fixes app 1.2.2 (`windows/app/RuanControl`, .NET 8, runs elevated at logon). It provides the power key: lock + backlight level 0 + touch HID off, and the next press restores them.
- Windows' own power-button action = Do nothing (on purpose).

**Firmware fixes:** SMBIOS RAM speed 4184/3418 MT/s and maker CXMT (L2/L3).

**Research done, nothing run:**
- Bluetooth: `research/bluetooth.md`. First test B1 = `out/uefi-bt1.img` via `tools/ruan-test.sh`, RAM-only.
- 4G/5G: `research/modem-5g.md` 2026-12-05 section. **EFS backup + user OK gate** before any modem start.

**Audio, sleep (no S3/S0ix), DPU display:** not started for Windows.

---

## 8. Pitfalls hit (save yourself the time)
- **PowerShell:**
  - variables are case-insensitive;
  - functions returning arrays need `,@(...)`;
  - a string like `"$var:"` is a parse error, write `${var}`;
  - `Start-Process` needs a non-empty ArgumentList.
- **cmd over ssh:**
  - `if not exist X a & b`: the `& b` belongs to the `if`;
  - write `%%` in batch, but over ssh it reaches PowerShell as a literal `%%`. Push a .ps1 instead.
- **Glob gotcha:** `wddm-v11-*` doesn't match `wddm-v11z-*`. My wait loop spun on that.
- **Editing CRLF sources** (EDK2 files) with Python `open()` converts them to LF. Restore with `sed -i 's/\r\?$/\r/'`.
- **UEFI build:** fails silently in 3 s when `Build/` is root-owned and you are not root.
- **`taskkill` then `move` of an exe** can fail with "Access is denied" for a second. Wait 2–3 s.
- **Restarts from Windows:**
  - a Windows booted by the **patched boot image** restarts into Android (boot_a), not fastboot;
  - from Windows, `adb` is not available — wait for fastboot, don't call `adb reboot bootloader`.
- **No sleep in the foreground:** the harness blocks long `sleep`. Use `until …; do sleep N; done` loops or background tasks.

## 9. Not GPU, but in flight: power-on dual boot (Claude did this; the user may ask you to finish it)
- **Docs and code:**
  - `research/dualboot.md` §11 (v2) describes everything;
  - tree `/DATA/tank/ruan-win/uefi-db2`, patch `windows/uefi/dualboot2.patch`;
  - UI `BootMenuUi.c`, previews in `windows/testing/bootmenu-preview/`.
- **Images:**
  - `/DATA/tank/ruan-win/dualboot2/patched-boot.img` (sha d33d2e71…);
  - **boot_a backup** `boot_a-20261205.img` (sha 9845921f…, equals the live partition; copy in `/DATA/blue/ruan-win-backup/20261205/`).
- **Tests (RAM-only):**
  - T0 / T1 (0x66 = 00) / T2 / T3 / T4 / T5-fastboot: **PASS**;
  - **T6** (hold Power in the menu → Android fallback) **must be redone carefully**;
  - Recovery pill not tested.
- **Then flash** — **only with the user's explicit OK**:
  ```
  fastboot flash boot_a patched-boot.img
  ```
  Rollback: `fastboot flash boot_a boot_a-20261205.img`.

## 10. Where the tablet is now
- **Android** (slot a, boot_a original). Nothing flashed.
- To start GPU work:
  ```
  adb -s <redacted> reboot bootloader
  sudo bash windows/tools/maint/cycle.sh gpu-wddm2
  ```
- Commits of this session end at `ab7c58c` / this handover's commit on branch `macos`. Nothing was pushed to GitHub today.

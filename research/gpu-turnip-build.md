# Turnip (Mesa Vulkan) for Windows on ARM64 over ruanwddm: build v0.12 (2026-12-05)

Build only. Nothing here has run on the tablet yet. Legend as in gpu-ruanwddm-plan.md: V = verified (built/read), I = inferred.

## What was built (V)
- `vulkan_freedreno.dll`: Mesa main Turnip with a new kernel backend, `tu_knl_wddm.cc`. It sends the msm DRM ioctls as D3DKMTEscape
  to ruanwddm (msm.c). Exports `vk_icdGetInstanceProcAddr`, `vk_icdGetPhysicalDeviceProcAddr` and
  `vk_icdNegotiateLoaderICDInterfaceVersion`. Headless: no WSI, no Vulkan loader needed.
- `freedreno_icd.aarch64.json`: api_version 1.4.368, `library_path .\vulkan_freedreno.dll`. Only needed once the Khronos loader is used.
- `vktest.exe` (vktest/vktest.c, llvm-mingw): loads the DLL directly and runs two cases:
  - vkCmdFillBuffer 0x600DF111 over 64 KiB
  - compute `d[i] = i ^ 0xC0DE0000` (vktest/fill.comp, SPIR-V built at build time)
  Each case checks every dword through the mapping and the program prints `RESULT: PASS/FAIL`.
- `run-vktest.ps1`: checks SHA256SUMS, sets TU_DEBUG + TU_WDDM_TRACE, runs vktest (300 s cap) and appends ruanwddm's Status lines.
  Output: `C:\ProgramData\ruan\status\vktest-<time>.txt`.

Package: `/DATA/tank/ruan-win/gpu/turnip-pkg` (SHA256SUMS):
```
c2dd1ec8d203c7f1d6f48868e22a2ecdfe98cd241723cafc9c2f31f77989ad04  vulkan_freedreno.dll
a6f99848c2de96fb5702ee3e8c72aa95db292332a78fd22e27704f8df49cb60a  freedreno_icd.aarch64.json
abcb6c7309150a9919481e7096b9f6ac2d569e908cc82d1ebb588f6723826338  vktest.exe
3ba307b87e3af0ae3c27fd14ca297237727f67c1b77c471a9d0ddf871ca9d482  run-vktest.ps1
```
The PE timestamp makes every relink produce a new hash. SHA256SUMS in the package always matches its own files, and run-vktest.ps1
checks against it.

**Imports (V, llvm-objdump -p).** System DLLs only:
- `vulkan_freedreno.dll`: KERNEL32, api-ms-win-core-synch-l1-2-0 and the api-ms-win-crt-* sets (convert, environment, filesystem, heap,
  locale, math, private, runtime, stdio, string, time, utility).
- `vktest.exe`: KERNEL32 and api-ms-win-crt-*.
- libc++, libunwind, winpthread and zlib 1.3.1 are linked statically. gdi32 is LoadLibrary'd for the D3DKMT* exports, as wddmtest2 does.

## Versions / inputs (V)
| Input | Version | Where |
|---|---|---|
| Mesa | main `7841ff3a9db769ae3f6206fcd1884c315b6cc700` (27.0.0-devel), gitlab archive tarball sha256 `5fd163a4...0327c0` | buildenv/src-turnip/dl, tree mesa-7841ff3a (git-init'ed pristine, patches = `git diff`) |
| OnePlus turnip-wddm | kevinshroff/oneplus-open-windows `ab6b0c45a00b121bb360097c176e41c8c8fdec81` (2026-11-27), read only | buildenv/src-turnip/oneplus |
| Toolchain | llvm-mingw 20261202 UCRT, clang 23.1.7, aarch64-w64-mingw32 | buildenv/llvm-mingw-20261202 |
| meson / mako / pyyaml / packaging | meson 1.12.1 (pip) | buildenv/venv |
| glslang | 16.7.0 linux release, tarball sha256 `d0b5b4e5...8697b9c` (Mesa needs glslangValidator for float32_spv.h / bvh) | buildenv/src-turnip/dl/glslang |
| prerequisites | `build.sh fetch` creates the venv and downloads/verifies glslang if missing | |
| zlib | 1.3.1 via Mesa's wrap (forced fallback, static); needed by freedreno_rd_output (FD_RD_DUMP) | mesa tree subprojects/ |

**Options.** `-Dplatforms=windows -Dvulkan-drivers=freedreno -Dgallium-drivers= -Dfreedreno-kmds=wddm -Dllvm=disabled`, plus no GL/EGL,
tools, tests, xmlconfig, zstd or perfetto. See `drivers/turnip/build.sh`. There is no shader disk cache, so every run compiles again.

**Files** in `windows/drivers/turnip/`:
- `build.sh [fetch|patch|configure|build|vktest|package|all]`
- `aarch64-w64-mingw32.cross`
- `tu_knl_wddm.cc`
- `patches/0001-turnip-windows-arm64-wddm.patch`: 10 files, +56/-7
- `freedreno_icd.aarch64.json`
- `vktest/` (vktest.c, fill.comp, run-vktest.ps1)

`kmt.h` is copied from `drivers/ruanwddm/tools` (SDK-checked by kmtabi.c).

## ABI comparison: ruanmsm.h (KMD) vs topazgpu_escape.h + Mesa msm_drm.h (V)
| Item | Result |
|---|---|
| magic, envelope | same: `'TGPU'` 0x55504754, `{u32 magic, nr, size; i32 ret; u8 data[1024]}` = 1040 bytes, Type 0 DRIVERPRIVATE, NTSTATUS always success |
| nr numbering | same: 0x40 + DRM_MSM_* (GET_PARAM 0, GEM_NEW 2, GEM_INFO 3, GEM_SUBMIT 6, WAIT_FENCE 7, SUBMITQUEUE_NEW 0xA / CLOSE 0xB), GEM_CLOSE 0x09, VERSION/MMAP/MUNMAP 0x1000-0x1002 |
| ret convention | same: 0 or -errno in `ret` |
| struct offsets | identical for gem_new, gem_info, submit_cmd, submit_bo, gem_submit, wait_fence, submitqueue (host compile of both headers, every field offset compared) |
| `drm_msm_param` | **differs, benign.** 24 bytes in Mesa main (adds `len`, `pad`) vs 16 in ruanmsm.h. `value` is at 8 in both, and the KMD checks `size >= 16`. |
| GEM_FLINK / GEM_OPEN (0x0a/0x0b) | in topazgpu_escape.h, **not** in the KMD; no Turnip path uses them |
| GMEM_BASE | **mismatch, fixed in the shim.** The KMD reports 0 (a7xx). OnePlus `tu_knl_wddm_load` turned 0 into 0x100000, which overlapped the SQE IOVA on macOS. The new backend uses the reported value. |
| highest bank bit | **mismatch, fixed in the shim.** The KMD has no MSM_PARAM_HIGHEST_BANK_BIT and Mesa FD710 says 15. The backend sets `ubwc_config.highest_bank_bit = 14`, `macrotile_mode = 4-channel` and `bank_swizzle_levels = 6`, matching ruangpu's NC_MODE writes (hbbLo 1, RBBM_NC_MODE_CNTL 0). |
| UCHE trap base | Set to 0x1fffffffff000, which matches ruangpu's UCHE_TRAP_BASE write. The OnePlus code left it 0. |
| WAIT_FENCE timeout | The KMD returns -EBUSY (16). Mesa's msm backend only knows -ETIMEDOUT (UCRT 138). The shim treats both as a timeout and loops over the KMD's 10 s cap. |
| GPU_ID | 0 (as Linux a7xx); FD710 is matched by chip id 0x07010000 |
| SUBMITQUEUE_CLOSE | 4-byte payload; the KMD accepts any size |
| D3DKMT structs | from kmt.h (checked against the SDK); OnePlus's own copies have the same layout (pad after hAdapter in CREATEDEVICE) |

**Result: no KMD change needed.** msm.c is untouched.

**Licence.**
- `topazgpu_escape.h` has no licence notice, and OnePlus LICENSING.md says files without a notice are not licensed for reuse. It is not
  copied or included: the shim defines the envelope from the wire facts (= ruanmsm.h).
- The same applies to `mesa-turnip-win-arm64.patch`, which targets MSVC and Mesa ~24.3. It was read for facts only. Every Windows fix
  here was written fresh, and only where a mingw compile or link error needed it.
- `tu_knl_wddm.cc` is MIT and credits the OnePlus file (SPDX MIT) and Mesa's tu_knl_drm_msm.cc, tu_knl_drm.cc and tu_knl_kgsl.cc.

## tu_knl_wddm.cc (new for Mesa main's tu_knl API)
The OnePlus file targets the 24.x interface: a calloc'ed tu_bo, `queue_submit(vk_queue_submit*)` and `submitqueue_new(int prio)`.
Main has:
- BOs in the device sparse array
- `submit_create/add_entries/finish`
- `queue_submit(waits, signals)`
- `queue_wait_fence`
- `submit_bo_list`

So the backend follows tu_knl_drm_msm.cc's kernel-assigned-iova path and swaps only the transport: escape instead of ioctl, MMAP
escape instead of mmap, a WAIT_FENCE vk_sync instead of DRM syncobjs.

**BOs:**
- GEM_NEW with MSM_BO_WC (plus GPU_READONLY), then GEM_INFO(IOVA).
- Each BO is entered in `submit_bo_list`, and **every live BO is listed in each GEM_SUBMIT** (as on msm). The KMD sets lastFence on
  each listed BO, so GEM_CLOSE waits for the newest submit; the OnePlus code listed only command-stream BOs.
- bo_map does GEM_INFO(OFFSET) + MMAP and sets `never_unmap`; bo_finish does MUNMAP + GEM_CLOSE.
- Placed mappings (VK_EXT_map_memory_placed) are refused.

**Sync:**
- Binary type: UNSIGNALED / SIGNALED / FENCE(queue, fence).
- Features as kgsl: BINARY, GPU_WAIT, GPU_MULTI_WAIT, CPU_WAIT, CPU_RESET, WAIT_ANY, WAIT_PENDING. Timelines are emulated
  (vk_sync_timeline), so the runtime submit mode is DEFERRED.
- GPU waits cost nothing: the KMD has one ring and one fence timeline, so ring order covers them. Only wait-before-signal blocks, on
  `timeline_cond`.
- WAIT_ANY polls every 1 ms.
- A submit with no commands signals at the queue's last fence and does not send an empty GEM_SUBMIT.

**Physical device:**
- va window 0x54000000 + 64 MiB (the KMD BO window), which caps the heap at 64 MiB.
- no set_iova, sparse, lazy BOs, preemption or cached memory types
- `has_gpu_timestamp` (TIMESTAMP = CNTVCT 19.2 MHz)

**Other:**
- `dsb sy` before each GEM_SUBMIT, because command streams are written through WC mappings.
- `TU_WDDM_TRACE=1` logs every GEM_SUBMIT.

## Mesa patch (patches/0001, all `#ifdef _WIN32` or meson-only)
- meson: `freedreno-kmds` gets `wddm`, which builds tu_knl_wddm.cc with TU_HAS_WDDM.
- vulkan_freedreno is linked with `vulkan_api.def` and `name_prefix ''`, like lavapipe and radv. Without it mingw names the file
  libvulkan_freedreno.dll.
- util/meson.build: on Windows, cache_ops_null instead of cache_ops_aarch64. EL0 `mrs ctr_el0` / `dc cvac` trap with 0xC000001D on
  Windows (OnePlus fact). With granularity 0, Turnip offers no cached non-coherent type.
- drm-uapi/drm.h: no `<sys/ioccom.h>` on Windows. Only the types are used; ioctl numbers never are.
- tu_knl.cc:
  - `tu_enumerate_devices` calls `tu_knl_wddm_load`
  - the DRM `tu_physical_device_try_create` returns INCOMPATIBLE
  - `tu_bo_unmap` has no mmap path (wddm BOs are never_unmap)
- tu_device.cc:
  - `vk_memory_budget_acquire(0)`, since there is no makedev
  - no `close(local_fd)` when it is -1: UCRT `close(-1)` is a fatal invalid-parameter error
- tu_cs_breadcrumbs.cc: no BSD sockets or pthread_join on Windows. The UDP debug aid is already compiled out (TU_BREADCRUMBS_ENABLED 0).
- freedreno_dt.c: stubs on Windows. It reads /proc/device-tree for perf counters.
- ir3_lexer.l: mingw has no getline, so fgets is used in input_buffer_len pieces.
- Not needed under mingw, unlike the OnePlus MSVC patch: asprintf/vasprintf, strtok_r, clock_gettime, open_memstream, the weak
  ir3_assert_handler and the entrypoint `extern "C"`.

## How to run on the tablet (for the windows/ session; this session did not touch the device)
1. Boot as for wddmtest2: a fresh warm boot of the wddm image, ruanwddm armed with **GpuMaxStep 5 (zap)**. Compute and 3D need
   secure mode off; CP_MEM_WRITE alone did not. Run it in the wddm-v07.ps1 flow right after wddmtest2 (same boot, adapter started), or
   later in the same boot.
2. Copy `/DATA/tank/ruan-win/gpu/turnip-pkg/*` to one folder on the tablet, e.g. `C:\ProgramData\ruan\turnip`.
3. `powershell -ExecutionPolicy Bypass -File C:\ProgramData\ruan\turnip\run-vktest.ps1`. Add the argument `fill` to skip the compute
   case.

   Environment:
   - default `TU_DEBUG=sysmem,noubwc,nolrz,startup`: no GMEM, no UBWC, no LRZ, enumeration diagnostics. An existing TU_DEBUG wins. Add
     `flushall,syncdraw` if the fill hangs.
   - `TU_WDDM_TRACE=1`: one line per GEM_SUBMIT.
   - `TU_GMEM=<bytes>` overrides the GMEM size.
   - `MESA_LOG_LEVEL=debug` gives more output.

   Mesa's log goes to stderr plus the debugger on Windows (util/log.c), at info level in release builds. The DLL and vktest share
   the UCRT stderr, so the script's capture includes the startup, probe and trace lines and every vk_errorf. `MESA_LOG_FILE` is
   POSIX-only.

   Pass signs:
   - `GPU: Turnip Adreno (TM) 710 ...` and `heap 0: 64 MiB`
   - `fill: ... mismatches 0` and `compute: ... mismatches 0`
   - `RESULT: PASS`
   - in st: lines: msm escapes ok, no WAIT_FENCE post-mortem, `device of pid ... destroyed ... leaked total 0`

## Known risks / what the device test must watch
1. **The first real Turnip command stream.** Every v0.11 test was CP_MEM_WRITE / CP_EVENT_WRITE built by hand. Turnip's preamble
   writes many registers (a710_raw_magic_regs, UCHE, RB/CCU). These include CP_PROTECT-covered ranges and context registers that the
   KMD ring never set. vkCmdFillBuffer goes through Turnip's blit path (RB/CCU or 2D), not CP_MEM_WRITE.
   - Watch the post-mortem: CP_PROTECT_STATUS, CP_HW_FAULT, RBBM_STATUS, SMMU FSR/FAR.
   - A hang costs a reboot: there is no GPU reset or TDR recovery yet. On a fence timeout (5 s) or a failed submit, vktest prints
     `RESULT: FAIL` and calls TerminateProcess without teardown. vkDeviceWaitIdle would wait forever, and each GEM_CLOSE would take
     about 2 s on the hung fence. The KMD's process-exit hook removes the mappings; the BO pages stay allocated (counted as "leaked").
     The ring stays stuck.
2. **KMD limits Turnip does not know about:**
   - ≤ 64 cmds per GEM_SUBMIT (a large vkQueueSubmit → -EINVAL → device lost)
   - ≤ 1024 BOs listed (every live BO is listed)
   - BO ≤ 32 MiB
   - 64 MiB BO window in total
   - 4096 handles
   - iovas only page aligned (`has_iova_align` false)
   - each WAIT_FENCE ≤ 10 s

   vktest stays far below all of these. Bigger apps may not.
3. **hbb 14** is what ruangpu programs. With noubwc it barely matters. Before UBWC is turned on, confirm it against KGSL's live value.
   macOS used 16 with its own NC_MODE writes.
4. **Coherency.** BOs are WC on both CPU and GPU, there is a `dsb sy` before submit, and no cached memory types are offered. A stale
   cacheable alias of a BO page (macOS rbu77) would show up as zeroed or old IB words and a CP stall.
5. **No GPU fault reporting.** `device_check_status` always succeeds (MSM_PARAM_FAULTS is 0), so an SMMU fault shows up only as a
   fence timeout.
6. **Single process.** The KMD binds BOs to the D3D device of the creating process. The adapter and device stay open until the
   process exits.
7. **Not tested even on a host.** There is no aarch64 Windows runtime here, so the DLL has only been compiled and linked. Shader
   compilation runs on the device every time (no disk cache). The tiny compute shader should take well under a second.
8. **Not yet supported:** WSI/presentation, sparse, external memory and placed mappings. Next steps (Zink, DXVK) need WSI
   (`TU_USE_WSI_PLATFORM` on Win32 with `sw_device`) and a Vulkan loader registration.

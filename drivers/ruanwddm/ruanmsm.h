/* ruanmsm.h - the msm-over-D3DKMTEscape protocol of ruanwddm (KMD) and its user-mode clients (tools/wddmtest2, later Turnip).
 * SPDX-License-Identifier: MIT
 *
 * Wire format: compatible with the OnePlus topaz-woa protocol (topazgpu_escape.h, MIT) that Mesa's tu_knl_wddm.cc (MIT) speaks:
 * one D3DKMTEscape (D3DKMT_ESCAPE_DRIVERPRIVATE) = one Linux msm DRM ioctl, nr = DRM_COMMAND_BASE + DRM_MSM_* or an extra below.
 * The msm structs are the Linux uapi ones (include/uapi/drm/msm_drm.h, Copyright (C) 2013 Red Hat, Rob Clark, MIT licence),
 * retyped with plain C types so the WDK (clang-cl) and llvm-mingw builds share them. Only what ruanwddm implements is here.
 */
#pragma once

#define RUANMSM_ESC_MAGIC    0x55504754u   /* 'TGPU', as topazgpu_escape.h */
#define RUANMSM_ESC_MAX_DATA 1024u

struct ruanmsm_escape {
    unsigned int magic;
    unsigned int nr;
    unsigned int size;     /* bytes of data[] used */
    int ret;               /* out: 0 or -errno (UCRT/mingw errno values: EINVAL 22, ENOMEM 12, EBUSY 16, EFAULT 14, ENOENT 2) */
    unsigned char data[RUANMSM_ESC_MAX_DATA];
};

#define DRM_COMMAND_BASE           0x40u
#define DRM_MSM_GET_PARAM          0x00u
#define DRM_MSM_GEM_NEW            0x02u
#define DRM_MSM_GEM_INFO           0x03u
#define DRM_MSM_GEM_SUBMIT         0x06u
#define DRM_MSM_WAIT_FENCE         0x07u
#define DRM_MSM_SUBMITQUEUE_NEW    0x0Au
#define DRM_MSM_SUBMITQUEUE_CLOSE  0x0Bu
#define RUANMSM_NR_GEM_CLOSE       0x09u     /* struct drm_gem_close (generic DRM ioctl number) */
#define RUANMSM_NR_VERSION         0x1000u   /* struct ruanmsm_version */
#define RUANMSM_NR_MMAP            0x1001u   /* struct ruanmsm_mmap: map a BO into the caller */
#define RUANMSM_NR_MUNMAP          0x1002u   /* struct ruanmsm_mmap (addr in) */

struct ruanmsm_version { int major, minor, patch; char name[16]; };   /* name "msm" (Turnip checks it) */
struct ruanmsm_mmap { unsigned long long offset, size, addr; };       /* offset = MSM_INFO_GET_OFFSET token; addr out (MMAP) / in (MUNMAP) */
struct drm_gem_close { unsigned int handle, pad; };

#define MSM_PIPE_3D0          0x10u
#define MSM_PIPE_ID_MASK      0xffffu
#define MSM_PARAM_GPU_ID      0x01u
#define MSM_PARAM_GMEM_SIZE   0x02u
#define MSM_PARAM_CHIP_ID     0x03u
#define MSM_PARAM_MAX_FREQ    0x04u
#define MSM_PARAM_TIMESTAMP   0x05u
#define MSM_PARAM_GMEM_BASE   0x06u
#define MSM_PARAM_NR_RINGS    0x07u
#define MSM_PARAM_PP_PGTABLE  0x08u
#define MSM_PARAM_FAULTS      0x09u
#define RUANMSM_PARAM_RING    0x1000u   /* ruanwddm only: ring wraps << 32 | ring-full refusals (diagnostics) */
#define RUANMSM_PARAM_FENCE   0x1001u   /* ruanwddm only: last msm fence the GPU wrote << 32 | last issued */
struct drm_msm_param { unsigned int pipe, param; unsigned long long value; };

#define MSM_BO_GPU_READONLY   0x00000002u
#define MSM_BO_CACHED         0x00010000u
#define MSM_BO_WC             0x00020000u
#define MSM_BO_UNCACHED       0x00040000u
struct drm_msm_gem_new { unsigned long long size; unsigned int flags, handle; };

#define MSM_INFO_GET_OFFSET   0x00u
#define MSM_INFO_GET_IOVA     0x01u
#define MSM_INFO_SET_NAME     0x02u
struct drm_msm_gem_info { unsigned int handle, info; unsigned long long value; unsigned int len, pad; };

#define MSM_SUBMIT_CMD_BUF             0x0001u
#define MSM_SUBMIT_CMD_IB_TARGET_BUF   0x0002u
#define MSM_SUBMIT_CMD_CTX_RESTORE_BUF 0x0003u
struct drm_msm_gem_submit_cmd { unsigned int type, submit_idx, submit_offset, size, pad, nr_relocs; unsigned long long relocs; };
#define MSM_SUBMIT_BO_READ    0x0001u
#define MSM_SUBMIT_BO_WRITE   0x0002u
struct drm_msm_gem_submit_bo { unsigned int flags, handle; unsigned long long presumed; };
#define MSM_SUBMIT_FENCE_FD_IN   0x40000000u
#define MSM_SUBMIT_FENCE_FD_OUT  0x20000000u
#define MSM_SUBMIT_SUDO          0x10000000u
#define MSM_SUBMIT_SYNCOBJ_IN    0x08000000u
#define MSM_SUBMIT_SYNCOBJ_OUT   0x04000000u
struct drm_msm_gem_submit {
    unsigned int flags, fence, nr_bos, nr_cmds;
    unsigned long long bos, cmds;   /* user pointers */
    int fence_fd; unsigned int queueid;
    unsigned long long in_syncobjs, out_syncobjs;
    unsigned int nr_in_syncobjs, nr_out_syncobjs, syncobj_stride, pad;
};
struct drm_msm_timespec { long long tv_sec, tv_nsec; };
struct drm_msm_wait_fence { unsigned int fence, pad; struct drm_msm_timespec timeout; unsigned int queueid; };   /* timeout: relative (as tu_knl_wddm.cc sends it), capped at 10 s */
struct drm_msm_submitqueue { unsigned int flags, prio, id; };

/* sizes as Linux x86_64/arm64 (msm_drm.h); both builds assert them */
#define RUANMSM_ASSERT(c, m) typedef char m[(c) ? 1 : -1]
RUANMSM_ASSERT(sizeof(struct ruanmsm_escape) == 16 + 1024, ruanmsm_sz_esc);
RUANMSM_ASSERT(sizeof(struct drm_msm_param) == 16, ruanmsm_sz_param);
RUANMSM_ASSERT(sizeof(struct drm_msm_gem_new) == 16, ruanmsm_sz_new);
RUANMSM_ASSERT(sizeof(struct drm_msm_gem_info) == 24, ruanmsm_sz_info);
RUANMSM_ASSERT(sizeof(struct drm_msm_gem_submit_cmd) == 32, ruanmsm_sz_cmd);
RUANMSM_ASSERT(sizeof(struct drm_msm_gem_submit_bo) == 16, ruanmsm_sz_bo);
RUANMSM_ASSERT(sizeof(struct drm_msm_gem_submit) == 72, ruanmsm_sz_submit);
RUANMSM_ASSERT(sizeof(struct drm_msm_wait_fence) == 32, ruanmsm_sz_wait);
RUANMSM_ASSERT(sizeof(struct drm_msm_submitqueue) == 12, ruanmsm_sz_queue);
RUANMSM_ASSERT(sizeof(struct ruanmsm_version) == 28, ruanmsm_sz_ver);
RUANMSM_ASSERT(sizeof(struct ruanmsm_mmap) == 24, ruanmsm_sz_mmap);

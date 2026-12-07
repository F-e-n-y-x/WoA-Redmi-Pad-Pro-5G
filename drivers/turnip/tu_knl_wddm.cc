/*
 * tu_knl_wddm.cc - Turnip kernel backend for ruanwddm (Adreno 710, Windows 11 on ARM64): msm DRM ioctls over D3DKMTEscape.
 * SPDX-License-Identifier: MIT
 *
 * Derived from the OnePlus Open "turnip-wddm" backend (github.com/kevinshroff/oneplus-open-windows,
 * drivers/gpu/turnip-wddm/tu_knl_wddm.cc, SPDX MIT): D3DKMT adapter probe (EnumAdapters2 + CreateDevice + VERSION "msm"),
 * one D3DKMTEscape per msm ioctl, WAIT_FENCE-backed vk_sync. Ported to Mesa main's tu_knl interface following
 * tu_knl_drm_msm.cc, tu_knl_drm.cc and tu_knl_kgsl.cc (Mesa, MIT; Copyright 2018 Google, 2015 Intel, 2020 Valve and others).
 * Adapted to the ruanwddm KMD (windows/drivers/ruanwddm/msm.c + ruanmsm.h), see windows/research/gpu-turnip-build.md:
 *  - GMEM base = what the KMD reports (0 on a7xx); the OnePlus 0 -> 0x100000 fallback is gone (it overlapped the SQE IOVA on macOS).
 *  - highest bank bit 14 / macrotile 4-channel / UCHE trap base 0x1fffffffff000: what ruangpu programs (no KMD param for them).
 *  - WAIT_FENCE timeout = -EBUSY (KMD) or -ETIMEDOUT; the KMD caps one wait at 10 s, longer waits loop.
 *  - every live BO is listed in each GEM_SUBMIT (as tu_knl_drm_msm.cc), so the KMD's GEM_CLOSE waits for the last submit that
 *    could use it, not only for command-stream BOs.
 *  - one ring and one fence timeline in the KMD: GPU waits are satisfied by ring order, only wait-before-signal blocks on the CPU.
 * The escape envelope is defined here from the wire format (ruanmsm.h), the msm structs come from Mesa's drm-uapi/msm_drm.h.
 */

#include "kmt.h"   /* windows.h (Mesa builds with WIN32_LEAN_AND_MEAN, NOMINMAX) + the D3DKMT structs, SDK-checked (windows/drivers/ruanwddm/tools/kmtabi.c) */

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "drm-uapi/msm_drm.h"
#include "util/os_time.h"
#include "util/timespec.h"
#include "util/u_atomic.h"
#include "util/u_debug.h"
#include "util/u_dynarray.h"
#include "vk_sync.h"
#include "vk_sync_timeline.h"

#include "tu_cs.h"
#include "tu_device.h"
#include "tu_knl.h"
#include "tu_queue.h"
#include "tu_rmv.h"

/* ---- wire format (= ruanmsm.h, = topazgpu_escape.h) ---- */
#define WDDM_ESC_MAGIC    0x55504754u   /* 'TGPU' */
#define WDDM_ESC_MAX_DATA 1024u
#define WDDM_NR_GEM_CLOSE 0x09u         /* struct drm_gem_close */
#define WDDM_NR_VERSION   0x1000u       /* struct wddm_version */
#define WDDM_NR_MMAP      0x1001u       /* struct wddm_mmap: offset token in, addr out */
#define WDDM_NR_MUNMAP    0x1002u       /* struct wddm_mmap: addr in */
#define MSM(x)            (DRM_COMMAND_BASE + DRM_MSM_##x)

struct wddm_escape {
   uint32_t magic, nr, size;
   int32_t ret;                         /* 0 or -errno (UCRT values) */
   uint8_t data[WDDM_ESC_MAX_DATA];
};
struct wddm_version { int32_t major, minor, patch; char name[16]; };
struct wddm_mmap { uint64_t offset, size, addr; };
struct wddm_gem_close { uint32_t handle, pad; };

/* The KMD checks e->size >= sizeof(its struct); these are its sizes (ruanmsm.h asserts) or larger with trailing fields only. */
static_assert(sizeof(struct wddm_escape) == 16 + 1024, "escape envelope");
static_assert(sizeof(struct wddm_version) == 28 && sizeof(struct wddm_mmap) == 24, "extras");
static_assert(sizeof(struct drm_msm_param) >= 16 && offsetof(struct drm_msm_param, value) == 8, "param");
static_assert(sizeof(struct drm_msm_gem_new) == 16, "gem_new");
static_assert(sizeof(struct drm_msm_gem_info) == 24, "gem_info");
static_assert(sizeof(struct drm_msm_gem_submit_cmd) == 32, "submit_cmd");
static_assert(sizeof(struct drm_msm_gem_submit_bo) == 16, "submit_bo");
static_assert(sizeof(struct drm_msm_gem_submit) == 72, "submit");
static_assert(sizeof(struct drm_msm_wait_fence) == 32, "wait_fence");
static_assert(sizeof(struct drm_msm_submitqueue) == 12, "submitqueue");

#define WDDM_BO_WINDOW_VA   0x54000000ull   /* ruanwddm BO window: aperture 64..768 MiB (msm.c BO_WIN_OFF) */
#define WDDM_BO_WINDOW_SIZE (704ull << 20)
#define WDDM_MAX_WAIT_NS    (10ull * 1000000000ull)   /* msm.c caps one WAIT_FENCE at 10 s */

typedef LONG (WINAPI *PFN_ENUM2)(KMT_ENUMADAPTERS2 *);
typedef LONG (WINAPI *PFN_ESC)(const KMT_ESCAPE *);
typedef LONG (WINAPI *PFN_CLOSE)(const KMT_CLOSEADAPTER *);
typedef LONG (WINAPI *PFN_CDEV)(KMT_CREATEDEVICE *);
typedef LONG (WINAPI *PFN_DDEV)(const KMT_DESTROYDEVICE *);

/* One adapter per process: the KMD binds BOs to the D3D device (and process) that created them. Kept open until exit. */
static struct {
   PFN_ENUM2 enum2; PFN_ESC esc; PFN_CLOSE close; PFN_CDEV cdev; PFN_DDEV ddev;
   KMT_HANDLE adapter, device;
} wddm;

static int
wddm_escape(KMT_HANDLE adapter, KMT_HANDLE device, uint32_t nr, void *data, uint32_t size)
{
   struct wddm_escape e;
   KMT_ESCAPE q;

   if (size > WDDM_ESC_MAX_DATA)
      return -EINVAL;
   memset(&e, 0, sizeof(e));
   e.magic = WDDM_ESC_MAGIC;
   e.nr = nr;
   e.size = size;
   if (size)
      memcpy(e.data, data, size);
   memset(&q, 0, sizeof(q));
   q.hAdapter = adapter;
   q.hDevice = device;
   q.Type = 0; /* D3DKMT_ESCAPE_DRIVERPRIVATE */
   q.pPrivateDriverData = &e;
   q.PrivateDriverDataSize = sizeof(e);
   if (wddm.esc(&q) < 0)
      return -EIO;
   if (size)
      memcpy(data, e.data, size);
   return e.ret;
}

static inline int
wddm_ioctl(uint32_t nr, void *data, uint32_t size)
{
   return wddm_escape(wddm.adapter, wddm.device, nr, data, size);
}

static int
wddm_get_param(KMT_HANDLE adapter, KMT_HANDLE device, uint32_t param, uint64_t *value)
{
   struct drm_msm_param req;
   memset(&req, 0, sizeof(req));
   req.pipe = MSM_PIPE_3D0;
   req.param = param;
   int ret = wddm_escape(adapter, device, MSM(GET_PARAM), &req, sizeof(req));
   if (ret == 0)
      *value = req.value;
   return ret;
}

/* abs_timeout_ns: os_time_get_nano() base; fence < 0 = nothing submitted yet. */
static VkResult
wddm_wait_fence(uint32_t queue_id, int fence, uint64_t abs_timeout_ns)
{
   if (fence < 0)
      return VK_SUCCESS;
   for (;;) {
      uint64_t now = os_time_get_nano();
      uint64_t rel = abs_timeout_ns > now ? MIN2(abs_timeout_ns - now, WDDM_MAX_WAIT_NS) : 0;
      struct drm_msm_wait_fence req;
      memset(&req, 0, sizeof(req));
      req.fence = (uint32_t)fence;
      req.queueid = queue_id;
      req.timeout.tv_sec = (int64_t)(rel / 1000000000ull);
      req.timeout.tv_nsec = (int64_t)(rel % 1000000000ull);
      int ret = wddm_ioctl(MSM(WAIT_FENCE), &req, sizeof(req));
      if (ret == 0)
         return VK_SUCCESS;
      if (ret != -EBUSY && ret != -ETIMEDOUT) {
         mesa_loge("wddm: WAIT_FENCE %d failed: %d", fence, ret);
         return VK_ERROR_DEVICE_LOST;
      }
      if (os_time_get_nano() >= abs_timeout_ns)
         return VK_TIMEOUT;
   }
}

/* ---- vk_sync: binary, signalled by a GEM_SUBMIT fence (model: tu_knl_kgsl.cc kgsl_syncobj without sync files) ---- */

enum wddm_sync_state { WDDM_SYNC_UNSIGNALED, WDDM_SYNC_SIGNALED, WDDM_SYNC_FENCE };

struct wddm_sync {
   struct vk_sync vk;
   enum wddm_sync_state state;
   uint32_t queue_id;
   int fence;
};

static VkResult
wddm_sync_init(struct vk_device *device, struct vk_sync *sync, uint64_t initial_value)
{
   struct wddm_sync *s = container_of(sync, struct wddm_sync, vk);
   s->state = initial_value ? WDDM_SYNC_SIGNALED : WDDM_SYNC_UNSIGNALED;
   s->queue_id = 0;
   s->fence = -1;
   return VK_SUCCESS;
}

static void
wddm_sync_finish(struct vk_device *device, struct vk_sync *sync)
{
}

static VkResult
wddm_sync_reset(struct vk_device *device, struct vk_sync *sync)
{
   container_of(sync, struct wddm_sync, vk)->state = WDDM_SYNC_UNSIGNALED;
   return VK_SUCCESS;
}

static VkResult
wddm_sync_move(struct vk_device *device, struct vk_sync *dst, struct vk_sync *src)
{
   struct wddm_sync *d = container_of(dst, struct wddm_sync, vk);
   struct wddm_sync *s = container_of(src, struct wddm_sync, vk);
   d->state = s->state;
   d->queue_id = s->queue_id;
   d->fence = s->fence;
   s->state = WDDM_SYNC_UNSIGNALED;
   return VK_SUCCESS;
}

/* Wait until a signal operation for s was submitted. Caller holds dev->submit_mutex (tu_queue.cc broadcasts timeline_cond). */
static VkResult
wddm_sync_wait_pending_locked(struct tu_device *dev, struct wddm_sync *s, uint64_t abs_timeout_ns)
{
   struct timespec abstime;
   timespec_from_nsec(&abstime, abs_timeout_ns);
   while (s->state == WDDM_SYNC_UNSIGNALED) {
      if (abs_timeout_ns == 0)
         return VK_TIMEOUT;
      int ret = abs_timeout_ns == UINT64_MAX ?
         u_cnd_monotonic_wait(&dev->timeline_cond, &dev->submit_mutex) :
         u_cnd_monotonic_timedwait(&dev->timeline_cond, &dev->submit_mutex, &abstime);
      if (ret == thrd_timedout)
         return VK_TIMEOUT;
      if (ret != thrd_success)
         return vk_errorf(dev, VK_ERROR_UNKNOWN, "wddm: pending sync wait failed: %d", ret);
   }
   return VK_SUCCESS;
}

static VkResult
wddm_sync_wait_one(struct tu_device *dev, struct wddm_sync *s, uint64_t abs_timeout_ns, bool pending_only)
{
   if (s->state == WDDM_SYNC_UNSIGNALED) {
      mtx_lock(&dev->submit_mutex);
      VkResult r = wddm_sync_wait_pending_locked(dev, s, abs_timeout_ns);
      mtx_unlock(&dev->submit_mutex);
      if (r != VK_SUCCESS)
         return r;
   }
   if (pending_only || s->state == WDDM_SYNC_SIGNALED)
      return VK_SUCCESS;
   return wddm_wait_fence(s->queue_id, s->fence, abs_timeout_ns);
}

static VkResult
wddm_sync_wait_many(struct vk_device *vk_device, uint32_t wait_count, const struct vk_sync_wait *waits,
                    enum vk_sync_wait_flags wait_flags, uint64_t abs_timeout_ns)
{
   struct tu_device *dev = container_of(vk_device, struct tu_device, vk);
   bool pending = wait_flags & VK_SYNC_WAIT_PENDING;

   if (!(wait_flags & VK_SYNC_WAIT_ANY) || wait_count == 1) {
      for (uint32_t i = 0; i < wait_count; i++) {
         VkResult r = wddm_sync_wait_one(dev, container_of(waits[i].sync, struct wddm_sync, vk), abs_timeout_ns, pending);
         if (r != VK_SUCCESS || (wait_flags & VK_SYNC_WAIT_ANY))
            return r;
      }
      return VK_SUCCESS;
   }

   /* shortcut: WAIT_ANY polls every 1 ms (no interrupt-driven fences in ruanwddm yet), fine for a handful of syncs */
   for (;;) {
      for (uint32_t i = 0; i < wait_count; i++) {
         struct wddm_sync *s = container_of(waits[i].sync, struct wddm_sync, vk);
         if (s->state == WDDM_SYNC_SIGNALED || (pending && s->state != WDDM_SYNC_UNSIGNALED))
            return VK_SUCCESS;
         if (s->state == WDDM_SYNC_FENCE && wddm_wait_fence(s->queue_id, s->fence, 0) == VK_SUCCESS)
            return VK_SUCCESS;
      }
      if (os_time_get_nano() >= abs_timeout_ns)
         return VK_TIMEOUT;
      os_time_sleep(1000);
   }
}

static const struct vk_sync_type vk_wddm_sync_type = {
   .size = sizeof(struct wddm_sync),
   .features = (enum vk_sync_features)(
      VK_SYNC_FEATURE_BINARY |
      VK_SYNC_FEATURE_GPU_WAIT |
      VK_SYNC_FEATURE_GPU_MULTI_WAIT |
      VK_SYNC_FEATURE_CPU_WAIT |
      VK_SYNC_FEATURE_CPU_RESET |
      VK_SYNC_FEATURE_WAIT_ANY |
      VK_SYNC_FEATURE_WAIT_PENDING),
   .init = wddm_sync_init,
   .finish = wddm_sync_finish,
   .reset = wddm_sync_reset,
   .move = wddm_sync_move,
   .wait_many = wddm_sync_wait_many,
};

/* ---- device / queues ---- */

static VkResult
wddm_device_init(struct tu_device *dev)
{
   dev->fd = -1;   /* not a DRM device: no syncobjs, no perf-counter fd */
   return VK_SUCCESS;
}

static void
wddm_device_finish(struct tu_device *dev)
{
}

static int
wddm_device_get_gpu_timestamp(struct tu_device *dev, uint64_t *ts)
{
   return wddm_get_param(wddm.adapter, wddm.device, MSM_PARAM_TIMESTAMP, ts);
}

static int
wddm_device_get_suspend_count(struct tu_device *dev, uint64_t *suspend_count)
{
   *suspend_count = 0;
   return 0;
}

static VkResult
wddm_device_check_status(struct tu_device *dev)
{
   return VK_SUCCESS;   /* ruanwddm has no fault counter yet (MSM_PARAM_FAULTS is always 0) */
}

static int
wddm_submitqueue_new(struct tu_device *dev, struct tu_queue *queue)
{
   if (queue->type != TU_QUEUE_GFX)
      return -EINVAL;   /* no sparse queue: has_sparse is false */
   struct drm_msm_submitqueue req;
   memset(&req, 0, sizeof(req));
   req.prio = queue->priority;
   int ret = wddm_ioctl(MSM(SUBMITQUEUE_NEW), &req, sizeof(req));
   if (ret == 0)
      queue->msm_queue_id = req.id;
   return ret;
}

static void
wddm_submitqueue_close(struct tu_device *dev, struct tu_queue *queue)
{
   uint32_t id = queue->msm_queue_id;
   if (id)
      wddm_ioctl(MSM(SUBMITQUEUE_CLOSE), &id, sizeof(id));
}

static VkResult
wddm_queue_wait_fence(struct tu_queue *queue, uint32_t fence, uint64_t timeout_ns)
{
   return wddm_wait_fence(queue->msm_queue_id, (int)fence, os_time_get_absolute_timeout(timeout_ns));
}

/* ---- BOs (tu_knl_drm_msm.cc, kernel-assigned iova path) ---- */

static void
wddm_gem_close(uint32_t handle)
{
   struct wddm_gem_close req = { handle, 0 };
   wddm_ioctl(WDDM_NR_GEM_CLOSE, &req, sizeof(req));
}

static VkResult
wddm_bo_add_to_bo_list(struct tu_device *dev, uint32_t gem_handle, uint32_t flags, uint64_t iova, uint32_t *bo_list_idx)
{
   uint32_t idx = dev->submit_bo_count++;

   if (idx >= dev->submit_bo_list_size) {
      uint32_t new_len = idx + 64;
      struct drm_msm_gem_submit_bo *new_ptr = static_cast<struct drm_msm_gem_submit_bo *>(
         vk_realloc(&dev->vk.alloc, dev->submit_bo_list, new_len * sizeof(*dev->submit_bo_list),
                    8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE));
      if (!new_ptr) {
         dev->submit_bo_count--;
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }
      dev->submit_bo_list = new_ptr;
      dev->submit_bo_list_size = new_len;
   }

   dev->submit_bo_list[idx] = (struct drm_msm_gem_submit_bo) {
      .flags = MSM_SUBMIT_BO_READ | MSM_SUBMIT_BO_WRITE |
               COND(flags & TU_BO_ALLOC_ALLOW_DUMP, MSM_SUBMIT_BO_DUMP),
      .handle = gem_handle,
      .presumed = iova,
   };
   *bo_list_idx = idx;
   return VK_SUCCESS;
}

static void
wddm_bo_list_del(struct tu_device *dev, struct tu_bo *bo)   /* = tu_knl_drm.cc tu_bo_list_del */
{
   mtx_lock(&dev->bo_mutex);
   dev->submit_bo_count--;
   dev->submit_bo_list[bo->submit_bo_list_idx] = dev->submit_bo_list[dev->submit_bo_count];
   struct tu_bo *exchanging_bo = tu_device_lookup_bo(dev, dev->submit_bo_list[bo->submit_bo_list_idx].handle);
   exchanging_bo->submit_bo_list_idx = bo->submit_bo_list_idx;
   mtx_unlock(&dev->bo_mutex);
}

static VkResult
wddm_bo_init(struct tu_device *dev, struct vk_object_base *base, struct tu_bo **out_bo, uint64_t size, uint64_t align,
             uint64_t client_iova, VkMemoryPropertyFlags mem_property, enum tu_bo_alloc_flags flags,
             struct tu_sparse_vma *lazy_vma, const char *name)
{
   assert(!lazy_vma && !client_iova);   /* has_lazy_bos / has_set_iova are false */

   struct drm_msm_gem_new req;
   memset(&req, 0, sizeof(req));
   req.size = size;
   req.flags = MSM_BO_WC | COND(flags & TU_BO_ALLOC_GPU_READ_ONLY, MSM_BO_GPU_READONLY);   /* KMD maps all BOs WC */
   int ret = wddm_ioctl(MSM(GEM_NEW), &req, sizeof(req));
   if (ret)
      return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY, "wddm: GEM_NEW %" PRIu64 " bytes: %d", size, ret);

   struct drm_msm_gem_info info;
   memset(&info, 0, sizeof(info));
   info.handle = req.handle;
   info.info = MSM_INFO_GET_IOVA;
   ret = wddm_ioctl(MSM(GEM_INFO), &info, sizeof(info));
   if (ret) {
      wddm_gem_close(req.handle);
      return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY, "wddm: GEM_INFO(IOVA): %d", ret);
   }

   struct tu_bo *bo = tu_device_lookup_bo(dev, req.handle);
   assert(bo && bo->gem_handle == 0);

   name = tu_debug_bos_add(dev, size, name);

   mtx_lock(&dev->bo_mutex);
   uint32_t idx = 0;
   VkResult result = wddm_bo_add_to_bo_list(dev, req.handle, flags, info.value, &idx);
   if (result != VK_SUCCESS) {
      mtx_unlock(&dev->bo_mutex);
      wddm_gem_close(req.handle);
      return result;
   }
   *bo = (struct tu_bo) {
      .gem_handle = req.handle,
      .size = size,
      .iova = info.value,
      .name = name,
      .refcnt = 1,
      .submit_bo_list_idx = idx,
      .base = base,
   };
   mtx_unlock(&dev->bo_mutex);

   tu_dump_bo_init(dev, bo);
   TU_RMV(bo_allocate, dev, bo);
   if (flags & TU_BO_ALLOC_INTERNAL_RESOURCE) {
      TU_RMV(internal_resource_create, dev, bo);
      TU_RMV(resource_name, dev, bo, name);
   }

   *out_bo = bo;
   return VK_SUCCESS;
}

static VkResult
wddm_bo_init_dmabuf(struct tu_device *dev, struct tu_bo **out_bo, uint64_t size, uint64_t align,
                    enum tu_bo_alloc_flags flags, int prime_fd)
{
   return vk_error(dev, VK_ERROR_INVALID_EXTERNAL_HANDLE);
}

static int
wddm_bo_export_dmabuf(struct tu_device *dev, struct tu_bo *bo)
{
   return -1;
}

static VkResult
wddm_bo_map(struct tu_device *dev, struct tu_bo *bo, void *placed_addr)
{
   if (placed_addr)
      return vk_errorf(dev, VK_ERROR_MEMORY_MAP_FAILED, "wddm: placed mappings are not supported");

   struct drm_msm_gem_info info;
   memset(&info, 0, sizeof(info));
   info.handle = bo->gem_handle;
   info.info = MSM_INFO_GET_OFFSET;
   int ret = wddm_ioctl(MSM(GEM_INFO), &info, sizeof(info));
   if (ret)
      return vk_errorf(dev, VK_ERROR_MEMORY_MAP_FAILED, "wddm: GEM_INFO(OFFSET): %d", ret);

   struct wddm_mmap mm = { info.value, bo->size, 0 };
   ret = wddm_ioctl(WDDM_NR_MMAP, &mm, sizeof(mm));
   if (ret || !mm.addr)
      return vk_errorf(dev, VK_ERROR_MEMORY_MAP_FAILED, "wddm: MMAP: %d", ret);

   bo->map = (void *)(uintptr_t)mm.addr;
   bo->never_unmap = true;   /* one WC user mapping per BO, dropped in bo_finish (MUNMAP) or at process exit by the KMD */
   TU_RMV(bo_map, dev, bo);
   return VK_SUCCESS;
}

static void
wddm_bo_allow_dump(struct tu_device *dev, struct tu_bo *bo)
{
   mtx_lock(&dev->bo_mutex);
   dev->submit_bo_list[bo->submit_bo_list_idx].flags |= MSM_SUBMIT_BO_DUMP;
   mtx_unlock(&dev->bo_mutex);
}

static void
wddm_bo_finish(struct tu_device *dev, struct tu_bo *bo)
{
   assert(bo->gem_handle);

   u_rwlock_rdlock(&dev->dma_bo_lock);
   if (!p_atomic_dec_zero(&bo->refcnt)) {
      u_rwlock_rdunlock(&dev->dma_bo_lock);
      return;
   }

   tu_debug_bos_del(dev, bo);
   tu_dump_bo_del(dev, bo);

   if (bo->map) {
      TU_RMV(bo_unmap, dev, bo);
      struct wddm_mmap mm = { 0, bo->size, (uint64_t)(uintptr_t)bo->map };
      wddm_ioctl(WDDM_NR_MUNMAP, &mm, sizeof(mm));
   }

   TU_RMV(bo_destroy, dev, bo);
   wddm_bo_list_del(dev, bo);

   /* BO structs live in the device's sparse array: zero the slot, then close (the KMD waits for the BO's last fence, 2 s max) */
   uint32_t gem_handle = bo->gem_handle;
   memset(bo, 0, sizeof(*bo));
   wddm_gem_close(gem_handle);

   u_rwlock_rdunlock(&dev->dma_bo_lock);
}

/* ---- submission (tu_knl_drm.cc msm_submit_*, tu_knl_drm_msm.cc msm_queue_submit without syncobjs / VM_BIND) ---- */

struct wddm_queue_submit {
   struct util_dynarray commands;      /* struct drm_msm_gem_submit_cmd */
   struct util_dynarray command_bos;   /* struct tu_bo * */
};

static void *
wddm_submit_create(struct tu_device *device)
{
   return vk_zalloc(&device->vk.alloc, sizeof(struct wddm_queue_submit), 8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
}

static void
wddm_submit_finish(struct tu_device *device, void *_submit)
{
   struct wddm_queue_submit *submit = static_cast<struct wddm_queue_submit *>(_submit);
   util_dynarray_fini(&submit->commands);
   util_dynarray_fini(&submit->command_bos);
   vk_free(&device->vk.alloc, submit);
}

static void
wddm_submit_add_entries(struct tu_device *device, void *_submit, struct tu_cs_entry *entries, unsigned num_entries)
{
   struct wddm_queue_submit *submit = static_cast<struct wddm_queue_submit *>(_submit);
   struct drm_msm_gem_submit_cmd *cmds = static_cast<struct drm_msm_gem_submit_cmd *>(
      util_dynarray_grow(&submit->commands, struct drm_msm_gem_submit_cmd, num_entries));
   const struct tu_bo **bos = static_cast<const struct tu_bo **>(
      util_dynarray_grow(&submit->command_bos, struct tu_bo *, num_entries));

   for (unsigned i = 0; i < num_entries; i++) {
      memset(&cmds[i], 0, sizeof(cmds[i]));
      cmds[i].type = MSM_SUBMIT_CMD_BUF;
      cmds[i].submit_offset = entries[i].offset;
      cmds[i].size = entries[i].size;
      bos[i] = entries[i].bo;
   }
}

static VkResult
wddm_queue_submit(struct tu_queue *queue, void *_submit, struct vk_sync_wait *waits, uint32_t wait_count,
                  struct vk_sync_signal *signals, uint32_t signal_count,
                  struct tu_u_trace_submission_data *u_trace_submission_data)
{
   struct tu_device *dev = queue->device;
   struct wddm_queue_submit *submit = static_cast<struct wddm_queue_submit *>(_submit);
   uint32_t entry_count = util_dynarray_num_elements(&submit->commands, struct drm_msm_gem_submit_cmd);
   int fence;

   /* ruanwddm runs every queue on one ring with one fence timeline: work submitted before is ordered before this one, so a
    * wait only has to block when its signal operation was not submitted yet (wait-before-signal). submit_mutex is held. */
   for (uint32_t i = 0; i < wait_count; i++) {
      VkResult r = wddm_sync_wait_pending_locked(dev, container_of(waits[i].sync, struct wddm_sync, vk), UINT64_MAX);
      if (r != VK_SUCCESS)
         return r;
   }

   if (entry_count) {
      mtx_lock(&dev->bo_mutex);
      /* submit_idx can change while bo_mutex is not held (tu_knl_drm_msm.cc) */
      util_dynarray_foreach (&submit->commands, struct drm_msm_gem_submit_cmd, cmd) {
         unsigned i = cmd - util_dynarray_element(&submit->commands, struct drm_msm_gem_submit_cmd, 0);
         struct tu_bo **bo = util_dynarray_element(&submit->command_bos, struct tu_bo *, i);
         cmd->submit_idx = (*bo)->submit_bo_list_idx;
      }

      struct drm_msm_gem_submit req;
      memset(&req, 0, sizeof(req));
      req.flags = MSM_PIPE_3D0;
      req.nr_bos = dev->submit_bo_count;
      req.nr_cmds = entry_count;
      req.bos = (uint64_t)(uintptr_t)dev->submit_bo_list;
      req.cmds = (uint64_t)(uintptr_t)submit->commands.data;
      req.queueid = queue->msm_queue_id;

      /* command streams and BOs are write-combined user mappings: drain the CPU's write buffers before the KMD rings the CP */
      __asm__ volatile("dsb sy" ::: "memory");
      int ret = wddm_ioctl(MSM(GEM_SUBMIT), &req, sizeof(req));
      mtx_unlock(&dev->bo_mutex);

      if (debug_get_bool_option("TU_WDDM_TRACE", false))
         mesa_logi("wddm: GEM_SUBMIT queue %u bos %u cmds %u (cmd0 off 0x%x size %u) -> %d fence %u", queue->msm_queue_id,
                   req.nr_bos, entry_count, ((struct drm_msm_gem_submit_cmd *)submit->commands.data)->submit_offset,
                   ((struct drm_msm_gem_submit_cmd *)submit->commands.data)->size, ret, req.fence);
      if (ret)
         return vk_device_set_lost(&dev->vk, "wddm: GEM_SUBMIT failed: %d", ret);

      fence = (int)req.fence;
      p_atomic_set(&queue->fence, fence);
   } else {
      fence = p_atomic_read(&queue->fence);   /* nothing to run: signal when this queue's previous work is done */
   }

   for (uint32_t i = 0; i < signal_count; i++) {
      struct wddm_sync *s = container_of(signals[i].sync, struct wddm_sync, vk);
      s->state = fence < 0 ? WDDM_SYNC_SIGNALED : WDDM_SYNC_FENCE;
      s->queue_id = queue->msm_queue_id;
      s->fence = fence;
   }

   if (u_trace_submission_data)
      u_trace_submission_data->gpu_ts_offset = 0;

   return VK_SUCCESS;
}

static const struct tu_knl wddm_knl_funcs = {
   .name = "wddm",
   .device_init = wddm_device_init,
   .device_finish = wddm_device_finish,
   .device_get_gpu_timestamp = wddm_device_get_gpu_timestamp,
   .device_get_suspend_count = wddm_device_get_suspend_count,
   .device_check_status = wddm_device_check_status,
   .submitqueue_new = wddm_submitqueue_new,
   .submitqueue_close = wddm_submitqueue_close,
   .bo_init = wddm_bo_init,
   .bo_init_dmabuf = wddm_bo_init_dmabuf,
   .bo_export_dmabuf = wddm_bo_export_dmabuf,
   .bo_map = wddm_bo_map,
   .bo_allow_dump = wddm_bo_allow_dump,
   .bo_finish = wddm_bo_finish,
   .submit_create = wddm_submit_create,
   .submit_finish = wddm_submit_finish,
   .submit_add_entries = wddm_submit_add_entries,
   .queue_submit = wddm_queue_submit,
   .queue_wait_fence = wddm_queue_wait_fence,
};

/* ---- adapter probe ---- */

static bool
wddm_open_adapter(struct tu_instance *instance)
{
   if (wddm.adapter)
      return true;

   HMODULE gdi = LoadLibraryA("gdi32.dll");
   if (!gdi)
      return false;
   wddm.enum2 = (PFN_ENUM2)(void *)GetProcAddress(gdi, "D3DKMTEnumAdapters2");
   wddm.esc = (PFN_ESC)(void *)GetProcAddress(gdi, "D3DKMTEscape");
   wddm.close = (PFN_CLOSE)(void *)GetProcAddress(gdi, "D3DKMTCloseAdapter");
   wddm.cdev = (PFN_CDEV)(void *)GetProcAddress(gdi, "D3DKMTCreateDevice");
   wddm.ddev = (PFN_DDEV)(void *)GetProcAddress(gdi, "D3DKMTDestroyDevice");
   if (!wddm.enum2 || !wddm.esc || !wddm.close || !wddm.cdev || !wddm.ddev)
      return false;

   KMT_ENUMADAPTERS2 ea;
   memset(&ea, 0, sizeof(ea));
   if (wddm.enum2(&ea) < 0 || !ea.NumAdapters)
      return false;
   KMT_ADAPTERINFO *infos = (KMT_ADAPTERINFO *)calloc(ea.NumAdapters, sizeof(*infos));
   if (!infos)
      return false;
   ea.pAdapters = infos;
   if (wddm.enum2(&ea) < 0) {
      free(infos);
      return false;
   }

   for (ULONG i = 0; i < ea.NumAdapters; i++) {
      KMT_HANDLE h = infos[i].hAdapter;
      KMT_CREATEDEVICE cd;
      memset(&cd, 0, sizeof(cd));
      cd.hAdapter = h;
      bool ours = false;
      if (!wddm.adapter && wddm.cdev(&cd) >= 0) {
         struct wddm_version ver;
         memset(&ver, 0, sizeof(ver));
         uint64_t chip = 0;
         ours = wddm_escape(h, cd.hDevice, WDDM_NR_VERSION, &ver, sizeof(ver)) == 0 &&
                strncmp(ver.name, "msm", sizeof(ver.name)) == 0 &&
                wddm_get_param(h, cd.hDevice, MSM_PARAM_CHIP_ID, &chip) == 0;
         if (TU_DEBUG(STARTUP))
            mesa_logi("wddm: adapter %lu (luid %08lx:%08lx): %s, msm %d.%d chip %08" PRIx64, i,
                      (unsigned long)infos[i].AdapterLuid.HighPart, (unsigned long)infos[i].AdapterLuid.LowPart,
                      ours ? "ruanwddm" : "not msm", ver.major, ver.minor, chip);
         if (ours) {
            wddm.adapter = h;
            wddm.device = cd.hDevice;
         } else {
            KMT_DESTROYDEVICE dd = { cd.hDevice };
            wddm.ddev(&dd);
         }
      }
      if (!ours) {
         KMT_CLOSEADAPTER ca = { h };
         wddm.close(&ca);
      }
   }
   free(infos);
   return wddm.adapter != 0;
}

VkResult
tu_knl_wddm_load(struct tu_instance *instance)
{
   if (!wddm_open_adapter(instance))
      return vk_startup_errorf(instance, VK_ERROR_INCOMPATIBLE_DRIVER, "wddm: no ruanwddm (msm escape) adapter");

   struct wddm_version ver;
   memset(&ver, 0, sizeof(ver));
   uint64_t gpu_id = 0, chip_id = 0, gmem_size = 0, gmem_base = 0;
   if (wddm_ioctl(WDDM_NR_VERSION, &ver, sizeof(ver)) ||
       wddm_get_param(wddm.adapter, wddm.device, MSM_PARAM_GPU_ID, &gpu_id) ||
       wddm_get_param(wddm.adapter, wddm.device, MSM_PARAM_CHIP_ID, &chip_id) ||
       wddm_get_param(wddm.adapter, wddm.device, MSM_PARAM_GMEM_SIZE, &gmem_size) ||
       wddm_get_param(wddm.adapter, wddm.device, MSM_PARAM_GMEM_BASE, &gmem_base))
      return vk_startup_errorf(instance, VK_ERROR_INITIALIZATION_FAILED, "wddm: VERSION/GET_PARAM failed");

   struct tu_physical_device *device = static_cast<struct tu_physical_device *>(
      vk_zalloc(&instance->vk.alloc, sizeof(*device), 8, VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE));
   if (!device)
      return vk_error(instance, VK_ERROR_OUT_OF_HOST_MEMORY);

   device->instance = instance;
   device->msm_major_version = ver.major;
   device->msm_minor_version = ver.minor;
   device->local_fd = -1;
   device->master_fd = -1;
   device->kgsl_dma_fd = -1;

   device->dev_id.gpu_id = (uint32_t)gpu_id;   /* 0 from ruanwddm: FD710 is matched by chip id */
   device->dev_id.chip_id = chip_id;
   device->gmem_size = (uint32_t)gmem_size;
   fd_dev_check_gmem_size(&device->dev_id, device->gmem_size);
   device->gmem_size = debug_get_num_option("TU_GMEM", device->gmem_size);
   device->gmem_base = gmem_base;

   /* kernel-assigned iovas in ruanwddm's 64 MiB BO window: no set_iova, lazy BOs, sparse or VM_BIND */
   device->va_start = WDDM_BO_WINDOW_VA;
   device->va_size = WDDM_BO_WINDOW_SIZE;   /* also caps the reported heap at what the KMD can map */
   device->has_gpu_timestamp = true;
   device->has_preemption = false;
   device->is_perf_cntr_selectable = false;
   device->has_cached_coherent_memory = false;
   device->submitqueue_priority_count = 1;

   /* what ruangpu programs (RB/TPL1/SP/GRAS NC_MODE hbb 14, RBBM_NC_MODE_CNTL 0, UCHE_TRAP_BASE 0x1ffff_fffff000);
    * FD710's table says hbb 15, KGSL gen7_init uses 14 on LPDDR4X (research/gpu-prior-art.md 9) */
   device->ubwc_config.highest_bank_bit = 14;
   device->ubwc_config.bank_swizzle_levels = 0x6;   /* KGSL UBWC 4.0; UBWC is off for the first runs (TU_DEBUG=noubwc) */
   device->ubwc_config.macrotile_mode = FDL_MACROTILE_4_CHANNEL;
   device->uche_trap_base = UINT64_C(0x1fffffffff000);

   device->timeline_type = vk_sync_timeline_get_type(&vk_wddm_sync_type);
   device->sync_types[0] = &vk_wddm_sync_type;
   device->sync_types[1] = &device->timeline_type.sync;
   device->sync_types[2] = NULL;

   device->heap.size = tu_get_system_heap_size(device);
   device->heap.flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;

   instance->knl = &wddm_knl_funcs;

   VkResult result = tu_physical_device_init(device, instance);
   if (result != VK_SUCCESS) {
      vk_free(&instance->vk.alloc, device);
      return result;
   }

   list_addtail(&device->vk.link, &instance->vk.physical_devices.list);
   return VK_SUCCESS;
}

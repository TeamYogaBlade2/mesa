/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 *
 * prismrv_drmif.c — thin wrappers over the prismrv kernel uAPI.
 *
 * All ioctl numbers come directly from drm-uapi/prismrv_drm.h so that
 * this file stays in sync with the kernel header automatically.  The
 * previous version duplicated the numbers in local PRISMRV_IOCTL_*
 * macros using a hand-rolled ioc_rdwr() helper, mixing uAPI and local
 * macros within the same file.
 */
#include "prismrv_drmif.h"

#include <errno.h>
#include <fcntl.h>
#include <xf86drm.h>
#include <drm-uapi/drm.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include "drm-uapi/prismrv_drm.h"  /* local copy from linux tree */

int
prismrv_drm_get_param(int fd, uint32_t param, uint64_t *value)
{
   struct drm_prismrv_get_param p = { .param = param };
   if (drmIoctl(fd, DRM_IOCTL_PRISMRV_GET_PARAM, &p))
      return -errno;
   *value = p.value;
   return 0;
}

/* UAPI v6: place the BO in a vendor heap (PRISMRV_HEAP_*); heap 0 is the plain default window */
uint32_t
prismrv_drm_gem_create_heap(int fd, uint64_t size, uint32_t heap, uint32_t *gpu_va)
{
   struct drm_prismrv_gem_create c = { .size = size, .heap = heap };
   if (drmIoctl(fd, DRM_IOCTL_PRISMRV_GEM_CREATE, &c))
      return 0;
   *gpu_va = c.gpu_va;
   return c.handle;
}

/* UAPI v8: bring-up register access */
int
prismrv_drm_reg_read(int fd, uint32_t offset, uint32_t count, uint32_t *out, int hang_snapshot)
{
   struct drm_prismrv_reg_read r = { .offset = offset, .count = count, .flags = hang_snapshot ? PRISMRV_REG_HANG_SNAPSHOT : 0,
                                     .data = (uintptr_t)out };

   return drmIoctl(fd, DRM_IOCTL_PRISMRV_REG_READ, &r) ? -errno : 0;
}

/* UAPI v7: SGXRegisterHWRenderContextKM port - zero image, the kernel patches the PD address in at pd_offset; returns the BO handle */
uint32_t
prismrv_drm_hwrc_create(int fd, uint32_t size, uint32_t pd_offset, uint32_t *gpu_va)
{
   struct drm_prismrv_hwrc_create c = { .data = 0, .size = size, .pd_offset = pd_offset };
   if (drmIoctl(fd, DRM_IOCTL_PRISMRV_HWRC_CREATE, &c))
      return 0;
   *gpu_va = c.gpu_va;
   return c.handle;
}

uint32_t
prismrv_drm_gem_create(int fd, uint64_t size, uint32_t *gpu_va)
{
   struct drm_prismrv_gem_create c = { .size = size };
   if (drmIoctl(fd, DRM_IOCTL_PRISMRV_GEM_CREATE, &c))
      return 0;
   *gpu_va = c.gpu_va;
   return c.handle;
}

int
prismrv_drm_gem_wait(int fd, uint32_t handle, uint64_t timeout_ns)
{
   struct drm_prismrv_gem_wait w = { .handle = handle,
                                     .timeout_ns = timeout_ns };

   if (drmIoctl(fd, DRM_IOCTL_PRISMRV_GEM_WAIT, &w))
      return -errno;
   return 0;
}

void
prismrv_drm_gem_close(int fd, uint32_t handle)
{
   struct drm_gem_close arg = { .handle = handle };
   drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &arg);
}

void *
prismrv_drm_gem_map(int fd, uint32_t handle, uint64_t size)
{
   struct drm_prismrv_gem_mmap_offset mo = { .handle = handle };
   if (drmIoctl(fd, DRM_IOCTL_PRISMRV_GEM_MMAP_OFFSET, &mo))
      return MAP_FAILED;

   return mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED,
               fd, mo.offset);
}

int
prismrv_drm_submit(int fd, uint32_t cmd_type,
                   uint32_t cmd_handle, uint32_t cmd_size,
                   const uint32_t *bos, uint32_t num_bos,
                   int32_t *out_fence_fd)
{
   struct drm_prismrv_submit s = {
      .cmd_handle = cmd_handle,
      .cmd_size = cmd_size,
      .num_bos = num_bos,
      .cmd_type = cmd_type,
   };
   int ret;

   if (num_bos)
      s.bos = (uintptr_t)bos;

   ret = drmIoctl(fd, DRM_IOCTL_PRISMRV_SUBMIT, &s);
   if (ret == 0 && out_fence_fd)
      *out_fence_fd = s.out_fence_fd;
   return ret;
}

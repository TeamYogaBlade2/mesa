/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 */
#ifndef PRISMRV_DRMIF_H_
#define PRISMRV_DRMIF_H_

#include <stdint.h>

/* returns 0 and fills *value, or a negative errno */
int prismrv_drm_get_param(int fd, uint32_t param, uint64_t *value);
/* returns the GEM handle (0 on failure) and the BO's fixed GPU VA */
uint32_t prismrv_drm_gem_create(int fd, uint64_t size, uint32_t *gpu_va);
/* UAPI v6: place the BO in a vendor heap (PRISMRV_HEAP_*); 0 on failure (older kernels reject heap != 0) */
/* UAPI v8: DRM_PRISMRV_REG_READ (CAP_SYS_RAWIO); hang_snapshot reads the registers captured before the last GPU reset */
int prismrv_drm_reg_read(int fd, uint32_t offset, uint32_t count, uint32_t *out, int hang_snapshot);
uint32_t prismrv_drm_hwrc_create(int fd, uint32_t size, uint32_t pd_offset, uint32_t *gpu_va);
uint32_t prismrv_drm_gem_create_heap(int fd, uint64_t size, uint32_t heap, uint32_t *gpu_va);
/* wait until the GPU is done with the BO (any context/process); 0 or -errno */
int prismrv_drm_gem_wait(int fd, uint32_t handle, uint64_t timeout_ns);
void prismrv_drm_gem_close(int fd, uint32_t handle);
void *prismrv_drm_gem_map(int fd, uint32_t handle, uint64_t size);
int prismrv_drm_submit(int fd, uint32_t cmd_type,
                       uint32_t cmd_handle, uint32_t cmd_size,
                       const uint32_t *bos, uint32_t num_bos,
                       int32_t *out_fence_fd);

#endif /* PRISMRV_DRMIF_H_ */

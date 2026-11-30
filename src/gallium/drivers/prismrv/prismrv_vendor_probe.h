/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 *
 * Hardware probe: run the experiments that settle what the captures could not, judge each by the pixels it produced, and write one machine-readable report
 * (analysis/HW_PROBE_RUNBOOK.md).  The engine talks to the device through struct prismrv_probe_dev, so the same code runs on the real DRM device
 * (tools/prismrv_probe.c) and against the model in tests/prismrv_vendor_probe_test.c.
 */
#ifndef PRISMRV_VENDOR_PROBE_H
#define PRISMRV_VENDOR_PROBE_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "prismrv_vendor_gl.h"

struct prismrv_probe_dev {
   struct prismrv_vk_ops vk;          /* BO create / map / submit / hwrc_create, as the vendor context uses them */
   /* wait until the job that writes `handle` finished: 0, -ETIMEDOUT / -ETIME on a hang, other -errno on failure */
   int (*wait)(void *user, uint32_t handle, uint64_t timeout_ns);
   /* optional: PRISMRV_PARAM_HANG_COUNT / RECOVERY_COUNT */
   int (*get_param)(void *user, uint32_t param, uint64_t *value);
   /* optional: DRM_PRISMRV_REG_READ; hang_snapshot selects the registers captured before the last reset */
   int (*reg_read)(void *user, uint32_t offset, uint32_t count, uint32_t *out, bool hang_snapshot);
   /* optional: make the CPU see what the GPU wrote (the kernel does it on job completion; the model does not need it) */
   /* optional: called right after an experiment hung, before the next one runs (the kernel's hang snapshot is still the latest) */
   void (*on_hang)(void *user, const char *experiment_id);
   uint32_t rt_dim;                   /* render target edge in pixels (64) */
};

enum prismrv_probe_status {
   PROBE_DRAW_OK,       /* the whole target shows the draw colour */
   PROBE_CLEAR_ONLY,    /* the whole target shows the clear colour: the frame ran, the draw did not land */
   PROBE_NOTHING,       /* the target still holds the pre-fill: the frame did not run */
   PROBE_PARTIAL,       /* a mix of draw / clear / pre-fill colours */
   PROBE_WRONG,         /* other colours present */
   PROBE_HANG,          /* the wait timed out (the kernel recovers the GPU) */
   PROBE_ERROR,         /* the frame could not be built or submitted */
};

const char *prismrv_probe_status_name(enum prismrv_probe_status s);

#define PROBE_CLEAR_RGBA 0xff0000ffu    /* AABBGGRR: red */
#define PROBE_DRAW_RGBA  0xff00ff00u    /* green */
#define PROBE_DRAW2_RGBA 0xffff0000u    /* blue: the second triangle of the depth experiments */
#define PROBE_PREFILL    0x5a5a5a5au

struct prismrv_probe_result {
   char id[32];
   char desc[112];
   char cfg[160];                      /* the KEY=value pairs this experiment set, space separated */
   enum prismrv_probe_status status;
   unsigned px_draw, px_clear, px_prefill, px_other, px_total;
   unsigned px_draw2;                  /* blue pixels (depth experiments only); not part of px_other */
   unsigned hangs_before, hangs_after; /* PRISMRV_PARAM_HANG_COUNT around the experiment (0 when unavailable) */
   char err[96];
};

struct prismrv_probe_report {
   uint32_t uapi, core_id, core_rev;
   uint32_t use_code_base[16];         /* EUR_CR_USE_CODE_BASE_n read back */
   bool have_regs;
   unsigned n;
   struct prismrv_probe_result res[160];
};

/* run every experiment (the order is the runbook's: safest first); stops early after `max_hangs` hangs.  Returns the number of experiments run. */
unsigned prismrv_probe_run(struct prismrv_probe_dev *dev, struct prismrv_probe_report *rep, unsigned max_hangs, FILE *progress);

/* JSON report: results, the register read-back, and the environment the run used */
void prismrv_probe_write_json(const struct prismrv_probe_report *rep, FILE *out);

#endif

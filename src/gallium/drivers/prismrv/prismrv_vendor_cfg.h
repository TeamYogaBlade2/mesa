/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 *
 * Tunables of the vendor path.  Every value the captures could not settle is a key here (analysis/HW_PROBE_RUNBOOK.md lists them with the question each one
 * answers).  Lookup order: the process environment, then the config file (PRISMRV_CONF, else /etc/prismrv.conf), then the built-in default the caller passes.
 * The file is `KEY=value` lines, `#` starts a comment; values are hexadecimal (an optional 0x is accepted).  tools/prismrv_probe writes such a file from the
 * results of a hardware run (mainline-tools/probe_analyze.py).
 */
#ifndef PRISMRV_VENDOR_CFG_H
#define PRISMRV_VENDOR_CFG_H

#include <stdbool.h>
#include <stdint.h>

/* true and *out set when the key is present (environment or file) */
bool prismrv_vk_cfg_get(const char *key, uint32_t *out);

static inline uint32_t
prismrv_vk_cfg_u32(const char *key, uint32_t def)
{
   uint32_t v;

   return prismrv_vk_cfg_get(key, &v) ? v : def;
}

/* test hooks: forget the parsed file / point at a buffer instead of a file */
void prismrv_vk_cfg_reset(void);
void prismrv_vk_cfg_load_text(const char *text);

#endif

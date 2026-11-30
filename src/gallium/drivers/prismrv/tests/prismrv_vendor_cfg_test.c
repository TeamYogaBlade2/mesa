/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 *
 * The vendor-path configuration: environment first, then the config file, then the caller's default; the file format (hex, comments, blanks, 0x prefix).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../prismrv_vendor_cfg.h"

#define CHECK(cond, ...) do { if (!(cond)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fprintf(stderr, "\n"); fails++; } } while (0)

int
main(void)
{
   int fails = 0;
   uint32_t v = 0;

   unsetenv("PRISMRV_VENDOR_FS_DW3");
   unsetenv("PRISMRV_VENDOR_PB_END");
   prismrv_vk_cfg_reset();
   prismrv_vk_cfg_load_text("# written by probe_analyze.py\n"
                            "PRISMRV_VENDOR_FS_DW3 = 0x2f80000f   # a captured value\n"
                            "PRISMRV_VENDOR_PCODE_BIAS=408\n"
                            "\n"
                            "NOT A KEY\n"
                            "PRISMRV_VENDOR_BAD=zz\n"
                            "PRISMRV_VENDOR_ZERO=0\n");
   CHECK(prismrv_vk_cfg_get("PRISMRV_VENDOR_FS_DW3", &v) && v == 0x2f80000f, "file value with 0x and a trailing comment (got %#x)", v);
   CHECK(prismrv_vk_cfg_get("PRISMRV_VENDOR_PCODE_BIAS", &v) && v == 0x408, "bare hex value (got %#x)", v);
   CHECK(prismrv_vk_cfg_get("PRISMRV_VENDOR_ZERO", &v) && v == 0, "an explicit zero is a value, not 'unset'");
   CHECK(!prismrv_vk_cfg_get("PRISMRV_VENDOR_BAD", &v), "a malformed value must be ignored");
   CHECK(prismrv_vk_cfg_u32("PRISMRV_VENDOR_PB_END", 0x80217800) == 0x80217800, "default when the key is absent");

   setenv("PRISMRV_VENDOR_FS_DW3", "0", 1);
   CHECK(prismrv_vk_cfg_get("PRISMRV_VENDOR_FS_DW3", &v) && v == 0, "the environment overrides the file (got %#x)", v);
   setenv("PRISMRV_VENDOR_FS_DW3", "zz", 1);
   CHECK(prismrv_vk_cfg_get("PRISMRV_VENDOR_FS_DW3", &v) && v == 0x2f80000f, "an unparsable environment value falls back to the file (got %#x)", v);
   unsetenv("PRISMRV_VENDOR_FS_DW3");

   printf("vendor cfg: %d failures\n", fails);
   return fails ? 1 : 0;
}

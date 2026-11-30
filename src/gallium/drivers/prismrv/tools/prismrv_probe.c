/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 *
 * prismrv_probe - run the hardware experiments on a real PrismRV device and write one report.
 *
 *   prismrv_probe [-d /dev/dri/renderDxx] [-o report.json] [-m max_hangs] [-q]
 *
 * Needs root (CAP_SYS_RAWIO) and the kernel module loaded with vendor_abi=1 (the default).  The report goes to -o (default prismrv_probe.json); every hang
 * also leaves the register window captured before the reset next to it (<report>.hang.<experiment>.regs, raw little-endian dwords).  Then run
 * mainline-tools/probe_analyze.py on the report (analysis/HW_PROBE_RUNBOOK.md).
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>

#include "../prismrv_drmif.h"
#include "../prismrv_vendor_probe.h"

static int g_fd = -1;
static const char *g_out = "prismrv_probe.json";

static uint32_t op_create(void *u, uint64_t size, uint32_t heap, uint32_t *va) { (void)u; return prismrv_drm_gem_create_heap(g_fd, size, heap, va); }
static void *op_map(void *u, uint32_t h, uint64_t size) { (void)u; return prismrv_drm_gem_map(g_fd, h, size); }
static void op_destroy(void *u, uint32_t h) { (void)u; prismrv_drm_gem_close(g_fd, h); }
static uint32_t op_hwrc(void *u, uint32_t size, uint32_t pd, uint32_t *va) { (void)u; return prismrv_drm_hwrc_create(g_fd, size, pd, va); }
static int op_wait(void *u, uint32_t h, uint64_t ns) { (void)u; return prismrv_drm_gem_wait(g_fd, h, ns); }
static int op_param(void *u, uint32_t p, uint64_t *v) { (void)u; return prismrv_drm_get_param(g_fd, p, v); }
static int op_regs(void *u, uint32_t off, uint32_t n, uint32_t *out, bool snap) { (void)u; return prismrv_drm_reg_read(g_fd, off, n, out, snap); }

static int
op_submit(void *u, const struct drm_prismrv_submit_vendor *a)
{
   (void)u;
   return drmIoctl(g_fd, DRM_IOCTL_PRISMRV_SUBMIT_VENDOR, (void *)a) ? -errno : 0;
}

/* the whole register window as it was when the watchdog fired, in 1 KiB reads */
static void
op_on_hang(void *u, const char *id)
{
   char path[512];
   FILE *f;
   uint32_t buf[PRISMRV_REG_MAX_DWORDS];
   uint32_t window = 0, off;
   struct drm_prismrv_reg_read q = { .offset = 0, .count = 1, .flags = PRISMRV_REG_HANG_SNAPSHOT, .data = (uintptr_t)buf };

   (void)u;
   drmIoctl(g_fd, DRM_IOCTL_PRISMRV_REG_READ, &q);   /* learns the window size (also set on -ENODATA) */
   window = q.window;
   if (!window)
      return;
   snprintf(path, sizeof(path), "%s.hang.%s.regs", g_out, id);
   f = fopen(path, "wb");
   if (!f)
      return;
   for (off = 0; off < window; off += PRISMRV_REG_MAX_DWORDS * 4) {
      uint32_t n = (window - off) / 4 < PRISMRV_REG_MAX_DWORDS ? (window - off) / 4 : PRISMRV_REG_MAX_DWORDS;

      if (prismrv_drm_reg_read(g_fd, off, n, buf, 1))
         break;
      fwrite(buf, 4, n, f);
   }
   fclose(f);
   fprintf(stderr, "  hang registers saved: %s\n", path);
}

static int
open_device(const char *path)
{
   char node[64];
   DIR *d;
   struct dirent *e;

   if (path)
      return open(path, O_RDWR | O_CLOEXEC);
   d = opendir("/dev/dri");
   while (d && (e = readdir(d))) {
      int fd;
      drmVersionPtr v;

      if (strncmp(e->d_name, "renderD", 7))
         continue;
      snprintf(node, sizeof(node), "/dev/dri/%s", e->d_name);
      fd = open(node, O_RDWR | O_CLOEXEC);
      if (fd < 0)
         continue;
      v = drmGetVersion(fd);
      if (v && v->name && !strcmp(v->name, "prismrv")) {
         drmFreeVersion(v);
         closedir(d);
         return fd;
      }
      if (v)
         drmFreeVersion(v);
      close(fd);
   }
   if (d)
      closedir(d);
   return -1;
}

int
main(int argc, char **argv)
{
   static struct prismrv_probe_report rep;
   struct prismrv_probe_dev dev;
   const char *node = NULL;
   unsigned max_hangs = 6;
   bool quiet = false;
   uint64_t v = 0;
   FILE *f;
   int opt;

   while ((opt = getopt(argc, argv, "d:o:m:q")) != -1) {
      switch (opt) {
      case 'd': node = optarg; break;
      case 'o': g_out = optarg; break;
      case 'm': max_hangs = atoi(optarg); break;
      case 'q': quiet = true; break;
      default:
         fprintf(stderr, "usage: %s [-d renderD node] [-o report.json] [-m max_hangs] [-q]\n", argv[0]);
         return 2;
      }
   }
   g_fd = open_device(node);
   if (g_fd < 0) {
      fprintf(stderr, "prismrv_probe: no prismrv render node (%s)\n", strerror(errno));
      return 1;
   }
   if (prismrv_drm_get_param(g_fd, 0 /* UAPI_VERSION */, &v) || v != PRISMRV_UAPI_VERSION) {
      fprintf(stderr, "prismrv_probe: kernel UAPI version %llu, this tool needs %d\n", (unsigned long long)v, PRISMRV_UAPI_VERSION);
      return 1;
   }
   memset(&dev, 0, sizeof(dev));
   dev.vk.user = NULL; dev.vk.bo_create = op_create; dev.vk.bo_map = op_map; dev.vk.bo_destroy = op_destroy;
   dev.vk.submit = op_submit; dev.vk.hwrc_create = op_hwrc;
   dev.wait = op_wait; dev.get_param = op_param; dev.reg_read = op_regs; dev.on_hang = op_on_hang; dev.rt_dim = 64;

   prismrv_probe_run(&dev, &rep, max_hangs, quiet ? NULL : stderr);
   f = fopen(g_out, "w");
   if (!f) {
      fprintf(stderr, "prismrv_probe: cannot write %s: %s\n", g_out, strerror(errno));
      return 1;
   }
   prismrv_probe_write_json(&rep, f);
   fclose(f);
   fprintf(stderr, "%u experiments, report: %s\n", rep.n, g_out);
   return 0;
}

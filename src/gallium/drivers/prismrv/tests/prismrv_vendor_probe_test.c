/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 *
 * The hardware probe against a MODEL device.  The model holds the "true" hardware rules (code bases, which dw3 / HWPBDESC range / depth word is accepted)
 * and judges the frame by what the driver actually wrote into the BOs - the FS binding record, the handles, the 3D block, the HWPBDESC - so a probe experiment
 * that does not reach the frame fails here.  Nothing in this file says anything about the real hardware.
 *
 * Usage: prismrv_vendor_probe_test [scenario [report.json]]   scenario 0 = the driver's defaults are right, 1 = the hardware wants other values
 *        prismrv_vendor_probe_test --verify scenario            with PRISMRV_CONF pointing at a file probe_analyze.py wrote: one frame with NO other
 *                                                               override must draw (the loop 'hardware run -> config file -> driver' closes)
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../prismrv_vendor_probe.h"

#define CHECK(cond, ...) do { if (!(cond)) { fprintf(stderr, "FAIL: " __VA_ARGS__); fprintf(stderr, "\n"); fails++; } } while (0)

struct mbo { uint32_t handle, va, size, heap; uint8_t *mem; bool live; };
struct model {
   struct mbo *bo; unsigned n, cap;
   uint32_t next[11];
   unsigned submits, hangs, recoveries;
   bool hang_pending;
   uint32_t rt_handle;
   /* truth */
   uint32_t pix_c;          /* the pixel base is 0xf4000000 + pix_c - 0x10 * low8(dw25) */
   uint32_t vtx_bias;       /* the vertex base is 0xfc000000 + vtx_bias */
   uint32_t pb_end, pb_base;
   uint32_t aux19;          /* the depth frame's dw19 */
   bool dw3_must_be_set;    /* a colour-varying FS binding with dw3 == 0 loses the draw */
};
static const uint32_t heap_base[11] = { 0x10000000, 0xd0000000, 0, 0xf0000000, 0xf4000000, 0xfc000000, 0xe4000000, 0xec000000, 0xe0000000, 0, 0xc8000000 };

static uint32_t
m_create(void *u, uint64_t size, uint32_t heap, uint32_t *va)
{
   struct model *m = u;
   struct mbo *b;

   if (m->n == m->cap) { m->cap = m->cap ? m->cap * 2 : 256; m->bo = realloc(m->bo, m->cap * sizeof(*m->bo)); }
   if (!m->next[heap]) m->next[heap] = heap_base[heap] + (heap == 3 ? 0x51000 : 0);
   /* a first-fit heap: freed ranges are reused, so a probe that leaks BOs runs the heap out like a device would */
   {
      uint32_t sz = (size + 0xfff) & ~0xfffu, at = heap_base[heap] + (heap == 3 ? 0x51000 : 0);
      bool moved = true;

      while (moved) {
         moved = false;
         for (unsigned k = 0; k < m->n; k++)
            if (m->bo[k].live && m->bo[k].heap == heap && at < m->bo[k].va + ((m->bo[k].size + 0xfff) & ~0xfffu) && m->bo[k].va < at + sz) {
               at = m->bo[k].va + ((m->bo[k].size + 0xfff) & ~0xfffu); moved = true;
            }
      }
      if (at + sz > heap_base[heap] + (heap == 4 ? 0x4fff000u : heap == 5 ? 0x1fff000u : 0x08000000u)) return 0;   /* heap exhausted */
      b = &m->bo[m->n++];
      b->handle = m->n; b->va = at; b->size = size; b->heap = heap; b->live = true; b->mem = calloc(1, size);
   }
   (void)m->next;
   *va = b->va;
   return b->handle;
}
static void m_destroy(void *u, uint32_t h) { struct model *m = u; if (h && h <= m->n && m->bo[h - 1].live) { m->bo[h - 1].live = false; memset(m->bo[h - 1].mem, 0, m->bo[h - 1].size); } }
static void *m_map(void *u, uint32_t h, uint64_t s) { (void)s; return ((struct model *)u)->bo[h - 1].mem; }
static uint32_t
m_hwrc(void *u, uint32_t size, uint32_t pd, uint32_t *va)
{
   uint32_t h = m_create(u, size, 3, va);

   (void)pd;
   return h;
}

/* find the first 32-bit word sequence in any BO; returns the BO and byte offset */
static bool
find_words(struct model *m, const uint32_t *want, unsigned nw, struct mbo **bo, unsigned *off)
{
   for (unsigned b = 0; b < m->n; b++)
      for (unsigned i = 0; i + nw * 4 <= m->bo[b].size; i += 4)
         if (!memcmp(m->bo[b].mem + i, want, nw * 4)) { *bo = &m->bo[b]; *off = i; return true; }
   return false;
}

static const uint64_t FS1 = UINT64_C(0x40850a3da01d8000), VS_END = UINT64_C(0xfb275000a0200000);

static int
m_submit(void *u, const struct drm_prismrv_submit_vendor *a)
{
   struct model *m = u;
   const uint32_t *bos = (const uint32_t *)(uintptr_t)a->bos;
   bool ok_pix = false, ok_vtx = false, dw3_ok = true, pb_ok = false, depth_ok = true, have_depth = false;
   uint32_t lo = 0x0e, fs_va = 0, vs_va = 0;
   struct mbo *used[160];
   unsigned nu = 0;

   m->submits++;
   /* only the BOs this submit names count (earlier experiments' BOs stay allocated but are not part of the frame); the scene BOs come first, then the
    * arenas through the same list */
   for (unsigned k = 0; k < a->num_bos && nu < 160; k++)
      used[nu++] = &m->bo[bos[k] - 1];
   /* the pixel / vertex code addresses where the driver put the programs (searched by their words) */
   for (unsigned b = 0; b < nu; b++)
      for (unsigned i = 0; i + 8 <= used[b]->size; i += 8) {
         uint64_t w; memcpy(&w, used[b]->mem + i, 8);
         if (w == FS1 && used[b]->va >= 0xf4000000 && used[b]->va < 0xf9000000) fs_va = used[b]->va + i - 8;
         if (w == VS_END && used[b]->va >= 0xfc000000 && used[b]->va < 0xff000000) vs_va = used[b]->va + i - 6 * 8;   /* the clear VS ends alike; the user VS is the last one */
      }
   /* the 3D block: dw1 = 0x40700000, dw3 = 0x80 */
   for (unsigned b = 0; b < nu; b++)
      for (unsigned i = 0; i + 59 * 4 <= used[b]->size; i += 4) {
         const uint32_t *w = (const uint32_t *)(used[b]->mem + i);
         if (w[1] == 0x40700000 && w[3] == 0x80 && w[0] >= 0x10000000 && w[0] < 0xd0000000) {
            lo = w[25] & 0xff;
            have_depth = w[18] != 0;
            if (have_depth && w[19] != m->aux19) depth_ok = false;
         }
      }
   /* the FS binding record of the colour-varying form: [desc][6][0][dw3][070001b5]... */
   for (unsigned b = 0; b < nu; b++)
      for (unsigned i = 0; i + 8 * 4 <= used[b]->size; i += 4) {
         const uint32_t *w = (const uint32_t *)(used[b]->mem + i);
         if (w[1] == 6 && w[2] == 0 && w[4] == 0x070001b5u && (w[0] & 0xf) == 7) {
            const uint32_t base = 0xf4000000u + m->pix_c - 0x10u * lo;

            if (fs_va && base + (w[0] >> 4) * 8 == fs_va) ok_pix = true;
            if (m->dw3_must_be_set && w[3] == 0) dw3_ok = false;
         }
         /* a vertex program ctl word: nibble 2, resolved against the true vertex base */
         if ((w[0] & 0xf) == 2 && vs_va && 0xfc000000u + m->vtx_bias + (w[0] >> 4) * 8 == vs_va) ok_vtx = true;
         /* HWPBDESC: dw1 = 0x822 .. dw11 = 0x832 */
         if (w[1] == 0x822 && w[11] == 0x832 && w[2] == m->pb_end && w[3] == m->pb_base) pb_ok = true;
      }
   /* paint the target: find it among the submit's BOs (the one of dim*dim*4 bytes) */
   for (unsigned k = 0; k < a->num_bos; k++) {
      struct mbo *b = &m->bo[bos[k] - 1];

      if (b->size != 64 * 64 * 4)
         continue;
      m->rt_handle = b->handle;
      if (!ok_pix || !pb_ok) {                       /* garbage code / a parameter buffer the hardware refuses: the uKernel wedges */
         m->hang_pending = true;
      } else if (!ok_vtx || !dw3_ok) {               /* the clear lands, the draw does not */
         for (unsigned i = 0; i < b->size / 4; i++) ((uint32_t *)b->mem)[i] = PROBE_CLEAR_RGBA;
      } else if (!depth_ok) {
         for (unsigned i = 0; i < b->size / 4; i++) ((uint32_t *)b->mem)[i] = 0xff123456u;
      } else {
         for (unsigned i = 0; i < b->size / 4; i++) ((uint32_t *)b->mem)[i] = PROBE_DRAW_RGBA;
      }
   }
   return 0;
}
static int
m_wait(void *u, uint32_t handle, uint64_t timeout)
{
   struct model *m = u;

   (void)handle; (void)timeout;
   if (m->hang_pending) { m->hang_pending = false; m->hangs++; m->recoveries++; return -ETIMEDOUT; }
   return 0;
}
static int
m_param(void *u, uint32_t p, uint64_t *v)
{
   struct model *m = u;

   *v = p == 10 ? m->hangs : p == 11 ? m->recoveries : p == 0 ? 8 : 0;
   return 0;
}
static int
m_regs(void *u, uint32_t off, uint32_t n, uint32_t *out, bool snap)
{
   (void)u; (void)snap;
   for (uint32_t i = 0; i < n; i++) {
      const uint32_t bank = (off - 0x0A0C) / 4 + i;
      const uint64_t va = bank < 10 ? 0xf4000000ull + ((uint64_t)bank << 23) : bank < 14 ? 0xfc000000ull + ((uint64_t)(bank - 10) << 23) : 0xe8000000ull;

      out[i] = (uint32_t)(va >> 6) | ((bank < 10 ? 1u : bank < 14 ? 0u : 3u) << 26);
      if (off == 0x0A48) out[i] = 0x0fa00000;
   }
   return 0;
}

static const struct prismrv_probe_result *
find(const struct prismrv_probe_report *r, const char *id)
{
   for (unsigned i = 0; i < r->n; i++)
      if (!strcmp(r->res[i].id, id)) return &r->res[i];
   return NULL;
}

int
main(int argc, char **argv)
{
   int fails = 0, verify = argc > 2 && !strcmp(argv[1], "--verify"), scenario = verify ? atoi(argv[2]) : argc > 1 ? atoi(argv[1]) : 0;
   static struct prismrv_probe_report rep;
   struct model m;
   struct prismrv_probe_dev dev;

   memset(&m, 0, sizeof(m));
   /* scenario 0: the driver's defaults are what the hardware wants; 1: the hardware wants the other family, a plain vertex base, another range */
   m.pix_c = scenario ? 0x740 : 0x4f8; m.vtx_bias = scenario ? 0 : 0x10;
   m.pb_end = scenario ? 0x802077ff : 0x80217800; m.pb_base = scenario ? 0x801f0000 : 0x80200000;
   m.aux19 = 0x97000; m.dw3_must_be_set = true;
   memset(&dev, 0, sizeof(dev));
   dev.vk.user = &m; dev.vk.bo_create = m_create; dev.vk.bo_map = m_map; dev.vk.submit = m_submit; dev.vk.hwrc_create = m_hwrc; dev.vk.bo_destroy = m_destroy;
   dev.wait = m_wait; dev.get_param = m_param; dev.reg_read = m_regs; dev.rt_dim = 64;

   if (verify) {
      /* only the baseline experiment: whatever the driver reads from PRISMRV_CONF is all the configuration there is */
      prismrv_probe_run(&dev, &rep, 1, NULL);
      CHECK(rep.n >= 1 && !strcmp(rep.res[0].id, "e1.base") && rep.res[0].status == PROBE_DRAW_OK, "with the generated config the baseline frame must draw (%s)",
            rep.n ? prismrv_probe_status_name(rep.res[0].status) : "no result");
      printf("vendor probe --verify (scenario %d): %s, %d failures\n", scenario, rep.n ? prismrv_probe_status_name(rep.res[0].status) : "-", fails);
      return fails ? 1 : 0;
   }
   prismrv_probe_run(&dev, &rep, 40, NULL);
   CHECK(rep.n >= 20, "only %u experiments ran", rep.n);
   CHECK(rep.have_regs && rep.use_code_base[0] == 0x07d00000 && rep.use_code_base[7] == 0x07d00000 + 7 * 0x20000 && rep.use_code_base[10] == 0x03f00000 &&
         rep.use_code_base[15] == 0x0fa00000, "USE_CODE_BASE read-back (%#x %#x %#x)", rep.use_code_base[0], rep.use_code_base[10], rep.use_code_base[15]);

#define ST(id) (find(&rep, id) ? find(&rep, id)->status : PROBE_ERROR)
#define NAME(id) (find(&rep, id) ? prismrv_probe_status_name(find(&rep, id)->status) : "missing")
   if (scenario == 0) {
      /* the defaults are right: the joint search is skipped and every later experiment runs around them */
      CHECK(ST("e1.base") == PROBE_DRAW_OK, "scenario 0 baseline must draw (%s)", NAME("e1.base"));
      CHECK(!find(&rep, "e2.joint.pb0.v10.p0e418"), "no joint search when the defaults already draw");
      CHECK(ST("e3.vbias.010") == PROBE_DRAW_OK, "vertex bias 0x10 is the true one (%s)", NAME("e3.vbias.010"));
      CHECK(ST("e3.vbias.000") == PROBE_CLEAR_ONLY, "vertex bias 0 must lose the draw (%s)", NAME("e3.vbias.000"));
      CHECK(ST("e3.pair.0e.418") == PROBE_DRAW_OK, "the measured pair (0x0e, 0x418) (%s)", NAME("e3.pair.0e.418"));
      CHECK(ST("e3.pair.0f.408") == PROBE_DRAW_OK, "the coupled pair (0x0f, 0x408) (%s)", NAME("e3.pair.0f.408"));
      CHECK(ST("e3.pair.0e.000") == PROBE_HANG, "pair (0x0e, 0) must wedge the model (%s)", NAME("e3.pair.0e.000"));
      CHECK(ST("e3.pair.1b.590") == PROBE_HANG, "family 2 is wrong in scenario 0 (%s)", NAME("e3.pair.1b.590"));
      CHECK(ST("e3.pb.80217800") == PROBE_DRAW_OK && ST("e3.pb.802077ff") == PROBE_HANG, "HWPBDESC range (%s / %s)", NAME("e3.pb.80217800"), NAME("e3.pb.802077ff"));
      CHECK(ST("e4.dw3.00000000") == PROBE_CLEAR_ONLY, "dw3 = 0 loses the draw in the model (%s)", NAME("e4.dw3.00000000"));
      CHECK(ST("e4.dw3.2fc0000f") == PROBE_DRAW_OK && ST("e4.dw3.2f80000f") == PROBE_DRAW_OK, "non-zero dw3 draws");
      CHECK(ST("e5.depth") == PROBE_DRAW_OK, "depth frame with the default aux words (%s)", NAME("e5.depth"));
      CHECK(ST("e5.aux19.98000") == PROBE_WRONG, "a different dw19 is judged WRONG (%s)", NAME("e5.aux19.98000"));
   } else {
      /* the hardware wants family 2, a plain vertex base and the other range: the defaults wedge, the joint search finds the combination, and everything after
       * it is judged around that baseline */
      CHECK(ST("e1.base") == PROBE_HANG, "scenario 1: the defaults wedge the model (%s)", NAME("e1.base"));
      CHECK(ST("e2.joint.pb1.v00.p1b590") == PROBE_DRAW_OK, "the joint search finds (HWPBDESC B, vertex bias 0, dw25 0x1b / bias 0x590) (%s)", NAME("e2.joint.pb1.v00.p1b590"));
      CHECK(ST("e3.vbias.000") == PROBE_DRAW_OK && ST("e3.vbias.010") == PROBE_CLEAR_ONLY, "around the baseline only vertex bias 0 draws (%s / %s)", NAME("e3.vbias.000"), NAME("e3.vbias.010"));
      CHECK(ST("e3.pair.1b.590") == PROBE_DRAW_OK && ST("e3.pair.0e.418") == PROBE_HANG, "the family-2 pair draws, the family-1 pair wedges (%s / %s)", NAME("e3.pair.1b.590"), NAME("e3.pair.0e.418"));
      CHECK(ST("e3.pb.802077ff") == PROBE_DRAW_OK && ST("e3.pb.80217800") == PROBE_HANG, "range B draws, range A wedges");
      CHECK(ST("e5.depth") == PROBE_DRAW_OK, "the depth frame works around the baseline (%s)", NAME("e5.depth"));
   }
   /* hang accounting: the engine saw every hang the model produced */
   {
      unsigned seen = 0;

      for (unsigned i = 0; i < rep.n; i++) seen += rep.res[i].status == PROBE_HANG;
      CHECK(seen == m.hangs, "engine reported %u hangs, the model produced %u", seen, m.hangs);
   }
   /* the early stop: with max_hangs = 1 the run ends right after the first hang */
   if (scenario == 1) {
      static struct prismrv_probe_report r2;

      memset(&m, 0, sizeof(m)); m.pix_c = 0x740; m.vtx_bias = 0; m.pb_end = 0x802077ff; m.pb_base = 0x801f0000; m.aux19 = 0x97000; m.dw3_must_be_set = true;
      dev.vk.user = &m;
      prismrv_probe_run(&dev, &r2, 1, NULL);
      CHECK(r2.n >= 1 && r2.res[r2.n - 1].status == PROBE_HANG, "stopped on the first hang");
      CHECK(r2.n == 1, "ran %u experiments after the first hang", r2.n);
   }
   if (argc > 2) {
      FILE *f = fopen(argv[2], "w");

      if (f) { prismrv_probe_write_json(&rep, f); fclose(f); }
   }
   printf("vendor probe (scenario %d): %u experiments, %u hangs, %d failures\n", scenario, rep.n, m.hangs, fails);
   return fails ? 1 : 0;
}

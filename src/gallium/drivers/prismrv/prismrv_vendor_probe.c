/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 */
#include "prismrv_vendor_probe.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "prismrv_vendor_cfg.h"
#include "prismrv_vendor_emit.h"

/* The stock UMD's own programs for the shape every captured kick of variants3/cfg2 draws: a vertex program that passes position and colour through and a
 * fragment program that outputs the colour varying (extracted from the capture; the FS binding Mesa builds for dw1 = 6 points at the FS). */
static const uint64_t probe_vs[7] = {
   UINT64_C(0xfa44070000000000), UINT64_C(0xfa10000a38011201), UINT64_C(0x3880252183000000), UINT64_C(0xfa10000001010101),
   UINT64_C(0x50810009a0400300), UINT64_C(0x3882050942040040), UINT64_C(0xfb275000a0200000),
};
static const uint64_t probe_fs[2] = { UINT64_C(0xfa44070000000000), UINT64_C(0x40850a3da01d8000) };

const char *
prismrv_probe_status_name(enum prismrv_probe_status s)
{
   static const char *const n[] = { "draw_ok", "clear_only", "nothing", "partial", "wrong", "hang", "error" };

   return s <= PROBE_ERROR ? n[s] : "?";
}

/* ---- configuration of one experiment: environment keys, restored afterwards ---- */

#define MAX_KEYS 12
struct exp_cfg {
   unsigned n;
   char key[MAX_KEYS][40];
   uint32_t val[MAX_KEYS];
   bool depth;                         /* bind a Z16 surface */
   bool two_tris;                      /* two full-target triangles: green at window z 0.8, then blue at window z 0.2 */
   unsigned depth_func;                /* enum prismrv_vk_func for the depth experiments (default ALWAYS) */
   int vx, vy, vw, vh;                 /* viewport; vw = 0: full target */
};

/* The configuration every experiment starts from: the defaults until the joint search (e2) finds a working combination, then that combination.  An
 * experiment's own keys are applied on top.  One variable at a time would only work if everything else is already right - which is exactly what is not known. */
static struct exp_cfg baseline;

static void
cfg_add(struct exp_cfg *c, const char *key, uint32_t val)
{
   if (c->n < MAX_KEYS) {
      snprintf(c->key[c->n], sizeof(c->key[0]), "%s", key);
      c->val[c->n++] = val;
   }
}

static void
setenv_hex(const char *key, uint32_t val)
{
   char v[16];

   snprintf(v, sizeof(v), "%x", val);
   setenv(key, v, 1);
}

static void
cfg_apply(const struct exp_cfg *c, char *text, size_t len)
{
   size_t o = 0;
   bool replaced[MAX_KEYS] = { false };

   text[0] = 0;
   /* the baseline first; a key the experiment sets again replaces the baseline's value (and is reported once) */
   for (unsigned i = 0; i < baseline.n; i++) {
      bool over = false;

      for (unsigned k = 0; k < c->n; k++)
         if (!strcmp(c->key[k], baseline.key[i])) { over = true; break; }
      if (over) continue;
      setenv_hex(baseline.key[i], baseline.val[i]);
      o += snprintf(text + o, len > o ? len - o : 0, "%s%s=%x", o ? " " : "", baseline.key[i] + strlen("PRISMRV_VENDOR_"), baseline.val[i]);
   }
   (void)replaced;
   for (unsigned i = 0; i < c->n; i++) {
      setenv_hex(c->key[i], c->val[i]);
      o += snprintf(text + o, len > o ? len - o : 0, "%s%s=%x", o ? " " : "", c->key[i] + strlen("PRISMRV_VENDOR_"), c->val[i]);
   }
}

static void
cfg_restore(const struct exp_cfg *c)
{
   for (unsigned i = 0; i < c->n; i++)
      unsetenv(c->key[i]);
   for (unsigned i = 0; i < baseline.n; i++)
      unsetenv(baseline.key[i]);
}

/* ---- one frame ---- */

static uint32_t
bo(struct prismrv_probe_dev *dev, uint64_t size, uint32_t heap, uint32_t *va, void **map)
{
   uint32_t h = dev->vk.bo_create(dev->vk.user, size, heap, va);

   *map = h ? dev->vk.bo_map(dev->vk.user, h, size) : NULL;
   return h && *map ? h : 0;
}

/* Classify the target: pixels equal to draw / clear / prefill, anything else is `other`. */
static void
classify(const uint32_t *px, unsigned n, struct prismrv_probe_result *r)
{
   r->px_total = n;
   for (unsigned i = 0; i < n; i++) {
      if (px[i] == PROBE_DRAW_RGBA)
         r->px_draw++;
      else if (px[i] == PROBE_DRAW2_RGBA)
         r->px_draw2++;
      else if (px[i] == PROBE_CLEAR_RGBA)
         r->px_clear++;
      else if (px[i] == PROBE_PREFILL)
         r->px_prefill++;
      else
         r->px_other++;
   }
   if (r->px_draw == n)
      r->status = PROBE_DRAW_OK;
   else if (r->px_clear == n)
      r->status = PROBE_CLEAR_ONLY;
   else if (r->px_prefill == n)
      r->status = PROBE_NOTHING;
   else if (r->px_other == 0)
      r->status = PROBE_PARTIAL;
   else
      r->status = PROBE_WRONG;
}

/* Build and run one frame: clear to red, one full-target triangle of constant green (vertex colour), with the experiment's configuration applied. */
static void
run_frame(struct prismrv_probe_dev *dev, const struct exp_cfg *c, struct prismrv_probe_result *r)
{
   static struct prismrv_vk_gl g;            /* large: keep it off the stack */
   struct prismrv_vk_gl_draw d;
   const char *why = "";
   uint32_t dim = dev->rt_dim ? dev->rt_dim : 64, rt_va = 0, vb_va = 0, zs_va = 0;
   void *rt_map = NULL, *vb_map = NULL, *zs_map = NULL;
   uint32_t rt_h, vb_h, zs_h = 0;
   uint64_t hang0 = 0, hang1 = 0;
   float *vtx;
   int rc;

   if (dev->get_param)
      dev->get_param(dev->vk.user, 10 /* PRISMRV_PARAM_HANG_COUNT */, &hang0);
   r->hangs_before = hang0;

   memset(&g, 0, sizeof(g));
   rt_h = bo(dev, dim * dim * 4, 0, &rt_va, &rt_map);
   vb_h = bo(dev, 0x1000, 0, &vb_va, &vb_map);
   if (c->depth)
      zs_h = bo(dev, dim * dim * 2, 0, &zs_va, &zs_map);
   if (!rt_h || !vb_h || (c->depth && !zs_h)) {
      r->status = PROBE_ERROR;
      snprintf(r->err, sizeof(r->err), "BO creation failed");
      goto out;
   }
   for (unsigned i = 0; i < dim * dim; i++)
      ((uint32_t *)rt_map)[i] = PROBE_PREFILL;
   if (zs_map)
      memset(zs_map, 0, dim * dim * 2);
   /* three vertices covering the target, position float3 + colour float4 (green), stride 28 (the layout of the captures) */
   vtx = vb_map;
   if (c->two_tris) {
      /* NDC z 0.6 -> window z 0.8 (green, drawn first); NDC z -0.6 -> window z 0.2 (blue, drawn second) */
      static const float v[6][7] = { { -1, -1, 0.6f, 0, 1, 0, 1 }, { 3, -1, 0.6f, 0, 1, 0, 1 }, { -1, 3, 0.6f, 0, 1, 0, 1 },
                                     { -1, -1, -0.6f, 0, 0, 1, 1 }, { 3, -1, -0.6f, 0, 0, 1, 1 }, { -1, 3, -0.6f, 0, 0, 1, 1 } };
      memcpy(vtx, v, sizeof(v));
   } else {
      static const float v[3][7] = { { -1, -1, 0, 0, 1, 0, 1 }, { 3, -1, 0, 0, 1, 0, 1 }, { -1, 3, 0, 0, 1, 0, 1 } };
      memcpy(vtx, v, sizeof(v));
   }

   rc = prismrv_vk_gl_init(&g, &dev->vk, 0, &why);
   if (rc) {
      r->status = PROBE_ERROR;
      snprintf(r->err, sizeof(r->err), "init: %s", why);
      goto out;
   }
   memset(&d, 0, sizeof(d));
   d.fb_w = d.fb_h = dim;
   d.rt_va = rt_va; d.rt_handle = rt_h; d.rt_rgba8 = true;
   d.triangles = true;
   d.vx = c->vw ? c->vx : 0; d.vy = c->vw ? c->vy : 0;
   d.vw = c->vw ? c->vw : (int)dim; d.vh = c->vw ? c->vh : (int)dim;
   d.depth_far = 1.0;
   for (unsigned k = 0; k < 4; k++)
      d.color_mask[k] = true;
   if (c->depth) {
      d.has_depth = true; d.zs_va = zs_va; d.zs_handle = zs_h;
      d.depth_test = true; d.depth_write = true; d.depth_func = c->depth_func ? c->depth_func : PRISMRV_VK_ALWAYS;
   }
   d.vs_code = probe_vs; d.vs_words = 7;
   d.fs_code = probe_fs; d.fs_words = 2;
   d.vs_varyings = d.fs_varyings = 1;
   d.n_attrs = 2;
   d.attr[0].va = vb_va;      d.attr[0].handle = vb_h; d.attr[0].ncomp = 3; d.attr[0].stride = 28; d.attr[0].is_float = true;
   d.attr[1].va = vb_va + 12; d.attr[1].handle = vb_h; d.attr[1].ncomp = 4; d.attr[1].stride = 28; d.attr[1].is_float = true;
   d.count = c->two_tris ? 6 : 3;

   prismrv_vk_gl_record_clear(&g, 1.0f, 0.0f, 0.0f, 1.0f);
   if (prismrv_vk_gl_record_draw(&g, &d, &why)) {
      r->status = PROBE_ERROR;
      snprintf(r->err, sizeof(r->err), "draw: %s", why);
      goto out;
   }
   if (prismrv_vk_gl_flush(&g, &why)) {
      r->status = PROBE_ERROR;
      snprintf(r->err, sizeof(r->err), "flush: %s", why);
      goto out;
   }
   rc = dev->wait ? dev->wait(dev->vk.user, rt_h, 2000000000ull) : 0;
   if (dev->get_param)
      dev->get_param(dev->vk.user, 10, &hang1);
   r->hangs_after = hang1;
   if (rc == -ETIMEDOUT || rc == -ETIME || hang1 > hang0) {
      r->status = PROBE_HANG;
      goto out;
   }
   if (rc) {
      r->status = PROBE_ERROR;
      snprintf(r->err, sizeof(r->err), "wait: %d", rc);
      goto out;
   }
   classify(rt_map, dim * dim, r);
out:
   /* give every BO back: the next experiment builds a fresh context, and a device heap does not hold dozens of them */
   prismrv_vk_gl_destroy(&g);
   if (dev->vk.bo_destroy) {
      if (rt_h) dev->vk.bo_destroy(dev->vk.user, rt_h);
      if (vb_h) dev->vk.bo_destroy(dev->vk.user, vb_h);
      if (zs_h) dev->vk.bo_destroy(dev->vk.user, zs_h);
   }
}

static void
experiment(struct prismrv_probe_dev *dev, struct prismrv_probe_report *rep, const char *id, const char *desc, const struct exp_cfg *c)
{
   struct prismrv_probe_result *r;

   if (rep->n >= sizeof(rep->res) / sizeof(rep->res[0]))
      return;
   r = &rep->res[rep->n++];
   memset(r, 0, sizeof(*r));
   snprintf(r->id, sizeof(r->id), "%s", id);
   snprintf(r->desc, sizeof(r->desc), "%s", desc);
   cfg_apply(c, r->cfg, sizeof(r->cfg));
   run_frame(dev, c, r);
   cfg_restore(c);
}

/* ---- the experiment list ---- */

unsigned
prismrv_probe_run(struct prismrv_probe_dev *dev, struct prismrv_probe_report *rep, unsigned max_hangs, FILE *progress)
{
   unsigned hangs = 0, i, j, k, n_pb;
   char id[40], desc[112];
   struct exp_cfg c;
   bool found = false;
   /* the pixel base is bias = C - 0x10 * lo (CODE_BASE_COUPLING.md): the measured pairs of both families, plus the pair the driver would use without the law */
   static const struct { uint32_t lo, bias; } pairs[] = {
      { 0x0e, 0x418 }, { 0x0f, 0x408 }, { 0x1b, 0x590 }, { 0x1c, 0x580 }, { 0x1e, 0x560 }, { 0x0e, 0x000 },
   };
   static const uint32_t vbias[] = { 0x10, 0x00 };
   static const uint32_t dw3v[] = { 0x2fc0000f, 0x00000000, 0x2f80000f };
   static const struct { uint32_t end, base; } pb[] = {
      { 0x80217800, 0x80200000 }, { 0x802077ff, 0x801f0000 }, { 0, 0 },
   };
   static const uint32_t aux19[] = { 0x97000, 0x98000, 0, 0xa3000 };

   memset(rep, 0, sizeof(*rep));
   memset(&baseline, 0, sizeof(baseline));
   /* E0: registers, if the device offers them */
   if (dev->get_param) {
      uint64_t v = 0;

      if (!dev->get_param(dev->vk.user, 0 /* PRISMRV_PARAM_UAPI_VERSION */, &v))
         rep->uapi = (uint32_t)v;
   }
   if (dev->reg_read) {
      uint32_t regs[16];

      if (!dev->reg_read(dev->vk.user, 0x0A0C, 14, regs, false) && !dev->reg_read(dev->vk.user, 0x0A48, 1, &regs[15], false)) {
         memcpy(rep->use_code_base, regs, 14 * sizeof(uint32_t));
         rep->use_code_base[15] = regs[15];
         rep->have_regs = true;
      }
   }

#define RUN(ID, DESC) do { \
      if (hangs >= max_hangs) goto done; \
      experiment(dev, rep, ID, DESC, &c); \
      if (rep->res[rep->n - 1].status == PROBE_HANG) { hangs++; if (dev->on_hang) dev->on_hang(dev->vk.user, rep->res[rep->n - 1].id); } \
      if (progress) fprintf(progress, "%-22s %-11s %s\n", rep->res[rep->n - 1].id, prismrv_probe_status_name(rep->res[rep->n - 1].status), \
                            rep->res[rep->n - 1].cfg); \
   } while (0)

   /* E1: the defaults, as the driver ships them */
   memset(&c, 0, sizeof(c));
   RUN("e1.base", "defaults (dw25 0x0e, pixel bias 0x418, vertex bias 0x10, dw3 0x2fc0000f, HWPBDESC 0x80217800/0x80200000)");
   if (rep->res[rep->n - 1].status == PROBE_DRAW_OK)
      found = true;

   /* E2: the joint search.  Nothing draws unless the vertex base, the pixel base (with its dw25) and the parameter buffer range are all right, so they are
    * searched together, and the first combination that draws becomes the baseline of everything after it. */
   n_pb = sizeof(pb) / sizeof(pb[0]) - 1;           /* the all-zero range is a separate, later experiment */
   for (i = 0; i < n_pb && !found; i++)
      for (j = 0; j < sizeof(vbias) / sizeof(vbias[0]) && !found; j++)
         for (k = 0; k < sizeof(pairs) / sizeof(pairs[0]) && !found; k++) {
            memset(&c, 0, sizeof(c));
            cfg_add(&c, "PRISMRV_VENDOR_PB_END", pb[i].end);
            cfg_add(&c, "PRISMRV_VENDOR_PB_BASE", pb[i].base);
            cfg_add(&c, "PRISMRV_VENDOR_VCODE_BIAS", vbias[j]);
            cfg_add(&c, "PRISMRV_VENDOR_3D_DW25", 0x02806400u | pairs[k].lo);
            cfg_add(&c, "PRISMRV_VENDOR_PCODE_BIAS", pairs[k].bias);
            snprintf(id, sizeof(id), "e2.joint.pb%u.v%02x.p%02x%03x", i, vbias[j], pairs[k].lo, pairs[k].bias);
            snprintf(desc, sizeof(desc), "joint: HWPBDESC %#x/%#x, vertex bias %#x, dw25 low %#x with pixel bias %#x", pb[i].end, pb[i].base, vbias[j],
                     pairs[k].lo, pairs[k].bias);
            RUN(id, desc);
            if (rep->res[rep->n - 1].status == PROBE_DRAW_OK) {
               baseline = c;                          /* fixed from here on */
               found = true;
            } else if (rep->res[rep->n - 1].status == PROBE_CLEAR_ONLY && !baseline.n) {
               baseline = c;                          /* the frame runs: keep the nearest thing to working and refine it below */
            }
         }
   if (!found && !baseline.n)
      goto done;                                       /* nothing ran at all: the analysis reports the broken premise */

   /* E3: one variable at a time around the baseline.  The vertex bias, the pixel pairs and the ranges are re-run singly so the report states, for each, whether
    * it works with the others fixed (the joint search only says that one combination works). */
   for (i = 0; i < sizeof(vbias) / sizeof(vbias[0]); i++) {
      memset(&c, 0, sizeof(c));
      cfg_add(&c, "PRISMRV_VENDOR_VCODE_BIAS", vbias[i]);
      snprintf(id, sizeof(id), "e3.vbias.%03x", vbias[i]);
      snprintf(desc, sizeof(desc), "vertex code bias %#x (others at the baseline)", vbias[i]);
      RUN(id, desc);
   }
   for (i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
      memset(&c, 0, sizeof(c));
      cfg_add(&c, "PRISMRV_VENDOR_3D_DW25", 0x02806400u | pairs[i].lo);
      cfg_add(&c, "PRISMRV_VENDOR_PCODE_BIAS", pairs[i].bias);
      snprintf(id, sizeof(id), "e3.pair.%02x.%03x", pairs[i].lo, pairs[i].bias);
      snprintf(desc, sizeof(desc), "dw25 low byte %#x with pixel bias %#x (law: bias = C - 0x10*lo)", pairs[i].lo, pairs[i].bias);
      RUN(id, desc);
   }
   for (i = 0; i < sizeof(pb) / sizeof(pb[0]); i++) {
      memset(&c, 0, sizeof(c));
      cfg_add(&c, "PRISMRV_VENDOR_PB_END", pb[i].end);
      cfg_add(&c, "PRISMRV_VENDOR_PB_BASE", pb[i].base);
      snprintf(id, sizeof(id), "e3.pb.%08x", pb[i].end);
      snprintf(desc, sizeof(desc), "HWPBDESC end/base = %#x / %#x", pb[i].end, pb[i].base);
      RUN(id, desc);
   }

   /* E4: the FS binding's dw3 */
   for (i = 0; i < sizeof(dw3v) / sizeof(dw3v[0]); i++) {
      memset(&c, 0, sizeof(c));
      cfg_add(&c, "PRISMRV_VENDOR_FS_DW3", dw3v[i]);
      snprintf(id, sizeof(id), "e4.dw3.%08x", dw3v[i]);
      snprintf(desc, sizeof(desc), "FS binding dw3 = %#x (colour-varying form)", dw3v[i]);
      RUN(id, desc);
   }

   /* E5: depth - the default auxiliary words, then the other captured values */
   memset(&c, 0, sizeof(c));
   c.depth = true;
   RUN("e5.depth", "Z16 depth surface, depth test ALWAYS, default aux words (dw19/20 = 0x97000, dw21/22 = 0xeff00001)");
   for (i = 0; i < sizeof(aux19) / sizeof(aux19[0]); i++) {
      memset(&c, 0, sizeof(c));
      c.depth = true;
      cfg_add(&c, "PRISMRV_VENDOR_3D_DW19", aux19[i]);
      snprintf(id, sizeof(id), "e5.aux19.%05x", aux19[i]);
      snprintf(desc, sizeof(desc), "depth frame with 3D dw19 = dw20 = %#x", aux19[i]);
      RUN(id, desc);
   }

   /* E7: depth function and clear value.  Two full-target triangles, green at z 0.8 then blue at z 0.2, written with depth test on:
    *   clear = 1.0:  LESS -> all blue, GREATER -> nothing passes (all red), ALWAYS -> all blue
    *   clear = 0.0:  LESS -> nothing passes (all red), GREATER -> all green (0.8 > 0, 0.2 < 0.8), ALWAYS -> all blue */
   {
      static const struct { const char *name; unsigned func; } fn[] = { { "less", PRISMRV_VK_LESS }, { "greater", PRISMRV_VK_GREATER }, { "always", PRISMRV_VK_ALWAYS } };

      for (i = 0; i < 3; i++) {
         memset(&c, 0, sizeof(c));
         c.depth = true; c.two_tris = true; c.depth_func = fn[i].func;
         snprintf(id, sizeof(id), "e7.depth.%s", fn[i].name);
         snprintf(desc, sizeof(desc), "depth func %s, green z=0.8 then blue z=0.2 (settles the Z16 layout and the clear value)", fn[i].name);
         RUN(id, desc);
      }
   }

   /* E6: a viewport that covers the lower-left quarter: the draw colour must appear exactly there */
   memset(&c, 0, sizeof(c));
   c.vx = 0; c.vy = 0; c.vw = (dev->rt_dim ? dev->rt_dim : 64) / 2; c.vh = c.vw;
   RUN("e6.viewport", "viewport = lower-left quarter (checks the window origin and the viewport words)");

done:
   return rep->n;
}

void
prismrv_probe_write_json(const struct prismrv_probe_report *rep, FILE *out)
{
   fprintf(out, "{\n  \"schema\": 1,\n  \"uapi\": %u,\n  \"registers\": ", rep->uapi);
   if (rep->have_regs) {
      fprintf(out, "{ \"use_code_base\": [");
      for (unsigned i = 0; i < 16; i++)
         fprintf(out, "%s\"0x%08x\"", i ? ", " : "", rep->use_code_base[i]);
      fprintf(out, "] }");
   } else {
      fprintf(out, "null");
   }
   fprintf(out, ",\n  \"results\": [\n");
   for (unsigned i = 0; i < rep->n; i++) {
      const struct prismrv_probe_result *r = &rep->res[i];

      fprintf(out, "    { \"id\": \"%s\", \"status\": \"%s\", \"cfg\": \"%s\", \"px\": { \"draw\": %u, \"draw2\": %u, \"clear\": %u, \"prefill\": %u, \"other\": %u, \"total\": %u },"
                   " \"hangs\": [%u, %u], \"err\": \"%s\" }%s\n",
              r->id, prismrv_probe_status_name(r->status), r->cfg, r->px_draw, r->px_draw2, r->px_clear, r->px_prefill, r->px_other, r->px_total,
              r->hangs_before, r->hangs_after, r->err, i + 1 < rep->n ? "," : "");
   }
   fprintf(out, "  ]\n}\n");
}

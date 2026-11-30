/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 */
#include "prismrv_vendor_ctx.h"
#include "prismrv_vendor_cfg.h"
#include "prismrv_vendor_bgprog.h"
#include "prismrv_vendor_vsprog.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* heap ranges the kernel must honour (UAPI v6; vendor sgxconfig.h) */
static const struct { uint32_t heap, base, size; } heap_range[] = {
   { PRISMRV_HEAP_DEFAULT,      0x10000000u, 0x30000000u },
   { PRISMRV_HEAP_KERNEL_DATA,  0xf0000000u, 0x02fff000u },
   { PRISMRV_HEAP_PIXEL_USSE,   0xf4000000u, 0x04fff000u },
   { PRISMRV_HEAP_VERTEX_USSE,  0xfc000000u, 0x01fff000u },
   { PRISMRV_HEAP_PDS_PIXEL,    0xe4000000u, 0x01fff000u },
   { PRISMRV_HEAP_PDS_VERTEX,   0xec000000u, 0x01bff000u },
};

static const struct { uint32_t heap, size; } arena_spec[PRISMRV_VK_ARENA_COUNT] = {
   [PRISMRV_VK_ARENA_CCB]   = { PRISMRV_HEAP_KERNEL_DATA, 0x3000 },   /* 8 entries x 0x540 */
   [PRISMRV_VK_ARENA_CODE]  = { PRISMRV_HEAP_PIXEL_USSE, 0x8000 },
   [PRISMRV_VK_ARENA_VCODE] = { PRISMRV_HEAP_VERTEX_USSE, 0x8000 },
   [PRISMRV_VK_ARENA_PDS_V] = { PRISMRV_HEAP_PDS_VERTEX, 0x8000 },
   [PRISMRV_VK_ARENA_PDS_P] = { PRISMRV_HEAP_PDS_PIXEL, 0x8000 },
   [PRISMRV_VK_ARENA_DATA]  = { PRISMRV_HEAP_DEFAULT, 0x10000 },
};

static bool
va_in_heap(uint32_t heap, uint32_t va, uint32_t size)
{
   for (unsigned i = 0; i < sizeof(heap_range) / sizeof(heap_range[0]); i++)
      if (heap_range[i].heap == heap)
         return va >= heap_range[i].base && (uint64_t)va + size <= (uint64_t)heap_range[i].base + heap_range[i].size;
   return false;
}

/*
 * Code-handle base (analysis/MEMORY_MAP.md 4, analysis/CODE_BASE_COUPLING.md).  The driver encodes handles against the bank base (bank VA = ADDR << 6:
 * pixel 0xf4000000 = bank 0, vertex 0xfc000000 = bank 10) PLUS a bias, because the stock UMD does:
 *  - vertex: 0x10 in all 1181 sightings (the TA words Mesa copies from the captures belong to that base);
 *  - pixel: the base moves with the low byte of 3DREGISTERS dw25 as  bias = C - 0x10 * low8(dw25)  in 116 of 117 measured kicks (C = 0x4f8 for dw25 = 0x0e / 0x0f;
 *    C = 0x740 for 0x1b / 0x1c / 0x1e, a family this driver does not emit).  Hardware sees only the kick, so the kick's dw25 is what moves the UMD's base:
 *    K = 0 with dw25 = 0x0e was never observed and is not self-consistent.  The default pair (dw25 = 0x0280640e, bias 0x418) is the measured one.
 * PRISMRV_VENDOR_PCODE_BIAS / PRISMRV_VENDOR_VCODE_BIAS (hex bytes, multiple of 8) override; handles are encoded for (code VA - bias).
 */
static bool
env_bias(const char *name, uint32_t *out)
{
   uint32_t v;

   if (!prismrv_vk_cfg_get(name, &v))
      return false;
   *out = v & ~7u;
   return true;
}

static uint32_t
pcode_bias(uint32_t dw25)
{
   uint32_t b;
   const uint32_t lo = (dw25 ? dw25 : PRISMRV_VK_DW25_DEFAULT) & 0xff;

   if (env_bias("PRISMRV_VENDOR_PCODE_BIAS", &b))
      return b;
   return 0x10u * lo <= 0x4f8u ? 0x4f8u - 0x10u * lo : 0;   /* the dw25 = 0x0e / 0x0f family; other values are extrapolated */
}

static uint32_t
vcode_bias(void)
{
   uint32_t b;

   return env_bias("PRISMRV_VENDOR_VCODE_BIAS", &b) ? b : 0x10;
}

int
prismrv_vk_ctx_init(struct prismrv_vk_ctx *c, const struct prismrv_vk_ops *ops, const char **why)
{
#define FAIL(e, m) do { *why = m; return e; } while (0)
   memset(c, 0, sizeof(*c));
   c->ops = *ops;
   c->first_kick = true;
   if (!ops->bo_create || !ops->bo_map || !ops->submit)
      FAIL(-EINVAL, "incomplete ops");

   for (unsigned i = 0; i < PRISMRV_VK_ARENA_COUNT; i++) {
      struct prismrv_vk_arena *a = &c->arena[i];

      a->heap = arena_spec[i].heap;
      a->size = arena_spec[i].size;
      a->handle = ops->bo_create(ops->user, a->size, a->heap, &a->va);
      if (!a->handle)
         FAIL(-ENOMEM, "BO creation failed (kernel without UAPI v6 heap support?)");
      /* the vendor path is load-bearing on placement: refuse a BO the kernel put somewhere else */
      if (!va_in_heap(a->heap, a->va, a->size))
         FAIL(-EFAULT, "kernel placed a BO outside the requested heap");
      /* handles encode (va - base - bias): code must lie above the largest bias in use: 0x4f8 for the dw25 family the driver emits, 0x740 for the other
       * measured family (CODE_BASE_COUPLING.md), so 0x800 leaves both reachable for the hardware probe; the vertex bias is 0x10 */
      if (i == PRISMRV_VK_ARENA_CODE)
         a->used = 0x800;
      else if (i == PRISMRV_VK_ARENA_VCODE)
         a->used = 0x20;
      a->map = ops->bo_map(ops->user, a->handle, a->size);
      if (!a->map)
         FAIL(-ENOMEM, "BO mapping failed");
      memset(a->map, 0, a->size);
   }
   return 0;
}

uint8_t *
prismrv_vk_arena_alloc(struct prismrv_vk_arena *a, uint32_t size, uint32_t align, uint32_t *va)
{
   uint32_t off = (a->used + align - 1) & ~(align - 1);

   if (align == 0 || (align & (align - 1)) || off > a->size || size > a->size - off)
      return NULL;
   a->used = off + size;
   *va = a->va + off;
   return a->map + off;
}

#define ALLOC(id, bytes, align, var_va) prismrv_vk_arena_alloc(&c->arena[id], (bytes), (align), &(var_va))

int
prismrv_vk_ctx_frame(struct prismrv_vk_ctx *c, const struct prismrv_vk_frame_in *in, struct prismrv_vk_frame_result *res,
                     const char **why)
{
   struct prismrv_vk_state gl = in->gl;
   const uint32_t pb = pcode_bias(in->gl.dw25), vb = vcode_bias();   /* code-handle bases: see the comment above */
   struct prismrv_vk_kick k;
   struct prismrv_vk_stream_params sp;
   uint32_t stream_va, code_va, bind_va, blk_a_va, blk_b_va, sc_va, ac_va, a_va, b_va, scd_va, acd_va, vp_va, e0_va, ep_va, eo_va;
   uint32_t w[PRISMRV_VK_STREAM_MAX_DWORDS];
   bool extrap_b = false, hw_written, vs_wired = false;
   uint32_t entry[PRISMRV_VK_ENTRY_BYTES / 4], bos[8 + 32];
   uint8_t *p;
   unsigned n, slot, nb = 0;

   if (in->n_attrs != 1 && in->n_attrs != 2)
      FAIL(-ENOTSUP, "vertex programs with more than two attributes are not built (3 attributes captured once, layout ambiguous)");
   if (!in->code || !in->code_size || (in->code_size & 7))
      FAIL(-EINVAL, "shader code size must be a non-zero multiple of 8");
   if (in->n_extra_bos > 32)
      FAIL(-EINVAL, "too many extra BOs");

   /* 1. shader code and the heap-6 objects: [bg object 0x20][fragment binding 0x20][bg2 object]; ISP state list B points at the
    * fragment binding (va >> 4), the CCB header and list A at the two background objects (measured, not hardware verified) */
   if (!(p = ALLOC(PRISMRV_VK_ARENA_CODE, in->code_size, 8, code_va)))
      FAIL(-ENOSPC, "code arena full");
   memcpy(p, in->code, in->code_size);
   {
      uint32_t fb[PRISMRV_VK_PDS_FS_BINDING_DWORDS], bg[PRISMRV_VK_PDS_BINDING_DWORDS] = { 0 };
      uint32_t bg2[8] = { 0 };

      if (!prismrv_vk_pds_fs_binding(code_va - pb, in->colour_varying, in->fs_bind_dw3, fb))
         FAIL(-EFAULT, "code address cannot be encoded as a binding descriptor");
      uint32_t bg_end_va = in->bg_code_va, bg_clear_va = in->bg_code_va;

      if (!in->bg_code_va) {
         /* the per-process objects' programs, generated with this driver's encoder (analysis/BACKGROUND_PROGRAMS.md) */
         uint32_t pe[PRISMRV_VK_BG_END_DWORDS], pc[PRISMRV_VK_BG_CLEAR_DWORDS];
         uint8_t *q;

         prismrv_vk_build_bg_end(pe);
         if (!prismrv_vk_build_bg_clear(pc))
            FAIL(-EFAULT, "background clear program cannot be encoded");
         if (!(q = ALLOC(PRISMRV_VK_ARENA_CODE, sizeof(pe), 8, bg_end_va)))
            FAIL(-ENOSPC, "code arena full");
         memcpy(q, pe, sizeof(pe));
         if (!(q = ALLOC(PRISMRV_VK_ARENA_CODE, sizeof(pc), 8, bg_clear_va)))
            FAIL(-ENOSPC, "code arena full");
         memcpy(q, pc, sizeof(pc));
      }
      if (!prismrv_vk_pds_binding(bg_end_va - pb, bg))
         FAIL(-EFAULT, "background code address cannot be encoded as a binding descriptor");
      {
         uint32_t d2;
         if (!prismrv_vk_shader_descriptor(bg_clear_va - pb, &d2))
            FAIL(-EFAULT, "background code address cannot be encoded as a binding descriptor");
         bg2[0] = d2; bg2[1] = 6; bg2[3] = 0x03c0a00f; bg2[4] = 0x070001b5; bg2[5] = 0x07040c02; bg2[6] = 0xaf000000;
      }
      uint8_t *pb;
      if (!(pb = ALLOC(PRISMRV_VK_ARENA_PDS_P, 0x20, 0x20, gl.pds_bg_va)))
         FAIL(-ENOSPC, "pixel PDS arena full");
      memcpy(pb, bg, sizeof(bg));
      if (!(pb = ALLOC(PRISMRV_VK_ARENA_PDS_P, 0x20, 0x20, gl.pds_fs_va)))
         FAIL(-ENOSPC, "pixel PDS arena full");
      memcpy(pb, fb, sizeof(fb));
      if (!(pb = ALLOC(PRISMRV_VK_ARENA_PDS_P, 0x40, 0x10, gl.pds_bg2_va)))
         FAIL(-ENOSPC, "pixel PDS arena full");
      memcpy(pb, bg2, sizeof(bg2));
      bind_va = gl.pds_fs_va;
      gl.pds_arena2_va = c->arena[PRISMRV_VK_ARENA_PDS_P].va;   /* UNVERIFIED: the captures' second arena base; here the arena itself */
   }

   /* 2. TA stream storage (filled last, once every descriptor VA is known) and the state it needs */
   if (!(p = ALLOC(PRISMRV_VK_ARENA_DATA, PRISMRV_VK_STREAM_MAX_DWORDS * 4, 16, stream_va)))
      FAIL(-ENOSPC, "data arena full");
   uint8_t *stream_map = p;

   gl.stream_va = stream_va;
   gl.render_details_va = in->render_details_va;
   prismrv_vk_emit(&gl, &k);

   /* 3. state blocks (ISP lists from the emitter, scissor/access from the caller) */
   if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, k.n_a * 4, 16, blk_a_va))) FAIL(-ENOSPC, "vertex PDS arena full");
   memcpy(p, k.list_a, k.n_a * 4);
   if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, k.n_b * 4, 16, blk_b_va))) FAIL(-ENOSPC, "vertex PDS arena full");
   memcpy(p, k.list_b, k.n_b * 4);
   if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, in->n_scissor ? in->n_scissor * 4 : PRISMRV_VK_CLEAR_QUAD_DWORDS * 4, 16, sc_va))) FAIL(-ENOSPC, "vertex PDS arena full");
   if (in->n_scissor)
      memcpy(p, in->scissor_block, in->n_scissor * 4);
   else if (in->clear_w > 0 && in->clear_h > 0) {
      uint32_t cq[PRISMRV_VK_CLEAR_QUAD_DWORDS];
      prismrv_vk_build_clear_quad_vertices(in->clear_w, in->clear_h, in->clear_colour, cq);
      memcpy(p, cq, sizeof(cq));
   }
   if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, in->n_access ? in->n_access * 4 : (in->access_auto ? PRISMRV_VK_ACCESS_BLOCK_DWORDS * 4 : 16), 16, ac_va))) FAIL(-ENOSPC, "vertex PDS arena full");
   if (in->n_access) {
      memcpy(p, in->access_block, in->n_access * 4);
   } else if (in->access_auto) {
      const uint32_t zero4[4] = { 0 };
      uint32_t ab[PRISMRV_VK_ACCESS_BLOCK_DWORDS];

      prismrv_vk_build_access_block(ac_va - 4, 0, zero4, ab);
      memcpy(p, ab, sizeof(ab));
   }

   /* 4. descriptor objects */
   {
      uint32_t o[20];
      unsigned len;
      const bool full = gl.vx == 0 && gl.vy == 0 && gl.vw == (int32_t)gl.width && gl.vh == (int32_t)gl.height;
      const uint32_t task_a = gl.stencil ? 0x1a022204 : 0x1a022203;
      const uint32_t task_b = full ? 0x1a022205 : 0x1a022207;   /* must equal the task word the stream builder emits */

      /* the vertex heap's programs: END, clear VS, epilogue copy, one copy program per state list; every ctl word is their handle */
      uint32_t h_end, h_clear, h_pair, h_la, h_lb, h_vs = in->vprog_ctl;
      {
         uint64_t qe[PRISMRV_VK_VS_END_QWORDS], qc[PRISMRV_VK_VS_CLEAR_QWORDS], qp[PRISMRV_VK_VS_EPI_PAIR_QWORDS];
         uint64_t qa[PRISMRV_VK_VS_COPY_MAX_QWORDS], qb[PRISMRV_VK_VS_COPY_MAX_QWORDS];
         unsigned qn_a = prismrv_vk_vs_copy_program(k.n_a + 1, qa), qn_b = prismrv_vk_vs_copy_program(k.n_b + 1, qb);
         uint32_t va;
         uint8_t *q;

         if (!qn_a || !qn_b)
            FAIL(-ENOTSUP, "state list dword count beyond what the copy programs cover (32 dwords)");
         prismrv_vk_vs_end(qe);
         if (!prismrv_vk_vs_clear(qc) || !prismrv_vk_vs_epi_pair(qp))
            FAIL(-EFAULT, "internal vertex program cannot be encoded");

#define PLACE_V(src, bytes, handle)                                                                         \
         do {                                                                                               \
            if (!(q = ALLOC(PRISMRV_VK_ARENA_VCODE, bytes, 8, va)))                                         \
               FAIL(-ENOSPC, "vertex code arena full");                                                     \
            memcpy(q, src, bytes);                                                                          \
            if (!prismrv_vk_code_handle(PRISMRV_VK_VCODE_HEAP_BASE, va - vb, PRISMRV_VK_HANDLE_VERTEX, &(handle)))\
               FAIL(-EFAULT, "vertex code address cannot be encoded as a handle");                          \
         } while (0)
         PLACE_V(qe, sizeof(qe), h_end);
         PLACE_V(qc, sizeof(qc), h_clear);
         PLACE_V(qp, sizeof(qp), h_pair);
         PLACE_V(qa, qn_a * 8, h_la);
         PLACE_V(qb, qn_b * 8, h_lb);
         if (in->vs_code) {
            if (!in->vs_code_size || (in->vs_code_size & 7))
               FAIL(-EINVAL, "vs_code_size must be a multiple of 8");
            if (!(q = ALLOC(PRISMRV_VK_ARENA_VCODE, in->vs_code_size, 8, va)))
               FAIL(-ENOSPC, "vertex code arena full");
            memcpy(q, in->vs_code, in->vs_code_size);
            if (!prismrv_vk_code_handle(PRISMRV_VK_VCODE_HEAP_BASE, va - vb, PRISMRV_VK_HANDLE_VERTEX, &h_vs))
               FAIL(-EFAULT, "vertex code address cannot be encoded as a handle");
            vs_wired = true;
         }
#undef PLACE_V
      }

      len = prismrv_vk_desc_state_list_h(task_a, blk_a_va, k.n_a, h_la, o);
      if (!len) FAIL(-ENOTSUP, "state list A: invalid task or empty list");
      if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, len * 4, 16, a_va))) FAIL(-ENOSPC, "vertex PDS arena full");
      memcpy(p, o, len * 4);

      len = prismrv_vk_desc_state_list_h(task_b, blk_b_va, k.n_b, h_lb, o);
      if (!len) FAIL(-ENOTSUP, "state list B: invalid task or empty list");
      if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, len * 4, 16, b_va))) FAIL(-ENOSPC, "vertex PDS arena full");
      memcpy(p, o, len * 4);

      len = prismrv_vk_desc_scissor(sc_va, o);
      o[4] = h_clear;
      if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, len * 4, 16, scd_va))) FAIL(-ENOSPC, "vertex PDS arena full");
      memcpy(p, o, len * 4);

      {
         uint32_t av[5];
         memcpy(av, in->access_var, sizeof(av));
         av[1] = h_end;                      /* the access object's ctl (dw4) */
         len = prismrv_vk_desc_access(ac_va, av, o);
      }
      if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, len * 4, 16, acd_va))) FAIL(-ENOSPC, "vertex PDS arena full");
      memcpy(p, o, len * 4);

      if (in->n_attrs == 2) {
         const uint32_t a0[3] = { in->attr_va, in->attr_dwords_m1, in->attr_stride };
         const uint32_t a1[3] = { in->attr1_va, in->attr1_dwords_m1, in->attr1_stride };
         len = prismrv_vk_desc_vprog2(a0, a1, h_vs, o);
      } else {
         len = prismrv_vk_desc_vprog1(in->attr_va, in->attr_dwords_m1, in->attr_stride, h_vs, o);
      }
      if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, len * 4, 16, vp_va))) FAIL(-ENOSPC, "vertex PDS arena full");
      memcpy(p, o, len * 4);

      len = prismrv_vk_desc_epilogue_hdrless(in->epi_hdrless_dw3, o);
      o[0] = h_end;
      if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, len * 4, 16, e0_va))) FAIL(-ENOSPC, "vertex PDS arena full");
      memcpy(p, o, len * 4);

      /* the three 0x1a02{4,6,8}201 records share ONE object in every capture */
      len = prismrv_vk_desc_epilogue_pair(in->epi_pair_var, o);
      o[8] = h_pair;
      if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, len * 4, 16, ep_va))) FAIL(-ENOSPC, "vertex PDS arena full");
      memcpy(p, o, len * 4);

      len = prismrv_vk_desc_epilogue_out(in->epi_out_var, o);
      o[8] = h_pair;
      if (!(p = ALLOC(PRISMRV_VK_ARENA_PDS_V, len * 4, 16, eo_va))) FAIL(-ENOSPC, "vertex PDS arena full");
      memcpy(p, o, len * 4);
   }

   /* 5. the TA stream, pointing at exactly where the objects landed */
   memset(&sp, 0, sizeof(sp));
   sp.stencil = gl.stencil;
   sp.varying = in->varying;
   sp.n_attrs = in->n_attrs;
   sp.index_count = in->index_count;
   sp.clear_quad_va = in->clear_quad_va;
   if (!sp.clear_quad_va) {   /* generate the clear triangle's index data (u16 0,1,2 padded to 8 bytes) */
      uint32_t cqi[PRISMRV_VK_CLEAR_INDEX_DWORDS];
      uint8_t *ip = ALLOC(PRISMRV_VK_ARENA_DATA, 8, 8, sp.clear_quad_va);
      if (!ip)
         FAIL(-ENOSPC, "data arena full");
      prismrv_vk_build_clear_quad_indices(cqi);
      memcpy(ip, cqi, sizeof(cqi));
   }
   sp.index_va = in->index_va;
   sp.lines = in->lines;
   if (in->n_extra_draws > PRISMRV_VK_MAX_EXTRA_DRAWS)
      FAIL(-EINVAL, "too many extra draws");
   sp.n_extra = in->n_extra_draws;
   for (unsigned k = 0; k < in->n_extra_draws; k++) {   /* same primitive class: no state-list-A re-emit */
      sp.extra[k].lines = in->lines;
      sp.extra[k].index_count = in->extra_draw[k].index_count;
      sp.extra[k].index_va = in->extra_draw[k].index_va;
   }
   sp.full = gl.vx == 0 && gl.vy == 0 && gl.vw == (int32_t)gl.width && gl.vh == (int32_t)gl.height;   /* same rule as `full` above */
   sp.desc_va[PRISMRV_VK_DESC_STATE_A] = a_va;
   sp.desc_va[PRISMRV_VK_DESC_SCISSOR] = scd_va;
   sp.desc_va[PRISMRV_VK_DESC_STATE_B] = b_va;
   sp.desc_va[PRISMRV_VK_DESC_ACCESS] = acd_va;
   sp.desc_va[PRISMRV_VK_DESC_VPROG] = vp_va;
   sp.desc_va[PRISMRV_VK_DESC_EPILOGUE0 + 0] = e0_va;
   sp.desc_va[PRISMRV_VK_DESC_EPILOGUE0 + 1] = ep_va;
   sp.desc_va[PRISMRV_VK_DESC_EPILOGUE0 + 2] = ep_va;
   sp.desc_va[PRISMRV_VK_DESC_EPILOGUE0 + 3] = ep_va;
   sp.desc_va[PRISMRV_VK_DESC_EPILOGUE0 + 4] = eo_va;
   n = prismrv_vk_stream_build(&sp, w, PRISMRV_VK_STREAM_MAX_DWORDS);
   if (!n)
      FAIL(-ENOTSUP, "stream parameters not representable");
   memcpy(stream_map, w, n * 4);

   /* 5b. HW objects, when the caller handed over their mappings */
   hw_written = in->hwobj && in->hw_pb_map && in->hw_sync_map && in->hw_rt_map && in->hw_render_details_map;
   if (hw_written) {
      if (in->hw.rtdata != in->hw.rtdataset + PRISMRV_VK_RTDATA_OFFSET || in->hwobj->rtdataset_va != in->hw.rtdataset)
         FAIL(-EINVAL, "rtdata must sit at rtdataset + 0x64 and hwobj->rtdataset_va must equal hw.rtdataset");
      /* the rtdataset's dw6/dw25 equal sCommand.ui32Data[1] (the HWRC address) in all 119 captured kicks */
      struct prismrv_vk_hwobj ho = *in->hwobj;
      ho.rt_ctl = in->hwrc_va;
      prismrv_vk_build_hwpbdesc(&ho, in->hw_pb_map);
      prismrv_vk_build_syncinfo(&ho, in->hw_sync_map);
      prismrv_vk_build_rtdataset(&ho, in->hw_rt_map);
      memset(in->hw_render_details_map, 0, PRISMRV_VK_RENDER_DETAILS_BYTES);
      memcpy(in->hw_render_details_map, k.three_d, sizeof(k.three_d));
      prismrv_vk_build_render_details_tail(&ho, in->hw_render_details_map);
   }

   /* 6. CCB entry into the next ring slot */
   slot = c->ring_next % PRISMRV_VK_RING_ENTRIES;
   prismrv_vk_build_entry(&k, &in->hw, entry);
   memcpy(c->arena[PRISMRV_VK_ARENA_CCB].map + (size_t)slot * PRISMRV_VK_ENTRY_BYTES, entry, sizeof(entry));

   /* 7. submit: every BO the GPU touches */
   for (unsigned i = 0; i < PRISMRV_VK_ARENA_COUNT; i++)
      if (i != PRISMRV_VK_ARENA_CCB)
         bos[nb++] = c->arena[i].handle;
   for (unsigned i = 0; i < in->n_extra_bos; i++)
      bos[nb++] = in->extra_bos[i];
   {
      struct drm_prismrv_submit_vendor s;
      struct prismrv_vk_submit_args sa = {
         .ccb_handle = c->arena[PRISMRV_VK_ARENA_CCB].handle, .entry_offset = slot * PRISMRV_VK_ENTRY_BYTES,
         .hwrc_va = in->hwrc_va, .first_kick = c->first_kick, .last_in_scene = true, .bo_handles = bos, .num_bos = nb,
      };
      int ret;

      if (!prismrv_vk_fill_submit(&s, &sa))
         FAIL(-EINVAL, "submit arguments not representable");
      ret = c->ops.submit(c->ops.user, &s);
      if (ret)
         FAIL(ret, "vendor submit failed");
   }
   c->first_kick = false;
   c->ring_next++;

   res->slot = slot;
   res->code_va = code_va;
   res->binding_va = bind_va;
   res->bg_va = gl.pds_bg_va;
   res->bg2_va = gl.pds_bg2_va;
   res->arena2_va = gl.pds_arena2_va;
   res->stream_va = stream_va;
   res->stream_dwords = n;
   res->unwired = (hw_written ? 0 : PRISMRV_VK_UNWIRED_HW_OBJECT_CONTENTS) | PRISMRV_VK_UNWIRED_HWRC | (vs_wired ? 0 : PRISMRV_VK_UNWIRED_VS_CODE) |
                 (extrap_b ? PRISMRV_VK_UNWIRED_EXTRAPOLATED_LIST_B : 0);
   return 0;
#undef FAIL
}

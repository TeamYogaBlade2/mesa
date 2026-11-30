/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 *
 * Vendor-ABI kick emitter (the userspace half of DRM_PRISMRV_SUBMIT_VENDOR): the dwords of the
 * client-CCB header, the CMDTA TA block, the 3D register block and the two ISP state lists, as a
 * function of GL state.  This is a C port of mainline-tools/ta_emit.py in the prismrv repository, whose
 * rules were verified against the capture sets (analysis/TA_KICK_EMITTER_SPEC.md); the golden test in
 * tests/prismrv_vendor_emit_test.c checks this port against that model.
 *
 * NOT covered (open in the spec, do not invent): the TA control-stream serialisation, shader (USSE)
 * binding (spec section 8 item 9), allocation-dependent words (device VAs, 3DREGISTERS dw25 ...),
 * CMDTA_SHARED (kernel side).  Words the model leaves to the caller are written as 0.
 */
#ifndef PRISMRV_VENDOR_EMIT_H
#define PRISMRV_VENDOR_EMIT_H

#include <stdbool.h>
#include <stdint.h>

enum prismrv_vk_func { /* 3-bit compare code shared by depth and stencil */
   PRISMRV_VK_NEVER, PRISMRV_VK_LESS, PRISMRV_VK_EQUAL, PRISMRV_VK_LEQUAL,
   PRISMRV_VK_GREATER, PRISMRV_VK_NOTEQUAL, PRISMRV_VK_GEQUAL, PRISMRV_VK_ALWAYS,
};
enum prismrv_vk_stencil_op {
   PRISMRV_VK_SOP_KEEP, PRISMRV_VK_SOP_ZERO, PRISMRV_VK_SOP_REPLACE,
   PRISMRV_VK_SOP_INCR, PRISMRV_VK_SOP_DECR, PRISMRV_VK_SOP_INVERT,
};
enum prismrv_vk_cull { PRISMRV_VK_CULL_NONE, PRISMRV_VK_CULL_FRONT, PRISMRV_VK_CULL_BACK };

#define PRISMRV_VK_DW25_DEFAULT 0x0280640eu

struct prismrv_vk_state {
   uint32_t width, height;            /* render target */
   bool depth, stencil;               /* attachments present */
   int32_t vx, vy, vw, vh;            /* viewport; (0,0,width,height) is the "full" form */
   double depth_near, depth_far;
   uint8_t depth_func;                /* enum prismrv_vk_func */
   bool depth_write;
   int8_t depth_test;                 /* -1: derive (func != ALWAYS || !depth_write), 0, 1 */
   bool blend, lines;
   uint8_t cull;                      /* enum prismrv_vk_cull */
   bool color_mask[4];                /* r, g, b, a write enables */
   bool stencil_test;                 /* only meaningful with a stencil attachment */
   uint8_t stencil_ref;
   uint8_t st_func, st_sfail, st_zfail, st_zpass; /* enum prismrv_vk_func / _stencil_op */
   uint8_t st_write_mask, st_compare_mask;
   /*
    * 3DREGISTERS dw25 (register 0x4bc): `0x02806400 | low byte` in every capture, the low byte (0x0e 0x0f 0x1b 0x1c 0x1e) following the capture session
    * (analysis/ZLS_AUX_WORDS.md).  0 = the most common value, 0x0280640e.  The Python model does not model it, so the golden test skips it.
    */
   uint32_t dw25;                     /* 0 = PRISMRV_VK_DW25_DEFAULT */
   bool has_aux19, has_aux21;         /* explicit values for dw19 = dw20 / dw21 = dw22 (the derived ones apply otherwise) */
   uint32_t aux19, aux21;
   uint32_t stream_va;                /* device VA of the TA control stream (caller's allocation) */
   uint32_t render_details_va;        /* device VA of HWRENDERDETAILS (caller's allocation) */
   /*
    * Pixel-PDS heap (heap 6) objects the kick refers to, as device VAs (0 = the value of the captured process, kept so the
    * golden test still reproduces the captures).  Measured over 119 captured kicks (analysis/FRAGMENT_BINDING_REF.md):
    *   pds_bg_va  : 16-byte aligned object [desc][0][0][0][070001a5][af000000]; referenced as (va >> 4) by CCB header dw2 and
    *                ISP state list A (dw3, dw4 with a stencil attachment)
    *   pds_bg2_va : the larger object that list A dw5 (dw6 with stencil) refers to as (va >> 4)
    *   pds_fs_va  : the DRAW's fragment-shader binding object; ISP state list B dw5 (dw6 with a stencil record) = va >> 4.
    *                This is the only one of the three that follows the fragment shader.
    *   pds_arena2_va : base of the second heap-6 arena, written raw (not >> 4) into 3DREGISTERS dw30
    */
   uint32_t pds_bg_va, pds_bg2_va, pds_fs_va, pds_arena2_va;
   /*
    * Resource addresses the captures show as constants only because the vendor's process lays its memory out the same way every
    * time (0 = the captured value, so the golden tests still reproduce the captures; analysis/GALLIUM_FRAME_RESOURCES.md):
    *   rt_va    3DREGISTERS dw0  (0x10128000)  colour render target          depth_va  dw2 (0x10100000) depth/stencil surface
    *   ta8_va   dw8  (0xd000c000)  heap 1 block, = the render target data's first TA block (rtdata h1a)
    *   ta17_va  dw17 (0xd000a000)  heap 1 block, = the render target dataset's first TA block (rtdataset h1a)
    *   ccb3_va  CCB header dw3 (0x1001e000) an address inside a zero default-window buffer of at least 0x80004 bytes
    */
   uint32_t rt_va, depth_va, ta8_va, ta17_va, ccb3_va;
};

struct prismrv_vk_kick {
   uint32_t ccb[0x14];                /* client CCB header, 0x50 bytes (dwords the model does not set are 0) */
   uint32_t ta[18];                   /* CMDTA TA block, registers 0x204..0x250 */
   uint32_t three_d[59];              /* HWRENDERDETAILS 3DREGISTERS */
   uint32_t list_a[12];  unsigned n_a; /* ISP state list A: 11 dwords, 12 with a stencil attachment */
   uint32_t list_b[20];  unsigned n_b; /* ISP state list B: 17 / 19 dwords (+1 stencil record) */
};

void prismrv_vk_emit(const struct prismrv_vk_state *s, struct prismrv_vk_kick *out);

#endif

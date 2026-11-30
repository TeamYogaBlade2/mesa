# Copyright 2026 PrismRV project
# SPDX-License-Identifier: MIT

files_prismrv = files(
  'prismrv_batch.c',
  'prismrv_chipinfo.c',
  'prismrv_context.c',
  'prismrv_drmif.c',
  'prismrv_fence.c',
  'prismrv_program.c',
  'prismrv_usse_encode.c',
  'prismrv_usse_encode_vec.c',
  'prismrv_usse_nir.c',
  'prismrv_resource.c',
  'prismrv_screen.c',
  'prismrv_vendor_cfg.c',
  'prismrv_vendor_ctx.c',
  'prismrv_vendor_desc.c',
  'prismrv_vendor_emit.c',
  'prismrv_vendor_gl.c',
  'prismrv_vendor_probe.c',
  'prismrv_vendor_gl_pipe.c',
  'prismrv_vendor_kick.c',
  'prismrv_vendor_stream.c',
  'prismrv_vendor_submit.c',
)

prismrv_c_args = []
prismrv_includes = [
  inc_include,
  inc_src,
  inc_gallium,
  inc_gallium_aux,
  inc_gallium_winsys,
  # local drm-uapi/ holds prismrv_drm.h until it lands in libdrm
  include_directories('.'),
]

libprismrv = static_library(
  'prismrv',
  [files_prismrv],
  c_args : prismrv_c_args,
  include_directories : prismrv_includes,
  dependencies : [dep_libdrm, idep_mesautil, idep_nir],
)

if with_tools.contains('drm-shim')
  subdir('drm-shim')
endif

if with_tests
  subdir('tests')
endif

# Compose the driver and its winsys explicitly (winsys_prismrv is defined
# by winsys/prismrv/drm/meson.build); the final target links this.
driver_prismrv = declare_dependency(
  compile_args : ['-DGALLIUM_PRISMRV'],
  link_with : [libprismrv, libprismrvwinsys],
)

if with_tests
  prismrv_nir_test = executable(
    'prismrv_nir_test',
    ['prismrv_test_nir.c', 'prismrv_program.c', 'prismrv_usse_nir.c',
     'prismrv_usse_encode.c', 'prismrv_usse_encode_vec.c'],
    include_directories : prismrv_includes,
    dependencies : [idep_nir, idep_mesautil],
  )
  test('prismrv-nir', prismrv_nir_test)
endif

# DRI target integration (enabled once the driver passes a full meson
# build; see the note in docs/prismrv):
#
# In src/gallium/auxiliary/target-helpers/drm_helper.h:
#   #include "prismrv/drm/prismrv_drm_public.h"
#   DEFINE_LOADER_DRM_ENTRYPOINT(prismrv)
#
# In src/gallium/meson.build:
#   gallium_drivers += [driver_prismrv]   # via driver_lima-style dep
#
# The kernel uAPI header lives in the linux tree at
# include/uapi/drm/prismrv_drm.h; the local copy under drm-uapi/ must be
# kept in sync until it is upstreamed to libdrm.

# Hardware probe (analysis/HW_PROBE_RUNBOOK.md): a stand-alone tool that runs the experiments on a real device
prismrv_probe = executable(
  'prismrv_probe',
  ['tools/prismrv_probe.c', 'prismrv_drmif.c', 'prismrv_vendor_probe.c', 'prismrv_vendor_gl.c', 'prismrv_vendor_cfg.c', 'prismrv_vendor_res.c',
   'prismrv_vendor_ctx.c', 'prismrv_vendor_desc.c', 'prismrv_vendor_emit.c', 'prismrv_vendor_kick.c', 'prismrv_vendor_stream.c',
   'prismrv_vendor_submit.c', 'prismrv_usse_encode.c', 'prismrv_usse_encode_vec.c'],
  c_args: ['-Wall', '-Wextra'],
  include_directories : prismrv_includes,
  dependencies: [dep_libdrm],
  install: true,
)

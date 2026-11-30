# Copyright 2026 PrismRV project
# SPDX-License-Identifier: MIT
#
# End-to-end smoke test: runs the real Gallium prismrv driver through
# EGL/surfaceless against the drm-shim backend.  Requires the EGL
# libraries built by this same meson project, so it is only wired up
# when EGL is enabled (see the with_egl guard in CI).

libprismrv_smoke = executable(
  'prismrv_smoke',
  'prismrv_smoke.c',
  include_directories: [inc_include, inc_src],
  dependencies: [
    dep_thread, idep_mesautil,
    dependency('egl'),
    dependency('glesv2'),
  ],
  link_args: ['-L' + join_paths(meson.current_build_dir(), '../../../egl')],
  build_by_default: false,
)

prismrv_usse_encode_test = executable(
  'prismrv_usse_encode_test',
  ['prismrv_usse_encode_test.c', '../prismrv_usse_encode.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-usse-encode', prismrv_usse_encode_test, suite: ['prismrv'])

prismrv_usse_bitwise_test = executable(
  'prismrv_usse_bitwise_test',
  ['prismrv_usse_bitwise_test.c', '../prismrv_usse_encode.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-usse-bitwise', prismrv_usse_bitwise_test, suite: ['prismrv'])

prismrv_usse_branch_test = executable(
  'prismrv_usse_branch_test',
  ['prismrv_usse_branch_test.c', '../prismrv_usse_encode.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-usse-branch', prismrv_usse_branch_test, suite: ['prismrv'])

prismrv_usse_vec_test = executable(
  'prismrv_usse_vec_test',
  ['prismrv_usse_vec_test.c', '../prismrv_usse_encode_vec.c', '../prismrv_usse_encode.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-usse-vec', prismrv_usse_vec_test, suite: ['prismrv'])

prismrv_vendor_ctx_test = executable(
  'prismrv_vendor_ctx_test',
  ['prismrv_vendor_ctx_test.c', '../prismrv_vendor_ctx.c', '../prismrv_vendor_cfg.c', '../prismrv_vendor_desc.c', '../prismrv_vendor_emit.c',
   '../prismrv_vendor_kick.c', '../prismrv_vendor_stream.c', '../prismrv_vendor_submit.c', '../prismrv_usse_encode.c', '../prismrv_usse_encode_vec.c'],
  c_args: ['-Wall', '-Wextra'],
  dependencies: [dep_libdrm],
)
test('prismrv-vendor-ctx', prismrv_vendor_ctx_test, suite: ['prismrv'])

prismrv_vendor_desc_test = executable(
  'prismrv_vendor_desc_test',
  ['prismrv_vendor_desc_test.c', '../prismrv_vendor_desc.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-desc', prismrv_vendor_desc_test, suite: ['prismrv'])

prismrv_vendor_stream_test = executable(
  'prismrv_vendor_stream_test',
  ['prismrv_vendor_stream_test.c', '../prismrv_vendor_stream.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-stream', prismrv_vendor_stream_test, suite: ['prismrv'])

prismrv_vendor_pds_test = executable(
  'prismrv_vendor_pds_test',
  ['prismrv_vendor_pds_test.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-pds', prismrv_vendor_pds_test, suite: ['prismrv'])

prismrv_vendor_fsbind_test = executable(
  'prismrv_vendor_fsbind_test',
  ['prismrv_vendor_fsbind_test.c', '../prismrv_vendor_emit.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-fsbind', prismrv_vendor_fsbind_test, suite: ['prismrv'])

prismrv_vendor_hwobj_test = executable(
  'prismrv_vendor_hwobj_test',
  ['prismrv_vendor_hwobj_test.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-hwobj', prismrv_vendor_hwobj_test, suite: ['prismrv'])

prismrv_vendor_blocks_test = executable(
  'prismrv_vendor_blocks_test',
  ['prismrv_vendor_blocks_test.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-blocks', prismrv_vendor_blocks_test, suite: ['prismrv'])

prismrv_vendor_bgprog_test = executable(
  'prismrv_vendor_bgprog_test',
  ['prismrv_vendor_bgprog_test.c', '../prismrv_usse_encode.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-bgprog', prismrv_vendor_bgprog_test, suite: ['prismrv'])

prismrv_vendor_handles_test = executable(
  'prismrv_vendor_handles_test',
  ['prismrv_vendor_handles_test.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-handles', prismrv_vendor_handles_test, suite: ['prismrv'])

prismrv_vendor_vsprog_test = executable(
  'prismrv_vendor_vsprog_test',
  ['prismrv_vendor_vsprog_test.c', '../prismrv_usse_encode.c', '../prismrv_usse_encode_vec.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-vsprog', prismrv_vendor_vsprog_test, suite: ['prismrv'])

prismrv_vendor_res_test = executable(
  'prismrv_vendor_res_test',
  ['prismrv_vendor_res_test.c', '../prismrv_vendor_res.c', '../prismrv_vendor_ctx.c', '../prismrv_vendor_cfg.c', '../prismrv_vendor_desc.c', '../prismrv_vendor_emit.c',
   '../prismrv_vendor_kick.c', '../prismrv_vendor_stream.c', '../prismrv_vendor_submit.c', '../prismrv_usse_encode.c',
   '../prismrv_usse_encode_vec.c'],
  c_args: ['-Wall', '-Wextra'],
  dependencies: [dep_libdrm],
)
test('prismrv-vendor-res', prismrv_vendor_res_test, suite: ['prismrv'])

prismrv_vendor_gl_test = executable(
  'prismrv_vendor_gl_test',
  ['prismrv_vendor_gl_test.c', '../prismrv_vendor_gl.c', '../prismrv_vendor_res.c', '../prismrv_vendor_ctx.c', '../prismrv_vendor_cfg.c', '../prismrv_vendor_desc.c',
   '../prismrv_vendor_emit.c', '../prismrv_vendor_kick.c', '../prismrv_vendor_stream.c', '../prismrv_vendor_submit.c',
   '../prismrv_usse_encode.c', '../prismrv_usse_encode_vec.c'],
  c_args: ['-Wall', '-Wextra'],
  dependencies: [dep_libdrm],
)
test('prismrv-vendor-gl', prismrv_vendor_gl_test, suite: ['prismrv'])

prismrv_vendor_entry_test = executable(
  'prismrv_vendor_entry_test',
  ['prismrv_vendor_entry_test.c', '../prismrv_vendor_kick.c', '../prismrv_vendor_emit.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-entry', prismrv_vendor_entry_test, suite: ['prismrv'])

prismrv_vendor_submit_test = executable(
  'prismrv_vendor_submit_test',
  ['prismrv_vendor_submit_test.c', '../prismrv_vendor_submit.c', '../prismrv_vendor_kick.c', '../prismrv_vendor_emit.c'],
  c_args: ['-Wall', '-Wextra'],
  dependencies: [dep_libdrm],
)
test('prismrv-vendor-submit', prismrv_vendor_submit_test, suite: ['prismrv'])

prismrv_vendor_emit_test = executable(
  'prismrv_vendor_emit_test',
  ['prismrv_vendor_emit_test.c', '../prismrv_vendor_emit.c'],
  c_args: ['-Wall', '-Wextra'],
)
test('prismrv-vendor-emit', prismrv_vendor_emit_test, suite: ['prismrv'])

libprismrv_fdleak = executable(
  'prismrv_fdleak',
  'prismrv_fdleak.c',
  include_directories: [inc_include, inc_src],
  dependencies: [dependency('egl'), dependency('glesv2')],
  link_args: ['-L' + join_paths(meson.current_build_dir(), '../../../egl')],
  build_by_default: false,
)

if with_egl
  test('prismrv-smoke', libprismrv_smoke,
    env: [
      'LD_PRELOAD=' + libprismrv_noop_drm_shim.full_path(),
      # Use the EGL/gallium just built, not the system Mesa: without
      # these the loader silently falls back to llvmpipe and the test
      # never touches this driver (the tests now check GL_RENDERER).
      '__EGL_VENDOR_LIBRARY_FILENAMES=' + meson.project_build_root() /
         'src/egl/devenv_glvnd_egl.json',
      'LD_LIBRARY_PATH=' + ':'.join([
         meson.project_build_root() / 'src/gallium/targets/dri',
         meson.project_build_root() / 'src/egl',
         meson.project_build_root() / 'src/gallium/drivers/prismrv/drm-shim',
      ]),
      'DRM_SHIM_DEBUG=1',
      'EGL_PLATFORM=surfaceless',
      'MESA_LOADER_DRIVER_OVERRIDE=prismrv',
    ],
    suite: ['prismrv'],
  )

  libprismrv_lifecycle = executable(
    'prismrv_lifecycle',
    'prismrv_lifecycle.c',
    include_directories: [inc_include, inc_src],
    dependencies: [
      dep_thread, idep_mesautil,
      dependency('egl'),
      dependency('glesv2'),
    ],
    build_by_default: false,
  )

  test('prismrv-lifecycle', libprismrv_lifecycle,
    env: [
      'LD_PRELOAD=' + libprismrv_noop_drm_shim.full_path(),
      # Use the EGL/gallium just built, not the system Mesa: without
      # these the loader silently falls back to llvmpipe and the test
      # never touches this driver (the tests now check GL_RENDERER).
      '__EGL_VENDOR_LIBRARY_FILENAMES=' + meson.project_build_root() /
         'src/egl/devenv_glvnd_egl.json',
      'LD_LIBRARY_PATH=' + ':'.join([
         meson.project_build_root() / 'src/gallium/targets/dri',
         meson.project_build_root() / 'src/egl',
         meson.project_build_root() / 'src/gallium/drivers/prismrv/drm-shim',
      ]),
      'EGL_PLATFORM=surfaceless',
      'MESA_LOADER_DRIVER_OVERRIDE=prismrv',
      'MESA_DEBUG=1',
    ],
    timeout: 120,
    suite: ['prismrv'],
  )

  # a screen's file descriptor used to be dup()ed twice, so the screen cache
  # never dropped its entry and every display create/destroy leaked one fd
  test('prismrv-fdleak', libprismrv_fdleak,
    env: [
      'LD_PRELOAD=' + libprismrv_noop_drm_shim.full_path(),
      '__EGL_VENDOR_LIBRARY_FILENAMES=' + meson.project_build_root() /
         'src/egl/devenv_glvnd_egl.json',
      'LD_LIBRARY_PATH=' + ':'.join([
         meson.project_build_root() / 'src/gallium/targets/dri',
         meson.project_build_root() / 'src/egl',
         meson.project_build_root() / 'src/gallium/drivers/prismrv/drm-shim',
      ]),
      'EGL_PLATFORM=surfaceless',
      'MESA_LOADER_DRIVER_OVERRIDE=prismrv',
    ],
    timeout: 60,
    suite: ['prismrv'],
  )
endif

prismrv_vendor_cfg_test = executable(
  'prismrv_vendor_cfg_test',
  ['prismrv_vendor_cfg_test.c', '../prismrv_vendor_cfg.c'],
  c_args: ['-Wall', '-Wextra'],
  dependencies: [dep_libdrm],
)
test('prismrv-vendor-cfg', prismrv_vendor_cfg_test, suite: ['prismrv'])

prismrv_vendor_probe_test = executable(
  'prismrv_vendor_probe_test',
  ['prismrv_vendor_probe_test.c', '../prismrv_vendor_probe.c', '../prismrv_vendor_gl.c', '../prismrv_vendor_cfg.c', '../prismrv_vendor_res.c',
   '../prismrv_vendor_ctx.c', '../prismrv_vendor_desc.c', '../prismrv_vendor_emit.c', '../prismrv_vendor_kick.c', '../prismrv_vendor_stream.c',
   '../prismrv_vendor_submit.c', '../prismrv_usse_encode.c', '../prismrv_usse_encode_vec.c'],
  c_args: ['-Wall', '-Wextra'],
  dependencies: [dep_libdrm],
)
test('prismrv-vendor-probe', prismrv_vendor_probe_test, args: ['0'], suite: ['prismrv'])
test('prismrv-vendor-probe-alt', prismrv_vendor_probe_test, args: ['1'], suite: ['prismrv'])

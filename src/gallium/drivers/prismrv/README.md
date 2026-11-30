# PrismRV Gallium driver (PowerVR SGX 5xx)

Initial gallium driver for Imagination PowerVR SGX cores, currently
targeting the SGX544 in the MediaTek MT6589 through the prismrv DRM
kernel driver (drivers/gpu/drm/prismrv in the linux tree).

## Multi-core design

`prismrv_chipinfo.c` holds a per-core feature table (SGX530/540/544
today). The kernel exposes `EUR_CR_CORE_ID` and `EUR_CR_CORE_REVISION`
via `PRISMRV_PARAM_CORE_ID` / `PRISMRV_PARAM_CORE_REVISION`; the screen
selects a table row at create time,
so adding another variant is one table entry.

## Command ABI: read this first

The kernel reports its command ABI through `PRISMRV_PARAM_CMD_ABI`:

* `PRISMRV_CMD_ABI_VENDOR_TA` (2, **the default**): the kernel boots the **unmodified vendor uKernel** (it patches the
  0xDEADBEEF immediates itself, `prismrv_ukpatch.c`).  The only way to render is the vendor TA kick
  (`prismrv_vendor_*.c` -> `DRM_PRISMRV_SUBMIT_VENDOR`).  The driver emits **no** STREAM_V1 text/native stream and does not even
  build the V1 text program for shaders; shaders are compiled to native USSE words only.  The vendor frame needs the HW render
  context is created by the kernel (UAPI v7 `DRM_PRISMRV_HWRC_CREATE`, the port of the vendor `SGXRegisterHWRenderContextKM`:
  0x54 bytes in the kernel-data heap, the kernel patches the PD address in at +0x08).  The image is zero-filled: what the
  uKernel is known to read on the kick path needs nothing else (analysis/agents/r0-owner.md).  `PRISMRV_VENDOR_HWRC=<hex>`
  still overrides it with an address the caller built.  Without a vendor context draws are dropped with a message - they are
  never sent as STREAM_V1, which the stock uKernel would misread.
* `PRISMRV_CMD_ABI_STREAM_V1` (1): only for a custom uKernel / the PrismRV emulator / drm-shim tests (kernel module
  `legacy_stream=1`).  This is the old documented stream at the top of `prismrv_context.c`.

User-pointer vertex arrays and user/u8/u32 index data are copied into temporary BOs in the general heap (held until the frame is
submitted); `index_bias != 0` and indices above 65535 are refused.  This upload path has not been run.

Fixed-function state carried by the vendor frame (the emitter's measured ISP words, `prismrv_vendor_emit.c`): a Z16 depth surface with
depth test / function / write mask, back/front face culling (default counter-clockwise front face only), colour write mask, a viewport
rectangle and depth range inside the target, GL_LINES.  Refused with a message instead of being ignored: stencil surfaces and stencil test
(no captured kick holds a stencil surface address), alpha test, blending, a scissor that does not cover the target, clockwise-front culling,
viewports outside the target, depth ranges outside [0,1], textures, shader uniforms.  Several draws per frame (up to 4) are carried as one TA stream when every draw has the same state (only the index range may differ; measured on
variants2/cfg7) and the same primitive class; GL_TRIANGLES / GL_LINES index counts are rounded like the vendor UMD does (3*floor(N/3), 2*floor(N/2); fewer
than one primitive emits nothing) and may reach 300 per draw (the measured sweep).  Different state, a class change (needs the unwired state-list-A re-emit
object) and more than four draws are refused.  Unverified on hardware:
the Z16 surface layout and the depth-clear value (the vendor frame's background object decides it).

Code-handle bases follow the stock UMD's measured pairs (analysis/CODE_BASE_COUPLING.md): vertex `0xfc000000 + 0x10`, pixel `0xf4000000 + 0x4f8 - 0x10 * low byte
of 3DREGISTERS dw25` (default dw25 `0x0280640e` -> `0x418`); `PRISMRV_VENDOR_3D_DW25`, `PRISMRV_VENDOR_PCODE_BIAS` and `PRISMRV_VENDOR_VCODE_BIAS` override.  The first
0x500 / 0x20 bytes of the pixel / vertex code arenas are reserved so that code is always addressable.

Hardware probe: `prismrv_probe` (meson target, tools/prismrv_probe.c) runs a matrix of experiments on a real device, judges each by the pixels it produced and writes one
JSON report; `mainline-tools/probe_analyze.py` (prismrv repository) turns it into decisions and a config file.  Every open parameter is a key read from the environment, else from
`PRISMRV_CONF` / `/etc/prismrv.conf` (`prismrv_vendor_cfg.c`): `PRISMRV_VENDOR_` + `HWRC`, `FS_DW3`, `3D_DW25`, `3D_DW19`, `3D_DW21`, `PCODE_BIAS`, `VCODE_BIAS`, `PB_END`, `PB_BASE`.
See analysis/HW_PROBE_RUNBOOK.md.  Needs the kernel's UAPI v8 (`DRM_PRISMRV_REG_READ`, hang / recovery counters, a register snapshot taken before every hang reset).

Known gaps of the vendor path (see the prismrv repository, `analysis/VENDOR_PATH_STATUS.md`): FS binding `dw3`
(placeholder 0x2fc0000f), unmeasured heap-1/10 contents, HWPBDESC fixed
0x80217800/0x80200000, the USE code base selection for pixel 0xf4000000 / vertex 0xfc000000.

## Security contract (render node)

The kernel treats every submit as hostile: it accepts only TA jobs,
snapshots and validates the command stream and the TA packets, restricts
shaders to the closed text subset the backend emits, and rejects any
address outside the listed BOs (see `PRISMRV_STREAM_MAX_BYTES` and the
STREAM_V1 contract in the UAPI header).  If the backend ever emits a new
mnemonic or packet, the kernel validator (`prismrv_stream.c`) must learn
it first.  `tests/run_stream_validate.sh <linux-tree> <dump>` checks this
against real Mesa output (dump with `PRISMRV_SHIM_STREAM_DUMP`).

`PIPE_BIND_DISPLAY_TARGET` is advertised for colour formats only so the
DRI frontend creates configs; there is no window-system presentation or
export path yet, so only surfaceless/pbuffer rendering is meaningful.

## Native USSE back end (work in progress)

`prismrv_usse_nir.[ch]` compiles NIR straight to **native SGX544 USSE
words** (not text) through the verified encoders: plain VMAD
(`prismrv_usse_encode.c`) and the vmul/vadd/vmin/vmax group + vmov
(`prismrv_usse_encode_vec.c`).  Every shader is compiled both ways in
`create_*_state`; the native result is kept in `prismrv_shader_state::native`
and printed with `PRISMRV_NATIVE_USSE_DUMP=1`.  It is not yet put in the
command stream (that needs the stock-uKernel program registration and TA kick
ABI).  Only what the encoders can express compiles: the float ALU set
(mov/fneg/fabs/fadd/fsub/fmul/fmin/fmax/ffma), the special functions
frcp/frsq/flog2/fexp2 (as vrcp/vrsq/vlog/vexp), vector construction and
I/O, uniforms and literal constants.  Control flow and texturing do have
no verified encoding yet and fail cleanly; everything outside the list
above is rejected at compile time rather than approximated.

(An earlier version of this file claimed rcp/rsq fail.  They do not -
`prismrv_usse_nir.c` emits `vrcp`/`vrsq` and `prismrv_nir_test` checks the
numbers against NIR's own constant folding.  Worth re-reading the emit
switch rather than such notes when checking coverage.)

The register ABI assumptions are listed in `prismrv_usse_nir.h`;
`prismrv_nir_test` checks the output against NIR's own constant folding.

## Known semantic gaps

* Sampler state (wrap, filter, mip filter) is carried in `SET_TEXTURE`
  but the PrismRV executor still samples nearest + clamp from level 0;
  mip chains are allocated but only level 0 is addressed.
* CPU access to a resource waits for the whole context's GPU work (no
  per-resource tracking), and the kernel does cache maintenance when a
  job retires; neither is exercised by the no-op drm-shim.

## Supported subset

Single-basic-block GLSL ES 1.00 style shaders (no branches, loops or
calls; float ALU mov/neg/add/sub/mul/fma/rcp/rsq; 2D nearest texturing in
the fragment stage; 4 vertex attributes, 4 vec4 uniforms, one varying).
Everything else fails shader compilation instead of being approximated.
`glClear` is a CPU clear; depth/stencil, MSAA, instancing and indirect
draws are not advertised.  Viewport/scissor/blend/depth/raster state is
emitted as opcodes 8-12 but has no effect until the executor implements
them.

## Build

Build with meson (from a Mesa checkout):

    meson setup build -Dgallium-drivers=prismrv -Dllvm=disabled \
      -Dvulkan-drivers=[] -Dglx=disabled -Dplatforms=[] -Degl=enabled \
      -Dgles2=enabled -Dtools=drm-shim -Dbuild-tests=true
    ninja -C build

Unit tests: `prismrv_nir_test` executes the generated USSE text on a tiny
interpreter and checks the numbers; `meson test --suite prismrv` runs the
EGL smoke/lifecycle tests on the drm-shim.

## Building the driver locally (meson is enough; no full Mesa build needed)

The driver, its winsys and its tests build on their own, which is fast enough to run
on every change and cheap enough to run on a tmpfs workspace:

    meson setup /tmp/mesabuild -Dgallium-drivers=prismrv -Dllvm=disabled \
      -Dvulkan-drivers=[] -Dglx=disabled -Dplatforms=[] -Degl=enabled \
      -Dgles2=enabled -Dtools=drm-shim -Dbuild-tests=true
    ninja -C /tmp/mesabuild -j2 \
      src/gallium/drivers/prismrv/libprismrv.a \
      src/gallium/drivers/prismrv/tests/prismrv_usse_encode_test \
      src/gallium/drivers/prismrv/tests/prismrv_usse_vec_test \
      src/gallium/drivers/prismrv/prismrv_nir_test

Measured: the library takes ~12 s at `-j2` and the three test binaries about 110 s
together on eight cores, with peak free memory unaffected. Naming the targets matters -
a bare `ninja` builds all of Mesa, which is where the resource cost would come from.

Then:

    ./src/gallium/drivers/prismrv/tests/prismrv_usse_encode_test   # 1559 vectors
    ./src/gallium/drivers/prismrv/tests/prismrv_usse_vec_test      # 400 + 400
    ./src/gallium/drivers/prismrv/prismrv_nir_test                 # 600 shaders

`prismrv_nir_test` is the strongest of the three: it compiles 600 shaders through the
NIR back end and compares 3600 output values against NIR's own constant folding. It had
never been run in this workspace before meson was available - the encoder tests are the
only ones that work without it.

meson needs the python `mako`, `pyyaml` and `packaging` modules. Only the *setup* needs
them, not the compiler itself.

## Checking the encoders without meson

The two encoder golden tests are self-contained - each needs only
`prismrv_usse_encode.c` / `prismrv_usse_encode_vec.c` and a C compiler, so
they can be built and run in a tree that has no meson (which is the normal
state of this workspace):

    cd src/gallium/drivers/prismrv/tests
    clang -O1 -o /tmp/enc prismrv_usse_encode_test.c ../prismrv_usse_encode.c
    /tmp/enc                      # 1559 golden vectors
    clang -O1 -o /tmp/vec prismrv_usse_vec_test.c \
          ../prismrv_usse_encode.c ../prismrv_usse_encode_vec.c
    /tmp/vec                      # 400 vec2 + 400 vmov vectors

Both print `PASS` and a vector count.  Run these after touching either
encoder; they catch a wrong bit position immediately, which is the class of
bug that otherwise shows up as a shader computing garbage on hardware.

`tests/run_stream_validate.sh` needs the kernel-side validator
(`drivers/gpu/drm/prismrv/prismrv_stream.c` from the linux tree) and cannot
run here - that driver lives on a branch this workspace does not check out.


`drm-uapi/prismrv_drm.h` is a copy of the kernel uAPI header; keep it in
sync with `include/uapi/drm/prismrv_drm.h` in the linux tree.

## CI notes

Actions was disabled on this repository for a while - `gh workflow run` returned
`HTTP 422: Actions has been disabled for this repository`, and fourteen commits landed
with no run at all. It has since been re-enabled by the repo owner; if that happens
again, `gh run list` showing nothing for your SHA (rather than a red run) is the signal.

With Actions working, `meson-build` and `syntax-only` both pass on `d3e41f4`. Getting
there needed two real fixes, both of which had been hiding behind the fact that the
relevant steps never ran:

1. `run_stream_validate.sh` could not build its validator at all - `prismrv_drm.h`
   includes `"drm.h"` and the include path lacked Mesa's `include/drm-uapi`.
2. `prismrv_test_nir.c` wrote its shader dump in a layout `stream_validate_test.c`
   cannot read, so the grammar check rejected the first opcode of every program.

Both are fixed and the check now reports `validated 600 Mesa stream(s)`.

`.github/workflows/prismrv.yml` has two jobs: a full `meson-build` and a
`syntax-only` pass. The build job's last step checks this driver's emitted command
stream against the kernel validator, which means it has to fetch
`TeamYogaBlade2/linux` at the revision pinned in `tests/LINUX_VALIDATOR_REV`:

    token: ${{ secrets.LINUX_REPO_TOKEN || github.token }}

Observed on `64e66818`: `push` passes, `pull_request` fails, and the failure lands on
exactly that step. **That is not a general rule** - `a78f67d3` passed on `pull_request`,
so "PRs always fail" would be the wrong reading. What it suggests is that the Linux
checkout step depends on something contextual (the secret, or the pinned revision being
reachable), and fails when that is not available rather than when the driver is wrong.

So before investigating the driver, check whether the same SHA passed on `push`:

    gh run list --limit 5 --repo TeamYogaBlade2/mesa \
        --json databaseId,conclusion,event,headSha \
        -q '.[] | "\(.databaseId) \(.conclusion) \(.event) \(.headSha[0:8])"'

Verifying the contract locally instead needs that same Linux revision, and this is worth
knowing before trying: the Linux checkout is a **partial clone with
`remote.origin.partialclonefilter=blob:none`**, so `git show <sha>:<path>`,
`git cat-file blob <sha>:<path>` and `git archive <sha>` all fetch the blob over the
network on demand. Measured here: over 90 s for one file, and a whole-tree `git archive`
timed out at 200 s. Do the extraction from a full clone, or run the check in CI.

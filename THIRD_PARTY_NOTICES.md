# Third-party notices

This project downloads [xboxrecomp](https://github.com/sp00nznet/xboxrecomp)
at a pinned revision and applies the public commits and project-local patches
pinned by [`tools/toolkit.py`](tools/toolkit.py) and documented in
[`docs/UPSTREAM.md`](docs/UPSTREAM.md). The framework and its contributions
are under the MIT license below. Its checkout also includes xemu-derived MCPX
APU components under LGPL-2.1-or-later; see the framework's `NOTICE`,
individual source headers, and `LICENSES` directory for the full notices and
license terms.

The source build also downloads two pinned public build dependencies into
`.deps`; neither checkout nor the compiler binaries are committed:

- [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) at
  `vulkan-sdk-1.4.363.0` / commit
  `6802bb4733b63ed5efd3adb308a6c885ef180ea1`. Its `LICENSE.md` identifies the
  project as Apache-2.0 OR MIT and links the applicable licence texts.
- [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler)
  release `v1.9.2609`, used at build time to produce the embedded SPIR-V
  shaders. The verified release archive includes `LICENCE-MIT.txt`,
  `LICENSE-LLVM.txt`, and `LICENSE-MS.txt`; those files remain alongside the
  extracted compiler in `.deps\dxc`.

The dependency installer verifies the Vulkan-Headers commit and tree, the DXC
archive SHA-256, and the required extracted compiler files before use. End
users do not need a Vulkan SDK, and the runtime loads the system Vulkan
loader supplied by the graphics driver.

This repository also vendors the MCPX DSP56300 interpreter from
[xemu v0.8.139](https://github.com/xemu-project/xemu/tree/v0.8.139/hw/xbox/mcpx/apu/dsp)
under `src/xemu_dsp`. Its interpreter sources are GPL-2.0-or-later, except
`dsp_dma.c`, `dsp_dma.h`, and `dsp_dma_regs.h`, whose source headers specify
LGPL-2.0-or-later. The local standalone shims and wrapper are described in
`src/xemu_dsp/NOTICE.md`. License texts are provided in:

- `LICENSES/GPL-2.0.txt`
- `LICENSES/LGPL-2.0.txt`
- `LICENSES/LGPL-2.1.txt`

The GPL DSP is linked into the game executable. Consequently, a built
executable is distributed, if at all, under GPL-2.0-or-later as a combined
work. Modified LGPL components also carry their applicable source,
notice, and relinking obligations. This notice is an engineering summary,
not legal advice.

The GP/EP integration in `src/audio/recomp_apu_xdsp.c` adapts
bloodwake-recomp's standalone integration, which in turn derives from xemu
v0.8.139 `hw/xbox/mcpx/apu/dsp/gp_ep.c`. The authoritative xemu source is
LGPL-2.0-or-later, not GPL; the local file retains that license and the
original xemu copyright attribution. Blood Wake's MIT-licensed adaptation is
credited here, and its license is reproduced below.

The build and audio integration were informed by
[bloodwake-recomp](https://github.com/minimalice92/bloodwake-recomp), whose
project-owned files are MIT-licensed. Its game-specific hooks and assets are
not included here. Its standalone xemu DSP build was used as the adaptation
reference; the corresponding GPL/LGPL xemu sources are included under their
own terms above rather than under Blood Wake's MIT license.

Generic code adapted from bloodwake-recomp at commit
`e631edddfe56d22344e9f696923aeb6d78a9e7ba`, under its MIT license below:

- `src/profile.c`, from `src/bw_profile.c` (sampling profiler).
- `src/xemu_dsp/bw_dsp.c` and `.h`, from Blood Wake's standalone wrapper
  around xemu's GPL DSP interpreter. These wrapper files are distributed
  with the GPL-linked DSP target; xemu's own source headers remain
  authoritative for the vendored interpreter files.
- `src/gpu/d3d11_backend.c`, from the generic parts of `src/gpu/bw_d3d11.c`
  (surfaces, depth buffers, texture cache, state objects, vertex ring,
  vertex-program shaders, their verification readback, and stale texture-pitch
  normalization; later physical-resolution surface sizing, scaled scissor and
  readback integration also follow that backend). The GPU texture decoder in
  `src/gpu/texture_decode.c`
  follows the framework's swizzle and colour-conversion semantics; Blood
  Wake's `fast_texture` is prior art for bypassing per-texel CPU decoding.
- `src/gpu/render_scale.c` and `render_scale.h`, from the generic render-scale
  and surface-size portions of `src/gpu/bw_vfx.c`, and
  `src/gpu/render_scale_d3d11.c` and `render_scale_d3d11.h`, from the
  full-screen resolve portions of `src/gpu/bw_vfx_post.c` (bilinear seed, box
  downsample and Catmull-Rom upscale). The `resolve_*` entry points in
  `src/gpu/vulkan_base.hlsl` port the same bilinear and box passes to Vulkan,
  and `present_box_ps` and `present_catmull_ps` in
  `src/gpu/vulkan_present.hlsl` port the box and Catmull-Rom passes to the
  Vulkan presenter. Blood Wake-specific visual effects, hooks and assets are
  not used.
- `src/gpu/rc_hlsl.c` and `rc_hlsl.h`, from `src/gpu/bw_rc_hlsl.c` and `.h`
  (pixel shaders from register-combiner state).
- `src/gpu/vsh_hlsl.c` and `vsh_hlsl.h`, from `src/gpu/bw_vsh_hlsl.c` and `.h`
  (vertex shaders from NV2A vertex programs).
- `src/gpu/shader_cache.c`, whose persistent combiner pixel-shader caching
  design follows `src/gpu/bw_pscache.c`.
- In the local framework patches `0016-extended-render-backend.patch` and
  `0017-gpu-vertex-programs.patch`: the extended back-end interface (from
  `src/toolkit_patches/kernel/bw_backend_ext.h`) and the executor's GPU
  vertex-program hand-off and verification (from the carried
  `nv2a_pb_exec.c`).
- In `patches/xboxrecomp/0025-gpu-audit.patch`: generic bounded method and
  request accounting adapted from `src/gpu/bw_gpu_audit.c` and `.h`. The
  framework observer contains no Blood Wake-specific hooks or assets.

The D3D11 and Vulkan FSR 1 upscaling passes use `ffx_a.h` and `ffx_fsr1.h` from AMD's
[FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR)
release `v1.0.2` (commit `a21ffb8f6c13233ba336352bdff293894c706575`),
vendored unmodified under `src/fidelityfx_fsr`. They are MIT-licensed; the
licence text is below and in `LICENSES/MIT-FidelityFX-FSR.txt`, and
`src/fidelityfx_fsr/NOTICE.md` lists their hashes. Framework patch
`patches/xboxrecomp/0059-present-fsr1.patch` adds the same two unmodified
headers to the toolkit, at `src/video/fidelityfx_fsr`, for the presenter's
`RECOMP_PRESENT_FILTER=fsr1`. That patch also adds the licence text and a
notice entry to the toolkit's own `LICENSES/` and `NOTICE`.

## AMD FidelityFX Super Resolution 1 MIT license

Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

## bloodwake-recomp MIT license

MIT License

Copyright (c) 2026 the bloodwake-recomp contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## xboxrecomp MIT license

Copyright (c) 2026 sp00nz

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

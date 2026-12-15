# AMD FidelityFX Super Resolution 1 notice

This directory contains two unmodified headers from AMD's FidelityFX Super
Resolution 1.0.2 release:

https://github.com/GPUOpen-Effects/FidelityFX-FSR/tree/v1.0.2/ffx-fsr

Tag `v1.0.2`, commit `a21ffb8f6c13233ba336352bdff293894c706575`.

| File | SHA-256 |
| --- | --- |
| `ffx_a.h` | `f60e2722fcd13989523b9164d776ab382b3692791767f3bf8bb19967f763f3fb` |
| `ffx_fsr1.h` | `93c3922362ea7fc99cbcc698ca30c98de4f8c246d1fbb0b09e015ddef38ce3a5` |

`.gitattributes` marks both files `-text`, so the checkout keeps their
original bytes and the hashes above can be checked directly.

`src/gpu/render_scale_d3d11.c` includes them twice: as C with `A_CPU` for
the EASU and RCAS constant setup, and, embedded by the build into
`fsr1_sources.h`, as HLSL for the D3D11 EASU and RCAS pixel shaders.
`src/gpu/vulkan_present.c` includes them as C for the same constants, and
`src/gpu/vulkan_present.hlsl` includes them as HLSL, which
`tools/compile_vulkan_shaders.py` compiles to SPIR-V at build time with
DXC's `-HV 2018` (the headers' vector ternaries are not valid HLSL 2021).
Both tools refuse headers whose hashes differ from the table. Only the
32-bit (`FsrEasuF`, `FsrRcasF`) paths are used.

The headers' C path calls `exp2f` and expects the includer to include
`<math.h>`. Without it, C declares `exp2f` as returning `int`, so
`FsrRcasCon` writes a zero sharpness and RCAS stops sharpening. MSVC reports
this only as warning C4013, which is level 3, and the project builds at
`/W1`.

The headers are under the MIT license; its text is in
`LICENSES/MIT-FidelityFX-FSR.txt`.

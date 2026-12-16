# Development and tests

Developer validation commands and synthetic fixtures. These tests do not
require proprietary game data.

## Tests

```powershell
python -m pytest -q tests
```

The title's one-core guest-thread default, explicit override, and benchmark
option recording have a focused selection:

```powershell
python -m pytest -q tests\test_build.py tests\test_bench_performance.py
```

The RecompLauncher setup and play modes, the batch file's argument path, the
data folder, and the agreement between `recomplauncher.json` settings and the
launcher's choices have a focused selection. The batch tests need Windows:

```powershell
python -m pytest -q tests\test_build.py tests\test_launcher.py `
  -k "prepare or build_tools or visual_studio or stale or heartbeat or headless or recomplauncher or requested_log or data_folder or settings_follow"
```

The launcher's Vulkan choice (option mapping, per-renderer availability and
reasons, the `hardware_renderer` migration and the startup-failure report)
has its own selection:

```powershell
python -m pytest -q tests\test_launcher.py -k "vulkan or renderer or recomplauncher or window_controls"
```

To validate `recomplauncher.json` itself, check it against the published
schema at <https://recomplauncher.com/schema/recomplauncher.json> with any
JSON Schema (draft 7) validator.

Vulkan interval-counter parsing can be checked without game data:

```powershell
python -m pytest -q tests\test_bench.py::test_parse_runtime_diagnostics
```

The tests include a synthetic disc image and do not require game data. The
synthetic extraction test uses the installed toolkit's XISO reader.

The neutral frame comparator's whole-image, regional and four-connected
over-8/255 component accounting has focused coverage:

```powershell
python -m pytest -q tests\test_compare_frames.py
```

The asset-format readers in `tools\bfassets` (bundle safety, name hash,
BXSD schemas, and BXML descriptors with LZSS back-references, multiple
blocks and interleaved values) have synthetic coverage, including
truncated, trailing, and malformed inputs. So does the BXML encoder: one-
and multi-block round trips with and without compression, overlapping
back-references, extended counts and the header fields. The campaign-save
seeder (`tools\campaign_save.py`) is covered on synthetic campaign and save
documents: level order, completion bits, the computed, kept or zeroed header word,
the start zone and order number (first, later or kept zone; signed hashes), `--set`, the copied save layout and its refusals. The owned-disc check,
`python tools\assets.py verify` (add `--roundtrip` to re-encode every
descriptor), is described in
[ASSETFORMATS.md](./ASSETFORMATS.md#reproduce-the-observations).

```powershell
python -m pytest -q tests\test_assets.py tests\test_campaign_save.py
```

The Vulkan source build uses pinned Vulkan-Headers and DXC dependencies.
`build.py setup` installs both along with the framework; verify them without
network or modification with:

```powershell
python tools\dependencies.py --verify
```

The renderer startup, renderer-neutral surface/texture layout, and hardware
Vulkan fixtures are standalone native tests. The Vulkan case uses the
framework's synthetic conformance XBE and returns CTest-style code 77 when no
suitable Vulkan 1.3 device is available:

```powershell
cmake -S . -B build\smoke -G "Visual Studio 17 2022" -A x64 `
  "-DBRUTEFORCE_GEN_DIR=$PWD\tests\fixtures\generated"
cmake --build build\smoke --config Release --parallel 4 --target `
  bruteforce_renderer_startup_test bruteforce_surface_layout_test `
  bruteforce_texture_layout_test bruteforce_vulkan_test
& build\smoke\Release\bruteforce_renderer_startup_test.exe
& build\smoke\Release\bruteforce_surface_layout_test.exe
& build\smoke\Release\bruteforce_texture_layout_test.exe
$env:RECOMP_VULKAN_VALIDATION = "1"
& build\smoke\Release\bruteforce_vulkan_test.exe `
  "$PWD\.deps\xboxrecomp\tools\conformance\test.xbe"
Remove-Item Env:\RECOMP_VULKAN_VALIDATION
```

Use `RECOMP_VULKAN_DEVICE=<decimal-index>` to repeat the Vulkan fixture on
each installed adapter. Validation must report zero errors. The fixture
counts every error that reaches the debug messenger, including the loader's.
A stale implicit-layer registration in the Windows registry, such as an
uninstalled overlay whose manifest is gone, fails the run with
`loader_get_json: Failed to open JSON file`. `VK_LOADER_LAYERS_DISABLE`
does not stop that message (observed 2026-12-14). Point
`VK_IMPLICIT_LAYER_PATH` at an empty folder for the run instead: the loader
then skips every implicit layer, the stale one included. Add
`VK_LAYER_VALIDATE_SYNC=true` to enable synchronization validation as well;
the fixture passes with it on NVIDIA and AMD:

```powershell
$empty = New-Item -ItemType Directory -Force "$env:TEMP\no-implicit-layers"
$env:VK_IMPLICIT_LAYER_PATH = $empty.FullName
$env:VK_LAYER_VALIDATE_SYNC = "true"
$env:RECOMP_VULKAN_VALIDATION = "1"
& build\smoke\Release\bruteforce_vulkan_test.exe `
  "$PWD\.deps\xboxrecomp\tools\conformance\test.xbe"
Remove-Item Env:\RECOMP_VULKAN_VALIDATION, Env:\VK_LAYER_VALIDATE_SYNC, `
  Env:\VK_IMPLICIT_LAYER_PATH
```

These tests cover
transactional startup, injected loader/probe failures, clear/base draw,
CPU-transformed extended draw, a gathered-input NV2A vertex program, exact
vertex-output verification readback, whole-triangle rejection for non-finite
output, a two-stage register combiner, the default
texture-zero-times-diffuse combiner, cube-face selection, the explicit
non-aliased packed-depth fallback, exact texture reuse and source/palette
rewrites, depth/RGB565 readback, compatible full/self/subregion color aliases,
clean CPU-written tracked-surface preservation, upload before a later partial
clear, reported GPU-wins handling for a dirty guest/GPU conflict, and the
submission wait retained by a guest-coherent full clear,
timed pipeline creation with no new pipeline for repeated draws,
inclusive/exclusive window-clip unions, incomplete-axis passthrough, AA-scaled
inclusive bounds, unaffected clears, suppressed clipped-fragment depth writes,
and clipping on base, CPU-transformed extended and gathered GPU-VSH draws,
precise visibility on base and extended draws including AA normalization,
ordered asynchronous reporting including a forced pre-deadline no-submit
poll followed by exact aged completion,
invalid mip-option rejection, level-zero render-target mip fallback, forced
2D lower-level selection and rewrite invalidation, positive-X cube lower-level
selection, short-pitch rejection, and shutdown after callback-thread
quiescence. The fixture also enables the default-off native presenter,
creates a real Win32 Vulkan surface and FIFO swap chain, verifies exact-frame
native routing, three-slot READY-source coalescing, mandatory readback,
forced CPU routing, source-allowed clean guest-owned CPU fallback, resize
recreation, an exact borderless-fullscreen enter/restore transition, fitted
output size, exact composed center/bar pixels for native and both CPU routes,
fatal surface loss, explicit provider shutdown, and invalid
`RECOMP_VULKAN_PRESENT` rejection. Route statistics distinguish forced and
missing-source CPU frames and coalesced, forced and stale drops. It also rejects
invalid `RECOMP_PRESENT_VSYNC`, `RECOMP_PRESENT_FILTER`,
`RECOMP_PRESENT_FSR_SHARPNESS` and `RECOMP_GPU_UPSCALE` values through the
provider's production parser. The presentation filter fixture checks the
[filter choice](RENDERING.md#vulkan-presentation-filters) for every case.
It presents one synthetic pattern through FSR 1 (2.5x, 3.125x and 6.25x),
Catmull-Rom, box and an exact copy, and compares each with the production
D3D11 passes from `render_scale_d3d11.c` on WARP. The bound is 2/255 per
channel, with 1 channel in 2,000 allowed up to 8/255. Injected failures of
a filter image and of the filter resources stop presentation and
initialization. Set `BRUTEFORCE_VULKAN_FILTER_DUMP=<folder>` to write both
pictures of each comparison as PPM files. Set
`BRUTEFORCE_VULKAN_FILTER_REFERENCE=hardware` to run the reference on the
default D3D11 adapter instead of WARP, which separates WARP rounding from
real differences. Startup-only option probes, which run before the loader and need
no device, pin the
[Vulkan option matrix](RENDERING.md#vulkan-option-support). Texture decode
and the depth and stencil aliases fail closed at `1`. An oblique mip probe
checks that `RECOMP_GPU_ANISO=1` samples a finer level than isotropic
filtering, and that it is inactive without `RECOMP_GPU_MIPS=1`. The shader
cache and shared presentation options reject invalid values and are
otherwise ignored, and an unknown `RECOMP_GPU_ZPASS` fails. The successful
startup runs with the values a launcher sends for options that are off or
don't apply on Vulkan. The
pipeline failure case exercises rollback from the actual graphics-pipeline
creation path. Device suitability includes geometry shaders and shader clip
distances for the GPU-VSH path. The texture-layout fixture covers linear, swizzled,
block-compressed, paletted, mip, cube and rejected declarations. These tests
establish the game-data-free WSI ownership boundary, not retail native
presentation, broader retail parity, or performance.

The Vulkan fixture also rejects an unsupported `RECOMP_GPU_OUTPUT` and an
out-of-range scale before startup. Because the scale configuration is
committed once per process, it then re-runs itself with `--scaled` and
`RECOMP_GPU_SCALE=2`, and with `--native` and `RECOMP_GPU_SCALE=native`. That
child checks physical-resolution rendering through a half-guest-pixel quad;
exact clears, draws, CPU-written seeding, window clipping, clear rectangles
and depth testing at scale; guest-pixel visibility counts; full and
subregion render-target aliases; and the native presentation fixture with
physical sources. The child inherits `RECOMP_VULKAN_VALIDATION` and
`RECOMP_VULKAN_DEVICE`, and the parent fails if either child fails.

The native child draws through a depth buffer at the initial scale 2, makes
guest memory stale, and drives output changes directly: a same-scale width
change keeps epoch 0; injected color and depth allocation failures and an
out-of-range picture keep the scale, epoch and images; 1920x1440 migrates to
24x24 color and depth and must resample the GPU-only picture; the recreated
depth must accept a nearer draw and reject a farther one; 640x480 migrates
back to logical size. It then repeats the presentation fixture so that the
provider's fitted window picture advances the epoch at flip readback.

After changing the xboxrecomp base, selected commits, or local framework
patches, verify the reproducible checkout and run its recompiler suite:

```powershell
python tools\toolkit.py --verify
Push-Location .deps\xboxrecomp
python -m pytest -q tools
Pop-Location
```

For an already prepared isolated checkout, verify it instead:

```powershell
python tools\toolkit.py --verify --checkout build\pipeline-toolkit
```

The `--checkout` option is verify-only; it cannot install or modify a checkout.

For the v0.18 framework rebase, these focused fixture groups exercise physical
names and the alias-disabled record, frame pacing, queue thresholds, heap
splitting/order/protection and allocation lifetimes, the backend/clear
contract, bounded flush diagnostics, and merged EEPROM options. Use build
directories configured against this checkout rather than reusing directories
from a different framework path:

```powershell
foreach ($fixture in @("apu_phys", "apu_monitor", "xaudio2",
                       "memory_regressions", "nv2a_ffp_backend",
                       "nv2a_pfb_flush", "kernel_eeprom_settings",
                       "kernel_physical_address", "kernel_zero_delay",
                       "apu_mmio_detach", "kernel_symlink_query")) {
  $build = "build\v018-canonical-$fixture"
  cmake -S ".deps\xboxrecomp\tests\$fixture" -B $build `
    -G "Visual Studio 17 2022" -A x64
  cmake --build $build --config Release --parallel 4
  ctest --test-dir $build -C Release --output-on-failure
}
Push-Location .deps\xboxrecomp
python -m pytest -q -p no:cacheprovider tools\recomp\test_lifter_fcmov.py `
  tools\recomp\test_lifter_wbinvd.py
Pop-Location
python -m pytest -q -p no:cacheprovider tests\test_toolkit.py
python -m pytest -q -p no:cacheprovider `
  tests\test_build.py::test_generation_records_all_stages_and_uses_fresh_output `
  tests\test_build.py::test_generation_survives_runtime_only_toolkit_changes `
  tests\test_build.py::test_generation_rejects_previous_toolkit_base `
  tests\test_build.py::test_generation_rejects_changed_recompiler_or_template `
  tests\test_build.py::test_run_rejects_an_executable_built_against_another_toolkit
python tools\toolkit.py --verify
```

`kernel_zero_delay` runs a same-core producer/worker case with a
higher-priority poller and verifies that `RECOMP_ZERO_DELAY_SLEEP=1` adds a
measurable scheduler backoff while the queued worker completes. Running its
executable with `RECOMP_ZERO_DELAY_SLEEP=0` intentionally fails the backoff
assertion; this proves the fixture distinguishes the new path from the
existing `SwitchToThread` default.

`kernel_wait_null` (patch 0061) registers two CTest cases that run the same
executable with `RECOMP_WAIT_ANY_SKIP_NULL=0` and `=1`. Both check waits
without nulls, a null between live handles, leading and inner nulls, a
timeout with a null, and that an all-null wait-any and a wait-all with a
null still fail. A modelled worker then waits on a counted but unfilled
slot: with the option off it must fail and exit, with it on it must survive,
be woken through its wake slot and see the job. The default case takes
about 2 seconds because it waits out the worker that never wakes.

For the v0.19 framework rebase, these focused groups cover the fixtures v0.19
added or changed, and those the rebase touched:
- method runs, ring wrap and segment control flow (#365, #368, #369);
- the shadow-map, filtering and depth-clamp CPU fixes (#372-#376);
- #377's trap together with the legacy trap and the PFB/PGRAPH ordering;
- patch 0052's fixture adaptations.

```powershell
foreach ($fixture in @("nv2a_pb_constants", "nv2a_pb_segment", "nv2a_pb_walk",
                       "nv2a_segments", "pgraph_trap", "nv2a_pfb_flush",
                       "nv2a_shadow_map", "nv2a_tex_filter", "nv2a_zclamp",
                       "nv2a_near_clip", "nv2a_persp_color", "nv2a_poly_offset",
                       "nv2a_rhw0_quad", "nv2a_ffp_backend", "xaudio2")) {
  $build = "build\v019-$fixture"
  cmake -S ".deps\xboxrecomp\tests\$fixture" -B $build `
    -G "Visual Studio 17 2022" -A x64
  cmake --build $build --config Release --parallel 4
  ctest --test-dir $build -C Release --output-on-failure
}
python tools\toolkit.py --verify
```

`nv2a_segments` includes the `trap-framework` mode (the full PFB/PGRAPH
ordering case under `RECOMP_PGRAPH_TRAP=1`) and the `no-trap` mode (the
requirement error). `nv2a_pb_constants` includes `nv2a-pb-runs-audit`,
which checks that `nv2a_pb_exec_run` declines under `RECOMP_GPU_AUDIT=1`.
`nv2a_pb_walk` runs its bad-jump, nested and loop fail-stops as separate
processes through `check_error.cmake`. The project's own fixtures for these
changes are `tests\test_fence.py` (`event-trap`, `trap-framework`),
`tests\test_pushbuffer.py`, `tests\test_build.py` and
`tests\test_bench_performance.py`.

`kernel_eeprom_settings` (patch 0050 adds the language cases) checks
`XC_VIDEO` and `XC_LANGUAGE` against the expected values for each test's
environment, and that the `XC_MAX_OS` block matches the single queries. Its
19 CTests cover the video opt-ins; the `RECOMP_LANGUAGE` codes `es`, `ES`,
`de`, `fr`, `it`, `ja`, `pt` and `en` and the number `5`; and the empty, `0`,
`10`, `esp` and `xx` values that stay English. Running its executable with `RECOMP_LANGUAGE=es` and an expected
language of 1 fails, so the fixture distinguishes the two.

`kernel_symlink_query` (patch 0051, Windows) drives ordinals 67, 203, 215
and 187 through the kernel bridge. A link created with `IoCreateSymbolicLink`
answers its recorded target, with the length; an unregistered name still
answers `\Device\CdRom0`; a short buffer reports `STATUS_BUFFER_TOO_SMALL`
and is left untouched; `NtClose` accepts the link handle; and each call pops
its stdcall arguments. The previous query answered `\Device\CdRom0` for every
link, so the recorded-target check fails without the patch.

`input_pad_remap` (patch 0055) checks `RECOMP_PAD_MAP_*` with no controller.
With nothing set the remap is inactive, and the identity mapping returns
every `wButtons` byte, both face-button values, every trigger value and an
81-point stick grid (including -32768) unchanged. It then covers an A/B swap,
a trigger and a stick direction as buttons at half travel, a button as a
trigger, swapped and unused sticks, and rejected names. Using the mapping
rules' radial stick rescale instead of passing the sticks through fails the
grid. `input_keyboard` includes selected PR #405's rebinding checks
(`RECOMP_KEY_*`, layouts, walk, round diagonals), and `input_keyboard_map`
compares the default key map with a frozen copy of the original resolver.
The launchers' side is in `tests\test_launcher.py`: the controls environment
for launcher and RecompLauncher key and button names, name round trips, the
Controls tab's key moves and saving, its Game action column, its pinned
headings and the line counting rows scrolled out of view, and the
manifest's Keyboard & Mouse and Controller bindings against the launcher's
defaults and game actions. They also cover mouse
aim: the `RECOMP_MKB_*` variables for the defaults and tuned choices
(direct look, and the sensitivity each speed gives, a third to eight times
in order, with speed 8 the default), that the launcher replaces inherited
copies and leaves the layer's other variables alone, that a
`mouse_smoothing` saved by an older launcher is dropped, and that the tuning
boxes follow the Mouse aim switch. With mouse aim on, the left mouse button
goes to fire (right trigger) and the right one to zoom (right stick click)
while those are on their default keys, and not to a control with its own
keys or a button bound elsewhere; the Controls table
shows them and follows the switch, and choosing the shown keys keeps the
default.

`input_mkb` (selected PR #406 and patch 0058, Windows) feeds the mouse
layer's poll events as its raw-input thread would: a mouse button held across
polls stays pressed, a click shorter than a poll is seen once, look-hold drops
movement made without its key, `RECOMP_MKB_KEYS=0` leaves keys and buttons
alone, and smoothing holds the stick for its window and then lets go. With
`RECOMP_MKB_LOOK=direct` the stick stays at rest and the title takes exactly
the polled counts, scaled by `_SENS` and flipped by `_INVERT_Y`. Movement not
yet polled waits, and a take after a 1 s gap drops what accumulated (32
checks).

`bruteforce_mouse_look_test` covers the title's mouse-look hook
(`sub_0011E570_enter` in `src/recomp_manual.c`) on a synthetic guest frame,
with the mouse layer stubbed. Rightward counts lower the game's yaw, and upward
counts raise its pitch. The resulting turn, at the class turn rate over the
frame time, is `BRUTEFORCE_MOUSE_DEGREES` per count, and the game's own stick
values are kept. Another caller, direct look off, no movement, and a zero or
NaN frame time or turn rate leave the frame alone (10 checks). It needs no
game data: build it in the fixture-generation `build\smoke` project
(the commands below) and run
`build\smoke\Release\bruteforce_mouse_look_test.exe`.
`input_mkb_capture` (patches 0056 and 0057, Windows; makes windows but never
shows them) checks where the hidden pointer is held while the mouse aims: on a
framed window, the client area in screen coordinates, excluding the title bar
and following a move; on a borderless popup, its window rectangle; nothing for
a null window, an empty client area or a null output. Returning the whole
window rectangle, as before 0056, fails 7 checks. It also checks who hides the
pointer. `ShowCursor` on another thread leaves this thread's count alone,
which is why the poll thread's call hid nothing. A capture made on another
thread is seen by the window's thread. While captured, `WM_SETCURSOR` over the
client area is taken and leaves no cursor, but not over the caption or for
another window. After release the message is left to the window (29 checks).

`fb_present_dpi` (patch 0060, Windows; makes a window but never shows it)
covers the framebuffer window under display scaling. It runs in its own
process because DPI awareness can be set only once per process. The process
starts unaware. `RECOMP_DPI_AWARE=0` leaves it unaware and told 96 dpi; by
default it becomes per-monitor v2, and a second call keeps that. The window
for `RECOMP_WINDOW_SCALE` is checked at 96, 120 and 144 dpi on 4K, 3440x1392
and offset work areas: client size, centring, the step down to scale 1, and
a frame measured at the window's DPI. A real hidden window has the client
area asked for at its own DPI, and `WM_DPICHANGED` is checked windowed and
fullscreen (21 checks). The fixture prints the display's DPI. It does not
cover moving between monitors with different scales, or the compositor's
stretch.

`nv2a_clear_rect` (patch 0053) drives the executor's CPU path with no back
end. A clear with no rectangle sent still covers the whole clip. Letterbox
bars cleared to colour 0 and depth 0 change colour and depth only inside each
bar, and a full-surface `LEQUAL` draw then lands everywhere else. A column
rectangle leaves the columns either side untouched. A rectangle wider than an
offset clip stops at the clip's edges. With 2x2 anti-aliasing the logical
rectangle covers twice the real rows and columns. Against the unpatched
executor five checks fail: the bar clears wipe the scene (1x1 and 2x2), the
draw is blocked by depth 0 (1x1 and 2x2), and the column clear overwrites
its neighbours. A colour-only fix would still fail the depth checks.

```powershell
cmake -S .deps\xboxrecomp\tests\nv2a_clear_rect -B build\xboxrecomp-nv2a_clear_rect `
  -G "Visual Studio 17 2022" -A x64
cmake --build build\xboxrecomp-nv2a_clear_rect --config Release --parallel 4
ctest --test-dir build\xboxrecomp-nv2a_clear_rect -C Release --output-on-failure
```

`apu_mmio_detach` (patch 0049, Windows) drives the APU register trap with a
real `CONTEXT`. It checks that an access with no APU is still declined before
any detach, that a detach times out and leaves the instance allocated while
an access is held inside the handler (it waits until the access has counted
itself in, rather than sleeping), and that a detach under four threads
polling without pause drains them before `mcpx_apu_shutdown`. After that,
every load that began after the detach returned reads zero, and writes are
dropped instead of faulting. A single shared
in-flight count fails the concurrent case by timing out.

The project-owned external DSP fixture runs the real scatter-gather wrapper
against synthetic 64/128 MB guest mappings, including mirror and fallback
names, heap/image/stack collisions, read/write separation, an SGE
register-write hook, unaligned/cross-entry transfers, invalid spans and the
window-only override. The lifecycle test checks six init/shutdown cycles.
Neither establishes retail audio quality or scheduling:

```powershell
cmake -S . -B build\v018-project-canonical -G "Visual Studio 17 2022" -A x64 `
  "-DBRUTEFORCE_GEN_DIR=$PWD\tests\fixtures\generated"
cmake --build build\v018-project-canonical --config Release --parallel 4 --target `
  bruteforce_apu_xdsp_memory_test bruteforce_apu_dsp_lifecycle_test
$xbe = "$PWD\.deps\xboxrecomp\tools\conformance\test.xbe"
foreach ($mode in @("alias", "alias-128", "fallback", "fallback-128",
                    "pinned", "pinned-128")) {
  & build\v018-project-canonical\Release\bruteforce_apu_xdsp_memory_test.exe $mode $xbe
}
& build\v018-project-canonical\Release\bruteforce_apu_dsp_lifecycle_test.exe
```

The direct MSVC differential cases require the Visual Studio 2022 x86 C/C++
tools. The focused native fixtures that cover the current selected backend
contract, EEPROM options, GPU audit, PFB wait, and raster diagnostic can be
rebuilt without game data:

```powershell
$fixtures = @(
  "display_awake",
  "input_pad_remap",
  "input_mkb",
  "input_mkb_capture",
  "fb_present_dpi",
  "input_keyboard",
  "input_keyboard_map",
  "input_map",
  "kernel_eeprom_settings",
  "kernel_zero_delay",
  "kernel_wait_null",
  "kernel_events",
  "kernel_symlink_query",
  "apu_mmio_detach",
  "memory_regressions",
  "nv2a_ffp_backend",
  "nv2a_gpu_audit",
  "nv2a_pfb_flush",
  "nv2a_idle_wait",
  "nv2a_segments",
  "nv2a_raster_batch",
  "nv2a_clear_rect",
  "nv2a_pb_constants",
  "nv2a_pb_walk"
)
foreach ($fixture in $fixtures) {
  $build = "build\xboxrecomp-$fixture"
  cmake -S ".deps\xboxrecomp\tests\$fixture" -B $build `
    -G "Visual Studio 17 2022" -A x64
  cmake --build $build --config Release --parallel 4
  ctest --test-dir $build -C Release --output-on-failure
}
```

For the Phase 4 changes using a private, already reconstructed toolkit and a
`build\performance-main` configured against that toolkit and an existing
generation (the synthetic D3D11 test does not run the game):

```powershell
$toolkit = "$PWD\build\performance-toolkit"
python tools\toolkit.py --verify --checkout $toolkit
foreach ($fixture in @("nv2a_pfb_flush", "nv2a_idle_wait", "nv2a_segments")) {
  cmake -S "$toolkit\tests\$fixture" -B "build\performance-tests\$fixture"
  cmake --build "build\performance-tests\$fixture" --config Release
  ctest --test-dir "build\performance-tests\$fixture" -C Release --output-on-failure
}
python -m pytest -q "$toolkit\tools\recomp\test_store32_hooks.py" `
  --basetemp build\pyt-store
python -m pytest -q tests\test_bench.py tests\test_bench_control.py `
  tests\test_bench_world.py tests\test_bench_match.py tests\test_bench_audit.py `
  tests\test_bench_performance.py --basetemp build\pyt-bench
cmake --build build\performance-main --config Release --target bruteforce_d3d11_test
$env:BRUTEFORCE_TEST_D3D11 = "$PWD\build\performance-main\Release\bruteforce_d3d11_test.exe"
$env:BRUTEFORCE_TEST_XBE = "$toolkit\tools\conformance\test.xbe"
python -m pytest -q tests\test_d3d11.py::test_detailed_performance_counters `
  --basetemp build\pyt-d3d
```

The segment fixture checks the read-only alias, fail-closed untracked stores
and resets, initial GET/JUMP, partial packets, JUMP/CALL/RETURN, producer
backpressure and held-flip dispatch. Its ordering case also verifies that a
pending PGRAPH trap can release PFB without advancing GET or consuming the
queued segment. Its executor uses synthetic ordered markers, not the real
PGRAPH/report backend; the existing fence, pushbuffer, PGRAPH and interrupt
fixtures cover those components separately. These tests do not establish
integrated retail timing, presented pixels or performance.
The title fence fixture also checks the opt-in aggregate shader compile
counter's success, failure and reset behavior; the WARP fixture checks an
actual uncached pixel-shader compile, and the benchmark parser checks its
interval records. Its PFB-attribution case verifies all five known generated
call-site stack layouts; an offset regression must fail instead of producing
an accepted zero-caller interval.

To exercise the native host and all synthetic fixtures, including crash
diagnostics, guest
memory accounting, pushbuffer control flow, and graphics interrupts:

```powershell
cmake -S . -B build\smoke -G "Visual Studio 17 2022" -A x64 `
  "-DBRUTEFORCE_GEN_DIR=$PWD\tests\fixtures\generated"
cmake --build build\smoke --config Release --parallel 4 --target `
  bruteforce bruteforce_fence_test bruteforce_camera_trace_test `
  bruteforce_mouse_look_test bruteforce_read_trace_test `
  bruteforce_present_test bruteforce_usb_test bruteforce_interrupt_test `
  bruteforce_crash_test bruteforce_memory_stats_test bruteforce_pfb_flush_test `
  bruteforce_pushbuffer_test bruteforce_pgraph_test bruteforce_window_clip_test `
  bruteforce_color_unpack_test bruteforce_texture_math_test `
  bruteforce_frame_stats_test bruteforce_gpu_audit_test `
  bruteforce_d3d11_test bruteforce_gpu_shared_present_test `
  bruteforce_renderer_startup_test bruteforce_surface_layout_test `
  bruteforce_vulkan_test
$env:BRUTEFORCE_TEST_HOST = "$PWD\build\smoke\Release\bruteforce.exe"
$env:BRUTEFORCE_TEST_FENCE = "$PWD\build\smoke\Release\bruteforce_fence_test.exe"
$env:BRUTEFORCE_TEST_CAMERA_TRACE = "$PWD\build\smoke\Release\bruteforce_camera_trace_test.exe"
$env:BRUTEFORCE_TEST_READ_TRACE = "$PWD\build\smoke\Release\bruteforce_read_trace_test.exe"
$env:BRUTEFORCE_TEST_PRESENT = "$PWD\build\smoke\Release\bruteforce_present_test.exe"
$env:BRUTEFORCE_TEST_USB = "$PWD\build\smoke\Release\bruteforce_usb_test.exe"
$env:BRUTEFORCE_TEST_INTERRUPT = "$PWD\build\smoke\Release\bruteforce_interrupt_test.exe"
$env:BRUTEFORCE_TEST_CRASH = "$PWD\build\smoke\Release\bruteforce_crash_test.exe"
$env:BRUTEFORCE_TEST_MEMORY_STATS = "$PWD\build\smoke\Release\bruteforce_memory_stats_test.exe"
$env:BRUTEFORCE_TEST_PFB_FLUSH = "$PWD\build\smoke\Release\bruteforce_pfb_flush_test.exe"
$env:BRUTEFORCE_TEST_PUSHBUFFER = "$PWD\build\smoke\Release\bruteforce_pushbuffer_test.exe"
$env:BRUTEFORCE_TEST_PGRAPH = "$PWD\build\smoke\Release\bruteforce_pgraph_test.exe"
$env:BRUTEFORCE_TEST_WINDOW_CLIP = "$PWD\build\smoke\Release\bruteforce_window_clip_test.exe"
$env:BRUTEFORCE_TEST_COLOR_UNPACK = "$PWD\build\smoke\Release\bruteforce_color_unpack_test.exe"
$env:BRUTEFORCE_TEST_TEXTURE_MATH = "$PWD\build\smoke\Release\bruteforce_texture_math_test.exe"
$env:BRUTEFORCE_TEST_FRAME_STATS = "$PWD\build\smoke\Release\bruteforce_frame_stats_test.exe"
$env:BRUTEFORCE_TEST_GPU_AUDIT = "$PWD\build\smoke\Release\bruteforce_gpu_audit_test.exe"
$env:BRUTEFORCE_TEST_D3D11 = "$PWD\build\smoke\Release\bruteforce_d3d11_test.exe"
$env:BRUTEFORCE_TEST_GPU_SHARED_PRESENT = "$PWD\build\smoke\Release\bruteforce_gpu_shared_present_test.exe"
python -m pytest -q tests
```

For hardware-device coverage as well as WARP, set
`BRUTEFORCE_TEST_D3D11_HARDWARE=1` before the pytest command.
The host fixture does not contain game code and cannot run the game.

For the render-artifact audit, depth-ownership, clipping and benchmark
regressions using an already prepared **isolated** framework checkout:

```powershell
$toolkit = "$PWD\build\artifact-toolkit"
python tools\toolkit.py --verify --checkout $toolkit
cmake -S "$toolkit\tests\nv2a_gpu_audit" -B build\artifact-audit `
  -G "Visual Studio 17 2022" -A x64
cmake --build build\artifact-audit --config Release
ctest --test-dir build\artifact-audit -C Release --output-on-failure
cmake -S . -B build\artifact-fixtures -G "Visual Studio 17 2022" -A x64 `
  "-DXBOXRECOMP_DIR=$toolkit" "-DBRUTEFORCE_GEN_DIR=$PWD\tests\fixtures\generated"
cmake --build build\artifact-fixtures --config Release --target `
  bruteforce_gpu_audit_test bruteforce_window_clip_test bruteforce_d3d11_test
$env:BRUTEFORCE_TEST_XBE = "$toolkit\tools\conformance\test.xbe"
$env:BRUTEFORCE_TEST_GPU_AUDIT = "$PWD\build\artifact-fixtures\Release\bruteforce_gpu_audit_test.exe"
$env:BRUTEFORCE_TEST_WINDOW_CLIP = "$PWD\build\artifact-fixtures\Release\bruteforce_window_clip_test.exe"
$env:BRUTEFORCE_TEST_D3D11 = "$PWD\build\artifact-fixtures\Release\bruteforce_d3d11_test.exe"
$env:BRUTEFORCE_TEST_D3D11_HARDWARE = "1" # omit to use WARP only
python -m pytest -q --basetemp build\artifact-fixtures\pytest-render `
  tests\test_gpu_audit.py tests\test_window_clip.py tests\test_d3d11.py `
  -k "gpu_audit or window_clip or packed_depth or depth_alias or stencil_alias or traced_glare or pipeline_packed_revision or pipeline_scaled_depth_guest_range or rectangular_clears or gpu_matches_cpu_reference or gpu_scene_has_expected_content or gpu_vertex_culling"
python -m pytest -q --basetemp build\artifact-fixtures\pytest-benchmark `
  tests\test_bench.py tests\test_bench_control.py tests\test_bench_world.py `
  tests\test_bench_match.py tests\test_bench_audit.py
```

`BRUTEFORCE_TEST_XBE` points the render-test modules and benchmark-audit
fixture at the isolated checkout's synthetic conformance XBE; unset it to
use the usual `.deps` path. The fixtures cover clean/dirty guest-byte changes,
padding, allocation reuse, guarded ranges, overlap and clear recovery, injected
seed/baseline races, scale rejection, clip side effects and audit semantics.
Hardware tests use the default D3D11 adapter when requested. CPU stencil is
unmodeled and checked separately on GPU. None of these fixtures validates
retail content, scanout, arbitrary concurrent writes or performance.

For the camera-trace and presenter-size safety fixtures:

```powershell
cmake -S . -B build\smoke -G "Visual Studio 17 2022" -A x64 `
  "-DBRUTEFORCE_GEN_DIR=$PWD\tests\fixtures\generated"
cmake --build build\smoke --config Release --target `
  bruteforce_camera_trace_test bruteforce_gpu_shared_present_test bruteforce_present_test
$env:BRUTEFORCE_TEST_CAMERA_TRACE = "$PWD\build\smoke\Release\bruteforce_camera_trace_test.exe"
$env:BRUTEFORCE_TEST_GPU_SHARED_PRESENT = "$PWD\build\smoke\Release\bruteforce_gpu_shared_present_test.exe"
$env:BRUTEFORCE_TEST_PRESENT = "$PWD\build\smoke\Release\bruteforce_present_test.exe"
$env:BRUTEFORCE_TEST_D3D11_HARDWARE = "1" # omit to use WARP only
python -m pytest -q --basetemp build\smoke\pytest-camera-present `
  tests\test_camera_trace.py tests\test_present.py
```

The generated camera function in this fixture is a stub: it produces
synthetic 4:3, 16:9 and 64:27 perspective-shaped matrices or leaves
orthographic/degenerate inputs unchanged. It checks trace output and
guest/host state equivalence, including a split-shaped *candidate* viewport.
The presenter fixture demonstrates that different clients can yield the
same fitted 4:3 size. These tests do not establish camera ownership, reject
split screen, or implement a wide mode. The shared-frame protocol case uses
WARP; hardware coverage remains opt-in.

For the focused render-scale transaction and launcher checks, use the
configured synthetic build above:

```powershell
cmake --build build\smoke --config Release --target bruteforce_d3d11_test
$env:BRUTEFORCE_TEST_D3D11 = "$PWD\build\smoke\Release\bruteforce_d3d11_test.exe"
# Set to 1 to include the default hardware adapter and live presenter window.
$env:BRUTEFORCE_TEST_D3D11_HARDWARE = "1"
python -m pytest -q --basetemp build\smoke\pytest-scale tests\test_d3d11.py `
  -k "scale_configuration_is_transactional or native_resize or native_output_only or visibility_query_spanning"
python -m pytest -q --basetemp build\smoke\pytest-launcher tests\test_launcher.py `
  -k "fixed_resolution_clears_inherited_native_output"
```

These fixtures inject initialization and replacement failures and exercise
rollback, retry, busy shared frames, output-only changes, and query-start
normalization. The hidden live-window test requires a hardware device.
Fault-injection hooks exist only in the native test target. They do not prove
retail gameplay, depth/stencil reinitialization, device recovery, a VRAM
budget or performance.

For the FSR 1 upscale (`RECOMP_GPU_UPSCALE=fsr1`), use the same build:

```powershell
python -m pytest -q --basetemp build\smoke\pytest-fsr1 tests\test_d3d11.py `
  -k "upscale or fsr1 or scale_configuration_is_transactional or native_resize or failed_upscaled_publish"
```

They check strict parsing of `RECOMP_GPU_UPSCALE` and
`RECOMP_GPU_FSR_SHARPNESS` and startup rejection of invalid values. They
check the EASU and RCAS constants against known 2x and sharpness values. On
WARP and, when enabled, hardware, they upscale 32x24 sources to 2x, 1.5x and
one extra column at 0, 0.2 and 2 stops, through float targets so that a NaN
would show. Flat mid-grey-blue, black and white stay within 2/255, a hard
edge stays within 0 to 1 and keeps its far sides, and a one-pixel checker
stays within RCAS's 0 to 1 limit. The fixture prints the checker's range,
because RCAS sharpens past the source's local range. Injected failures of
the FSR shaders, constant buffer and intermediate texture or views roll back
the resolve initialization or native resize, and a retry then succeeds. The
hidden live-window resize runs with Catmull-Rom and with FSR 1. With
`BRUTEFORCE_TEST_D3D11_HARDWARE=1`, `failed_upscaled_publish` injects a
failed resolve into a live upscaled publish: the `shared-resolve` hook, and
failed EASU or RCAS constant writes inside the FSR pass. It checks that
nothing is submitted, the producer gets key 0 back, and the presenter and
guest readback carry on with the CPU picture.
`upscale_timing_and_matched_capture` (hardware) presents five upscaled
frames of a half-white picture with timing and capture on, every second
frame and at most two. It checks the timing line, the two captures'
`index.csv` rows and BMPs, flat halves in both filters, and that the two
filters differ at the edge. `invalid_upscale_diagnostics` checks startup
rejection of bad values. These
fixtures do not judge picture quality, retail content or GPU time.
`python -m pytest -q tests\test_build.py -k fsr1` checks that
`tools/embed_fsr1.py` embeds the vendored headers and refuses modified ones.

For the focused mipmap and texture-regression matrix, use the same synthetic
build and set `BRUTEFORCE_TEST_D3D11` as above:

```powershell
cmake --build build\smoke --config Release --target bruteforce_d3d11_test
# Optional: include the default hardware adapter as well as WARP.
$env:BRUTEFORCE_TEST_D3D11_HARDWARE = "1"
python -m pytest -q --basetemp build\smoke\pytest-mips tests\test_d3d11.py `
  -k "mip or gpu_texture_decode_matches_cpu or native_bc_upload or texture_cache_observes or approximate_cache or unsupported_texture_cache or failed_texture_uploads or short_p8 or invalid_p8 or cached_p8 or gpu_matches_cpu_reference or gpu_scene_has_expected_content"
```

The fixture checks mip layout through the final cube face and level,
guarded/short ranges and palettes, direct BC and CPU/GPU-decoded uploads,
sampler cache keys, filters, fractional clamps, signed bias, and same-frame
rewrites, including guarded base-level fallback under approximate-cache mode.
Rendered 2D and cube scenes exercise supplied levels, stage-specific clamps,
the disabled path and 2x physical-scale LOD selection. It does not prove title
image equivalence, hardware NV2A behavior, resource budgets or performance.

For the checked texture, colour-alias and preparation-diagnostic changes:

```powershell
cmake --build build\smoke --config Release --target bruteforce_d3d11_test
$env:BRUTEFORCE_TEST_D3D11 = "$PWD\build\smoke\Release\bruteforce_d3d11_test.exe"
$env:BRUTEFORCE_TEST_D3D11_HARDWARE = "1" # omit to use WARP only
python -m pytest -q --basetemp build\p tests\test_d3d11.py `
  -k "texture or mip or cache or render_target or readback or depth or gpu_matches_cpu_reference or detailed_performance_counters or shader or color_alias"
```

Use a short workspace-local `--basetemp`: the Windows shader-cache fixture
appends long key and temporary filenames. The synthetic matrix includes
checked guard and reprotection behavior, tracked allocation reuse through
RAM mirrors and tiled mappings, registered and unregistered bounds, P8 lengths
and invalid indices, exact, freed, short-pitch and conflicting colour aliases,
seed/upload/clear/readback races, layout migration and replacement, guarded
and read-only colour writes, failed partial writes and retry, padded rows, a
bound-target copy, CPU/GPU parity and shader diagnostics. The fixture also
checks that a guarded write respects executable read-only protection. The
texture-descriptor-index case covers exact key fields, deliberate hash
collisions, rewrite/rekey, compacting discard, moved-entry relocation, and
full-cache LRU eviction without allocating GPU resources. The linear-reference
case runs the same exact rewrite fixture with `RECOMP_GPU_TEX_INDEX=0` and
`1`, requires byte-identical output, and rejects invalid values.
`memory_regressions` separately
checks logical-range registration/reuse and mapping reset; `nv2a_ffp_backend`
checks checked CPU decoding, input/output overlap and bounded verification
skips; `nv2a_pfb_flush` checks diagnostic
bounds and the real handshake; `display_awake` substitutes window and power
APIs. These do not prove retail behavior, unsynchronized write coherence,
real display policy or actual device loss.

For the GPU pipeline, synchronization and presenter failure boundaries:

```powershell
cmake --build build\smoke --config Release --target bruteforce_d3d11_test `
  bruteforce_fence_test bruteforce_frame_stats_test bruteforce_present_test `
  bruteforce_gpu_shared_present_test bruteforce_pushbuffer_test
$env:BRUTEFORCE_TEST_D3D11 = "$PWD\build\smoke\Release\bruteforce_d3d11_test.exe"
$env:BRUTEFORCE_TEST_FENCE = "$PWD\build\smoke\Release\bruteforce_fence_test.exe"
$env:BRUTEFORCE_TEST_FRAME_STATS = "$PWD\build\smoke\Release\bruteforce_frame_stats_test.exe"
$env:BRUTEFORCE_TEST_PRESENT = "$PWD\build\smoke\Release\bruteforce_present_test.exe"
$env:BRUTEFORCE_TEST_GPU_SHARED_PRESENT = "$PWD\build\smoke\Release\bruteforce_gpu_shared_present_test.exe"
$env:BRUTEFORCE_TEST_PUSHBUFFER = "$PWD\build\smoke\Release\bruteforce_pushbuffer_test.exe"
$env:BRUTEFORCE_TEST_D3D11_HARDWARE = "1" # omit to use WARP only
python -m pytest -q --basetemp build\smoke\pytest-pipeline tests\test_d3d11.py -k pipeline_
python -m pytest -q --basetemp build\smoke\pytest-sync tests\test_fence.py `
  tests\test_frame_stats.py tests\test_present.py tests\test_pushbuffer.py tests\test_toolkit.py
```

The pipeline fixture compares every guest frame with elision off/on, forces
diagnostic and 16-bit readback, exercises queue saturation and failure,
checks state-aware packed-depth invalidation, rejected overlapping and scaled
depth/stencil aliases, scaled guest-range overlap accounting, and synthetic
guest writes at coherence boundaries, and injects producer and required
draw-state failures before completion.
Hardware presenter tests require a usable Windows D3D11 adapter. Run the
framework `nv2a_pfb_flush` and `nv2a_ffp_backend` CTests above as well.

The pushbuffer fixture covers default-off index-word runs in staged and
guarded-segment walkers, including split packets, CALL/RETURN, physical wrap,
other-subchannel and increasing-packet fallback. The framework
`nv2a_pb_constants` fixture compares complete scalar/run executor state, final
method values, exact capacity and audit counts; `nv2a_pb_walk` covers DMA
boundaries and fail-closed streams. For the focused index-word patch plus
benchmark metadata:

```powershell
cmake --build build\smoke --config Release --target bruteforce_pushbuffer_test
$env:BRUTEFORCE_TEST_PUSHBUFFER = "$PWD\build\smoke\Release\bruteforce_pushbuffer_test.exe"
python -m pytest -q tests\test_pushbuffer.py tests\test_bench.py `
  tests\test_bench_performance.py tests\test_toolkit.py
python tools\toolkit.py --verify
```

For compiler-profile infrastructure without starting the title:

```powershell
python -m pytest -q tests\test_build.py tests\test_bench.py `
  tests\test_bench_control.py tests\test_bench_performance.py
python tools\build.py build --config Release --parallel 4 --compiler-profile ltcg
python tools\build.py build --config Release --parallel 4 --compiler-profile avx2
```

The profiles use isolated build directories and exact metadata. Inspect the
generated Release project only as build evidence:
`WholeProgramOptimization=true` identifies the LTCG profile and
`EnableEnhancedInstructionSet=AdvancedVectorExtensions2` identifies AVX2.
CMake rejects enabling both options, and the build helper rejects either
profile outside Release. Do not start the game merely to validate these
builds; runtime correctness and performance require the separately reviewed
campaign in the user guide.

The default-inactive framework presentation-provider seam has its own
game-data-free lifecycle and concurrency fixture:

```powershell
cmake -S .deps\xboxrecomp\tests\present_provider -B build\present-provider
cmake --build build\present-provider --config Release --parallel 4
ctest --test-dir build\present-provider -C Release --output-on-failure
python tools\toolkit.py --verify
```

The fixture covers registration validation/freeze, callback thread ownership,
stable pixels and frame IDs, paced/unpaced results, concurrent output-size
queries, invalid dimensions, wrong-thread presentation, in-flight shutdown,
exactly-once cleanup and failed initialization. It does not create a Vulkan
surface or swap chain, validate retail presentation or measure performance.

From a VS 2022 x64 developer prompt, the isolated framework's capture and
presenter-device fixture can also be built without retail data:

```powershell
& build\pipeline-toolkit\tests\presenter_capture\run_windows.ps1 `
  -ProjectTests "$PWD\tests"
```

Its hidden-window and WARP/hardware tests inject presenter loss and resource
errors, validate provider capture records, and verify fail-stop markers; add
`-SkipHardware` when no hardware adapter is available. Tests do not simulate
actual driver loss or prove retail guest-reader coverage, native Vulkan
presentation, image parity or throughput. The runner also needs `cmake.exe`
on `PATH`, because it embeds the FSR 1 headers with
`cmake\EmbedFsr1.cmake`. It can run against `.deps\xboxrecomp` itself with
`-BuildDirectory .deps\xboxrecomp\build-presenter-capture`. Delete that
directory afterwards, because `toolkit.py --verify` rejects untracked files.

The suite includes patch 0059's `fsr_presenter_test`, for
`RECOMP_PRESENT_FILTER=fsr1`. Its option test runs without a device. On
hardware, it upscales a 16x12 frame into an 80x48 window and reads the back
buffer just before `Present`. Flat mid-colour, black and white stay within
2/255, and the 8-column bars stay black. A hard edge keeps its far sides and
crosses 50% at the picture's centre, which also checks RCAS's offset into
the letterboxed rectangle. The test prints the edge's range. A 1:1 frame is
left to the sampler and matches exactly. Without the option, the presenter
stays linear. Injected failures of either FSR shader, the constant buffer or
the intermediate leave the presenter on linear, still presenting. It does
not judge picture quality, retail content or GPU time.

Project-owned source is MIT-licensed. The linked executable includes xemu's
GPL-2.0-or-later DSP interpreter and is distributed, if at all, under
GPL-2.0-or-later as a combined work. Some DSP DMA and framework APU files use
LGPL-2.0-or-later or LGPL-2.1-or-later. See [LICENSE](../LICENSE),
[THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md),
[`LICENSES/`](../LICENSES/), and
[`src/xemu_dsp/NOTICE.md`](../src/xemu_dsp/NOTICE.md), plus the toolkit's own
`LICENSE` and `NOTICE`, for terms and attribution.

# Brute Force user guide

Detailed launcher, runtime, diagnostic, and benchmarking instructions. For
the shortest supported build-and-run path, start with the
[project README](../README.md).

## Requirements and build workflow

- 64-bit Windows 10 or 11, a Direct3D 11-capable GPU, and sufficient disk space
  for the extracted disc, generated C, and build. Explicit Vulkan testing
  requires a Vulkan 1.3-capable driver; the default D3D11 path does not.
- Python 3.10 or later with Tkinter for the launcher, Git, CMake 3.20 or later, and Visual Studio 2022
  17.5 or later (or Visual Studio 2026) Build Tools with the C++ workload and Windows SDK. The MSVC
  build enables its experimental C11 atomics support for the guest memory
  fence.
- A local XDVDFS/XISO image of the supported game. The build downloads only
  public tooling; it does not upload the disc, extracted files, or generated
  code.

The repository pins xboxrecomp v0.18.0. Its framework stack has synthetic
coverage, and the North American retail game has been regenerated and reached
the Basic Controls state in bounded one-core, audio-on CPU and D3D11 smokes.
Those two legacy-readiness runs are bring-up evidence only; they do not
establish full-game correctness, listening quality, or performance.

From the project directory:

```powershell
python -m pip install -r tools\requirements.txt
python tools\build.py all --disc "F:\path\to\your\Brute Force.xiso.iso"
& ".\Brute Force.cmd"
```

The equivalent individual steps are:

```powershell
python tools\build.py setup
python tools\build.py extract --disc "F:\path\to\your\Brute Force.xiso.iso"
python tools\build.py generate
python tools\build.py build --config Release --parallel 4
python tools\build.py run --config Release --experimental-tutorial
```

To build the game and selected native fixtures in one build, repeat
`--extra-target`, for example `--extra-target bruteforce_d3d11_test
--extra-target bruteforce_gpu_shared_present_test`.

`setup` installs the pinned framework and fixes in `.deps\xboxrecomp`, plus
the pinned Vulkan-Headers and DXC build dependencies in `.deps`. No Vulkan
SDK is required. It refuses to overwrite a different or modified framework
checkout or accept mismatched Vulkan dependencies; preserve and move an older
checkout before rerunning setup for the current patch set. `extract`
verifies the executable before extraction and compares existing files byte-for-byte instead
of overwriting them. `generate` analyzes all executable sections, recovers
ABIs, includes the observed function entries in `fingerprints\retail-seeds.json`,
and writes each run to a fresh directory. It records logs and a manifest under
`analysis\runs`; generated code is kept under `generated`. `build` uses the
latest successful generation and MSVC's x64 toolchain. Generation verifies
that each seed is present in dispatch, and build and run reject generations
whose game, fingerprint, seeds, manual source, or pinned toolkit no longer
match. The v0.19 rebase changes code generation, so v0.18 generations must be
regenerated and compared rather than reused with the new framework.

The executable checks the XBE fingerprint again at startup. Its default game
directory is `game\disc` relative to the current working directory; an
absolute game directory can also be passed as its only argument. The `run`
command starts each boot in a fresh directory under that generation's
`analysis\runs\...\boots` so the toolkit's kernel log is not overwritten. It
pins guest title threads to one allowed host core by default, matching the
console's single-CPU scheduling assumption. It also selects
`RECOMP_ZERO_DELAY_SLEEP=1`, a default-off framework option that turns a
zero-interval `KeDelayExecutionThread` yield into a 1 ms sleep. This bounded
backoff prevents the startup loader's polling thread from repeatedly
outrunning its worker. GPU, APU and other host service threads remain
unpinned. It also selects `RECOMP_WAIT_ANY_SKIP_NULL=1`, which keeps the
game's file I/O worker from exiting when it waits on a handle slot the game
has counted but not filled yet. Set `RECOMP_GUEST_CPUS=all`,
`RECOMP_ZERO_DELAY_SLEEP=0` or `RECOMP_WAIT_ANY_SKIP_NULL=0` before launch
only for a controlled comparison; an explicit value overrides each title
default. Other values of the last two stop with a configuration diagnostic
when first used.
The command also enables the toolkit's vblank and unresolved-stub diagnostics
unless the corresponding `RECOMP_VBLANK` or `RECOMP_STUB_LOG` environment
variable is already set. `run --graphics` explicitly enables the upstream pushbuffer
executor, framebuffer window, and host presentation; the default run is
headless. For a bounded diagnostic, set `RECOMP_WATCHDOG_SECS` to a number
of seconds before running. The watchdog exits after that fixed time even if
the game is making progress. Successful file reads are quiet by default; set
`RECOMP_READ_TRACE=1` to enable their verbose logging and byte dumps. A
graphical `build.py` run selects D3D11 unless `RECOMP_GPU` explicitly selects
the Vulkan bring-up backend, CPU reference, or null probe. Failed
reads remain logged. When running the executable directly, the toolkit writes
`xbox_kernel.log` in the current directory and replaces any existing file with
that name. Untranslated instructions and unresolved indirect calls stop the
host with a diagnostic. Generated unresolved direct-call stubs still use the
toolkit's behavior and are logged when reached; a stub hit is a correctness
issue, not evidence that the game is working.

Every boot logs one `[HEAP-SIZE]` line to stderr. It gives the total and
available pages the game read from `GlobalMemoryStatus` and the size of the
big-block heap the game made from them. A mission whose data does not fit
can skip loading it without an error
([FINDINGS](FINDINGS.md#2026-12-15-big-block-heap-size-at-boot)).

`BRUTEFORCE_DAC_TRACE=1` enables a title-specific diagnostic at the candidate
DAC-ramp writer. It logs the entry's guest addresses, runtime base and a
snapshot of its three 256-byte RGB planes to stderr; unset or `0` leaves it
off. Invalid settings and unreadable or guarded guest spans stop with an
error. Snapshots can race with guest writes or memory-protection changes,
and logging perturbs timing. An entry does not prove that the DAC writes
completed or that the ramp reached the displayed image. Keep the resulting
logs local. One unreviewed isolated diagnostic observed a single identity
ramp at the NV2A base; it does not establish the ramp at a matched opening
fade or rule out other writers. See
[FINDINGS](FINDINGS.md#static-gamma-ramp-investigation).

For source-line crash diagnostics, configure an existing build with
`cmake -S . -B build -DBRUTEFORCE_LINK_SYMBOLS=ON` and rebuild. Crash reports
include guest register and stack candidates; `BRUTEFORCE_CRASH_STACK=1` also
dumps raw guest stack words, which may contain local game data.

## Launcher

After building, double-click `Brute Force.bat` (or `Brute Force.cmd`), or run
`python tools\launcher.py`. The launcher starts the same current tutorial
configuration as `run --experimental-tutorial`; it does not make
the game fully playable, and networking is not supported. It validates the
build and game before each launch and keeps each boot's output in
`launcher.log` alongside `xbox_kernel.log`. The launcher returns when the game
closes and reports a nonzero exit.

The Game tab selects the language of the game's text, menus and speech:
English (the default), Español, Français, Deutsch or Italiano, the five
languages on the supported disc. The launcher passes the choice to the game
as `RECOMP_LANGUAGE`, the console language the game reads at start-up; change
it before pressing Play. The game keeps a language-specific cache of its
voice banks and formats it again on the first start after a change. Spanish has been run into the tutorial; French, German
and Italian use the same path but have not been run (see
[FINDINGS](FINDINGS.md#2026-12-11-console-language-selection)). Settings
files saved before this option start in English.

The Controls tab sets the keys and controller buttons for each Xbox control.
Its **Game action** column says what each control does in the game's default
controller layout, as the controller page of the game's manual gives it:
the right trigger fires, the left trigger uses the inventory item, A jumps,
and so on. The "squad" parts are squad commands: hold the D-pad toward squad
members to select them, then press A, B, X or Y. The column is taken from
the manual and has not been checked control by control in the game.
RecompLauncher's Keyboard & Mouse and Controller lists name each control the
same way, for example "Right trigger: Fire".
The table scrolls: its headings stay in place, and the line under it counts
the controls above and below the visible rows (for example "▼ 20 more
controls below"); scroll with the mouse wheel over the table or with its
scroll bar. The keyboard, mouse and a controller all play as player 1,
together. **Change...**
opens a box that takes up to four key presses or mouse clicks (left, right or
middle) for one control; the first press replaces its keys, and a key given
to one control is taken off any other that had it. The Controller column
picks the button of your controller for each of the sixteen Xbox buttons
(Black and White default to the left and right shoulder buttons), and the
last two rows choose which of your sticks moves each of the game's sticks.
**Reset controls** puts back the defaults below; **Restore defaults** resets
them with everything else. The launcher passes only the controls you change,
as `RECOMP_KEY_<CONTROL>` (keyboard, xboxrecomp #405) and
`RECOMP_PAD_MAP_<CONTROL>` (controller, framework patch 0055), and replaces
any of these variables already set in the environment. A key name the game
cannot read, such as the mouse wheel, is listed at the top of the game's log
and skipped. A retail run confirmed the keyboard bindings reach the game;
controller remapping has been checked only by the synthetic fixture, not with
a controller attached.

Under the table, **Mouse aim** (off by default) turns the camera and aims
with the mouse, by as much as the mouse moves: there is no top speed, and a
slow movement is not lost. **Mouse aim speed** (1–10, default 8) scales a
turn of 0.05° per mouse count from a third (1) to eight times (10); the
default, 8, is four times, 0.2° per count, so 450 counts (about ½ inch at
800 DPI) turn 90°. Speed 4 felt slow with a real mouse, and 8 natural.
**Invert mouse Y** swaps up and down. A controller's right stick still turns
at the game's own speeds alongside the mouse. While the game window is in
front the pointer is hidden and held inside the window's picture area; F9
releases it and captures it again, and it is released whenever another
window is in front. Movement made while released is ignored. With mouse aim
on, the left mouse button also fires (right trigger) and the right button
zooms (right stick click), and the table shows them there. Each gets its
button only while its keys are the defaults (3 for fire, Ctrl for zoom) and
no other control has that button: change those keys, or give the button to
another control with **Change...**, and your choice is used instead. With mouse aim
off, the buttons are not bound. A zoomed weapon slows the stick but, as far
as the code shows, not the mouse.

The launcher passes `RECOMP_MKB=1` with `RECOMP_MKB_KEYS=0` (the bindings
keep the keys and buttons), `RECOMP_MKB_LOOK=direct` (the movement goes to
the game's look code instead of the right stick), `RECOMP_MKB_SENS` (the
speed: 32 divided by the stored value, from 0.333 to 8, default 4) and
`RECOMP_MKB_INVERT_Y`, or `RECOMP_MKB=0` when it is off, and replaces these if
already set. `BRUTEFORCE_MOUSE_DEGREES` (default 0.05, up to 10) sets the
turn per count before that scaling. The mouse layer's other variables, such
as `RECOMP_MKB_TRACE`, are left as they are; `RECOMP_MKB_FULL`,
`RECOMP_MKB_DZ`, `RECOMP_MKB_ACC` and `RECOMP_MKB_SMOOTH` only shape the
older stick-based aim. A `mouse_smoothing` value saved by an older launcher
is ignored. The mouse buttons go out as `RECOMP_KEY_RIGHT_TRIGGER=3, mouse1`
and `RECOMP_KEY_RIGHT_THUMB=ctrl, mouse2`. A retail run with injected mouse
movement turned exactly 0.05° per count at `RECOMP_MKB_SENS=1`; the default
speed 8 comes from playing with a real mouse. Settings saved earlier keep
their speed; the new default applies to new settings and to **Reset
controls**.

The Display tab selects windowed or borderless fullscreen, initial window
size, upscaling, FSR 1 sharpening, and presentation VSync. Alt+Enter or F11
toggles fullscreen during play. Window sizing and upscaling do not
themselves increase internal resolution or add widescreen. **Upscaling**
chooses how a picture smaller than the window is enlarged. **Smooth** (the
default) uses linear filtering in the presenter and Catmull-Rom in the
scaled GPU final pass. **Sharp pixels** uses point filtering, which applies
only at 480p and to the CPU renderer; the scaled GPU pass keeps Catmull-Rom.
**FSR 1** (experimental) uses AMD FidelityFX Super Resolution 1 in both
places, with **FSR 1 sharpening** from 0 (sharpest) to 2 (default 0.2). FSR
helps only when the internal resolution is below the display's, for example
720p or 1080p on a 1440p or 4K display, 480p, or the CPU renderer. At the
4K default on a smaller display the picture is averaged down, and FSR does
nothing.

With Windows display scaling above 100% (for example 150% on a 1440p
display), the game is DPI aware (framework patch 0060). Fullscreen uses the
display's real pixels instead of a scaled-down desktop that Windows then
stretches. The initial window size is multiplied by the scaling, so the
window looks as large as before, now drawn at full resolution. The log's
`[FBWIN] DPI awareness` line gives the window's DPI and size.
`RECOMP_DPI_AWARE=0` restores the old, stretched behaviour. This was checked
in retail play on one 1440p display at 150%. The variables are described under
[D3D11, Vulkan, and benchmark diagnostics](#d3d11-vulkan-and-benchmark-diagnostics).
If the D3D11 presenter falls back to GDI, its filtering and VSync settings
do not apply.

For controller-only play, the independent Windows experiment
`RECOMP_DISPLAY_AWAKE=1` requests that the display stay awake only while the
visible top-level game host is foreground and not minimized. It releases the
request when backgrounded, minimized, closed or shut down. Unset or `0`
leaves this behavior off; other values log an error and leave it off. Windows
API failures are reported and retried on subsequent state updates. This is
not a launcher default and has only synthetic window-state coverage so far.

The Graphics tab selects the default D3D11 renderer, the experimental
Vulkan renderer (see [Vulkan in the launchers](#vulkan-in-the-launchers))
or the CPU reference, internal resolution, GPU or CPU vertex and texture processing, the
persistent pixel shader cache (on by default) and visibility reports
(asynchronous by default). Internal-resolution choices are
**Native (match output)**, 2160p, 1440p, 1080p, 720p and the default
480p guest resolution. These are 4:3 picture heights: for example, 2160p is
a 2880x2160 rendered picture inside a 3840x2160 output. They do not add
widescreen; true Hor+ is not implemented. A picture height above the
output's is box-downsampled to fit, which acts as supersampling; there is no
MSAA or FXAA option. The Graphics tab also chooses mipmaps and anisotropic
filtering. The Experimental tab exposes
window clipping, programmable near-plane clipping, depth and stencil aliases,
and shared GPU presentation. The launcher defaults to Direct3D 11 at 2160p
(4K, `RECOMP_GPU_SCALE=4.5`, which turns on shared GPU presentation),
mipmaps without anisotropy,
asynchronous visibility reports and the shader cache, with experimental
options off or using their existing defaults; existing saved choices are
retained. Settings files from earlier launchers (settings version 4 or
older) stored every option, so they cannot tell the old Synchronous and
cache-Off defaults from a deliberate choice: when they are loaded,
Synchronous becomes Asynchronous and cache Off becomes On. Choose
Synchronous or Off again to keep it; it is then retained. Settings version 5
files (up to release v0.1.3) likewise saved 480p, the old default, as a choice,
so when they are loaded 480p becomes 4K, unless the depth or stencil aliases
are on, which need 480p. The launcher writes the upgraded file back
(settings version 7), so this happens once and a later choice of 480p is
kept, also when RecompLauncher edits the file. Graphical
`build.py` runs also default to D3D11 unless `RECOMP_GPU` explicitly selects
another path. The individual GPU paths have the limitations below.
The planned Vulkan-first default and D3D12 startup fallback are design work
only; Direct3D 11 stays the default and nothing falls back automatically.

The guest-visible EEPROM video preference defaults to NTSC 4:3 480i/60.
Set either option to the exact value `1` before launch to advertise widescreen
or 480p to the title:

```powershell
$env:RECOMP_VIDEO_WIDESCREEN = "1"
$env:RECOMP_VIDEO_480P = "1"
python tools\build.py run --config Release --experimental-tutorial
Remove-Item Env:\RECOMP_VIDEO_WIDESCREEN
Remove-Item Env:\RECOMP_VIDEO_480P
```

Unset variables, `0`, and values other than `1` leave the corresponding mode
off. These flags change the preference returned to guest code; they do not by
themselves change the host window, internal render resolution, presentation
aspect, or title camera. Brute Force reads only the 60 Hz flag, so neither
opt-in is expected to change its picture (static review,
[FINDINGS](FINDINGS.md#2026-12-12-the-title-reads-only-the-60-hz-video-flag));
keep both diagnostic. For that reason the launchers offer no widescreen
setting, and the Game tab says that the game is 4:3.

The console language works the same way outside the launcher.
`RECOMP_LANGUAGE` takes `en`, `de`, `fr`, `es` or `it` (or the console's
numbers 1, 3, 4, 5 and 6); unset means English. The framework also accepts
`ja`, `ko`, `zh` and `pt`, but Brute Force ships none of them and falls back
to English. Any other value is English, with a warning in the log:

```powershell
$env:RECOMP_LANGUAGE = "es"
python tools\build.py run --config Release --experimental-tutorial
Remove-Item Env:\RECOMP_LANGUAGE
```

The tutorial configuration, and so the launcher, delivers the title's
software-method traps through the framework's `RECOMP_PGRAPH_TRAP=1`. This
became the default with the v0.19 rebase and has not yet passed a retail
comparison. To compare it with the previous local trap, set
`RECOMP_PGRAPH_IRQ=1` before launch. The run then turns
`RECOMP_PGRAPH_TRAP` off, because the two are exclusive and setting both
stops the game with an error:

```powershell
$env:RECOMP_PGRAPH_IRQ = "1"
python tools\build.py run --config Release --experimental-tutorial
Remove-Item Env:\RECOMP_PGRAPH_IRQ
```

A `[GPU] trap not serviced in 100 ms; cleared` line in the log means the
framework trap gave up waiting for the title's handler; report it with the
run. The legacy trap stops the game instead.

The Audio tab defaults to **Simple (recommended)**. Launcher settings from
versions 1-3 that selected the old Accurate default migrate once to Simple;
after that migration, explicitly selecting Accurate is retained. Accurate is
labelled experimental.

The launcher defaults to **HUD without additive bloom**. This mode uses the
screen-zero near plane for ordinary and alpha-blended programmable UI draws,
but keeps zero-depth additive draws behind a small positive plane. Positive-
depth additive geometry is unaffected. Version-1 launcher settings that used
the old inherited default migrate to this mode. **Legacy** and **Screen-zero
(HUD and glow)** remain available for comparison. The latter can increase
bloom. HUD-safe and screen-zero modes cannot be combined with
`RECOMP_CLIP_NEAR_Z=0`; their original-hardware fidelity still needs retail
and reference validation.

For the reported excessive bloom, the D3D11-only **Packed depth/stencil
aliases** option is an experimental diagnostic, not a confirmed fix. It
markedly darkened one stationary gameplay view even with shared presentation
off; whether that brightness is correct remains unknown. The user also
observed the HUD and excessive glow disappearing together in the live
window. To isolate the alias's effect, leave shared GPU presentation and
other options unchanged; set the alias option back to Off to restore the
previous behavior. It has no effect on the CPU renderer.

Settings are saved to `settings.json` in the [data folder](#data-folder) on
Save or Play. The chosen values override the corresponding environment variables for
the launched process only; unrelated environment variables are inherited.
An invalid settings file is reported and left unchanged. Choose the build
configuration that matches the most recent build.

### Vulkan in the launchers

Both launchers offer **Vulkan (experimental)** as a renderer. It needs a
graphics driver with Vulkan 1.3; the build supplies everything else. The
launcher sets `RECOMP_GPU=vulkan` with native Vulkan presentation
(`RECOMP_VULKAN_PRESENT=1`). Internal resolution, vertex programs,
visibility reports, mipmaps and anisotropic filtering, upscaling, VSync and
the window options work as on Direct3D 11. These options are disabled for
Vulkan, with the reason shown beside them, and are sent as off:

| Option | Why it is off on Vulkan |
| --- | --- |
| Texture decoding | Vulkan decodes textures on the CPU. |
| Persistent pixel-shader cache | Vulkan's shaders are compiled when the game is built. |
| Shared GPU presentation | Vulkan presents its own frames. |
| Depth texture and packed depth/stencil aliases | Direct3D 11 only while experimental. |

Your saved choices for those options are kept for when you switch back to
Direct3D 11. If Vulkan cannot start, the game stops before it runs; it never
falls back to another renderer. The launcher window then shows the stage and
reason from the game's log, and `--play` prints them and returns exit code
122. Choose Direct3D 11 to play without Vulkan. Retail review of Vulkan
presentation is still open; see [STATUS](STATUS.md).

Settings version 7 adds `hardware_renderer`, which the launcher always
derives from the renderer (`0` for CPU, `1` otherwise) so that RecompLauncher
can grey out the options that need a hardware renderer. An older file gains
it the next time the launcher or `--play` reads it.

## Data folder

Settings, saves, caches and the headless play log share one folder. It is
`%LOCALAPPDATA%\BruteForce` unless `BRUTEFORCE_DATA` names another folder;
when RecompLauncher starts the game, `RECOMPLAUNCHER_DATA` (its `recompdata`
folder inside the game's install folder) is used instead.
`Brute Force.cmd --play --data <folder>` sets it for one run.

| Path | Contents |
| --- | --- |
| `settings.json` | Launcher settings |
| `saves\UDATA\4d53001e`, `saves\TDATA\4d53001e` | Game saves and title data |
| `cache\console` | Sparse console hard-disk partition images and the cache drives |
| `cache\shader-cache` | The optional persistent pixel-shader cache |
| `logs\bruteforce.log` | The game's output from the last `--play` run |

Launches through the launcher window, `--play` and `build.py run` use this
folder. `--isolated-saves`, or a `BRUTEFORCE_SAVE_ROOT`, `RECOMP_SAVE_DIR` or
`RECOMP_GPU_PSCACHE_DIR` set before launch, takes precedence for its part.
Starting `bruteforce.exe` directly keeps the framework's defaults.

On the first launch, saves that are not yet in the data folder are copied
from `%LOCALAPPDATA%\BruteForce\saves` or the earlier location
`%LOCALAPPDATA%\xboxrecomp`. The originals are left in place; once the
game runs from the new folder, delete `%LOCALAPPDATA%\xboxrecomp` yourself
if no other xboxrecomp title uses it. An earlier
`%LOCALAPPDATA%\BruteForce\shader-cache` is moved to `cache\shader-cache`.
`RECOMP_SAVE_DIR` is read as a narrow string, so when the data folder's path
is not plain ASCII, the partition images and cache drives are kept in
`saves` as well.

## RecompLauncher

[`recomplauncher.json`](../recomplauncher.json) lets
[RecompLauncher](https://recomplauncher.com) set the game up and start it.
Releases are source zips: they contain no game files or prebuilt executable,
so setup builds the game on the player's PC from their own disc. The
[build requirements](#requirements-and-build-workflow) apply unchanged:
install Python with the packages in `tools\requirements.txt`, Git, CMake and
Visual Studio 2022 Build Tools before setting the game up.

`Brute Force.cmd` uses the first Python 3.10 or later it can run: `python.exe`
on PATH, then the `py` launcher, so a python.org install works without "Add
python.exe to PATH". The Microsoft Store's `python.exe` alias is skipped. If
neither is found, setup fails with exit code 9009. Close and reopen
RecompLauncher after installing Python so that it sees the new install, then
set the game up again.

Both launcher steps run `Brute Force.cmd` with arguments. Without arguments,
`Brute Force.cmd` still opens the launcher window described above.

- **Setup:** `Brute Force.cmd --prepare --game=<disc image>` runs without a
  window or prompts. It checks the build tools, installs the pinned
  dependencies, extracts or verifies the disc, regenerates only when the
  latest generation no longer matches, and builds Release. It prints
  `progress <fraction> <text>` lines, repeating one every five minutes during
  long stages, and ends a failure with one line naming what to fix. Without
  `--game` it reuses the verified files in `game\disc`, so a later release can
  be rebuilt without the disc. The same step is available as
  `python tools\build.py prepare [--disc <image>]`. When `RECOMPLAUNCHER=1`,
  a pinned download in `.deps` that no longer matches the release is moved to
  `.deps\stale` rather than stopping setup; outside the launcher, setup still
  refuses to replace it.
- **Play:** `Brute Force.cmd --play --config Release --data <folder>` starts
  the same tutorial configuration as the launcher window with the saved
  settings and waits for the game to close, returning its exit code. It
  writes the game's output to `logs\bruteforce.log` in the data folder, or to
  `--log <file>`. Exit code 120 means the build is missing or stale, 121
  means the saved settings are invalid or conflict, and 122 means the
  Vulkan renderer could not start (the reason is printed and in the log).

RecompLauncher passes its own `recompdata` folder as the
[data folder](#data-folder), so a launcher install keeps its settings, saves,
caches and logs with the game. It shows the launcher settings on the game's
page by editing that folder's `settings.json`, without the build
configuration; its Controls group has a Keyboard & Mouse list and a
Controller list, where you press a chip and then the new key or controller
button, and the mouse aim settings (speed and invert Y appear once Mouse aim
is on), and backs up `saves\UDATA\4d53001e` and `saves\TDATA\4d53001e`.
Its ReShade looks are turned off because the game starts through a script.

Pushing a `v*` tag runs `.github/workflows/release.yml`, which drafts a
release with `BruteForce-<tag>-Windows-x64.zip`. The zip holds only tracked
files, with `recomplauncher.json` at its top. Review and publish the draft by
hand, as a full release: RecompLauncher installs the latest full release and
treats pre-releases as betas.

## Tutorial and input path

After building, start a fresh PowerShell session and opt into the tutorial
configuration:

```powershell
python tools\build.py run --config Release --experimental-tutorial
```

This enables graphics, vblank, USB, the staged pushbuffer walker, and PGRAPH
interrupts, and defaults `RECOMP_KEYBOARD` to `1` for the launched process.
Set `RECOMP_KEYBOARD=0` before running to disable keyboard input. The strict
interrupt gate described below is required; an explicitly disabled gate or
disabled IRQ safe points are not supported.

The default keyboard mapping uses arrows for the D-pad, Enter for Start,
Z/X/C/V for Xbox A/B/X/Y, E and Q for Black and White, 1 and 3 for the
triggers, Shift and Ctrl for the stick clicks, WASD (or the keypad's 8/4/2/6)
for the left stick, and IJKL for the right stick. Input comes from the
focused game window. To change it outside the launcher, set
`RECOMP_KEY_<CONTROL>` to up to four comma-separated keys, for example
`$env:RECOMP_KEY_A = "space, mouse1"`; `none` unbinds a control, and a key
named this way leaves the control it had by default. A controller's buttons
move with `RECOMP_PAD_MAP_<CONTROL>` and a positional name, for example
`$env:RECOMP_PAD_MAP_A = "east"` (the right face button), and its sticks
with `RECOMP_PAD_MAP_LEFT_STICK` and `RECOMP_PAD_MAP_RIGHT_STICK` (`left`,
`right` or `none`). `RECOMP_KEY_TRACE=1` prints the keyboard bindings in
effect. Mouse aim outside the launcher is `RECOMP_MKB=1` with
`RECOMP_MKB_KEYS=0` and `RECOMP_MKB_LOOK=direct`, so the mouse only aims,
turning the player by its movement, and the bindings above keep the keys;
without `RECOMP_MKB_KEYS=0` the mouse layer adds its own fixed key and button
layout. Tune it with `RECOMP_MKB_SENS` (a multiplier),
`BRUTEFORCE_MOUSE_DEGREES` (degrees per count, default 0.05) and
`RECOMP_MKB_INVERT_Y=1`; `RECOMP_MKB_TRACE=1` prints the first 200 polls that
saw movement. Without `RECOMP_MKB_LOOK=direct` the mouse pushes the right
stick instead, tuned by `RECOMP_MKB_FULL` and `RECOMP_MKB_SMOOTH`, and turns
no faster than the game's 90°/s. Keyboard tests injected window messages
rather than using a physical keyboard; physical controllers and other campaign
scenes have not been verified. In one probe, the tutorial reported approximately
3.7 flips per second, not a measurement of distinct world-frame FPS.

The benchmark's validated Quick Campaign route presses A at 20, 23, 28, 32,
37, 42, 47, 52, 57 and 62 seconds and Down at 36 seconds, measured from the
first USB report. Its complete value is
`RECOMP_PAD_SCRIPT="20000:a:200,23000:a:200,28000:a:200,32000:a:200,36000:down:200,37000:a:200,42000:a:200,47000:a:200,52000:a:200,57000:a:200,62000:a:200"`.
The benchmark does not accept a high draw count as the tutorial world until
80 seconds after the first observed frame, because a campaign menu can also
reach the old draw threshold and the validated route must finish first.
Timings may still need adjustment on another machine or when audio is enabled.
Leave the variable unset for manual input.

Audio is enabled by default on the command line and in the launcher:

```powershell
python tools\build.py run --experimental-tutorial
```

The default `Simple` mode uses the stereo all-mixbin fold-down and outputs
48 kHz stereo PCM. It is the recommended path after the accurate mode failed
the listening gate for dialogue and gunfire. It also includes a framework fix
that preserves the distinct left/right channels produced when HRTF filters a
mono 3D voice; the previous path copied the left HRTF result into every
route. The host uses eight 512-sample XAudio2 buffers by default for an
85.3 ms maximum queue. It refills at the 3,072-sample (64.0 ms) low-water
mark without increasing that maximum; `RECOMP_AUDIO_BUF_COUNT` remains an
expert override. The launcher can select `Accurate (experimental Xbox DSP)`,
which runs the title's GP and EP programs on xemu v0.8.139's DSP56300
interpreter.

The last long Accurate validation, recorded while Accurate was the default,
ran 164.47 seconds from startup through the observed 421-draw tutorial world
and scripted movement input. It recorded zero host underruns, starvation
events, or refused submissions; every marked startup, cinematics/menu,
tutorial, and gameplay interval was non-silent, with no clipped samples or
recurring 32/256/near-2,048-frame hole candidates. After the default changed,
a bounded boot of the final linked executable with `RECOMP_APU_DSP` unset
selected the stereo fold-down. Those runs used the earlier v0.17 framework;
the v0.18 Simple path subsequently reached Basic Controls in bounded CPU and
D3D11 runs with the new pacing window and no logged underrun or starvation
event. The Accurate path, human listening quality, and longer v0.18
frame-worker behavior remain untested with retail.

A corrected Quick Campaign diagnostic reached the rendered world and
confirmed that Brute Force uses 3D/HRTF voices for gameplay effects. In a
matched fixed/baseline/fixed firing interval, left/right correlation measured
0.415/0.542/0.422 and side-to-mid RMS measured 0.641/0.544/0.636. The three
selected captures reported no starvation, underruns, refused submissions,
clipping, or recurring 32/256-frame holes. These measurements verify channel
routing only. A subsequent gameplay listening pass found the fixed Simple
path improved but not fully correct; further audio work is deferred, and the
remaining symptom has not yet been isolated.

Controls:

- `--no-audio` or `RECOMP_AUDIO=0` disables the APU and host output.
- `RECOMP_AUDIO=1` explicitly enables audio. Unset also means enabled.
- `RECOMP_APU_DSP=fold` selects the default simple stereo path; `xemu`
  selects experimental accurate processing. Unset selects `fold`.
- `RECOMP_APU_DSP_FALLBACK=0` disables automatic fallback when the accurate
  DSP repeatedly cannot keep real time.
- `RECOMP_APU_DSP_THREAD=0` runs the DSP stage on the APU frame thread for
  diagnosis.
- `RECOMP_APU_DSP_TRACE=1` enables the five-second DSP cost and worker-wait
  reports. They are off by default so diagnostic I/O cannot block an audio
  worker.
- `RECOMP_PHYS_RAM_ALIAS=0` disables the framework's default RAM-mirror
  physical names. The accurate DSP then uses a legacy cached-translation
  fallback that cannot distinguish colliding names reliably if another
  translation occurs before an entry is observed; leave aliases enabled for
  normal use.
- `RECOMP_APU_XDSP_PAGES=window` is a diagnostic override that redirects
  low/window-overlapping SGE names, including RAM aliases, to the contiguous
  window; directly addressed high RAM is unchanged. It can select the wrong
  storage and should not be used for normal play.

Invalid `RECOMP_AUDIO` values fail explicitly. The old
`--experimental-audio` argument remains a hidden compatibility alias but is
no longer needed. Audio can change timing relative to older silent runs; the
current diagnostic menu script accounts for the default-on path.

To capture a bounded local WAV for diagnosis, set `RECOMP_AUDIO_WAV` to a
writable file path and `RECOMP_AUDIO_WAV_SECS` to the desired maximum number
of seconds before launching. Captures contain game audio and should remain
private. Automated waveform and host-continuity checks do not replace a
listening pass.

### Audio capture diagnostics

The standalone checker uses only Python's standard library. Capture a WAV
and a separate host log from the **same run**; use a fresh shell and unique
paths so existing captures are not overwritten. For example:

```powershell
New-Item -ItemType Directory -Force analysis | Out-Null
$run = [guid]::NewGuid().ToString("N")
$wav = "$PWD\analysis\audio-$run.wav"
$log = "$PWD\analysis\audio-$run-host.log"
$env:RECOMP_AUDIO_WAV = $wav
$env:RECOMP_AUDIO_WAV_SECS = "30"
$env:RECOMP_AUDIO_HOST = "1"
python tools\build.py run --config Release --experimental-tutorial 2> $log
```

After the run has closed the capture, replace the example ranges below with
the actual marked portions and analyze both files locally:

```powershell
python tools\audio_analysis.py $wav --host-log $log `
  --active "music:48000:480000" --silence "intentional:480000:528000" `
  > "analysis\audio-$run.jsonl"
```

Ranges are optional, repeatable, non-overlapping **stereo sample-frame**
intervals with zero-based, inclusive start and exclusive end indices. Their
labels are arbitrary and must be unique; `START:END` also works and creates a
label. Unmarked gaps remain unlabelled. `--silence` means intentionally quiet,
not necessarily digital zero, and is excluded from active-interval tests.
The checker rejects empty, out-of-range or overlapping intervals and invalid,
truncated, stale-header or trailing-byte RIFF files. It accepts PCM and
extensible PCM only at 48 kHz, stereo and signed 16-bit. A valid header alone
cannot prove the capture finalized gracefully.

The streamed JSON Lines include metadata, event records, per-segment summaries
and a final `audio_summary`. Per-channel RMS is in s16 units and dBFS relative
to 32768; clipping counts samples exactly at -32768 or 32767. `zero_run`
events give the maximal physical run's start and end for each channel and for
both channels zero together, even across label boundaries. Runs of all lengths
are counted; events default to at least 32 frames, or use `--min-zero-run 1`
to emit every run. Per-segment run statistics are split at interval boundaries.

`silent_2048_period` events and `active_2048_periods` count fully zero stereo
periods and their fraction **only within marked active intervals**. Each
interval is partitioned into complete, non-overlapping 2,048-frame periods
starting at its first frame; the final partial period is excluded and counted
separately. No complete periods gives a null fraction, not zero. The sequencer
phase is unknown, so a different alignment can change the fraction; inspect
the full zero runs too. The 32- and 256-frame `hole_candidate` events require
both channels to be exactly zero and nonzero stereo neighbors *within* the
same active interval. They report the sample indices and spacing to the
previous candidate and to the previous candidate of the same length.
Spacings 2,016–2,080 frames inclusive are counted as near 2,048. These are
indicators, not proof that the sound was unintended.

Zero-crossing rates count sign changes between nonzero samples, bridging at
most 31 consecutive exact zeros and resetting at interval boundaries. The
broadband indicator is mean spectral flatness over Hann-windowed 256-frame
samples taken every 4,096 frames within each segment; incomplete windows and
windows with RMS below one s16 unit are excluded, DC is omitted and the power
floor is `1e-12` times the window's mean power. Neither indicator is a
calibrated noise verdict.

`RECOMP_AUDIO_HOST=1` (or `RECOMP_APU_TRACE=1`) enables the actual
`[AUDIO-HOST]` periodic counters; the parser also recognizes `[XA2] underrun
xN` and the supplementary `[APU-IRQ]` count. Snapshot `starves`,
`starved_ms`, `refused` and `underruns` are cumulative, while `wav` and
`played` are submitted and device-consumed frame counts. Event-line counts
are not totals: underrun messages are rate-limited and refusal messages are
capped. Starvation events identify a WAV insertion point; refusal events give
the end index of a refused buffer. Indices beyond a capped WAV can occur.
The WAV tap precedes device acceptance, so a clean WAV cannot rule out
starvation, discarded submissions, or silence inserted by the device.

Missing, incomplete, inconsistent or unsupported diagnostics, a snapshot
ending before the WAV, and non-XAudio2 or mixed output yield an
`inconclusive` host status. `no_events_reported_in_snapshots` is scoped to
the logged snapshots, **not a pass**: there is no complete end-of-run host
summary, the starvation detector has a jitter threshold, and the checker
cannot prove the log and WAV belong to the same run. A successful exit means
analysis completed, not that playback is correct; a listening pass remains
necessary. Invalid arguments/files return a nonzero exit, and a failed stream
may contain partial JSON without the final summary. Processing is bounded by
8,192-frame input chunks, 256-frame spectrum windows, 1,024 marked intervals
and 16,384-character log lines. UTF-8 and BOM-marked UTF-16 logs are accepted.

The focused fixtures use synthetic PCM only. To run them without touching
other pytest temporary runs, choose a fresh private directory inside `analysis`:

```powershell
New-Item -ItemType Directory -Force analysis | Out-Null
$testdir = "analysis\audio-tests-$([guid]::NewGuid().ToString('N'))"
python -m pytest -q -p no:cacheprovider -o tmp_path_retention_count=1000000 `
  -o tmp_path_retention_policy=all --basetemp $testdir tests\test_audio_analysis.py
```

## D3D11, Vulkan, and benchmark diagnostics

```powershell
python tools\build.py run --experimental-tutorial
$env:RECOMP_GPU = "cpu"
python tools\build.py run --experimental-tutorial
Remove-Item Env:\RECOMP_GPU
```

The launcher and graphical `build.py` runs select `d3d11` by default.
`RECOMP_GPU=cpu` selects the CPU rasterizer, the correctness reference;
`RECOMP_GPU=null` is a measurement probe that draws nothing.

`RECOMP_GPU=vulkan` explicitly selects the non-default Vulkan 1.3 bring-up
backend:

```powershell
python tools\dependencies.py --verify
$env:RECOMP_GPU = "vulkan"
python tools\build.py run --experimental-tutorial
Remove-Item Env:\RECOMP_GPU
```

Vulkan continues to use the framework CPU presenter by default. To exercise
the experimental host-owned Vulkan presentation path, enable it explicitly:

```powershell
$env:RECOMP_GPU = "vulkan"
$env:RECOMP_VULKAN_PRESENT = "1"
python tools\build.py run --experimental-tutorial
Remove-Item Env:\RECOMP_VULKAN_PRESENT
Remove-Item Env:\RECOMP_GPU
```

The native path owns its Win32 Vulkan surface and swap chain, preserves the
picture aspect ratio, and uses `RECOMP_PRESENT_FILTER=point` for nearest
scaling or `linear` by default; `fsr1` is accepted and drawn as `linear`. `RECOMP_PRESENT_VSYNC=0` prefers mailbox,
then immediate presentation; the default `1` uses FIFO. Pinned frames,
PVIDEO, and presenter-source capture still upload the supplied CPU pixels.
Invalid option values, missing surface/swap-chain support, and presentation
failures stop explicitly rather than falling back to D3D11 or GDI. The
launcher does not expose this experimental switch yet.

The Vulkan runtime dynamically loads the system `vulkan-1.dll`; an end-user
Vulkan SDK is not required. It automatically prefers discrete, integrated,
virtual, then CPU devices. Set `RECOMP_VULKAN_DEVICE=<decimal-index>` to
require a physical-device enumeration index. An invalid or unsuitable
explicit index fails closed. A suitable device must provide Vulkan 1.3
dynamic rendering, geometry shaders, shader clip distances, precise
occlusion queries and the required color/depth formats.
Native presentation additionally requires `VK_KHR_surface`,
`VK_KHR_win32_surface`, `VK_KHR_swapchain`, source/destination blit
support, and rendering to and sampling `B8G8R8A8` and `A2B10G10R10` images
for its filters; these requirements do not affect the default
CPU-presented route.
`RECOMP_VULKAN_VALIDATION=1` enables Vulkan
validation, but requires `VK_LAYER_KHRONOS_validation` and
`VK_EXT_debug_utils` to be installed; the project does not bundle the
validation layer.

Some D3D11 options have no Vulkan implementation. Setting
`RECOMP_GPU_TEX_DECODE`, `RECOMP_GPU_ANISO`, `RECOMP_GPU_DEPTH_TEXTURE` or
`RECOMP_GPU_STENCIL_ALIAS` to `1` with `RECOMP_GPU=vulkan` stops startup
with `[GPU] explicit Vulkan startup invalid configuration at options:` and
the reason. The game does not switch to another renderer; set them to `0`
or clear them. `RECOMP_GPU_PSCACHE=1` and `RECOMP_GPU_DIRECT_PRESENT=1` do
not apply to Vulkan; they are ignored with a log line. The full table is in
[RENDERING](RENDERING.md#vulkan-option-support).

With `RECOMP_VULKAN_PRESENT=1`, Vulkan presentation scales the picture as
Direct3D 11 does. A frame rendered at `RECOMP_GPU_SCALE` below the window
size uses `RECOMP_GPU_UPSCALE`: Catmull-Rom by default, or FSR 1 with
`RECOMP_GPU_FSR_SHARPNESS`. Above the window size it is box-filtered.
Other frames, such as movies and frames at scale 1, use
`RECOMP_PRESENT_FILTER`: `linear`, `point`, or `fsr1` with
`RECOMP_PRESENT_FSR_SHARPNESS` where the frame is enlarged. So the
launcher's Upscaling choice works the same on both renderers. A sharpness
outside 0 to 2 stops Vulkan startup, where Direct3D 11's presenter logs it
and uses 0.2. Without `RECOMP_VULKAN_PRESENT=1`, frames reach the window
through the framework's presenter, where `RECOMP_PRESENT_FILTER` applies
and `RECOMP_GPU_UPSCALE` does not. This is synthetic-tested on NVIDIA and
AMD but has not yet been reviewed in play.

The current Vulkan milestone supports base clears/draws, CPU-transformed
extended batches, and gathered-input GPU execution of eligible NV2A vertex
programs, plus blend/cull/alpha and depth/stencil state, four sampled
texture stages, level-zero 2D/cube textures by default and supplied mip chains
behind `RECOMP_GPU_MIPS=1`, the full general/final register-combiner
interpreter, precise visibility queries, RGB565 guest conversion, bounded
command submission, exact snapshot-checked texture caching, compatible
full/self/subregion color render-target aliases, and mandatory guest readback.
The default-off native presenter copies completed flip images through a
three-slot ownership queue while retaining that readback. Non-aliased
`LIN_D24S8` stages explicitly sample white, matching the CPU reference's
unsupported-format behavior. Validation-enabled rendering and native-presentation fixtures pass on NVIDIA
and AMD. The native fixture covers exact frame identity, bounded READY-image
coalescing, forced CPU fallback, resize, borderless-fullscreen enter/restore,
fatal surface loss, final composed-image center/bar pixels, and explicit
provider shutdown. This
fixture evidence is synthetic and not a performance result. One operator-
confirmed validation-enabled retail run reached visible Basic Controls
through a 640x480 FIFO swap chain. Opening movies were not observed in that
run or its focused retry because both used `RECOMP_AUDIO=0`. A later bounded
no-script audio-on trace opened both Bink files and produced changing
CPU-owned frames through the native provider. Physical movie review remains
open. Vulkan has also captured the retail Basic Controls state through
the CPU-presented route; the
matched frame has 134 of 307,200 pixels over 8/255 versus D3D11. A reviewed
component overlay places all 134 in animated world content visible outside
the opaque tutorial panel. Three opaque panel regions have zero pixels over
8/255 and maximum channel differences of four to six. This closes that
threshold discrepancy for one stationary UI state, not exact numeric,
movement, movie, fade or wider-scene parity.

Tracked Vulkan color surfaces retain a guest shadow and allocation identity.
If CPU code or PVIDEO changes a clean surface, readback preserves those bytes
and the next partial clear or draw uploads them first. This keeps opening
menu output from being replaced with an earlier black GPU clear. The native
presenter also refuses a retained GPU source while a clean guest-written
surface is pending upload, so the stable CPU pixels win that publication. A guest change while GPU work is
dirty is a reported conflict; the completed GPU frame wins. Periodic
diagnostics include guest uploads, preserves and conflicts. A conflict is not
permission to disable readback:
the retail `0x80000000` range also overlaps staged pushbuffer traffic, and the
executor does not yet resolve the programmed color-DMA object base.

Every 300 successful native presentations, `[GPU-Vulkan-WSI]` reports native
frames, forced CPU frames, CPU frames with no exact source, and coalesced,
forced or stale source drops. The normal 300-flip `[GPU-Vulkan]` line also
reports how many native sources were suppressed because clean guest pixels
were pending upload. Use these bounded counters rather than continuous
capture when diagnosing the opening route.

The Vulkan GPU-VSH path uses one statically compiled interpreter rather than
runtime per-program compilation. The framework supplies exactly the float
inputs each program reads, and programs that write constants retain the CPU
fallback. A geometry stage rejects a whole triangle if any transformed
position or clip distance is non-finite. `RECOMP_GPU_VSH=0` disables the path,
and `RECOMP_GPU_VSH_VERIFY=<n>` reruns every nth accepted batch in a compute
shader and compares its output with the CPU interpreter. Verification is a
slow diagnostic and is inactive unless requested.

Vulkan's native presentation and window clipping remain explicit,
default-off bring-up paths. Vulkan accepts fixed numeric `RECOMP_GPU_SCALE`
values and `RECOMP_GPU_SCALE=native`; native mode follows window changes
only with `RECOMP_VULKAN_PRESENT=1`. On a display scaled above 100%, native
mode follows the window's logical size, not its physical pixels, because the
executable does not yet declare DPI awareness; Windows then stretches the
picture. At 150% scaling, a window 1,276 physical pixels wide renders at
about 851. Vulkan has no direct raw guest-stream vertex
fetch. Surface layout
changes after creation and incompatible render-target overlaps fail
explicitly. The retained matched tutorial capture predates the GPU-VSH path,
so it does not establish GPU-VSH movement, movie, fade, PVIDEO, or full-game
parity.

The Vulkan cache retains at most 2,048 entries and 128 MiB of exact source
snapshots; P8 entries also compare exact palette bytes. Periodic
`[GPU-Vulkan]` lines report flips, draws, clears, readbacks, surfaces,
pipelines, resident textures, cache hits, uploads, mip uploads, visibility
queries and visibility reads. A texture-cache hit does not add a GPU wait;
replacement/eviction waits before destroying potentially referenced images.
With `BRUTEFORCE_PERF_COUNTERS=1`, the paired `[PERF-VULKAN]` line reports
interval CPU time spent in draw setup, vertex copies, texture snapshots and
lookups, exact comparisons, uploads, descriptor/command recording, readback,
submission waits, visibility reports and fence polling. `bench.py` stores
those fields in `runtime_diagnostics.vulkan_intervals` together with
`end_flip` and `interval_flips` from the immediately preceding
`[GPU-Vulkan]` report. An unmatched report does not shift subsequent
intervals. This allows one Vulkan-only diagnostic run to replace repeated
operator-driven comparison runs while locating a bottleneck.
`report_deferred` counts polls skipped because the oldest asynchronous report
was still unsubmitted and younger than its existing 0.25 ms flush deadline;
the periodic Vulkan diagnostic reports the cumulative form as `deferred
report polls`.

For that single-run diagnostic, keep capture and sampling off and enable only
the built-in counters:

```powershell
python tools\bench.py --scene movement --runs 1 --retries 0 --threads 4 `
  --no-profile --readiness manual --no-auto-panels `
  --ready-state "Basic Controls popup fully visible at the initial tutorial spawn; no cinematic or briefing" `
  --variant "vulkan:RECOMP_GPU=vulkan,RECOMP_GPU_MIPS=1,RECOMP_GPU_ZPASS=async,RECOMP_AUDIO=0,BRUTEFORCE_PERF_COUNTERS=1"
```

This requires one Basic Controls confirmation. It is phase attribution for
the existing movement gap, not another renderer comparison or performance
acceptance run.
Without a launcher, synchronous precise visibility remains the executable's
default; the launchers select asynchronous reports. Set
`RECOMP_GPU_ZPASS=async` to select the exact ordered asynchronous report path;
it never fabricates a count and retains bounded backpressure. D3D11 remains
the graphical default and retail comparison path
until native presentation, wider parity, stability and performance gates pass.

The D3D11 renderer uses the D3DCompiler runtime
(`d3dcompiler_47.dll`, part of Windows 10 and 11). `RECOMP_GPU_VSH=0` keeps
vertex programs on the CPU. `RECOMP_GPU_VSH_VERIFY=<n>` compares every nth
GPU-program batch with the CPU interpreter; fully culled batches are logged
as skipped because they have no GPU vertex output. Missing or failed readback
and interpreter failures also report skips, capped at 16 messages.
`RECOMP_GPU_VSH_GS_CLIP=0` leaves clipping of GPU-program triangles to the
hardware, which paints ground passing under the camera in the fog colour on
some frames; it is only a comparison switch.
`RECOMP_GPU_SHADER_DIAG=1` logs at most 32 vertex-program queue, compilation,
ready/failure or prolonged-pending events; unset or `0` leaves it off and
other values reject D3D11 initialization. It does not force synchronous
compilation or change submission ordering. Common uncompressed and
paletted textures are decoded on the GPU; `RECOMP_GPU_TEX_DECODE=0` keeps
their CPU decoder for comparison. Compressed textures can be uploaded
directly. Set `RECOMP_GPU_TEXLOG=1` to log texture uploads locally.
The D3D11 texture cache compares saved source and palette bytes on each
ordinary cache use; retained snapshots have a 128 MiB budget, excluding
transient copies and GPU resources. Checked guest copies reject inaccessible
or guarded pages, changed tracked allocation identities, known-short ranges,
and mapping resets; they do not consume the guard-page flag. One instrumented
reviewed campaign
measured exact comparison at 0.832 ms/flip over fully contained periodic
intervals; this is diagnostic overhead in one scene, not a general cost
bound. `RECOMP_GPU_TEX_CACHE_APPROX=1` restores the old approximate checks
for diagnostics, but can leave rewritten textures stale. Nonlinear
multi-level declarations always use exact snapshots, including when a short
chain falls back to level zero, even when that option is enabled.
The exact descriptor lookup uses its collision-safe index by default.
`RECOMP_GPU_TEX_INDEX=0` selects the former complete linear scan and disables
index maintenance for matched performance diagnostics; `1` explicitly
selects the index. Both modes retain the same exact descriptor, allocation,
source and palette checks. Other values reject D3D11 initialization. The
linear path is not a compatibility fallback or a launcher setting.

Guest mipmaps are a D3D11/Vulkan switch. Anisotropy is a separate
D3D11/Vulkan enhancement on top of them. Both accept only `0` or `1`; the executable
and benchmarks default both to `0`. The launcher's Graphics tab sets them
through one choice: Mipmaps (`RECOMP_GPU_MIPS=1`, the launcher default),
Mipmaps + 8x anisotropic (both `1`), or Off. Neither is yet checked against
the console. Outside the launcher, set them directly:

```powershell
$env:RECOMP_GPU_MIPS = "1"      # upload and sample supported guest mip chains
$env:RECOMP_GPU_ANISO = "1"     # optional 8x enhancement for eligible mipped samplers
python tools\build.py run --experimental-tutorial
Remove-Item Env:\RECOMP_GPU_MIPS, Env:\RECOMP_GPU_ANISO
```

`RECOMP_GPU_ANISO=1` alone is inactive and reports why. On Vulkan it needs
the `samplerAnisotropy` device feature, which current desktop drivers provide;
a device without it fails startup with that reason. With mips off, D3D11, Vulkan and the unchanged CPU reference
continue to sample level zero. With mips on, D3D11 and Vulkan sample supplied
swizzled, P8 and BC 2D/cube chains using the programmed min/mag/mip filters,
LOD clamps and bias. This intentionally can differ from the CPU reference. No
missing levels are generated; linear textures and render-target aliases remain
at level zero. Depth/stencil aliases reject multi-level declarations.
Unreadable or known-short chains may fall back to level zero if that is safe,
otherwise they are rejected. `[GPU-MIPS]` reports these fallbacks (once per
texture and reason), approximated or unknown filters, and Vulkan multi-level
uploads. On D3D11 it also prints a census with each 10-second statistics
line: sampled bindings, how many declare lower levels, request mip filtering,
can reach a lower level under their LOD clamps, and are given one, with
distinct texture counts and multi-level uploads;
`RECOMP_GPU_TEXLOG=1` reports D3D11 declared `levels` and the number
`uploaded`. One stopped Vulkan legacy-navigation probe reached the wrong
multiplayer menu but did upload one supplied six-level BC chain without a
validation error. That proves title data reached the path, not correct scene
selection, matched output, VRAM headroom or performance. These options are
not recommended as defaults.

The benchmark's legacy menu script deliberately sends A presses through the
intro movies. A movie file opening without remaining visible in such a run is
not a playback failure or a playback validation result. Use a direct run or
manual readiness when validating movies. Manual readiness removes
`RECOMP_PAD_SCRIPT`. Keep `RECOMP_AUDIO=1`: the title skipped its Bink movies
in two audio-off native runs, while a bounded audio-on run opened both files
and produced changing movie-route frames. The benchmark rejects a manual
movie/Bink/cinematic readiness state paired with `RECOMP_AUDIO=0`.

`BRUTEFORCE_PERF_COUNTERS=1` enables detailed title and renderer performance
diagnostics. Approximately every ten seconds, the normal D3D11 statistics
are followed by interval reports for:

- `guest_word` and `readable_guest_range` calls, accepted and rejected
  ranges, total validation time, `VirtualQuery` calls, failures, traversed
  regions and query time;
- texture-key lookups, linear probes, key hits and misses;
- exact source and palette spans submitted to comparison, exact hits and
  comparison time;
- snapshot copies and bytes, rewrites, entry and snapshot evictions,
  failed-upload discards and unsupported-cache hits.

Vulkan additionally reports per-300-flip wall time and, with this switch,
draw setup, uploads, descriptor updates, command recording, mandatory
readback, queue/fence waits, asynchronous report submission, completion scans
and fence-status polling. The caller attribution used by the detailed switch
performs checked guest reads and can make `NtQueryVirtualMemory` prominent in
profiles. Instrumented rates are diagnostic only.

The switch accepts only `0` or `1` and is off by default. It adds QPC reads
and atomic aggregation in the measured paths, so use it to identify work in
a controlled diagnostic run, keep it fixed within any comparison, and retain
an uninstrumented baseline. The standard renderer line separately labels
bytes hashed by the unsafe approximate texture-cache mode; it is not an
exact-comparison or snapshot-copy estimate. For compatibility with existing
report parsers, checked texture and colour-shadow copies contribute to the
`readable_guest_range` call/time counters without issuing `VirtualQuery`;
depth-seed checks can still query pages. Compare counters across versions
with that change in meaning in mind.

The framework CPU decoder and D3D11 P8 path use the programmed 32, 64, 128
or 256-entry palette; an out-of-range index fails deterministically instead
of reading beyond it. The CPU rasterizer retains its failed-sample fallback.
Actual hardware behavior for such indices remains unknown. Compatible exact
colour-surface aliases are reconciled with guest writes; a currently bound
target is sampled from an ordered GPU copy, while conflicting or ambiguous
GPU-dirty overlaps reject the draw. This is not a general guest-write
synchronization contract. A changed colour layout may continue rendering, but
its alias is rejected until a full clear or readback if old GPU-owned contents
or conflicting writes make ownership uncertain. Short-pitch GPU aliases are
also rejected rather than sampled from stale data.

Colour-clear mirrors and readback use checked guest-surface writes; failures
are reported with bounded diagnostics. A failed or partial mirror leaves the
GPU contents unresolved and blocks its alias. If write access is restored
before the flip, a successful full clear or readback can resolve the surface.
Failed or raced tracked readback stops the process before the flip is reported
complete; a retry then requires a new run. Existing guards are preserved by the
preflight read, but concurrent reprotection is not atomic and can still
consume a newly installed guard or leave partial writes.

`RECOMP_GPU_TEXTURE_BOUNDS=1` is an experimental strict diagnostic. It
requires explicit logical suballocation registrations from framework owners
for source and palette spans, including eligible colour aliases; unregistered
spans are rejected. Registered colour-surface identities are also tracked
across logical-range reuse. Unset or `0` retains compatibility with unknown
suballocations; other values reject D3D11 initialization. No title
registrations are assumed, so enabling it alone can reject ordinary game
textures. In either mode, byte snapshots do not make unsynchronized concurrent
writes transactional, and owners must unregister logical ranges before reuse.
Device loss in the renderer or separate
presenter is reported and stops execution rather than reporting GPU work as
complete. Synthetic fault injection covers both; actual loss races and
device recovery have not been validated.

`RECOMP_GPU_SCALE=native` renders the D3D11 path at the current 4:3 picture
inside the output window. A numeric value selects physical pixels per
640x480 guest pixel; the launcher presets are `1`, `1.5`, `2.25`, `3` and
`4.5`. Numeric values from 0.5 through 10 are accepted when their resulting
resources fit the 16384-pixel dimension limit. With `RECOMP_GPU=vulkan`,
Vulkan renders at the selected size, returns a box-downsampled 4:3 guest
picture, and with `RECOMP_VULKAN_PRESENT=1` presents the physical image.
Vulkan native mode follows the native presentation window; with CPU
presentation it stays at its initial scale of 2. A native scale change
clears depth/stencil surfaces until the game redraws them, as on D3D11.
Scaled Vulkan rendering has passed synthetic fixtures but has not been
validated in retail play.
`RECOMP_GPU_OUTPUT=WxH` can provide a fixed diagnostic output only with
`RECOMP_GPU_SCALE=native`; otherwise native mode follows window and
fullscreen changes through a scale epoch. Use decimal dimensions with a
lowercase `x`, such as `3840x2160`; the largest 4:3 picture *inside* those
dimensions must produce a scale from 0.5 through 10. Thus `3840x2160`
selects a 2880x2160 picture at 4.5x, and a portrait `1080x1920` selects
1080x810 at 1.6875x. The launcher removes an inherited
`RECOMP_GPU_OUTPUT` for its non-Native presets so that a fixed preset does
not conflict with a diagnostic Native setting.

If a native resize cannot allocate its resources, the `[GPU-SCALE]` or
`[GPU-D3D11]` diagnostics identify the failure; the last working scale and
resources remain active and a later frame can retry. A busy shared frame
also defers the change until it is safely released. A non-timeout shared
mutex ownership error or a removed/reset device stops execution with a
diagnostic; neither is automatically recovered. This does not silently lower the
requested scale. Resized colour targets retain their contents, but
changed-size depth/stencil targets are recreated with undefined contents
until the guest clears or regenerates them. Native resizing during retail
gameplay has not been validated for that requirement.

Scaled colour and depth targets retain guest-logical dimensions separately
from their physical resources. Clear rectangles, scissors and window clips
are mapped to physical pixels. Render targets remain directly sampleable,
and the completed frame is box-filtered back to guest size before the
mandatory CPU readback. The shared presenter receives an independently sized
GPU frame; its final pass uses an exact copy, box downsample or Catmull-Rom
upscale to fit the output picture. Visibility-query samples are normalized
back to guest-pixel units. Scale 1 keeps the prior allocation and readback
paths and remains the default.

`RECOMP_GPU_UPSCALE=fsr1` (experimental, D3D11 only) replaces that final
Catmull-Rom upscale with AMD FidelityFX Super Resolution 1. Its EASU pass
upscales with edge-adaptive filtering, and its RCAS pass then sharpens.
`RECOMP_GPU_FSR_SHARPNESS` sets RCAS's strength in stops: 0 is the
sharpest, each stop halves it, the default is 0.2, and the maximum is 2.
The default `RECOMP_GPU_UPSCALE=catmull` is unchanged. FSR applies only
when the rendered picture is smaller than the output picture, for example
the 1080p preset on a 4K display or 720p on a 1440p display. It does not
apply to a resolution at or above the output, which is copied or
downsampled as before. Without `RECOMP_GPU_SCALE` it is inactive and says
so at startup. It changes only presented pixels. Guest readback, the CPU
reference and captures of guest surfaces are not affected. Other values of
either option stop startup with a `[GPU-SCALE]` diagnostic. Vulkan checks
both options but keeps its own filter.

The CPU renderer and the 480p preset are stretched by the framework
presenter instead. `RECOMP_PRESENT_FILTER=fsr1` (toolkit patch 0059) gives
that stretch the same EASU and RCAS passes, with
`RECOMP_PRESENT_FSR_SHARPNESS` (same range and default). It too applies
only to a frame it enlarges. It needs Direct3D feature level 11_0. If its
shaders or textures cannot be made, the presenter says so and uses linear.
An unrecognized `RECOMP_PRESENT_FILTER` or sharpness value is reported and
replaced by `linear` or 0.2. It does not stop startup, as the presenter
always accepted any value. The Vulkan presenter accepts `fsr1` and keeps
linear.

Both launchers set all four variables from one Display choice, **Upscaling**:
Smooth (the default: linear and Catmull-Rom), Sharp pixels (point, and
Catmull-Rom on the GPU) or FSR 1. **FSR 1 sharpening** sets both sharpness
variables, from 0 (sharpest) to 2. FSR has not been reviewed in retail play.
From the command line:

```powershell
$env:RECOMP_GPU_SCALE = "2.25"      # 1080p picture
$env:RECOMP_GPU_UPSCALE = "fsr1"
$env:RECOMP_GPU_FSR_SHARPNESS = "0.2"
$env:RECOMP_PRESENT_FILTER = "fsr1" # 480p and CPU-renderer frames
$env:RECOMP_PRESENT_FSR_SHARPNESS = "0.2"
```

Two D3D11 diagnostics, both off by default, help compare the filters.
`RECOMP_GPU_UPSCALE_TIMING=1` times the final resolve with GPU timestamp
queries, without waiting for them, and adds a `[GPU-SCALE] presented resolve
GPU time` line to each 10-second statistics report. It gives the mean and
maximum for each pass used (copy, box, catmull or fsr1).
`RECOMP_GPU_UPSCALE_CAPTURE` names an existing directory. On every Nth
upscaled frame (`RECOMP_GPU_UPSCALE_CAPTURE_EVERY`, default 600), it writes
three 24-bit BMPs: the rendered picture, and that same picture upscaled by
Catmull-Rom and by FSR 1 at the selected sharpness. It also adds a row to
`index.csv` with each filter's GPU time on that frame. Because both filters
run on one frame, each pair matches exactly, whichever filter is presented.
It stops after `RECOMP_GPU_UPSCALE_CAPTURE_MAX` captures (default 16). Each
capture waits for the GPU, so a capturing run is not a benchmark. Keep the
images local.

Bink opening movies write decoded pixels directly into the guest colour
surface rather than using PVIDEO or D3D11 draws. Keep `RECOMP_AUDIO=1` when
validating them: disabling the runtime APU caused this title to skip the
movie files entirely in a bounded no-script comparison. The D3D11 backend keeps a
logical guest shadow, mirrors full colour clears, and uploads detected CPU
writes before the first GPU overlay draw or at flip. The upload is scaled into
the physical render target before shared presentation. A detected CPU write
that races unresolved GPU colour work is reported and does not overwrite that
GPU frame.

Selecting a scaled or native resolution enables shared GPU presentation.
Explicitly setting `RECOMP_GPU_DIRECT_PRESENT=0` with an active scale is an
error because a guest-sized CPU frame cannot carry the higher-resolution
result. Experimental depth-texture and packed-stencil aliases are rejected in
scaled modes. A narrower scale-two packed-stencil fixture passed, but a 4.5x
retail comparison later omitted the player model with the alias enabled and
showed it in the otherwise matched alias-off control. The renderer and
launcher now fail closed on that combination. The CPU renderer remains at
guest resolution.
The complete synthetic D3D11 matrix passes 423 cases (2026-12-15) with WARP and RTX 5070
hardware enabled, including CPU-written frames with and without a GPU overlay
at scale 1 and scale 2.
Focused synthetic WARP and hardware fixtures also exercise native resize
failures, retry and visibility normalization; a hardware fixture resizes a
hidden presenter window. An earlier bounded retail 4.5x run captured visible
Microsoft, Digital Anvil, and intro-montage frames with zero guest/GPU
conflicts. No matched gameplay, performance, VRAM, native-4K-display or
original-hardware validation has been completed.

`RECOMP_GPU_PSCACHE=1` enables the persistent combiner pixel-shader cache.
Both launchers turn it on by default, so scenes already seen do not pause to
compile their shaders again; the executable started without a launcher, and
benchmarks, leave it off unless it is set. After a shader
has compiled successfully, later launches can reuse its bytecode from
`cache\shader-cache` in the [data folder](#data-folder) (or
`%LOCALAPPDATA%\BruteForce\shader-cache` when the executable is started
directly); vertex and other shaders still
compile as before. The key covers the generated HLSL, compiler binary,
source name, entry point, target, and compile flags. Files have bounded sizes,
checksums, and atomic replacement. A blocked replacement is retried briefly;
an existing entry is accepted only if its key, checksum and bytes match the
newly compiled shader. Other publication errors, damaged entries and
unavailable directories are logged; the shader still runs from the compiled
bytecode. For diagnostics,
`RECOMP_GPU_PSCACHE_DIR` can name an existing directory; use an absolute path
because each boot has its own working directory. Delete the cache directory
to discard the derived bytecode. Synthetic cold/warm tests preserved the
same output; small differences in content-matched tutorial captures remain
unexplained. The final-generation title comparison does establish the
intended warm-start effect: cold compile-and-create requests reached
30.623 ms, while warm lookup-and-create requests reached at most 0.535 ms.
Stationary and movement flip throughput did not show a corresponding
steady-state gain. The title captures were visually matched but not
byte-identical or frame-locked; that output-identity gate remains open. The
launcher default follows a player report of compile pauses and a user
decision on 2026-11-29 ([findings](FINDINGS.md#2026-11-29-player-report-variable-frame-rate-and-exit-crash)).

`RECOMP_GPU_ZPASS=async` enables asynchronous GPU visibility reports. Both
launchers select it by default; the executable started without a launcher,
and benchmarks, use synchronous reports unless it is set. The synchronous path
stalls the game thread on the GPU for each report read (2.0–2.6 s of every
10 s in one player's world scenes). D3D11 and Vulkan preserve ordered
publication and bounded backpressure, and their synthetic hardware fixtures
pass. A reviewed six-run campaign found no visibility artifact and an 11.7%
throughput gain, but the title's overall performance gates remain open.

`RECOMP_GPU_DEPTH_TEXTURE=1` enables experimental `LIN_D24S8` depth-texture
aliases on D3D11. It only accepts exact matches to GPU-created D24S8 surfaces
with matching linear layout, dimensions and pitch. New eligible surfaces
are seeded from checked guest memory, including row padding and allocation
identity. A changed clean owner is recreated and reseeded; a changed
GPU-dirty owner, guarded/short span or conflicting overlap is rejected.
A stable full-surface clear of both depth and stencil can rebaseline a live
owner; partial or single-plane clears cannot. Sampling a currently bound
depth target uses a GPU snapshot; PROJECT2D and PROJECT3D apply the shadow
comparison function on extended draws; base draws only support PROJECT2D.
Partially overlapping aliases, depth cubes, multiple mip levels and other
depth formats remain unsupported. Draws using rejected depth aliases or stage
modes are skipped with a diagnostic. The option is off by default and has not
established original-hardware equivalence. It cannot be combined with an
active render scale. With this option on but packed-stencil aliasing off,
a `0x41` texture over tracked depth is rejected rather than reading
potentially stale guest bytes; with both options off, legacy behavior remains.

`RECOMP_GPU_STENCIL_ALIAS=1` separately enables experimental packed D24S8
sampling when a `0x41`, `0x12` or `0x1E` texture exactly aliases a tracked
GPU depth surface. The GPU rebuilds, in a filterable texture, the channels
the texture decoder would read from the guest's depth/stencil word. For
`0x41` that is R = depth high, G = mid, B = low and A = stencil. For `0x12`
it is A = depth high, R = mid, G = low and B = stencil, and `0x1E` forces
A to 255. Depth and stencil must each be initialized; unsupported overlaps
are rejected rather than read from stale guest memory, including recognized
physical and tiled RAM aliases and unsupported formats over tracked depth.
Ordinary non-overlapping `0x41` textures are unchanged. Read-only draw
states preserve a packed conversion; potentially writing draws invalidate it
even when no fragment ultimately writes. The same conservative guest-span
checks apply; conflicting partial aliases remain unsupported. A synthetic
replay of the traced bright-pass state shows
how stale stencil bytes could exaggerate glow. A matched native xemu Basic
Controls comparison reduced pixels differing by more than 8/255 from
43.4320% to 3.7119% when the alias was enabled; this establishes that state,
not sun-facing gameplay or complete original-hardware fidelity. This option
cannot be combined with an active render scale. The retained scale-two
synthetic experiment is not a supported mode: in a later 4.5x retail spawn
comparison the player was absent with the alias on and visible with it off.

Neither alias switch establishes a synchronized guest-write/read contract.
Same-value writes, concurrent writes after a check, unregistered
suballocations and guest reads of GPU-owned depth can evade detection. The CPU
reference cannot decode `0x2E`, reads `0x41` from guest bytes, uses a separate
float depth buffer and does not model stencil. Audit format bindings alone do
not prove sampling or visible effects.

`RECOMP_GPU_DIRECT_PRESENT=1` lets the D3D11 renderer hand a finished
32-bit GPU surface, whose dimensions may differ from the guest framebuffer,
to the D3D11 window presenter through a bounded shared texture. Pinned
framebuffers and PVIDEO overlays use the CPU-composited frame instead. By
default tracked surfaces still read back on flips. CPU-written Bink frames
are first synchronized into the GPU surface and remain eligible for the
scaled shared route. The option is off at 480p and is enabled
automatically for scaled modes, including the launcher's default 4K.

`RECOMP_GPU_SKIP_CLEAN_READBACK=1` is a separate, default-off environment
experiment, not a launcher setting. For an unscaled, native-size 32-bit
surface only, it skips the copy when guest memory is already known to match
the clean GPU image; dirty surfaces, scaled surfaces and 16-bit surfaces
still copy. Initial seeds and guest CPU writes also use normal readback after
the upload; later unchanged frames may elide it. Clear and readback snapshots
are checked for matching bytes, including a recheck after the GPU wait. Setting
`RECOMP_FRAME_STATS`, `RECOMP_FB_DUMP`, `RECOMP_FB_DUMP_FLIPS` or
`RECOMP_PRESENTER_CAPTURE` forces normal readback. CPU presentation and
screenshots continue to use coherent guest pixels. This is not on-demand
guest-read interception or a proven title performance improvement: tracked
surface flips still wait for GPU completion, and arbitrary concurrent guest
write timing remains unverified. Set the option to `0` or unset it for the
reference behavior; other values are rejected.

The renderer also limits submitted GPU work to two event-query batches,
checkpointing at flips or after 128 renderer operations and waiting when
full. This is separate from the presenter's one-slot shared frame. It does
not skip PFB flushes, semaphore releases, visibility reports or flip holds.
Device removal and unrecoverable runtime presenter resource/ownership errors
are fatal and report the operation and result. Missing or exhausted required
draw states also stop rather than rendering with incorrect defaults; restart
rather than relying on automatic recovery. Initialization and non-device
shared-open failures retain their normal CPU/GDI fallbacks.

The D3D11 renderer respects partial color, depth and stencil clear rectangles
instead of clearing the whole target for each strip. When a registered backend
owns both drawing and clearing, the executor no longer redundantly clears its
software depth buffer; CPU and incomplete-backend paths retain that clear.

`python tools\bench.py` boots the tutorial with isolated saves and a fixed
input script and measures the stationary and movement scenes; see
`python tools\bench.py --help` and `docs/PERFPLAN.md`. Results stay under
`analysis\bench`. `RECOMP_FRAME_STATS`, `RECOMP_GPU_CENSUS` and
`BRUTEFORCE_PROFILE` are the per-flip statistics, feature census and sampling
profiler it uses. `--scene movement --capture` collects both stationary and
movement measurements and stationary flip-time captures in the same run. Summaries
report failed attempts separately from failed runs, including retries.
`--scene movement --capture-movement` also captures guest-surface flips at two
scripted movement points. They may differ from presented frames, and this
diagnostic can perturb the measured frame rate.
`--trace-frame --trace-after 5` traces a frame five seconds into movement.
When captures and `--census` are combined, periodic reports remain enabled
to write the census. The harness sets `RECOMP_FB_DUMP_FLIPS_ONLY=1` to
suppress report-time and after-draw dumps in the numbered capture sequence;
the unnumbered `hold` dump may still be mid-frame. Use numbered flip captures
for image comparisons.
Results also count pixel hashes matching a solid-black 640×480 four-byte image
with alpha 0 or 255. This is a diagnostic, not a detector for every black or
dark frame; intentional fades can match too. Pixel-distinct fps, including HUD
changes, is not necessarily distinct world fps.

Every successful `--scene movement` collection is marked `inconclusive` in
`result.json` and `summary.json` and exits with status **2**, even if its data
were collected successfully. Failed collection exits **1**. Hash metadata
reports bounded unclassified black/unchanged intervals, not a cause or a
success-shaped world rate. Record these exit codes in automation rather than
treating 2 as a renderer crash.

`--capture-world` records movement flips for later review and names each
`holdNNNNNNNNNN.bmp` with the corresponding `flip` in `frames.csv`. These are
guest-surface snapshots, not proof of what the window displayed: overlays,
pinned surfaces and direct GPU presentation can differ. The timestamp is
recorded after the synchronous dump, and continuous capture affects timing.
Legacy numbered dumps do not carry flip IDs. Review the scene, HUD exclusions,
alignment and presented-image source using the manifest documented in
`tools\bench_world.py`; unlabeled changes are not world-frame FPS.
The reviewed D3D11/Vulkan movement pair demonstrates the intended workflow:
contact sheets covered every consecutive capture, the HUD-free
`[160,120,480,180]` ROI was validated, timestamps were copied from
`frames.csv`, and `--analyze-world` accepted zero unknown frames. The
manifest still states that its source is guest-surface output, not compositor
or physical-display capture. Do not compare the resulting rates as
performance; continuous BMP capture changes timing and can delay controller
dispatch.
The fixed movement script moves the character only before measurement, presses
Y to skip the HUD tutorial-choice panel, then starts the measured window after
that choice has settled. The measured 40-second segment alternates camera
input without moving the character, because forward movement can enter a
letterboxed tutorial cutscene at a frame-rate-dependent time. The final
camera command begins 45 seconds after the input clock starts, 25 seconds
into measurement; its three-second hold ends at 48 seconds, leaving an
approximately 12-second stationary-camera animated-world tail. The former
49- and 53-second reversals were removed because live-file commands are not
consumed until the guest next polls the pad. This keeps panel dismissal and
scene content fixed rather than relying on adaptive A presses; captured runs
must still be reviewed to confirm the panel and cutscene are absent.

With `--readiness manual`, input dispatch and movement/profile/capture
boundaries use the same controller-monotonic clock. Frame CSV rows may arrive
at the controller in buffered batches and are evidence, not the manual
scheduler clock. Each result records
`input_timing.dispatch_clock=controller_monotonic`. Runtime pad
acknowledgements must still be compared: `RECOMP_PAD_LIVE` has no timestamp
field, so a title poll gap can delay consumption even when controller dispatch
was on time.
Offline analysis uses a separately completed manifest:

```powershell
python tools\bench.py --analyze-world path\to\reviewed-labels.json
```

Labels `intentional_fade` and `intentional_solid` require explicit review;
solid images labelled as such must actually be solid. Output categories
`known_black`, `dark_unknown`, `solid_unknown`, and `unchanged_unknown`
remain unclassified.
The dark heuristic means every RGB channel of the whole image is at most 16,
not that the world or character is missing. The report lists up to 64
unclassified intervals plus the omitted count; its durations are observed
endpoint spans, not inferred time after the last flip.

When every frame is classified, the review metadata is complete and at least
one world change is verified, the offline analyzer reports reviewer-asserted
world changes per second plus
baseline-to-change and change-to-change frame-time percentiles and a 1% low.
Static-world and HUD-only flips remain inside those intervals. Fades, invalid
frames and unreviewed gaps break the cadence, and a trailing incomplete
interval is not counted as a completed world frame. This analyzer exits **0**
for `reviewer_asserted`, **2** for `inconclusive`, and **1** for invalid input.
Review assertions do not prove physical scanout or independently establish
which pixels reached the display.
Phase frame metrics include `frame_ms_max` as well as p50, p90, p99, and the
1% low. Structured runtime diagnostics summarize cache compile and hit counts,
total time, and maximum request time from `[GPU-PSCACHE]` events. Cold compile
timing excludes cache writes; warm hit timing includes lookup and pixel-shader
creation. Multi-second loading transitions can dominate a whole-run maximum,
so do not report that maximum as a shader hitch without event evidence.
On Vulkan, `vulkan_pipelines` gives the count, total time and maximum time of
graphics-pipeline creation. It also lists each `[GPU-Vulkan-PIPELINE]` event
with its flip, so a creation during play can be told apart from one at load.

Use `--profile-callers` for a complete G3 diagnostic. It enables the
profiler's more expensive stack walk and attributes kernel waits to their
first executable caller. The benchmark counts the two known guest GPU polls
and kernel waits attributed to those polls, the PFB event wait, and the
segment queue-space/lock wait helper as GPU/NV2A wait time; other game-thread
kernel waits are reported separately. Without this option,
`gpu_wait_pct` is a direct-poll lower bound rather than a complete G3 result.
Structured D3D11 interval diagnostics also retain synchronous visibility
reads and wait time, asynchronous reports written, and polls that found the
oldest report pending. Older logs without the two asynchronous fields remain
parseable and mark those values unavailable. A zero synchronous wait in
async mode means completion moved to report polling; it does not establish
zero report-processing cost or correct report order.

For an A1 request audit, pass `RECOMP_GPU_AUDIT=1` on the benchmark variant.
The harness owns the report path and writes `gpu_audit.csv` inside each
attempt directory, including retries. It records both the enable value and
resolved path in that attempt's metadata and fails the attempt when the
post-window report is missing or incomplete. Do not pass
`RECOMP_GPU_AUDIT_FILE` in a variant: one shared path could let attempts
overwrite each other and is rejected. Audit CSVs can contain guest addresses;
keep them local. `batch_geometry` and `post_clip_triangles` distinguish CPU
post-clip output from GPU pre-clip submissions; non-dropped visibility is
unknown. Dropped `batch_geometry` rows, `unsupported_state` and
`recent_method_for_drop` provide bounded temporal context, not evidence that
a method caused a visible defect.
`cpu_depth_binding` counts exact current-zeta addresses at request time, not
successful texture samples.

The default-off E1 camera diagnostic uses:

```powershell
$env:BRUTEFORCE_CAMERA_TRACE = "1"
$env:BRUTEFORCE_CAMERA_TRACE_LIMIT = "256" # 1..4096
$env:BRUTEFORCE_CAMERA_TRACE_EVERY = "1"   # sample every Nth call
.\build\Release\bruteforce.exe
```

It writes bounded `[CAMERA-TRACE]` JSON lines to standard error. Records
include caller and entry state, input/output projection matrices, and
explicitly labelled candidate owner, camera and viewport fields. `null`
means the value was unreadable or inapplicable; `hyp_*` and `*_candidate`
fields are not verified ownership. The trace does not change the matrix.
Keep the log local, and unset all three variables for normal runs. A build
containing a changed `src/recomp_manual.c` fingerprint must be regenerated
before a retail trace.

For a separate Windows diagnostic, `RECOMP_PRESENTER_CAPTURE` records the
GDI or CPU-upload D3D11 presenter's converted input and its API result.
Use a new capture directory and a new statistics filename under an existing
parent, then close the framebuffer window and verify after the process exits:

```powershell
$env:RECOMP_FB_WINDOW = "1"
$env:RECOMP_PRESENTER_CAPTURE = "C:\local-captures\run001"
$env:RECOMP_FRAME_STATS = "C:\local-captures\run001-stats.csv"
# Launch the title and close its framebuffer window when finished.
python .deps\xboxrecomp\tools\validate_present_capture.py `
  "C:\local-captures\run001" --stats "C:\local-captures\run001-stats.csv"
```

This opt-in writes and flushes an image for every presenter submission; it
can consume several GiB per minute and perturb timing. It is not a benchmark
or a screenshot and is not yet integrated with `--capture-world`. Direct
shared-GPU presentation and SDL are rejected rather than substituted;
pinned frames cannot be aligned. A verified flip link identifies the source
event, not identical guest-snapshot pixels, physical scanout or an unobscured
window. The verifier rejects incomplete captures, including runs that end
without a completion marker. Minimized windows can produce no-client or
occluded submissions, which the verifier does not accept as aligned evidence.
Keep images and logs local. See
[FINDINGS](FINDINGS.md#presenter-source-capture-alignment).

For matched audio-on/off runs, `--readiness manual` requires an operator to
reach and confirm the same visible state for every attempt. `--capture-audio`
uses unique WAV files and checks their finalization; the console-control
shutdown and WAV-validation helpers also passed the final firmware-exit
capture. The six-attempt texture-index campaign validated the manual
ready-token, alternating collection, controller-monotonic dispatch and
runtime-acknowledgement workflow with the game. It did not vary or capture
audio, so a matched audio-on/off A/B/A remains unvalidated.
The benchmark removes inherited audio switches before applying each variant;
audio is on when neither switch is supplied. Use `RECOMP_AUDIO=1` and
`RECOMP_AUDIO=0` for explicit matched variants. Legacy
`RECOMP_AC97_READY` is presence-based, so even `RECOMP_AC97_READY=0` enables
it and is rejected for a manual comparison. Reviewed A/B/A comparisons
require the matching manifest described in `tools\bench_match.py` and remain
inconclusive until real captures and inputs have been checked.

For matched captures, the frame comparator can label either source without
treating it as ground truth:

```powershell
$comparison = [guid]::NewGuid().ToString("N")
python tools\compare_frames.py "analysis\reference.png" "analysis\gpu.png" `
  --reference-label xemu --candidate-label GPU `
  --diff "analysis\frame-diff-$comparison.png" > "analysis\frame-compare-$comparison.json"
```

Compare the same scene and aspect at the same pixel dimensions; the tool
rejects unequal sizes and does not align, crop, resize, or color-correct its
inputs. Its RGB statistics include whole-image absolute differences and all
non-identical grid cells, with a default 16-pixel cell size. It also counts
pixels with any channel differing by strictly more than 8/255, independently
of `--tolerance`, and reports the count and twelve largest four-connected
components of those pixels. Sparse components help target review but do not
classify animation or establish correctness automatically. The optional mask
uses the selected tolerance. Alpha is ignored. A CPU reference and xemu
provide useful independent comparisons, but neither alone proves
original-hardware correctness.

## Experimental window clipping

The software rasterizer, D3D11 renderer and Vulkan renderer can optionally
apply the title's NV2A window-clip rectangles:

```powershell
$env:RECOMP_WINDOW_CLIP = "1"
python tools\build.py run --experimental-tutorial
Remove-Item Env:\RECOMP_WINDOW_CLIP
```

This is disabled by default and has not been validated against original
hardware during gameplay. Before both clip axes have been programmed, this
implementation leaves clipping inactive; the hardware's initial state still
needs investigation. Expanded synthetic CPU, WARP and hardware fixtures
cover rectangle unions/exclusions, AA, scale, vertex paths, clears and GPU
depth/stencil discard side effects; the CPU reference does not model stencil.
Validation-enabled NVIDIA and AMD Vulkan fixtures additionally cover base,
CPU-transformed extended and gathered GPU-VSH draws, incomplete-axis
passthrough, AA scaling, clear isolation and clipped-fragment depth behavior.
Other registered draw backends must advertise support
for window clips or the executor stops with an error. This option is not a
4K mode.

For local surface-read diagnostics, `BRUTEFORCE_SURFACE_GUARD_EXCLUDE_PAGE`
may specify one page-aligned guest address to leave unprotected when
`BRUTEFORCE_SURFACE_GUARD` is enabled with the null backend. The report
records the exclusion; reads and writes on that page are not observed.
Neither a clean report with an excluded page nor this diagnostic's other
coverage limitations justify skipping guest readback.
The current framework also needs guest-visible colour pixels for its CPU
flip snapshot, GDI/SDL or D3D11 CPU upload, pinned/PVIDEO fallback, frame
dumps, frame statistics, window dumps and presenter capture. Shared D3D11
presentation can consume the GPU texture directly, but the current flip still
publishes the CPU snapshot. The current-generation guard run resolved
non-NV2A access inside an accumulated colour range to generated title code,
but that range also overlaps staged pushbuffer data, ranges are not retired,
and one page remains excluded. Preserve the exact executable and adjacent PDB
when collecting a report: unresolved sites fall back to
`module+relative-address` for offline lookup. This diagnostic should not be
rerun unchanged; `RECOMP_GPU_SKIP_CLEAN_READBACK=1` remains a narrow
coherent-surface diagnostic rather than general on-demand readback.

## Texture-index performance comparison

The current Milestone 2 gate compares the exact linear reference with the
default descriptor index in one executable. It is six native recompiled-title
runs, not an xemu campaign. Every attempt requires an operator to skip the
cinematics and mission briefing, stop at the same Basic Controls popup, and
acknowledge the per-run token. The fixed script then dismisses the tutorial
panels before the measured camera-only interval. Retries are disabled:

```powershell
python tools\bench.py --performance --scene movement --readiness manual `
  --ready-state "Basic Controls popup fully visible at the initial tutorial spawn; no cinematic or briefing" `
  --no-auto-panels --capture-world --profile-callers --runs 3 --retries 0 `
  --variant "linear:BRUTEFORCE_PERF_COUNTERS=1,RECOMP_GPU_TEX_INDEX=0" `
  --variant "indexed:BRUTEFORCE_PERF_COUNTERS=1,RECOMP_GPU_TEX_INDEX=1"
```

The harness alternates linear/indexed attempts, requires one executable and
framework identity, and records the exact runtime options. Collection remains
inconclusive until every captured interval, input sequence and presentation
state is reviewed. Do not infer distinct-world cadence from flips alone.

The first completed collection used campaign generation
`20261111-084222-7bdb6e56` and is retained locally as
`analysis\bench\texture-index-main-20261113-desktop4`. All six input
timelines passed the 250 ms review tolerance and all 7,412 raw captures were
reviewed; 7,379 movement-bounded captures enter the strict comparison.
Indexed lookup reduced descriptor probes from 82.495 to 1.230 per lookup and
measured lookup time from 0.0486 to 0.0336 ms/flip. Mean reviewed cadence
rose by 1.278 changes/s, but one of three pairs regressed. The historical
executable also omitted enclosing callers for three PFB sites, so G3 and the
overall result remain inconclusive. Caller-corrected generation
`20261113-160606-ad4c0e30` fixes and synthetic-tests those stack layouts. Its
retained `desktop9` repeat completed three clean attempts before run 04
locked during Loading. Review covered all 3,574 raw captures and all 64
movement-contained PFB/PUT intervals have callers, confirming the mapping
fix. The only completed A/B pair is rejected because its final command has
1,656 ms runtime drift. The operator chose not to restart another six-run
sequence. Treat both collections as inconclusive mechanism evidence, not an
accepted speedup; no further repeat is currently scheduled.
Preceding v0.17 generation `20261113-214800-12924697` retains those mappings
and adds the one-core startup default. Its build restored explicit
scaled-alias rejection after the 4.5x correctness check; that check is not a
retail performance run. Current v0.18 support comes from the separate
regeneration and bounded acceptance smokes recorded in FINDINGS.

## Index-word batching comparison (retired)

The default-off `RECOMP_PB_INDEX_RUNS` switch was removed in the v0.19
rebase. The framework now always batches non-incrementing index and
inline-array runs (upstream #365), except while `RECOMP_GPU_AUDIT=1` is
set, because the audit counts every method word. There is no off variant
to compare, so the planned scalar/run campaign no longer applies.

## Optional compiler-profile comparisons

The supported default remains the ordinary Release build. Two experimental
profiles build separate executables without overwriting it:

```powershell
python tools\build.py build --config Release --parallel 4 --compiler-profile ltcg
python tools\build.py build --config Release --parallel 4 --compiler-profile avx2
```

`ltcg` enables `/GL` plus link-time code generation for title-executable
sources. `avx2` enables `/arch:AVX2` for those sources and therefore requires a
compatible host CPU. Profiles are Release-only, mutually exclusive, and kept
under `build\compiler-ltcg` and `build\compiler-avx2`; the normal executable
remains under `build\Release`. A successful build establishes neither
correctness nor speed.

When the higher-priority Phase 5 gates are complete and an operator can
confirm every attempt, run each compiler candidate as its own campaign:

```powershell
python tools\bench.py --performance --compiler-comparison ltcg `
  --scene movement --readiness manual `
  --ready-state "Basic Controls popup fully visible at the initial tutorial spawn; no cinematic or briefing" `
  --no-auto-panels --capture-world --profile-callers --runs 3 --retries 0

python tools\bench.py --performance --compiler-comparison avx2 `
  --scene movement --readiness manual `
  --ready-state "Basic Controls popup fully visible at the initial tutorial spawn; no cinematic or briefing" `
  --no-auto-panels --capture-world --profile-callers --runs 3 --retries 0
```

This mode owns both variants, alternates the default and selected profile,
enables performance counters in both, and keeps every runtime performance
switch off. Collection rejects changed generation/toolkit or per-profile
binary identity. Offline performance review permits the two executable hashes
to differ only because the recorded compiler profiles differ, and applies G4
and G5 to the candidate binary. Skip cinematics and the mission briefing;
never combine LTCG and AVX2 or infer performance from executable size.

## Experimental NV2A wait and segment options

The current default-off Phase 4 implementation can replace the title's busy
poll with a wait on the real framework acknowledgement:

```powershell
$env:RECOMP_PFB_FLUSH_WAIT = "1"
python tools\build.py run --config Release --experimental-tutorial
Remove-Item Env:\RECOMP_PFB_FLUSH_WAIT
```

Unset or `0` retains the generated polling routine; any other value stops with
a diagnostic. This option does not clear the PFB bit itself and does not bypass
flip holds. Its event is signalled only after the framework's real
acknowledgement clears the bit, while a short timer provides IRQ safe points
and mandatory rechecks. It is default-off. The bounded revision reached
reviewed movement once in a no-retry all-three bring-up, but it has not passed
the reviewed alternating performance comparison, G2, G3, or CPU-reference
equivalence and may change guest interrupt timing. The 24-run Phase 4
comparison is deferred. Do not use this as a general performance preset or
start that campaign without a new project decision.
The wait now stops with an error after 30 seconds if the real busy bit remains
set; it does not clear the bit on timeout.

To investigate a long event-driven wait, set `RECOMP_NV2A_WAIT_DIAG=1` as
well. It logs the still-busy register, elapsed time, last observed flip hold
and counters after two seconds, at most eight times. It never clears the bit,
acknowledges a flush or bypasses a hold; the diagnostic is off unless set to
the exact value `1` and does not apply to the original polling path.

Two other switches are independent and default off:

- `RECOMP_NV2A_IDLE_WAIT=1` lets the worker spin briefly after work, then
  wait on a retained wake event with a 200 µs timer backstop. All normal
  service work still runs each pass; a stalled timer or failed wait stops
  with an error.
- `RECOMP_NV2A_SEGMENTS=1` requires Windows, `RECOMP_PB_EXEC` present,
  `RECOMP_PB_WALK=staged`, a software-method trap (`RECOMP_PGRAPH_TRAP=1`,
  the tutorial default, or `RECOMP_PGRAPH_IRQ=1`), and a fresh generation
  with the current store hooks. It walks each captured PUT separately,
  advances GET only after the walk, and defers the next segment during a
  held flip. The USER block is read-only to guest code and writable through
  a separate host alias. Any untracked guest write, GET reset, invalid PUT,
  unavailable mapping, queue-lock timeout or full-queue timeout stops the
  process instead of silently losing commands. Such a failure requires
  investigation; do not disable the guard to obtain a result.

The queue has 128 entries and a five-second producer/lock limit. It does not
bypass guest fence or GET waits. A flush is normally not acknowledged while
an older queued segment or flip hold remains. If the executor is waiting for
a guest PGRAPH software-trap acknowledgement, PFB may acknowledge so the
guest can leave its poll and service the interrupt; GET, the queued segment,
the flip hold and PGRAPH interrupt state remain unchanged until normal
completion. `BRUTEFORCE_PERF_COUNTERS=1` records interval PFB and PUT calls
and elapsed wall time by verified guest call site and return address; unknown
callers are zero, and table overflow is reported.
The current title hook explicitly maps all five PFB stack layouts observed in
the supported generated code; its fence fixture checks each offset. A future
unknown site still records zero rather than guessing.
The same flag records interval pixel-shader compile/create time and failures
even with the persistent shader cache disabled; cache-hit timings remain in
the existing `GPU-PSCACHE` diagnostics when that cache is enabled.
The framework emits cumulative idle and queue snapshots. These counters and
`--profile-callers` add overhead and must be equal on both sides. Synthetic
fixtures cover the mechanisms. One no-retry segment-only and one no-retry
all-three smoke reached reviewed tutorial movement, but they do not establish
matched presentation or performance.

The following four-pair, 24-run workflow is retained for future use but is
explicitly deferred and should not be scheduled as current work. If it is
resumed after a new project decision, collect a separate baseline/variant pair
for each experiment (example: PFB only). The Release build must include debug
symbols for the complete caller-attribution gate; see the
[symbolized-build instructions](#requirements-and-build-workflow).

```powershell
python tools\bench.py --performance --scene movement --readiness manual `
  --ready-state "precise visible tutorial state" --no-auto-panels `
  --capture-world --profile-callers --runs 3 `
  --variant "baseline:BRUTEFORCE_PERF_COUNTERS=1" `
  --variant "pfb:BRUTEFORCE_PERF_COUNTERS=1,RECOMP_PFB_FLUSH_WAIT=1"
```

Repeat with idle only, segments only, and all three switches. `--performance`
requires two variants, at least three runs each, manual readiness, fixed
input, continuous reviewed-capture material and caller profiling; it rejects
variant overrides of harness-owned inputs, thread counts, output paths and
profiling controls. It records the effective options, executable hash,
generation and framework tree. Collection itself remains inconclusive.
Continuous guest-surface capture does not prove presented pixels and changes
timing. Every run needs independent scene, alignment and presentation review.
Enabled `BRUTEFORCE_PERF_COUNTERS=1` and non-overflowed PFB/PUT interval
records are required in each run, so diagnostic collection is comparable.
PFB/PUT and shader records carry QPC-based report-window timestamps on the
same clock as the flip log; calls are counted when they complete, so a call
can begin before its recorded window. The first report has unknown start
(`0`). A reviewed movement window must contain a complete later report
interval with both PFB and PUT caller records, or comparison is inconclusive.
Unknown/zero callers in those intervals and any caller-table overflow also
make it inconclusive. The offline report preserves otherwise valid reviewed
pairs, cadence, 1% lows and profile/NV2A values when contained callers are
zero, but marks caller attribution incomplete and forces G3 and the overall
status to `inconclusive`; it does not turn partial diagnostics into a pass.

`python tools\bench.py --compare-performance MATCHES.json` is an offline
review gate. `MATCHES.json` contains `reviewer`, `state`,
`input_tolerance_ms` (0–500), and at least three consecutive A/B `pairs`.
Each pair names `baseline_result`, `candidate_result`, `baseline_labels`
and `candidate_labels`, sets `matched` to true, and supplies nonempty
`start_match`, `end_match` and `interval_match` descriptions. Paths are
relative to the manifest. Label manifests follow `tools\bench_world.py`;
each interval needs at least 100 reviewed world changes over 10 seconds.
The output includes each cadence's p50/p90/p99 and 1% low, not flip-based
world FPS. It refuses differing generations, hashes, toolkit trees, thread
counts, input, or nonexperimental options.

Optional gate evidence in the same manifest is deliberately explicit:

- `native`: `labels`, `matched: true`, and `evidence` for a reviewed native
  movement interval. The review must use the same image dimensions, region,
  HUD exclusions and tolerance as the candidate. G2 requires each candidate
  run to reach its distinct world rate, with 1% low at least 80% of that
  rate.
- `g4`: `reviewer`, `matched: true`, `matching_evidence`, and `pairs` with
  `cpu_result`, `gpu_result`, `cpu_image` and `gpu_image`. Images must be
  recorded stationary captures from the same generation, thread count and
  options except the renderer, with the candidate switches enabled. List
  differences in `difference_explanation` and explicitly set
  `all_differences_explained` if pixels differ.
- `g5`: `reviewer`, `matched: true`, `matching_evidence`,
  `native_hold_labels`, and `scaled_results` naming at least three distinct
  2× stationary capture results. `scaled_review_evidence` maps each exact
  result path to its separate nonempty stationary/presentation review.
  Scaled runs need completed holds of at least 100 flips; native hold labels
  must review at least 100 consecutive presented flips over 10 seconds. G5
  compares those stationary **flip** rates, not world FPS.

G3 requires a complete symbolized game-thread profile for every candidate
run, complete PFB/PUT interval caller attribution across all reviewed runs,
and less than 10% candidate GPU wait. Attributed queue-space/lock waits count;
ordinary PUT-store work does not. Missing, unmatched, unreviewed or
insufficient evidence makes the relevant gate and overall result
inconclusive. Failed gates are reported separately; the offline command exits
0 only when all gates pass, otherwise 2. Human match and presentation
statements remain assertions.

## Experimental face culling

The software rasterizer and the extended D3D11 backend support an independent,
opt-in face-culling experiment:

```powershell
$env:RECOMP_CULL_FACE = "1"
python tools\build.py run --experimental-tutorial
Remove-Item Env:\RECOMP_CULL_FACE
```

It uses the title's front-face and cull-face settings and corrects triangle
strip winding while culling is active. Culling remains inactive until both
face settings have been programmed; their hardware reset state is not yet
verified. This mode is off by default, is not validated against original
hardware, and can hide geometry incorrectly. Synthetic fixtures compare CPU
and D3D11 CPU-transformed and GPU-program paths, but do not establish title
fidelity or a performance improvement. Registered backends without the
extended draw interface are rejected while the option is enabled.

## Experimental programmable near plane

The software rasterizer and extended D3D11 backend can also test a screen-space
zero near plane for programmable vertex output:

```powershell
$env:RECOMP_PROGRAM_NEAR_ZERO = "1"
python tools\build.py run --experimental-tutorial
Remove-Item Env:\RECOMP_PROGRAM_NEAR_ZERO
```

This is off by default. It keeps near-depth and eye-plane clipping active,
but replaces the legacy `c[59].z` near boundary for programmable vertices;
fixed-function behavior is unchanged. The setting is experimental and may
introduce visual artifacts: it has not been validated against original
hardware or all depth-range modes, and does not add far-plane or guest
depth-range clipping. It cannot be combined with `RECOMP_CLIP_NEAR_Z=0`;
registered draw backends without the extended interface are rejected. This
is not a 4K, widescreen, or frame-rate enhancement.

In one pair of isolated stationary tutorial runs, the health-bar region was
visible in 597 of 597 sampled window images with this option, versus 103 of
591 with the legacy plane. Samples can repeat the same frame; this is not a
hardware reference or proof that the rest of the HUD is correct.

## Isolated controller diagnostic

Use a fresh, existing, short directory for each isolated run. The toolkit creates
partition images there, which may require several gigabytes of free space.
For example, in a fresh PowerShell session:

```powershell
$save = Join-Path $env:TEMP ("bruteforce-probe-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $save | Out-Null
$env:RECOMP_USB = "1"
$env:RECOMP_USB_STATS = "1"
$env:RECOMP_PAD_SCRIPT = "0:start:500,1500:a:500"
$env:RECOMP_WATCHDOG_SECS = "25"
python tools\build.py run --graphics --isolated-saves $save
```

`--isolated-saves` requires an existing empty directory and routes both toolkit
roots to it, overriding inherited root settings for that process only. It
does not delete the directory; the partition images and diagnostic data remain
there after the run. Use a new directory for each isolated run. Without
this option, runs keep progress in the [data folder](#data-folder).

Setting `BRUTEFORCE_SAVE_ROOT` or `RECOMP_SAVE_DIR` before launch replaces
the data folder's save locations. `BRUTEFORCE_SAVE_ROOT` controls the
toolkit's partition-image root and must
name an existing directory with room for additional save paths. It also sets
`RECOMP_SAVE_DIR` if that variable is unset; an existing `RECOMP_SAVE_DIR`
overrides the user-data location, so set both to the same fresh directory when
isolation matters. Check `xbox_kernel.log` for the selected save and user-data
paths; the upstream log may truncate non-ASCII paths, so also verify the
directories on disk. These files are local diagnostic data, not game assets to
distribute.

With `RECOMP_USB` present, the host enables the dispatch gate unless it was
explicitly configured. USB initialization rejects a disabled gate, disabled
IRQ safe points, or forced ungated IRQ delivery. A title-specific guard models
only the observed XPP `CLI`/`STI` sequence at DISPATCH or device IRQL; it is
not general interrupt or `POPF` emulation. The generated sequence is checked
before build and run. If the guest entry returns with USB active, the host
terminates the process rather than unmapping memory that guest worker threads
could still access; clean in-process restart is not supported.

### Seeded campaign saves

`tools\campaign_save.py` prepares a save root that should let a test start
a chosen campaign level from Mission Select without playing the levels
before it. Two starts have been tried (2026-12-16). With `--next e01`,
loading the slot from the menu offers the tutorial, m01 and e01, and
choosing e01 starts it. With `--next m01 --start-zone M01_b`, m01 starts at
its second zone. Other levels and zones have not been tried; see
[FINDINGS](FINDINGS.md#2026-12-15-campaign-saves-and-level-records).

```powershell
# The campaign levels: index, key, level id, order number, points, zones.
python tools\campaign_save.py levels

# Copy a game-written campaign save (start a Quick Campaign once first) and
# complete every level before e01.
$seed = Join-Path $env:TEMP ("bruteforce-seed-" + [guid]::NewGuid().ToString("N"))
python tools\campaign_save.py seed --next e01 --out $seed

# Use it for one run, then inspect what the game wrote back.
$env:BRUTEFORCE_SAVE_ROOT = $seed
$env:RECOMP_SAVE_DIR = $seed
python tools\build.py run --experimental-tutorial
python tools\campaign_save.py show "$seed\UDATA\4d53001e\<slot>\campaign.xmb"
```

`seed` reads the data folder's saves unless `--from` names another save
root. It copies the title files, the `TDATA` files and one save slot (the
first, or `--slot`), and it refuses a non-empty `--out`. `--difficulty`
picks the completion bit (default 1). `seed` sets `campaign/#fa24c672` to
the hash of the `--next` level's first zone and `campaign/#f8ea029f` to
that level's order number. `--start-zone M01_b` picks a later zone of the
same level, and `--start-zone keep` leaves both fields as they were. The
header word at `0x0C` is a
checksum that the game checks when it lists saves; `seed` writes the right
one, and `--header-word keep` or `zero` writes a save the game should refuse.
`show` prints whether a file's word matches and names the start zone.
`--set campaign/#1a98de0a=-4` changes any gameflag, after the start fields; path parts are names or `#` hashes. The seed is local game-derived
data; keep it out of the repository.

All disc files, locally derived analysis, generated sources, downloaded
tooling, and build products are excluded by `.gitignore`. Do not distribute
them without the necessary rights.

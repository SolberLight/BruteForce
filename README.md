# Brute Force static recompilation

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

An early Windows port of the original Xbox game built with
[xboxrecomp](https://github.com/sp00nznet/xboxrecomp).

This repository contains no game executable, assets, or generated game code.
You must supply a disc image made from your own copy of the supported version
below.

## Supported game version

Two retail executables are supported: the **North American (USA)** release,
which the project was developed and tested on, and the **European (PAL)**
release, whose executable has the same code layout.

| | North America | Europe |
| --- | --- | --- |
| Title | Brute Force (USA), En/Fr/De/Es/It disc | Brute Force (Europe) (En,Fr,De,Es,It) |
| Title ID | `4D53001E` | `4D53001E` |
| Executable version | 6, certificate dated 2003-05-09 | 7, certificate dated 2003-05-08 |
| `default.xbe` size | 4,366,336 bytes | 4,366,336 bytes |
| `default.xbe` SHA-256 | `25b1389b9593f280f1ab0382a776a050977ccb1e4b90611c59e2938286292e16` | `2575d4ab2b229f81d11a159e020345c31c728d9cab83c9be9a185785b76b26e6` |
| Fingerprint | [`fingerprints/retail.json`](fingerprints/retail.json) | [`fingerprints/retail-pal.json`](fingerprints/retail-pal.json) |
| Disc image | XDVDFS/XISO, or a full disc dump (Redump layout) | same |

The build checks `default.xbe` against these fingerprints and rejects any
other executable. The European executable is accepted because every
title-specific hook site was checked against it
([findings](docs/FINDINGS.md#european-pal-executable)). The emulated console
is still an NTSC, 60 Hz, North American one. Japanese releases, other
revisions, demo discs and modified executables are not supported.

> [!NOTE]
> **Blood Wake acknowledgement:** This project owes a great deal to the
> [Blood Wake recompilation project](https://github.com/minimalice92/bloodwake-recomp)
> for both inspiration and implementation details, particularly its rendering
> work. Its prior art materially shaped Brute Force's renderer and overall
> bring-up approach.

## Status

Experimental: tutorial gameplay runs on the North American retail game, but
full-game correctness is not established and networking is not supported.
See the [current status](docs/STATUS.md) for renderer, asset-format and
framework details.

## Quick start

You need 64-bit Windows 10 or 11, a Direct3D 11-capable GPU, Python 3.10 or
later with Tkinter, Git, CMake 3.20 or later, Visual Studio 2022 Build Tools
17.5 or later (or Visual Studio 2026 Build Tools) with the C++ workload and
Windows SDK, and an XDVDFS/XISO image made from a supported retail disc. When
CMake is not on PATH, the build uses the copy bundled with Visual Studio. Explicit Vulkan testing additionally
requires a Vulkan 1.3-capable driver. The build downloads pinned Vulkan
headers and DXC; no Vulkan SDK installation is required. See the
[user guide](docs/USER_GUIDE.md#requirements-and-build-workflow) for the full
requirements and incremental workflow.

Open PowerShell in the repository root:

```powershell
python -m pip install -r tools\requirements.txt
python tools\build.py all --disc "F:\path\to\your\Brute Force.xiso.iso"
& ".\Brute Force.cmd"
```

The `all` command downloads the pinned public framework and Vulkan build
dependencies, verifies and extracts the supplied disc, generates the
recompiled sources, and builds a Release executable. Disc contents, generated
sources, logs, saves, and build products remain local and are excluded from
Git. If an older framework checkout is already installed, preserve and move
it before rerunning setup; generations from the previous pin must be
regenerated.

### With RecompLauncher

Releases include a [`recomplauncher.json`](recomplauncher.json) for
[RecompLauncher](https://recomplauncher.com). Install the same build tools
first; the launcher then asks for your disc image, builds the game on your PC
in the background, and offers the launcher settings on the game's page. See
the [user guide](docs/USER_GUIDE.md#recomplauncher).

Launcher settings, keyboard controls, rebuilding, diagnostics, benchmarking,
the data folder, and save isolation are documented in the
[user guide](docs/USER_GUIDE.md).

### Settings you can adjust

The launcher's tabs, and RecompLauncher's settings page, cover the common
choices. Each one is passed to the game when it starts, so change them
before pressing Play.

- **Language** (Game tab): English (the default), Español, Français, Deutsch
  or Italiano, the five languages on the disc. It sets the console language
  the game reads, which covers text, menus and speech. After a change the
  game rebuilds its voice cache on the next start, which takes a moment.
  English and Spanish have been run into the tutorial; French, German and
  Italian use the same path but have not been tested.
- **Aspect ratio:** the game renders a 4:3 picture. In a wider window or
  in fullscreen it is kept at 4:3 and centred with black bars, not
  stretched. Widescreen (Hor+) rendering is not available yet. The game
  has no widescreen setting of its own, so there is no aspect-ratio choice
  in the launcher; the Game tab notes this.
- **Controls** (Controls tab): the keys, up to four per control, and the
  controller button for each Xbox control, and which of your controller's
  sticks moves each of the game's. The keyboard, mouse and a controller play
  together as player 1, and a Game action column says what each control does
  in the game, from its manual. **Mouse aim** (off by default) turns the camera and
  aims by as much as the mouse moves, with speed and invert-Y choices; F9
  releases and recaptures the mouse while playing. RecompLauncher shows the
  same choices as Keyboard & Mouse and Controller lists and the mouse
  settings. With mouse aim on, the left mouse button also fires and the right
  button zooms unless you rebind them. Mouse aim speed defaults to
  8, the speed that felt natural with a real mouse. Controller
  remapping has not yet been tried with a controller attached.
- **Window and display** (Display tab): windowed or borderless fullscreen,
  window size, upscaling, and VSync.
  Alt+Enter or F11 toggles fullscreen while playing. These change how the
  picture is shown, not how sharply it is rendered. Upscaling is Smooth (the
  default), Sharp pixels, or the experimental FSR 1 (AMD FidelityFX Super
  Resolution) with a sharpening choice. It applies only when the picture is
  smaller than the window: at 480p, with the CPU renderer, or at an internal
  resolution below the window's. Sharp pixels applies only at 480p and with
  the CPU renderer.
- **Graphics** (Graphics tab): Direct3D 11 (the default) or the CPU
  reference renderer, and the internal resolution: 480p, 720p, 1080p, 1440p,
  2160p (4K, the default) or **Native (match output)**. Higher settings
  render a sharper 4:3 picture; they do not widen it. If the game runs
  slowly on your graphics card, choose a lower resolution. A setting taller than the
  window is averaged down to fit, which smooths jagged edges
  (supersampling); there is no separate anti-aliasing option. Mipmaps are
  on by default (most world textures carry them); 8x anisotropic filtering
  can be added, or mipmaps turned off. Neither is yet checked against the
  console.

Outside the launcher, set the matching environment variable before running
`python tools\build.py run --config Release --experimental-tutorial`. For
example, `$env:RECOMP_LANGUAGE = "es"` selects Spanish (`en`, `de`, `fr`, `es`
or `it`). `$env:RECOMP_VIDEO_WIDESCREEN = "1"` only tells the game that the
console is set to widescreen. It does not change the picture, and it has not
been validated, so treat it as a diagnostic option. The
[user guide](docs/USER_GUIDE.md#launcher) lists every option and its limits.

## Documentation

- [Status](docs/STATUS.md): what works, what is experimental, and what
  remains open.
- [User guide](docs/USER_GUIDE.md): detailed setup, launcher settings,
  controls, runtime options, captures, and diagnostics.
- [Development and tests](docs/DEVELOPMENT.md): synthetic fixtures and
  validation commands.
- [Current findings](docs/FINDINGS.md): observed runtime behavior,
  measurements, and validation limits.
- [Next steps](docs/NEXTSTEPS.md): active work and completion gates.
- [Completed work](docs/COMPLETED.md): finished campaigns, fixed defects,
  and completed milestone steps moved out of next steps.
- [Architecture](docs/ARCHITECTURE.md): executable, game data, runtime, and
  asset organization.
- [Asset formats](docs/ASSETFORMATS.md): decoded resource formats and the
  Blender-importer plan for characters, props, and levels.
- [Rendering architecture](docs/RENDERING.md): graphics ownership,
  synchronization, presentation, and known differences.
- [Performance plan](docs/PERFPLAN.md): performance targets and phase status.
- [Upstream work](docs/UPSTREAM.md): framework patches and contribution
  status.

## Local and proprietary data

Do not commit or redistribute disc images, extracted assets, generated game
code, saves, screenshots, captures, profiles, or runtime logs. The repository
documents fingerprints and structural observations without including game
content.

## License

Project-owned source is MIT-licensed. The linked executable includes xemu's
GPL-2.0-or-later DSP interpreter and is distributed, if at all, under
GPL-2.0-or-later as a combined work. Some components use
LGPL-2.0-or-later or LGPL-2.1-or-later.

See [LICENSE](LICENSE), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md),
[`LICENSES/`](LICENSES/), and
[`src/xemu_dsp/NOTICE.md`](src/xemu_dsp/NOTICE.md).

# Status

What works, what is experimental, and what remains open. The
[README](../README.md) has the quick start.

This is an experimental Windows release for the North American retail game.
The European (PAL) retail executable is also accepted: its code layout and
every title-specific hook site match, it recompiles to the same counts, and a
bounded run reached the intro movie and 3D gameplay with the HUD (see
[FINDINGS](FINDINGS.md#european-pal-executable)). Full campaign play on the
European executable is untested. Visual Studio 2026 Build Tools can build
the project. Unless marked otherwise, the results below were measured on the
North American executable.

- Direct3D 11 is the current default renderer; the CPU reference remains
  available. An explicit, non-default Vulkan 1.3 bring-up backend now covers
  the base and CPU-transformed extended draw contracts, four texture stages,
  register combiners, cube maps, default-off supplied mip chains, exact
  texture caching, compatible color render-target aliases, precise visibility,
  depth/stencil, opt-in window clipping, fixed numeric and native render
  scaling (first retail runs complete, no matched comparison yet),
  bounded submission, RGB565 conversion, and mandatory guest readback. An additional default-off host-owned Vulkan presentation path now
  has a bounded completed-image queue, Win32 surface and swap chain, resize,
  aspect-fit blit, VSync selection, and required CPU fallback. Eligible
  vertex-program batches now run through a static Vulkan interpreter from
  gathered float inputs; raw guest-stream fetch remains on the framework CPU
  path. At the captured Basic Controls state, 134 of 307,200 pixels exceed
  8/255 versus the matched D3D11 frame.
  Review places those sparse pixels in animated world content visible around
  the tutorial panel; three opaque panel regions have no pixels over 8/255.
  NVIDIA and AMD fixtures cover the interpreter, whole-triangle non-finite
  rejection, verification readback, inclusive/exclusive and AA-scaled window
  clipping, CPU/PVIDEO surface preservation and dirty-conflict handling. The formerly black manual menu route now reaches
  visible Basic Controls. Complete guest-surface review of one matched
  movement pair shows the same tutorial scene and scripted camera route with
  zero unknown frames; continuous capture prevents treating its rates as a
  performance comparison. A later no-capture same-build diagnostic required
  only one manual run per renderer: D3D11 reported 26.409 stationary and
  48.193 movement flips/s, while Vulkan reported 23.164 and 17.469. Inputs
  matched within 78 ms, but the frames remain unreviewed and one pair is not
  A/B/A or distinct-world-frame evidence. The native path is validation-clean
  in its NVIDIA and AMD hardware fixture, including borderless-fullscreen
  enter/restore, fail-stop surface loss, and exact composed-image checks for
  native and CPU routes. One operator-confirmed retail
  run reached visible Basic Controls through a 640x480 FIFO swap chain with
  validation enabled. Both movie observations had disabled audio; a bounded
  no-script audio-on trace subsequently opened both Bink logo files and kept
  changing CPU-owned movie frames on the native route. Physical movie review,
  movement-gap attribution, direct raw-stream fetch, broader scene parity,
  and accepted performance evidence remain open.
  Work toward offering Vulkan as a supported, non-default choice (NEXTSTEPS
  F-V) has confirmed its option matrix. D3D11-only options set to `1`
  (texture decode, depth and stencil aliases) now stop Vulkan startup with
  a readable reason instead of being ignored. Vulkan now implements 8x
  anisotropic filtering with mipmaps, checked in synthetic tests on NVIDIA
  and AMD but not yet in a retail run. Vulkan
  presentation now draws FSR 1, Catmull-Rom and box scaling by the same
  rules as D3D11, matching it within 2/255 in synthetic tests on NVIDIA and
  AMD. Two older presentation synchronization defects were fixed in that
  work; one left black blocks on the AMD iGPU. None of this has been
  reviewed in play yet. Both launchers now offer Vulkan as an experimental
  renderer with native presentation, disable the options it does not use
  with the reason shown, and report a failed Vulkan start with its stage
  and reason (exit code 122 from `--play`). This is covered by launcher
  tests only; a manual launch to the title from each launcher is still to
  be done. Direct3D 11 remains the default.
- A Vulkan-first default with D3D12 startup fallback remains the gated design
  direction. D3D12 and production `auto` selection are not implemented, and
  D3D11 remains selectable through both parity gates.
- Tutorial gameplay is running, but full-game correctness is not established.
  Seeded campaign saves (`tools\campaign_save.py seed`) reached the e01
  mission and m01's second zone (`M01_b`) in one retail run each
  (2026-12-16); other levels and zones are untried.
- Networking is not supported.
- Asset-format research for a future Blender importer has decoded the
  resource bundles, name hash, and complete binary-XML descriptor and schema
  formats. Validation covers all 7 schemas, 759 nonempty descriptors, and
  806 compressed blocks; `tools\assets.py` decodes every descriptor on the
  disc. The decoded texture descriptors contain 12,647 sized entries whose
  aligned ranges and sizes match Xbox mip-chain expectations except for two
  entries. Mesh, texture, and animation payloads are not decoded yet, and no
  importer exists.
- Internal-resolution scaling retains a 4:3 picture; true widescreen is not
  implemented. The game reads only the 60 Hz bit of the console's video
  settings, so the console widescreen flag would not change it and the
  launchers do not offer one; their Game tab says the game is 4:3
  ([FINDINGS](FINDINGS.md#2026-12-12-the-title-reads-only-the-60-hz-video-flag)).
  By user decision (2026-12-11) both launchers default to 2160p
  (4.5x); the performance gates and VRAM budget for 4K remain open, so
  slower graphics cards may need a lower setting. Earlier saved choices,
  including 480p, are kept. A resolution above the output acts as supersampling.
  An experimental FSR 1 upscale can replace the smooth filter wherever the
  picture is enlarged. That covers the D3D11 resolve below the output
  (`RECOMP_GPU_UPSCALE=fsr1`), and the framework presenter's stretch at 480p
  and with the CPU renderer (`RECOMP_PRESENT_FILTER=fsr1`, toolkit patch
  0059). Both launchers offer it as Upscaling: FSR 1, with a sharpening
  choice. Smooth stays the default. It has passed synthetic WARP and
  hardware fixtures but has not been reviewed in retail play. It does
  nothing at the 4K default unless the display is larger than 4K. With
  Windows display scaling above 100%, the game used not to be DPI-aware: its
  picture was sized to the scaled-down desktop, and Windows stretched it to
  the screen. Framework patch 0060 now makes it per-monitor DPI aware by
  default, so fullscreen uses the panel's pixels and the window keeps its
  apparent size (`RECOMP_DPI_AWARE=0` restores the old behaviour). A retail
  check on a 1440p display at 150% confirmed it: fullscreen at 3440x1440,
  the 720p preset upscaled 2x to 1920x1440, and the mouse held inside the
  window's picture area ([UPSTREAM](UPSTREAM.md) item 63). 100% scaling and
  mixed-scale monitors have not been checked. MSAA and
  FXAA are not implemented. By user decision (2026-12-11) both
  launchers now turn mipmaps on by default (Graphics tab), with 8x
  anisotropy as an option. Most world textures carry mip chains that the
  game asks to be filtered; without mipmaps they are sampled at full size
  only ([FINDINGS](FINDINGS.md#mip-census)). Their match with the console is
  not yet checked; the executable and benchmarks keep them off.
- There is no frame-rate lock. The title requests 30 Hz presentation
  (interval 2), but the framework's opt-in flip hold does not enforce it for
  this title (FINDINGS, 2026-12-11 flip-pacing trial), so the launchers offer
  no 30 fps option.
- Experimental rendering and performance options remain default-off unless
  explicitly documented otherwise. Asynchronous visibility reports and the
  persistent pixel-shader cache are now launcher defaults, by user decision
  after a player reported frame rates swinging between 6 and 60 fps. That
  player's world scenes spent 2.0–2.6 s of every 10 s waiting on synchronous
  visibility reads. The change rests on the earlier reviewed campaigns, not on
  new performance evidence; the performance gates and the cache's
  output-identity gate remain open. Settings saved by earlier launchers move
  to the new defaults once, because they stored every option; choices saved
  from now on are kept. The executable started without a launcher keeps the
  old behaviour.
- The game's text, menus and speech can be in English, Spanish, French,
  German or Italian, the five languages on the supported disc. Both launchers
  offer a **Language** setting (default English), which sets the console
  language through framework patch 0050 (`RECOMP_LANGUAGE`). Speech follows
  it because patch 0051 lets the game format its hard-disk cache and record
  the language there; before it, speech stayed English and Spanish stalled in
  the opening movies ([UPSTREAM](UPSTREAM.md) items 53 and 54). Spanish was
  verified to the world with Spanish text and voice bundles, and switching
  language between starts rebuilds the cache once. French, German and Italian
  have not been run.
- Both launchers have a **Controls** tab (RecompLauncher: a Controls group)
  for remapping. Keyboard keys and mouse buttons, up to four per control, go
  to the game through selected upstream PR #405 (`RECOMP_KEY_*`); a retail
  run confirmed the game applies them. Controller buttons and stick routing
  go through framework patch 0055 (`RECOMP_PAD_MAP_*`), which is covered by a
  synthetic fixture but has not been run with a controller attached.
  **Mouse aim** (off by default) turns the camera and aims by as much as the
  mouse moves, with speed and invert-Y settings. It goes through the
  framework's mouse layer (selected PR #406). Patch 0056 keeps the hidden
  pointer in the window's client area, so bound mouse buttons still reach the
  game, and patch 0057 actually hides it. Pushing the right stick, as mouse
  aim first did, topped out at the game's 90°/s: its look code speeds up only
  while the stick is held at full speed
  ([FINDINGS](FINDINGS.md#2026-12-12-the-players-look-code-and-its-turn-ramp)).
  Now patch 0058 hands the movement to a hook in that look code, which turns
  the player 0.05° per count at speed 4. A retail run with injected movement
  matched that exactly at every speed tried, up to 900°/s, in both axes, and
  ignored movement while F9 had released the mouse
  ([FINDINGS](FINDINGS.md#2026-12-12-direct-mouse-look-turns-one-to-one)).
  With a real mouse, speed 8 (0.2° per count) felt natural, so it is now the
  default, and the scale runs to 10. With mouse aim on, the left mouse
  button also fires (right trigger) and the right button zooms (right stick
  click) while those keep their default keys; this is not yet checked in a
  retail run.
- Closing the game window no longer risks an access violation in the
  DirectSound thread while audio shuts down; framework patch 0049 detaches
  the APU first. The old exit crashed in four of six local closes; the fix had
  no crash in eight. Once the guest has started, the executable now exits
  without removing its MMIO handler or unmapping guest memory, because guest
  threads can still be polling the APU.
- [RecompLauncher](https://recomplauncher.com) can set the game up from the
  player's disc image and start it, using the build tools listed in the
  README; releases are source zips because the game is built on the player's
  PC. Settings, saves, caches and logs share one
  [data folder](USER_GUIDE.md#data-folder). Releases carry the manifest; the
  current one is `v0.1.5` (2026-12-12), which adds the language setting,
  key and controller remapping with game-action names, mouse aim, the D3D11
  glow and CPU briefing fixes, and the 4K and mipmap defaults, on
  xboxrecomp v0.19.0. `v0.1.4` was never published, and its draft is deleted;
  its changes are in `v0.1.5`. The launcher moves a saved 480p to the new
  4K default once (settings version 6). A player's report shows RecompLauncher starting
  `v0.1.0`'s setup step. That setup stopped at the Python check when Python
  was installed without being on PATH; `v0.1.2` fixes this. A later player's
  log shows a RecompLauncher-installed game started with Play and running into
  the tutorial's world scenes; its release version is not recorded in the
  log. The project is not in RecompLauncher's catalog.
- The pinned framework is now xboxrecomp v0.19.0 (rebased 2026-12-11). Its
  clean patch replay, framework tests, synthetic fixtures and regeneration
  pass. Discovery matches the v0.18 generation exactly. Bounded one-core,
  audio-on CPU and D3D11 smokes reached Basic Controls on it, with no trap
  give-ups ([FINDINGS](FINDINGS.md#2026-12-11-v019-regeneration)). On the
  CPU renderer the opening mission briefing was black apart from its text,
  because the CPU path's clears ignored the letterbox clear rectangle;
  framework patch 0053 fixes it. Its opening fly-over shots were then much
  brighter on CPU than on D3D11, because D3D11 dropped one of the glow's
  passes in every briefing frame; that is fixed, and the two renderers now
  agree in brightness through the briefing. Whether they match the console
  there is not yet known
  ([FINDINGS](FINDINGS.md#2026-12-11-d3d11-dropped-a-glow-pass-mip-census)).
  The experimental tutorial now uses the
  framework's own software-method trap (`RECOMP_PGRAPH_TRAP=1`);
  `RECOMP_PGRAPH_IRQ=1` selects the previous local one. The previous
  v0.18.0 pin passed bounded CPU and D3D11 Basic Controls smokes. Brute Force
  also enables a default-off framework
  option that gives zero-delay guest polls a 1 ms scheduler backoff; its
  producer/worker fixture and three no-retry D3D11 startup checks pass. This
  is bring-up evidence, not full-game correctness or a performance result.
  Since 2026-12-15 it also enables framework patch 0061, which keeps the
  game's file I/O worker alive when it waits on a handle slot the game has
  counted but not yet filled. Without it, that worker can exit and leave
  startup stalled. The cause is established from the game's code and an
  independent project's report, and the fix passes a synthetic fixture.
  Eight retail boots with it on started normally, four of them with the
  other startup workarounds off, but none hit the race, so it is not yet
  observed or verified in a retail run
  ([FINDINGS](FINDINGS.md#the-io-worker-exits-on-a-null-handle)).

Detailed evidence and open gates live in
[current findings](FINDINGS.md), [next steps](NEXTSTEPS.md),
[rendering architecture](RENDERING.md), and the
[performance plan](PERFPLAN.md).

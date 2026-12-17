# Brute Force bring-up findings

Except where marked synthetic, these observations apply to the one locally
supplied North American retail executable identified by
[retail.json](../fingerprints/retail.json). Guest addresses and layouts must
not be assumed valid for other revisions. Asset
organization is tracked in [ARCHITECTURE.md](./ARCHITECTURE.md), decoded
asset formats and importer research in
[ASSETFORMATS.md](./ASSETFORMATS.md), the current rendering architecture is
in [RENDERING.md](./RENDERING.md), and general framework contributions are
in [UPSTREAM.md](./UPSTREAM.md).

## European (PAL) executable

**Static comparison, 2026-12-17.** The European retail disc
(Brute Force (Europe) (En,Fr,De,Es,It), XISO) has a `default.xbe` identified by
[retail-pal.json](../fingerprints/retail-pal.json): 4,366,336 bytes (the same
size as the North American one), SHA-256
`2575d4ab2b229f81d11a159e020345c31c728d9cab83c9be9a185785b76b26e6`. Its
certificate gives title `4D53001E`, version 7, game region `0x4` (Europe) and
a date of 2003-05-08; the XBE header is dated 2003-05-07 22:56:08 UTC. It links
the same XDK 5233 libraries, has the same 30 sections, and the same retail
entry point `0x002F5D1F`.

Evidence that the code layout matches the North American executable:

- Of 45,573 `E8` call encodings inside `.text` whose targets fall in `.text`,
  44,736 land exactly on a function entry from BruteForceDecomp's inventory of
  the North American executable (`B6EA5D4D...`, 13,694 Ghidra functions).
  Most of the remaining 837 are `E8` bytes inside other instructions or data.
- 11,413 of those 13,694 published function-body SHA-256 values match the
  European bytes at the same address, for some body length up to the next
  inventory entry. The other 2,281 were not investigated individually. Two
  sampled mismatches (`0x12000`, `0xF7230`) show the stack layout, call
  target and data address that the North American sources describe, so at
  least those differences come from the inventory's body boundaries rather
  than from code.
- Each title-specific address used by [src/recomp_manual.c](../src/recomp_manual.c)
  and [retail-seeds.json](../fingerprints/retail-seeds.json) was disassembled
  and has the instructions the hook expects: the view getters `0x67D30` and
  `0x67D60`, the heap sizer `0x68020` (calling `GlobalMemoryStatus`
  `0x2F2937`), the projection builder `0x6EE30` and its return sites
  `0x6BFA2` (followed by the `[0x469B54]` view-manager load) and `0x6D291`,
  the mouse-look call at `0x134046` to `0x11E570` and the turn routines
  `0x11E5E0`/`0x11E840`, the I/O worker `0x264620` (waiting on
  `[0x4433B0] + 3` handles at `0x443320`), the push-buffer kickoff
  `0x371AB0` and device global `0x37DD88`, the PFB flush `0x372180` with
  callers `0x371FBC`, `0x37206B`, `0x371D85`, `0x371DAB`, `0x3780E6`, the
  store sites `0x371FA0`/`0x372050`, the software-trap handler `0x377F80`,
  the gamma ramp `0x37834E`, the XPP `cli`/`sti` pair at `0x384FA5`/`0x384FB6`
  with the three loads between them, and the seeds `0x2F04DC`, `0x2F04E3`,
  `0x37EE7C` (called from `0x37F1CA`).

Generation `20261217-225001-1f714fe4` from the European executable (pinned
toolkit, capstone 5.0.9) translated 22,295 functions with zero failures, six
unresolved direct-call targets and 11 untranslated instruction sites (two
`cli`, two `sti`, six `aas`, one `salc`): the same counts as the North
American generations in [COMPLETED](COMPLETED.md). The guarded XPP
`cli`/`sti` check in `tools/build.py` passed. Disassembly took 107.4 s and
recompilation 65.1 s.

It was built with Visual Studio 2026 Build Tools (MSVC 19.52, CMake 4.3.1
bundled with Visual Studio, generator `Visual Studio 18 2026`). That
compiler stalls on one generated function; see the MSVC entry in
[UPSTREAM](UPSTREAM.md#potential-upstream-issues) and
`BRUTEFORCE_SSA_STALL_FUNCTIONS` in [CMakeLists.txt](../CMakeLists.txt).

**Bounded run, 2026-12-17.** Release `bruteforce.exe` was started through
`prepare_game_run(experimental_tutorial=True)` with an isolated save folder
and stopped after 100 s. The log has no `[ICALL]`, `[UNIMPL]`, unresolved
target or abort lines; all kernel imports were bridged (two
`NtFsControlFile` stub calls). The GPU semaphore was registered at
`0x80001000`. The intro movie was playing at 50 s, and by 100 s the D3D11
renderer showed 3D gameplay with the health/energy bars, ammunition counter
and radar (618,800 draws in total). Another full-screen game was running at
the same time and held focus for most of the run, so the frame rate (17 FPS
in the title bar) and the input that advanced the menus are not meaningful.

The runtime still reports an NTSC-M, 60 Hz, North American console. The
European game is therefore expected to take the same video and movie paths
as the North American game. Game region and video-standard handling for a
50 Hz console are not modelled or tested.

## 2026-12-18 ground drawn in the fog colour with GPU vertex programs

**Observation.** On the European executable (generation
`20261217-225001-1f714fe4`, D3D11 on an AMD Radeon RX 9070 XT, internal
resolution 4.5, GPU vertex programs on), a large blue-grey triangle covered
the ground from mid-screen to the bottom on some gameplay frames: 6 of about
90 dumped frames at one spot in the first level. It was hidden behind the
player and the grass, so it was drawn at ground depth. With
`RECOMP_GPU_VSH=0` at the same spot, none of 103 dumped frames showed it.

**Evidence.** Frame traces of a bad and a good frame at the same view had the
same roughly 880 batches with the same state; only particle batches
differed. The terrain's final combiner is the standard fog blend
(`fog.a * colour + (1 - fog.a) * fog colour`), and the triangle was the fog
colour. The GPU path's vertex shader outputs fog, diffuse and specular as
`noperspective` values and left clipping at w = 1e-3 to the hardware
clipper through `SV_ClipDistance`. For a triangle with a corner behind the
eye, the hardware gives a new corner the value of the unclipped triangle's
screen-linear function, extrapolated from where the corner behind the eye
projects. The fog factor then left 0..1 and the ground went to the fog colour.
The CPU clipper (`xf_clip_poly`) blends every output in clip space instead,
so the `RECOMP_GPU_VSH=0` path stayed correct.

**Synthetic reproduction.** `scene_wplane` in `tests/d3d11_test.c` draws a
64x64 triangle with corners (16, 25.6, w 4) and (48, 25.6, w 4) at red 0.6
and (32, -32, w -1) at red 1.0. With the CPU clipper feeding D3D11, every
visible pixel is red 153. With hardware clipping, the bottom rows fell from
151 to 88 on WARP; on the RX 9070 XT the check for a fall of more than 30
also held. With the fix, both devices give 153 within 1. The CPU rasteriser
gives 159 to 215 there because it interpolates colours perspective-correctly;
the D3D11 and Vulkan paths interpolate them in screen space, a difference
that predates this fix.

**Fix.** The geometry shader that every GPU-program batch already passes
through now clips triangles crossing w = 1e-3 or the near plane itself, as
`xf_clip_poly` does, and emits the result as a strip of up to five vertices
(D3D11 `gpu_vsh_gs_hlsl`, Vulkan `vsh_gs`). Triangles wholly inside pass
unchanged. `RECOMP_GPU_VSH_GS_CLIP=0` restores hardware clipping on D3D11
for comparison. After the fix the player saw no fog-coloured ground at the
same spot. All 427 D3D11 compatibility tests pass on WARP and the RX 9070
XT. The Vulkan fixture passes, and fails with the previous geometry shader.

**Performance, unconfirmed.** At matched draw counts, the session after the
fix took a median of 19.8 ms per flip for 800 to 900 draws (21.0 ms for 900
to 1,000) against 17.5 ms (18.9 ms) in the session before it. The two
sessions covered different parts of the level and are not an A/B/A
comparison, so the geometry shader's cost is not established.

## 2026-12-15 review of an independent Brute Force loader

**Source review plus static generated-code reading; no retail run.** The
public project
[zackattackly/brute-force-recomp](https://github.com/zackattackly/brute-force-recomp)
(commit `2cad890`, v0.134, checked 2026-12-15) runs the same game by mapping
the executable at its Xbox addresses with its own kernel and an OpenGL
renderer. Its README gives `default.xbe` SHA-1
`98bf07467da835531dbcb6601b3a45d4c6aed53a`, which matches the local
executable identified by [retail.json](../fingerprints/retail.json), so its
guest addresses apply here. The repository has no licence file: only facts
(addresses, layouts, behaviour) are used, with credit, and no code was
copied. Its claims below are its own observations under its loader unless
this section says they were checked here.

### The I/O worker exits on a null handle

Their Milestone 76 reports that the game's file I/O thread `0x264620` waits
on `count + 3` handles, that the game can raise the count before it fills the
new array slot, and that the thread exits when the wait fails on the empty
slot, after which every read waits forever. Reading the current generation
(`20261212-021054-cec1ff96`) confirms the structure:

- `sub_00264620` calls XAPI `WaitForMultipleObjects` (`sub_002F4B72`) as a
  wait-any with no timeout on `[0x4433B0] + 3` handles at `0x443320`. A
  result of `-1` (failure), or index 2, branches to `sub_002F4CA0(0)`, the
  thread exit. Index 0 and 1 are fixed slots; slot 1 (`0x443324`) is a wake
  event.
- After each wake, the worker rewrites slots 3 onward from the list at
  `0x46B250` (node `+8`) without taking a lock, then reads the count again.
- Registration, `sub_002644B0`, links the node and increments `[0x4433B0]`
  under the critical section at `0x46B22C`, then signals slot 1 through
  `sub_002F4994` unless flag `0x443638` shows the worker itself is in a
  callback. Removal decrements the count the same way.

So the worker can copy the list before a node is linked and read the count
after it is raised, passing an unfilled slot. The slots start zeroed, and
the framework resolves a zero token to a null host handle, which makes
`WaitForMultipleObjectsEx` fail (`STATUS_UNSUCCESSFUL`). The worker then
exits and the poller in `sub_00265AD0` waits on completion byte `+5` forever.
That matches the retained startup-stall signature described
[below](#pre-movie-loader-polling-and-one-core-guest-scheduling): flips stop early with zero
draws while zero-delay `KeDelayExecutionThread` calls dominate. One-core
pinning narrows the window without removing it, which also matches.

This is a supported hypothesis, not an observed retail event. The bridge
logs only the first 20 multiple-object waits per run; none of the 29
retained logs that contain those lines shows a zero token in one. Four boots
of the 2026-10-30 run show zero tokens in single-object waits during Bink
thread start-up; that is a different call and was not analysed. A slot left
holding a closed handle after a removal would also fail the wait and is not
covered by the change below.

Local framework patch 0061 adds default-off `RECOMP_WAIT_ANY_SKIP_NULL=1`
([UPSTREAM](UPSTREAM.md) item 64). A wait-any leaves null handles out and
maps the result back to the caller's index; wait-all and all-null waits
still fail. In both modes the first 16 null-handle multiple-object waits are
logged, which gives retail runs direct evidence of the race. Brute Force
selects the option in direct startup and `build.py` runs, like patch 0047.
The new `kernel_wait_null` fixture passes in both modes: with the option off
a modelled worker fails on the empty slot and exits, and with it on the
worker survives, is woken through its wake slot and sees the job. The
existing `kernel_events` fixture still passes.

**Retail boots, 2026-12-15.** Four bounded boots of generation
`20261212-021054-cec1ff96`, rebuilt on toolkit tree `41e9d756` (the same runtime code as the committed
`72fca064`, whose fixture source differs only in line endings), ran
`build.py run --config Release --graphics` (D3D11, title defaults: one guest
CPU, patch 0047's backoff and patch 0061's skip) with a fixed 20-second
watchdog. Every boot ended with the expected watchdog exit 3.

| Boot | D3D11 flips at last summary | Logo movies opened | Null-handle line | Zero tokens in logged multi-waits |
| --- | ---: | --- | ---: | ---: |
| 1 | 1,506 | MGS, Digital Anvil | 0 | 0 of 20 |
| 2 | 1,326 | MGS, Digital Anvil | 0 | 0 of 20 |
| 3 | 1,392 | MGS, Digital Anvil | 0 | 0 of 20 |
| 4 | 330 (one summary) | MGS, Digital Anvil | 0 | 0 of 20 |

All four passed the point where the old stall stopped (2-14 flips with
zero-delay polls dominating): flips continued, the second logo movie opened
after the first finished, and ordinal 99 stayed out of the top-ranked
kernel calls. D3D11 draws stay at zero during the CPU-written logo movies,
as in the pre-patch 2026-12-11 language boots, so draws are not a progress
signal there. Multiple-object waits ran at the same rate as in those boots
(about 16 million in 20 seconds).

No boot reached the null-handle case, so the race remains unobserved here,
and four passing boots say nothing about its frequency: the old stall was
intermittent and these boots also had the one-core and backoff mitigations.
The patch does not change behaviour when no null handle occurs, which these
runs are consistent with.

Four more boots the same day turned both mitigations off
(`RECOMP_ZERO_DELAY_SLEEP=0`, `RECOMP_GUEST_CPUS=all`; patch 0061 still on).
Their logs lack the backoff and pinning start-up lines that boot 1 prints,
confirming the settings.

| Boot | D3D11 flips at last summary | Total flips | Logo movies opened | Null-handle line |
| --- | ---: | ---: | --- | ---: |
| 5 | 470 | 2,167 | MGS, Digital Anvil | 0 |
| 6 | 452 | 2,138 | MGS, Digital Anvil | 0 |
| 7 | 507 | 2,202 | MGS, Digital Anvil | 0 |
| 8 | 474 | 2,189 | MGS, Digital Anvil | 0 |

All four passed the old stall point with ordinal 99 outside the top ranks,
and none met a null handle. They flipped about 55% more often in the same 20
seconds than boots 1-3 (single runs, not a performance comparison). So
across eight boots, half with the mitigations off, the race was never
observed and startup never stalled. Before the v0.19 rebase the stall was
seen repeatedly without the mitigations
([below](#pre-movie-loader-polling-and-one-core-guest-scheduling)); this
generation may have changed its frequency, or eight boots may simply be too
few. The null-handle mechanism remains a statically supported hypothesis.
Logs stay local.

### Other findings from the review

These are the other project's results, not reproduced here.

| Area | Their finding | Our state |
| --- | --- | --- |
| Widescreen | The camera's projection object holds horizontal half-extent `+0x24` (1.0), vertical `+0x28` (0.75) and aspect `+0x2C` (4:3, forced at `0x6BA87` and `0x172CC1`). `0x6AB30` builds the projection from the viewport and `+0x24`; `0x6AD00` builds the left/right culling planes from `+0x24`, `0x6AD90` the top/bottom ones from `+0x28`. The gameplay camera rewrites `+0x28 = +0x24 × 0.75` every frame, so a widened object must be undone per object or the view grows each frame. Their wide mode is off by default because the view pulled back after each sprint; world-cell culling was not examined; the HUD is narrowed by a screen-space (`w = 1`) heuristic. | Input for [NEXTSTEPS E](NEXTSTEPS.md#e-true-hor-widescreen-camera-diagnostic-implemented-mode-pending) step 2; our trace saw only caller `0x0006BE90`. |
| Heap size and mission E01 | The big-block heap is sized from `MmQueryStatistics` through `GlobalMemoryStatus` (`0x2F2937`), used by `0x68020`: free memory minus the small pools minus 1.5 MB. With a fixed 12,000 available pages, E01's `objects-e01.ipn` (0x395A84 bytes) did not fit; the load was skipped without an error and later crashed at `0x2B97D3`, `0x2D5DCB` or `0x2C8B4A`. About 13,623 pages (a 35 MB heap) worked. | Boot sizing measured here: patch 0007 reports 13,444 pages, 179 below their working value ([below](#2026-12-15-big-block-heap-size-at-boot)). E01 has not been loaded. Upstream `main` reports about 8,192 pages. |
| Cutscene depth of field | In Rescue Brutus, the "and Brutus" shot reads the depth buffer as colour format `0x12` and blends three blur levels by it. That format sees the Z24S8 word as A = depth high, R = mid, G = low, B = stencil; the glow pass's `0x41` reads A = stencil. A wrong read darkens the shot. | Static check here (2026-12-15): the CPU path returns the host D24S8 word for a `0x12` or `0x1E` texture at the depth buffer (`zbuf_word` in the toolkit's `nv2a_pb_exec.c`), in the channel order they describe. D3D11 has no `0x12` alias and never writes GPU depth back to guest memory. With its aliases off (the default) it reads stale guest bytes. With either alias on, a `0x12` texture over GPU depth was rejected. The packed alias now covers `0x12`/`0x1E` ([synthetic](#2026-12-15-depth-read-as-linear-colour-synthetic)). The cutscene has not been run; it is probably in mission 1 (`m01_a` holds `m01_brutus_idle.gscr`), past the tutorial. |
| Aim assist | Lock-on links its target through `0xC4E70` / `0xC4EC0` (weak reference at character `+0x634` / `+0x638`); while set, stick turning is ignored at `0x11E5F4`. Stick friction (×0.75 while `+0x7DC > 0`) and magnetism toward the target under the reticle (`+0x5E4`) are applied at `0x13389D`. | Patch 0058's direct mouse look does not touch these. |
| Game clock | XAPI `QueryPerformanceCounter` (`0x2F2986`) is a bare `rdtsc`, `QueryPerformanceFrequency` (`0x2F2997`) returns 733,333,333, and Bink has its own `rdtsc` timer at `0x377780`. Unscaled, game time ran about 5× fast. | Not checked here; our movies have not been reported fast. |
| Long play | About an hour into `m04_c`, an AI line-of-sight ray met a collision-tree piece whose first word had been overwritten; the crash was at `0x2CCC1D`. The writer was not found and may be their loader. | Watch item for long runs. |
| Tick count | Their own timers compared host tick counts as signed values and broke after 24.8 days of uptime. | The framework sets `KeTickCount` from host uptime, while the console's starts near zero at boot. No title code is known to depend on it ([UPSTREAM](UPSTREAM.md) item 65). |
| Asset formats | Layouts for `.tex`, `.ivd` meshes and vertex types, `.chnl` animations, skeletons, terrain and `.ale` effects, with exporters run over every library. Their 12,645 textures plus a render-target placeholder and one unknown entry match our 12,647 sized entries with two exceptions. | Hypotheses for [ASSETFORMATS](ASSETFORMATS.md) to verify independently. |

Their findings agree with behaviour already implemented here: NV2A shadow
compares stored depth against the reference (the reverse of OpenGL's order),
texture border colour feeds the shadow projector, A8 formats `0x19`/`0x1F`
read as white with alpha, the glow chain samples a linear texture inside a
drawn surface, and visibility counts must be exact and retired in order (a
minimum of one let the sun's glare show through mountains; marking a report
done early made the glow flicker).

## 2026-12-15 depth read as linear colour, synthetic

**Synthetic only; no retail run.** The Rescue Brutus depth-of-field shot
reportedly reads the depth buffer as colour format `0x12`
([review](#other-findings-from-the-review)). The D3D11 packed alias
(`RECOMP_GPU_STENCIL_ALIAS=1`, default-off) previously covered only `0x41`.
It now also covers `0x12` and `0x1E` over an exactly matching tracked depth
surface. Each format uses the channel order the D3D11 texture decoder would
read from the guest's `depth << 8 | stencil` word. For `0x12` that is
A = depth high, R = mid, G = low, B = stencil, and `0x1E` forces A = 255.
The cached conversion now records its format, so switching formats at one
depth revision converts again.

The new `stencil-color` scene in [d3d11_test.c](../tests/d3d11_test.c) renders
five frames:

1. Guest-seeded depth read as `0x12`.
2. The same depth read as `0x1E`.
3. The same depth read as `0x41`.
4. A GPU depth/stencil clear (`0xC040807B`) read as `0x12`.
5. An ordinary `0x12` texture.

The CPU mode of the same scene gives the same values in all five frames,
except that its clear leaves the stencil byte zero because the CPU rasterizer
keeps no stencil. WARP and RTX 5070 hardware D3D11 match within 1/255 in
every channel. The complete D3D11 matrix passed 423 cases on WARP and
hardware.

Not established: the fixture was not run against the previous renderer to
show the old failure. Whether the cutscene goes dark with the alias off, and
whether it is correct with it on, needs the shot itself. The alias stays
off by default and D3D11-only; Vulkan still rejects it.

## 2026-12-15 campaign saves and level records

**Static reading of generation `20261215-202859-dc0ced82` and of local
saves; no game run.** This is groundwork for the campaign level route in
[NEXTSTEPS D](NEXTSTEPS.md#d-remaining-pipeline-and-compatibility-work).

**Campaign order (observed in data).** `common/campaign-bf.xmb` lists 18
campaign levels with 39 zone bundles, followed by multiplayer maps that have
no level id. The order is tutorial, m01, e01, m02, e05, m03, e06 (zones
`E06`, `E10`), m04, m05, e16, e23, m07, e13, m08, m09, e34, e40 and m14.
m01 (`M01_a`, `M01_b`) is the Rescue Brutus mission; its opening movies
include `Brutus_Intro_Final.bik`. E01 is a separate level, the third.
`python tools\campaign_save.py levels` prints the order with each level's
zones.

**Save layout (observed).** A campaign save is
`UDATA\4d53001e\<slot>\campaign.xmb`, a BXML gameflags file that decodes
exactly against the disc schemas. Unlike the global
files under `TDATA`, it has no `.sig` beside it. The slot also holds
`campaign_type.dat`, `SaveMeta.xbx` (`Name=QUICK001`) and `saveimage.xbx`,
which is a byte copy of the disc's `common/camp-save-image.xbx`. The ten
local Quick Campaign saves are identical to one another. They differ from
`common/default-gameflags.xmb` only in two `campaign` counters, `#fa24c672`
and `#f8ea029f` (1): the current zone's name hash and the highest level order
reached (see *Start zone* below).

**Level records (read from code).** Under `campaign/#eee5223a/<level id>`,
each level has `best-score`, `max-score` and eight bools in group
`#e9f7a818`. The hash of `best-score` matches `#e666afeb`. The gameflags
manager's vtable at `0x3A2228` reads a record through slot `0x1DC`
(`sub_00082C10`) and writes one through slot `0x1E0` (`sub_00082E80`). The
reader packs the bools, in schema order, into bits 0-7 of a byte.
`sub_00106D10` records a finished mission:

- It keeps the higher best score.
- The difficulty from `sub_00106B10` sets bit 0 (code 0), bit 2 (code 2)
  or bit 1 (any other code).
- With `sub_00106A80` true, it also sets bit 3, 5 or 4 for the same codes.
- Two other manager queries set bits 6 and 7.

**Mission Select (read from code).** `sub_000F0A30` labels a level with
English strings resolved from `string-table-en.xmb`:

| Status | Condition |
| --- | --- |
| **Locked!** | The level's list item carries a lock byte, or its record is missing. |
| **In Progress** | A positive value from another manager query, not the record. |
| **Mission Complete** | The record's bits 0-2 are not all clear. |
| **Available** | None of the above. |

*Not established:* the lock byte is set by whatever builds the list.
Whether a completed record for the previous level is enough to unlock the
next is a hypothesis. *Corrected 2026-12-16:* manager slots `0x1C0`/`0x1B4`
were noted here as the source of the current level. They give the current
save slot instead: `0x1C0` (`sub_00080B10`) returns field `+0x58C` and
reports whether it differs from the sentinel at `[0x46D064]`, and `0x1B4`
(`sub_00080AD0`) finds that slot's record. `+0x58C` is set when a slot's
gameflags load (`sub_00080790`) and cleared by `sub_00080A80`. The level a
loaded campaign starts is chosen by the save's current-zone field; see
*Start zone* below.

**Header word: a checksum the save loader checks (static, verified on local
saves, 2026-12-16).** Game-written BXML saves carry a u32 at offset `0x0C`:
`0x0FF0DF8B` in `campaign.xmb` and different values in the `TDATA` files.
Disc files hold zero there, and the BXML reader at `0x254860` does not read
it. The save loader does; see *Load check* below for the derivation.

**Tools (synthetic and local).** `tools\bfassets` can now encode BXML. A
greedy LZSS parse, which the game's decoder reads like its own, re-encodes
all 759 disc descriptors and the three local game saves to the same tree.
The seeded `campaign.xmb` is 4,303 bytes; the game wrote 4,749.
`tools\campaign_save.py` builds a save root in which the levels before a
chosen one are completed. It now writes the checksum for the new bytes;
`--header-word keep` or `zero` reproduces the refused seeds below.

**Seeded e01 save refused (observed, two retail runs, 2026-12-15).**
Generation `20261215-202859-dc0ced82`, D3D11, `build.py run
--experimental-tutorial`, with `BRUTEFORCE_SAVE_ROOT` and `RECOMP_SAVE_DIR`
on a root seeded by `campaign_save.py seed --next e01` from slot
`11075D0E9547` (tutorial and m01 completed, difficulty 1, header word
`0x0FF0DF8B` kept; 4,303 bytes). At boot, before the first logo movie, the
game opened `SaveMeta.xbx` and the seeded `campaign.xmb` without error.
Loading the slot from the menu then showed *Attention: Unable to load
"QUICK001"*. The game did not reopen the file at that point, so it decided
from what it read at boot. It wrote nothing back, and no level bundle was
opened. The first of the two runs ended at the menus without a load attempt.

So the game rejects this rewrite. The static trace below explains why: the
kept word no longer matched the checksum of the re-encoded bytes
(`0xEE02FC08`). A seed with the right checksum loads; see the next entry.

**Checksummed e01 seed loads but starts the tutorial (observed, one retail
run, 2026-12-16).** Same generation and command, operator-driven. The root
was seeded by `campaign_save.py seed --next e01 --slot 11075D0E9547`: the
same records as above, with header word `0xEE02FC08` (checksum). At boot the
game read `campaign.xmb` and `campaign_type.dat`, and the menu listed
QUICK001 as loadable. Loading it wrote `SaveMeta.xbx` and `campaign.xmb`
back, played `Campaign_Intro.bik`, and opened `tutorial.tgz`; no other
level bundle was opened. Mission Select was not visited, so its statuses
were not observed.

The written-back file is 4,749 bytes. Its word `0xFBB297FC` matches
`bxml.save_checksum`, a check on a file the game wrote itself. Against the
original slot, its tree differs only in the four seeded values: the best
scores (5000, 14000) and completion bit 1 of the tutorial and m01. The game
kept them and added nothing. So completed records alone do not choose the
level a loaded Quick Campaign starts with.

**e01 seed with the start fields reaches e01 (observed, one retail run,
2026-12-16).** Same generation (`20261215-202859-dc0ced82`), D3D11,
`build.py run --experimental-tutorial`, operator-driven, with
`BRUTEFORCE_SAVE_ROOT` and `RECOMP_SAVE_DIR` on a root seeded by
`campaign_save.py seed --next e01 --slot 11075D0E9547`. The records match
the previous entry; `#fa24c672` is `0x15A30A10` (`E01`) and `#f8ea029f` is 9
(header word `0xF8DA8500`, checksum). The operator loaded QUICK001. It went to
a mission list offering *Welcome to the 23rd!*, *Rescue Brutus* and
*Cemetary Gates*. The operator chose *Cemetary Gates*. The runtime log shows
`mb03.bik`, then `E01.tgz`, `ml-sounds\en\E01-en.tgz`, `sounds\e01.xwb` and
the e01 scripts (`E01_Startup.gscr`, `e01_final.gscr`,
`e01_success_script.gscr`). The operator saw the cinematic and then the
mission with its intro vignette. `Campaign_Intro.bik` and `tutorial.tgz` were
never opened. The written-back `campaign.xmb` is 4,749 bytes with a matching
checksum (`0xED6AEEF4`). It keeps the zone `E01`, order 9 and the seeded
records; e01 is not marked completed.

Against the previous run, the save differed only in the two start fields and
the checksum. Loading it then went to the mission list instead of the intro
and tutorial. So the start fields decide what a loaded campaign does.
*Not separated:* whether the list entries come from the records or from
`#f8ea029f`, and whether the plain *continue* action (`sub_000F7140`) starts
`E01` directly, since the list was used. The three entries are the tutorial,
m01 and e01, the levels up to the seeded one.

**M01_b seed starts m01 at its second zone (observed, one retail run,
2026-12-16).** Same generation, renderer, command and slot, operator-driven,
with a root seeded by `campaign_save.py seed --next m01 --start-zone M01_b`:
tutorial completed, `#fa24c672` = `0x006CF4FD` (`M01_b`), `#f8ea029f` = 3,
header word `0x03E9A2CB`. After QUICK001 was loaded, the log shows
`M01_CS2.bik`, then `M01_b.tgz`, `ml-sounds\en\M01_b-en.tgz`,
`sounds\m01_b.xwb` and the m01_b scripts (`m01_b_farcast_out`,
`m01_b_shaman_intro`, `m01_b_vengar`); `m01_a.tgz`, `tutorial.tgz` and
`Campaign_Intro.bik` were never opened. The operator loaded the slot, which
went to the mission list, chose *Rescue Brutus*, and saw the mission start
partway through, with Brutus being broken out of his crate. The written-back
save has a matching checksum (`0x1659C93F`) and keeps zone `M01_b`, order 3
and the seeded records.

So the start zone selects a zone within a level, not only the level, and a
later zone can be reached without its earlier zones. Loading went to the
mission list again, and the m01 entry started at `M01_b`, so the list
starts the saved zone when it belongs to the chosen level. Whether plain
*continue* starts the saved zone without the list is still unchecked.
*Observed, cause unknown:* lighting was overbright from some view angles, like the tutorial defects seen earlier. The
log confirms only D3D11; the other render options in effect were not
recorded, so this is not yet attributed to a renderer option or to the
level.

**Start zone (static, generation `20261215-202859-dc0ced82`, `default.xbe`
of the USA disc, 2026-12-16; no game run).** A loaded campaign starts in the
zone named by `campaign/#fa24c672`, not by the level records. All local
saves, and the seeds, hold `0x0552DC31` there, which is `name_hash("tutorial")`,
the tutorial's zone file name. That explains the tutorial start above.

- *Fields.* The gameflags manager's translation unit has static path tables
  at `0x401F50` (`campaign/#f8ea029f`), `0x401F58` (`campaign/#fa24c672`)
  and `0x401F60` (`campaign/#1a98de0a`). The hashes are not `.text`
  immediates. Copies of the same tables in other TUs have no confirmed
  users.
  `sub_00078F90` copies the three into a slot record at `+0x48`, `+0x4C` and
  `+0x50`. It is called by the boot-time loader `sub_0007AB60`, by
  `sub_00080790` and by `sub_0007E9B0`.
- *Writer.* `sub_0007E9B0` hashes the current zone's name into `#fa24c672`
  and raises `#f8ea029f` to the current level's order number.
- *Level order.* The int attribute `#f590f443` of each level's `#1b8535f0`
  child element (not of the level element itself) is stored at level `+0x14`
  (`0x1A3FD8`). It is 1, 3, 9 and 17 for tutorial, m01, e01 and m02, up to 157
  for m14, and −1 for the multiplayer maps, so the saves' `#f8ea029f = 1` is
  the tutorial's. Manager slot `0x70`
  (`sub_00084B60`) picks the next level as the smallest order above the
  current one.
- *Current zone.* Manager slot `0x5C` (`sub_00084A90`) stores the current
  zone name at `+0x65C`; slot `0x60` returns it. Slots `0xE0`/`0xE4` resolve
  it to its level and zone. Slot `0xD4` (`sub_00080B70`) finds the level
  containing a zone by name hash; slot `0x74` (`sub_00084C00`) gives the
  zone's index (zones are `0x4C` bytes). The hash is the save checksum's
  case-folding CRC (`0x2383B0`), so it equals `bfassets` `name_hash`.
- *Start paths.* `sub_000F8AB0` dispatches hashed menu actions:
  - `0x1B744C5F` → `sub_000F7140`, *continue*: read the slot record
    (slot `0x1B4`), find the level and zone index for its `+0x4C` hash, fail
    if missing, then set that zone current and start (`0x102120`,
    `0x84D50`).
  - `0x00245356` → `sub_000F7230`, *new campaign*: the level with order 1
    (slot `0xDC`), its first zone.
  - `sub_000F4C00` finds a level by id (slot `0xD8`), sets a zone and
    starts the same way. Probably the Mission Select start; *not confirmed*.

*Hypothesis, not run:* setting `#fa24c672` to `name_hash` of a level's first
zone (`E01` is `0x15A30A10`, `M01_a` is `0x1B65A547`) makes *continue* start
that zone. A later zone of a level (`M01_b`) should work the same way,
since the lookup is by zone. Whether `#f8ea029f` must match the level's
order for Mission Select is unchecked. `#1a98de0a` (−4 in all saves) is
written through slot `0x230` (`sub_0007C750`) from the start paths; its
meaning is unknown.

*Seeder (tool only, 2026-12-16; no game run).* `campaign_save.py seed` now
writes the start fields: `#fa24c672` gets `name_hash` of the `--next`
level's first zone, or of `--start-zone`, and `#f8ea029f` gets that level's
order number. `--start-zone keep` leaves both unchanged. The field is a
signed int, so hashes with the top bit set are stored negative; nine of the
18 first zones have one (`e05`, `M03_a`, `E06`, ...). Synthetic tests cover
these cases. On the local disc data and saves, every one of the 39 campaign
zones seeds, re-decodes to the edited tree, passes the checksum, and `show`
names the zone and order back. Retail runs reached e01 through the mission
list and started m01 at `M01_b`; see *e01 seed with the start fields reaches
e01* and *M01_b seed starts m01 at its second zone* above.

**Load check (static, generation `20261215-202859-dc0ced82`,
`default.xbe` of the USA disc, 2026-12-16).** At boot, `sub_0007AA00` walks
`u:\`. For each slot directory, `sub_0007A970` asks whether `campaign<ext>`
or `campaign_type.dat` exists, through slot `0x24` of the object at
`[0x4432F8]`. That object is not the gameflags manager. Its vtable is
`0x394088`, the only table whose slots match every call site's argument
count, and its slot `0x24` (`sub_0023B540`) is an existence test: it
resolves the path through a search list (`sub_0023B560`) and calls
`0x2F3071`, which returns −1 for a missing file. Slots with a campaign file
are loaded by `sub_0007AB60` (gameflags manager, `this` passed on the
stack), which fails the slot unless every step holds:

1. `sub_0023A280(campaign path)` succeeds. It opens the file through slot
   `0x0C` of the same object, and `sub_0023A0C0` reads the 16-byte header.
   The magic must be `BXML`. The word at `0x0C` is taken as the expected
   value and zeroed in the buffer. A CRC is then run over the header and
   every following byte, in `0x800`-byte reads. The result must equal the
   expected value.
2. `campaign_type.dat` is exactly 8 bytes, and its two u32 are equal (all
   local slots hold zero bytes).
3. If manager slot `0x1A4` returns a package for the type,
   `package_name.dat` is `0x21C` bytes and its first `0x14` bytes equal a
   digest of the next `0x208`, computed with `0x2F338C`, `0x2F3315` and
   `0x2F332F`. These are probably the XAPI signature functions; not
   checked. Not reached for type 0.
4. The `gameflags` document parses (`sub_00078200`, `sub_00078280`,
   `sub_00076A80`).

On any failure it calls manager slot `0x270` with the slot name. This
matches the observation: the file was read at boot, and the menu later
reported the slot as unloadable without reopening it.

The CRC (`sub_00238370` for the header, the loop at `0x23A160` for the
rest) starts at `0xFFFFFFFF`. For each byte it computes
`crc = (crc >> 8) ^ T[(F[b] ^ crc) & 0xFF]`, and complements the result
at the end. Two details defeated the earlier offline search:

- `T` (`0x3BC150`) is the reflected CRC-32 table for `0xEDB88320`, but
  generated with an arithmetic right shift, so most entries below `0x80`
  have a different top byte from the standard table.
- `F` is indexed by a **sign-extended** byte at `0x3BC550`. Bytes
  `0x00`-`0x7F` map to ASCII lower case; bytes `0x80`-`0xFF` read the 128
  bytes before the map, which are `T[0xE0..0xFF]`.

`bxml.save_checksum` generates both tables (they match the executable's
byte for byte) and reproduces word `0x0C` of all 15 local game-written
`.xmb` files: 13 `campaign.xmb` slots and the two `TDATA` files. The
refused seed holds `0x0FF0DF8B` where its bytes give `0xEE02FC08`.
`campaign_save.py show` now reports whether the word matches.

*Earlier offline search, superseded:* the plain CRC-32 variants, Adler-32,
FNV-1a, sums and HMAC-SHA1 with the certificate key did not match, because
of the two table details above. HMAC-SHA1 also does not reproduce the
`TDATA` `.sig` files; that remains unexplained.

## 2026-12-15 big-block heap size at boot

**One retail boot, generation `20261215-202859-dc0ced82`, Release,
`--experimental-tutorial --no-audio`, stopped after 45 seconds.**

Static reading: `0x68020` has one caller, the 640x480 graphics initializer
`0x68340`, so the heap is sized once per boot and not per mission. It reads
`GlobalMemoryStatus` into a 0x20-byte frame, subtracts the page-rounded sizes
of the fixed pools described at `0x3FFB84`-`0x3FFC08` and 0x170000 bytes, and
returns the remainder divided by 16. `0x68340` passes that count to
`0x2376B0` for the heap at `0x3FFB80`.

A title-side hook (`sub_00068020` in
[recomp_manual.c](../src/recomp_manual.c)) logs one `[HEAP-SIZE]` line after
the game's own call, without changing guest state. Observed:

| Value | Here (patch 0007) | Review: worked | Review: failed |
| --- | ---: | ---: | ---: |
| Available pages | 13,444 | about 13,623 | 12,000 |
| Big-block heap, bytes | 36,384,768 | 37,117,952 (derived) | 30,470,144 (derived) |

Total pages were 16,384 (64 MB retail), and the pools plus the 0x170000
reserve took 18,681,856 bytes. The review's heap sizes are derived by
assuming the same pool sizes. Their 13,623 pages then give 35.4 MiB, which
matches their "35 MB". Our heap is 733,184 bytes smaller than their working
heap and 5,914,624 bytes larger than their failing heap.

Inference, not tested: E01 probably fits, because our heap is much closer to
their working value than to their failing one. Their run gives no failure
threshold between the two, and this run did not load E01. Patch 0007 counts
allocations made before the call, so the figure may differ with other
options or saves.

## 2026-12-14 Vulkan presentation filters against D3D11

**Synthetic only; no retail run.** These results are for NEXTSTEPS F-V3
step 1 on the working tree after commit `dea2240`, built with the pinned
DXC v1.9.2609. The fixture ([vulkan_test.c](../tests/vulkan_test.c))
presents one 64x48 pattern through the Vulkan presenter's CPU route. The
pattern has red and green ramps, hard blue diagonal stripes, a one-pixel
checkerboard and a white line. The fixture compares the swap chain with the
production D3D11 passes in `render_scale_d3d11.c`, run on WARP on the same
pattern. Both pictures fill the client, so no bars are compared.

| Case | RTX 5070 against WARP | Radeon iGPU against WARP |
| --- | --- | --- |
| FSR 1, 2.5x, 0.2 stops | max 7/255; 2 of 57,600 channels over 2 | max 1/255 |
| Catmull-Rom, 2.5x | max 2/255 | max 2/255 |
| Box, 0.625x | max 1/255 | max 1/255 |
| Copy, 1x | exact | exact |
| FSR 1, 3.125x, 1 stop | max 1/255 | max 1/255 |
| FSR 1, 6.25x, 1 stop | max 2/255 | max 1/255 |

- **Tolerance.** The fixture accepts 2/255 per channel, except that 1
  channel in 2,000 may reach 8/255. With
  `BRUTEFORCE_VULKAN_FILTER_REFERENCE=hardware`, the reference runs on D3D11
  on the RTX 5070 instead. Every FSR 1 channel was then within 1/255 (17 of
  360,000 differed at 6.25x), Catmull-Rom differed in one channel and box
  matched exactly. So the two NVIDIA outliers against WARP are WARP's
  rounding in EASU's float edge decisions, not a difference between the
  shaders.
- **A zero sharpness from a missing header.** The first comparison failed
  at 35/255 on edges. Reading back EASU alone through a 1:1 box pass matched
  D3D11 exactly, which isolated RCAS. The disassembled RCAS SPIR-V was a
  faithful translation, and a printed push constant showed `con0.x` = 0.
  `vulkan_present.c` had not included `<math.h>`. The FSR headers' C path
  calls `exp2f`, which C then declares as returning `int`, so `FsrRcasCon`
  stored zero and RCAS did nothing. MSVC reports this as C4013 at level 3,
  and the project builds at `/W1`, so nothing warned. The comparison with
  D3D11 caught it; a smoothness or flat-colour check would not have.
- **Two pre-existing presenter races.** On the Radeon iGPU even the 1:1
  copy failed, with black blocks that changed from frame to frame. The
  presenter cleared the swap-chain image and then blitted into it with no
  barrier between the two transfer writes, and that driver overlapped them.
  Synchronization validation (`VK_LAYER_VALIDATE_SYNC=true`) then reported
  a write-after-read hazard at the swap-chain image's first layout
  transition. Its source stage was `TOP_OF_PIPE` or `BOTTOM_OF_PIPE`, not
  the acquire semaphore's `TRANSFER` wait. Both are fixed. Both predate the
  filters and affected all Vulkan presentation, including the 2026-11-21
  and 2026-11-23 retail runs. Retail runs were on NVIDIA, where neither
  showed. After the fixes, the whole fixture, scaled and native children
  included, passes on both GPUs with core and synchronization validation
  and no messages.
- **HLSL version.** DXC defaults to HLSL 2021, which rejects the FSR
  headers' vector ternaries (`ffx_a.h` line 2040). The presenter's shaders
  are compiled with `-HV 2018`; the base shaders keep the default.
- **Validation on this machine.** A stale Epic Online Services overlay
  registration makes the loader report `loader_get_json` errors through the
  debug messenger, which fails every validated run (see F-V1 in COMPLETED).
  Pointing `VK_IMPLICIT_LAYER_PATH` at an empty folder for the run skips all
  implicit layers. Every validated result above was taken that way.

## 2026-12-12 DPI-aware window and true 2x FSR 1 at 720p, retail

**Two retail runs, UPSTREAM item 63 and NEXTSTEPS milestone 11, step 6.**
Release build with toolkit patch 0060 (tree `2a98872c`; executable
`259b993a…`), generation `20261212-021054-cec1ff96`, 12 raster threads,
an RTX 5070, and the 3440x1440 panel at 150% scaling. Both used D3D11
with `RECOMP_GPU_SCALE=1.5` (the 720p preset), `RECOMP_GPU_UPSCALE=fsr1`
at 0.2 stops, timing on, mipmaps, audio and vsync on, and the launcher's
mouse aim (`RECOMP_MKB=1`, `RECOMP_MKB_KEYS=0`, `RECOMP_MKB_LOOK=direct`).
A separate per-monitor-aware poller sampled the window, its client area in
screen pixels, the cursor clip and the foreground window once a second. Results are local under
`analysis\bench\20261212-044209` (fullscreen, movement scene),
`analysis\bench\20261212-044507` (windowed, stationary scene),
`analysis\dpi-check-20261212` and `analysis\upscale-capture-20261212-2x`.

- **Awareness (observed).** Both runs logged `DPI awareness per-monitor
  v2; window 144 dpi, client 960x720 (scale 1)`.
- **Fullscreen (observed).** All 157 samples: 144 dpi, the game in front,
  client area 3440x1440, the whole panel (it was 2293x960 logical before
  0060). The presented resolve went from 960x720 to **1920x1440**, a true
  2x, in all 15 reports (8,705 resolves), where the previous run gave
  1280x960. FSR 1 averaged 110.6–118.1 µs per report, none untimed or
  disjoint; single resolves reached 761 µs. Against about 50 µs at
  1280x960 that tracks the 2.25 times as many output pixels. These are
  GPU durations, not a frame-rate comparison.
- **Matched 2x captures.** 18 source/Catmull-Rom/FSR 1 sets, frames 1041
  to 15147, with Catmull-Rom at 47.9–50.9 µs and FSR 1 at 98.5–105.2 µs on
  the same frames. Not yet reviewed by the user.
- **Windowed (observed).** The window was 982x776 at (1229, 296), centred
  on the work area, with a 960x720 physical client area, the same apparent
  size the unaware window had. The resolve was an exact copy, 960x720 to
  960x720 (about 5–6 µs). In 90 of 97 samples, from the eighth second until
  the window closed, the cursor clip equalled the client area exactly,
  excluding the 45-pixel title bar. The first seven samples predate the
  mouse layer's capture and were unclipped. In fullscreen the clip equalled
  the whole panel, which on one monitor cannot be told from no clip.
- **Not covered.** No real mouse movement was made, so aim was not
  exercised. Raw-input counts do not depend on DPI. Not checked: 100%
  scaling, two monitors with different scales, and `RECOMP_DPI_AWARE=0`
  in retail.
- **Not a benchmark.** The fullscreen run captured. Its summary's rates
  (stationary 36.955 flips/s, movement 80.04 whole-frame changes/s) and
  the windowed run's 38.881 stationary flips/s are flips and whole-frame
  changes, not distinct world frames.

## 2026-12-12 DPI-aware framebuffer window, synthetic

**Synthetic only; no retail run.** Toolkit patch 0060 (tree `2a98872c`)
makes the process per-monitor (v2) DPI aware before the framebuffer window
opens ([UPSTREAM](UPSTREAM.md) item 63). On the development machine's
3440x1440 panel at 150% scaling, the `fb_present_dpi` fixture observed:

- **Awareness.** The fixture process starts DPI-unaware and is told 96 dpi.
  After the patch's call it is per-monitor v2, and the system reports 144
  dpi.
- **Window size.** At `RECOMP_WINDOW_SCALE=2` the work area (1392 rows
  usable) cannot hold a 1920x1440 client area, so the window steps down to
  scale 1. Its real client area is 960x720 physical pixels, the size asked
  for. From the old code's arithmetic (not re-run), the unaware window
  stepped down the same way in logical pixels (640x480 of a 2293x928 work
  area, stretched to the same 960x720). So the windowed size on this
  display should not change; only the stretch goes away.
- **Retail.** The expected fullscreen size, a 3440x1440 client area and
  a 1920x1440 picture, was then observed in retail (the entry above).

## 2026-12-12 FSR 1 retail timing and matched captures at 720p

**One retail run, NEXTSTEPS milestone 11, step 6 (partial).** Release build of
today's tree (toolkit tree `b61c9ef7`, framework patches through 0059;
executable `e545743b…`), generation `20261212-021054-cec1ff96`. `bench.py --scene movement --runs 1
--retries 0 --no-profile`, D3D11 with `RECOMP_GPU_SCALE=1.5` (the 720p
preset), `RECOMP_GPU_UPSCALE=fsr1` at 0.2 stops, mipmaps on, audio on,
vsync on, `RECOMP_FULLSCREEN=1`, an RTX 5070, timing on and a capture every
500 upscaled publishes. Results are local under
`analysis\bench\20261212-041820` and `analysis\upscale-capture-20261212`.

- **Display scaling (observed).** The picture was 1280x960, not 1920x1440.
  The display is a 3440x1440 panel at 150% scaling. The game is not
  DPI-aware, so its fullscreen client area is 2293x960 logical pixels, and
  Windows stretches the presented frame 1.5x to the panel. The run is
  therefore a 1.33x upscale (960x720 to 1280x960), not the 2x step 6 asks
  for, and what reached the panel was stretched again by the compositor.
  This applies to every preset on a scaled display, including the 4K
  default. It is a framework gap ([UPSTREAM](UPSTREAM.md) item 63),
  since addressed by patch 0060
  ([retail check](#2026-12-12-dpi-aware-window-and-true-2x-fsr-1-at-720p-retail)).
- **GPU time (timestamps).** The presented FSR 1 resolve, 960x720 to
  1280x960, averaged 49.5–53.5 µs over each of 18 ten-second reports
  (9,874 resolves in all, none untimed or disjoint). Single resolves
  reached 400 µs. On the 17 captured frames, with both filters run on the
  same frame, Catmull-Rom took 25.7–29.0 µs and FSR 1 45.8–48.7 µs, so FSR
  costs about 20 µs more per frame at this size. These are GPU durations;
  the run made no frame-rate comparison.
- **Captures.** 17 matched source/Catmull-Rom/FSR 1 sets from frames 1032
  to 14498: opening movies, menus, the briefing and tutorial gameplay with
  the HUD. One gameplay pair inspected side by side lines up exactly, and
  FSR 1 gives visibly crisper HUD bar edges. The user has not reviewed the
  set.
- **Not a benchmark.** Each capture waits for the GPU. The bench summary's
  flip rates (stationary 39.9 flips/s, movement 65.5 changes/s) are flips
  and whole-frame changes from a capturing run, not distinct world frames.

## 2026-12-12 FSR 1 publish failure, synthetic

**Synthetic only; no retail run.** These results are for NEXTSTEPS milestone
11, step 5, in the synthetic build `build\smoke` on an NVIDIA GeForce RTX
5070.

- **What fails.** A hidden 800x600 presenter takes one 80x80 picture
  upscaled into the 800x600 shared frame. Then one of three failures is
  injected into the next publish: the existing `shared-resolve` hook (with
  Catmull-Rom and with FSR 1), a failed map of the EASU constants, or a
  failed map of the RCAS constants after EASU has written the intermediate.
- **Observed.** In every case the producer prints the resolve failure once,
  submits nothing more, and gives the shared frame back on key 0. The
  presenter then finds no shared frame and uploads the CPU picture. Guest
  readback returns the new colour on that frame and the next. Shared
  presentation stays off for the rest of the run; that was already the
  design for a failed resolve.
- **Mutation check.** With the failure path releasing key 1 instead of 0,
  the fixture failed at its key check.
- **WARP.** The fixture cannot run on WARP. The presenter always uses the
  hardware adapter and fails to open a WARP device's shared frame
  (`0x80070057`), as the existing live-window fixture already shows. So
  this gate has hardware coverage only.

## 2026-12-12 FSR 1 presenter filter and launcher choice, synthetic

**Synthetic only; no retail run.** These results are for NEXTSTEPS milestone
11, steps 3 and 4, on toolkit tree
`b61c9ef7f9dbd922b814d3ff6d88322cd788bd64` (patch 0059). They ran on an
NVIDIA GeForce RTX 5070 (the presenter always creates a hardware device).

- **Presenter output.** A 16x12 frame enlarged 4x into an 80x48 window, at
  the default 0.2 stops, kept flat mid-colour, black and white within 2/255,
  with black bars. A grey edge of 0x20 and 0xE0 (32 and 224) came out at
  28 to 227. That is the same small RCAS overshoot the D3D11 producer showed
  ([below](#2026-12-12-fsr-1-d3d11-producer-synthetic)), here clamped by the
  8-bit back buffer. The edge crossed 50% within one pixel of the picture's
  centre on every row.
- **Mutation check.** With RCAS's offset into the letterboxed rectangle
  removed from the shader, the fixture failed at the edge-position check.
  So the check finds a picture drawn at the wrong place in the window, which
  flat colours cannot show.
- **Embedding.** `cmake/EmbedFsr1.cmake` reproduces both headers byte for
  byte (SHA-256 checked) in about 0.3 s. The framework build needs no
  Python step for it.
- **Pre-existing fixture rot.** The presenter-capture suite
  (`tests/presenter_capture/run_windows.ps1`) had not linked since the
  v0.19 rebase. `executor_capture_test` lacked v0.19's
  `xbox_Nv2aPgraphRaise`/`WaitAck`, and since patch 0057 the fixtures that
  include `fb_present.c` lacked the `mkb_*` pointer functions. Stubs now
  live in 0052 and 0057, and all 23 tests pass, 3 of them new. No
  production code was wrong. The suite had simply not been run since.
- **Launcher fit.** The Tk launcher's Display tab, with the new Upscaling
  and FSR 1 sharpening rows, needs 369 of the 497 pixels its notebook has at
  the default 860x650. The manifest validates against RecompLauncher's
  published schema.

## 2026-12-12 FSR 1 D3D11 producer, synthetic

**Synthetic only; no retail run.** These results are for the D3D11 FSR 1
pass (NEXTSTEPS milestone 11, steps 1 and 2) in the synthetic build
`build\smoke`, on WARP and on an NVIDIA GeForce RTX 5070.

- **Compile cost.** `D3DCompile` at `ps_5_0` with `/O3` takes 43–50 ms for
  EASU and 11 ms for RCAS in a standalone timing. Inside the renderer, both
  take 53–64 ms, once at resolve initialization and only when FSR is
  selected. That is small enough to keep the existing runtime-compile
  pattern. A build-time fxc step would add a Windows SDK tool dependency.
- **Matching output.** WARP and the RTX 5070 gave identical
  four-decimal ranges for every fixture case.
- **RCAS overshoot.** RCAS's limiter keeps its output within 0 to 1, not
  within the source's local range. A one-pixel checker with red 0x20/0xE0
  (0.1255 to 0.8784) upscaled 2x comes out at 0.1056 to 0.9391 at 0 stops,
  0.1087 to 0.9261 at the default 0.2, and 0.1209 to 0.8881 at 2. At one
  extra column (33 from 32) it reaches 0.0866 to 0.9973 at 0 stops. HUD
  text and fine high-contrast patterns are the likely places to see
  ringing; the retail review in step 6 should look there.
- **Flat colours.** Flat colour, black and white stay within 2/255 at 2x,
  1.5x and one extra column, at 0, 0.2 and 2 stops. In float targets no
  channel was NaN or infinite, including on flat black, where RCAS's `hitMin`
  term multiplies zero by the reciprocal of zero.
- **A hidden build defect.** The project builds C at MSVC `/W1`, which hides
  C4013 (implicit function declaration, level 3). `ffx_a.h` expects the
  includer to provide `<math.h>`. Without it, `exp2f` was implicitly
  declared and `FsrRcasCon` silently produced all-zero constants, which
  means no sharpening. The constant check in the fixture caught it, and
  `render_scale_d3d11.c` now includes `<math.h>`. A `/W4` syntax pass over
  the changed files shows no warnings in the new code.

## 2026-12-12 real-mouse speed preference

**User report, real mouse, direct look (toolkit tree `00856c86`):** at the
launchers' then-default speed 4 (`RECOMP_MKB_SENS=1`, 0.05° per count) the
mouse felt slow. Speed 8 (`RECOMP_MKB_SENS=4`, 0.2° per count, 450 counts per
90°) felt natural. This is one player's preference; the mouse's DPI and
Windows pointer settings were not recorded. Raw input reads counts before
Windows pointer speed or acceleration, so only the DPI should matter. The
launchers now default to speed 8.

## 2026-12-12 the pointer is hidden and real-mouse aim is slow

**User report, real mouse, launcher defaults with Mouse aim on, toolkit tree
`fb4284a2`:** the pointer stayed visible over the game window, and even at
Mouse aim speed 8 (`RECOMP_MKB_FULL=8`) the mouse barely moved the
character's aim.

**Pointer, cause (observed):** the mouse layer hid the pointer with
`ShowCursor(FALSE)` from `mkb_merge`, which runs on the title's pad-poll
thread. That thread owns no window, and `ShowCursor`'s display count belongs
to the calling thread. The presenter window's thread kept its count and its
class arrow cursor. The `input_mkb_capture` fixture shows this directly:
after a worker thread calls `ShowCursor(FALSE)`, the main thread's count is
unchanged. The hide was never checked before; the
[previous finding](#2026-12-12-mouse-aim-turns-the-camera) listed it as not
verified.

**Pointer, fix and retail check:** framework patch 0057 has the layer set a
flag only, and the presenter window (`fb_present.c`) answers `WM_SETCURSOR`
over its client area with no cursor while the flag is set. When the flag
changes, the presenter's loop re-sends `WM_SETCURSOR`, so the change shows
without waiting for the pointer to move. One retail run, generation
`20261211-182357-1ba3179b`, Release, tree
`71d1a7196629abe092afebb0fb779f6bcc06481e`, launched through
`launcher.start_game` with Mouse aim on and other settings at their defaults,
isolated data folder, no controller. A DPI-aware helper focused the window
after 20 s and put the pointer at the client centre. It then injected 20
two-count moves; the `RECOMP_MKB_TRACE` lines showed the layer draining
them. `GetCursorInfo` then gave no cursor and not showing, twice, 1 s
apart. After F9, with no movement, it gave the arrow, showing. After F9
again it gave no cursor. Not checked: the FMV window (`video_pump.c`), which
does not take part, and the GL/SDL presenters.

**Aim speed (hypothesis, not measured):** the layer reports the mouse as a
right-stick deflection, and `RECOMP_MKB_FULL` is the count of mouse units
per 60 Hz frame that gives full deflection. At speed 8 that is 8 counts per
frame, about 480 counts/s, so ordinary hand movement on any common mouse
already pushes the stick fully. The camera then turns at the game's own
full-stick rate, which no layer setting can exceed. The speed setting only
changes how little movement reaches that cap. The injected run in the
previous finding, at full push, moved the horizon 52–80 px per three
flips on a 640-wide frame. This has not been converted to degrees per
second. Whether the title also ramps its turn rate up while the stick is
held is not established. If it does, short mouse movements would turn the
camera less than their stick value suggests. Faster or one-to-one aim needs
a title-side change in `src/`: scaling the title's turn rate while the mouse
aims, or writing the camera's yaw and pitch directly. The
[next finding](#2026-12-12-right-stick-turn-speed-and-the-camera-path)
measured the rate and found the ramp and a larger dead zone.

## 2026-12-12 right-stick turn speed and the camera path

Three retail launches, generation `20261211-182357-1ba3179b`, Release,
D3D11 at the launcher's defaults, audio off, isolated empty saves, no
controller. Runs 1 and 2 used tree `71d1a7196629abe092afebb0fb779f6bcc06481e`.
Run 3 used the same tree plus a local, uncommitted change that made
`RECOMP_WATCH` also print the host instruction pointer. That change was
reverted and the game rebuilt. Bench's Quick Campaign pad script reached the
tutorial, and bench's tutorial inputs followed. Stick input then came from
`RECOMP_PAD_LIVE` at full throw. A helper read guest memory from outside the
process. Run 1 ran at 32–76 flips/s in the measured window, every flip a
changed frame.

**Turn speed (observed, run 1).** Yaw and pitch were sampled at about 250 Hz
from the D3D view matrix at `0x0037E058` (3x4: right, up and forward rows
with the position, `0x0037E058`–`0x0037E084`). Yaw is
`atan2(m[0][2], m[0][0])`; pitch is `asin` of the forward row's height. The
rotation does not change at rest.

| Right-stick hold | Turn | Starts after | Rate per 0.25 s window (deg/s) |
| --- | --- | --- | --- |
| right 100 ms | 10.6° | 84 ms | 42 |
| right 250 ms | 22.9° | 80 ms | 91 |
| right 500 ms | 47.9° | 83 ms | 101, 90 |
| right 1000 ms | 119.4° | 79 ms | 96, 102, 116, 164 |
| right 2000 ms | 350.3° | 103 ms | 107, 92, 132, 174, 242, 211, 217, 226 |
| right 4000 ms | 801.5° | 97 ms | ~100 for 0.5 s, then 200–258 |
| left 4000 ms | −792.4° | 113 ms | the same, mirrored |
| down 3000 ms | −120.0° (to the limit) | 76 ms | 44, 52, 57, 86, 110, 111, then stop |
| up / down 300 ms | +14.3° / −14.0° | 62 ms | 47 |

At full deflection the camera turns at about 100°/s for the first 0.5 s.
It then ramps to about 220–230°/s by about 1 s, and stops within about
80 ms of release. Pitch works the same way at about half the rate, ramping
from about 45 to 110°/s, over about 120° of travel. A mouse, which pushes the
stick in short bursts, therefore gets at most about 100°/s, and ordinary
movements get less.

**Right-stick dead zone (static, observed in code).** The pad poll
`sub_001F3250` calls the title's `XInputGetState` (`sub_0037FDB6`). It
converts each axis as `(raw + 0.5) × 1/32767.5` (constants `0x003A4F74`,
`0x003A51F8`) and negates Y. Then `sub_001F3400` applies a radial dead zone
of `0.24` (`0x004071B8`, read only by this code). Below it, the stick is
zero. Above it, the length is rescaled linearly as `(r − 0.24)/(1 − 0.24)`.
The mouse layer's minimum push, `RECOMP_MKB_DZ`, defaults to 0.18, which is
below this dead zone. Its smallest outputs therefore turn nothing, and moderate
ones turn slowly. This is inferred from the code; no run measured partial
deflection.

**Input path (static, partly confirmed).** The pad state (`0x24` bytes,
right stick floats at `+0x1C`/`+0x20`) goes from `sub_001F0BB0` either to
`sub_001F2CF0`, which adds it to a command object at `[this+0xB4]` (right
stick at `+0xC`/`+0x10`, clamped to ±1), or to `sub_001EDD00`, which copies
it into a per-player buffer at `[0x0046995C] + 0xB4 + player × 0x2C`. Live
reads during a held push found the expected ±1.0 in neither place. The next
section settles this: the command object is double-buffered and cleared
every frame, and the stick does go through it.

**Camera objects (observed, runs 1–3).** The render camera object is at
`0x01C03800`, at the same address in all three runs. It has vtable
`0x003A27A0`, a 640×480 viewport, near and far planes of 0.1 and 250,
half-FOVs of 35° and 27.7°, and aspect 4/3 at `+0x2C`. That matches the
camera state recorded under
[E1](#e1-camera-trace-implementation). Its world matrix is at `+0x60`
(right, up, forward, position). With the host instruction pointer added
to `RECOMP_WATCH` (run 3), all 937 changes to `0x01C03860` came from
`sub_0003D730+0x1AF`, a generic matrix copy with over 60 callers. The first
return addresses were the same each time: `sub_0006B810` (the camera's
matrix setter, vtable `+0x14`), called by `sub_000702A0`. That is a 5.7 KB
third-person camera controller, reached from `sub_0021A850` ←
`sub_0014F1D0` ← `sub_000D9840`. `sub_000702A0` reads no pad state. It
follows another object through virtual calls, so the stick is probably
turned into rotation upstream, in the player or aim controller. That code
is not yet found.

**Negative and tooling results.** No guest float holds the yaw as a
persistent angle. A search for floats whose change matched the camera's
turn in radians or degrees, through five pushes, found only scratch values
in the game thread's stack (`0x00F7F868` and `0x00F7F894`, π/2 apart). The
orientation is probably kept as a matrix. Attaching an external debugger
with hardware write breakpoints (run 1, after the measurements) left the
thread holding the interrupt gate stuck. The log then repeated
`gate holder ... has reached no safe point` and the game stopped making
frames. `RECOMP_WATCH`'s return-address list includes stale values that
only look like code. On the forward vector at `0x004038C0` (run 2) it named
an interface lookup and a render-state routine; the host pointer in run 3 was
what made the writer certain ([UPSTREAM](UPSTREAM.md) item 60).

## 2026-12-12 the player's look code and its turn ramp

One retail launch (run 4 of the series above). The setup was the same:
generation `20261211-182357-1ba3179b`, Release, tree
`71d1a7196629abe092afebb0fb779f6bcc06481e`, no local changes, audio off,
isolated empty saves. Bench's menu and tutorial inputs were used, then
full-throw right-stick holds from `RECOMP_PAD_LIVE`. A helper sampled guest
memory at about 100 Hz during the holds, and saved the words that changed
across seven RAM snapshots taken around a 3 s right hold and a 3 s left
hold.

**Input objects (static, confirmed live).** The pad device object (vtable
`0x00396840`, built by `sub_001F2B00`; at `0x01A1AE00` in this run) holds two
`0x54`-byte command buffers, at `+0x0C` and `+0x60`. `[+0xB4]` points at the
buffer being filled and `[+0xB8]` at the previous one. Each poll,
`sub_001E80E0` swaps the two pointers and clears the new current buffer.
`sub_001F2CF0` then adds the pad state into it. The right stick's X lands at
buffer `+0x0C`, which reads 0.9997 at full right and −0.9999 at full left.
Bindings (`sub_001E7B30`, `sub_001E7C00` and siblings, via `sub_001F2910`)
copy buffer values into a per-player action map. That is an object with
vtable `0x00396864` holding 64 action floats at `+0x30`, cleared each frame
by `sub_001F28C0`. The maps are listed in a 25-slot table at
`[0x00469948] + 0x250`. The player's map was slot 1 (`0x01C58600`). Turn is
action 3 (`+0x3C`) and look up/down is action 4 (`+0x40`); a held right
stick put 0.9997 there and nothing else in any map changed.

**The look code (static).** `sub_00133070` reads one action for an entity:
the entity's slot is at `+0x20` and the action index is in `ecx`. The
8 KB player-control routine `sub_001332A0` reads actions 1–4 at
`0x001335C7`–`0x00133600` and does this with the look values:

1. yaw = −action 3; pitch = −action 4 × `map+0x08` (1.0 here; −1 would
   invert the look).
2. Each is multiplied by 1/0.85 (`0x003A54D8` = 1.17647) and clamped to
   ±1. Any stick value of 0.85 or more, after the game's own dead zone,
   becomes full speed.
3. `sub_00133120` reshapes the pair. With `map+0x06` clear (as here) it
   scales both by length / max(|x|, |y|), so a diagonal reaches the
   square's corner. Then `sub_00133220` curves pitch only, as
   (2 − |p|)·p².
4. **The ramp.** While |yaw| is at least 1.0, a timer at entity `+0x80`
   adds the frame time (`[esp+0x74]`), up to 1.0. Below 1.0 the timer is
   reset to zero. Yaw is multiplied by `1 + c × (2.5 − 1)`, with c taken
   from {0, 0.05, 0.1, 0.25, 0.58, 1} at index `int(timer × 5)`. That gives
   ×1, ×1.075, ×1.15, ×1.375, ×1.87 and ×2.5 in 0.2 s steps.
   Pitch has its own timer at `+0x7C`. The constants are at `0x003C0540`
   (2.5), `0x003A4FD4` (5) and `0x003A4F94`, `0x003A4FF0`, `0x003A5028`,
   `0x003A535C`.
5. Both are multiplied by `0x003C054C` (1.0) and by `map+0x0C`. That was
   1.0 for the player and 1.5 in the other maps. It is a per-player look
   scale; which menu option or profile sets it is not established. Both
   are multiplied by 0.75 (`0x003C0550`) while the character's `+0x7DC` is
   positive, and by an entity factor at `+0x8C` that `0x00133A73` derives.
   Neither condition was identified.
6. Yaw goes to `sub_0011E5E0` (at `0x001340A5`), which stores the character's
   turn rate as `[class+0x2D0] × yaw` at `+0x5F8`, with class at
   `[character+0x0C]`. Pitch goes to `sub_0011E840` as
   `pitch × [class+0x2D0] × frame time × 0.5`.

**Live confirmation.** The ramp timer was found by its pattern in the
snapshots: entity `0x01BFF300` (slot 1) `+0x80` read 0 at rest, 0.285 and
0.334 at 0.35 s into the right and left holds, 1.0 at 1.8 s, and 0 again
after release. The camera's rate, timed from when it started moving, fits
a base of 90°/s in the ramp's steps:

| Into the hold | Measured right / left (deg/s) | 90°/s × ramp step |
| --- | --- | --- |
| 0.0–0.2 s | 90, 90 / 93, 95 | 90 |
| 0.2–0.4 s | 101, 99 / 101, 95 | 97 |
| 0.4–0.6 s | 104, 103 / 105, 109 | 104 |
| 0.6–0.8 s | 117, 138 / 122, 129 | 124 |
| 0.8–1.0 s | 157, 177 / 164, 176 | 168 |
| 1.0–1.5 s | 175–261, about 220 / 217–239 | 225 |

`[class+0x2D0]` itself was not read. A base of π/2 rad/s (90°/s) is
inferred from the fit; pitch at half of it matches the 45→110°/s measured
earlier. The camera started moving within one sample of the action
appearing in the map. The 80–100 ms delay measured earlier is therefore in
delivering the press, not in the game.

**Why the mouse is slow (inferred from the code).** Below 0.85 the turn
rate is linear in the stick value, at 90°/s × value / 0.85. From 0.85 up it
is 90°/s. The extra speed comes only from the ramp, and the ramp needs the
stick held at 0.85 or more without a break: 0.2 s for ×1.075 and 1 s for
×2.5. One frame below 0.85 resets it. A mouse that sends short pushes
therefore stays at or under 90°/s, about 2 s for a half turn, whatever
the mouse settings. A higher mouse aim speed in the launchers only reaches
that limit sooner. A mouse needs either a rotation written directly from its
movement or a larger `map+0x0C` scale. Holding the ramp timer at 1.0 is not
enough: the rate would jump from 90 to 225°/s at the 0.85
threshold.

## 2026-12-12 direct mouse look turns one-to-one

One retail launch, generation `20261212-021054-cec1ff96`, Release,
toolkit tree `00856c864ca37686c4aac27e1dc1ac625404c7cd` (patch 0058). The
title's mouse-look hook `sub_0011E570_enter` was compiled in. The setup was
otherwise as above: audio off, isolated empty saves, bench's menu and tutorial
inputs. The environment came from `launcher.game_environment` with mouse aim
on: `RECOMP_MKB=1`, `_KEYS=0`, `_LOOK=direct`, `_SENS=1` (speed 4),
`_INVERT_Y=0`, `BRUTEFORCE_MOUSE_DEGREES` unset (0.05° per count), and
`RECOMP_MKB_TRACE=1`. A helper put the game window in front and injected
relative mouse movement with `SendInput`, which raw input receives as a
mouse's. It read the camera from the view matrix as above, 1.5 s after each
gesture.

| Gesture | Counts | Over | Expected | Turned |
| --- | --- | --- | --- | --- |
| right, slow | 60 × 30 | 1.0 s | +90° | +90.00° |
| right, fast | 15 × 120 | 0.25 s | +90° | +90.00° |
| right, flick (900°/s) | 12 × 300 | 0.2 s | +180° | 180.00° |
| left, slow | 60 × −30 | 1.0 s | −90° | −90.00° |
| right, single counts | 40 × 1 | 2.0 s | +2° | +2.00° |
| up, twice | 2 × (20 × 20) | 0.33 s each | +20° | +20.00°, +20.00° |
| down, twice | 2 × (20 × 20) | 0.33 s each | −20° | −20.00°, −20.00° |
| right while F9 released | 20 × 50 | 0.33 s | none | 0.00° |
| after recapture, no movement | 0 | — | none | 0.00° |

Every turn matched the count × 0.05° to the hundredth of a degree, at any
speed. The earlier stick-based aim topped out at 90°/s; the flick here turned
at 900°/s. Single counts were not lost. Pitch went from −8.6° to +11.4°
and to −28.6° and back, with no yaw change; yaw moves left pitch alone.
The F9 release dropped the movement made while released, and recapture
delivered none of it. Halfway through a gesture, the camera trailed the
injected movement by about 30–50 ms (the fast 90°: half turned 0.154 s
after the first count, against 0.125 s for the injection). A 400 ms stick
push before the gestures still turned the camera (38°), so the controller's
right stick works alongside. The run made 23,377 flips. Its log had only
the file lookups every run makes. The game was stopped after the gestures.

Limits, inferred from the code and not exercised in this run: the hook adds to the yaw and pitch after the game's own
zoom scaling (`0x00133F47`) and aim factors, so a zoomed weapon does not
slow the mouse. The game's own invert setting (`map+0x08`) does not apply to
the mouse; the launcher's Invert mouse Y does. Split-screen was not tried:
the mouse would go to the first human controller the game updates each
frame. No real mouse has been tried; the 0.05° default and the launcher's
speed steps (×1/3 to ×4) are untested for feel.

## 2026-12-12 mouse aim turns the camera

Three bounded retail runs checked the launchers' new mouse aim. North
American retail generation `20261211-182357-1ba3179b`, Release, toolkit tree
`fb4284a2d29c150d93429259406f8f7af85ab729` (#405, #406, patches 0055 and
0056), D3D11 at the launcher's default 4K, windowed at 2x, audio off, no
controller attached, isolated empty saves. The environment came from
`launcher.game_environment` with mouse aim on and the other mouse settings at
their defaults: `RECOMP_MKB=1`, `RECOMP_MKB_KEYS=0`, `RECOMP_MKB_FULL=32`,
`RECOMP_MKB_SMOOTH=50`, `RECOMP_MKB_INVERT_Y=0`. Bench's Quick Campaign pad
script reached the tutorial; `RECOMP_MKB_TRACE=1`. At 100 s a helper focused
the game window and injected relative mouse movement with `SendInput`, which
raw input receives as it does a mouse's. Each run was stopped at about 119 s
(exit 1 is the termination). The display is 144 DPI (150%).

- **Run 1 is void.** The helper set `RECOMP_FB_DUMP_FLIP_ID` without
  `RECOMP_FRAME_STATS`, and the renderer aborts on the first tagged dump by
  design (exit `0xC0000409`) when the first capture started, before any
  movement.
- **Run 2 never left the Basic Controls panel**, which holds the game until A
  or Y is pressed; every flip from about 100 s has the same hash. The
  pointer check below still applies.
- **Run 3** pressed A through the keyboard (Z, the default binding, sent with
  `SendInput`) when the picture stood still for 8 flips, as bench does. One
  press cleared the panel, and the picture was changing for 3 s before any
  mouse movement. This is also the first retail evidence that a real keyboard
  event, not a window message, reaches the game through #405.

Observations from run 3, using 1 s flip captures (640x480 guest frames)
before, during and after 3 s of rightward movement at 30 counts per 10 ms
(about 3000 counts/s, enough for full push at `FULL=32`):

- Mean luminance difference across each 1 s capture: 1.39 idle, 20.98 while
  turning, 1.83 afterwards. The view swung from the hill ahead to a rock face
  and stayed there.
- Horizontal cross-correlation of a horizon band, three flips apart: 0 px
  throughout idle and afterwards; 52–80 px of leftward image motion while
  the mouse moved right, that is, the camera turned right at a steady rate
  without dropping to rest between reports.
- The trace confirmed the reports are built on the 4 ms OHCI tick: rightward
  injection drained about 12 counts per poll. Without `RECOMP_MKB_SMOOTH`,
  the title, reading its pad once per world frame, would see only the last
  tick's movement.

Pointer confinement (patch 0056), runs 2 and 3: after 2 s of upward
movement the hidden pointer rested on the top row of the client area (y 227
in the helper's DPI-virtualised coordinates; window top 196), and
`WM_NCHITTEST` there gave `HTCLIENT` in run 2. In run 3 the same reading had
x one unit past the client's right edge (`HTRIGHT`). The helper was not
DPI-aware, so its coordinates are scaled; a DPI-aware check afterwards
showed `ClipCursor` keeps the pointer inside right and bottom edges (x 899
for a right edge of 900), so the run 3 reading is the helper's rounding.

Not verified: how the default speed (4, `FULL=32`) and smoothing feel to a
player with a real mouse; slow movement (the trace's 200 polls were used up
before the slow-drift phase); vertical aim in play; mouse buttons bound to
the triggers in play; and that the hidden pointer is actually hidden
(`ShowCursor` is called from the poll thread). On the reported HUD and glow
loss with mouse movement (see
[user-reported HUD and glow correlation](#user-reported-hud-and-glow-correlation)):
run 3's guest-surface captures kept the HUD before, during and after the
movement, but the live window was not captured, so that report is neither
reproduced nor ruled out.

## 2026-12-12 launcher controls reach the game

One bounded retail run checked that the launchers' Controls settings reach
the runtime. North American retail generation `20261211-182357-1ba3179b`,
Release, toolkit tree `92daff11db35662e302646441bbc91e1dc541edc` (#405 and
patch 0055), audio off, no controller attached, started through
`launcher.start_game` with `RECOMP_KEY_TRACE=1` and stopped after 40 seconds
(exit 1 is the termination). Settings: A on Space and Mouse Left, left stick
up on Up, X on C and Wheel Up, controller A and B swapped, left stick from
the right stick.

Observations:

- The log's header listed one controls warning: the mouse wheel is not a key
  the game can read. The launcher passed `RECOMP_KEY_X=c`.
- The keyboard pad printed the bindings in effect: `a = space, mouse1`,
  `x = C`, `left_stick_up = up`, and `dpad_up = none`, since a key named for
  one control leaves the control the default map gave it (#405). The other
  controls kept their defaults.
- No `[PAD] remapped` line appeared: the remap is read on the first poll of a
  connected controller, and none was attached.

Not verified: controller remapping with real hardware, mouse buttons pressed
in play, and any in-game effect of the bindings. The synthetic coverage is
in [DEVELOPMENT](DEVELOPMENT.md#tests) and [UPSTREAM](UPSTREAM.md) item 57.

## 2026-12-12 the title reads only the 60 Hz video flag

This is a static review, made to decide whether the launcher should offer the
console's widescreen setting. No game run was made. North American retail
generation `20261211-182357-1ba3179b`.

Observations:

- The title reads the console video preference only through its
  `XGetVideoFlags` equivalent at `0x002F2AF6` (`XC_VIDEO >> 16 & 0x5F`;
  see the [earlier static evidence](#brute-force-static-evidence)). That
  function has three direct callers.
- The caller returning to `0x00068435` tests bit `0x40` (60 Hz) when another
  argument is 3. The caller returning to `0x0006A7B5` shifts the flags right
  by 6 and keeps bit 0, the same 60 Hz bit, to choose a refresh of 60 or 0.
- The caller returning to `0x001EA312` stores the flags at `0x469960`. Of
  that global's two readers, `0x000F192C` compares only its 60 Hz bit with a
  stored record's, and the other copies the whole value into a 0x224-byte
  structure without testing it.
- No reader tests the widescreen (`0x01`), 480p (`0x08`) or letterbox
  (`0x10`) bit. The camera restores a 4:3 aspect explicitly
  (`0x00172CA0`).

Conclusion: `RECOMP_VIDEO_WIDESCREEN=1` and `RECOMP_VIDEO_480P=1` should not
change this title's picture, so neither launcher offers them. Both now say
that the game is 4:3 and that widescreen is not available. Not verified at
runtime; indirect calls through a function pointer were not searched. True
widescreen remains
[NEXTSTEPS E](NEXTSTEPS.md#e-true-hor-widescreen-camera-diagnostic-implemented-mode-pending).
The framework's EEPROM summary comment, which still described the video
default as widescreen and HDTV and the audio as Dolby Digital, is corrected by
patch 0054 ([UPSTREAM item 56](UPSTREAM.md)).

## 2026-12-11 D3D11 dropped a glow pass; mip census

Generation `20261211-182357-1ba3179b`, North American retail, one guest
CPU, audio on, 12 raster threads, legacy readiness, `bench.py --scene
movement`. Three runs in total, the campaign limit. Results are local under
`analysis\bench\mip-census-20261211`, `region-alias-briefing-20261211` and
`region-alias-briefing2-20261211`.

### A glow downsample was dropped on D3D11

**Observed.** Every D3D11 run that reached the world since at least
2026-11-11 logged `color texture alias at 814EF300 is conflicting, ambiguous
or unsafe; draw rejected` (32 reports, then suppressed); CPU and Vulkan runs
did not. The existing CPU frame trace of the mission briefing
(`cpu-briefing-trace-20261211`) shows what that address is. The glow's bright
pass draws rows 34–204 of a 320×240 surface at `0x814E4900` (pitch 1280).
The next pass, an additive 48-triangle draw into the 160×120 glow surface,
samples a 320×170 linear A8R8G8B8 texture at `0x814EF300`. That is
34 × 1280 bytes into the 320×240 surface: the bright pass's output without
the letterbox rows. The D3D11 back end sampled a render target only when a
texture started at the surface's first byte, and rejected the whole draw when
a texture lay inside a GPU-written surface at an offset. Vulkan already
copies such a sub-rectangle.

**Fix.** `src/gpu/d3d11_backend.c` now treats a linear texture that lies
wholly inside one tracked surface, with the surface's pitch, a compatible
pixel size and a pixel-aligned start, as a region alias. It copies those
physical pixels (scaled at internal resolutions) into a per-stage texture
and samples that. Overlaps of several surfaces, other pitches, partial
containment and conflicting guest writes are rejected as before. The
`gpu-color-alias` fixture now also checks offsets, per-stage copies, a bound
target, rejection of regions past the surface or between pixels, and that
the draw is made (WARP and hardware, scale 1 and 2, strict bounds on and
off). It fails without the change. The whole D3D11 suite passes (394 cases
with hardware enabled).

**Retail result** (executable `3f7d32dc…`, D3D11 at scale 1, the options of
the earlier matched comparison; two runs, the second with every flip
captured from 55 s): no alias rejections. In the first run, 615 region copies
were made between the tutorial load and the world (flip 9908), and none in
gameplay, so this pass belongs to the letterboxed briefing. Pairing the
second run's captures with the existing CPU capture by vertex-constant hash,
as before:

| D3D11 capture | Pairs | Within 10% brightness | Fly-over pairs | Fly-over mean luma, CPU / D3D11 | Fly-over pixels over 8/255 (median) |
| --- | ---: | ---: | ---: | ---: | ---: |
| before (`briefing-0053-compare`) | 119 | 93 | 26 | 84.6 / 32.5 | 70.4% |
| with the fix | 123 | 123 | 22 | 85.1 / 85.2 | 40.0% |

A side-by-side review of one fly-over pair (CPU flip 6159) shows the same
soft glow on CPU and on fixed D3D11, and a darker image without it on the
old D3D11 capture. The remaining pixel differences in these shots have not
been reviewed one by one; wind-moved grass and effects differ throughout the
briefing.

**Conclusion.** The 2.5–3 times brightness difference in the fly-over shots
was the missing D3D11 pass, not the depth-sampled bright pass, which was the
leading hypothesis. The CPU and D3D11 renderers now agree in brightness
throughout the paired briefing. Whether either matches hardware is still
not established; no xemu or hardware frame of these shots exists. The fix was
not run at 4.5x on retail (the run limit); the scale-2 fixture covers the
scaled copy.

### Mip census

A new `[GPU-MIPS] census` line (D3D11, printed with the stats when
`RECOMP_GPU_MIPS=1`) counts sampled texture bindings that declare lower
levels, request mip filtering, can reach a lower level under their
CONTROL0 clamps, and are given one by the back end. One run with the
launcher's 2160p and Mipmaps + 8x anisotropic settings (executable
`3a06f374…`, before the alias fix), world at 88.4 s:

- In world windows, 45–82% of sampled bindings (265,219–522,769 per
  10-second window) declare lower levels, request mip filtering and allow a
  lower level; 69–221 distinct textures per window. All of them were given
  their uploaded chain; 204 multi-level uploads happened at the tutorial load,
  then the cache served them.
- Menus, movies and the briefing sample no declared chain; their few mip
  filter requests are on single-level textures such as the tutorial panel
  (`0x81CBFA00`).
- No sampler warning (unknown filter, inverted clamps, clamped bias) and no
  capped or unreadable chain was reported.

So the title supplies and requests mip chains for most world textures, and
without `RECOMP_GPU_MIPS=1` they are sampled at level zero only. The earlier
4.5x report, that the observed texture "declared no additional levels", came
from that one panel texture using up all 32 fallback reports; the reports are
now limited to one per texture and reason. This establishes use, not
correctness: the LOD the back end selects, the 4.8 clamp interpretation and
a matched comparison against xemu remain open (NEXTSTEPS B10).

**Default change (user decision, 2026-12-11):** on this evidence both
launchers now default to Mipmaps (`RECOMP_GPU_MIPS=1`) without anisotropy,
in the Graphics tab. The executable and benchmarks keep mips off. No retail
performance or VRAM measurement of mips was made; the census run is one
unmatched run, not a comparison.

## 2026-12-11 30 fps flip-pacing trial

**Question.** Can the framework's opt-in flip hold (`RECOMP_FLIP_PACING=1`)
serve as a launcher "lock to 30 fps" option?

**Setup.** Generation `20261211-182357-1ba3179b`, executable `c252f3b2…`,
North American retail. D3D11 at scale 1 (480p), GPU vertex programs and
texture decoding, asynchronous visibility, shader cache off, VSync on,
HUD-safe near plane, audio on, one guest CPU, `RECOMP_RASTER_THREADS=12`,
legacy readiness, `bench.py --scene movement`. Three alternating runs: off,
lock, off. By the user's direction, campaigns are capped at three runs
without further approval, so this is a smoke below the AGENTS
three-runs-per-variant comparison, not a performance result. A fourth run
was stopped as it started and is excluded. Results are local under
`analysis\bench\flip-pacing-aba-20261211`.

| Run | Pacing | World at | Stationary flips/s | Movement flips/s | Movement p50 / p99 ms | Movement whole-frame changes/s |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | off | 88.26 s | 39.27 | 86.07 | 11.76 / 19.74 | 86.10 |
| 2 | lock | 88.37 s | 41.23 | 84.11 | 12.00 / 20.33 | 84.13 |
| 3 | off | 88.05 s | 38.78 | 83.62 | 12.21 / 19.87 | 83.65 |

These are flips and whole-picture hash changes, not reviewed distinct world
frames.

- **Observation: the title requests 30 Hz presentation.** All 9,830 swaps
  the hold recorded in run 2 carried presentation interval 2, with none at
  0, 1 or 3 and none without the swap NOP. This is the first direct reading
  of the swap interval. It supports the earlier hypothesis of a 30 Hz native
  rate, as the title's request; it does not show that its simulation steps
  at 30 Hz.
- **Observation: the hold did not pace the title.** It engaged 1,516 times
  (40.2 s held in total) with no timeouts or clock stops, while the paced
  vblank ran at 60 Hz (15.5–18.1 ms gaps). Flip rate and spacing stayed
  within the off runs' range, and the whole picture still changed on almost
  every flip.
- **Hypothesis, from the source, not instrumented:**
  `xbox_FlipHoldStall` releases a pending hold without waiting when a second
  `FLIP_STALL` is reached in the same walk, and holds are polled only between
  walks. If the title queues several frames per walk, only the last is held.
  Counting those unpolled releases would test this. See
  [UPSTREAM](UPSTREAM.md#further-investigation-and-standalone-follow-up).
- **Decision:** `RECOMP_FLIP_PACING=1` does not lock this title at 30 fps,
  so no frame-rate option was added to the launchers.
- **Operator observation, bloom:** the user watched runs 2 and 3 and saw
  correct bloom in the intro mission, unlike the user's usual play. Run 3 had
  pacing off, so pacing does not explain it. The user's saved launcher
  settings select a 4.5x internal resolution and (after the version 4
  migration) the shader cache, while these runs used scale 1 with the cache
  off. Hypothesis: scaling the glow/downsample chain (the open question in
  [NEXTSTEPS](NEXTSTEPS.md#b-internal-upscaling-for-4k-opening-movies-validated-gameplay-pending)
  item 3) or the cache. Run 1 was not watched.
- **Bloom isolation (two runs, same settings otherwise; local under
  `analysis\bench\bloom-isolate-20261211`):** 480p with the cache on, then
  4.5x (2880x2160) with the cache off and shared presentation. Both reached
  the world (88.09 and 88.49 s), and the user saw correct bloom in both. The
  cache-on run used the user's existing cache directory but compiled all 32
  combiner shaders, with no hits, so the November cache entries do not match
  this build. Neither scale alone nor the cache explains the user's usual bad
  bloom. Remaining hypotheses, untested: the v0.19 rebase built earlier the
  same day (#359 changed fixed-function inline batch routing and the D24
  depth-sampling refusal), the user's save or in-game options, launcher-only
  settings, or scenes the scripted route does not reach. The user then
  reported last seeing the bad bloom on v0.18 builds, which favours the
  rebase. No v0.18 run with these settings was made, so this is not
  established.
- **Default change (user decision, 2026-12-11):** both launchers now
  default to 2160p (`RECOMP_GPU_SCALE=4.5`, shared presentation on). The
  evidence is the earlier integrated 4.5x bring-up and the 4.5x run above;
  G4/G5, a VRAM budget and slower graphics cards remain unvalidated. Saved
  explicit choices are kept, and the executable and benchmarks keep scale 1.

**Unexplained load stall at four raster threads.** An earlier attempt with
the same settings but `RECOMP_RASTER_THREADS=4` stopped drawing 64.5 s into
both attempts (a run and its retry, pacing off), during the tutorial load.
Where 12-thread runs read to the end of the archive (`0xC0000011`), these
saw a sequential read from `0x002F343A` return `STATUS_UNSUCCESSFUL`
(`0xC0000001`). Afterwards the title only cleared the screen at about 850
flips/s, with an unchanging picture, until the 240 s timeout. Eight later
12-thread runs reached the world at 87.8–88.4 s: a smoke-configuration
control, four single-difference checks, and the three runs above. The thread
count is the only remaining configuration difference; the cause is not
established. The host error behind the status is logged only by a
compiled-out `XBOX_TRACE`.

## 2026-12-11 v0.19 regeneration

Generation `20261211-182357-1ba3179b` was produced by the v0.19.0 toolkit
(codegen inputs from tree `720f68c584441eb0b4373bf9c05a85ec83e73821`; the
final tree `9575e4dbf5a410d0553bb2a40f35268203062118` differs only in
runtime and fixture files). It was compared with the last v0.18 generation
`20261120-163420-f9e3b4ed`, using the same disc and seeds.

Observations:

- Discovery is unchanged. All 26,888 identified-function records match,
  with no added, removed or changed starts, ends or fields, and the
  function-identification summary is identical.
- The recompilation summary differs only in total lines (2,435,475 to
  2,435,483) and an empty `function_split` entry. Translated functions,
  the six unresolved direct-call targets and the 11 untranslated sites
  are unchanged.
- 45 of the 94 generated files changed (1,185 lines added, 966 removed).
  Nearly all of it is v0.19's `div`/`idiv` lifting (#348): the divisor is
  read once into `_d` before `eax` and `edx` are written. The previous form
  wrote `eax` before evaluating the divisor for `edx`. No divisor in this
  title's previous generation read `eax` or was addressed through it, so the
  change affects no result here. The rest is shift carry-flag handling for counts
  that are multiples of 32, and `recomp_types.h`'s `fnsave`/`frstor`,
  which now save and restore the full x87 environment.
- The filename/content SHA-256 over the generated directory (per-file
  SHA-256 in name order) changed from
  `5bd533f7f43eee958e52474b5668780e67c3bf7f92f6674028c6a13491288be7` to
  `fa96c81447c44a25ad793a8ddf3b80e83ad8aaf7c02444b5cb19d908738b7d2c`.
  This is a different method from the v0.18 record below, so compare only
  within this pair.
- Generation took 93.3 seconds in disassembly and 47.8 in recompilation,
  against 254.4 and 66.3 for v0.18. These are single observations, not an
  A/B/A result.
- `python tools/build.py build` built it in 101.5 seconds. `build/latest.json`
  records toolkit tree `9575e4db`. `bruteforce.exe` is 37,902,848 bytes
  (SHA-256 `a608cbbcb9eedfb5fba1f7cc2d0095c413ce818c6bad9f2a0166f0cc1298a557`)
  and its PDB 37,023,744 bytes. The build log shows 98 compiler warnings
  against one for the last v0.18 build; that build was incremental (two C
  files) and this one compiled all 195, so the counts are not comparable.

Rendering-route change from upstream #359, seen in the synthetic D3D11,
frame-statistics and GPU-audit fixtures: once the composite matrix is set,
batches of inline or immediate vertices (`INLINE_ARRAY`, `SET_VERTEX*`) in
fixed-function mode are transformed like array batches, and take the
extended back-end path instead of the screen-space path. Before v0.19 they
were always treated as screen-space. On the D3D11 back end this means such
a batch is no longer refused for sampling a D24 depth texture in
`PROJECT3D` mode, which only the base path rejects. Whether the retail
title sends such batches has not been checked.

**Retail acceptance smoke** (2026-12-11, generation
`20261211-182357-1ba3179b`, executable `a608cbbc…`). Each renderer had one
`bench.py --scene stationary --runs 1 --threads 12 --no-profile --capture`
run. The runs used audio on, `RECOMP_GUEST_CPUS=one`, the tutorial's default
`RECOMP_PGRAPH_TRAP=1` (with `RECOMP_PGRAPH_IRQ` unset) and legacy
readiness. Results are local under `analysis\bench\v019-smoke-d3d11`,
`v019-smoke-cpu` and `v019-smoke-compare`.

- Both reached the Basic Controls state without a retry: D3D11 at 88.6 s
  and CPU at 87.29 s (v0.18: 87.97 and 87.59). Reviewed captures show the
  same Basic Controls panel, player HUD and world on both renderers.
- The framework trap raised normally (`[GPU] software-method traps on`,
  then trap reports with `PGRAPH_INTR_EN FFFFFFFF`). Neither log has a
  `trap not serviced` give-up or a trap-exclusivity error.
- XAudio2 initialized at 48 kHz stereo with eight 512-sample buffers. Neither
  log reported an underrun or starvation event, a D3D11 device loss or a
  fatal renderer error.
- All 12 D3D11 hold captures are byte-identical, as are all three CPU
  captures.
- **CPU against D3D11:** 744 of 307,200 pixels (0.2422%) differ by more
  than 8/255, with mean absolute error 0.456 per channel and maximum 114.
  The largest component is 80 pixels near the bottom centre. v0.18's pair
  had 677 pixels (0.2204%), mean 0.368 and maximum 114.
- **Against v0.18, same renderer:** D3D11 differs in 201 pixels (0.0654%)
  over 8/255, and CPU in 531 (0.1729%). Both frames show the same state.
  These differences have not been localized.
- D3D11 extended draws in its periodic reports total 535, against 488 in
  v0.18's run. The windows differ, so this indicates no large change in
  routing from #359; it is not a measurement.
- Stationary rates were 29.878 flips/s on D3D11 and 4.26 on CPU (v0.18:
  25.409 and 3.681). These are flips from single, non-alternating smokes,
  not distinct world frames or an A/B/A comparison, so they are not a
  performance result.
- Both runs ended through console control (`ctrl_break`, not forced), as
  before. Guest threads are not joined cleanly on that path.
- **CPU renderer: black mission briefing (predates v0.19).** The operator
  watching the CPU run saw a black screen during the opening mission
  briefing (the vignette) while audio played normally. Per-flip records
  confirm it. Between 58 and 88 s, 1,009 of 1,588 CPU flips with draws
  (64%) match the known solid-black hash `f22163d4abcd6aa4`, and most of the
  rest repeat one static picture (`04fafaa2…`). D3D11 renders a different
  picture on almost every briefing flip (2,800 distinct hashes in 2,809).
  The v0.18 CPU run has the same pattern (832 of 1,331, 63%), so this is an
  existing gap in the CPU reference, not a v0.19 regression. The cause was
  the CPU path's clears ignoring `CLEAR_RECT` on linear surfaces, fixed by
  patch 0053; see
  [the next section](#2026-12-11-cpu-black-mission-briefing-clear-rectangle).

This meets the same bounded base-acceptance gate as v0.18. It does not
establish movement, menus, movies, long sessions, a human listening pass,
Accurate DSP or a match with original hardware.

## 2026-12-11 CPU black mission briefing: clear rectangle

The opening mission briefing (the vignette that follows `mb01.bik`, about
58–88 s into a scripted run) renders black on the CPU path; the operator
saw only the overlay text ("Brute Force", "Welcome to the 23rd!") while
D3D11 animates the scene. Generation `20261211-182357-1ba3179b`, one-core,
audio on, 12 raster threads. Runs are local under
`analysis\bench\cpu-briefing-trace-20261211`, `cpu-briefing-diag-20261211`
and `cpu-briefing-fix-20261211`.

**Observed with frame traces** (`--trace-frame`, the trace flag created at
62–84 s, one CPU run and one D3D11 run):

- The CPU path rasterizes the vignette's 3D batches (hundreds of triangles
  survive clipping), but every batch with the depth test on writes 0
  pixels. Only depth-test-off batches write pixels: the 320×240 and 160×120
  glow passes, the full-screen glow composite and the text.
- Both renderers receive the same frame structure and render states, but
  D3D11 frames carry 389–807 batches and 74–165k vertices against 84–425
  batches and 8–14k on CPU. Per-flip statistics agree: ≈12–16k program
  vertices per CPU flip against ≈150k on D3D11 in the vignette, while
  gameplay after it matches (≈135k each).
- A temporary diagnostic build (trace output only, reverted) logged the
  clears. Each vignette frame clears three times with flags `F3` (colour,
  depth and stencil): the full screen to colour `FF2674A1` and depth
  `0xFFFFFF`; then rows 0–68 (`CLEAR_RECT_V 0x00440000`) and rows 410–479
  (`0x01DF019A`), both to colour 0 and depth 0. These are the letterbox
  bars. The first failing fragment of each batch had z ≈ 16,776,300 against
  a stored depth of 0.

**Cause.** In the CPU path, `clear_surface` honours `CLEAR_RECT` only for
swizzled colour surfaces (#212); for linear surfaces it fills the whole
clip region. `zbuf_clear` ignores the rectangle and the clip and fills the
whole host depth buffer. The two bar clears therefore paint the whole frame
black and set its whole depth to 0, so every later `LEQUAL` fragment fails.
The D3D11 back end clears only the rectangle (`surface_clear_rect`), which
is why it is unaffected: the same strips were found in a traced world frame
and fixed in the back end earlier, but the CPU path was not changed then
([Rectangular clears and software-depth ownership](#rectangular-clears-and-software-depth-ownership)). The reduced geometry on CPU is a consequence, not a
second fault: inference from the counts is that the title's visibility tests
return 0 pixels against that depth buffer and it culls most of the scene.
The visibility path was not traced directly.

**Experiment** (temporary framework edit, later reverted): limiting both the
linear colour clear and the depth clear to the rectangle, scaled by the
anti-aliasing factor as the D3D11 back end does, removed the fault in one
CPU run. Between 60 and 96 s there were no known-black flips, every flip with
draws had a distinct picture, and program vertices rose to ≈140k per flip.
Periodic dumps show terrain and sky between black letterbox bars. The
earliest vignette dump shows a large area in the first clear's colour,
possibly before the sky is drawn; it was not matched against a D3D11 frame.
The run reached the world at 99.5 s rather than about 87 s, since the CPU
path now renders the whole vignette (5–10 flips/s in 4-second windows,
against 33–77 before; flips, not distinct world frames).

**Fix.** Framework patch 0053 makes the change permanent
([UPSTREAM](./UPSTREAM.md) item 55): one helper gives the clear rectangle in
real pixels, scaled by the anti-aliasing factor and clamped to the clip, and
both the linear colour clear and `zbuf_clear` use it. Without a rectangle
they behave as before. Toolkit tree
`85ee9c13ddcf51b14453e795ad62e3e18a988505`; Release executable
`c252f3b2…` on the same generation. The synthetic fixture
`nv2a_clear_rect` fails five checks without the patch and passes with it;
the `nv2a_zclamp`, `nv2a_ffp_backend`, `nv2a_shadow_map`, `nv2a_poly_offset`,
`nv2a_raster_batch`, `nv2a_combiner` and `nv2a_near_clip` fixtures still
pass.

**Matched comparison** (one CPU run and one D3D11 run on that executable,
`bench.py --scene movement --capture-world`, with every flip dumped between
57 s and the end of the briefing; local under
`analysis\bench\briefing-0053-compare-20261211`):

- The CPU path dumped 241 briefing flips with draws: 2 match a known-black
  hash (D3D11 also had 2) and 231 have distinct pictures. The CPU run reached
  the world at 104.9 s and D3D11 at 93.7 s; the CPU capture window ended at
  101 s, so it misses the briefing's last few seconds.
- Frames were paired by the per-flip vertex-constant hash, taking for each
  CPU flip the closest D3D11 flip with the same hash: 119 pairs over 68
  hashes. The hash only hints at matching state; animation it does not
  capture still differs.
- 91 pairs are within 10% in mean brightness. The pairs looked at show the
  same shot and composition; the median pair differs in 23% of pixels over
  8/255, concentrated on wind-moved grass, effects and the animated
  character (one character close-up differs in 1.8%). This is consistent
  with animation timing, but those pixels have not been reviewed one by one.
- **26 pairs (CPU flips 6087–6192), the opening fly-over shots with the
  "Welcome to the 23rd!" text, are 2.5–3 times brighter on CPU** (mean
  luminance about 115–170 against 45–60) and look washed out; up to 70% of
  pixels differ. Both renderers fade slowly at their own level through these
  shots, so this is not a fade at different times.
- Traces from both renderers show the glow's bright pass (320×240, five
  combiner stages) sampling the colour buffer as stage 0 and the depth
  buffer at `0x803DC000` as stage-1 format `0x41`. The CPU path reads its
  host depth buffer for that texture (#373/#374); D3D11 reconstructs depth
  for it only with its default-off depth-texture options. Before 0053 the
  CPU depth buffer was all zeros in the briefing, so this pass now gets real
  depth on CPU for the first time. That makes the depth-sampled bright pass
  the leading hypothesis for the brightness difference, and it matches the
  earlier depth/stencil-alias hypothesis for the reported bloom
  ([sun-facing bloom](#rectangular-clears-and-software-depth-ownership)). Which renderer matches hardware is not
  known; no xemu or hardware frame has been compared.
- **Superseded the same day:** the difference was D3D11 dropping the glow's
  downsample pass, not the depth-sampled bright pass. With that fixed, the
  fly-over shots match CPU in brightness
  ([D3D11 dropped a glow pass](#2026-12-11-d3d11-dropped-a-glow-pass-mip-census)).

Not established: which renderer's brightness is correct in the fly-over
shots, other titles' or scenes' use of partial clears, the stencil part of a
partial clear, or anti-aliasing on in retail. One run per renderer; no A/B/A.

## 2026-12-11 console language selection

The supported North American disc ships English, German, French, Spanish and
Italian ([ASSETFORMATS](./ASSETFORMATS.md#string-tables-and-languages-stringtablestring-table-xmb)).
The game has no language menu; it takes the console's language setting.

**Static evidence** (generation `20261121-005939-bc768cc6`):

- `sub_002F2A93` calls `ExQueryNonVolatileSetting(7, ...)` (`XC_LANGUAGE`,
  kernel ordinal 24, thunk slot `0x386404`) and returns the value when the
  query succeeds and the value is at most 9. Its structure matches XAPI's
  `XGetLanguage`.
- A table at guest `0x4071D8` holds `{"en",1} {"de",3} {"fr",4} {"es",5}
  {"it",6}`, terminated by zero. These are the Xbox `XC_LANGUAGE` values.
  `sub_001EB060` looks a language number up in it and returns the code,
  defaulting to `en`; its caller `sub_001E4DA0` formats a path with it.
- The executable's strings include `string-table-en`, `game-options-en`, the
  suffixes `-de -fr -es -it`, and `%s\ml-sounds\%s\%s-%s.tgz`.

The framework answered English for every title (`XC_LANGUAGE` and offset
`0x30` of `XC_MAX_OS`). Framework patch 0050 adds `RECOMP_LANGUAGE`
([UPSTREAM](./UPSTREAM.md), item 53), and
both launchers offer it as **Language**, default English.

**Two language paths.** Text and menus follow `XGetLanguage` directly. The
voice banks do not: the hard-disk cache record `z:\cacheinfo.bin`
(0x34 bytes, built by `sub_001E48E0`) stores a format marker `0x83` at
offset 0, the language at offset 4 and the disc's `version.bin` value at
offset 8. When the record is missing or does not match the current language
and version, the game formats the cache drive (`sub_002F45AF`, structured
like XAPI's `XFormatUtilityDrive`) and, only if that succeeds, stores the
current language. `sub_001E4DA0` extracts `ml-sounds\<code>\<bundle>-<code>.tgz`
using the record's language. Separately, the wave-bank loader at
`0x0017AFEA` picks the `-de/-fr/-es/-it/-en` suffix from the text language.

**Runtime evidence** (Release, generation `20261121-005939-bc768cc6`, bench
`--scene stationary --capture --runs 1`, fresh isolated saves per run, D3D11,
12 raster threads, one run per language, 2026-12-11; captures and logs are
local under `analysis\bench\language-check-20261211*`):

| Tree | Language | Text and options | Voice bundles | Cache record (marker, language) | Result |
| --- | --- | --- | --- | --- | --- |
| `d343b25` (0050 only) | en | `-en` | `ml-sounds\en` | `0x00`, 0 | world at 87.9 s; Basic Controls in English |
| `d343b25` | es | `-es` | `ml-sounds\en` | `0x00`, 0 | 16 opens of an empty or garbage name after `common.xwb`; no tutorial bundle; timed out after 240 s; a repeat with frame dumps showed the opening movies cycling for 90 s |
| `b83669d` (0050 + 0051) | en | `-en` | `ml-sounds\en` | `0x83`, 1 | world at 87.9 s |
| `b83669d` | es | `-es` | `ml-sounds\es` (common, splash screen, tutorial) | `0x83`, 5 | world at 89.5 s; Basic Controls in Spanish (`CONTROLES BÁSICOS`), accents rendered |

With 0050 alone, the format failed because `NtQuerySymbolicLinkObject`
answered `\Device\CdRom0` for `\??\Z:` (the log shows the format opening the
synthetic DVD device). The record kept language 0, the extraction fell back
to `en`, and in Spanish the wave-bank loader then asked for `-es` banks that
were never extracted. English worked only because both paths happened to
agree on `en`. Patch 0051 ([UPSTREAM](./UPSTREAM.md), item 54) resolves the
link to `\Device\Harddisk0\Partition5`; the format then succeeds and both
paths agree. The `b83669d` runs predate a log-message-only change in 0051
(final tree `a4ff697`).

**Cache across starts** (tree `a4ff697`, `build.py run --graphics`, four
45-second boots on one data folder, in order en, en, es, es; one run each;
local under `analysis\bench\language-cache-boots-20261211`):

| Boot | Language | Record before | Format | Record after | Voice bundles |
| --- | --- | --- | --- | --- | --- |
| 1 | en | missing | yes | `0x83`, 1 | `ml-sounds\en` |
| 2 | en | `0x83`, 1 | no | `0x83`, 1 | `ml-sounds\en` |
| 3 | es | `0x83`, 1 | yes | `0x83`, 5 | `ml-sounds\es` |
| 4 | es | `0x83`, 5 | no | `0x83`, 5 | `ml-sounds\es` |

The record persists across starts, and a change of language formats the cache
once. Every boot still wrote the same 52 extracted files, with or without a
format; this observation does not say whether the game checks them first.
No boot opened an empty or garbage file name.

**Audio by language** (tree `a4ff697`, `Brute Force.cmd --play` with the
launcher defaults, fresh data folder per language, `RECOMP_AUDIO_HOST=1`,
75-second watchdog, one run each, English then Spanish; local under
`analysis\bench\language-play-audio-20261211`). Both runs covered start-up and
the opening movies only; neither reached the world within the window.

| Language | Voice bundles | Starves | Underruns | Largest gap |
| --- | --- | --- | --- | --- |
| en | `ml-sounds\en` | 0 | 0 | 6.7 ms |
| es | `ml-sounds\es` | 0 | 0 | 6.5 ms |

The language had no measured effect on audio delivery over this window. The
four cache boots above, run through `build.py run` without the launcher's
asynchronous visibility and shader cache, were heard as stuttering and
crackling; they ran without host-audio counters, so that cause is inferred
from the known effect of those defaults, not measured here.

Not yet checked: French, German and Italian runs; listening to the Spanish
speech; whether any text overflows its box (one tutorial label,
`Omitir menús de tutorial`, runs slightly past its bar).

## 2026-12-02 per-flip colour readback cost, Vulkan and D3D11

Measured to answer the readback-frequency question in
[sp00nznet/xboxrecomp#380](https://github.com/sp00nznet/xboxrecomp/issues/380)
and [#306](https://github.com/sp00nznet/xboxrecomp/issues/306). Executable
`a8a997fedf69c0cca28718e751125874df16d7987467770f3f35e7112c1dff4d`, toolkit
tree `3344142772e2fddaa43ad94026897c579330c771`, 12 raster threads, NVIDIA
GeForce RTX 5070 for both APIs, 640x480 (Vulkan scale 1.000). Scripted
`--scene movement`, legacy readiness, no profiler, alternating
Vulkan/D3D11 for three runs each. Common switches:
`RECOMP_GPU_ZPASS=async RECOMP_AUDIO=0 BRUTEFORCE_PERF_COUNTERS=1`; Vulkan
adds `RECOMP_VULKAN_PRESENT=1`. Only counter intervals wholly inside each
run's movement window are counted. Results are local under
`analysis/bench/readback-306-20261202`.

| Run | Contained flips | Readback ms/flip | Share of wall time |
| --- | ---: | ---: | ---: |
| Vulkan 1 | 600 | 7.619 | 22.08% |
| D3D11 2 | 1,435 | 0.677 | about 3% |
| Vulkan 3 | 1,200 | 12.529 | 39.26% |
| D3D11 4 | 1,507 | 0.639 | about 3% |
| Vulkan 5 | 900 | 8.801 | 26.19% |
| D3D11 6 | 1,586 | 0.601 | about 3% |

**Observation:** every Vulkan flip performed exactly one 1,228,800-byte
readback. Vulkan's timed readback scope flushes recording, waits for the
frame's submission, copies, converts and writes guest memory through checked
writes, then snapshots the shadow. Nested submission waits (which also
include waits outside readback) were 4.978, 10.102 and 6.176 ms/flip, so at
least 2.4-2.6 ms/flip is non-wait readback work. The D3D11 figure comes from
its periodic line rounded to 0.01 ms per interval and includes its
coherent-surface fast path. Movement flip rates were 28.8-31.1 flips/s on
Vulkan and 48.8-52.7 flips/s on D3D11 (flips, not distinct world frames; the
campaign is unreviewed and exited with the benchmark's inconclusive status).

**Hypothesis, not measured:** most Vulkan readback time is CPU/GPU
serialization at the frame boundary rather than transfer cost, so on-demand
or deferred readback would shift rather than remove much of it. Readback
stays mandatory here for correctness (CPU/PVIDEO colour-surface writes, the
pushbuffer-overlapping `0x80000000` range, unresolved colour-DMA base); this
is attribution under instrumentation, not a production rate or permission to
skip synchronization.

## 2026-11-29 player report: variable frame rate and exit crash

A player reported frame rates that swung between 6 and 60 fps and attached a
RecompLauncher log. It is a single unscripted run: North American retail,
RTX 3080 (D3D11 hardware device, feature level 11_0), 640x480 internal
resolution, GPU vertex programs, one guest CPU, the 1 ms zero-delay backoff,
and **VSync off** (the launcher default is on). The run used the synchronous
visibility default and had no persistent shader cache. Its periodic lines
are 10-second flip averages; they cannot show sub-second dips, and none is a
distinct-world-frame rate.

| Interval | Flips/s | Visibility reads | Synchronous wait |
| --- | ---: | ---: | ---: |
| Menus and intro | 26.27 | 4,096 | 63.3 ms |
| Tutorial load | 43.30 | 898 | 104.9 ms |
| World | 26.17 | 45,462 | 2,255.3 ms |
| World | 52.91 | 16,319 | 1,982.6 ms |
| World | 46.04 | 41,161 | 2,580.8 ms |

**Observation:** in world intervals the game thread waited 2.0–2.6 s of every
10 s on synchronous visibility reads, 7.3–8.4 ms per flip. That is about
twice the 4.244 ms/flip measured in the
[reviewed sync/async campaign](#reviewed-synchronous-versus-asynchronous-visibility-2026-11-03)
on an RTX 5070. Other per-flip costs were small (readback 1.8–2.4 ms per
flip). Intervals that entered new scenes compiled 24, 3 and 5 combiner
shaders. **Hypothesis, not measured:** the short 6 fps dips are those cold
shader compiles (the [cache measurement](#launcher-and-pixel-shader-cache) found 388–458 ms of compiling
per scene cold, about 5 ms warm), with visibility stalls adding to them, and
VSync off makes a flip counter overstate visible change. The log also showed
the known unsupported format `0x2E` and one rejected unsafe colour-alias
draw; neither is linked to the rate.

**Default change (user decision, 2026-11-29):** asynchronous visibility
reports and the persistent pixel-shader cache became the player-launcher
defaults (`tools/launcher.py` and `recomplauncher.json`). The evidence is the
existing six-run A/B/A visibility campaign (+11.7% reviewed world changes,
+14.1% 1% low, no visibility artifact in 6,903 reviewed captures) and the
cache's cold/warm campaign. Neither closes G2/G3. The cache's strict
output-identity gate (0.06–0.13% of pixels differed in unlocked first
captures, cause not established) remains open. Saved explicit choices are
kept, the executable's own default without a launcher remains synchronous
with no cache, and benchmarks still set both explicitly. On generation
`20261121-005939-bc768cc6` (toolkit tree
`f487f1d6c49b280c5a94c57838968e27eedcc901`, four raster threads, audio on),
one scripted movement smoke with both options reached the world at 87.69 s.
It wrote 43,171–196,522 asynchronous reports per interval with zero
synchronous waits, no query or device error, and 23 cold shader compiles in
its first world interval. This is a functional check, not a performance
comparison: its flip rates (35.1 stationary, 63.6 movement) are unreviewed
and from one run.

**Exit crash (fixed):** the report ended with `[FBWIN] window closed:
exiting`, `[APU] Shutting down MCPX APU...`, then an access violation at
`image+0x1E9B5DD` reading `0xFE81200C` (guest APU offset `0x200C`), on the
DirectSound thread. The exit hook had cleared `g_apu_state` and freed the APU
while that thread kept polling its registers. The next access was declined by
the MMIO trap and became a real fault. With the old exit code, closing the
window after about 60 s crashed in four of six local runs: three matched the
player's instruction and address, and one was a write to guest APU offset
`0x202FC`. The process exit code stayed 0 because the window thread's
`TerminateProcess` races the fault. With framework patch 0049
([UPSTREAM item 52](UPSTREAM.md)), which detaches the APU from its registers
before shutdown, eight closes (seven at about 60 s, one at 150 s) all ended
with `[APU] Shutdown complete` and no crash.

## 2026-11-23 complete BXML and BXSD decode

Static analysis of the retail executable and the 56 local `data\*.tgz`
bundles, with no runtime change. The game's BXML reader (`0x254860`,
element loop `0x255330`, value reader `0x254C60`) stores the structure as
16-bit tokens compressed with a word-oriented LZSS: blocks of
`u16 length, u32 output count, payload`, with 16-bit flag words,
back-references `offset = w & 0x1FF, length = (w >> 9) + 2` into a 512-word
ring, and blocks read on demand from the same cursor as the values. Token
kinds are start `0x0`, marker `0x9`, attribute `0xA`, empty `0xB`, end
`0xC` and value `0xD`. Value encodings come from the BXSD schema types,
which resolve to built-in codes with sizes from the table at `0x4063D0`;
`stringid` values are u32 hashes and `enum-value` values are LEB128
indices plus one. The BXSD grammar (loader `0x281FE0`) is a recursive list
of `u16 flags, QName name, QName base, children`.

`python tools\assets.py verify` decodes all 7 schemas and all 759 nonempty
descriptors with no byte or token word left over, and every one of the 806
blocks emits exactly its declared word count. Synthetic coverage is in
`tests/test_assets.py`. Decoded texture descriptors put all 12,647 sized
entries at 128-byte-aligned offsets inside their `.tex` files, with sizes
that match Xbox `D3DFORMAT` mip chains for every non-negative format except
two entries. Details and evidence levels are in
[ASSETFORMATS.md](./ASSETFORMATS.md). No payload decoder or importer is
claimed.

## 2026-11-22 asset name hash and BXML headers

Static analysis of the retail executable and the 56 local `data\*.tgz`
bundles, with no runtime change. The binary-XML (`BXML`) descriptors and
`BXSD` schemas store names as 32-bit hashes. The routine `sub_00238370`
lowercases each byte through the table at guest VA `0x3BC550` and applies a
reflected CRC-32 with initial value `0xFFFFFFFF` and a final complement,
using the table at `0x3BC150`. That table matches the standard
`0xEDB88320` generator run with an arithmetic right shift; all 256 entries
were reproduced, and the executable's precomputed schema hashes match. The
BXML header, namespace table and name table parse consistently in all 759
nonempty members. Name recovery, partial token-grammar observations,
payload observations and the importer plan are in
[ASSETFORMATS.md](./ASSETFORMATS.md). No importer or payload decoder is
claimed.

## 2026-11-20 v0.18 framework and retail acceptance

The repository pins xboxrecomp release v0.18.0 at
`37b61d589168adee3680fabd51805ee81427bf07` with no separately selected
upstream commits. The retail acceptance in this section used 43 local patches
and tree `8938ce1b635e25832539a0bc6500b2fe2fa14565`. Default-inactive
presentation-provider patch 0048 later advanced the current stack to 44
patches and expected tree `23a92b43c0042297160e985b31d61308e0d15da6`;
the generic addition has synthetic fixture coverage and does not
retroactively change the acceptance results below. Its downstream Vulkan
consumer was exercised in the later native-WSI retail validation recorded in
this document. Patch 0030 now passes mirror
physical names unchanged to the APU resolver and uses cached
last-translation inference for low image and stack names, which remain
unaliased, and for all low names when aliases are unavailable. This fallback
is inherently ambiguous if another translation wins before an SGE is
observed. Patch 0033's fixed frame-worker priority is retired pending
measurements with merged #341 pacing. Patch 0041 preserves the release's
heap-split, address-order and reused-page protection behavior; patch 0042
retains both #332's clear/present case and local diagnostic registration.

An independent clean release checkout applies all 43 patches to the expected
tree, and `python tools\toolkit.py --verify` passes on the installed
checkout. Nine focused framework groups pass 32 CTests: `apu_phys` 2, `apu_monitor` 3,
`xaudio2` 1, `memory_regressions` 6, `nv2a_ffp_backend` 6,
`nv2a_pfb_flush` 7, `kernel_eeprom_settings` 5, `kernel_physical_address` 1
and `kernel_zero_delay` 1. The release FCMOV and local WBINVD lifter fixtures
passed nine tests;
toolkit setup passed four, and synthetic build/generation metadata checks
passed five, including rejection of the old toolkit base. The project DSP
memory fixture passed six 64/128 MB alias, fallback and window-pinned modes,
including colliding low image/stack reads and writes and the actual SGE
register-write hook; its lifecycle fixture passed six init/shutdown cycles.

All three synthetic 128 MB modes logged `Mirror 15: FAILED ... error 487` on this
Windows host. The first mirror needed by the alias case was present and its
assertions passed, but these tests do not establish that every mirror mapped
successfully. No devkit or other game revision was tested.

Supported retail generation `20261120-163420-f9e3b4ed` was then regenerated
on this tree. It translated all 22,295 identified functions with zero
failures, six unresolved direct-call targets and the same 11 explicit
unimplemented sites as v0.17: two `cli`, two `sti`, six `aas` and one `salc`.
No function start or end changed. The sole discovery-record delta is
`0x002EA100` increasing from 262 to 265 instructions after v0.18
resynchronized two code/data regions; its generated function body did not
change. The path-normalized recompilation summary is otherwise identical.

The deterministic filename/content SHA-256 across the 94 generated files is
`a272008963473118d3e5cd44ac08dea8d0401e2a8b7cd4f0ebfe6ddca6b3ca59`;
the preceding v0.17 generation was
`f226ab1a6cf4c664f493125bc26e863a693a05177315554173fe979d90f927b7`.
The 26 changed generated files contain v0.18's explicit x87 portable-math
wrappers, `fnclex` labeling and the shared `PCMPGTD` helper. The one observed
generation took 325.4 seconds versus 382.4 seconds for the retained v0.17
run, including 254.4 versus 283.5 seconds in discovery and 66.3 versus
94.0 seconds in recompilation. These are single pipeline observations, not an
A/B/A performance result.

The resulting 37,582,848-byte Release executable has SHA-256
`a85d62f9558da67757559fc35119fb9d904fd6b0700da4ace86ccdf878902cc8`;
its 36,474,880-byte PDB has SHA-256
`fab0485c13954988d3e9a1f95619b637275838a6d57d29432ebae40f0dd80420`.
One D3D11 and one CPU-reference attempt, both audio-on with 12 raster threads
and `RECOMP_GUEST_CPUS=one`, reached the Basic Controls state without retry at
87.97 and 87.59 seconds. XAudio2 initialized at 48 kHz stereo with eight
512-sample buffers and the 3,072-4,096-sample pacing window; neither log
reported an underrun, starvation event, refused submission, device loss or
fatal renderer error.

All 11 D3D11 captures were byte-identical, as were both CPU captures. The
reviewed 640x480 frames show the same Basic Controls panel, player, world and
HUD. Their neutral comparison found 677 of 307,200 pixels (0.2204%) over
8/255, mean absolute error 0.367866 per channel and maximum channel error
114. The D3D11 attempt reported 25.409 stationary flips/s and the CPU attempt
3.681 flips/s, but these are single, non-alternating smokes with legacy
readiness and must not be reported as a performance comparison or distinct
world FPS. Console-control shutdown was not forced and finalized without a
harness error, but it does not cleanly join guest threads. No human listening
pass, Accurate-DSP retail run, movement comparison, original-hardware match
or long-session reliability result was performed.

The clean replay, focused fixtures, exact regeneration review and two bounded
retail smokes accept v0.18.0 as the supported framework pin for this game
revision. They do not promote any performance or rendering-correctness phase.

## Vulkan feasibility review and integrated bring-up (2026-11-20)

This section combines the original source/upstream review with the base and
first integrated-retail Vulkan milestones. The implementation, hardware
fixtures and local retail captures are observed results; future parity,
native-presentation and default-policy statements remain plans.

**Observed implementation:**

- `RECOMP_GPU=vulkan` now selects an explicit, non-default Vulkan 1.3 backend.
  It dynamically loads the system `vulkan-1.dll`, completes loader, instance,
  physical-device, logical-device, queue, synchronization, shader and probe
  pipeline initialization before callback registration, and returns a
  structured status, stage and reason on failure. D3D11 remains the launcher
  and graphical `build.py` default; D3D12 and production `auto` selection do
  not exist.
- The backend registers official `Nv2aBackend` clear, base draw and flip
  callbacks plus the existing local transformed-draw, untransformed
  vertex-program, readback and visibility callbacks. It supports full and
  partial color clears, blend/cull/alpha
  state, depth/stencil state, four level-zero texture stages by default,
  default-off supplied mip chains, RGB565 guest conversion, and eight bounded
  command/fence slots. Eligible batches now execute a static SPIR-V NV2A
  interpreter from gathered float inputs. Direct raw-stream fetch remains
  disabled; ineligible batches and programs that write constants stay on the
  CPU.
- CPU-transformed `Nv2aXBatch` draws use one static extended vertex shader and
  one static pixel shader that interprets up to eight general register
  combiners and the final combiner. It carries diffuse/specular color, fog and
  four coordinate sets; supports projected/normalized 2D samples, native cube
  samples, passthrough and clip-plane stages; and applies alpha test. A null
  combiner uses the shared stage-zero-times-diffuse constructor.
- Textures use a 2,048-entry cache, a 4,096-bucket exact descriptor index and
  a 128 MiB retained-snapshot budget.
  Reuse requires exact descriptors, 2D/cube identity, allocation/mapping
  identities and source bytes, including exact palette bytes for P8. Cube
  images retain all six 128-byte-aligned faces. With `RECOMP_GPU_MIPS=1`,
  each exposed face/level is decoded from the immutable snapshot and uploaded
  to a multi-level image; lower-level rewrites invalidate the entry. Cache
  hits add no GPU wait; replacement or eviction uses command-slot fence
  retirement before destroying a potentially referenced image.
- Compatible tracked color surfaces can now be sampled directly as full
  external aliases. A currently bound self-alias takes an ordered copy, and a
  row-aligned subregion alias takes an ordered transient copy sized to the
  programmed texture. Incompatible overlap still fails explicitly.
- One precise occlusion query belongs to each bounded command slot. A query
  is reset/begun/ended in draw order, retrieved only after that slot's fence,
  accumulated with saturation, and normalized by `aa_sx * aa_sy` to logical
  guest pixels. Visibility clear drains earlier queries before resetting the
  running total. This is deliberately synchronous correctness behavior.
- `RECOMP_GPU_ZPASS=async` instead uses a bounded 1,024-report ring, exact
  ordered query retirement and completion publication after an explicit
  memory barrier. Report boundaries may share a submission, and an
  unsubmitted report batch flushes after 0.25 ms. No result is skipped or
  fabricated.
- Non-aliased `LIN_D24S8` cannot be decoded as color by the CPU reference and
  therefore samples white explicitly. Compatible tracked color aliases in
  that format still use the render-target alias path. This does not implement
  the separate experimental GPU-owned depth-alias behavior.
- Host color images use BGRA8. This is an observed portability decision:
  the NVIDIA GeForce RTX 5070 did not expose B5G6R5 as a color attachment,
  so RGB565 guest surfaces are explicitly converted on upload/readback. The
  AMD Radeon integrated adapter did not expose D24S8, so device selection
  accepts D24S8 or D32S8; Z16 similarly selects D16 or D32.
- DXC's alpha-test `discard` SPIR-V declares
  `DemoteToHelperInvocation`, so device suitability requires and enables
  Vulkan 1.3 `shaderDemoteToHelperInvocation` along with dynamic rendering,
  geometry shaders, shader clip distances, precise occlusion queries, a
  graphics queue, required BGRA8 operations and compatible depth formats.
- Vulkan-Headers `vulkan-sdk-1.4.363.0` and DXC `v1.9.2609` are pinned and
  verified by commit/tree and archive SHA-256; every required extracted DXC
  file is compared with that archive before CMake executes the compiler. Nine
  base/partial-clear/extended/VSH HLSL entry points are compiled to Vulkan 1.3
  SPIR-V at build time. The source build needs no installed Vulkan SDK; the
  runtime still requires a suitable driver and system loader.
- Renderer-neutral checked surface layouts, immutable texture storage/span
  calculations, allocation-stable guest snapshots, texture filter/LOD
  decoding and the default combiner constructor are shared with D3D11.
  Devices, images, caches, pipelines, descriptors, commands, queries and
  synchronization remain backend-specific.
- Presentation is deliberately unchanged. Every Vulkan flip reads guest
  pixels back before the existing CPU-upload presenter consumes them. There
  is no Vulkan swap chain, scaled native image handoff or D3D11/Vulkan
  interop requirement. Normal shutdown first stops and joins the framework's
  NV2A poll thread, then unregisters the base/extended callbacks and destroys
  Vulkan resources.

**Validation performed:**

- The renderer-startup fixture passed explicit no-fallback,
  Vulkan-to-D3D12 fake-candidate fallback, invalid-configuration stop and
  both-candidates-fail cases. The surface-layout fixture passed pitched
  32-bit/16-bit and invalid-layout cases.
- With `RECOMP_VULKAN_VALIDATION=1`, the native clear/draw/readback fixture
  passed injected loader, pre-probe and actual graphics-pipeline failures
  without partial registration, then full/partial clears including a partial
  color clear with depth attached, a triangle, CPU-transformed extended
  draws, a gathered-input NV2A vertex program, exact compute verification
  readback, non-finite whole-triangle rejection, two-stage and default
  combiners, cube positive-X selection, explicit
  packed-depth fallback, decoded textures, exact cache reuse, source and P8
  palette rewrites, forced 2D lower-mip selection and rewrite invalidation,
  positive-X cube lower-mip selection, level-zero render-target fallback,
  invalid mip-option rejection, depth rejection, RGB565 conversion, full
  external, self and row-aligned subregion aliases, precise base/extended
  visibility and AA normalization, readback and teardown with zero validation
  errors on both an NVIDIA GeForce RTX 5070 and an AMD Radeon integrated
  graphics adapter.
  No Intel adapter was available. The
  texture-layout fixture separately passed linear, swizzled, block-compressed,
  paletted, mip, cube and rejected declarations.
- The existing D3D11 regression selection reported 244 passed and 150
  skipped after the neutral snapshot/layout extraction; the focused
  dependency/build Python selection reported 45 passed. The main executable
  and D3D11 synthetic target built, and retail generation
  `20261120-163420-f9e3b4ed` rebuilt with the Vulkan sources.
- The first integrated-retail executable SHA-256 was
  `6b25f0dfbe8bc9c240437e16d0a0ea5d02a1450f94e9bcc1e71c512cf5c182bd`.
  A validation-enabled NVIDIA run reached the Basic Controls state at
  99.81 seconds, executed 1,345 flips and produced two byte-identical 640x480
  captures with SHA-256
  `e55a7a6c7cebc5d93d6b340e62d8e5c6ff664f7630a7a96ee57635f252b0e805`.
  No Vulkan validation or renderer failure was logged. The 180-second
  watchdog ended the process during the longer stationary measurement, after
  the captures; exit code 3 is the watchdog path, not a renderer crash.
- Periodic diagnostics in that retail run recorded 41,180 draws, three
  uploads and 41,177 cache hits at 300 flips; 99,764 draws, 16 uploads and
  99,748 hits at 600; 185,436 draws, 188 uploads and 185,104 hits at 900; and
  231,003 draws, 226 uploads and 230,630 hits at 1,200. This proves reuse in
  the observed run, not a performance result.
- Precise visibility was then enabled in executable SHA-256
  `c8bbe9b0dd8ef0e13e5de5c1061d2c3d30501aa6dc1589b8a719d2ff840ded89`.
  Its first attempt stalled after flip 1 in a guest kernel wait loop without
  a Vulkan validation or renderer failure; the retry reached Basic Controls
  at 80.29 seconds and completed the stationary interval. It submitted
  1,607.6 draws and 132,454.7 vertices per frame, closely matching D3D11's
  1,608.4 and 132,641.7. Two captures were byte-identical with SHA-256
  `56175e37552107656cd1d4104e937b1830981844962565a67f8ba74392473827`.
  Visibility restored expected geometry volume but did not restore pixel
  output: 149,590 pixels (48.6947%) remained over 8/255, mean channel error
  was 12.609581 and maximum error 75. Outside `[85,58)-[555,420)`, 130,195
  of 137,060 pixels (94.9912%) exceeded 8/255. The completed interval's
  1.261 flips/s is one synchronous-query correctness run, not A/B/A
  performance evidence.
- The CPU-transformed register-combiner/cube implementation produced the last
  matched executable SHA-256
  `17ef3c06b9e205ffcf93cc532b02f2fcf23b3638e07de81d9cfae27ed182887f`.
  The first two integration attempts stopped deliberately around 550 flips
  on an active cube map; six-layer cube images and a native cube view then
  advanced both retries into the tutorial hold. Those next two attempts
  stopped deliberately on a non-aliased `LIN_D24S8` stage; explicitly using
  the CPU reference's white unsupported-stage result removed that blocker.
- Two final validation-enabled attempts reached Basic Controls at 80.20 and
  80.27 seconds and produced byte-identical capture pairs within each run.
  Their hashes were
  `b81bb0546d28ba0fe53a34af0ad4cebcac6ee081d16399d625bb438a80070870`
  and
  `086c4ef18bc68d875207aa44da636cfd00bb2c362b8e003fb11c681dbf8ccf7d`.
  Neither log reported a Vulkan validation or renderer failure. Their
  300-second watchdogs ended after 87 and 82 stationary rows, before the
  harness's 120-flip completion gate. The first incomplete interval observed
  1,608.0 draws and 132,463.5 vertices per frame at about 0.897 flips/s; the
  retry observed 1,607.9 and 132,423.2 at about 0.900 flips/s. These are
  incomplete correctness observations, not performance results. A separate
  420-second attempt remained in the pre-world menu path for 3,056 flips and
  timed out; it is another navigation/stability failure, not a successful
  run or evidence of a Vulkan device error.
- The default-off Vulkan mip implementation produced current executable
  SHA-256
  `8ab947dec007dfd852db9ceed4c3248faa438838e8776e3d69567d56244feeee`.
  One validation-enabled legacy-navigation probe was stopped after the user
  observed that it had entered Join Deathmatch instead of the tutorial. The
  run reached 3,435 flips, had no Vulkan validation or device failure, and
  uploaded one supplied six-level format `0x0E` BC chain at guest address
  `0x81C68880`; the 3,300-flip diagnostic reported 19 total texture uploads
  and one mip upload. The movie files for both logos, the intro montage and
  menu background opened successfully. The legacy script sends A at 20, 23,
  28 and 32 seconds, so their absence on screen is intentional skipping, not
  movie-rendering evidence. The wrong menu, unreviewed capture and observed
  roughly 7 flips/s invalidate scene correctness, image comparison and
  performance conclusions. This probe establishes only that real title data
  reached the Vulkan multi-level path without a reported renderer failure.
- A same-generation D3D11 reference reached the same reviewed state at
  92.06 seconds and produced eight byte-identical captures with SHA-256
  `9c347b5fa87b8983deb8da4887db0131ff42fb6bfc9e0642614de0a7deddf04f`.
  `compare_frames.py` reports 247,492 differing pixels (80.5638%),
  149,939 over 8/255 (48.8083%), mean absolute difference 10.563163 per
  channel and maximum channel difference 64. A diagnostic tutorial-panel crop
  `[85,58)-[555,420)` has 19,906 of 170,140 pixels (11.6998%) over 8 and
  mean 2.248047; the region outside that crop has 130,033 of 137,060
  (94.8730%) over 8 and mean 20.885167. At that base milestone the tutorial
  panel and HUD were structurally present while the world remained visibly
  different. The later visibility and pixel-pipeline results below isolate
  most of that difference; this historical comparison alone does not prove
  which missing state accounted for every pixel.
- Comparing that D3D11 reference with the first final combiner capture finds
  191,517 non-identical pixels (62.3428%), but only 134 (0.0436%) exceed
  8/255. The many small differences produce mean absolute error 0.374562 per
  channel and maximum channel error 29. In the tutorial-panel crop, 8 of
  170,140 pixels (0.004702%) exceed 8/255 with mean 0.335293; outside it,
  126 of 137,060 (0.091931%) exceed 8/255 with mean 0.423309. The retry has
  563 pixels (0.1833%) over 8/255, mean 0.413018 and maximum 46, showing that
  capture timing still affects the remaining small differences. Relative to
  the visibility-only Vulkan capture, the first combiner capture changes
  148,389 pixels over 8/255 and reduces mean channel error by 12.235019.
  This isolates the full pixel pipeline as the large prior blocker and closes
  the first stationary Basic Controls comparison, not movement, menu, movie,
  fade, PVIDEO, raw-VSH or original-hardware parity.
- A follow-up review explains the 134 over-8/255 pixels without changing
  renderer behavior. The neutral comparator now reports four-connected
  over-8 components: this pair contains 102 components, the largest only
  26 pixels in `[277,47)-[290,53)`. Its mask review places every component in
  exposed animated world content such as the projectile streak, particles,
  grass and vegetation around the irregular tutorial-panel boundary. The
  eight pixels previously described as inside the rectangular tutorial crop
  are below or beside the opaque panel within that bounding rectangle.
  Three reviewed opaque regions confirm zero pixels over 8/255: the
  139,590-pixel main panel has mean channel error 0.306899 and maximum 6, the
  7,812-pixel header has mean 0.432582 and maximum 4, and the 7,056-pixel
  footer has mean 0.387991 and maximum 6. Of all 191,517 non-identical
  pixels, 183,706 differ by at most 2/255. The retry differs from D3D11 in
  563 pixels over 8/255, while the two Vulkan attempts differ from each other
  in 421, reinforcing that exposed world timing changes this sparse tail.
  The remaining subthreshold differences are consistent with cross-API
  interpolation, sampling, arithmetic and UNORM conversion precision, but
  that mechanism is a hypothesis rather than an isolated cause. This closes
  the over-8 discrepancy for the retained stationary opaque UI, not
  bit-exact parity or any broader scene gate.
- The D3D11 reference reported 13.813 flips/s for one completed stationary
  interval. The base Vulkan interval and both final combiner intervals did not
  complete; the visibility-only interval completed at 1.261 flips/s. These
  runs were not an alternating A/B/A campaign. Neither startup time nor any
  of these flip rates is accepted performance evidence.

### Vulkan throughput isolation and gathered GPU-VSH (2026-11-20)

These later runs use supported retail generation
`20261120-163420-f9e3b4ed`, four raster threads, one guest core, audio off,
`RECOMP_GPU=vulkan`, supplied mips and ordered asynchronous visibility. The
legacy route and all captured flips are unreviewed. Rates below are flips,
not distinct world frames, and none is an A/B/A comparison.

- Executable
  `df5fe182bedb572ab1fb84f96dca6dc71ca0e3926ab856557c8ad2754c1efcf2`
  replaced the former full-cache descriptor scan with a 4,096-bucket exact
  index. At flip 8,700 it recorded 1,874,768 cache hits and 1,878,193 chain
  probes, approximately 1.00 probe per hit. Gameplay remained about 1.06
  probes per hit. Complete key and exact source/palette byte comparisons
  remain mandatory.
- One retry exposed the known pre-movie loader failure mode: it stopped after
  two flips with no draw or renderer error while guest zero-delay polling
  prevented useful progress. A successful uninstrumented route later recorded
  17.986 flips/s at flip 8,700, 8.960 at 9,000 and 11.240 at 9,300; its
  recognized stationary interval was 9.084 flips/s. The texture index removed
  descriptor traversal but did not fix gameplay throughput.
- Phase-instrumented executable
  `c7941cebac5063e42389757814dfaa7cb1d1ecb79c020de3c13b4a594a1daa69`
  showed that exact snapshots were material but not dominant. One 31.492
  second, 300-flip interval copied 30.7 GB of source/palette bytes in 3.184
  seconds; all Vulkan draw work took 5.003 seconds, descriptor updates
  156 ms, vertex/constant copies 248 ms, command recording 746 ms and
  mandatory readback 1.309 seconds, including 542 ms waiting for the queue.
  Another 19.037 second interval spent 1.302 seconds in snapshots and 2.102
  seconds in all draw work. Instrumentation overhead makes these attribution
  data, not production rates.
- The report-instrumented executable used by the sampled run had SHA-256
  `07a750221d2ec84f8e7d5a0fbff47f498dea5bbf0c5ca6ec12f4f1cff8e552ef`.
  A representative 300-flip interval processed 121,116 reports, 1,158,576
  poll callbacks, 1,401,331 completion calls and 417,324 fence-status polls.
  Their measured costs were 77.6, 152.0, 155.5 and 116.0 ms respectively.
  High report-call volume was therefore not the missing tens of seconds.
- A 40-second caller-attributed movement profile found the game thread 99.9%
  busy, with 71.521% in the real PFB poll `sub_00372180_gen`.
  `BRUTEFORCE_PERF_COUNTERS=1` made checked caller reads visible as 23.463% in
  `NtQueryVirtualMemory`; that share is diagnostic overhead. The NV2A thread
  was 84.6% busy: `vsh_run_decoded` used 32.059%, `run_mac` 26.677% and
  `fetch_attr` 1.902%. CPU NV2A program interpretation therefore accounted
  for about 58.7% of NV2A samples and satisfied the plan's evidence gate for
  GPU execution. The profile parser now classifies both the wrapper and
  generated PFB-poll symbols; reparsing reports 71.52% guest GPU polling.
- The Vulkan `draw_vsh` path now uploads up to 136 instructions, all 192
  constants, gathered float inputs and a 32-bit remapped triangle list to one
  static SPIR-V interpreter. It implements the D3D11 generator's source,
  MAC/ILU, relative-constant, masking, output, AA, clip, depth, color, fog and
  coordinate behavior. A geometry shader drops an entire non-finite
  primitive. `vsh_raw_ok` remains unset, so direct raw guest streams retain
  framework gathering and unsupported/constant-writing cases retain CPU
  fallback. Verification re-runs only a selected batch in a compute shader
  and returns `Nv2aXVsOut`; ordinary draws allocate no verification output.
- Validation-enabled fixtures pass on the NVIDIA GeForce RTX 5070 and AMD
  Radeon integrated adapter. They assert a known MOV program's image and
  exact position/color readback, reject a whole triangle containing a
  non-finite position, and reject stale readback from a fully culled batch.
- The 37,823,488-byte production executable has SHA-256
  `108c787713c52007fe67e7c90ed33db77e4e6443cca11c075db0be5baec314cc`.
  Its completed uninstrumented legacy-route retry reported 26.391 stationary
  and 38.862 movement flips/s, with a 25.480/s movement 1% low. It observed
  4,094,522 gathered GPU-program batches and no declined program batch. The
  first attempt reached movement but ended on the 165-second watchdog; no
  renderer failure was logged.
- A sparse `RECOMP_GPU_VSH_VERIFY=100000` retail run logged its first three
  selected batches and 12 vertices with zero CPU/GPU differences. No mismatch
  or readback failure appeared before the phase timeout, by which point
  1,745,525 gathered batches had been accepted. This is sampled semantic
  evidence, not continuous verification or scene review.
- The post-change caller profile reported 26.683 stationary and 38.503
  movement flips/s. NV2A busy time fell from 84.55% to 45.34%;
  `vsh_run_decoded` and `run_mac` were absent from its hot list.
  `fetch_attr` remained at 2.092%, `gpu_vsh_batch` at 1.608% and
  `vulkan_xdraw_vsh` at 0.515%. The game thread still spent 59.069% in
  `sub_00372180_gen`; caller profiling made `NtQueryVirtualMemory` account
  for another 29.858%, so the profiled cadence is diagnostic.

The immediate 3-11-flip/s Vulkan gameplay blocker is therefore resolved well
enough to resume correctness work, not to claim renderer performance parity.
Matched movement images, reviewed scene identity and alternating A/B/A runs
remain required before comparing Vulkan with D3D11 or reporting distinct
world cadence. PFB, semaphore, visibility, flip and readback synchronization
were not skipped or satisfied early.

### Vulkan guest-surface ownership and reviewed movement (2026-11-20/21)

The first manual-readiness Vulkan attempt on the gathered-GPU-VSH build
rendered a black window, recorded only two flips and zero draws, and ended on
the 360-second watchdog before readiness. A retry had the same visible
black/zero-draw symptom and was stopped. This was not a Vulkan device loss or
dead guest process. An early GPU clear had created and retained a black
tracked image; later CPU/PVIDEO movie writes changed the guest surface, but
the mandatory flip readback copied the stale GPU image over those writes.
The legacy timed route could continue sending controller input without a
visible state and therefore concealed this ownership bug.

The Vulkan backend now retains a guest snapshot and allocation identity for
each color surface. A full GPU color clear is mirrored into guest memory and
establishes a coherent clean state. If guest bytes change while the GPU image
is clean, readback preserves them and defers an upload; the next partial clear
or draw uploads those pixels first. Partial clears and draws mark the GPU
image dirty. If guest bytes also change while GPU work is dirty, the backend
reports a conflict and preserves the completed GPU frame rather than silently
publishing or uploading either stale side. Successful readback refreshes the
snapshot and returns the surface to a coherent state. Checked copies and
identity validation fail explicitly.

The synthetic fixture proves three cases on both the NVIDIA GeForce RTX 5070
and AMD Radeon integrated adapter with validation enabled and zero validation
errors: a CPU-written tracked surface survives readback, a later partial
clear starts from those CPU pixels, and a conflicting guest write during
dirty GPU work is reported and overwritten by the GPU result. A mirrored
full clear also still submits and waits before readback returns. The rebuilt
37,823,488-byte retail executable used for the matched movement collection
has SHA-256
`8446de9e7be7834dd465369320bc4baeaf2520a1a6748ae0fb6ef376d24bf9eb`.
The operator confirmed that Vulkan visibly reached the Basic Controls popup;
the opening/manual route no longer remained black.

One continuous-capture movement run per renderer then used that exact
generation and executable, four raster threads, one guest core, audio off,
supplied mips, ordered asynchronous visibility, no profiling, no adaptive
panel presses and the same 15-event input script. Review covered all 2,209
saved flips on 15 labeled contact sheets. Both runs show the same tutorial
start area and alternating-camera route with character, HUD, terrain,
foliage and structures present; none shows the Basic Controls panel, a
cinematic, letterbox, fade, solid interval or missing world geometry.
Seventeen controller-relative pairs from 20-60 seconds and a second set
aligned within plus or minus two seconds show the same scene structure.
Raw pixel differences remain large because lighting and animation advance at
renderer-dependent cadence, so neither equal-time nor reviewer-aligned pairs
are accepted pixel-parity metrics.

Strict local manifests cover the complete consecutive movement ranges with
the reviewed HUD-free ROI `[160,120,480,180]`. Vulkan has 918 classified
captures and 917 reviewed world changes, or 23.021 changes/s with a 12.135
1% low. D3D11 has 1,274 classified captures and 1,273 reviewed world changes,
or 32.026 changes/s with a 15.307 1% low. Both have zero unknown frames.
The source is synchronous renderer guest-surface output keyed to flip IDs,
not OS-compositor output or physical scanout. Continuous BMP capture also
perturbed scheduling and produced 922 Vulkan files versus 1,287 D3D11 files
over the nominal route. These figures establish reviewed movement scene
continuity and guest-surface cadence only; they are not a performance
comparison.

One ownership caveat remains. The successful Vulkan run accumulated conflicts
on tracked surface `0x80000000`. A bounded diagnostic rebuild (SHA-256
`e529a755ba411a267b5e805d21f73a7b6d7f440ba3d2de0e77fbd3f3d1658d66`)
identified it as a 512x512, 2,048-byte-pitch, 1 MiB surface. Conflicts began
just before the tutorial world at flip 8,222. The changed span advanced from
149,914 bytes in `[657,250734]` through the entire allocation by flip 8,227;
the ordinary 640x480 target at that point resolved to `0x802B0000`. Earlier
page-guard evidence resolved accesses in the same
`0x80000000..0x800FFFFF` range to `nv2a_pb_staged_walk`, and the executor
already documents that `NV097_SET_SURFACE_COLOR_OFFSET` is relative to the
ignored `NV097_SET_CONTEXT_DMA_COLOR` object. The expanding full-range
pattern is therefore consistent with circular staged-pushbuffer reuse of a
stale or wrongly resolved surface range, not a localized framebuffer update.
The exact writer was not intercepted in this run, so that attribution remains
a supported hypothesis rather than a proved call-site trace.

The diagnostic legacy route completed one stationary interval at 13.531
flips/s and had 164 conflicts by flip 8,400. That one scripted, instrumented
run is not performance evidence. The final synchronized 37,826,048-byte
build has SHA-256
`1dd3bc9499d14a260a1650f086e6cf40ae71da70708b5cffd36eb67c73a2b939`.
It completed a no-retry scripted smoke, reached the tutorial world at 92.42
seconds, completed the stationary interval at 14.100 flips/s, and reproduced
the same full-range conflict beginning 161 flips before the world marker.
This is validation of progress and synchronization, not a comparable
performance run. The current GPU-wins conflict policy remains conservative
until DMA-object resolution and live surface lifetimes can distinguish
command memory from a real CPU-written render target. A read-only 2026-11-21
refresh of all 500 upstream pull requests, all listed issues and tracking
index sp00nznet/xboxrecomp#184 found no color-DMA/surface-lifetime
implementation to select. One index comment mentions report and semaphore
DMA bases for another title; it does not resolve color surfaces. No upstream
interaction was performed.

**Observed upstream state:** a read-only search of all 500 available
sp00nznet/xboxrecomp pull-request records and tracking index
[sp00nznet/xboxrecomp#184](https://github.com/sp00nznet/xboxrecomp/pull/184)
found no official pull request advertising a Vulkan or D3D12 backend.
The index demonstrates D3D11 and Metal implementations and mentions another
project's Vulkan/MoltenVK renderer at the older D3D8 translation seam; it is
coordination evidence, not an implementation to select here. In open issue
[sp00nznet/xboxrecomp#306](https://github.com/sp00nznet/xboxrecomp/issues/306),
the maintainer chose to retain and incrementally extend official
`Nv2aBackend`, keep full renderers downstream for now, prohibit per-draw GPU
round trips, document callback threading, and keep presentation as a host
service. Merged
[sp00nznet/xboxrecomp#319](https://github.com/sp00nznet/xboxrecomp/pull/319),
included in v0.18, is the first accepted step: a reusable fake-backend
contract fixture. Open
[sp00nznet/xboxrecomp#312](https://github.com/sp00nznet/xboxrecomp/issues/312)
asks about adjacent host presentation hooks but has no maintainer response.
No upstream communication was performed.

**Accepted direction:** Vulkan is the future fresh graphical default and
D3D12 is its automatic startup-only backup. `auto` will initialize Vulkan
fully before guest execution and try D3D12 only for a reported Vulkan
availability or initialization failure. Explicit backends fail closed.
Failure after guest work begins does not switch API. D3D11 stays selectable
until both new backends pass shared synthetic, matched-frame, native
presentation and ordering gates; the CPU renderer remains the correctness
reference. Vulkan will be the downstream conformance exemplar: generic
contract extensions, helpers, tests and documentation are prepared as small
upstream candidates, with the long-term goal of an optional, default-off
Vulkan backend PR after the host presentation contract, parity, maintainer
direction and explicit user approval. The base and CPU-transformed
pixel-pipeline backend is the first downstream exemplar milestone; current
runtime defaults are unchanged.

### Host presentation-provider seam (2026-11-21)

Local framework patch 0048 adds a default-inactive presentation-provider
boundary outside `Nv2aBackend`. A downstream host may register one copied,
versioned `RecompPresentProvider` before framebuffer-window initialization;
the provider context remains borrowed through shutdown. Initialization,
presentation and shutdown execute on the framebuffer-window thread, while
output-size queries may execute concurrently. Once initialization begins,
registration, replacement and removal fail. Shutdown first prevents new
calls, waits on a condition variable for in-flight callbacks, and invokes the
provider's shutdown exactly once.

Each presentation callback receives stable CPU pixels, CPU dimensions,
`allow_source` and the publication frame ID. Pinned frames, PVIDEO and
presenter-source capture pass `allow_source == 0`, requiring the CPU input;
otherwise a same-API provider may use a completed renderer source.
The callback returns paced, unpaced or fatal. Initialization and presentation
failures terminate explicitly instead of silently selecting GDI or D3D11.
With no provider registered, existing GDI/D3D11 behavior is unchanged.
Capture ledgers and their validator now recognize provider CPU submissions
and paced/unpaced results.

The standalone fixture covers invalid version/incomplete callbacks, copied
registration data, initialization dimensions and thread ownership,
post-start registration rejection, paced presentation and frame identity,
concurrent output-size queries, shutdown waiting for an in-flight callback,
exactly-once shutdown, failed-initialization cleanup, invalid dimensions and
wrong-thread presentation. The provider CTest passes. The Windows presenter-
capture suite reports 20/20 passed with hardware enabled; a separate WARP-
only run passed 16 and skipped the four hardware-only cases. Both include
valid and invalid provider capture records. Existing project presentation,
shared-WARP and size fixtures pass.

All 44 framework patches replay independently with whitespace errors treated
as fatal to tree `23a92b43c0042297160e985b31d61308e0d15da6`;
`python tools\toolkit.py --verify` passes. The replayed provider fixture
builds and passes, and reversing the patches restores exact v0.18 base tree
`d93bc9f25a901650ce0390493893da3454cca3f1`. This is lifecycle, threading,
fallback and reproducibility evidence only; the later downstream WSI
validation below is separate from the framework patch.

### Default-off Vulkan WSI and completed-image ownership (2026-11-21)

`RECOMP_VULKAN_PRESENT=1` now conditionally enables the Win32 surface instance
extensions and device swap-chain extension, then registers the framework
provider only after full Vulkan backend initialization. With the switch
unset, the additional presentation capabilities are not required and the
existing CPU-presented route is unchanged. Invalid boolean values fail before
Vulkan startup. The selected instance, physical device, logical device,
graphics queue and queue family are shared with the provider; backend submits,
provider submits/presents and device-idle waits use one external queue lock.

Flip readback predicts the framework publication ID and copies the finished
B8G8R8A8 surface to one of three device-local source images in the same
command buffer as mandatory guest readback. FREE images may be claimed,
oldest READY images may be coalesced, and WRITING or PRESENTING images are
never overwritten. The source becomes READY only after the existing fence
wait completes. The provider accepts only an exact frame ID. A missing match
uses the stable CPU pixels, while `allow_source == 0` also drops eligible
READY images before CPU upload. This preserves pinned-frame, PVIDEO and
presenter-capture ownership instead of using native presentation as a reason
to skip the readback or CPU route. A subsequent ownership correction also
withholds the native source when a clean guest-written surface has
`guest_pending_upload`; otherwise the retained GPU image could replace the
newer CPU-owned publication before its upload. The fixture separately covers
this source-allowed CPU fallback.

The provider owns the Win32 Vulkan surface, FIFO/mailbox/immediate selection,
swap-chain images and per-image completion semaphores, resize recreation,
black letterbox/pillarbox clear, point/linear fitted blit and final present.
Minimized zero-area windows return unpaced; out-of-date swap chains recreate.
Unrecoverable acquire, submit, present, surface or device failures remain
fatal. Backend teardown refuses to destroy an active provider's device, and
the fixture dispatches provider shutdown explicitly before backend shutdown.

The game-data-free hardware fixture creates a real window and swap chain,
publishes four sources into the three-slot queue to prove READY coalescing,
presents an exact native frame, verifies mandatory guest pixels, queues
another source and forces CPU presentation, resizes from 320x240 to 480x320,
checks fitted output growth and swap-chain recreation, performs the host's
borderless-fullscreen style/monitor transition and restores the window, then
injects `VK_ERROR_SURFACE_LOST_KHR` at acquisition and requires a fatal
provider result before explicit shutdown. A fixture-only transfer-source
usage and host-visible readback verify the composed swap-chain image after
native, forced-CPU, source-allowed CPU and fullscreen presentations: the
fitted center retains the exact source color and both sampled outer corners
are opaque black. This checks the final Vulkan image, not physical compositor
scanout. `RECOMP_VULKAN_VALIDATION=1` passes with zero reported validation
errors on:

- NVIDIA GeForce RTX 5070, Vulkan API 1.4.357, driver `0x9B460000`.
- AMD Radeon(TM) Graphics, Vulkan API 1.4.315, driver `0x00800161`.

These are synthetic ownership, WSI and cross-vendor validation results.
`tools/bench.py` records `RECOMP_VULKAN_PRESENT` among matched runtime options
so a later campaign cannot mix CPU-presented and native-presented runs.

One operator-assisted retail validation then completed on generation
`20261121-004454-e74f8af6`, executable SHA-256
`1943ef361b85a8145888ad52f4c57a100ad1be3c12450b2fa1bc80f93112d1dc`.
It used Vulkan, native presentation, validation, FIFO VSync, linear
filtering, supplied mips, asynchronous visibility, the zero-delay sleep fix,
four raster threads and no audio. The native provider created a 640x480 FIFO
swap chain, Basic Controls displayed with visible world and HUD, and no WSI
or Vulkan validation error was reported. The operator did not observe the
opening movies.

The clean guest-write source-eligibility correction above then passed the
NVIDIA and AMD validation fixtures. One focused retail retry on generation
`20261121-005939-bc768cc6` still did not show the opening movies, although
Basic Controls again displayed. Its early framebuffer hashes changed; flips
18 onward reported about 145 draws with changing hashes, and by flip 300 the
backend reported four guest uploads, 14 guest preserves and no conflicts.
The native provider remained active without a WSI or validation failure. The
declared readiness state required visible movies, so no readiness token was
written and the process was stopped rather than recording a false success.
Manual readiness removes `RECOMP_PAD_SCRIPT`, so the legacy scripted A
presses do not explain this observation.

Bounded attribution is now available before another retail attempt. Every
300 successful WSI presentations, the provider reports cumulative native,
forced-CPU and no-exact-source CPU frames plus coalesced, forced and stale
source drops. The backend's existing 300-flip line reports clean guest-owned
publications for which native-source creation was suppressed. The hardware
fixture checks the route-reason counters as well as their presentation
behavior.

Two unattended 30-second no-script traces on generation
`20261121-005939-bc768cc6`, executable SHA-256
`364529997ee0e9e7705c489225a9b02ce821b4999be3bd90c6c5c09aa152752b`,
then isolated the missing-movie observation. With `RECOMP_AUDIO=0`, the first
300 WSI presentations were all CPU fallback with no exact native source and
ended on publication 15. At backend flip 300, 16 clean guest-owned
publications had suppressed native-source creation; four guest uploads, 16
preserves and no conflicts were recorded. The title then entered its
approximately 145-draw path. This proves the ownership correction was active
and that an older native source did not hide the opening pixels.

With otherwise matched settings and `RECOMP_AUDIO=1`, the runtime initialized
the APU/XAudio2 path and the title opened `MGS_Logo_Final.bik` and
`DA_Logo_Final1.bik`. The 30-second trace remained in a zero-draw,
continuously changing CPU-written route. By flip 1,200 it had recorded 1,150
guest uploads, 1,162 guest preserves, 1,162 suppressed native sources and no
guest/GPU conflicts. The WSI line at 1,500 presentations reported 1,467 CPU
frames with no exact native source, 33 native frames, no forced-CPU frames
and three stale-source drops. No Vulkan validation or WSI failure was
reported.

The two audio-off visual observations therefore did not expose a Vulkan
movie-source bug: disabling the runtime audio path caused this title to skip
opening its Bink movies. Manual movie validation must keep
`RECOMP_AUDIO=1`; `tools/bench.py` now rejects an audio-off manual readiness
state whose description names a movie, Bink or cinematic. The audio-on trace
is strong decoded-frame and routing evidence, not operator review of the
physical swap-chain image. Fold that review into a later required native
validation instead of scheduling a dedicated manual boot.

The completed validation reported 8.451 stationary flips/s and a 6.672
flip/s 1% low. This was one validation-enabled static run, not an alternating
A/B/A comparison or distinct-world-frame evidence. It makes no performance
claim. No further manual boot is justified merely to repeat the movie
observation.

**Remaining hypotheses and gates:** pinned DXC has produced the static Vulkan
base and extended shaders. The static register-combiner interpreter has a
near-matched stationary retail result, but shared generated raw vertex HLSL
has not been shown equivalent across SPIR-V and DXIL. Surface/texture layouts,
checked guest snapshots, texture filter/LOD decoding, the default combiner
constructor and the render-scale authority are extracted; cross-backend
cache-key and shader-input policy are not. The host-service provider lifecycle and forced CPU route are
implemented, and the downstream Vulkan module owns the Win32 surface/swap
chain and bounded completed-image handoff in synthetic tests. That
API-specific handoff is not accepted upstream. One retail native route reaches
visible Basic Controls, and an audio-on trace carries changing Bink frames
through its CPU fallback. Physical movie review remains open. Raw GPU vertex
programs, native-mode and retail-validated render scaling, complete retail
native presentation,
reviewed target-scene mip parity, wider matched-retail parity and stability,
Intel coverage, real device-loss recovery, D3D12 and automatic fallback
remain open.

No measured result predicts that Vulkan or D3D12 will improve cadence. The
dominant recorded G3 PFB flush wait is upstream of the host graphics API.
Future performance claims remain behind correctness and same-generation
A/B/A gates, with distinct world frames reported separately from flips.

### Vulkan fixed render scaling (2026-11-23)

The render-scale authority was split from its D3D11 resolve passes so that
Vulkan can share configuration and physical sizing without linking D3D11.
The unchanged D3D11 suite then reported 244 passed and 150 skipped on WARP.
Vulkan now accepts fixed numeric `RECOMP_GPU_SCALE` values and rejects
`native` and out-of-range values before startup.

A game-data-free child process at scale 2 renders an 8x8 guest surface into
16x16 physical images. Edges on even physical pixels make each checked guest
pixel exact after the box downsample. A half-guest-pixel quad yields a red
channel between `0x70` and `0x90`, which a guest-resolution renderer cannot
produce, and confirms physical rasterization. The fixture also checks an
exact full clear, half-surface quad, CPU-written seeding away from color
edges, a 2x2 inclusive window clip, visibility counts of 64 and 32 guest
pixels, a far quad rejected by the physical depth buffer, full and offset
subregion render-target aliases and a 4x4 clear rectangle. It then repeats
the native presentation fixture with physical sources. With
`RECOMP_VULKAN_VALIDATION=1`, the unscaled parent and scaled child both pass
with zero validation errors on:

- NVIDIA GeForce RTX 5070, Vulkan API 1.4.357, driver `0x9B460000`.
- AMD Radeon(TM) Graphics, Vulkan API 1.4.315, driver `0x00800161`.

These are synthetic backend semantics. No scaled retail run, matched-frame
comparison or performance measurement has been made. Native-mode scaling,
surface migration across a scale change, and point size or line width at
scale remain open; Vulkan draws only triangles.

One pre-existing visibility difference was noticed but not changed. D3D11
normalizes queries only by the physical-to-logical area ratio, while Vulkan
also divides by the guest AA sample factor and has done so since precise
visibility was added. Which convention matches NV2A sample counting with AA
enabled has not been verified.

### Vulkan native-mode scaling (2026-11-23)

Vulkan now accepts `RECOMP_GPU_SCALE=native`. With
`RECOMP_VULKAN_PRESENT=1`, each flip readback reads the patch-0048
provider's `output_size` and commits a new scale epoch through the shared
render-scale authority. No framework change was needed: the existing
callback is documented as callable from a renderer thread. Replacement
images are allocated before the commit, color is resampled from the old
physical image after it, and resized depth/stencil is recreated cleared.

A game-data-free `--native` child process covers a same-scale output
change, injected color and depth allocation failures, an out-of-range
picture, migration from scale 2 to 3 and from 3 to 1, a picture present only
in GPU memory surviving migration, depth tests against the recreated depth
buffer, and two provider-driven epochs from the presentation fixture's
window. With `RECOMP_VULKAN_VALIDATION=1` the parent and both children pass
with zero validation errors on the NVIDIA GeForce RTX 5070 (API 1.4.357,
driver `0x9B460000`) and AMD Radeon(TM) Graphics (API 1.4.315, driver
`0x00800161`) adapters listed above. The D3D11 scale and native subset still
reports 44 passed and 26 skipped.

Observation: the provider fits the client area to the aspect of the last
presented frame, not a fixed 4:3 picture. The synthetic 4x4 frame therefore
produced a 240x240 output and scale 0.5 in a 320x240 window. For Brute
Force's 640x480 frame the two rules agree; a title with a non-4:3 frame
would get a different native scale from the D3D11 path.

These are synthetic semantics. The first retail runs follow.

### Vulkan scaled and native-mode retail runs (2026-11-23)

All runs used generation `20261121-005939-bc768cc6`, executable SHA-256
`41780d88c03eafa50ad00d9e6a271bae85b7e21e242009cec12c3f280f31976e`
(rebuilt from `b79a1d9`), the NVIDIA GeForce RTX 5070, four raster threads,
`RECOMP_VULKAN_VALIDATION=1`, supplied mips, asynchronous visibility, the
zero-delay sleep fix, no audio and the unattended legacy menu script. Each
is a single correctness run, not a performance result; flip rates below are
flips, not distinct world frames. Logs and captures stay local under
`analysis/bench/vulkan-*-retail-20261123`.

**Fixed scale 2, CPU-presented.** The run reached the tutorial world at
95.9 seconds and completed the stationary hold. The backend logged
1280x960 physical rendering for the 640x480 screen, one box resolve per
readback and no scale migration. Five hold captures are byte-identical
(SHA-256 prefix `f1978347b629e99f`), and review shows Basic Controls with
the world, HUD and panel intact. No validation message was logged. The
known `0x80000000` guest/GPU conflict appeared at flip 4,704 and accumulated
to 110 by flip 4,800, the same surface and policy as the unscaled runs. The
stationary interval measured 10.857 flips/s.

**Native mode with native presentation.** `RECOMP_GPU_SCALE=native` with
`RECOMP_VULKAN_PRESENT=1`, FIFO and linear filtering, in the movement scene.
An external script resized the window four times, starting 100 seconds
after the window appeared, so two resizes fell in the Basic Controls hold
and two in scripted movement. It captured the game window alone with
`PrintWindow(PW_RENDERFULLCONTENT)` about every 40 ms for the first
320 ms after each resize, then at about 0.4, 0.5, 0.9 and 1.9 seconds and
after settling. In the reviewed run:

| Epoch | Trigger | Swap chain | Fitted picture | Scale |
| --- | --- | --- | --- | --- |
| 1 | startup | 640x480 | 640x480 | 1.000 |
| 2 | resize | 884x661 | 881x661 | 1.377 |
| 3 | resize | 544x401 | 534x401 | 0.835 |
| 4 | resize | 1084x661 | 881x661 | 1.377 |
| 5 | resize | 684x521 | 684x513 | 1.069 |

Each resize epoch migrated five color surfaces and cleared two resized
depth/stencil surfaces. Validation logged no message, the WSI provider
reported no failure and the run completed the stationary and movement
phases. The 1084x661 window was pillarboxed to a 4:3 picture.

None of the 52 post-resize window images shows a depth artifact, missing
geometry or a black frame, including the two resizes during movement.
Each epoch is committed at flip readback, and the title appears to clear
depth before drawing the next frame. That explanation is a hypothesis: the
images were taken at about 40 ms intervals against roughly 17 flips/s, so
they very likely, but not provably, include the first presented frame after
each epoch. An earlier run with larger resizes logged the same epoch
pattern (scales 1.308, 0.808, 1.308, 1.017) and no validation message. Its
images were screen copies that showed whatever window was on top rather
than the game, so they were deleted unreviewed; use `PrintWindow` for
window evidence.

Startup always begins with an epoch. Native mode configures scale 2.000
until the provider reports a size, then commits epoch 1 at 640x480. That
first epoch also cleared one depth/stencil surface. It completes before the
world loads, so it was not visible in these runs.

**DPI virtualization.** The display uses 150% scaling. A DPI-aware probe
measured the 640x480 window's client area as 960x720 physical pixels and
the first resize as 1276x942, while the provider created an 851x628 swap
chain and committed scale 1.308. The executable declares no DPI awareness,
so native mode follows logical pixels and Windows stretches the result 1.5x.
D3D11 native mode reads the same client rectangle and is expected to
behave the same; that was not measured. This is recorded as UPSTREAM item 51.

**Observations not caused by scaling.** Four native runs were made; in two
the resize script never acted (one launch failure, one window-lookup bug).
All four had the same profile: once movement started the
`0x80000000` conflict count grew by about 300 per 300 flips, and the CPU
route with no exact native source rose from about one third to over half
of WSI presentations. Both appear without resizing and need separate
attribution.

## Earlier v0.17 integrated synthetic validation boundary

The complete 43-patch v0.17 framework stack independently replayed to tree
`3e3ae3600802d2bf4446d86fc546322d60849047` and passed
`python tools/toolkit.py --verify`. The framework tools reported 995 passed,
2 skipped and 134 subtests passed. The production-style project suite
reported 972 passed with WARP and the available hardware adapter. Eleven
focused framework fixture groups reported 47 CTests passed, and the Windows
presenter suite reported 19 passed. The Phase 4 subset comprises 7
bounded-PFB, 6 idle-wait and 9 guarded-segment CTests; three generated
store-hook tests and 67 title-side fence, pushbuffer, PGRAPH, interrupt and
toolkit-selection cases also passed.

The integrated validation exposed two fixture-only omissions that isolated
milestone runs had missed: the camera fixture lacked the new idle/segment
framework stubs, and the presenter script did not compile `display_awake.c`
for its three `fb_present.c` consumers. The final tree also includes the
runtime segment/PGRAPH/PFB deadlock fix and its ordering assertion. These
results validate reconstruction, compilation and synthetic contracts only.
They are not native-display, audio-listening, device-loss, Hor+, 4K or
performance evidence.

Before the runtime-only Phase 4 fix, the codegen-identical pre-fix executable
for the resulting retail generation completed exactly one audio-off,
four-thread CPU attempt and one D3D11 attempt through tutorial stationary and
movement windows without retry. Representative movement captures were
reviewed: both show the character, world and HUD without the Basic Controls
panel, a cinematic or a solid-black frame. The CPU attempt reported 2.643
stationary flips/s and 2.919 whole-picture movement changes/s; D3D11 reported
24.220 stationary flips/s and 48.231 whole-picture movement changes/s. Zero
captured flips matched the two known solid-black hashes, but 116 CPU and 1,929
D3D11 flips remain unclassified. These are bring-up figures, not distinct
world-frame rates or an A/B/A comparison.

The same pre-fix executable also completed a single D3D11 attempt with
`RECOMP_GPU_SCALE=4.5`, `RECOMP_GPU_MIPS=1` and `RECOMP_GPU_ANISO=1`. It
reached the same movement window without retry, reported the intended
2880x2160 4:3 render size, and showed no renderer-device, timeout or fatal
diagnostic. Reviewed first/last sample captures show gameplay with the
character and HUD and no panel, cinematic or solid-black frame. The run
reported 24.385 stationary flips/s and 49.053 whole-picture movement
changes/s; 1,963 movement flips remain unclassified, so this is not a
distinct-world rate or comparison.

The mip diagnostic repeatedly found the observed format-`0x0E` tutorial
texture declared no additional levels and therefore sampled level zero,
eventually suppressing duplicate reports. The run proves the switches and
4.5x path can coexist, not that the title supplied or sampled lower mip
levels. (A 2026-12-11 census found that it does, for most world textures;
see [mip census](#mip-census).) Guest-sized captures also do not prove physical 4K presentation, and
the available 3440x1440 display is not a native 4K validation target.

## Phase 4 synthetic integration boundary

On historical Phase 4 generation `20261111-084222-7bdb6e56` and its preceding
`20261111-002138-a9dbc18a` reference, static inspection found two principal
real PUT store sites in `sub_00371FA0` and
`sub_00372050`. The first also writes shadow RAM, so the hook distinguishes
the effective USER PUT address. Device setup writes a bootstrap JUMP at
physical zero before a KickOff call; this observation does not establish that
all runtime PUT/GET writes or resets use those sites.

On private framework tree `3164795a5ed52658abb41f2630ed8153e6b2cce0`,
synthetic fixtures passed 7 bounded-PFB, 6 idle-wait and 9 guarded-segment
cases. The latter exercises a zero-origin JUMP, split packets, ordered
synthetic semaphore/report/trap/flip markers, backpressure, a held flip and
fail-closed invalid/reset/untracked writes. Its ordering case now also proves
that a pending PGRAPH trap can release PFB while GET and the queued segment
remain unchanged. Three store-hook translation tests, including compiled
generated stores, and 64 fence, pushbuffer, interrupt and PGRAPH cases also
passed. A D3D11 WARP fixture verified that an uncached synthetic pixel-shader
compile contributes to the opt-in timing counter and resets with the other
interval counters. The ordered markers do not execute the full production
backend. Current generation `20261111-084222-7bdb6e56` contains the required
generated store callbacks. No performance or G2–G5 claim follows from these
synthetic results.

## Phase 4 PGRAPH/PFB deadlock and fixed bring-up

The first all-three retail smoke on the pre-fix tree enabled
`RECOMP_PFB_FLUSH_WAIT=1`, `RECOMP_NV2A_IDLE_WAIT=1` and
`RECOMP_NV2A_SEGMENTS=1`. During tutorial loading, the executor reported
PGRAPH software trap `0x02FFC283` and waited for the guest acknowledgement.
PFB remained `0x00010000`; the bounded host wait stopped after 30 seconds,
and the process fail-stopped with `0xC0000409`. A single segment-only
isolation then stalled for 60 seconds after flip 12,611 at another pending
software trap. Neither failed attempt was retried.

This established a dependency cycle rather than permission to skip
synchronization. Segment mode treated every queued segment as a reason to
keep PFB busy. The executor could not finish that segment until the guest
acknowledged its PGRAPH trap, while the guest could not leave its PFB poll to
run the PGRAPH ISR. Patch 0045 now allows PFB acknowledgement only for this
pending-trap boundary. It does not advance GET, complete or dequeue the
segment, clear PGRAPH interrupt state, release a held flip, or bypass a
semaphore/report wait. Once the guest ISR acknowledges the trap, the normal
walk and GET publication continue.

After an independent 42-patch replay and a runtime-only rebuild, exactly one
segment-only and one all-three smoke were run with four raster threads, audio
off, performance counters on and retries disabled:

- Segment-only reached the world at 92.32 seconds, reported 20.721
  stationary flips/s and 39.970 whole-picture movement changes/s, and
  completed collection. Its last periodic queue report had 196,339
  publications, 196,338 completions, one transient pending segment, a
  high-water mark of 5, zero queue waits and zero caller overflow.
- All-three reached the world at 92.23 seconds, reported 21.447 stationary
  flips/s and 41.861 whole-picture movement changes/s, and completed
  collection. Its last periodic report had 200,561 publications and
  completions, high-water 5, zero queue waits and zero caller overflow.
  The same snapshot reported 204,715 PFB waits, 200,565 real
  acknowledgements, 200,358 event wakes, 113,588 timer wakes, zero spurious
  wakes and 431,296 idle waits.

Reviewed mid/late movement captures from both attempts show the tutorial
world, player character and HUD without the Basic Controls panel, a cinematic
or a solid-black frame. The collector found zero known solid-black hashes,
but all 1,599 segment-only and 1,675 all-three movement flips remain
unclassified. The rates above are flips or whole-picture changes, not
distinct-world FPS. Two single attempts are bring-up evidence, not an
alternating comparison, CPU-reference match, G2/G3/G4/G5 result or reason to
enable any Phase 4 switch by default.

The previously planned 24-run Phase 4 matrix comprised four six-run
baseline/candidate comparisons: flush-only, idle-only, segment-only and
all-three, with three runs per side. It is explicitly deferred. No additional
retail run is authorized by this evidence, and the smoke counters must not be
promoted into a performance claim.

## Executable and provenance

- The supported `default.xbe` has title ID `0x4D53001E`, entry point
  `0x002F5D1F`, size 4,366,336 bytes, and SHA-256
  `25b1389b9593f280f1ab0382a776a050977ccb1e4b90611c59e2938286292e16`.
  This identifies that executable, not the whole disc or its assets.
- The XBE parser reports XDK 5233 and named `DSOUND`, `XONLINE`, `XNET`,
  `D3D`, `XPP`, and `BINK` sections. These names show linked code sections,
  not that their host-side equivalents already work.
- The disc contains six additional XBEs. The parser reports, for example,
  `fx\fx.xbe` as **Tao Feng Demo v0018** and `Mech\Mech.xbe` as
  **MechAssault Demo**. Both report the same title ID as the main executable,
  so title ID alone does not distinguish these binaries.
- Generation `20261103-145850-21e3091e` translated 22,295 functions with
  zero failed translations, 12 unresolved direct-call targets, and 34
  untranslated instruction sites. It used xboxrecomp base
  `f0f8a461496a4f23d9b0aeaa284b8d70ba7ab82b` and patched toolkit tree
  `25a2a713738b7aabb1c21ef6720765ff93ccffea`. The 41,057,280-byte Release
  executable has SHA-256
  `0bd6a9835ebc411fb757ea510fb15dee4e4848b700ea6afef2e78a85d8904328`.
  The manifest and generated sources are ignored local artifacts, not
  distributed inputs.
- Reference generation `20261111-002138-a9dbc18a` is a Release build
  from xboxrecomp v0.17.0 base
  `343b6d8901723b37ce568b2418c5df4e1fe1d223` and verified toolkit tree
  `131abd8d1f4559bb36dba4391e4c644925cff5df`. It translated all 22,295
  identified functions with zero failures, six unresolved direct-call
  targets, 11 untranslated instruction sites and three manual functions. Its
  37,512,704-byte executable has SHA-256
  `f1bf8622df3b651af6747566b4628a1d8ca18d7a01a4c196df910124cb9f7844`.
  The manifest records manual-source SHA-256
  `cc52b2cb10b69716f603d499ce0f783ab1c995190a2873f286ffc4bcf58534f2`
  and the same retail XBE fingerprint as above.
- Campaign generation `20261111-084222-7bdb6e56` was generated from the same
  v0.17.0 base on integrated toolkit tree
  `64ce266664a875084be63cb32148b3ae78c55185`, then rebuilt against the
  runtime-only fixed tree `3e3ae3600802d2bf4446d86fc546322d60849047`.
  It translated all 22,295 identified functions with zero failures, six
  unresolved direct-call targets and 11 untranslated instruction sites. After
  the exact texture-descriptor index, same-binary linear reference and
  default-off exact index-word runs were added, its 37,578,240-byte Release
  executable was rebuilt for the reviewed texture-index campaign with
  SHA-256
  `d02f6dec418a19399626808567fd578c0e142aa531a2048e09a1191cab280e79`.
  An earlier synthetic-only executable at the same size had SHA-256
  `9112b0f836f94c9ab87b23a4a83bfdde95acaf32b5dae4d62636893b627144bd`;
  the preceding index-only 37,576,192-byte executable had SHA-256
  `4635a8522a44ba99e676cdbf1f3db7b64a8b0da0e4b9718cbacd683d5bb427c0`.
  The post-deadlock 37,575,168-byte executable that completed the two Phase 4
  smokes had SHA-256
  `132bece507c1773c41eeaa6549687d2c493a121c2c102452a10465d5a584f073`;
  its pre-fix predecessor had SHA-256
  `60c232ee1206e99b8587d7b85329710dc48786bc9835bede19fbfa68347c2705`.
- Current supported generation `20261120-163420-f9e3b4ed` regenerates the
  same retail XBE on v0.18 toolkit tree
  `3fda068cfc85573c49b93230ea850298d4c948e1`. Runtime-only patch 0047 then
  advances the supported build tree to
  `8938ce1b635e25832539a0bc6500b2fe2fa14565` without changing recompiler or
  template inputs; the generation's translated sources remain valid under
  the project's runtime-only compatibility check. Its build, discovery,
  generated-source and bounded CPU/D3D11 acceptance evidence is recorded in
  the v0.18 milestone above.
- Default-inactive patch 0048 advances the current toolkit tree to
  `23a92b43c0042297160e985b31d61308e0d15da6` and changes framework
  presentation and capture-tool sources. It has clean replay and synthetic
  provider/presenter validation but no regenerated retail executable or
  runtime result. The 0047 executable remains the latest retail-tested build.
- Preceding v0.17 supported generation `20261113-214800-12924697` regenerates the same
  retail XBE on toolkit tree
  `3e3ae3600802d2bf4446d86fc546322d60849047` after completing the one-core
  title-default and scaled-alias investigation. It retains the title-side
  PFB caller map found missing by the texture-index campaign and translated 22,295
  functions with six unresolved direct-call targets and 11 untranslated
  instruction sites. The manifest records manual-source SHA-256
  `1e4473a70699d1483be820595e4af2181ad837005b2fdc489db69399f5110555`.
  Its 37,578,240-byte Release executable has SHA-256
  `f07ab1b80f34331eb2484c4c75f198cb7fb7726174cdf3eb2fce83dd84eb7d69`;
  its 36,474,880-byte PDB has SHA-256
  `9ce6039972b27a5a9c1e173a5f91a82300d10def0a096e8c688d05702c0bb48d`.
  This supported build rejects both depth and stencil aliases whenever
  internal scaling is active. The preceding alias-capable build from the same
  generation had executable SHA-256
  `57e63f097924d4c051d4d6565c8999e720c7c0e53edcdc76df1ae6659884859a`
  and PDB SHA-256
  `fed3189bd6a7e831b9f8425b6bfdd48194c688898b498b74f0659403a5cf0134`;
  it produced the retained 4.5x correctness captures described below. The
  focused scheduling/default selection reports 64 passed; the current focused
  alias/rejection selection reports 24 passed, and the broader WARP/hardware
  depth/stencil/glare selection reports 42 passed. The patched framework tree
  verifies. That v0.17 fail-closed executable has no retail run; the
  alias-capable predecessor supplies the rendering evidence, while the four
  bounded one-core boots used an earlier diagnostic predecessor before the
  trace hook was removed.
- [build.py](../tools/build.py) records and checks the XBE, fingerprint, seed,
  manual-source, and framework provenance. The pinned base, selected PR
  commits, local patches, and expected tree are in
  [toolkit.py](../tools/toolkit.py).

The recompiler's pinned summary calls untranslated sites "no-op comments",
but the generated sites actually call `RECOMP_UNIMPL`. Upstream
[#299](https://github.com/sp00nznet/xboxrecomp/pull/299) corrects that
reporting and adds focused tests without changing generated runtime behavior.
This project's [handler](../src/recomp_manual.c) aborts except for the narrowly
guarded XPP pair described below. Unresolved indirect calls also abort;
generated unresolved direct-call stubs retain the framework's
logged-and-continue behavior, so a stub hit is a correctness problem, not a
successful emulation.

## Synthetic render-artifact validation (no retail run)

The follow-up framework tree is
`153571c77e95ccb7e337d40aa03a5633233ccb44`; it was verified both in the
isolated working checkout and after independent patch replay. It is not the
tree of retail generation `20261111-002138-a9dbc18a` above. No new game,
xemu, original-hardware or performance run was made. The focused render
matrix passed 118 cases on CPU, WARP and the available NVIDIA GeForce
RTX 5070; the full D3D11 and toolkit-metadata suites passed 394 cases.
The benchmark suite passed 103 cases with the native audit fixture enabled,
and the standalone audit passed both on/off CTests. Driver version was
unavailable in the fixture report.

- Synthetic executor cases demonstrate CPU triangle counts after clipping
  and GPU triangle submissions before clipping, with visibility unknown for
  both. The audit's bounded recent-method correlations expire and reset as
  specified; `0x2E`/`0x41` binding records identify request-time state, not
  actual sampling or affected pixels. Audit on/off cases preserve tested guest
  bytes and callback order.
- WARP and the available hardware device exercise clean depth-owner reseeding,
  dirty guest-write rejection, partial overlaps, guards, row padding,
  allocation release/reuse, layout changes, clear rebaselining and injected
  seed/baseline races. At that revision, both packed-alias switches rejected
  scaled rendering; the later exact scaled packed-stencil experiment and the
  retail evidence that caused its removal are described below.
  These synthetic results do not prove all write races, guest reads, retail
  ownership or synchronization.
- Expanded clipping fixtures exercise CPU/WARP/hardware rectangle state,
  inclusive and exclusive modes, AA shifts, scale two, clear behavior and
  vertex routes. GPU depth and stencil discard side effects are checked
  separately; CPU stencil is not modeled. No default was changed.
- Synthetic benchmark tests separate explicitly reviewed intentional fades
  and solid frames from unexplained black, dark, solid and unchanged
  intervals. Darkness is only an all-RGB-at-most-16 heuristic. An unreviewed
  collection or incomplete review is inconclusive, not world FPS.

The matched Basic Controls evidence and historical A/B/A measurements below
remain unchanged. Future matched sun-facing, opening-fade and movement
evidence still requires an operator, and G4 remains open. Split-screen
reference and equivalence work are explicitly deferred and are not a current
G4 gate.

## Private xemu reference attempt (2026-10-30)

The supplied XISO was read without extraction using the toolkit's read-only
XISO reader. Its root `default.xbe` matched all four fields in `retail.json`:
size, SHA-256, title ID and entry point. The same check passed after the run;
the ISO's size and modification time also remained unchanged. This verifies
the executable, not every disc byte.

One isolated xemu 0.8.139 session (source commit
`aa54c34cae1c09410d74c69a44210a9867fe2d16`) started paused with
networking, update checks and NVIDIA profile setup explicitly disabled, dummy
audio, a private EEPROM and `-snapshot`. Before its single `cont`, QMP
confirmed the requested optical image and its backing were read-only and the
HDD snapshot backed a separate private copy. QMP's named block nodes placed
both snapshot overlay files in the private run directory; the HDD backing's
hash was unchanged afterward. The configured display was OpenGL, surface
scale 1, nearest filtering and 4:3. xemu reported an RTX 5070 with NVIDIA
driver 617.42; its DXGI presentation initialization failed and it reported an
SDL OpenGL swap fallback, with no established effect on the captures.

One prelaunch and 23 running captures targeted only the PID-verified xemu
client window. They are 426×320 scaled/composited `PrintWindow` images,
**not** pixel-exact 640×480 guest captures. At 41.94 guest seconds, two local
OCR preprocessing variants recognized the developer name Digital Anvil; an
independent synthetic-text OCR control passed. This is evidence of displayed
guest startup content, not a unique identification of the game executable.
No tutorial stationary, sun-facing, turned, or end-of-opening-fade state was
independently matched. QMP running status and changing window images alone do
not prove those scenes or a successful Brute Force game boot.

The target never acquired verified foreground focus; `SetForegroundWindow`
returned false. No keys or F12 were sent in this run, which ended normally via
QMP quit after about 99 guest seconds. QMP `screendump` was unavailable. The
earlier no-disc probe's targeted F12 `PostMessage` also produced no file.
xemu's source shows that its F12 action renders the framebuffer texture
through its DAC gamma shader before PNG output and uses second-resolution
filenames that can overwrite existing files; raw guest-framebuffer bit
identity remains unverified. A future operator-assisted session must focus
and verify the exact xemu window, verify a visible control response, and use
a fresh empty screenshot inbox with collision guards before independently
matching all four scenes.

The earlier no-disc retry displayed a guest disc-insertion prompt, not a
confirmed dashboard, and reported `SHUTDOWN` reason `host-ui` at about
41.8 seconds. The xemu source has host-UI paths for window-close/quit events
and the shutdown action, but the initiating event was not established.
This disc-inserted run continued past that time and ended with
`host-qmp-quit`; it does not explain the earlier shutdown.

The local session result
(`analysis/xemu-reference-game-20261030-133140-7d1b5af7/reference-results.json`),
QMP media verification
(`analysis/xemu-reference-game-20261030-133140-7d1b5af7/run/qmp-media-verification.json`)
and offline classification
(`analysis/xemu-reference-game-20261030-133140-7d1b5af7/run/offline-classification.json`)
are ignored private artifacts; the disc, captures, EEPROM and HDD remain
local. No frame-rate or rendering-equivalence measurement was made.

## Native xemu reference and packed-stencil match (2026-11-11)

Two new isolated xemu 0.8.139 sessions at source commit
`aa54c34cae1c09410d74c69a44210a9867fe2d16` closed the earlier focus and
native-capture gaps. Both used the verified retail executable above, the
read-only XISO, a private snapshot-backed HDD and EEPROM, networking and
updates disabled, dummy audio, OpenGL, surface scale 1, nearest filtering,
4:3 and a 640x480 startup window. Each made one guest boot, exited with code
zero on an explicit host request, left the private HDD hash unchanged, and
left the ISO size and modification time unchanged.

The runner attached its input thread to the current foreground and target
threads, verified the exact xemu PID and HWND, raised and focused that window,
then detached every thread in reverse order. A deterministic title route
entered Campaign, accepted the default profile and campaign name, selected
Standard difficulty, joined, began, advanced the opening and reached the
Basic Controls panel. Verified target-only input then dismissed the panel and
turned and raised the camera. This establishes that input reached the intended
xemu session; it does not make wall-clock time a scene identifier.

Synthetic F12 input did not invoke xemu's screenshot action. The successful
path used two PID- and foreground-verified mouse clicks in one helper process
to select **Machine > Screenshot**. xemu produced 640x480 RGB PNGs from its
framebuffer texture after its DAC gamma shader. Raw guest-framebuffer bit
identity remains unverified. The retained local native captures are:

| Scene | SHA-256 |
| --- | --- |
| Basic Controls, before dismissal | `56b5526b8c6ec5fa5ed772b7b06903c6479164ec1a511847fc2c5094fa848d9c` |
| Tutorial stationary | `388aea1d3a24c0ea7726b0294b41747481cd71bc1817aa375c81d57dbfc9a7e1` |
| Tutorial turned right | `ed6544f742ac04f1a8850a2595bf39c37c0a106cb8236add6ebb0627c7eca4ed` |
| Tutorial upward view | `c13051f591e132d6af23cf018a7577907ad95d8526b34b170c03c433da72a061` |

The Basic Controls state is content-matched against the first 640x480
stationary capture from the fresh v0.17 CPU and D3D11 diagnostics. No image
was resized, aligned or color-corrected; comparison converted inputs to
8-bit RGB and ignored alpha. The CPU and default D3D11 captures differ from
each other by more than 8/255 in only 397 pixels (0.1292%), with mean
absolute channel error 0.3522. Against xemu, however, the CPU differs in
146,244 pixels (47.6055%) and default D3D11 in 146,693 pixels (47.7516%),
with mean channel errors 11.4986 and 11.5209 respectively. The shared bright
result is therefore not evidence that either project renderer matches the
reference.

A focused same-generation two-leg diagnostic then fixed audio off, four
threads, D3D11 hardware, linear D24S8 depth sampling, window clipping,
ordered asynchronous visibility and CPU-upload presentation. The only
changed control was `RECOMP_GPU_STENCIL_ALIAS=0/1`. Both isolated-save runs
reached the static panel without a retry. This was one run per variant and is
not a performance comparison.

| xemu versus v0.17 D3D11 | Pixels over 8/255 | Fraction | Mean channel error | Maximum channel error |
| --- | ---: | ---: | ---: | ---: |
| Packed stencil alias off | 133,423 | 43.4320% | 10.5953 | 214 |
| Packed stencil alias on | 11,403 | 3.7119% | 1.2485 | 118 |

Within the rectangular panel area, the alias-off frame has 15,327 pixels
(9.0201%) over 8/255, while the alias-on frame has 464 (0.2731%). Outside
that box the counts are 118,096 (86.0256%) and 10,939 (7.9684%). The
alias-on frame also differs from the earlier alias-only generation in only
260 pixels (0.0846%) over 8/255. The remaining xemu difference is concentrated
in fine world edges, foliage and the background rather than a whole-frame
brightness shift.

This matched evidence identifies stale packed stencil in the bright-pass
route as the cause of the recurring bright Basic Controls image and strongly
supports the existing packed-alias mechanism. It does not yet justify a
title-wide default: guest depth writes, partial overlaps, scaled depth,
multi-level depth aliases and every gameplay state remain unsupported or
unvalidated. It also removes the need to posit a global gamma adjustment for
this matched difference. The only traced title ramp remains an identity ramp
before the first flip, so no gamma presentation change was made.

The stationary, turned and upward native frames establish reusable xemu
reference views but are not frame-matched to project captures. The upward
view is not independently classified as sun-facing, and a native
end-of-opening-fade frame and split-screen layout remain uncollected.
Split-screen capture is now explicitly deferred and is not part of the
remaining operator checkpoint. Later unattended attempts were stopped after
foreground-focus failures and an undismissed Basic Controls overlay made
their camera-sweep labels invalid. Those frames are excluded from the
evidence set. Repeating full boots without an operator confirming each
requested active state would not add trustworthy evidence, so the remaining
sun-facing/fade reference scenes are an explicit operator checkpoint rather
than an unattended retry loop. The
ignored local evidence manifest records run provenance, inputs, hashes,
comparison statistics and limitations under
`analysis/xemu-reference-v017-20261111-0125/`; no capture or proprietary
payload is tracked.

## Launcher and pixel-shader cache

On 2026-10-30, the Windows launcher was tested with generation
`20261029-175500-dfadbdd9`, the North American retail executable above,
isolated saves and a 25-second watchdog. A D3D11 launch opened the framebuffer
window and reported point filtering and VSync off. A second bounded startup
opened borderless fullscreen and F11 restored the window. A third reported
linear filtering and VSync on but did not reach a cacheable combiner shader
before the watchdog. These are startup and window-control checks, not
evidence of gameplay or a cache failure.

Following the user's preference, new launcher settings and graphical
`build.py` runs now default to D3D11; existing saved renderer choices are
retained. The CPU renderer remains available as the reference path. The
packed alias and other experimental options remain off by default.

The opt-in cache was also measured with the same Release-build synthetic
D3D11 scene on a hardware device, four raster threads, and three alternating
cold/warm runs after priming the warm cache. Every output frame was
byte-identical. Cold runs compiled three shaders each; their median sum of
compile-and-create times was 26.356 ms. Warm runs loaded three each; their
median sum of lookup-and-create times was 0.532 ms. Median whole-process
times were 250.4 ms cold and 222.9 ms warm. Cold compile times exclude cache
writes; process times include startup and other work. The adapter model was
not recorded. These synthetic numbers do not establish gameplay stutter or
world-frame performance.

A subsequent scripted stationary-tutorial comparison (local summary:
`analysis/bench/shader-cache-20261030-013241/summary.json`) used the same
generation, four raster threads, D3D11 GPU vertex programs, VSync off,
`RECOMP_PROGRAM_NEAR_ZERO=1`, isolated saves, and three alternating runs each
with an empty cache or a cache seeded from the first cold run.
There were no retries. Each cold run compiled 31 combiner shaders, with
compile-and-create sums of 387.674–457.867 ms (median 454.624 ms), excluding
cache writes. Each warm run loaded 31, with lookup-and-create sums of
4.504–108.891 ms (median 4.794 ms). These sums do not directly measure
frame-time stutter.

The static hold produced 20.523–37.589 rendered fps cold and
27.815–38.836 warm; these are not distinct world-frame rates, and the
variation does not establish a steady-state speedup. The first captured
640x480 flip in each content-matched cold/warm pair differed by more than
8/255 in 176, 412, and 350 pixels respectively (about 0.06–0.13%).
Captures were not frame-locked and the differences remain unexplained. They
do not establish G4 or prove the cache caused a visual difference.

[test_d3d11.py](../tests/test_d3d11.py) also checks cold/warm frame identity
with CPU-transformed and GPU vertex-program batches on WARP and hardware,
cache-key inputs, damaged-entry recovery, concurrent writes, Unicode paths,
and the logged unavailable-directory fallback. Forced read-only and
deny-delete destinations reproduced Windows error 5 on replacement. The
cache now briefly retries transient publication errors and accepts an existing
entry only after verifying its key, checksum and byte-for-byte equality with
the newly compiled output; differing or damaged entries still report the
failure. Fifty concurrent two-process synthetic cases passed, with one
identical-entry recovery observed. The complete D3D11 fixture suite passed 106
tests with WARP and the default hardware device. These cases explain a
reproducible form of the failure but do not prove the cause of the earlier
intermittent occurrence. The renderer's existing CPU reference parity
fixtures still run with the cache disabled.

A separate forced temporary-name collision exposed another failure: after a
later `CreateFileW` succeeded, the earlier Windows error 80 was retained and
the valid entry was not published. The store now clears that stale error
when creation succeeds. Synthetic fixtures verify both successful retry
without changing the colliding file and explicit failure after exhausting
all 32 names; they do not establish that this caused the earlier error 5.
The nine focused collision, blocked-publication and key tests passed after
the fix. The later integrated D3D11, frame-statistics, audit, clipping and
presentation run passed 174 tests, including 108 D3D11 cases on WARP and
hardware.

The final-generation cold/warm campaign
`analysis/bench/20261103-165046-pscache-cold-warm-runs` used generation
`20261103-145850-21e3091e`, the supported Release executable, the RTX 5070,
12 raster threads, default synchronous visibility, fixed camera-pan input,
audio, and stationary capture. Profiling and detailed performance counters
were off. The sequence was cold/warm/cold/warm/cold/warm. Each cold run used
a new empty directory; the adjacent warm run reused that exact directory.
All six runs completed without retry.

Each cold run compiled and published 32 shaders. Each warm run loaded all 32
and compiled none. Across 96 cold compile-and-create events, latency was
12.914 ms p50, 20.090 ms p90, 25.543 ms p99, and 30.623 ms maximum; the mean
per-run sum was 433.552 ms. Across 96 warm lookup-and-create events, latency
was 0.143/0.220/0.517/0.535 ms, and the mean per-run sum was 5.236 ms. Cold
timing excludes cache writes; warm timing includes lookup and
`CreatePixelShader`. The first accepted world candidate appeared at a mean
87.310 seconds cold and 86.493 seconds warm. The 0.817-second difference is
an observation across three pairs, not all attributable to the 0.434-second
mean compile sum because cache writes, loading, and run variation are also
present.

The measured shader-request stall reduction did not become a steady-state
throughput claim:

| Metric | Cold mean (range) | Warm mean (range) |
| --- | --- | --- |
| Stationary flips/s | 21.167 (20.994-21.369) | 21.436 (21.171-21.852) |
| Stationary p99 frame ms | 58.143 (53.40-60.89) | 59.820 (54.18-63.13) |
| Movement flips/s | 35.743 (35.474-35.983) | 35.990 (34.662-36.987) |
| Movement p99 frame ms | 59.107 (57.74-61.07) | 58.933 (56.50-62.01) |
| Movement maximum frame ms | 72.167 (62.24-81.22) | 74.330 (70.06-77.74) |
| Movement flip-rate 1% low/s | 16.928 (16.374-17.319) | 16.994 (16.127-17.700) |

These are flip intervals, not reviewed distinct world frames. Pre-movement
maximum intervals remained 2.466-2.566 seconds and were dominated by loading
transitions in both modes; they cannot be attributed to shader compilation.
Warm movement was only 0.247 flips/s faster on average, while its maximum
movement interval was 2.163 ms worse. The campaign therefore establishes a
large reduction in blocking shader-request latency but no steady-state gain.

All 59 stationary captures show the same Basic Controls panel and tutorial
start area without a visible cold/warm rendering difference. The closest
same-index cold/warm pairs differed in 61, 245, and 110 pixels by more than
8/255 (0.0199%, 0.0798%, and 0.0358%) and were not byte-identical. The scene
is content-matched but not frame-locked, and same-mode runs also differ, so
the cause is unestablished. Synthetic cold/warm WARP and hardware fixtures
remain byte-identical.

Each cache directory ended with 32 validated entries and no temporary file.
No cache warning, damaged-entry message, or publication failure appeared.
Together with the existing collision, concurrent-writer, read-only,
deny-delete, and corruption fixtures, publication reliability passes the
current gate. Strict title output identity does not. The cache therefore
remains opt-in despite its clear warm-start hitch reduction. Benchmark
results now include maximum phase frame time and structured cache
compile/hit counts, totals, and maxima; cache logs without events report zero
counts rather than a false hit.

## Event-driven PFB flush wait bring-up (2026-11-03)

The title's `sub_00372180` reads the NV2A base from the graphics device at
offset `0x17C8`, sets bit 16 of register `0x100410`, and polls until the
framework acknowledgement clears it. Framework patch
[`0036-event-driven-pfb-flush-wait.patch`](../patches/xboxrecomp/0036-event-driven-pfb-flush-wait.patch)
adds a dedicated acknowledgement event and a 200 us high-resolution timer
backstop. The real `nv2a_ack_busy_bits` path still performs the clear; a held
flip still refuses it. Every wake rechecks the bit and runs an IRQ safe point.
The framework never fabricates or prematurely completes the handshake.
`RECOMP_PFB_FLUSH_WAIT=1` selects the title hook; unset or `0` calls the exact
generated routine. Other values stop with a diagnostic.

The first enabled title build, generation `20261103-172031-982987fb`
(executable SHA-256
`2e0d9c07f75c8c7cfb1849e2d7a87878b63c023a6088f58b823d9169f9d403b9`),
remained alive for two 90-second attempts but produced no frame statistics,
pushbuffer calls, draws, or flips. Bounded temporary diagnostics established
that the real ack path cleared and signalled the first request. The framework
wait had not blocked. Comparison with `sub_00372180_gen` then found the
title-integration error: the enabled manual path returned without advancing
the emulated guest stack for the original `ret`. The disabled path inherited
that `g_esp += 4` effect from the generated routine. Repeated enabled calls
therefore retained guest return addresses and stopped startup. The hook now
performs the same four-byte guest return after a successful wait. Native
fixture modes execute both paths and require exactly one guest return, the
expected EAX/ECX state, a real busy-bit observation, and no residual bit.
This was a Brute Force hook bug, not evidence that the generic event helper
cleared the wrong mapping.

The corrected Release generation is `20261103-174033-74f83d80`, using toolkit
tree `00079980c26aecf07a3686fa9912112f3b122649`; its executable SHA-256 is
`7e093b1273c850e14093c389f302ef9bfe00de5f49f8921a54c83dff84f19182`.
The one-run campaign
`analysis/bench/20261103-174957-pfb-event-stack-fix-smoke` used the RTX 5070,
12 raster threads, D3D11, audio, the fixed Quick Campaign route,
`BRUTEFORCE_PERF_COUNTERS=1`, and the enabled PFB wait. It reached the world
at 86.67 seconds and completed without retry. Its 1,390 movement flips covered
39.969 seconds at 34.777 flips/s. The whole-frame pixel/constant diagnostic
reported 1,391 changes at 34.802/s with a 16.508/s 1% low.

Those figures are **not reviewed world-frame performance**. The run captured
no movement images, all 1,391 frames remain unclassified, and caller profiling
was disabled. It establishes title bring-up and scripted movement only; it
does not establish G2, G3, an improvement over polling, visible equivalence,
CPU-reference equivalence, or physical presentation.

The final periodic PFB snapshot reported 137,787 waits, 128,005 real
acknowledgements, 121,822 event wakes, 137,890 timer wakes, zero spurious
wakes, 130,169 set-bit rechecks, and 259,712 IRQ safe points. This cumulative
snapshot was taken while the run was active rather than at a quiescent phase
boundary. The high timer/recheck counts and the wait/ack difference are
observations that require phase-aligned comparison; they are not yet a
correctness failure or a performance result.

Before the title smoke, the framework's five native PFB cases and six project
wrapper cases covered disabled, normal, spurious, lost-event/timer recovery,
reuse, flip-held, and invalid-switch behavior. The broader fence/semaphore,
interrupt, PGRAPH trap, pushbuffer-ring, flip-hold, D3D11 WARP/hardware and
benchmark selections also passed. After the guest-return correction, the two
new manual-hook modes and the Release title smoke passed; the complete earlier
matrix was not rerun for that one-line title-only correction. The option
therefore remains default-off. The next evidence is the required
poll/event/poll/event/poll/event campaign with caller profiles and reviewed
world captures, not another mechanism.

## GPU audit instrumentation

On 2026-10-30, framework patch 0025 was built against tree
`cb43fad03befa678166d84b56acbc75b3663e9ce`. This was a **synthetic**
validation using the framework's test XBE, not a run of the retail revision
identified above or of generation `20261029-175500-dfadbdd9`. No game was
played and no performance campaign or new distinct-world-frame measurement
was made. The patch changes runtime code only; the framework's code-generation
subtrees are unchanged.

Set `RECOMP_GPU_AUDIT=1` to enable the default-off observer;
`RECOMP_GPU_AUDIT_FILE` names its CSV, defaulting to `gpu_audit.csv`.
Unset, `0`, and other values leave it disabled. It does not register a
rendering backend, so the existing CPU rasterizer remains the reference.
For benchmark campaigns, `tools/bench.py` now owns
`RECOMP_GPU_AUDIT_FILE`: every enabled attempt, including a retry, receives a
separate `gpu_audit.csv` under its attempt directory. The exact enable value
and resolved file are retained in the attempt metadata. A caller-supplied
file override is rejected, and an enabled attempt fails if it cannot produce
a complete snapshot after the measured window. This prevents retries from
overwriting one shared report or a truncated report from looking successful.
The 2026-11-10 focused harness/native selection passed 35 cases. It did not
run the retail title or establish the visible impact of any audited method.
Reports are rewritten at executor reports, on a flip after 20 seconds have
elapsed (or the wall clock moves backwards), and at normal exit. An active
BEGIN appears separately as `open_request` and `open_input`, not as a
completed request. Forced termination can lose the latest interval, and a
reader can encounter a partially rewritten report. Method values can include
guest addresses; keep reports and other runtime captures local.

The CSV columns are `category,key,count,vertices`. Completed requests are
classified by primitive, input source and actual route: GPU vertex program,
CPU vertex program, fixed function, screen space, or dropped. The input rows
count requested, buffered and discarded array indices, immediate vertices,
or **inline words**; inline request vertex totals require a known stride.
Backend rows count base and extended draw callbacks and accepted or rejected
GPU-vertex callbacks, not visible pixels. Existing executor triangle
counters supply output, software-cull, clip and offscreen rows; even a
triangle emitted by the executor can produce no pixels. `visibility,UNKNOWN`
therefore includes every non-dropped route. `visibility,NOT_SUBMITTED`
identifies dropped routes, including a rejected GPU callback that falls back
and then drops, rather than asserting that no callback was attempted.

`method_seen` counts dispatched methods by subchannel, including the
subchannel-0 semaphore release and subchannel-5 DMA KickOff early returns.
`method_unhandled` means the executor called its existing unhandled-method
path; `method_mirror_only` means a texture-stage method was mirrored but not
decoded there. A backend may consume that mirror, so neither category proves
that hardware ignores the method. Clear flags, sizes and rectangle state and
flip-event dimensions/current format are recorded separately; current format
is not necessarily the presented surface's format. There are eight
subchannels and 2,048 method slots each, with at most six retained values per
non-bulk method; bulk payload values are omitted while their occurrences are
counted. The aggregate table has 4,096 slots and admits up to 3,072 distinct
keys. All counters saturate at 64 bits; the overflow rows report lost table
events, extra method values, saturation and invalid method keys. Once overflow
occurs, affected aggregates are lower bounds, not a complete inventory.

The Windows x64 Release fixtures used MSVC 19.44. The focused run passed 16
audit cases, 40 frame-statistics/window-clip cases and nine existing
CPU/GPU-reference cases; four standalone framework CTest cases also passed.
The audit fixture used one raster thread; the D3D11 reference fixture used
four. Audit-off/on synthetic guest bytes, stdout, stderr and fake-backend
callback order matched; WARP and hardware-mode D3D11 output also matched
between audit-off/on runs. The separate CPU/GPU parity fixtures allow their
documented edge-pixel differences. The D3D11 fixture did **not** record its
adapter identity. A separate `D3D11CreateDevice(NULL, HARDWARE)` probe
selected NVIDIA GeForce RTX 5070 (vendor `0x10de`, device `0x2f04`); that
observation does not prove which adapter the fixture used. Linux/pthread,
additional backends and real-title behavior remain unverified.

The focused commands below ran from the project root; they use the private
build and scratch directories. Choose a **new, nonexistent** pytest
`--basetemp` when repeating them, since pytest deletes a reused basetemp.

```powershell
$root = (Get-Location).Path
$work = Join-Path $root 'build\gpu-audit-20261030-7beb2474'
$env:TEMP = Join-Path $work 'scratch'; $env:TMP = $env:TEMP
$env:PYTHONDONTWRITEBYTECODE = '1'
cmake -S $root -B $work -G 'Visual Studio 17 2022' -A x64 "-DBRUTEFORCE_GEN_DIR=$root\tests\fixtures\generated"
cmake --build $work --config Release --parallel 4 --target bruteforce_gpu_audit_test bruteforce_frame_stats_test bruteforce_window_clip_test bruteforce_d3d11_test -- /verbosity:quiet
$env:BRUTEFORCE_TEST_GPU_AUDIT = Join-Path $work 'Release\bruteforce_gpu_audit_test.exe'
$env:BRUTEFORCE_TEST_D3D11 = Join-Path $work 'Release\bruteforce_d3d11_test.exe'
$env:BRUTEFORCE_TEST_D3D11_HARDWARE = '1'
$env:BRUTEFORCE_TEST_FRAME_STATS = Join-Path $work 'Release\bruteforce_frame_stats_test.exe'
$env:BRUTEFORCE_TEST_WINDOW_CLIP = Join-Path $work 'Release\bruteforce_window_clip_test.exe'
$private = Join-Path $work 'pytest-audit-final'
if (Test-Path $private) { throw "Refusing to reuse pytest basetemp: $private" }
python -m pytest -q -p no:cacheprovider --basetemp $private tests\test_gpu_audit.py tests\test_frame_stats.py tests\test_window_clip.py tests\test_d3d11.py::test_gpu_matches_cpu_reference
$private = Join-Path $work 'pytest-toolkit-metadata'
if (Test-Path $private) { throw "Refusing to reuse pytest basetemp: $private" }
python -m pytest -q -p no:cacheprovider --basetemp $private tests\test_build.py::test_generation_survives_runtime_only_toolkit_changes tests\test_build.py::test_generation_rejects_changed_recompiler_or_template tests\test_build.py::test_run_rejects_an_executable_built_against_another_toolkit
cmake -S (Join-Path $root '.deps\xboxrecomp\tests\nv2a_gpu_audit') -B (Join-Path $work 'upstream-audit') -G 'Visual Studio 17 2022' -A x64
cmake -S (Join-Path $root '.deps\xboxrecomp\tests\nv2a_ffp_backend') -B (Join-Path $work 'upstream-ffp') -G 'Visual Studio 17 2022' -A x64
cmake -S (Join-Path $root '.deps\xboxrecomp\tests\nv2a_raster_batch') -B (Join-Path $work 'upstream-raster') -G 'Visual Studio 17 2022' -A x64
foreach ($fixture in @('upstream-audit','upstream-ffp','upstream-raster')) {
    $build = Join-Path $work $fixture
    cmake --build $build --config Release --parallel 2 -- /verbosity:quiet
    ctest --test-dir $build -C Release --output-on-failure
}
python tools\toolkit.py --verify
```

The first pytest command reported **65 passed in 3.47 seconds**; the
toolkit-metadata command reported **3 passed in 0.24 seconds**. The CTest
runs reported **2/2**, **1/1** and **1/1** passed respectively.
`toolkit.py --verify` passed; an independent private-index reconstruction
applied all seven selected upstream commits and 25 local patches to the base
and produced the same tree.

### Unmatched retail GPU audit and vertex probe

On 2026-10-30, one isolated, audio-off retail diagnostic used generation
`20261030-135733-86f4d023`, the same framework tree, four raster threads,
the D3D11 hardware path, `RECOMP_PROGRAM_NEAR_ZERO=0`, GPU audit and
`RECOMP_GPU_VSH_VERIFY=100`. The framebuffer window was verified minimized;
the legacy timed menu script and its stationary-state detection are
heuristics. The run lasted 96.6 seconds and ended by console control; guest
threads were not cleanly joined. There were no scene screenshots or operator
labels, so the reached content and the physical display are unverified. The
diagnostic instrumentation and minimization make its frame rate unsuitable
for a performance comparison.

The last periodic audit was written before shutdown with one BEGIN active;
its 10,464 flips and other counts are a partial snapshot. It recorded
2,303,415 completed requests, including 174 line-list requests with 696
vertices, and 174 unsupported-primitive drops with those same vertex totals.
No point request was recorded in this snapshot; that is not evidence that
points are unused in other scenes. The executor excludes primitive types
below triangles, so the line requests are a concrete compatibility lead,
not proof that any affected pixels were visible. The snapshot had no table
or counter saturation, but 1,412,042 method values fell into the bounded
`METHOD_VALUE_OTHER` bucket.

For prioritization, the unhandled-path count for subchannel-0 cull enable
(`0x0308`) was 52,118, including 19,044 writes of `1`; front and back cull
face values were also written. The culling switch was off, and the mirrored
state and submitted geometry do not prove a visible effect. The higher
`0x0100` count includes NO_OPERATION/software-method traffic; nonzero values
can also trigger a software trap, so its count must not be interpreted as
an entirely ignored or visually defective feature. `0x1E74` was always
zero and `0x1E78` was zero except for one retained value in this snapshot;
their visual importance remains unknown. Match scenes before changing these
paths or enabling culling.

The last vertex-verification report showed 23,400 sampled GPU-program
batches and 383,560 vertices checked, with zero reported differences or odd
inputs; no per-vertex difference message appeared in the log. This compares
only every hundredth eligible batch before the last report and does not
establish clipping, culling, full-scene correctness or visible pixels.
Matched CPU, D3D11 and xemu captures and classified real movement frames
remain necessary; neither this audit nor flip counts close G4.

### Fresh v0.17 A1/E1 diagnostic

One audio-off, four-thread D3D11 run on generation
`20261111-002138-a9dbc18a` combined the per-attempt GPU audit, the camera
trace sampled every tenth builder call, stationary captures and two movement
capture windows. The legacy route reached the scripted world and completed
without a retry. Its scene detector is heuristic, the captures have no
operator labels, and no xemu capture was matched, so this is a diagnostic
inventory rather than a correctness or performance campaign.

The post-window audit is complete (`active_begin=0`) and covers 19,065 flips
at 640x480. It records 4,486,537 completed requests and 165,619,427 buffered
vertices: 4,482,659 requests used the GPU-program route, 483 used the CPU
program route, and 3,395 were dropped. Of the drops, 1,106 primitive-`0x2`
line requests contain 4,424 vertices and are classified as unsupported;
2,289 requests contain no vertices. Visibility remains unknown for all
4,483,142 non-dropped requests.

There are 161 distinct `method_unhandled` keys and 22
`method_mirror_only` keys in this cumulative route. The largest unhandled
counts are `0:0100` (654,434), `0:1E78` (120,258), `0:1E74` (120,257),
`0:0308` (112,951), and four 89,571-count keys (`0:0294`, `0:0314`,
`0:03B8`, `0:17C4`). As before, `0:0100` includes NO_OPERATION/software
traffic and cannot be ranked as an ignored visual feature. The largest
mirror-only counts are `0:1B0C` (382,607), `0:1B4C` (71,375), and
`0:1B8C` (66,621). The report has zero table events, counter saturations,
invalid methods, invalid unhandled keys and invalid mirror-only keys.
`METHOD_VALUE_OTHER` contains 3,818,366 bounded extra values; that is lost
value detail, not lost request or method counts.

The benchmark produced six CPU and 18 D3D11 guest-surface captures. The first
stationary-hold image from each route is 640x480; without resizing,
alignment or colour correction, 397 pixels (0.1292%) differ by more than
8/255 in any channel, the mean absolute difference is 0.3522 per channel,
and the maximum channel difference is 114. Their benchmark timing and static
content make this a useful candidate pair, but the pair is not frame-locked
or independently scene-reviewed. Movement captures differ in count and timing
and were not treated as matched frames.

## Presenter-source capture alignment

Framework patch 0027 adds a default-off Windows presenter diagnostic. It
copies each GDI or D3D11 CPU-upload input after the existing pixel conversion
and PVIDEO composition, before window scaling. A ledger records the
publication and candidate statistics flip IDs, submission route, API status,
format, overlay and timing. A separate verifier checks the completed ledger,
BMPs and the identity and rows of the same run's statistics file. Repeated or
skipped presentations remain separate events rather than being inferred from
filename order.

On MSVC/Windows, 17 synthetic presenter tests passed, including repeated and
skipped flips, RGB565 and AA conversion, overlays, corrupt or incomplete
output, collision protection, concurrent publication, WARP and hardware
shared-texture rejection, and capture-off project presentation fixtures. A
hidden-window D3D11 CPU-upload fixture also compared its capture with the
uploaded texture. The integrated D3D11, statistics, audit, clipping and
presentation suites passed 174 cases, and four framework CTests passed.
Hardware-mode tests do not themselves identify the adapter.

Two short, isolated, audio-off retail probes then used Release generation
`20261030-142754-81f8c6e6`, the D3D11 hardware renderer and guest-sized
readback, with no controller inputs and separate save roots. The framebuffer
window was verified minimized before the bounded close, which used `WM_CLOSE`
and did not cleanly join guest threads. Each run produced a completion marker
and passed the ledger/image/statistics verifier. The GDI route recorded 80
submissions: one successful link, 79 no-client submissions and one image.
The D3D11 CPU-upload route recorded eight submissions and images: one
successful link and seven occluded results. The successful submission in
each run was the first and may have occurred before minimization. Both links
identified their own run's second recorded flip; neither capture recorded a
PVIDEO overlay. The renderer logged a hardware D3D11 device but did not identify
the adapter. The scenes were not classified or matched, and SDL capture was
not tested. Private captures and logs remain local.

The verifier links a successful submission to a recorded flip; it does not
prove that a guest dump, statistics hash and composed input have the same
pixels, or that the image reached unobscured physical scanout. Pinned inputs,
missing or unknown statistics, failed/occluded API results and incomplete
captures are not accepted as aligned evidence. Direct shared-GPU capture is
explicitly rejected, and an independent guest writer can still race the
snapshot. The diagnostic synchronously writes every submission, can consume
several GiB per minute, and must not be used to measure performance. Real
scene review, window visibility and integration with the benchmark labels
remain open.

A separate host-buffer race was submitted upstream as
[#300](https://github.com/sp00nznet/xboxrecomp/pull/300), commit `e17123c`
against v0.16.0 base `f0f8a461496a4f23d9b0aeaa284b8d70ba7ab82b`.
The Windows presenter has two converted-frame buffers. Without ownership
synchronization, a window-thread copy from buffer 0 can overlap two flips:
the first publishes buffer 1 and the second reuses buffer 0. The submitted
change holds one SRW lock across conversion/publication and across the
snapshot copy. Its Windows Release CTest passed 1/1 and covers both formats,
presentation gates, 2x AA sampling, deterministic reader/writer exclusion
and concurrent whole-frame consistency.

The full-frame lock cost was checked synthetically on an AMD Ryzen 7 9800X3D
with MSVC 19.44, x64 Release optimization and one thread. No game generation
or runtime options were involved. Each operation performed 480 row copies to
publish a 640x480x32 frame and one whole-frame snapshot copy. Three
alternating baseline/locked pairs of 300 operations each ran in
A/B/A/B/A/B order. Baseline times were 0.035446, 0.035630 and 0.037276 ms per
operation; locked times were 0.035480, 0.035403 and 0.036693 ms. The ranges
overlap, so the result establishes no measurable uncontended regression, not
a speedup. It does not measure lock contention, gameplay, flips per second or
distinct world frames.

## GPU fence and presentation

**Observed:** `sub_00371CE0` waited for GPU progress during early bring-up.
`sub_00371AB0` submits a `BACK_END_WRITE_SEMAPHORE_RELEASE` method (`0x1D70`).
The graphics device global is at `0x0037DD88`; the device's `+0x2C` field was
observed as a submitted fence sequence and `+0x30` as a pointer to the
semaphore word.

**Mitigation:** The graphics-only
[entry hook](../src/recomp_manual.c) reads the device and semaphore
dynamically, validates the guest pointer, and registers the target before the
release is submitted. The target observed in one run is not hardcoded. A
changed target aborts because pending releases cannot safely be attributed to
an old versus new target. Do not simply mirror submitted fences as complete:
the executor could still be using the associated commands or vertex data.
[test_fence.py](../tests/test_fence.py) covers registration, invalid pointers,
and concurrent calls to the hook; it mocks the executor setter.

The experimental staged walker follows pushbuffer JUMPs and hardware
CALL/RETURN control flow. It uses PFIFO `CACHE1_DMA_SUBROUTINE` (`0x00324C`)
as the authoritative call state: the guest's software-method handler can
modify that register, including clearing its active bit before another CALL.
Invalid streams stop with diagnostics rather than pretending the GET pointer
reached PUT. [test_pushbuffer.py](../tests/test_pushbuffer.py) covers these
control-flow and error cases.

Nonzero subchannel-0 `NO_OPERATION` parameters can be forwarded as PGRAPH
software-method traps when `RECOMP_PGRAPH_IRQ=1` and the staged walker is
enabled. The host holds the GPU until the matching guest handler has
acknowledged and completed the trap. The observed interrupt is vector 3, with
miniport context `0x0037D508`; its fence event is at miniport `+0x1A4`, also
device `0x0037BD40 + 0x196C`. The title-specific hook validates this
relationship and registers only that event for shadowing. It does not enable
shadowing of arbitrary title events. [test_pgraph.py](../tests/test_pgraph.py)
and [test_fence.py](../tests/test_fence.py) cover trap ordering, interrupt
masking, event registration, and failure cases.

Unless a section says otherwise, the opt-in graphics path below uses the
framework's CPU pushbuffer rasterizer and Direct3D 11 presentation; the
D3D11 GPU path (`RECOMP_GPU=d3d11`) is described in the performance section.
Isolated runs of the verified build reached the
campaign tutorial and rendered a 3D environment. A scripted A press followed
by left-stick input visibly moved the character; injected Z and W window-key
events exercised the same keyboard-to-pad path. In another run, a later
left-stick input alone did not visibly change the captured frame. In a later
isolated run, presented-frame captures before and after a scripted right-stick
input showed the camera rotating around the character. Subsequent
left-stick input also changed the scene. The script runs relative to the first
USB report, while captures were timed from process launch; this is evidence of
scripted response, not a physical-device or end-to-end control validation.

An earlier title-menu region was torn before the presentation handoff fix;
afterward, one checked region matched a completed flip. Some later tutorial
captures were dark and lacked the HUD, while an earlier capture showed it;
see "Frame structure and the dark captures" below for the likely cause. In
one tutorial diagnostic the rasterizer reported approximately 3.7 flips per
second and 149 distinct unhandled GPU methods. These observations do not
establish overall rendering correctness; investigate unhandled methods rather
than treating draw counts as correctness.

### Audio integration and listening result

Audio is default-on. `RECOMP_AUDIO=0` and `--no-audio` are the explicit off
paths. The default `RECOMP_APU_DSP=fold` path uses the framework's stereo
all-mixbin fallback. `xemu` explicitly selects the experimental title GP/EP
path on the vendored xemu v0.8.139 DSP56300 C interpreter. Output remains
48 kHz stereo.

The framework-side integration is reproducible as patches 0030-0032 and
0034; the former 0033 frame-worker priority policy is retired on v0.18.
Patch 0030 adds optional external DSP hooks and records whether an unaliased
low physical translation named RAM or the contiguous window. Heap mirror
names remain self-describing; image and stack names retain low identities and
therefore use the record even when heap aliases are enabled.
Patch 0031 finalizes an external
DSP after the APU frame thread has joined. Patch 0032 lets independent cleanup
hooks run on window, firmware-return, and shutdown exits. Patch 0034 raises the queue
refill threshold from one half to three quarters while retaining the same
maximum. Xboxrecomp v0.17.0 includes former selected PR #264 commit
`eb7b1f5833205a24fcc0eda6eb4ed2df4f2bc2e3`, which supplies the 2,048-sample
SSL restart hold, and merged #261 and #286 are now base behavior. Open #266
remains unselected; closed #270 was not adopted. Their distinct failure
modes were not established in the title.

The DSP wrapper mirrors the GP/EP windows against shadow copies, resolves SGE
pages using mirror names or cached intent for unaliased low names, and writes
EP FIFO 0 to the stereo monitor block. A joinable worker pipelines the DSP stage beside the VP
frame thread. Teardown signals and joins that worker, frees both interpreters
and all shadows, and resets static queues and counters; a native fixture
completed six init/shutdown cycles without leaking process handles.

`HalReturnToFirmware` previously called `ExitProcess`, bypassing `atexit` and
leaving a stale RIFF header. The generic exit hook now performs full APU
shutdown first. A retail firmware-return capture closed at 1,618,944 frames
(33.73 seconds), and its RIFF size exactly matched the file. The simple
fold-down comparison also finalized exactly.

With the original four 512-sample XAudio2 buffers, an accurate-DSP menu probe
reported three underruns while the fold-down comparison reported none. Six
buffers removed those events in a short matched route, but one longer,
logging-heavy gameplay capture still saw one dry spell during a 44.9 ms host
pause. Eight buffers initially provided a 42.7 ms low-water mark and an
85.3 ms maximum queue. A fresh rebuilt-Accurate campaign then reproduced two
dry detections around a heavy ten-second diagnostic burst; a traced run
observed the queue fall from its 2,048-sample low-water mark to 1,024 samples
during a 33.6 ms submit gap. Periodic DSP cost/wait reports are now opt-in via
`RECOMP_APU_DSP_TRACE=1`, and patch 0034 raises the refill threshold to 3,072
samples (64.0 ms) without changing the 4,096-sample maximum.

The final rebuilt Accurate default reported `3072..4096` pacing. A 74.51-second
menu-transition probe, with host tracing and WAV capture active, reported
zero underruns, starvation events, or refused submissions; its 3,576,320
stereo frames had an exact RIFF length. Whole-capture analysis found nonzero
content in both channels, zero clipped samples, and no 32-frame, 256-frame, or
near-2,048 paired-hole candidates. Its last periodic host snapshot precedes
the watchdog close by about 0.23 seconds, so the analyzer conservatively
labels periodic coverage inconclusive even though no event line was logged.
The earlier 115-second transition probe and a separate 260-second
tutorial-world stress run with the prioritized worker likewise reported zero
for all three counters.

A subsequent capture of that then-default Accurate path extended the evidence
through 164.47 seconds and 7,894,528 stereo frames. It reached an interval
with exactly 421 draws per flip, matching the observed tutorial-world
signature, then accepted the fixed A and stick-input sequence through 158
seconds. A 38.5 ms submit gap reduced the queue to 1,536 samples without
draining it. All 163 periodic host snapshots and the complete event scan
reported zero starvation events, refused submissions, and underruns; the RIFF
length again matched the file exactly. Startup, cinematics/menu, tutorial, and
scripted-gameplay intervals were each non-silent in both channels, with zero
clipped samples and no 32-frame, 256-frame, or near-2,048 paired-hole
candidates. The analyzer labels host coverage conservatively because its last
periodic snapshot precedes watchdog shutdown, not because it found a host
event.

A private 155-second accurate-DSP WAV reached startup, campaign cinematics,
tutorial assets, and scripted tutorial input. Marked-interval analysis found
nonzero stereo content, no clipped samples, and no bounded 32- or 256-frame
zero-hole candidates in any interval. The capture remains private and one
earlier six-buffer run contained the dry event described above; it is evidence
for signal shape and category coverage, not the final queue setting.

The user subsequently reported that dialogue and gunfire in Accurate mode
sound crackly and mono while music sounds acceptable. This is negative human
listening evidence, not a diagnosis of the individual DSP instruction or
voice responsible. The saved launcher settings used D3D11, 4.5x rendering and
`RECOMP_APU_DSP=xemu`, so the report applies to the tested accurate path.

Objective follow-up did not find a host transport failure. The 164.47-second
accurate capture is valid 48 kHz, 16-bit stereo; left/right RMS is
approximately 1,522/1,554, whole-capture channel correlation is approximately
0.72, about 3.6% of frames have identical channels, and no large discontinuity
was found. Matched opening intervals nevertheless show much narrower Accurate
output than Simple: correlation is approximately 0.878 versus 0.156 at
5-10 seconds and 0.892 versus 0.210 at 10-15 seconds. Neither path shows
elevated discontinuities at 32- or 256-sample boundaries. The emulated EEPROM
advertises stereo (`XC_AUDIO=0`).

For Accurate, the observation is therefore healthy host delivery with an
audible mix defect; the specific GP/EP fault remains unidentified. The user
then reported that the recommended Simple build still sounded mono/centred
for dialogue and effects. That is a second failed human quality observation,
not evidence that the Accurate and Simple paths share one root cause.

The first follow-up traces did not reach gameplay. At 95 and 145 seconds they
showed only 2D-list voices in slots 69-99 with equal bin 0/1 gains, and all
six remaining routes set to `0xFFF`. A later framebuffer capture identified
the displayed scene as the main menu and Campaign Type screen. Those voices
were menu audio, so the initial conclusion that Brute Force did not exercise
3D/HRTF was invalid. Advertising Dolby Surround through a temporary EEPROM
diagnostic did not change that menu routing; the product still advertises
stereo (`XC_AUDIO=0`).

A corrected script selected Campaign, Quick Campaign, and skipped the campaign
movies with A presses at 20, 23, 28, 32, 37, 42, 47, 52, 57, and 62 seconds
and `down` at 36 seconds, measured from the first USB report. Generation
`20261030-142754-81f8c6e6` then rendered the world by approximately 87 seconds.
Actual world audio populated the 3D voice list in slots 25-31 and used HRTF
routes in bins 6-10.

That route exposed a generic VP defect. A mono source is duplicated for HRTF,
which produces distinct left/right samples, but the bin mixer selected the
filtered result with the original one-channel source width. Every route
therefore read HRTF channel zero. A synthetic filter emitting `+1` left and
`-1` right reproduced `+1/+1` before the fix and `+1/-1` afterward. Patch
0035 tracks the post-filter output width and selects two channels after HRTF.

Three matched 108-second Simple runs used the corrected Quick Campaign route
and fired while rotating. In the 92-97 second firing interval, fixed,
baseline, and fixed captures had left/right correlation
`0.415/0.542/0.422`; their side-to-mid RMS ratios were
`0.641/0.544/0.636`. The two clean fixed legs and the baseline reported zero
XAudio2 underruns, APU starvation events, refused submissions, clipped
samples, and bounded 32/256-frame hole candidates. One additional fixed
repeat reproduced the channel metrics but incurred nine host underruns during
a transient machine-load event; it was discarded and replaced rather than
mixed into the clean transport evidence. The analyzer still labels periodic
host coverage conservatively because the last one-second snapshot precedes
watchdog close.

The corrected A/B/A objectively confirms that patch 0035 restores differing
HRTF channels in the title's real gameplay route. It does not prove that the
result sounds correct, that all dialogue should be positional, or that the
user's full report is resolved. The user subsequently reported that the fixed
Simple path sounds improved but is not fully correct; no more specific
residual symptom was recorded before audio work was deferred. Simple remains
the default and recommended mode, but its listening gate is only partially
met. Accurate remains available as an explicitly labelled experimental
option. Launcher settings versions 1-3 migrate the old `xemu` default to
`fold`; a version-4 user choice of Accurate is retained. A five-second
bounded retail boot with
`RECOMP_APU_DSP` absent selected stereo fold-down. Six repeated Accurate DSP
init/shutdown cycles passed, the focused audio-analysis and launcher selection
passed 105 tests, and the integrated hardware-enabled selection passed 639
tests before patch 0035. Final patch validation rebuilt the Release
executable, passed the standalone `apu_vp` regression, reproduced framework
tree `25a2a713738b7aabb1c21ef6720765ff93ccffea`, passed 144 focused
audio/build/launcher tests, and passed 274 integrated tests with 365
hardware/platform cases skipped.

Default-on audio changed the old timed route: `down` selected `DEMOS` on the
title screen. The current diagnostic uses A presses at 20, 23, and 28 seconds
from the first USB report and reached campaign/tutorial loading. The
benchmark's previous 700-draw world threshold also exceeded this route's
observed 421 draws per frame; its evidence-based threshold is now 400.

## Window-clip investigation

The title submits `SET_WINDOW_CLIP_TYPE` and horizontal and vertical
window-clip methods that the original software executor counted as unhandled.
[Original-hardware observations](https://github.com/xemu-project/xemu/issues/907)
report that writing one rectangle component updates that component in the
following slots as well. The pinned xemu
[shader implementation](https://github.com/xemu-project/xemu/blob/dc10b4cea96e403d30c17ed53551fdaf023bc17f/hw/xbox/nv2a/pgraph/glsl/psh.c),
[register masks](https://github.com/xemu-project/xemu/blob/dc10b4cea96e403d30c17ed53551fdaf023bc17f/hw/xbox/nv2a/nv2a_regs.h),
and [AA scaling](https://github.com/xemu-project/xemu/blob/dc10b4cea96e403d30c17ed53551fdaf023bc17f/hw/xbox/nv2a/pgraph/pgraph.h)
describe eight inclusive or exclusive rectangles, 12-bit coordinate fields,
inclusive endpoints, and anti-aliasing scaling. These observations informed an opt-in
software implementation in
[0009-experimental-window-clipping.patch](../patches/xboxrecomp/0009-experimental-window-clipping.patch).

The [native fixture](../tests/window_clip_test.c) checks propagation, rectangle
unions, coordinate masks and edges, scaled pixels, swizzled targets, parallel
workers, both software draw paths, and clipping before depth writes. It also
checks that default-off behavior is
unchanged and that an unsupported hardware backend or invalid setting stops
explicitly. The initial register state is not established by those tests: the
experimental implementation defers clipping until both axes have been written.

The downstream Vulkan backend now advertises the same window-clip capability
and supplies one fragment uniform to its base and extended pixel shaders.
Validation-enabled fixtures on NVIDIA GeForce RTX 5070 (Vulkan 1.4.357,
driver `0x9B460000`) and AMD Radeon integrated graphics (Vulkan 1.4.315,
driver `0x00800161`) pass inclusive unions, exclusive inversion,
incomplete-axis passthrough, doubled-AA inclusive bounds, unaffected clears,
discarded depth writes, CPU-transformed extended draws and gathered GPU-VSH
draws. These are exact 4x4 synthetic pixels with no game data. They establish
cross-vendor backend semantics, not the NV2A reset state or retail visual
equivalence; the option remains default-off.
In sequential isolated runs with refreshed presented-frame captures, both the
enabled and disabled settings reached the tutorial, responded to scripted
input, and displayed the HUD help screen. Both also produced dark captures
without the HUD. The captures were not synchronized to the same game state, so
they do not establish that clipping fixes those symptoms or that every visual
detail matches. Reported ten-second flip rates in the tutorial portion were
approximately 3.7–5.3 per second with clipping and 3.7–4.7 without it; these
are not measurements of distinct world frames. Both runs ended at the
145-second watchdog rather than completing the tutorial. The option remains
off by default and is not a substitute for comparison with original hardware.

## Face-culling investigation

The title also submits `SET_CULL_FACE_ENABLE`, `SET_CULL_FACE`, and
`SET_FRONT_FACE`; the software rasterizer previously drew both windings.
An isolated early run recorded a back-face selection (`0x405`) and a
counterclockwise front-face selection (`0x901`), while a later tutorial
report recorded culling enabled. Aggregate last values do not prove the
per-draw state. The pinned xemu
[method definitions](https://github.com/xemu-project/xemu/blob/dc10b4cea96e403d30c17ed53551fdaf023bc17f/hw/xbox/nv2a/nv2a_regs.h)
and [renderer state handling](https://github.com/xemu-project/xemu/blob/dc10b4cea96e403d30c17ed53551fdaf023bc17f/hw/xbox/nv2a/pgraph/gl/draw.c)
informed an opt-in implementation in
[0010-experimental-face-culling.patch](../patches/xboxrecomp/0010-experimental-face-culling.patch).
It handles front, back, and both faces, adjusts triangle-strip winding, and
defers culling until both face modes have been programmed. The
[native fixture](../tests/window_clip_test.c) exercises both draw paths,
primitive types, swizzled targets, near clipping, depth, and interaction with
window clipping.

Sequential isolated tutorial probes using the same build reached a 3D scene
with culling both on and off and responded to scripted input. The enabled run
reported approximately 4.0 million culled triangles by its last periodic
report. The tutorial portions reported roughly 3.5–6.4 flips per second with
culling and 3.1–5.3 without it; the camera and game state diverged, so these
are neither a controlled performance comparison nor distinct world-frame
measurements. HUD visibility also varied between the sampled frames. Both
runs ended at the 145-second watchdog, not tutorial completion. Culling stays
off by default; its reset state and in-game fidelity require independent
hardware comparison.

A separate 260-second run with clipping and culling disabled showed further
scripted movement and a visible HUD in later captures. The character was near
terrain in the final captures; no tutorial completion or transition was
observed before the watchdog expired. Selected tutorial intervals reported
about 2.7–7.9 flips per second, not distinct moving-world frames. These
observations do not establish that the tutorial is playable or that its
rendering is correct.

A subsequent 360-second isolated run used live scripted input to steer around
terrain. Presented captures showed the character moving and the camera
rotating, but did not show a tutorial completion or transition before the
watchdog. During a roughly 23-second interval without scripted input, repeated
window captures showed the health bar appearing and disappearing. Separately,
captures of a stationary view showed a dark image without the HUD and a
brighter image with it. This narrows the reproduction beyond comparisons of
different camera positions, but does not establish whether the title's timing,
the selected frame, or an unimplemented rendering feature is responsible.
Both experiments remained disabled.

### User-reported HUD and glow correlation

On 2026-10-30, the user supplied live-window screenshots of nearly the
same view: one is darker with no HUD, while the other is brighter with the
HUD visible. They report that moving the mouse while the window is active
can make the HUD and glow disappear together. The screenshots differ in
window size and focus and are not frame-locked. The earlier explanation for
arbitrary report-time dumps does not by itself explain these live-window
images; neither the mouse input nor HUD is established as the cause.

The existing near-plane investigation below offers one possible mechanism.
A new synthetic hardware-D3D11 fixture draws a scene, an additive glow
quad, and a HUD-like quad, followed by positive- and negative-depth
controls. With the legacy programmable plane, a positive `c[59].z` clips the
zero-depth glow and HUD quads, while a negative value lets both through.
With `RECOMP_PROGRAM_NEAR_ZERO=1`, they remain visible at
both offsets; positive-depth geometry remains visible and the negative-depth
control is clipped. The fixture passes with GPU and CPU-transformed vertex
programs on hardware D3D11. It does not replay the title's HUD, blur or
input, and does not prove that the reported gameplay frames use those
particular clip values or that either image matches original hardware.

After the user confirmed that the UI still flickered and the visible-UI
state bloomed at 1440p, framework patch 0029 added a separate HUD-safe mode.
It selects screen zero for ordinary and alpha-blended programmable draws,
but selects at least a small positive near plane for additive blends whose
destination factor is `ONE`. The title has emitted both `ONE/ONE` and
`SRC_ALPHA/ONE` blends. This clips zero-depth additive geometry without
discarding positive-depth additive geometry. Legacy and full screen-zero
modes remain available.

The launcher now defaults to HUD-safe mode and migrates version-1 settings
that retained the old inherited default. CPU and WARP D3D11 fixtures cover
positive and negative `c[59].z` offsets, GPU and CPU vertex transformation,
unblended and alpha-blended HUD-like geometry, zero-depth additive glow, and
positive-depth additive geometry. In those fixtures the HUD remains present
and the additive glow remains absent. This is a targeted title workaround,
not proof of original-hardware behavior or a reviewed retail result. The
separate packed depth/stencil alias remains opt-in and unavailable with
scaled rendering.

For GPU-executed vertex programs, the frame trace used by these earlier
investigations could print `s_xf` vertices left by an earlier CPU-transformed
batch. Patch 0044 now suppresses those stale vertices and labels GPU triangle
counts as pre-clip submissions. Its pixel count still does not measure GPU
fragments, and the trace does not prove post-clip output or visibility.

## Programmable near-plane investigation

In one stationary tutorial trace, two post-processing or HUD-related draws
reported zero triangles and pixels; another trace reported 2 and 48 triangles
for corresponding draws. A separate stationary run with the existing
`RECOMP_CLIP_NEAR_Z=0` diagnostic switch retained the health-bar region in
all 533 sampled window captures over roughly 60 seconds. Those captures were
repeated window samples, not 533 distinct world frames; selected tutorial
intervals were roughly 3.2–3.9 flips per second. The trace request followed a
sampled image but the trace starts at a later flip increment, so the image and
traced draws are not proven to represent the same frame. Disabling near-depth
clipping altogether can admit geometry between the camera and the near plane.

The CPU renderer's legacy programmable path uses vertex constant `c[59].z`
as the screen-space near boundary. The pinned xemu
[programmable vertex output conversion](https://github.com/xemu-project/xemu/blob/dc10b4cea96e403d30c17ed53551fdaf023bc17f/hw/xbox/nv2a/pgraph/glsl/vsh-prog.c)
instead normalizes screen-space Z by a format-dependent positive zeta maximum
before converting to GL clip space. Its
[uniform setup](https://github.com/xemu-project/xemu/blob/dc10b4cea96e403d30c17ed53551fdaf023bc17f/hw/xbox/nv2a/pgraph/glsl/common.c)
also supplies the guest Z-clip minimum and maximum separately. For positive W,
the programmable vertex conversion implies a screen-space zero near boundary,
independent of `c[59].z`. Xemu's
[pixel shader generation](https://github.com/xemu-project/xemu/blob/dc10b4cea96e403d30c17ed53551fdaf023bc17f/hw/xbox/nv2a/pgraph/glsl/psh.c)
also clips or clamps fragments against the guest Z-clip bounds, depending on
depth-clip state. This experiment does not add that behavior or a far plane.
Neither implementation has been established as equivalent to original
hardware in all viewport and depth modes.

For the two post-processing draws in both earlier traced intervals, the
preceding method writes specified a guest Z-clip minimum of 0, maximum of
16,777,215, and Z-min/max control of `0x00000001`; the first reported vertices
had screen Z 0 and W 240 and 120, respectively. Xemu interprets that control's
Z-clamp field as culling rather than clamping. This supports investigating
the zero boundary for those draws, but is not a hardware comparison or a
general depth rule.

The opt-in
[programmable near-plane experiment](../patches/xboxrecomp/0011-experimental-program-near-plane.patch)
tests that boundary while retaining the eye and near-depth planes and leaving
the default and fixed-function paths unchanged. Its
[native fixture](../tests/window_clip_test.c) covers nonzero viewport offset,
zero, positive, negative, and crossing depths, negative and crossing W, depth
writes, strips, AA, and interactions with the other software experiments.
This tests the proposed behavior, not hardware correctness.

Two sequential isolated runs of generation `20261029-170900-76fb2a5f` used
the same scripted inputs, 12 raster threads, and no window clipping or face
culling. During a nominally stationary 60-second interval, a red-pixel
classifier over the health-bar region found it in 103 of 591 window captures
with the legacy plane and 597 of 597 with screen-zero clipping. The captures
were sampled approximately every 0.1 seconds and can repeat a frame. They are
not a distinct-frame count; the runs are not frame-synchronized or a comparison
with original hardware.

In the legacy run's traced programmable draws, `c[59].z` was `0.0501511`,
while the first three vertices of the 320-by-240 and 160-by-120 passes had
screen Z 0 and positive W 240 and 120, respectively. The legacy near-plane
equation therefore rejected those first triangles; the draws reported zero
triangles. In the experimental run, corresponding draws used selected near Z
0 despite `c[59].z = 0.208894`, and reported 2 and 48 triangles. Each trace
was requested after a sampled image but began at a later flip increment, so it
is not proven to be the exact frame that produced the triggering image.

After the stationary interval, the scripted stick inputs changed the camera
and character position in both runs, and the tutorial HUD-help panel appeared.
Neither run showed tutorial completion or a transition before the
210-second watchdog. Selected experimental tutorial reports were roughly
2.7–4.1 flips per second, not distinct moving-world FPS or a controlled speed
comparison. Physical input, audio, general HUD and lighting correctness, and
the tutorial performance gate remain unverified.

An extended isolated run with screen-zero clipping and scripted live input
showed help panels, movement, and an objective screen, but did not show a
tutorial exit before its 480-second watchdog. Presented captures at about
180 and 190 seconds after launch were entirely black; the scene returned in
the 200-second capture. This experiment therefore does not establish general
HUD or scene correctness.

## Software rasterizer performance

In sequential isolated stationary tutorial probes of generation
`20261029-170900-76fb2a5f`, with screen-zero clipping enabled, the final six
ten-second reports were 3.37–3.59 flips per second with 12 raster threads
and 2.07–2.29 with four threads. These are flip reports during a stationary
scene, not distinct moving-world FPS or proof of playability.

A separate native instruction-pointer sample collected 3,600 observations
across 12 CPU-active threads, including 2,266 waits. It also observed
`sample_tex` 296 times, `nv2a_rc_eval` 180 times, `read_rgb` 119 times,
`nv2a_rc_unpack` 107 times, `xf_rows` 103 times, and `nv2a_vsh_run` 58
times. The guest PFB flush polling function at `0x00372180` appeared 210
times. Sampling overhead and waits make these counts unsuitable as precise
CPU-time attribution. The flush acknowledgement observes flip holds and
PGRAPH state; skipping or prematurely clearing the handshake would not be a
valid optimization.

The color-unpack and texture-sampling optimizations in
[0012](../patches/xboxrecomp/0012-vectorize-color-unpack.patch) and
[0013](../patches/xboxrecomp/0013-optimize-texture-sampling.patch) were
compared in three sequential isolated runs: optimized, baseline, optimized.
Both builds used the generated C from `20261029-175500-dfadbdd9`; the baseline
was independently built against the pre-0012 framework tree
`ee115ae11bda5681fe95ffcf50961c25897f14d1`, with the game executable's
fingerprint verified. Each run used 12 raster threads, a 640-by-480 presented
frame with vsync, experimental screen-zero clipping, and disabled window
clipping and face culling. Captures around 150 seconds showed the same
stationary tutorial location, but are not frame-synchronized comparisons.

The final six ten-second flip reports averaged 4.005, 3.520, and 3.990 per
second, respectively. The optimized averages were about 13–14% higher than
the single baseline run, but this limited comparison does not separate the
two patches or establish a general speedup. All three runs ended at a
165-second watchdog, not tutorial completion. They remain far below the
moving-world playability gate, and flip rates are not distinct world-frame FPS.

## Hardware-renderer evaluation

The pinned [Blood Wake D3D11 renderer](https://github.com/minimalice92/bloodwake-recomp/blob/e631edddfe56d22344e9f696923aeb6d78a9e7ba/src/gpu/bw_d3d11.c)
and shader generators compile against this project's framework headers, but
the renderer has additional title-specific and extended-runtime dependencies.
In an isolated synthetic D3D11 experiment on an NVIDIA GeForce RTX 5070,
generated combiner shaders matched the framework CPU evaluator for modulation
and a two-input final combiner; an alpha-test discard also passed. A generated
vertex shader's position and diffuse output for a synthetic screen-space
epilogue also matched the CPU interpreter after GPU readback. These few cases
do not establish full shader parity, title compatibility, or rendering
performance.

At the time of this evaluation, the base backend interface did not pass all
four texture stages and register-combiner state. The later extended interface
does; see [RENDERING.md](./RENDERING.md#command-execution-and-backend-contract).
The executor still writes semaphore releases directly to guest memory. An
asynchronous hardware backend must explicitly complete and read back relevant
GPU work before guest-visible memory, fence releases, software-method traps,
or frame snapshots can rely on it. General GPU completion ordering remains
open: a compiled shader or a swap-chain present alone is not that guarantee.
Scaling, widescreen HUD placement, and changed frame timing require additional
title-specific work.

The guest-memory statistics patch accounts for the title's guest allocations
rather than the host's available memory. Two observed x87 function entries,
`0x002F04DC` and `0x002F04E3`, are recorded in the seed list. Both were
needed during tutorial-resource bring-up. [test_memory_stats.py](../tests/test_memory_stats.py)
exercises retail, devkit, extended-map, and retained-memory configurations.

## XPP callbacks and interrupt masking

- An indirect call at `0x0037F1CA` reached the XPP callback at `0x0037EE7C`.
  The target begins with a function prologue but was missed by automatic
  discovery in mixed code/data. It is an observed seed in
  [retail-seeds.json](../fingerprints/retail-seeds.json), not a silent stub.
- The observed `sub_00384F99` sequence has `CLI` at `0x00384FA5`, three
  loads, `STI` at `0x00384FB6`, and the pure register move `mov esi,eax` at
  `0x00384FB7`. Its caller was traced through `sub_003855B3`.
- The title-specific handler models only this pair when `RECOMP_USB` is set,
  strict IRQ safe points are enabled without forced ungated delivery, the
  current thread owns the dispatch gate, and IRQL is DISPATCH level 2 or
  device level 16. A diagnostic actually encountered the sequence at IRQL 2.
  The handler updates EFLAGS.IF and checks pair state; unexpected contexts
  abort. It is not general `CLI`/`STI` or `POPFD` emulation.
- [build.py](../tools/build.py) validates the generated loads and the
  post-`STI` register move on generation/build/run. The strict gate defers
  IRQ delivery through this validated region and its relevant STI shadow.
  [test_interrupt.py](../tests/test_interrupt.py) covers permitted levels,
  deferred IRQs, and unsupported contexts.

## USB, saves, and diagnostics

USB is opt-in. Isolated Release diagnostics reported six setup requests and
thousands of periodic reports. Scripted inputs navigated the menus and moved
the character in the tutorial. A separate run injected keyboard messages into
the game window with `RECOMP_KEYBOARD=1`. Physical input devices and broader
playability remain unverified. [test_usb.py](../tests/test_usb.py) exercises
enumeration and worker lifecycle using synthetic fixtures.

The patched `xbox_OhciInit()` returns 1 for active, 0 for disabled, and -1
for failure. Shutdown requires guest threads that may access USB MMIO to stop
first; on shutdown failure, guest mappings and the MMIO handler must remain
available. Because the host cannot safely join arbitrary guest workers, it
terminates the process if guest entry returns with USB active. Clean in-process
restart is not supported. See [main.c](../src/main.c) and the
[OHCI patch](../patches/xboxrecomp/0006-harden-usb-lifecycle.patch).

`BRUTEFORCE_SAVE_ROOT` controls partition-image placement and sets
`RECOMP_SAVE_DIR` only if that variable is unset. Set both to the same fresh,
existing short directory for isolated diagnostics. Unicode paths were
verified on disk, but the upstream kernel logger can truncate non-ASCII path
text. `RECOMP_WATCHDOG_SECS` is a fixed timeout; exit code 3 does not by itself
prove a hang. Successful read-byte traces are opt-in and may contain game
data; failed reads remain logged by default.

## Performance plan: Phase 0 and the first GPU-path results

All runs below used generation `20261029-175500-dfadbdd9`, isolated saves,
12 raster threads, the experimental screen-zero near plane, and the
[benchmark harness](../tools/bench.py). Runs alternated between variants
(A/B/A...). Figures marked "rendered" count flips that each carried a full
draw set; "distinct" counts flips whose picture changed (frame statistics,
patch 0014). Profiles, censuses, captures and logs stay under
`analysis/bench/`.

### Scenes

**Observed:** the menu script reaches the tutorial's 3D world about 64 s
after the first flip on every renderer. The world then shows a fixed-camera
view. On the CPU path every flip in that view is a full re-render (about
1,600 draws and 132,000 program vertices) whose picture is byte-identical to
the previous one, so its distinct-frame rate is 0 by construction. The
harness therefore measures this "stationary hold" as rendered frames per
second over 120 frames.

**Observed:** the hold lasted at least 382 frames in one CPU run and about
360 in another, where the view then changed about 100 s after the world
appeared. **Hypothesis:** its length is a frame count, not a time, so faster
renderers see it end sooner; the harness defines scenes by frames and
content, not by wall-clock windows. In other runs the hold did not end on
its own within 200 s, so the movement scene starts its scripted live input
once the hold has been measured. Help panels pause the game until A is
pressed; the harness presses A when the picture stays unchanged for 8 flips
during movement.

**Observed:** one benchmark boot hung during loading, before the menus,
with the guest calling `KeDelayExecutionThread` millions of times and no USB
interrupts posted. The same build passed that point in every other run. The
harness detects a stall (no flip for 60 s) and retries the run once,
recording the retry.

### Feature census (CPU path, whole run, 3,219 flips)

- Every draw took the vertex-program path, including the HUD; no program
  wrote constants.
- Stencil test enabled in about 12% of draws (ALWAYS with REPLACE and
  increment operations). The CPU rasterizer ignores stencil state.
- Render to texture: 640×480, 320×240 and 160×120 colour surfaces are each
  sampled as textures (517 draws each in this run), and a 512×512 depth-only
  pass precedes part of the scene.
- Stage modes 2D, 3D-projective, cube map and pass-through only; no bump-env
  or dot-product modes.
- No anti-aliasing; one 640×480 A8R8G8B8 + Z24S8 main surface; DXT textures
  dominate; 149 distinct unhandled methods (top: `NO_OPERATION`, other-stage
  input, dot-RGB mapping, cull enable, lighting and specular controls,
  window clip).

### Frame structure and the dark captures

A traced tutorial frame drew 298 scene batches into the back buffer
(`0x002B0000` in that run), a 512×512 depth-only pass, 597 more scene
batches into the back buffer, a 320×240 and then a 160×120 downsample of the
back buffer, and finally 102 batches of glow composite and HUD into the back
buffer before the flip presented it. Front and back buffers alternated with
`PCRTC_START`. **Supported hypothesis:** the earlier dark captures without
the HUD were report-time `RECOMP_FB_DUMP` captures, taken at an arbitrary
point mid-frame, before the composite and HUD. The presenter and the
flip-time frame hashes read the frame at `FLIP_STALL`, after both. Report
dumps from movement runs alternate between finished frames and such dark
frames (UPSTREAM item 21).

### Profiles

Stationary hold, CPU path (60 s window): the game thread spent 82% of its
samples in the guest PFB flush poll `sub_00372180` and 11% in kernel waits.
The NV2A thread was 93% busy: `nv2a_vsh_run` 34%, combiner evaluation,
texture sampling and spans about 40%. Raster workers were about 32% busy
each. The poll does not wait for a slow acknowledgement (the walker clears
the flush bit between commands); D3D waits there for ring space, which only
returns as the NV2A thread executes the commands.

GPU path, movement (one run): the game thread still spent 57% in the flush
poll and 30% in `NtQueryVirtualMemory` (5% on the CPU path; caller not yet
identified). The NV2A thread was 77% busy. Its largest costs were
synchronous visibility-test reads, CPU texture decoding for uploads
(`sample_tex`, 16%), full texture hashing (`get_texture`, 12.5%) and
`getenv` in per-draw code (`strchr`, 4.5%). The title read 200–600
visibility reports per frame, and waiting for them took 1.5–3.9 s per 10 s
of NV2A-thread time.

### Visibility tests with a registered back end

**Observed:** with the first D3D11 back end, the world was not drawn: frames
carried about 8,000 program vertices instead of about 130,000, and only the
HUD and the clear colour appeared. The executor answers visibility tests
(`GET_REPORT`) with pixel counts only the CPU rasterizer accumulates, so the
title saw every test as hidden and culled its geometry. Patch 0016 lets a
back end count them; the D3D11 back end uses occlusion queries, and the
world is then submitted and drawn. The null probe reports every test as
visible, so it draws more than the real path (about 2,040 draws per flip
against 1,610). An earlier asynchronous variant (patch 0018, `RECOMP_GPU_ZPASS=async`)
lost its WARP device at the second poll. The fixture had allowed two threads
to use a single-threaded D3D device concurrently; that API violation was a
plausible contributor, but its effect was not isolated from query-lifetime
changes. The current implementation polls on the device-owning thread,
retires in-flight queries safely, orders each report with an event query, and
surfaces query failures. It passes synthetic WARP and hardware fixtures and
was exercised in the campaign below; asynchronous mode remains opt-in.

### Stationary comparison (13 runs, alternating)

| Variant | Runs | Rendered fps (mean, range) | 1% low | Game thread waiting on GPU | NV2A thread busy |
| --- | --- | --- | --- | --- | --- |
| CPU rasterizer | 3 | 3.20 (2.82–3.58) | 2.52–3.44 | 88.5–93.1% | 92.5–93.0% |
| D3D11, vertex programs on CPU | 3 | 7.46 (7.41–7.53) | 6.81–7.00 | 87.9–88.0% | 92.4–92.7% |
| D3D11, vertex programs on GPU | 3 | 30.41 (30.25–30.64) | 22.81–24.53 | 53.4–54.8% | 80.2–82.9% |
| Null back end | 2 | 4.27 (4.24–4.30) | 3.93–4.18 | 87.8–88.4% | 95.0–95.2% |
| Null, transformed batches dropped | 2 | 32.77 (30.18–35.35) | 15.79–27.58 | 12.7–13.6% | 59.2–60.0% |

All stationary distinct-frame rates were 0, as the hold's picture does not
change. The null rows are not directly comparable: without pictures the hold
is found from the vertex-constant signature, their world was detected at
about 36 s in a different, heavier scene, and their visibility tests read
everything visible. They do show that, with CPU rasterisation removed but
vertex programs still interpreted on the CPU, the rate stays near 4, and
that the walk and the title alone reach about 30–35.

**Hypothesis, not yet established:** the title's native rate is 30 Hz. The
GPU path and the walk-only probe both settle near 30 frames per second in
the hold; the swap interval has not yet been read (flip pacing is off in
these runs).

### Movement (one run each, not yet A/B/A)

The CPU path rendered 12.1 flips per second with 2.96 distinct frames per
second during the scripted route (help panels paused part of it). The GPU
path, with vertex programs on the GPU and synchronous visibility reads,
rendered 63.3 flips per second with 20.8 distinct frames per second (1% low
18.2) and 57.5% game-thread waiting. Neither run is a G2 measurement yet.

### GPU offload milestone (2026-10-29)

The combined campaign (local summary:
`analysis/bench/gpu-offload-20261029-fixed/summary.json`) used generation
`20261029-175500-dfadbdd9`, framework tree
`ec3fa862999fa1f2bd58d5eaffbaee04d7baf68d`, 12 raster threads, scripted
movement with a stationary hold, flip captures, profiles, and three
alternating runs per variant. Both use `RECOMP_GPU=d3d11` with GPU vertex
programs. The baseline uses `RECOMP_GPU_ZPASS=sync` and
`RECOMP_GPU_TEX_DECODE=0`; the candidate uses `RECOMP_GPU_ZPASS=async` and
`RECOMP_GPU_TEX_DECODE=1`. The D3D11 hardware device was selected by default;
the specific adapter was not established. Both variants use direct BC and
linear texture uploads; the toggle changes compute decoding of the other
eligible formats.

| Metric | Baseline mean (range) | Candidate mean (range) |
| --- | --- | --- |
| Stationary rendered fps | 32.60 (31.72–34.12) | 45.06 (40.91–50.28) |
| Movement pixel-change fps (not world fps) | 25.15 (24.83–25.59) | 35.23 (32.84–39.82) |
| Movement pixel-change 1% low fps (not world fps) | 21.46 (20.54–22.25) | 32.98 (31.04–36.00) |
| Game-thread GPU wait, sampled | 33.54% (33.30–33.77%) | 24.72% (22.30–29.54%) |

The stationary hold has zero distinct frames. A later audit of each movement
window found that 58.855–60.197% of its flips matched the exact hash of a
solid-black 640×480 four-byte image with alpha zero. The percentages count
flips, not elapsed time. The pixel-change rate therefore does not measure
visible world throughput; transitions to and from black and HUD changes can
also count as changes. Texture decoding and asynchronous reports were changed
together; the campaign does not attribute their individual contributions.
One candidate boot stalled after 12 flips and its retry
completed, producing the highest candidate rate. The failed attempt is not
included in the means. This is not a playability or native-rate claim.

Including those black-frame intervals, the game thread spent 51.8% of samples
in `NtQueryVirtualMemory` in the first baseline run and 60.2% in the first
candidate run; texture hashing
accounted for 6.7% and 7.2% of NV2A-thread samples respectively. The
candidate log records GPU compute and direct BC texture uploads and
asynchronous report writes. These are sample and event counts, not a
wall-clock breakdown.

### Rendering equivalence (G4)

On synthetic WARP fixtures the GPU path matches the CPU rasterizer within
2/255 except for pixels whose centre lies exactly on a triangle edge (the
CPU rasterizer includes both sides; D3D's top-left rule does not). This
holds with the vertex program interpreted on the CPU and run on the GPU,
with combiners, a swizzled texture, depth testing, blending, render to
texture without readback, a texture rewritten at the same address and a
visibility count. In the title, by eye, the GPU path draws the world, HUD,
glow and shadows; some frames show a very bright stone statue that has not
been compared with the CPU path.

**Observed:** flip-time captures of the same stationary tutorial panel from
`phase0-stationary/run01-cpu` and `run02-d3d11-cpuvsh` (generation
`20261029-175500-dfadbdd9`, framework tree
`7bce785a6d21f4e22df8a4a5d79353b42afa793e`) differ by more than 8/255 in
66,470 of 307,200 pixels (21.64%). The panel broadly aligns, but large
background areas are darker or nearly black on D3D11, with additional UI
and geometry differences. Stencil, depth, sampling, and edge rules are
possible contributors, not established explanations. G4 is not met.

The new GPU-vertex flip captures match the tutorial panel much more closely:
against that earlier CPU image, the first new baseline differs in 581 pixels
(0.19%) and the first candidate in 1,612 pixels (0.52%) by more than 8/255.
The two new GPU images differ in 285 pixels (0.09%). These are
content-matched stationary captures, not proven frame-locked, and the CPU
image uses the older framework tree. Remaining differences, including a
concentration near the left background, are unexplained. The cause of the
older CPU-vertex image's larger dark regions is also unverified.

The prior GPU-vertex runs did not actually save the requested flip captures:
the harness could open and close its capture flag while processing an
already-buffered batch of frame records. The unsuffixed `capture/hold` file
is a report-time title-screen image, not a tutorial flip. The harness now
waits for two numbered flip images and lets capture settle before timing the
stationary hold. Comparisons must use those numbered images.

The movement campaign also logged repeated failed decodes of texture format
`0x2E` (`LIN_D24S8`) on both the synchronous/CPU-texture and
asynchronous/GPU-texture variants. The reference CPU sampler lacks that
format as well. In a separate null-backend run, the same address
`0x81754080` was recorded as a 512x512 depth surface. This supports
investigating an alias, but separate runs and an address match do not prove
the complete layout, sampling semantics, or effect on the image.

The null surface-guard diagnostic reached the stationary hold and movement,
then aborted with `Invalid GPU semaphore guest address 0x80001000`. Its
recorded colour range `0x80000000..0x800FFFFF` covered that page, and the
semaphore pointer check treats protected pages as inaccessible. The report
cannot establish whether all guest surface readers have been found. The
optional `BRUTEFORCE_SURFACE_GUARD_EXCLUDE_PAGE` now leaves one explicitly
reported page unprotected for a follow-up diagnostic; that page, kernel-mode
accesses, and later accesses to an already-unprotected page remain blind
spots. Do not remove per-flip readback on this evidence.

A follow-up run with only page `0x80001000` excluded completed both the
stationary hold and the 40-second movement window. The last periodic report
recorded 1,871,291 faults and seven non-NV2A-thread reads at an unsymbolized
site, with first address `0x817F0740` inside the guard's estimated
`0x81754080` depth range. Resolving the recorded address using the same
executable's image base from a separate isolated process and its local PDB
(`0x7FF742490000`, giving RVA `0x221242C` for the recorded RIP) points to
`ohci_do_td`'s USB rumble-report read
(`src/usb/ohci.c:674` in the framework). The original process's image base
was not saved, so this identification is provisional. The guard estimates
depth extent from the colour size, and the null backend never writes
rendered depth; the read is not proof of a guest consumer of GPU depth.
Future guard reports include a module-relative offset when symbol lookup
fails. The run's constant-signature rate is a diagnostic only, not a visual
FPS result.

#### Surface-read consumer inventory (static plus 2026-10-29 guard evidence)

The completed exclusion run used retail generation
`20261029-175500-dfadbdd9`, toolkit tree
`3472bac8e33c1758c801fb1ca65a346a170ad8e5`, the null back end, 12 raster
threads and the scripted stationary-plus-movement route. Its report covered
seven exact colour/depth ranges, dropped no sites and excluded page
`0x80001000`. The raw report records:

- 1,817,197 colour reads on the NV2A thread across four sites;
- one colour read from another thread at `0x8000078C`, still unsymbolized;
- seven depth-range reads from another thread at `0x817F0740`, provisionally
  resolved to `ohci_do_td` as described above; and
- 54,086 colour writes from other threads across 350 sites.

The large NV2A-thread read class is consistent with the framework's
flip-publication, dump and statistics flow, but the old report lacks resolved
symbols, so that classification is a source-backed interpretation rather than
a recovered call stack. The other-thread writes prove that CPU activity
touches programmed colour ranges in this run; they do not establish whether
every range retained render-target ownership at each write. The single
other-thread colour read is not explained by the USB attribution and remains
a possible title or framework consumer.

Static inspection identifies the current mandatory framework consumers.
After a D3D11 flip the back end publishes any eligible shared GPU texture,
then still stages the completed colour surface into guest memory. The
executor copies those guest pixels into the window snapshot. CPU-upload/GDI
presentation, pinned frames, PVIDEO composition, executor flip dumps, frame
statistics, window BMP dumps and presenter-source capture consume that CPU
path. PVIDEO also snapshots a separate guest YUY2 source. Render-to-texture
and D3D11 visibility queries do not require whole-surface readback.

These observations complete the static consumer inventory only. They do not
close the title-reader investigation: the excluded page, already-unprotected
pages, kernel-mediated accesses, the unresolved colour read and concurrent
ownership changes remain blind spots. No new retail or emulator run was made
for this inventory, and per-flip readback remains required.

#### Current-generation surface-guard rerun (2026-11-11)

One justified no-retry native diagnostic reran the null surface guard on
supported generation `20261111-084222-7bdb6e56`, toolkit tree
`3164795a5ed52658abb41f2630ed8153e6b2cce0`, executable SHA-256
`1d4da20c37be04347ed4e7f5f01b3752e0813c564ae87dc6c2e128cca87c5527`,
12 raster threads and audio off. It was not an xemu run or a performance
campaign. The legacy script skipped into the tutorial, automatically handled
panels, reached a 104-flip stationary interval, completed the 40.01-second
movement phase in one attempt, and shut down by an unforced console-control
exit. The stationary interval did not meet the harness's 120-frame timing
gate, so it is not a completed stationary measurement; that does not truncate
the cumulative access report or movement coverage. The harness
returned 2 because movement images were not reviewer-labeled; that expected
status does not invalidate the memory-access report. No `RECOMP_UNIMPL`,
untranslated-instruction, ICALL, watchdog, device, guard-protection or runtime
fatal diagnostic was logged.

The final local report at
`analysis/bench/surface-guard-current-20261111-135529/guard.csv` records
17,939 flips, 4,043,412 draws, 19,256 clears, 5,418,473 faults, the same seven
colour/depth ranges, zero dropped sites and the explicit
`0x80001000..0x80001FFF` exclusion. Its access groups are:

- 5,381,598 NV2A-thread colour reads across four sites;
- two other-thread colour reads at guest address `0x80000784`;
- 36,873 other-thread colour writes across 336 sites; and
- no depth reads.

The exact 36,474,880-byte PDB used for offline resolution has SHA-256
`21e89d365d4bb9bef3469ef62a3d23a95408a1b979520ed35df3212cd1464f09`.
The report's module-relative `bruteforce.exe+0x1E850AC` read resolves through
that PDB's public records to generated title function
`sub_003855B3+0x35C`. This establishes title-code access to an address inside
an accumulated programmed colour range. It does **not** establish a read of
live rendered pixels: the guard never retires ranges, and two NV2A-thread
sites in the same `0x80000000..0x800FFFFF` range resolve to
`nv2a_pb_staged_walk`, showing that the range also covers staged pushbuffer
memory. `sub_003855B3` is also the previously documented caller leading to
the title's XPP/interrupt-masking sequence, which makes non-render use
plausible but does not identify this exact load. The VCRUNTIME read sites are
consistent with framework framebuffer publication. The previous run's
provisionally USB-related depth reads did not recur.

The Phase 3 diagnostic collection is complete with a negative design result:
the guard cannot distinguish live render-target ownership from a stale or
overlapping programmed range, cannot observe the excluded page or
kernel-mediated accesses, and unprotects a page after its first fault until
the next flip. Do not spend another run on the same diagnostic unless its
lifetime/access model changes. Per-flip readback remains required; on-demand
readback is blocked on live surface-lifetime tracking plus arbitrary guest
read/write interception, not on another capture.

The experimental D3D11 depth path uses D24S8/R24 views and a separate GPU
snapshot when sampling a currently bound depth target. It accepts only exact
address, format, linear layout, dimensions and pitch matches. A newly tracked
eligible surface is initialized from guest Z24S8 memory, rotating its depth
and stencil fields to the D3D layout; a full GPU depth clear also initializes
it. The initial implementation rejected recreated GPU depth surfaces until
cleared. The synthetic-only follow-up above adds checked clean-owner reseeding
and conservative conflict rejection; it does not establish a general
guest-write/read contract. PROJECT2D and PROJECT3D shadow comparisons are
supported; CPU `0x2E` decoding and partial aliases remain unsupported.
PROJECT3D is limited to extended draws, and a draw with
an unsupported depth alias or stage mode is skipped with a diagnostic. The
resource and view approach is informed by Blood Wake; the comparison behavior
follows xemu's published shader translation. These are emulator prior art,
not proof of original-hardware equivalence.

### Packed depth/stencil aliases and shared presentation

The public [brute-force-2003-reloaded](https://github.com/kduong-dev/brute-force-2003-reloaded)
project is a native Rust/Bevy recreation, not an xboxrecomp GPU backend. Its
glare research describes a 320x240 bright pass, stencil thresholds, a
160x120 blur and an additive composite, with approximations that are not
proof of original-hardware behavior. A local captured bright pass samples
`0x803DC000` as stage-1 format `0x41` after that allocation was used as a
depth surface; a later census recorded 635 active-stage observations of
`0x41`. This makes a packed depth/stencil alias worth testing but does not
prove it causes the reported sun-facing bloom.

The optional D3D11 path reconstructs the Xbox depth bytes and stencil alpha
from GPU-owned D24S8 resources using a compute shader, caches the result
until the depth surface changes, and snapshots a currently bound target.
Exact address, dimensions, pitch, linear layout, format and initialized
depth and stencil planes are required. Unsupported overlapping aliases
are rejected, while non-alias `0x41` textures keep their original path.
Guest writes, partially overlapping aliases and CPU stencil emulation
remain unsupported.

An experimental extension reconstructed the same packed texture from
physically scaled GPU depth. It required exact guest-logical dimensions,
pitch and AA layout plus an exact derived physical extent. Scale-two glare
and exact/mismatch fixtures passed on WARP and hardware.

The fresh 4.5x retail check invalidated that narrower result. The alias-capable
generation build is retained locally under
`analysis\bench\scaled-stencil-correctness-20261113-final`. In two boots with
packed aliases enabled, the player character was absent at the untouched
tutorial spawn. An otherwise matched alias-off control at the same prompt and
view showed the character. The alias-off sun-facing probe also produced no
obvious bloom in the user's review, but it was not matched to a native
reference and does not establish that the original angle-dependent issue is
fixed. The animated scene prevented the exact-static hold detector from
completing, so the evidence consists of bounded flip-gated captures rather
than a benchmark interval. Forced process termination also left the redirected
stdout/stderr files empty; no runtime-log conclusion is attached to these
images. Descriptively, the closest spawn frames had mean absolute RGB
difference 9.9604 and 148,411 pixels over 8/255, but the missing model and
changing exposure make those brightness figures unsuitable for equivalence.

The internal pass that removed the model is unresolved. A direct non-current
depth sample already returns that resource's SRV without rebinding the current
DSV, and a focused render-target preservation probe did not reproduce a
binding loss, so no speculative DSV fix was kept. Correctness instead fails
closed: the supported renderer and launcher again reject both depth-texture
and packed-stencil aliases at active internal scales. Native-resolution packed
aliases remain available behind their default-off switch and retain the xemu
Basic Controls evidence.

The existing depth-seed movement trace used generation
`20261029-175500-dfadbdd9` and framework tree `3472bac8e33c1758c801fb1ca65a346a170ad8e5`.
Its 320x240 bright pass reads the 640x480 scene and the `0x41` alias; a
160x120 additive pass and a full-size additive composite follow. The trace
is from gameplay, not the opening-to-gameplay transition. Its five-stage
bright-pass combiner uses the alias's alpha, corresponding to the stencil
byte, to gate scene brightness.

A synthetic 64x64 fixture replays that combiner state with uniform scene
colors and GPU-cleared stencil, followed by a simple additive composite.
It does not replay the title's blur or geometry. With gray `0xA0`, GPU
stencil `0xC0`, and deliberately stale zero guest stencil, the alias-off
D3D11 path produces `0xA0` in the bright pass and saturates to `0xFF` after
the synthetic composite; the alias-on path produces zero bright-pass output
and retains `0xA0`. Tests exercise values on both sides of the threshold,
including one-byte differences, mixed RGB and partial scene alpha, on WARP
and hardware with fixed and programmable vertices, both with and without the
separate depth-texture option. The same fixture on the CPU path reads the
unchanged zero guest stencil after its software clear.
This establishes a mechanism by which stale stencil can amplify glow, not
that the actual gameplay stencil is stale zero or that enabling the option
matches Xbox hardware.

Patch 0024 and the optional renderer path hand one completed 32-bit frame
to the window device through a keyed-mutex shared texture. Snapshot IDs
avoid showing a pending old GPU frame over a newer CPU frame; PVIDEO and
pinned framebuffers fall back to CPU-composited frames. Per-flip guest
readback, screenshots, statistics and guest synchronization are retained.
The one-slot bound applies to presentation snapshots, not all GPU work in
flight, and copying and flushing the shared texture may add cost.

During the alternating comparison, the user reported that the bloom had
returned despite looking improved in most recent runs. A baseline capture
with both new options disabled also shows very bright vegetation and sky,
while another baseline frame and a candidate frame are darker. The camera
angles are not frame-locked, so these captures do not identify the cause or
prove that either new option fixes or causes the effect. The character is
visible in the inspected gameplay captures, but not every frame was checked.

The six-run comparison (local summary:
`analysis/bench/20261030-005113/summary.json`) used generation
`20261029-175500-dfadbdd9`, tree
`a4489cd69600a1489edea98ac19cf20db242b6d2`, 12 raster threads, isolated
saves, scripted movement, captures and a gated profiler. Each variant ran
three times in alternating order without retries. Both used D3D11, GPU depth
aliases, window clipping and async visibility; the candidate also enabled
packed-stencil aliases and direct presentation.

| Metric | Baseline mean (range) | Both options mean (range) |
| --- | --- | --- |
| Stationary rendered fps | 44.94 (44.19–46.18) | 40.18 (23.56–57.69) |
| Movement flip fps | 68.87 (61.92–77.44) | 66.05 (40.53–87.77) |
| Movement whole-frame pixel-change fps | 67.16 (60.22–76.16) | 64.00 (39.35–84.72) |
| Estimated game-thread GPU-wait samples | 19.43% (17.42–23.34%) | 31.18% (19.72–51.55%) |

These are not distinct world-frame measurements: the hashes include HUD
changes, and captures and profiling perturb timing. The large variation,
especially the slow final candidate run, gives no established performance
gain and may indicate a regression. None of the 16,194 movement flips
matched either known solid-black hash; other dark images and intentional
fades are not classified. Periodic candidate logs recorded 8,929 packed
alias conversions, 13,628 shared snapshots queued and 35,208 busy-slot
events, excluding final partial intervals. Each candidate logged at least
one shared GPU frame actually presented. These counters do not mean every
flipped frame used direct presentation.

The first stationary capture from each baseline/candidate pair differed in
145,364–145,382 of 307,200 RGB pixels (47.32%) beyond 8/255, with markedly
darker candidate backgrounds. Repeated baseline captures differed by only
22 pixels, and repeated candidate captures by 44, at the same tolerance.
The images show the same tutorial panel but are not proven frame-locked.
Against the earlier CPU capture from a different framework tree, the first
baseline differed in 22,666 pixels (7.38%) and the first candidate in
147,760 (48.10%). The CPU renderer ignores stencil, so it is not an oracle
for this glare path; neither that comparison nor the combined A/B isolated
which new option caused the difference or established hardware fidelity.
G4 is not met.

One later hardware D3D11 diagnostic isolated the packed alias from shared
presentation. It used the same generation and toolkit tree, 12 raster
threads, GPU depth aliases, window clipping and async visibility; packed
aliases were on and shared presentation was explicitly off. There was one
isolated-save run, no automatic retry and no profiler. Its stationary tutorial
capture differed from the three earlier alias-off captures in
145,363–145,369 pixels (47.32%) beyond 8/255, but from the earlier
alias-plus-presentation captures in only 20–473 pixels (0.01%–0.15%).
The images show the same tutorial panel but are not proven frame-locked.
Seven periodic reports recorded 1,373 packed alias samples and conversions,
zero depth-alias rejections and zero shared presentations, excluding the
final partial interval. This supports the packed alias as the main source
of the earlier stationary brightness change rather than shared presentation.
It does not establish which brightness matches original hardware, explain
every gameplay view, or directly capture the opening fade. One diagnostic
is not a performance comparison.

One combined Release build and targeted pytest batch passed 132 tests,
including WARP and hardware packed-alias, exact shared-pixel transfer,
queue ordering, fallback, existing depth and clear, frame-statistics and
build-tool fixtures. Synthetic success does not establish title-wide
rendering fidelity, bloom correctness or playable world FPS.

### Rectangular clears and software-depth ownership

A traced 640×480 world frame first clears the surface to `FF2674A1` and far
depth, then clears black/zero-depth letterbox strips at y=0–68 and y=410–479.
The D3D11 backend previously treated each strip as a full-surface color and
depth clear, so a strip could zero depth across the scene and reject later
geometry. The backend now clamps and scales the clear bounds, preserves
individual color channels, and clears partial depth and stencil regions with
a scissored draw. Full-surface clears keep their native fast path. Internal
clear draws are excluded from active visibility queries. A partial depth
clear does not make an otherwise uninitialized whole depth resource safe to
sample. If both clear-rectangle axes have not been programmed, the full-clear
fallback remains; original-hardware reset behavior is not established.

The software executor also cleared its 1280×1024 float depth buffer on
every Z clear, even with a GPU backend. Patch 0022 skips that roughly 5 MiB
write only when the registered backend has both draw and clear callbacks.
CPU rendering and incomplete backends retain it. Per-flip readback and guest
flush, semaphore, report and flip ordering are unchanged. The census records
which path owns each depth clear.

One depth/clip diagnostic after the rectangular-clear fix showed the
character in captured bright and turned views. Its movement window had
zero matches to the exact alpha-zero or opaque solid-black 640×480 hashes
among 3,458 flips, compared with 1,932/3,319 in an earlier clipping-only
diagnostic and 2,325/3,713 in an earlier seeded depth/clip diagnostic. The
runs differ in timing and tutorial-panel behavior; they are not a controlled
performance comparison, proof that every frame is correct, or proof that
all dark/black images are absent. Twelve periodic reports recorded 54,354
accepted and zero rejected depth samples, excluding the final partial
interval. The fix is a plausible contributor to the earlier missing geometry,
not proof that it explains every character-visibility report.

After the software-depth offload and flip-only capture fix, one instrumented
depth/clip run captured the character in a gameplay view; an earlier capture
interval still showed a tutorial panel. Its 1,154 movement flips contained no
matches to the two known 640×480 black signatures. The census counted 1,191
gated flips and 3,197 backend-owned depth clears, with no software-owned clears
or dropped census keys. Gate timing and the movement window do not align
exactly. The run reported 28.83 rendered and 27.08 pixel-change fps, with a
pixel-change 1% low of 11.82 fps, but includes the HUD, tutorial timing,
captures and census overhead. It is not a controlled comparison or a
measurement of distinct world fps and does not establish playability.

An initial combined depth/clip campaign was stopped after one completed run
per variant when the character was reported invisible. Before guest-memory
seeding, the depth candidate's 14 periodic reports recorded zero accepted
depth samples and 29,261 rejected samples, because its `0x81754080` depth
surface had not received the assumed GPU clear. These are only reported
interval totals, not a count for the entire run. The baseline had one early
boot stall and succeeded on retry. One clipping-only diagnostic captured the
character in a sun-facing view, but did not isolate every scene or prove the
cause of the reported disappearance. Its route later presented black frames
with roughly 166 batches and 8,000 program vertices for a prolonged interval;
its whole-window fps is not a playability measurement.

After guest-depth seeding, a single depth/clip diagnostic completed. Its 12
periodic reports recorded two depth seeds, 19,029 accepted depth samples, no
snapshots and no rejected depth samples; the final partial interval is not
included. A movement capture shows the character, and the traced frame binds
the 512×512 depth texture in stages 1 and 2. This is evidence that the earlier
rejection was removed in that run, not proof that the character remains
visible throughout gameplay or that the sampled shadows are hardware-correct.
The diagnostic's movement captures and trace perturb timing, and its single
run is not a performance comparison.

The user also observed strongly bloomed, bright vegetation and sky while
looking toward the sun, with a darker view after turning. An earlier traced
world frame includes downsampling and an additive glow composite, but the
effect's fidelity and the cause of the brightness change remain unverified.
The user later reported that the excessive bloom starts as the scripted
opening ends and gameplay begins, while the vignette/letterbox bars fade.
This is a user-reported timing observation, not evidence that the fade
causes the bloom.
In the seeded diagnostic, movement captures also show dark and much brighter
views, but the camera and capture times differ. The new optional movement
captures and adjustable frame-trace timing are diagnostic tools; compare
matched views and a trusted reference before changing lighting or gamma.

### Static gamma-ramp investigation

The retail generation `20261029-175500-dfadbdd9` contains a game-code routine
that constructs three 256-byte tables, compares them with saved state, and
conditionally calls a D3D-section routine that writes an index followed by
256 RGB triplets to offsets `0x6813C8` and `0x6813C9` from a runtime base.
Another D3D-section caller also reaches that writer. The offsets match the
NV2A user DAC palette registers, but static code alone does not establish
the runtime base, whether either call executes during the opening, or the
ramp values or visual effect.

The selected framework maps the title's NV2A register aperture as ordinary
RAM, and its `PRMDIO` handler is a stub. Repeated writes to the candidate
offsets through that aperture do not retain a DAC palette.
The framework's separate D3D8 wrapper implements `SetGammaRamp`, but that
does not establish that the statically linked title path reaches the wrapper
or the framebuffer presenter. A presentation effect remains unproven.

An opt-in `BRUTEFORCE_DAC_TRACE=1` title-specific entry hook now records the
candidate writer's miniport address, runtime base, ramp address and 768
planar RGB bytes with a host-monotonic timestamp. It is off when unset or
set to `0`; invalid settings or inaccessible and guarded guest spans abort
explicitly. Synthetic fixtures cover the exact byte order, disabled behavior,
guest register and memory preservation, invalid and partial spans, and
concurrent complete log records. The entry and its snapshots precede the
generated writer; they do not prove completed DAC writes. They are not atomic
with guest writes or protection changes, and logging changes timing.

In the [unmatched retail diagnostic](#unmatched-retail-gpu-audit-and-vertex-probe),
the probe logged exactly one entry, about 4 ms before the first recorded
flip, and no later entry before shutdown. Its runtime base was `0xFD000000`,
the framework's NV2A aperture; all three captured planes were exactly the
identity sequence `0..255`. This establishes the observed entry and snapshot,
not completed writes or displayed output. The unreviewed legacy-scripted
interval does not identify the opening fade and the hook does not cover
other possible writers. A nonidentity ramp, a visual effect, and any need for
presentation-side gamma remain unverified; raw logs remain local.

### Default D3D11 movement regression (2026-10-30)

The user reported roughly 6 fps while moving with the default launcher
settings. Earlier faster movement figures used different options and included
substantial unclassified or known-black intervals, so they do not establish
the size or cause of a directly comparable regression.

The previous renderer reserved a texture-cache slot before uploading, but did
not return it if the upload failed. Repeated unsupported `0x2E` depth-texture
requests could therefore fill the 2,048-entry table with unkeyed entries and
repeatedly copy source bytes. The renderer now retains bounded negative
entries for deterministic, unsupported non-P8 CPU decodes when no GPU decode
was attempted. It still reports the unsupported format; this does not add
depth-texture support. Other upload failures remain retryable and release
their slots. Depth and render-target aliases are checked before the negative
cache, and successful textures still use the existing exact snapshot checks.

One instrumented movement profile on Release generation
`20261030-142754-81f8c6e6` attributed 31.2% of NV2A-thread samples to
`NtQueryVirtualMemory` called by `readable_guest_range`, and 19.7% of
main-thread samples to the same system call from `guest_word`. These are
single-run samples, not a causal or frame-time breakdown. P8 source and
palette validation was experimentally changed to reuse a `VirtualQuery`
result within one bind. The later comparison's periodic reports counted
378,708, 409,446 and 411,612 actual P8 range queries in its three completed
candidate runs and **zero** reuses. The experiment was removed; the final
renderer independently queries both ranges as before. Page queries cannot
prevent guest writes or protection changes racing the subsequent reads.

A preliminary cache-only A/B used that generation, 12 raster threads,
D3D11, GPU vertex programs and texture decoding, synchronous visibility,
VSync on, and the launcher-default experimental options off. The launcher
inherited an unset near-plane option, represented here as `0`. One old/new
run measured stationary rates of 15.294/16.100 flips per second and
movement rates of 30.063/30.025 flips and 28.387/28.575 whole-frame pixel
changes per second. These do not show a measured speedup; the baseline also
received an extra brief diagnostic capture during movement. This preliminary
run also suppressed the launcher's normal ten-second pushbuffer reports.
Both runs had zero known-black matches, but all 1,203/1,202 movement frames
were otherwise unclassified.

The subsequent alternating comparison (local summary:
`analysis/bench/20261030-152042/summary.json`) used three old and three
candidate runs, restored the ten-second report interval, and captured both
the stationary hold and two movement points.
It used isolated saves, the legacy readiness heuristic, scripted input and
automatic panel presses. Rates below are individual runs, not world FPS:

| Variant | Stationary flips/s | Movement flips/s | Whole-frame changes/s | Whole-frame change 1% low/s |
| --- | --- | --- | --- | --- |
| Before | 8.378, 8.465, 15.066 | 16.840, 7.849, 33.250 | 14.413, 7.010, 31.700 | 6.437, 1.217, 13.192 |
| Candidate | 14.512, 15.396, 15.033 | 33.086, 35.080, 34.435 | 31.561, 33.755, 33.434 | 12.162, 12.902, 14.272 |

The candidate combined the failed-upload fix with the subsequently removed
P8 query-reuse experiment and its counters. Its periodic reports counted one
unsupported descriptor and 21,165, 23,777 and 22,679 cached hits across the
respective runs. The first attempt for the second candidate run hit the
420-second watchdog in the world phase and succeeded on retry. Automatic
panel presses differed between runs: 4/2/3 before and 3/3/3 for the candidate.
The first stationary and movement captures show similar tutorial views, but
the complete movement intervals were not independently matched. Paired
stationary captures differed by more than 8/255 in 4,076 (1.33%), 1,202
(0.39%) and 316 (0.10%) pixels; those differences remain unexplained, and
there was no matched CPU-reference comparison. No movement hashes matched
the two known-black signatures, but all 2,324/4,106 before/candidate movement
frames remain unclassified. Captures and frame-statistics instrumentation
can affect timing, and guest-frame captures do not establish scanout.

The table suggests a possible improvement but cannot attribute it to either
change or establish distinct visible-world FPS. At that point the final
executable had been rebuilt **after** removing the ineffective P8 experiment
but had not been rebenchmarked. The later reviewed campaign below does not
reproduce the reported 6 fps on the current supported generation; it does not
identify the cause of the historical report.

A separate one-run exact/approximate-cache diagnostic measured
19.723/8.042 stationary flips and 30.230/16.890 movement whole-frame
changes per second, respectively. It is not a controlled estimate of
snapshot cost; the approximate cache can miss same-frame and sparse rewrites
and remains an experimental opt-in. The 6 fps report and its root cause are
not resolved by these measurements.

Synthetic WARP and hardware fixtures check unsupported-cache hits with
protected source memory, alias precedence, retryable failed uploads and
unchanged cache occupancy. Additional fixtures protect P8 source or palette
memory after an earlier successful bind and require a diagnostic on the next
bind, for both stages, decoders and cache modes. The full D3D11 suite and
related fence, pushbuffer, presentation, audit and frame-statistics tests
passed 246 cases on the experimental candidate. After removing the P8
experiment, the rebuilt final renderer passed 53 focused unsupported-cache,
failed-upload, P8-reprotection and CPU-reference parity cases. These tests do
not establish matched gameplay or hardware NV2A equivalence.

### Reviewed default D3D11 camera-pan baseline (2026-11-03)

The first attempt to collect this baseline exposed three benchmark-state
errors rather than usable performance evidence:

- The old three-A menu script reached a 421-draw campaign menu at 34.16 s.
  The old draw-count heuristic falsely accepted it as the tutorial world, and
  the stopped attempt accumulated 50,181 frame rows over 632.68 s without
  reaching the expected stationary transition. The validated Quick Campaign
  route now presses A at 20, 23, 28, 32, 37, 42, 47, 52, 57 and 62 seconds,
  presses Down at 36 seconds, rejects legacy world candidates before 80
  seconds, and applies a per-phase timeout.
- A corrected three-run campaign reached gameplay, but
  `--no-auto-panels` left the HUD tutorial-choice panel over every captured
  movement interval. Those runs are rejected for G2 and gameplay profiling.
  A fixed Y press at 18.75 seconds now selects "skip tutorial menus", and
  measurement starts at 20 seconds after the choice settles.
- Forward movement after the skip could enter a letterboxed tutorial cutscene.
  Its timing depended on achieved frame rate, so a wall-time route that looked
  safe in a slower probe entered it near the start of faster runs. The accepted
  route makes the measured 40-second segment camera-only and leaves the
  character in the starting area. The two intermediate movement campaigns
  containing that cutscene are rejected evidence.

The accepted campaign is the local
`analysis/bench/20261103-161034-default-d3d11-camera-pan` result. It used
generation `20261103-145850-21e3091e`, the Release executable and toolkit tree
recorded under Executable and provenance, default D3D11 options, audio on,
12 raster threads, `BRUTEFORCE_PERF_COUNTERS=1`, and
`BRUTEFORCE_PROFILE_CALLERS=1`. All three attempts completed without a retry.
The selected adapter was an NVIDIA GeForce RTX 5070
(`10DE:2F04`, 12,523,143,168 dedicated bytes, LUID
`00000000:00021A35`, feature level 11.0). D3D11's driver query returned
`0x887A0004`; the matching local `Win32_VideoController` record reports driver
`32.0.16.1742`.

Every accepted `holdNNNNNNNNNN.bmp` filename was matched to the same flip ID
in `frames.csv`. Contact-sheet review classified 3,258 consecutive captures:
no tutorial-choice panel, letterbox, fade, solid-black frame, invalid image or
unreviewed gap was present. The reviewed world ROI is
`[160,120,480,180]`, below the top HUD and above the reticle, radar and item
HUD. Every transition changed that ROI. These are renderer guest-surface
captures, not OS-compositor or physical-display captures, so the result is
reviewer-asserted guest-surface cadence rather than proof of displayed-present
cadence.

| Run | Reviewed frames | Seconds | World changes/s | 1% low/s | p50/p90/p99 frame ms |
| --- | ---: | ---: | ---: | ---: | --- |
| 1 | 1,061 | 39.48 | 26.847 | 13.571 | 33.16 / 53.60 / 73.69 |
| 2 | 1,102 | 39.73 | 27.713 | 14.360 | 32.16 / 52.94 / 69.64 |
| 3 | 1,095 | 39.80 | 27.487 | 13.895 | 32.58 / 52.99 / 71.97 |

The mean reviewed rate is 27.349 world changes/s and the mean 1% low is
13.942/s. This does not meet G2: it is below the unverified 30 Hz native-rate
expectation, and its 1% low is only 51.0% of its measured mean rather than the
required 80%. It does explicitly fail to reproduce the reported current
default movement rate of roughly 6 fps, even with continuous captures,
caller profiling and detailed counters enabled. The historical symptom's
cause remains unknown; a new report against this generation would require its
own options, scene and captures.

Caller-attributed profiles cover the same 40-second measured windows. The
game thread spent 68.8%, 69.0% and 69.5% of samples in the known PFB flush
poll `sub_00372180`; no kernel-wait sample was attributed to a known guest GPU
poll, and unrelated kernel waits were 0.23-0.40%. G3 therefore averages
69.1% and fails its under-10% target. The NV2A thread was
73.45-74.21% busy. `NtQueryVirtualMemory` accounted for 21.1-22.2% of
game-thread samples and 25.9-26.4% of NV2A-thread samples.

Nine approximately ten-second counter intervals, covering 2,433 flips, were
wholly contained inside the reviewed manifests. Their aggregate diagnostic
work was:

- synchronous readback: 0.787 ms/flip. This is 2.4% of a 33.33 ms native
  frame budget and below the PERFPLAN 10% Phase-3-first threshold;
- visibility: 417,638 reads and 10,527.7 ms waiting, or 4.327 ms/flip;
- `guest_word`: 374,604 accepted calls, no rejection or query failure, and
  22,715.062 ms total (9.336 ms/flip), of which 22,699.269 ms was in
  374,604 `VirtualQuery` calls;
- `readable_guest_range`: 407,332 accepted calls, no rejection or query
  failure, and 23,452.805 ms total (9.639 ms/flip), of which 23,437.232 ms
  was in 407,332 `VirtualQuery` calls;
- texture cache: 1,865,281 lookups and 141,200,508 linear probes
  (75.699 probes/lookup), all descriptor-key hits; 1,843,234 exact checks,
  all hits, compared 95,415,228,984 source and 208,553,984 palette bytes,
  and took 2,023.818 ms (0.832 ms/flip). Lookup scanning took 133.077 ms
  (0.0547 ms/flip). There were no snapshot copies, rewrites, evictions,
  failed-upload discards or approximate-hash bytes, and 22,047
  unsupported-cache hits.

The validation and texture figures include QPC reads and atomic aggregation
from `BRUTEFORCE_PERF_COUNTERS`; they are not an uninstrumented throughput
baseline. Work on the game and NV2A threads can overlap, so the per-flip
figures must not be added as a single frame-time decomposition. They do show
that page-query validation and the PFB flush protocol dominate the next
investigation. The first existing-option comparison is synchronous versus
ordered asynchronous visibility with every other option fixed. If G3 remains
high, Phase 4 is the first new mechanism: preserve the real flush
acknowledgement while replacing polling with a bounded event-driven wait.

The benchmark, control, reviewed-world and matched-comparison suites pass 83
tests after the route and timing changes. Native D3D11, fence and interrupt
fixtures had already passed on this generation. G4 remains open; this campaign
does not compare matched frames with the CPU reference.

### Reviewed synchronous versus asynchronous visibility (2026-11-03)

The local campaign
`analysis/bench/20261103-162315-visibility-sync-async` isolated
`RECOMP_GPU_ZPASS=async` from the default synchronous path. It used the same
generation, executable, toolkit tree, RTX 5070, 12 raster threads, audio,
fixed camera-pan script, continuous flip-ID capture,
`BRUTEFORCE_PERF_COUNTERS=1`, and caller-attributed profiling as the accepted
default baseline. The sequence was sync/async/sync/async/sync/async. Three
runs completed for each variant. One additional synchronous attempt stalled
after flip 12 and completed on its automatic retry; no asynchronous attempt
failed.

Review covered all 6,903 selected captures on 45 contact sheets. The six
manifests contain consecutive flip IDs and use the same
`[160,120,480,180]` world ROI. Each adjacent sync/async pair starts and ends
in the same tutorial start area and follows the same alternating camera
route. The maximum difference between corresponding input-dispatch times was
459 ms. No tutorial-choice panel, cutscene, fade, letterbox, solid-black
frame, missing geometry, visible visibility artifact, invalid image, or
review gap was observed. Every ROI transition changed. This establishes
reviewer-asserted guest-surface scene continuity, not CPU-reference
equivalence, OS-compositor presentation, or physical scanout.

| Run | Variant | Reviewed frames | Seconds | World changes/s | 1% low/s | G3 | NV2A busy |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | sync | 1,081 | 39.63 | 27.253 | 13.938 | 69.8% | 73.84% |
| 2 | async | 1,204 | 39.58 | 30.396 | 15.562 | 64.9% | 71.20% |
| 3 retry 1 | sync | 1,091 | 39.73 | 27.433 | 13.405 | 69.5% | 73.57% |
| 4 | async | 1,220 | 39.55 | 30.821 | 15.709 | 65.8% | 70.24% |
| 5 | sync | 1,088 | 39.50 | 27.517 | 13.927 | 68.8% | 73.39% |
| 6 | async | 1,219 | 39.80 | 30.602 | 15.819 | 65.7% | 71.39% |

The synchronous means are 27.401 world changes/s, 13.757/s 1% low,
69.367% G3, and 73.600% NV2A busy. The asynchronous means are 30.606/s,
15.697/s, 65.467%, and 70.943%. Async therefore improves reviewed throughput
by 3.205 changes/s (11.7%) and the 1% low by 1.940/s (14.1%), while reducing
G3 by 3.9 percentage points and NV2A busy time by 2.657 points.

Nine periodic intervals per variant were wholly contained in the reviewed
ranges, covering 2,448 sync and 2,707 async flips. Synchronous visibility
performed 405,967 query reads and waited 10,389.1 ms, or 4.244 ms/flip.
Async performed no synchronous visibility reads and wrote 487,725 reports;
639,569 polls found the oldest report still pending. No asynchronous log
reported a visibility-query or device error. Ordered ring-head retirement is
covered by the existing WARP and hardware fixtures. The retail run exercises
that path but is not an independent proof of report order. Zero synchronous
wait time does not mean report polling is free: the current timer measures
the removed blocking query reads, not asynchronous polling overhead.

Other interval costs were stable enough not to explain the gain:

- readback was 0.781 ms/flip sync and 0.727 ms/flip async;
- `guest_word` was 9.220 and 9.354 ms/flip, almost entirely
  `VirtualQuery`;
- `readable_guest_range` was 9.634 and 9.601 ms/flip, again almost entirely
  `VirtualQuery`;
- exact texture comparison was 0.822 and 0.810 ms/flip. Linear key scanning
  was 0.0522 and 0.0462 ms/flip, with 75.371 and 76.350 probes per lookup.

The async candidate passes the expected-rate half of G2 in all three runs,
but its mean 1% low is only 52.3% of 30 Hz and fails the required 24/s
threshold. G3 remains 65.467%, dominated by `sub_00372180`, and fails the
under-10% target. Async visibility therefore remains opt-in. The subsequent
persistent pixel-shader-cache campaign isolated its cold-start hitches from
steady-state throughput; the failed G3 gate then selects Phase 4's
real-acknowledgement, event-driven flush wait. The cache's separate strict
output-identity gate remains open. The CPU reference path remains required
for G4.

The benchmark now retains asynchronous reports-written and pending-poll
counts in its structured D3D11 interval diagnostics. Older diagnostic lines
without those fields remain parseable and report them as unavailable.

### Exact texture descriptor index and first reviewed campaign (2026-11-13)

The reviewed default and visibility campaigns above measured 75.699,
75.371, and 76.350 linear descriptor probes per ordinary texture lookup.
Scanning itself was only about 0.05 ms/flip in those instrumented intervals,
while exact source and palette comparison was about 0.8 ms/flip. These are
historical measurements on the earlier linear scan, not evidence that an
index improves title throughput.

The D3D11 texture cache now uses 4,096 hash buckets for its 2,048 exact
descriptor entries. Collision chains compare every existing key field:
offset, dimensions, format, pitch, cube state, palette address and length,
plus declared/uploaded levels when those levels affect cache identity.
Rewrite, failed-upload discard, compacting relocation and LRU replacement
remove and reinsert their entries explicitly. Any broken chain or missing
entry is an internal invariant failure rather than a silent cache miss.
Checked source and palette snapshots, allocation identities, exact byte
comparison and the approximate-cache opt-in are unchanged.

A diagnostic `RECOMP_GPU_TEX_INDEX=0` path uses the former complete linear
descriptor scan and disables index maintenance; unset or `1` uses the index,
and other values reject D3D11 initialization. This is a measurement reference,
not a compatibility fallback. It lets the baseline and candidate retain the
same executable, generated title, framework tree, exact descriptor semantics
and byte validation. The benchmark records it as a guarded performance switch
and still requires manual readiness, fixed input, capture, caller attribution
and at least three alternating runs per side.

A test-only fixture deliberately finds a bucket collision, checks every key
field, rewrites an entry, discards a non-final entry, verifies the relocated
entry, fills all 2,048 slots, and verifies LRU removal/replacement. It also
checks cube and mip-level identities. The focused texture-index, detailed
counter, rewrite, unsupported-format and failed-upload selection reported 18
passed across WARP and the available hardware adapter. The complete D3D11
Python matrix then reported 394 passed with both device modes enabled. The
linear-reference output test is byte-identical to the indexed WARP rewrite
fixture, and invalid switch values fail initialization.

The first retail comparison is retained locally under
`analysis\bench\texture-index-main-20261113-desktop4`. It alternated
linear/indexed/linear/indexed/linear/indexed on generation
`20261111-084222-7bdb6e56`, toolkit tree
`3e3ae3600802d2bf4446d86fc546322d60849047`, executable SHA-256
`d02f6dec418a19399626808567fd578c0e142aa531a2048e09a1191cab280e79`,
12 raster threads, D3D11 and audio on. All unrelated performance switches
were off. Each attempt completed 15 controller dispatches and 15 runtime
acknowledgements, reached `state=finishing`, and exited through clean
`ctrl_break` handling without a forced termination.

Two earlier complete collections were rejected rather than reused:

- `desktop2` scheduled manual input from buffered frame-CSV delivery, so two
  pairs exceeded the 500 ms hard match ceiling. The harness now uses one
  controller-monotonic clock for manual dispatch, movement bounds, profiling
  and capture, while retaining the legacy frame-telemetry path.
- `desktop3` reduced controller dispatch drift to at most 93 ms, but
  `RECOMP_PAD_LIVE` could not consume the final 49- and 53-second reversals
  until the title next polled the pad. Their runtime queue drift reached about
  1.8-3.7 seconds. The fixed route now ends with the 45-second
  `rright:3000` command; after that hold ends at 48 seconds, the final
  measured tail is stationary-camera animated world.

For `desktop4`, pair 1's maximum controller/runtime drift was 94/126 ms,
pair 2's was 78/140 ms, and pair 3's was 79/126 ms. All are below the
review manifest's 250 ms tolerance. Fifty labelled 16x10 contact sheets
covered all 7,412 raw captures. The movement bounds select 7,379 of them;
the other 33 are post-boundary asynchronous dump completions and are not in
the comparison. Every selected run has one `world` baseline followed only by
exact `world_changed` classifications in the HUD-free
`[160,120,480,180]` ROI at zero pixel tolerance. No popup, cinematic, fade,
black frame, missing geometry, invalid image or review gap was found. All
pairs retain the same tutorial geometry, camera route, character and HUD.
Run 04 ends in the recurring bright exposure phase while its baseline ends in
the dark phase; the geometry and camera pose match, and both exposure phases
occur in both variants. These are renderer guest-surface captures keyed to
flip IDs, not OS-compositor or physical-display evidence.

| Run | Variant | Reviewed captures | Seconds | World changes/s | 1% low/s | Sampled G3 | NV2A busy |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | linear | 1,030 | 39.742 | 25.892 | 12.790 | 0.00% | 81.04% |
| 2 | indexed | 1,248 | 39.811 | 31.323 | 16.870 | 0.00% | 82.18% |
| 3 | linear | 1,300 | 39.739 | 32.688 | 18.926 | 0.01% | 81.28% |
| 4 | indexed | 1,155 | 39.482 | 29.229 | 15.677 | 0.00% | 82.14% |
| 5 | linear | 1,282 | 39.693 | 32.273 | 17.539 | 0.00% | 81.74% |
| 6 | indexed | 1,364 | 39.930 | 34.135 | 20.707 | 0.01% | 81.72% |

Linear means are 30.284 world changes/s, 16.418/s at the 1% low, 0.003%
sampled G3 and 81.353% NV2A busy. Indexed means are 31.562/s, 17.751/s,
0.003% and 82.013%. The mean cadence deltas are therefore +1.278 changes/s
(+4.2%) and +1.333/s (+8.1%) at the 1% low, with no sampled G3 change and
+0.660 percentage points NV2A busy. The three paired cadence deltas are
+5.431, -3.459 and +1.862 changes/s. Because one pair regresses, the
campaign does not establish a repeatable title-throughput improvement.

Nine periodic intervals per variant are wholly contained in the reviewed
ranges, covering 2,741 linear and 2,861 indexed flips. Linear lookup made
2,058,624 requests and 169,825,470 descriptor probes, or 82.495
probes/lookup; indexed lookup made 2,212,804 requests and 2,722,418 probes,
or 1.230 probes/lookup. Measured lookup cost fell from 0.0486 to
0.0336 ms/flip, a 0.0150 ms/flip (30.8%) reduction. Every key lookup and
exact source/palette comparison hit, and neither variant recorded a snapshot
copy, rewrite, eviction or failed-upload discard in those intervals. Exact
comparison remained enabled and took 0.535 and 0.497 ms/flip respectively.
The differing workload volumes and diagnostic overhead make these per-flip
figures attributable workload evidence, not additive frame-time components.

The strict report remains **inconclusive**. Every reviewed run contains three
or four PFB intervals whose immediate sites are known but whose enclosing
caller is zero; the per-run unattributed PFB call counts are 883, 1,074,
1,092, 972, 1,037 and 1,116. The offline comparator now preserves valid
cadence and profile measurements while forcing G3 inconclusive when interval
caller attribution is incomplete, rather than discarding every pair. G2 is
also inconclusive without reviewed native movement, G4 lacks matched
CPU/D3D11 reference frames, and G5 lacks reviewed 2x hold evidence.

Generated-code inspection identified the missing title stack layouts:
PFB sites `0x00371D85` and `0x00371DAB` carry their enclosing caller at
`esp+20`, while `0x003780E6` carries it at `esp+48`. The title hook now maps
those explicit sites without a heuristic fallback, and the fence fixture
checks them alongside the two existing layouts. Current generation
`20261113-160606-ad4c0e30` contains the fix.

The caller-corrected repeat is retained locally under
`analysis\bench\texture-index-main-20261113-desktop9`. It uses that
generation, the same toolkit tree, executable SHA-256
`9248b15fbcd17329e0afa5fdb3acbd62454f34b4affe434bac03d1903aa0b72d`,
12 raster threads, D3D11 and audio on. Runs 01 linear, 02 indexed and 03
linear completed 15 controller dispatches and 15 runtime acknowledgements,
reached `state=finishing`, and exited through clean, non-forced
`ctrl_break`. Run 04 indexed locked during Loading before readiness. It
stopped at 12 flips while vblank continued normally; immediately before the
exact process was stopped, ordinal 99 accounted for 545,629,948 of
551,340,537 logged kernel calls. The operator directed that the six-run
sequence not be restarted again, so the directory is partial evidence, not
an acceptance campaign.

Review covered all 3,574 raw captures on 24 labelled 16x10 contact sheets.
Strict movement bounds select 3,552 captures; 22 asynchronous post-boundary
dumps were reviewed and excluded. All images are 640x480 renderer
guest-surface captures. The same tutorial geometry, character, HUD and fixed
camera route appear throughout, with the recurring bright/dark exposure
phases and no black, solid, missing-geometry, invalid or unreviewed frame.
There are 3,548 exact `world_changed` transitions. Indexed flip 10,990 has
an unchanged HUD-free ROI while pixels outside it change and is labelled
`hud_only`; there are no other static ROI transitions.

| Run | Variant | Reviewed captures | Seconds | World changes/s | 1% low/s | Sampled G3 | NV2A busy | Caller intervals |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | linear | 1,155 | 39.861 | 28.951 | 19.615 | 0.00% | 84.32% | 21/21 |
| 2 | indexed | 1,156 | 39.523 | 29.198 | 20.659 | 0.00% | 84.48% | 22/22 |
| 3 | linear | 1,241 | 39.838 | 31.126 | 20.157 | 0.01% | 83.06% | 21/21 |

The new stack mappings therefore close the observed attribution defect:
all 64 PFB/PUT intervals contained by the three reviewed windows have a
nonzero immediate site and enclosing caller, with zero unattributed calls.
This is live evidence for the mappings, but it does not close G3 because the
required three timing-valid A/B pairs do not exist.

The only completed A/B pair has at most 78 ms controller-dispatch drift, but
the final 45-second `rright:3000` command is acknowledged 1,656 ms apart on
the normalized runtime pad clocks. That exceeds the 250 ms manifest
tolerance and confirms that ending the route at 45 seconds did not eliminate
the untimed `RECOMP_PAD_LIVE` scheduling gap in every run. The pair's
descriptive +0.247 world changes/s and +1.044/s 1% low are not accepted A/B
results. The strict comparator rejects the campaign because fewer than three
alternating pairs are available; G2-G5 all remain inconclusive.

Six complete linear diagnostic intervals and three indexed intervals are
retained only as unbalanced mechanism evidence. The two linear runs made
1,374,847 lookups and 110,641,548 probes, or 80.476 probes/lookup, at
0.0519 ms/flip. The indexed run made 618,990 lookups and 766,876 probes, or
1.239 probes/lookup, at 0.0318 ms/flip. All descriptor keys and exact source
and palette comparisons hit; no snapshot copy, rewrite, eviction or discard
occurred in those contained intervals. This independently reproduces the
scan-removal mechanism, not a title-throughput improvement. The index remains
the exact default, but no further repeat is scheduled and no performance
promotion is claimed from this campaign.

### Windows write-watch and guarded-page feasibility (2026-11-13)

The post-index candidate asked whether Windows dirty-page tracking could skip
exact texture and palette copies when guest memory had not changed. The
[GetWriteWatch documentation](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-getwritewatch)
requires the queried region to have been allocated by `VirtualAlloc` with
`MEM_WRITE_WATCH`; the
[VirtualAlloc documentation](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc)
requires that flag to be present when the region is reserved.

The current verified xboxrecomp tree cannot meet that precondition without
changing its memory model. `xbox_MemoryLayoutInit` creates the main Xbox RAM
with `CreateFileMappingA` and maps the base plus RAM mirrors as views of the
same backing pages. It separately creates contiguous memory with
`CreateFileMappingW` and maps the tiled aperture as a second view of that
backing. These aliases are required behavior; replacing either backing store
with an independent write-watched `VirtualAlloc` region would lose the shared
bytes that the guest address aliases expect.

A 64-bit AMD64 probe on Windows NT 10.0.26200.0 confirmed the API boundary.
After one byte write, a 64 KiB
`MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH` allocation returned success,
one changed page and 4,096-byte granularity. The same query on an ordinary
`VirtualAlloc` region and on a pagefile-backed mapped view returned
`0xFFFFFFFF` with `ERROR_INVALID_PARAMETER` (87). No game data or retail
execution was involved.

Page protection does not supply an equivalent exact signal. Protection is
attached to a virtual view, so every RAM mirror and both contiguous/tiled
views would need coordinated protection and fault handling. The existing
surface guard protects one programmed virtual range, unprotects a page after
its first fault, and has already demonstrated millions of faults, stale or
overlapping ranges, an excluded page and concurrent reprotection blind spots.
A texture-specific write guard could conservatively mark a page dirty after
its first write, but it still could not prove that an unprotected alias,
DMA-facing view, mapping replacement or baseline/arming race stayed clean.

The candidate is therefore closed before implementation. No `RECOMP_*`
switch was added and no performance claim is made. Exact checked copies and
source/palette comparisons remain the correctness path. Reconsideration
requires a generic physical-backing write-notification and allocation-lifetime
contract in the framework, with alias, reset, DMA and concurrent-write
fixtures; another title run cannot resolve this design boundary.

### Pre-movie loader polling and one-core guest scheduling

The texture-index repeat and the first 4.5x packed-stencil attempt exposed a
startup failure before the Xbox movie. Retained failures stopped after 12-14
flips with zero draws while vblank, USB and other host activity continued.
They occurred with texture indexing both on and off, audio both on and off,
scale 1 and 4.5, and packed aliases off. This is therefore an older
startup/scheduling problem, not a result of the scaled stencil change. The
strongest earlier failure's final periodic summary reported 545,629,948
calls to kernel ordinal 99 out of 551,340,537 total kernel calls.

A temporary bounded entry hook in diagnostic generation
`20261113-213117-4fb48c81` traced the title's XDK
`KeDelayExecutionThread` wrapper only after one thread had called it one
million times and then at powers of two. Importantly, the unpinned baseline
was successful: it reached its first movie draw after 8.16 seconds despite
tracing the same return address, `0x00265B87`, with duration zero and
alertable mode zero. Its last pre-movie periodic summary contained
14,211,264 ordinal-99 calls, and its busiest traced thread reached 8,388,608
calls. A large delay-call count is therefore evidence of pathological
polling, not by itself proof of a lock.

Generated-title-code inspection resolves the observed path:

1. `sub_00265AD0` asks `sub_002644B0` to queue a loader job.
2. The worker loop in `sub_00264620` runs callback `sub_00265900`.
3. The callback clears completion byte `[esi+5]`.
4. The caller loops while that byte is nonzero and invokes
   `KeDelayExecutionThread(0, 0)` at `0x00265B80`, returning at the traced
   `0x00265B87`.

The framework implements that zero-duration call with `SwitchToThread`.
Windows documents that operation as yielding to a ready thread on the
current processor. The original Xbox supplied one CPU, whereas recompiled
guest threads are otherwise independent host threads. The supported
interpretation is that the title's queue assumes single-CPU cooperative
scheduling and an unpinned polling guest can pathologically outpace the
guest worker. The exact mechanism of each historical indefinite failure is
still an inference: no missed wake or corrupt queue entry was captured.

Four bounded boots initially tested the existing generic one-core
guest-affinity control. An explicit `RECOMP_GUEST_CPUS=one` run reached its
first movie draw after 6.60 seconds. Ordinal 99 was below the six ranks
printed by each periodic summary and no guest thread reached the trace's
one-million-call threshold. Three more runs exercised the title default at
4.5x with a fixed 15-second watchdog:

| Run | First movie draw | Flip | One-million-call trace |
| --- | ---: | ---: | --- |
| 1 | 7.385 s | 18 | none |
| 2 | 7.407 s | 19 | none |
| 3 | 7.270 s | 17 | none |

All three logs confirmed the default one-core selection. Their exit code 3
was the expected fixed watchdog termination after 15 seconds, not a hang;
frame CSV progression and the first nonzero draw established bounded success.
Those runs did not establish reliability. On 2026-11-20, attempt 3 of the
first no-capture D3D11/Vulkan campaign again stopped before the movie at two
flips and zero draws. Vblank continued, title threads remained on one host
core, and ordinal 99 dominated roughly one billion kernel calls. The first
D3D11/Vulkan pair is therefore part of an interrupted diagnostic, not an
accepted comparison.

Two earlier alternatives remain rejected. `RECOMP_GUEST_LOCK=1` reached a
movie draw only after 15.72 seconds in its bounded diagnostic. A temporary
framework experiment that immediately handed off a zero-delay call when
another guest waiter existed passed its focused synthetic fixture but still
needed 12.36 seconds and millions of retail poll calls. That experiment was
removed. One-core affinity alone is now also rejected as a sufficient startup
gate, though it remains selected to model the console's single guest CPU.

Local framework patch 0047 adds default-off
`RECOMP_ZERO_DELAY_SLEEP=1`. A zero-interval
`KeDelayExecutionThread` then uses a 1 ms `Sleep`/`SleepEx` backoff instead
of `SwitchToThread`; unset, empty or `0` preserves the framework default, and
other values abort with a configuration diagnostic. Brute Force selects the
option in direct startup and prepared `build.py` environments while
preserving explicit overrides. Benchmark manifests record it. The generic
`kernel_zero_delay` fixture pins a higher-priority poller and lower-priority
queued worker to one core, verifies eight configured waits provide a
measurable backoff, and verifies the worker completes. The enabled CTest
passes; running the same executable with the option disabled deliberately
fails the backoff assertion while the worker may still complete.

Rebuilt 37,827,072-byte executable
`f717c74980d81e506272f71f7c3135ebd68017d90753cb783d0e64060d9ffc7a`
then completed three no-retry D3D11 startup checks with one guest CPU, four
raster threads, audio off, mips enabled and asynchronous visibility:

| Check | First movie draw | Flip | Scope |
| --- | ---: | ---: | --- |
| Manual route | 6.787 s | 17 | operator-confirmed Basic Controls; stationary interval completed |
| Bounded boot 2 | 7.329 s | 16 | 15-second watchdog |
| Bounded boot 3 | 7.232 s | 17 | 15-second watchdog |

The manual run recorded the expected backoff diagnostic, reached the
operator-confirmed state after 191.328 wall seconds, completed 120 stationary
flips at 25.362 flips/s, and exited through non-forced console control. That
flip rate is a single startup-validation run, not performance evidence. The
two bounded boots exited with the expected watchdog code 3. These checks
support renderer diagnostics, but they do not establish long-session
reliability.

Read-only overlap was refreshed on 2026-11-20 across all 500 available pull
requests, listed issues and tracking index sp00nznet/xboxrecomp#184. Merged
sp00nznet/xboxrecomp#192 provides one-core affinity and the broader opt-in
guest scheduler but no zero-delay wait backoff. Closed
sp00nznet/xboxrecomp#208 overlaps that scheduler; merged
sp00nznet/xboxrecomp#226 changes alertable APC delivery rather than the
non-alertable zero-duration path. No exact issue or pull request was found,
and no upstream interaction was performed.

Only guest title threads are pinned; GPU, APU and other host service threads
remain free. The temporary title trace hook is not part of the clean
supported generation. The new framework behavior is opt-in and contains no
Brute Force address or guest structure.

### Reduced no-capture D3D11/Vulkan diagnostic

To minimize operator-driven in-game routes, the replacement renderer
diagnostic used one manually confirmed D3D11 run and one Vulkan run rather
than six acceptance attempts. Both used generation
`20261120-163420-f9e3b4ed`, toolkit tree
`8938ce1b635e25832539a0bc6500b2fe2fa14565`, executable
`f717c74980d81e506272f71f7c3135ebd68017d90753cb783d0e64060d9ffc7a`,
four raster threads, one guest CPU, `RECOMP_ZERO_DELAY_SLEEP=1`, audio off,
mips enabled, ordered asynchronous visibility, manual Basic Controls
readiness, no profiling, no captures and no adaptive panel presses. Both
runs completed without retry or forced termination. All 15 scripted input
dispatches differed by at most 78 ms and by 34.333 ms on average.

| Renderer | Stationary flips/s | Stationary 1% low | Movement flips/s | Movement whole-frame changes/s | Movement 1% low |
| --- | ---: | ---: | ---: | ---: | ---: |
| D3D11 | 26.409 | 18.628 | 48.193 | 48.218 | 29.424 |
| Vulkan | 23.164 | 17.303 | 17.469 | 17.494 | 9.232 |

The initial stationary workloads remained closely matched: D3D11 reported
1,610.4 draws and 132,761.8 vertices per flip, versus Vulkan's 1,606.4 and
132,681.7. Vulkan was 12.29% below D3D11 in stationary flip rate and 63.75%
below during movement. Its periodic diagnostics covered all vertex-program
batches with the gathered GPU path and reported zero CPU declines. They also
continued to report the known one-per-flip dirty ownership conflict after it
began; this pair does not establish that conflict as the movement bottleneck.

No movement images were captured or reviewed, the whole-frame classifications
remain unknown, there is only one run per renderer, and the output source is
still guest-surface readback rather than native presentation. The rates are
therefore diagnostic flips and whole-frame changes, not distinct-world FPS or
an A/B/A performance result. The interrupted pre-fix pair is not combined
with these runs.

The Vulkan backend's opt-in interval counters now have one completed
Vulkan-only run. It used the same executable and controls, with profiling and
capture disabled and `BRUTEFORCE_PERF_COUNTERS=1`. It reported 20.377
stationary flips/s (14.736 1% low) and 32.558 movement flips/s (19.123 1%
low); whole-picture movement changes were 32.584/s. This rebound from the
pair's 17.469 movement flips/s demonstrates substantial one-run variability,
not an improvement attributable to the counters. The frames remain
unreviewed and the run is not A/B/A or distinct-world evidence.

`bench.py` now pairs each `[PERF-VULKAN]` line with its immediately preceding
`[GPU-Vulkan]` interval report and records `end_flip` and `interval_flips`.
This line-order rule matters because an unmatched report must not shift later
counter intervals. Movement began at flip 7,956 and ended at 9,247. The three
complete 300-flip counter intervals ending at 8,400, 8,700 and 9,000 therefore
cover 900 wholly contained movement flips in 27,401.784 ms, or 32.845
diagnostic flips/s. The intervals ending at 8,100 and a hypothetical 9,300
cross the movement boundaries and are excluded; the run ended before a
9,300 report.

The measured CPU timings are nested:

| Counter scope | Time over 900 flips | Percent of interval | Relationship |
| --- | ---: | ---: | --- |
| Complete draw callbacks | 8,376.036 ms | 30.57% | inclusive top-level backend work |
| Texture preparation | 5,664.688 ms | 20.67% | inside draw callbacks |
| Exact texture snapshots | 4,819.236 ms | 17.59% | inside texture preparation |
| Exact snapshot comparisons | 669.062 ms | 2.44% | inside texture preparation |
| Gathered vertex-buffer copies | 152.164 ms | 0.56% | inside draw callbacks |
| Mandatory color readback | 3,708.859 ms | 13.54% | top-level; includes applicable waits |
| Submission waits | 1,083.083 ms | 3.95% | nested wherever a caller waits |
| Asynchronous report polling | 3,279.186 ms | 11.97% | top-level poll callback |
| Report completion | 2,826.854 ms | 10.32% | inside report enqueue/poll paths |
| Fence polling | 2,397.731 ms | 8.75% | inside report completion |
| Report enqueue | 109.924 ms | 0.40% | includes its completion checks |

Draw, readback, report enqueue and report-poll scopes account for 56.47% of
the interval when counted only at those non-overlapping top-level boundaries;
43.53% remains outside them. The nested rows must not be added to that total.
Detailed counters also add per-call clock and atomic overhead, so the
percentages identify mechanisms rather than predict an uninstrumented rate.

The three intervals copied 4,284,600,972 gathered vertex bytes but spent only
152.164 ms in the backend copies. In contrast, they made exact snapshots of
37,813,766,859 texture bytes and issued 12,637,369 report-poll callbacks,
including 8,059,232 fence-status polls. Framework-side vertex gathering is part of the unattributed remainder, so
this does not prove direct raw-stream fetch has zero value. It does show that
the measured backend copy is not the first target.

The first ordered optimization now defers only an asynchronous visibility
poll whose oldest report is still unassigned to a submission and younger
than the existing 0.25 ms flush deadline. Such a report cannot complete.
When the deadline is reached, the same poll flushes the recording slot before
checking completion. Assigned reports, report-ring backpressure, synchronous
visibility drains, submission waits and ordered guest publication retain
their prior paths. Periodic diagnostics expose cumulative `deferred report
polls`; detailed intervals expose `report_deferred`.

The game-data-free fixture deterministically places one queued report before
the deadline, verifies a poll neither submits the recording slot nor writes
the report, then ages that same report past the deadline and verifies its
exact stamp and sample count. The complete validation-enabled Vulkan fixture
passes on the NVIDIA RTX 5070 and AMD Radeon adapters with zero validation
errors. This proves the no-work guard and preserved completion semantics, not
a retail speedup; no additional manual route was run.

The subsequent exact-snapshot review found no safe elision mechanism to
implement. `gpu_guest_copy` uses checked `ReadProcessMemory`, then verifies
that memory layout, allocation and optional registered-bounds identities did
not change. Direct access or reuse of a stale per-frame copy would weaken
guard-page and concurrent-lifetime behavior. Windows write-watch also cannot
cover the main RAM, contiguous-memory and tiled aliases because the framework
uses shared file mappings rather than `MEM_WRITE_WATCH` `VirtualAlloc`
regions. Approximate hashes are not exact invalidation. Snapshot elision is
therefore deferred until the framework can provide exact write notification
or an equivalently strong mechanism. Multi-run A/B/A remains deferred until
M5, after native presentation makes acceptance evidence actionable.

### Vulkan pipeline creation in retail runs (F-V3 step 3, 2026-12-15)

This review re-read existing logs and launched no game run. The periodic
`[GPU-Vulkan]` line has always reported the number of graphics pipelines.
Four stored Vulkan runs from 2026-11-20 to 2026-12-02 were re-read, among
them the reduced D3D11/Vulkan pair, a sampled profile, a readback run and a
scale-2 run. They show the same shape. Startup and the movies use three
pipelines, or five at scale 2. The first in-game interval adds about 21 more,
consistent with level load. Play then adds a few in later intervals, for
example 24, 27, 28 and 30 at flips 9,600 to 11,400 of the reduced pair, and
the count settles at 30. No run approached the 256-entry table, so the table
size and its linear key lookup do not matter at this scale. The scene set
covered only the opening, menus and Basic Controls.

The logs only showed how many pipelines existed after each 300 flips, not
how long each one took to create. The backend now writes one
`[GPU-Vulkan-PIPELINE] created <n> at flip <f> in <ms> ms` line per creation,
which is at most 256 lines a run, and `bench.py` summarizes them as
`vulkan_pipelines`. In the validated synthetic fixture, 19 creations on each
adapter took 0.06 to 2.0 ms. Validation inflates these times, so they are
not retail costs. *Hypothesis, not yet measured:* only the handful of
creations after level load can cause a first-use hitch. The next Vulkan game
run supplies their retail times, and those decide whether a persistent
`VkPipelineCache` is worth having. The driver's own shader cache may already
hide them on a second launch; this has not been checked.

### Material index-word census and default-off run executor

The retained complete D3D11 audit report
`analysis\bench\v017-reference-diagnostics-20261111-002138\run02-d3d11-audit\gpu_audit.csv`
provides an independent Phase 5 census. Its generation is
`20261111-002138-a9dbc18a`, toolkit tree
`131abd8d1f4559bb36dba4391e4c644925cff5df`, and executable SHA-256
`f1bf8622df3b651af6747566b4628a1d8ca18d7a01a4c196df910124cb9f7844`.
The report was complete and included a confirmed post-window snapshot.

- `ARRAY_ELEMENT16`: 73,787,237 parameter words, expanding to 147,574,474
  indices.
- `ARRAY_ELEMENT32`: 115,904 parameter words and indices.
- Combined: 73,903,141 words and 147,690,378 indices, exactly equal to both
  `ARRAY_REQUESTED` and `ARRAY_BUFFERED`.
- No `DRAW_ARRAYS` method row was present.

This is material dispatch volume. It is not performance evidence: the
retained scene and presentation state were not reviewed for an attributable
comparison.

Patch 0046 (retired in the v0.19 rebase) adds exact
`RECOMP_PB_INDEX_RUNS=1` handling behind a default-off switch. The DMA/staged
and guarded-segment walkers batch only contiguous, non-incrementing
subchannel-zero `ARRAY_ELEMENT16/32` packet pieces. The executor leaves the
first initialization word scalar, preserves final method-register and exact
index-capacity behavior, expands 16-bit words low half first, and retains
scalar dispatch for GPU audit, other methods/subchannels, increasing packets
and every ineligible boundary. Packet, PUT, segment and physical-wrap limits
are not crossed by a run.

Synthetic validation covers scalar/run internal-state equality, inactive and
capacity-limited primitives, exact audit counts, CALL/RETURN, physical wrap,
packet and segment splits, staged walking, invalid values and fail-closed
streams. The three directly affected framework fixture groups passed 2/2,
4/4 and 9/9 CTests; the project pushbuffer fixture and structured benchmark
diagnostics passed. The fully provisioned project suite passed 972 tests with
WARP and the available hardware adapter, the framework tool suite passed 995
tests plus 134 subtests with two skips, and a fresh v0.17 reconstruction
applied the full stack and verified tree
`3e3ae3600802d2bf4446d86fc546322d60849047`.

No game, xemu or performance run was made for this implementation. A matched
CPU/D3D11 rendered-output comparison and a separate reviewed scalar/run A/B/A
campaign remain required. That campaign must hold
`RECOMP_GPU_TEX_INDEX=0` in both variants so the two Phase 5 candidates are
not combined. No Brute Force speedup is claimed.

### Isolated LTCG and AVX2 compiler profiles (build evidence only)

The supported Release profile remains unchanged. Two mutually exclusive,
default-off compiler profiles now apply only to the `bruteforce` executable's
sources and use separate build trees:

- `ltcg` uses CMake Release interprocedural optimization. The generated MSVC
  project records `WholeProgramOptimization=true`, and the first link reported
  a full LTCG compilation of 23,566 functions. Its 28,779,520-byte executable
  has SHA-256
  `77ee42a66fe417974aebf53c0ea42f73f71eadd02b19303df3a60a1023e2789a`.
- `avx2` uses Release `/arch:AVX2`; the generated project records
  `EnableEnhancedInstructionSet=AdvancedVectorExtensions2`. Its
  37,607,424-byte executable has SHA-256
  `090a4ab66256fc7378848a32d1a42943e89e56fc8d80c64580eabf590c3b0611`.
- The unchanged default executable is 37,578,240 bytes with SHA-256
  `9112b0f836f94c9ab87b23a4a83bfdde95acaf32b5dae4d62636893b627144bd`.

All three use generation `20261111-084222-7bdb6e56` and framework tree
`3e3ae3600802d2bf4446d86fc546322d60849047`. Profile metadata records the
exact compiler choice; the build helper rejects non-Release experimental
profiles, CMake rejects a combined LTCG/AVX2 configuration, and benchmark
collection alternates stable per-profile hashes while holding all runtime
performance switches off. Offline review requires the same generation,
toolkit, thread count, runtime environment and benchmark controls, plus
candidate-profile CPU/D3D11 correctness and headroom evidence.

This is build and harness evidence only. Neither compiler executable was
started, no retail or xemu run was made, and executable size is not a
performance or correctness result. `/arch:AVX2` narrows host compatibility.
Separate reviewed default/LTCG and default/AVX2 campaigns remain open and are
lower priority than the two existing Phase 5 runtime candidates.

### Synthetic D3D11 compatibility hardening

On 2026-10-30, a synthetic texture rewrite remained red when rewritten green
within one frame; another rewrite after 30 stable frames missed the old sparse
samples and remained green instead of blue. The renderer now compares saved
source and palette bytes on every ordinary texture-cache use. Retained
snapshots have a 128 MiB budget and evicted snapshots force an upload; the
budget excludes transient copies, decoded buffers and GPU resources. The old
approximation is available only through `RECOMP_GPU_TEX_CACHE_APPROX=1`, emits
a warning, and still misses those two synthetic rewrites. The new default's
CPU and memory costs have not been isolated by a controlled comparison; no
performance gain is claimed.

The framework's `NV097_SET_TEXTURE_PALETTE` definitions and the
[nxdk register reference](https://github.com/XboxDev/nxdk/blob/f8c52e4be65bab7d6e10455db8d86d69d232bbe3/lib/pbkit/nv_regs.h)
specify bits 2–3 as 256, 128, 64 or 32 entries, but the executor strips
those bits when populating `Nv2aTexture.palette`. These register definitions
do not establish behavior for out-of-range indices. The D3D11 renderer now
reads the raw stage register,
checks page readability and remaining size of known allocations, snapshots
only the programmed palette length, and validates all sampled level-0 P8
indices before upload. Its compute and software-texture decoders consume that
snapshot; the compute raw view has the programmed size. In synthetic scenes,
palettes ending at a no-access page work at all four lengths, in stages 0 and
1; invalid indices and a tracked short allocation stop with diagnostics.
Synthetic cube faces with mip/padding bytes outside the sampled level also
match the CPU decoder, and index, length and palette rewrites are checked.
The framework's CPU reference renderer is unchanged.

These are synthetic checks, not a title or NV2A hardware-equivalence result.
Out-of-range P8 hardware behavior is unknown, so the renderer reports it
rather than guessing. Page-rounded contiguous allocations and untracked
suballocations can hide object boundaries; `VirtualQuery` does not prove
ownership or prevent concurrent changes. Exact render-target aliases bypass
the ordinary cache. Guest writes racing snapshot/compare operations, the
framework CPU decoder's non-P8 guest reads, P8 aliases, and ABA races still
need explicit synchronization or tracking. The approximate mode can also
reuse an old, previously validated P8 texture after a guest rewrite.

Separate synthetic GPU vertex fixtures cover SHORT3/4, UBYTE3/4 and packed
11:11:10 normals in both raw and gathered streams, with all sampled GPU
vertices compared to the CPU interpreter. Relative-constant fixtures include
fractional address-register values and indices outside the interpreter's
constant range. CPU, CPU-transformed D3D11 and GPU-program D3D11 fixtures
compare culling disabled and enabled, front/back/both faces, the enable low
bit and triangle-strip winding. The focused selection passed 24 cases on
WARP and the default hardware D3D11 device; its adapter identity was not
recorded. The complete D3D11 suite passed 132 cases with both device modes
enabled. These are interpreter/renderer comparisons, not evidence of NV2A
hardware behavior or matched gameplay.

The culling fixture reproduced a diagnostic bug: after a batch culled on
both faces, vertex verification could compare the previous same-sized GPU
batch and report false differences. The D3D11 backend now invalidates the
saved verification batch on each draw attempt and logs a skipped readback for
a fully culled batch, which has no GPU vertex output. The fixture checks that
the skips occur and that subsequent visible draws still match. Culling remains
off by default.

[Microsoft documents](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-getdeviceremovedreason)
removed, reset, hung, driver-internal and invalid-call device reasons.
Renderer work, creation failures, readback, flip, keyed-mutex operations and
visibility polling now check device health and fail-stop with the operation,
result and removal reason. Mocked COM cases cover removed/reset/hung/driver
results, device-reported loss and a pending query; their synthetic completion
marker is not advanced after injected loss. This is not a real adapter
removal or TDR. Device/resource recreation, the separate framework presenter
device and loss races with guest-visible semaphore completion remain open.
[Microsoft's recovery guidance](https://learn.microsoft.com/en-us/windows/uwp/gaming/handling-device-lost-scenarios)
requires recreating the device-dependent resources; this renderer does not.

The tests below used the coordinated framework tree
`fe8216622a8195fd7a2531a7fc4f1f723f402aa3`, the synthetic XBE and generated
test textures, not retail game code. WARP and the default hardware D3D11
device were enabled; the fixture did not record the selected adapter identity.
The focused compatibility selection passed 44 tests. After adding three
guarded-range regressions, the full D3D11 run passed 100, and the separate
fence, pushbuffer, presentation and GPU-audit suites passed 50. An earlier
full run had 96 passes and one concurrent shader-cache publication failure
(Windows error 5); a subsequent publication fix and its bounded tests are
described in the [shader-cache section](#launcher-and-pixel-shader-cache).
No gameplay or performance campaign was run.

Reproduction from the project root (scratch paths remain under `build`):

```powershell
$root=(Get-Location).Path
$env:TEMP="$root\build\compat-hardening-scratch"; $env:TMP=$env:TEMP; $env:TMPDIR=$env:TEMP
New-Item -ItemType Directory -Force $env:TEMP | Out-Null
cmake --build .\build\compat-hardening --config Release --target bruteforce_d3d11_test --parallel 4
cmake --build .\build\compat-hardening --config Release --target bruteforce_fence_test bruteforce_pushbuffer_test bruteforce_present_test bruteforce_gpu_shared_present_test bruteforce_gpu_audit_test --parallel 4 -- /verbosity:quiet
$env:BRUTEFORCE_TEST_D3D11="$root\build\compat-hardening\Release\bruteforce_d3d11_test.exe"
$env:BRUTEFORCE_TEST_D3D11_HARDWARE='1'
$env:BRUTEFORCE_TEST_FENCE="$root\build\compat-hardening\Release\bruteforce_fence_test.exe"
$env:BRUTEFORCE_TEST_PUSHBUFFER="$root\build\compat-hardening\Release\bruteforce_pushbuffer_test.exe"
$env:BRUTEFORCE_TEST_PRESENT="$root\build\compat-hardening\Release\bruteforce_present_test.exe"
$env:BRUTEFORCE_TEST_GPU_SHARED_PRESENT="$root\build\compat-hardening\Release\bruteforce_gpu_shared_present_test.exe"
$env:BRUTEFORCE_TEST_GPU_AUDIT="$root\build\compat-hardening\Release\bruteforce_gpu_audit_test.exe"
python -m pytest tests\test_d3d11.py -q --tb=short --basetemp=build\compat-hardening-pytest10
python -m pytest tests\test_fence.py tests\test_pushbuffer.py tests\test_present.py tests\test_gpu_audit.py -q --tb=short --basetemp=build\compat-hardening-pytest11
```

Framework follow-up: preserve palette length in the generic texture state and
bound CPU P8 reads before considering an upstream fix. Existing P8 work
[#145](https://github.com/sp00nznet/xboxrecomp/pull/145) is merged, and
tracking index [#184](https://github.com/sp00nznet/xboxrecomp/pull/184) is
open, as checked on 2026-10-30; coordinate rather than creating a competing
contribution. The [UPSTREAM worklist](./UPSTREAM.md#local-patches-to-evaluate)
records the follow-up; no pull request was filed.

Known differences, by design: stencil is honoured on the GPU path and
ignored on the CPU path; depth is D24 rather than a float buffer. The
default texture paths sample level 0 on both renderers; the later opt-in mip
path below deliberately differs.

### Experimental mipmap sampling: synthetic evidence (2026-11-11)

The project D3D11 and Vulkan backends now share default-off
`RECOMP_GPU_MIPS`; `RECOMP_GPU_ANISO` was then D3D11-only (Vulkan gained it
on 2026-12-14, see [COMPLETED](COMPLETED.md#f-v-vulkan-as-a-first-class-renderer-choice)), and the CPU
rasterizer remains a level-zero reference. The original 2026-11-11 D3D11
change was generic synthetic work with no game, emulator or performance
campaign. The 2026-11-20 Vulkan extension adds the bounded title observation
below without turning the option into a default.

The Release synthetic D3D11 matrix passed 293 cases with WARP and an NVIDIA
GeForce RTX 5070 enabled (driver version query unavailable). Per device it
retained 140 base-level CPU/GPU decoder cases and four guarded short-palette
cubes, and added 40 mip-enabled compute/CPU decode cases checking each
exposed subresource (linear formats remain level zero). Additional native and
pytest cases inspect 2D and cube SRV subresources for swizzled, linear,
BC1/2/3 and P8, including tiny BC CPU fallback, a guarded odd-width packed-YUV
pair, declared-level capping, final face/level spans, short/unreadable chains,
palette changes, and same-frame lower-level rewrites. A final-level invalid
P8 index is rejected when exposed but is not sampled when mips are off.
The disabled path retains a safely bounded non-power-of-two level-zero CPU
swizzle; a malformed declaration whose Morton indices exceed its source span
is rejected rather than preserving the old out-of-bounds behavior.

Rendered synthetic 2D quads selected independently colored mip levels,
level-zero-only filters, integer and fractional clamps, positive and negative
bias, point/linear minification and magnification, stage-1 clamps, and
same-frame rewrites. At 2x physical scale the synthetic quads selected the
expected finer levels. A rendered cube sampled all six faces at a clamped
mip and observed a rewrite of the last face. The same fixtures run with GPU and
CPU texture decoders; enabled mipped textures retain exact cache snapshots
even if approximate caching is requested, including guarded fallback to
level zero. A render-target sample stayed at level zero, and existing
depth/stencil alias frames matched with mips off/on while multi-level aliases
were rejected. These checks cover known patterns, not retail textures or an
original-hardware oracle.

The validation-enabled Vulkan fixture passes on NVIDIA GeForce RTX 5070 and
AMD Radeon integrated graphics. It rejects an invalid option, keeps a
multi-level render-target declaration at level zero, forces a supplied 2D
lower level, detects a same-frame lower-level rewrite, and selects the
positive-X lower cube level through the NV2A 128-byte face stride. The full
D3D11 regression remains 244 passed and 150 skipped after extracting neutral
filter/LOD decoding.

Current Vulkan executable SHA-256
`8ab947dec007dfd852db9ceed4c3248faa438838e8776e3d69567d56244feeee`
completed only a stopped wrong-route retail probe. Before entering Join
Deathmatch it uploaded one six-level format `0x0E` BC chain from guest address
`0x81C68880`; no Vulkan validation or device failure was logged. The user's
roughly 7 FPS observation is menu-path data, not a controlled frame-rate
result. The legacy benchmark sent its fixed A presses while the logo and intro
movie files were open, so movies not remaining visible is expected script
behavior rather than playback evidence. No matched Vulkan mip frame was
accepted.

The implementation treats CONTROL0 min/max as unsigned 4.8 and the 13-bit
filter bias as signed 5.8, based on the public Nouveau NV30
[sampler encoding](https://github.com/Kenji-NX/mesa/blob/main/src/gallium/drivers/nouveau/nv30/nv30_texture.c)
and [register shifts](https://github.com/Kenji-NX/mesa/blob/main/src/gallium/drivers/nouveau/nv30/nv30_fragtex.c).
That is a plausible related-GPU interpretation, **not verified NV2A
behavior**. xemu v0.8.139's
[texture shape code](https://github.com/xemu-project/xemu/blob/aa54c34cae1c09410d74c69a44210a9867fe2d16/hw/xbox/nv2a/pgraph/texture.c)
instead treats the 12-bit clamp fields as integer levels and also limits the
shape using the maximum clamp. The implementations can therefore differ for
fractional or nonzero raw fields. Their cube spacing for declarations beyond
the natural 1x1 chain is also not established as equivalent; this backend
retains full declared face spacing while capping exposed levels. Resolve both
questions using matched frames or stronger hardware evidence before
default-enabling the option.

Linear and render-target aliases remain level-zero-only; depth/stencil
aliases reject multi-level declarations, with diagnostics. No missing levels
are generated. One title-supplied BC chain is observed, but target-scene
supply, VRAM use, cache cost, 4K image quality and distinct-world-frame
performance remain unmeasured. Future comparisons require reviewed matched
scale-1 xemu/CPU/D3D11/Vulkan frames and controlled same-generation A/B/A runs
with settings and frame counts recorded.

### Blood Wake-derived internal-resolution milestone

The renderer now adopts the generic physical-resolution architecture from
the pinned Blood Wake commit rather than continuing as isolated scale fixes.
`src/gpu/render_scale.c` is the single scale authority; the adapted
bilinear seed, box downsample and Catmull-Rom upscale passes now live in
`src/gpu/render_scale_d3d11.c`. Tracked
colour surfaces retain logical and physical dimensions, depth follows the
physical target, and native output changes advance a scale epoch. Guest
geometry and texture coordinates remain logical; viewports are physical,
while scissors, partial clears and inclusive window clips are mapped
explicitly.

The existing Brute Force presentation protocol was extended instead of
replacing it with Blood Wake's direct swap-chain ownership. Framework patch
0028 allows a keyed-mutex source whose dimensions differ from the guest
framebuffer and reports the window's current 4:3 picture. This retains
Brute Force's flip IDs, one-slot bound, pinned-framebuffer and PVIDEO
fallbacks, presenter-source capture refusal and mandatory guest readback.
The final shared pass copies matching dimensions, box-averages a larger
render or Catmull-Rom reconstructs a smaller render. Guest readback always
comes from a guest-sized GPU resolve.

Physical resizing initially exposed a backend-authority regression in the
synthetic AA clear sequence: recreating the colour resource from guest memory
discarded a full clear that existed only on the GPU. Scale-driven recreation
now migrates the previous GPU surface before releasing it. Scale-two fixtures
also established that raw D3D11 occlusion counts grow with physical area;
sync and async reports now normalize each query by its physical/logical area
ratio and retain the guest counts.

The reported blank 4K opening movies exposed the opposite authority boundary.
Retail traces opened `MGS_Logo_Final.bik`, `DA_Logo_Final1.bik` and
`Intro_Montage.bik` while the D3D11 statistics reported hundreds of clears but
zero draws. Temporary PVIDEO-bank instrumentation recorded no submitted
overlay frame. These are observations that the linked Bink path writes the
guest colour surface directly; the earlier PVIDEO colour-key explanation was
not supported.

Before the fix, the scaled backend published its GPU-only cleared surface and
then read it back over the CPU-decoded pixels. The D3D11 backend now retains a
logical guest shadow per colour surface, mirrors full GPU colour clears into
guest memory, and detects subsequent CPU changes. It uploads a changed logical
image before the first GPU overlay draw or at flip, scaling it into the
physical render target before shared presentation. If a later guest write is
detected while unresolved GPU colour work exists, the backend reports a
conflict and preserves the GPU frame rather than silently overwriting it.

A 4.5x hardware run captured a visible Microsoft Game Studios frame after
386 guest uploads in 392 flips, with zero conflicts and 156 accepted shared
submissions. Longer isolated runs captured a visible Digital Anvil logo and a
frame from `Intro_Montage.bik`; every ten-second report continued to show zero
conflicts while the Bink sequences contained zero GPU draws. A separate
scale-1 run retained visible movie output. These are guest-window captures,
not an independent unobscured swap-chain capture, but the changed logical
frame is uploaded before the same physical texture is submitted to the shared
presenter.

The launcher offers Native, 2160p, 1440p, 1080p, 720p and 480p, with 480p
still the default. Scaled modes enable shared presentation automatically.
The existing experimental depth and packed-stencil aliases are rejected when
scaling is active because their guest-layout seed, snapshot and sampling
semantics are not defined at physical resolution. Scale 1 keeps the prior
resource and readback paths.

The Release fixtures and main executable built successfully. The complete
D3D11 matrix passed 190 tests with hardware coverage enabled; the WARP-only
selection passes 123 and skips 67 hardware cases. It includes
scale-two render-to-texture, guest-sized readback, partial clears, window
clips, resource migration, synchronous/asynchronous visibility, native-mode
fallback and explicit output, incompatible-option rejection, the HUD-safe
near-plane split, and CPU-written frames with and without a later GPU overlay
at scale 1 and scale 2. The
presentation fixture and shared-presenter WARP case passed; its hardware case
also passed, and all 17 launcher tests passed. After relinking the final
executable, the integrated hardware-enabled selection passed all 639 tests.
The verified framework tree is
`9bec55267a19bf1fa54320274cb073d785a8d411`.

These synthetic results and bounded opening captures do not establish retail
gameplay image equivalence, performance, VRAM headroom, mip/LOD behavior or
output on a native 4K display. No matched gameplay campaign was run. In
particular, this milestone does not explain or fix the user's reported
roughly 6 fps with the default 480p launcher settings.

### Blood Wake feature review and true-widescreen investigation

This was a source and static-executable review, not a widescreen
implementation or runtime validation. The original Blood Wake evidence is
from public release v0.2.4 at commit
[`e631eddd`](https://github.com/minimalice92/bloodwake-recomp/tree/e631edddfe56d22344e9f696923aeb6d78a9e7ba);
the Brute Force evidence is from North American retail generation
`20261030-142754-81f8c6e6`.

On 2026-11-10, a second source-only review compared that recorded baseline
with public Blood Wake v0.3.3 at
[`62923407`](https://github.com/minimalice92/bloodwake-recomp/tree/6292340705d9b863351a45ba160174a346a81688),
exactly ten commits later and covering releases v0.2.5 through v0.3.3. The
current source still fingerprints xboxrecomp
`f0f8a461496a4f23d9b0aeaa284b8d70ba7ab82b` (v0.16.0), so it is prior art,
not a newer framework base than Brute Force's then-v0.17.0 integration. The public
commits are large private-repository synchronizations; release-note
performance and completion claims were not independently reproduced. The
recorded adaptation checkout remains at `e631eddd`; `62923407` was inspected
in a temporary worktree only. No game-derived code, captures, payloads, or
new Blood Wake code were added to the repository.

#### Blood Wake's end-to-end design

Blood Wake implements genuine Hor+ widescreen rather than stretching a 4:3
frame. Its
[`bw_widescreen.c`](https://github.com/minimalice92/bloodwake-recomp/blob/e631edddfe56d22344e9f696923aeb6d78a9e7ba/src/bw_widescreen.c)
chooses a picture aspect from 4:3 through 2.39:1 and defines
`k = picture_aspect / (4/3)`. The mode requires its D3D11 renderer. The title
and menu boot remain 4:3 inside the wide window, while gameplay uses `k`.

The implementation coordinates all of these parts:

- A title hook widens only the left and right off-centre projection planes.
  Vertical field of view and depth terms are unchanged.
- Camera culling data is widened to match. Separate title hooks enlarge the
  static-world cell walk so objects newly inside the side regions are
  considered before ordinary per-item frustum tests.
- World-to-screen x coordinates are expanded around the view centre so
  reticles and other projected markers continue to align with the widened
  world.
- Exact overlay-flush and movie-quad functions emit tagged
  `NV097_NO_OPERATION` methods into the guest pushbuffer. A carried executor
  callback delivers those markers to the backend in draw order. Marked HUD,
  text and movies are therefore distinguishable from transparent 3D that
  happens to share an overlay layer.
- Only title-known device targets (`640x480` and the horizontally
  anti-aliased `1280x480` target) become physically wider. Shadow,
  reflection and other off-screen targets keep their original aspect.
- Guest positions remain in 640-wide logical units. Wide 3D uses the normal
  x mapping and fills the physical target. Marked 2D uses
  `x' = x/k + c(1 - 1/k)`, where `c` is the current view's NDC centre, which
  preserves its proportions and pillarboxes it inside each split-screen
  view. Full-view fades, flashes and screen-copy backdrops are classified
  separately and may deliberately fill the wide view.
- Guest readback still receives the centred 4:3 portion at the original
  guest dimensions. Presentation uses the wide source aspect. A missing 2D
  end marker cannot poison later frames because the backend clears the state
  at every flip.
- Moving HUD panels to the outer screen edges is an optional, later
  title-layout feature; it is not required for correct Hor+ geometry.

The public source has no standalone widescreen fixture or CI workflow, and
some classification is explicitly title-informed. Its exact hook addresses,
camera structures, launch-data rules, world grid and HUD layouts cannot be
copied to Brute Force. The reusable pieces are the aspect authority,
logical/physical target split, per-view x remap, ordered metadata protocol,
centred readback and aspect-aware presentation.

#### Brute Force static evidence

The title's `XGetVideoFlags` equivalent at guest `0x002F2AF6` queries
`XC_VIDEO` (index 8), shifts the returned DWORD right by 16 and masks it with
`0x5F`. The selected framework currently returns its widescreen and HDTV
values in the low bits, so this wrapper observes zero. Static review of its
direct readers found compatibility use of bit `0x40`, but no test of the
widescreen bit. Correcting the framework's EEPROM layout is therefore a
generic bug candidate, not a native-widescreen switch for this title.

The central perspective builder at `0x0006EE30` has two direct callers,
`0x0006BE90` and `0x0006D240`. Its matrix has the conventional relationship
`m00 = cot(half_fov) / aspect` and `m11 = cot(half_fov)`. Static
interpretation of the camera state used by the surrounding routines is:

- `+0x14` and `+0x18`: stored half-FOV values in degrees;
- `+0x24` and `+0x28`: horizontal and vertical half-FOV tangents;
- `+0x2C`: aspect ratio.

`0x00172CA0` explicitly restores `4/3` and derives the vertical tangent from
the horizontal tangent with a `0.75` multiplier. `0x00172D70` updates aspect
and recomputes the vertical tangent. This is strong evidence for a Hor+
camera path: preserve the vertical tangent, multiply the horizontal tangent
and aspect by `k`, then let the title rebuild its dependent camera state.
It is not yet evidence for the correct hook boundary, every camera class, or
complete culling. Patching only the final projection matrix could render the
wider geometry while the title still omits objects outside its 4:3 culling
volume.

The current D3D11 backend has a separate but compatible foundation:
guest-logical coordinates, physical resources, scaled viewports, shared
presentation and guest-sized resolves. Its current scale `S` changes width
and height uniformly, however, and the presenter's output-size query is
hard-coded to a 4:3 picture. There is no ordered 2D/3D classification path.
Simply widening a target now would stretch HUD and movie draws and would not
define the guest readback crop.

#### E1 camera-trace implementation

The central perspective builder now has a default-off title wrapper.
`BRUTEFORCE_CAMERA_TRACE=1` emits one JSON object per selected call to
standard error. `BRUTEFORCE_CAMERA_TRACE_LIMIT` bounds the process-wide
output to 1-4096 records (default 256), and
`BRUTEFORCE_CAMERA_TRACE_EVERY` samples every 1-1,000,000 calls (default 1).
Invalid values abort explicitly rather than silently changing the trace.

Each record contains the return/caller address, entry registers and
arguments, the input and generated output matrices, and safely read
candidate owner, camera-state and viewport values. Fields derived from the
static interpretation above are named `hyp_*` or `*_candidate`; an unreadable
or inapplicable field is `null`. The trace therefore preserves the
observation/hypothesis boundary and does not claim that a candidate structure
owns the active view. Guest addresses and state remain local diagnostic data.

The wrapper invokes `sub_0006EE30_gen` exactly once and emits only after the
generated body returns, so disabled and enabled modes retain its guest
register, stack and matrix results. Synthetic direct/indirect dispatch,
caller classification, safe-read, sampling, output-bound, invalid-setting
and state-equivalence coverage passed in a 104-test focused selection.

The fresh v0.17 A1/E1 diagnostic sampled every tenth call and emitted 774
records, from builder call 1 through 7,731, without reaching its 4,096-record
limit. Every sampled return was `0x0006BFA2`, identifying direct caller
`0x0006BE90`; static caller `0x0006D240` did not appear. Four parent return
addresses were observed: `0x00177E34` (557 records), `0x0006C578` (110),
`0x00177DBC` (66), and `0x000DA3E4` (41).

All 774 input and output matrices were readable and changed across the
generated call. The candidate owner path came from `EDI` in every record.
Candidate class vtable `0x003A2640` appeared 539 times and `0x003A2868`
appeared 235 times; both used candidate interface vtable `0x003A2810` across
six candidate state addresses. The hypothesis-labelled horizontal half-FOV
values were 35 degrees (602), 40 degrees (98), and 45 degrees (74).
Candidate aspect values were about 4:3 in 537 records, about 1.87683 in 235,
and one each near 1.73442 and 1.41280. These are safely read bit patterns
under the static field interpretation, not proof that each candidate owns the
display camera. The same candidate viewport getter and disabled flag appeared
throughout; its units, scene role and relation to the absent caller remain
unverified.

This route therefore supplies runtime classes for one caller but does not
complete E2. Menus, movie/cutscene identity, the second caller, frustum
rebuilds, projected markers and object/world/effect culling still need
operator-classified coverage. Split-screen caller and layout classification
are explicitly deferred and are not part of E2.

#### Hor+ implementation safety review

Read-only inspection of North American retail generated code
`20261111-002138-a9dbc18a` shows that the observed parent returns
`0x00177DBC` and `0x00177E34` are two calls from `0x00177D50` to
`0x0006BE90`: the latter call reuses values saved from virtual getters
earlier in the routine. Their scene meanings remain unclassified, so neither
the parent returns nor the candidate viewport identify safe single-player
gameplay. On some paths `0x0006BE90` calls `0x0006C840` before invoking the
perspective builder. That routine uses the candidate angle/tangent fields to
construct plane-like values; their complete visibility role is a hypothesis.
After the builder returns, `0x0006BE90` can also modify the matrix using the
candidate rectangle before passing it to `0x0036F610`. A final-matrix change
alone is therefore not evidence of synchronized culling or view ownership.

The 4:3 `picture_size` helper used by the current output query returns
1280x960 for both a 1280x960 client and a 1600x960 client. A 16:9 fit would
instead be 1280x720 and 1600x900 respectively; a 64:27 fit would be
1280x540 and 1600x675. Thus the query loses information needed to size a
wide picture. Shared-frame selection can also fall back to CPU pixels after
the guest has built its projection. A viable implementation must bind
projection, source dimensions, resize epoch and actual presentation
fallback coherently; a cached requested aspect does not establish that.

The Release synthetic camera and presenter fixtures passed 59 pytest cases
with WARP and the default hardware adapter enabled. They verify trace state
equivalence with stub-generated perspective-shaped matrices, unchanged
orthographic/degenerate inputs and a split-shaped candidate viewport, plus
the 4:3 output-size collision and WARP and hardware shared-frame fallback
protocol. They do not establish title scene classification or test a Hor+
mode. A separate 42-case WARP/hardware selection of existing 4:3 scale
fixtures passed stale-proposal, native resize rollback/retry and flip
fallback cases; it does not exercise a wide-frame epoch. No emulator or
retail run was performed for this review; the existing renderer and 4:3
presentation remain unchanged.

#### Required Brute Force boundary

A first functional mode must be opt-in, D3D11-only and default to unchanged
4:3. It needs all of the following as one correctness feature:

1. An aspect factor `K` independent of render scale `S`.
2. Runtime classification of both perspective-builder callers and the
   camera update path across supported single-view gameplay, menus, movies
   and in-engine cutscenes.
3. Hor+ projection plus matching frustum/object/world visibility. Projected
   HUD markers need an equivalent correction if the title uses them.
4. A runtime census that identifies which full-screen colour/depth targets
   may widen; arbitrary render-to-texture, glow, shadow and reflection
   targets must not inherit the display aspect.
5. Title-specific markers around verified 2D and movie submission
   boundaries, delivered by a generic executor/backend metadata hook.
6. Per-view 2D remapping, including explicit treatment of full-view fades,
   and copied scene backdrops.
7. Centred guest-sized readback and a wide shared presentation source.
   Frame dumps, frame statistics and any guest surface readers continue to
   receive their documented 4:3 guest view.
8. An unchanged CPU 4:3 reference. First validate 4:3 A/B/A, then 16:9 and
   21:9 at matched scenes and scripted input. List side-region geometry,
   culling, effects, HUD and movie differences rather than hiding them.

Split-screen widening, reference capture, layout classification and
performance validation are deferred. They are not part of this first
functional boundary, and single-view evidence must not be presented as
split-screen support.

The implemented first slice is diagnostic only: the opt-in trace records
bounded call-site and camera-state candidates without changing matrices.
The current supported generation contains this trace. Any future change to it
requires regeneration because `recomp_manual.c` participates in the
generated-source fingerprint. The remaining classification and rendering
gates above are not satisfied.

#### Blood Wake v0.2.5-v0.3.3 refresh

The following assessments are based on the public source at `62923407`, not
on runtime validation in either title:

| Change | Source observation | Brute Force assessment |
| --- | --- | --- |
| Foreground-only display-awake policy (v0.3.3) | The Windows framebuffer thread calls `SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED)` only while its top-level game window is foreground and not minimized, and releases the hold in the background, on minimize, and on close. The behavior can be disabled and unattended runs leave the display timer alone. | Strongest small generic candidate. A framework adaptation should use a default-off `RECOMP_*` switch, preserve foreground/minimized/close behavior, report API failures, and have a Windows fixture that substitutes window state and execution-state calls. Exact upstream PR/issue searches found no equivalent through 2026-11-10. No patch was added during this review. |
| 64-bit `MMX_PMADDWD` intermediate sum (v0.3.3) | Blood Wake patches the helper so each adjacent signed-word product pair is summed in 64 bits before retaining the low dword. | Present since xboxrecomp v0.17.0 and in the current v0.18 base, with dedicated `mmx_pmaddwd`, broader integer, and helper tests. Do not carry a duplicate patch. |
| Native fixed-function and point-sprite drawing (v0.3.1) | The extended backend contract now offers fixed-function batches as raw or gathered inputs plus matrices, lighting, fog, and material state. Point batches can remain as points through the vertex shader and expand in a geometry shader. The CPU routes remain references and fallbacks. | Adapt individual optional contracts, not Blood Wake's renderer core wholesale. Brute Force already runs eligible vertex programs on D3D11 but still transforms fixed-function batches on the CPU and rejects primitives below triangles. Its partial retail audit saw 174 line-list requests and no points; point sprites do not repair that known line gap. First census fixed-function cost and establish visible point use, then add CPU/GPU parity fixtures before any default change. |
| Load-time vertex-shader preparation (v0.3.1) | A title wrapper observes every `D3DDevice_CreateVertexShader` during Blood Wake's known boot groups, generates raw, gathered, point, and fixed-function variants, and compiles them into the persistent cache on workers without touching the device. First use finds cached bytecode or explicitly waits/falls back. | Promising startup-hitch work after the existing cache is accepted. Brute Force currently persists combiner pixel shaders only and lets a new vertex program fall back to CPU transformation while its worker compiles. It must discover programs through Brute Force's own title routes or a generic backend feed, preserve compiler/source identity and explicit failures, and prove that warm-up does not alter output. Blood Wake's wrapper addresses and shader groups cannot be copied. |
| Audio-device recovery, MMCSS, and WASAPI output (v0.2.5-v0.3.0) | A normal-priority COM worker rebuilds a lost or changed output device away from the frame thread; sound workers join MMCSS; v0.3.0 adds shared-mode WASAPI output. | Useful generic prior art, but deferred with the rest of audio. Brute Force's current framework XAudio2 path has no comparable rebuild worker, while the listening-quality gate remains unresolved. A future adaptation must keep device-loss and shutdown errors explicit, preserve a reference output, test concurrent rebuild/close, and measure latency and continuity rather than assuming WASAPI is better. |
| Native DSP engine and bit-exact hot loops (v0.3.0) | Blood Wake translates the GP/EP programs to native x64, keeps interpreter comparison paths, and specializes HRTF and resampler loops while preserving integer results. | High-effort future optimization, not a current fix. Brute Force already has an experimental GPL xemu interpreter and an unresolved narrow/crackly Accurate mode. Resume only after the listening gate identifies a DSP-side defect or performance need. Preserve GPL notices and require interpreter lockstep over representative programs. |
| Just-in-time frames, present pacing, and process QoS (v0.3.1-v0.3.3) | The latency mode coordinates Blood Wake's title-specific high-frame-rate walk with present slots, GPU limits, measured pass work, and a process QoS/timer policy. | Do not transplant. Brute Force has no established high-frame-rate title mode, and its performance plan forbids weakening PFB flush, semaphore, report, or flip holds. Revisit only after native distinct-world-frame cadence and the existing event-driven wait work are established, with each wait and ownership boundary preserved in fixtures. |
| CPU-written loading-screen upload and device recovery | Blood Wake restores CPU-written loading imagery to the GPU path and rebuilds graphics resources after device loss. | The loading/movie case is already covered by Brute Force's logical guest shadow and scaled GPU upload path. Graphics recovery is not: Brute Force intentionally stops on removal rather than claiming pending work completed. Recovery remains a separate ownership and synchronization design, not code to import opportunistically. |
| Clang DSP trace stub (v0.3.2) | The xemu shim adds a no-op `trace_dsp56k_execute_instruction_disasm(...)` macro so the DSP sources compile with Clang. | Concrete and portable, but Brute Force is currently Windows/MSVC-only and has no failing Clang build. Add it with the existing GPL shim notice if a supported Clang or non-Windows DSP build is introduced; it is not an immediate runtime feature. |
| API-neutral renderer core, HDR/EDID handling, and future D3D12 work | Blood Wake moved shared renderer policy into `src/gpu/core/`, hardened HDR monitor-data handling, and prepared API-neutral ownership. | The refactor is design evidence for the accepted Vulkan/D3D12 migration, not code to transplant wholesale. Extract only behavior proven generic by D3D11 and a second backend, preserve Brute Force's surface, readback, scaling and synchronization contracts, and keep HDR deferred while brightness/bloom equivalence is unresolved. |

#### Earlier Blood Wake candidates that remain open

| Candidate | Brute Force assessment |
| --- | --- |
| Persistent shader-cache warm-up | High-value next step after the existing cache is accepted for normal use. Blood Wake's earlier hidden-scene warm-up and current load-time vertex-program preparation are two distinct discovery methods. Brute Force can reuse the concept and its own routes, but not Blood Wake's launch-page offsets, scene list, wrapper addresses, or shader groups. Warm-up failures and cache identity must remain explicit. |
| Event-driven short waits, idle NV2A sleep and segment-at-a-time walking | Potentially high performance value. Blood Wake preserves the flush acknowledgement and wakes the waiter promptly instead of skipping it. This overlaps the existing pipeline plan, but is synchronization-sensitive and needs executor fixtures plus matched A/B/A measurements. |
| Mip upload followed by anisotropic filtering | Potential visual value for scaled output, in that order. Blood Wake enables anisotropy only for eligible mipped samplers. Merged [sp00nznet/xboxrecomp#253](https://github.com/sp00nznet/xboxrecomp/pull/253) is CPU-rasterizer filtering without mip levels and does not implement the D3D11 path. The new project path is synthetic-tested and default-off; title/reference gates remain open. |
| Original/enhanced fix registry and generated settings schema | Useful release-engineering patterns, but lower priority. Brute Force already has default-off `RECOMP_*` experiments and a table-driven launcher; an edition boundary becomes valuable only when a coherent enhanced preset and save-compatibility policy exist. |
| Pinned build-from-disc pipeline, expected toolkit tree, profiler and GPU audit | Already present in equivalent or stricter form. Brute Force verifies the retail XBE, generation inputs and patched toolkit tree, and has adapted the profiler and audit. |
| Persistent host window across title self-reboots | Conditional. It would improve continuity only after Brute Force's real self-reboot flow is exercised and shown to need it. |
| MSAA, FXAA and higher-precision targets | Conditional after G4 and the wide/readback path are stable. MSAA changes target and resolve ownership; FXAA can soften HUD text; precision changes need matched visual evidence. |
| Gamma, bloom, sharpening, AO, HDR and OLED care | Do not import as a quality bundle. Only the title's own captured nonidentity gamma ramp is a current hypothesis. The other effects deliberately change the authored picture while Brute Force still has unresolved brightness and bloom differences. |
| High-frame-rate interpolation, draw-distance hooks, split-screen detail restoration, HUD-edge relocation, water rewrites and game fixes | Predominantly title-specific. Reuse investigation methods, not Blood Wake addresses or structures. HUD-edge relocation can be reconsidered after base widescreen is correct. |
| Sinc resampling, makeup gain/limiting, surround and low-latency audio | Separate, deferred audio work. The relevant APU/DSP files carry LGPL/GPL obligations and Brute Force still has an unresolved listening-quality gate; lowering buffering now would conflict with observed scheduling gaps. |

Blood Wake's project-owned widescreen and tooling files are MIT-licensed.
Its carried xboxrecomp files retain their own MIT notices, while patched APU
files are LGPL-2.1-or-later and most of its vendored xemu DSP is
GPL-2.0-or-later. Existing project attribution already covers adapted
generic code from `e631eddd`. No code was copied from `62923407`, so
`THIRD_PARTY_NOTICES.md` did not change. Any future adaptation from that
revision still requires a corresponding notice update; title code, generated
C, assets and captures remain local.

## 2026-11-20 upstream integration review

This section records source and metadata review, not Brute Force runtime
validation. Upstream xboxrecomp v0.18.0 was released at
`37b61d589168adee3680fabd51805ee81427bf07` with tree
`d93bc9f25a901650ce0390493893da3454cca3f1`. Its release notes report 1,023
tests passed, one skipped, and 6,368 conformance vectors with no mismatches;
those are upstream results and were not rerun locally during this review.
At the time of this review the project toolkit and executable remained on
v0.17.0. The later framework-only v0.18 milestone is described above; its
retail executable remains unvalidated.

| Area | Observed upstream change | Brute Force decision |
| --- | --- | --- |
| Build-from-disc safety and generation cost | v0.18 rejects XISO names that could escape the extraction directory (#322) and reports 34-39% faster discovery from decoded-instruction reuse (#336), at about 1 GB more peak memory in upstream measurements. | Adopt through the v0.18 base upgrade. Re-run the supported disc pipeline and record Brute Force generation time and peak memory; do not present upstream title measurements as local performance evidence. |
| Discovery and lifted code | #275, #324-#329, #333, #338 and #339 change direct-jump resynchronization, signatures, RTTI bounds, SSE/x87 lifting, seed caching and jump-table measurement. #329 also turns remaining silent SSE/x87 fallbacks into explicit unimplemented reports. | Regeneration is mandatory. Compare identified functions, generated-source fingerprints, unresolved calls, untranslated sites and newly surfaced `RECOMP_UNIMPL` entries before accepting the new executable. No claim is made yet that any of the current 11 untranslated sites is fixed. |
| Kernel and memory | #268, #286, #330, #331 and #337 change heap splitting/order, RAM physical naming, virtual alignment and reused contiguous-page protection. | Adopt as correctness fixes, but run the full memory/APU/USB fixtures and retail startup/gameplay smokes because allocation addresses and physical identities can change. #286 requires a real external-DSP rebase rather than carrying the old last-translation tags. |
| CPU-reference NV2A | #332 marks a colour-cleared linear surface as drawn; #343 draws RHW-zero 2D quads and follows hardware infinite-fog behavior. | Adopt with the release and keep the CPU path as the reference. Re-run movie/menu/HUD frames and matched CPU/D3D11 captures; these fixes do not waive the existing GPU ownership or scaling gates. |
| Audio | #334 makes voice-field writes atomic, #340 rotates idle-voice traps, and default-on #341 paces one 32-sample frame at a time. #342 adds default-off `RECOMP_APU_SSL_ADVANCE=1`. Open #344 proposes six Windows buffers. | Adopt #334/#340/#341 with the base, leave #342 disabled, and do not cherry-pick #344. Brute Force already selects eight buffers and patch 0034's three-quarter low-water mark. Re-measure that combination before deciding whether patch 0033's highest-priority worker is still needed, then repeat the deferred listening gate. |
| Deterministic x87 hooks | #335 adds default-inactive `RECOMP_PORTABLE_MATH`. | Carry the capability but do not enable it: this project has no netplay, rollback or cross-host bit-determinism requirement. |
| Narrow DIV/IDIV | PR #315 is marked merged, but release commit `1ce3d64b4385a41179b76e92e361f23fd2cb1c61` reverts it because its own native Windows 16-bit `IDIV` test failed. | Keep it excluded. The release does not contain the change, matching the earlier 2,643-mismatch rejection. |

A disposable application-only rebase found that 39 of 43 local patches apply
unchanged to v0.18.0. Review edits were needed for 0030 (physical aliases),
0033 (the reshaped APU worker), 0041 (heap and memory regression changes) and
0042 (an adjacent CMake test registration). The remaining patches then
applied, producing provisional index tree
`c549a8ebd6ca5bca31072737153e811014cd1ec2`. This is compatibility evidence
only. The review checkout intentionally did not resolve 0030's title-side
external-DSP contract, and no build, fixture, generation or retail run was
performed on that tree; it did not replace the expected toolkit tree. The
later synthetic rebase and its actual expected tree are recorded above.

Blood Wake was also rechecked. Public `main` and release v0.3.3 are still
`6292340705d9b863351a45ba160174a346a81688`, with no commit after
2026-11-08. Closed issue #6 requested direct launch and mentioned two local
cache directories, but it supplied no code change or verified cause. There is
therefore no new Blood Wake feature to import beyond the already recorded
v0.2.5-v0.3.3 prior art, and no third-party notice changed.

## Earlier v0.17 and reviewed performance baselines

Reference generation `20261111-002138-a9dbc18a` was the first supported
v0.17 executable on the tree recorded above. One audio-off, four-thread CPU
run and one D3D11 run used the legacy isolated-save movement route. Both
reached the scripted world, stationary hold and movement window without a
retry. The CPU route reached the world at 93.61 seconds and reported 1.856
stationary flips/s, 2.002 movement flips/s and 2.027 whole-frame changes/s.
D3D11 reached it at 93.97 seconds and reported 8.422 stationary flips/s,
11.846 movement flips/s and 11.871 whole-frame changes/s. Neither run matched
a known black hash. Their 81 and 475 movement frames remain unreviewed, so no
figure is distinct world FPS. The runs used different renderers only once
each, omitted profiling and captures, and are a bring-up check rather than an
A/B/A performance comparison.

Those two run logs contain no reached generated stub,
untranslated-instruction hit, ICALL failure, renderer-device error or crash.
They do retain expected filesystem diagnostics such as the `NtFsControlFile`
stub and absent optional cache/content files; those did not stop the route.
Neither run enabled the retail camera trace.

The supported **reviewed comparison baseline** remains old generation
`20261103-145850-21e3091e`, built in Release against xboxrecomp base
`f0f8a461496a4f23d9b0aeaa284b8d70ba7ab82b` and verified patched tree
`25a2a713738b7aabb1c21ef6720765ff93ccffea`. Its executable SHA-256 is
`0bd6a9835ebc411fb757ea510fb15dee4e4848b700ea6afef2e78a85d8904328`.
An earlier Phase 4 candidate is generation `20261103-174033-74f83d80`, toolkit
tree `00079980c26aecf07a3686fa9912112f3b122649`, executable SHA-256
`7e093b1273c850e14093c389f302ef9bfe00de5f49f8921a54c83dff84f19182`.
Both report 12 unresolved call targets and 34 untranslated instruction sites.
That candidate has one successful enabled movement smoke but no
reviewed alternating comparison, so it does not replace the baseline evidence.

The reviewed default and sync/async camera-pan campaigns use that exact old
baseline generation. The focused benchmark, control, reviewed-world and
matched comparison suite passes 83 tests. An earlier v0.17 integration passed
992 framework tests with two skips, five focused framework fixture groups,
and 632 project native/WARP/hardware tests with 23 hardware or platform skips
before the new camera/audit diagnostics. Its integrated focused selection
then passed 158 tests with three skips. These historical results do not
establish G4 or physical presentation. The final integrated matrix and Phase
4 post-fix checks are recorded above. For current commands, see
[DEVELOPMENT.md](./DEVELOPMENT.md#tests).

Open work includes broader gameplay and input, physical controllers, audio,
graphics compatibility, unresolved calls and instructions, and safe device
reset behavior. Vulkan now has an explicit base and CPU-transformed
pixel-pipeline backend but remains outside the launcher default and lacks
broad retail parity and native presentation. D3D12 and production automatic
selection are not implemented.

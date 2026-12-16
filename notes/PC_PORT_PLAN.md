# Glover native x64 PC port — detailed execution plan

Status: in progress, 2026-12-16. The W1 build skeleton, the W3/W4 ROM asset
layer, the host EEPROM save backend, shared user-data paths, scripted plus
optional SDL3 host input with config.ini bindings, debug/stdio redirection,
the native OpenGL renderer, native audio runtime/mixer, and headless
game/level logic plus graphics-pass bring-up are implemented under `port/`
(see [`../port/README.md`](../port/README.md)): all 48 levels run 1,200 frames
and the front end runs 2,400 frames; 25 CTest tests pass.

Dynamic presentation (2026-12-16): `--game --window --interpolate` follows
the window's display refresh; `--fps N` overrides it. The VI clock drives
game updates and audio independently of the presentation deadline. Two
native draw snapshots retain transforms, dynamic vertices and render state.
Match actor/node/batch identities across sorting changes, interpolate
world-space eyes and shortest-arc rotations, and redraw the latest visible
set. This costs one logic tick of visual latency; no simulation or draw-side
game effects run on intermediate presentations. The original presentation
rate remains the default. ROM-free pose and offscreen GL tests cover angle
wrap, camera motion, reordered sprites and scene changes.

Enhancements menu + true widescreen (2026-12-16): Options gains a
port-only `ENHANCEMENTS...` row opening Display/Camera/System sub-pages
(new MENU_ENH_* states appended port-only in menu.c's table; one handler
set in options.c branches on gMenuState, capsules repositioned behind
each page's rows). Settings live in `port/runtime/settings.c` over the
`[enhancements]` section of config.ini (whole-file save in
input_config.c preserves bindings): interpolation mode/rate, texture
filter, upscale filter, fullscreen, widescreen, camera auto-turn,
sensitivity, mute, plus the existing right-stick keys. Camera rows other
than the right-stick toggle are SKIP-greyed while it is off; auto-turn
scales camUpdate's run/idle turn through `portCameraAutoTurnFactor()`
(0.35 reduced, 0 off; shared camera.c change is four guarded multiplies).
CLI flags became session overrides (`presentation_hz` -2 = settings).
Widescreen (port_gfx) is unlocked aspect: FBO width follows the window
at 240 lines, perspective x rescaled by (4:3)/aspect, menus centred on
a 320-wide safe area, wallpaper right-aligned and HUD corner-anchored;
the blit fills the window; enabling it grows the
window to 16:9. Verified by scripted windowed runs (menu toggles persist
to config.ini; hub at 427x240) and extended config/camera unit tests;
22/22 CTests pass. Cursor fix: the Enhancements items were all x=30, so
the glob01 cursor sat over the GLOVER logo far from the centred rows;
they now sit 18px left of the row text's left edge and 8px above its
textPrint y (the title/slots items' 12-18px / 4-12px pattern), recomputed
per tick from textWidth in enhRow as slotSelUpdate recomputes its slot
item, since values change length; the Options ENHANCEMENTS item moved
92 -> 39 for the same reason. The Options ENHANCEMENTS row also has its
own fifth wavy capsule at gFgObjs[5] (world Y -27, between SFX and
CREDITS): menu.c's swing rig is four slots wide, so options.c drives it
port-only through the same arrive/leave curves, spin decay and fade, and
the row-to-banner spin mapping accounts for the inserted row.

Settings location (2026-12-16): `config.ini` now defaults to
`<save-dir>/config.ini`, beside `glover.sav` (`<user-data>/saves/config.ini`
by default; `--save-dir`/`$GLOVER_SAVE_DIR` carry it along).
`portSaveResolveDirectory` in `port/runtime/save.c` resolves the save
directory without touching disk, and `input_config.c` uses it for the
default config path; explicit `--config` and `$GLOVER_CONFIG` still win.
When the standard file is absent, a legacy `<user-data>/config.ini` is
parsed and copied beside the save once (leaving the old file untouched),
so existing bindings/enhancements carry over. Unit tests cover the
save-adjacent default via both `$GLOVER_SAVE_DIR` and
`portSaveSetDirectory`, the `$GLOVER_CONFIG` override precedence, and
legacy migration; scripted windowed boot verified the migrated file is
reported as the active config and written next to `glover.sav`.

Config error handling (2026-12-16): the config parser validates every enum,
boolean, integer range, key/action name and binding length with
`<path>:<line>: <reason>` errors, rejects >1 MiB files and embedded-NUL
binary data, and now parses transactionally into a copy so a failed load
never leaves half-applied settings. `portInputConfigLoadRecover` (used by
`portSettingsInit`) renames an unreadable/invalid file aside to
`<file>.bad` (`.bad.1`, ... up to 100 without overwriting older backups),
logs the warning, restores defaults, and leaves saving enabled so the next
menu change writes a fresh valid file. The SDL backend now reuses the
single settings-owned parse instead of reading config.ini a second time,
so a corrupt file no longer aborts startup; an invalid SDL key/pad binding
name falls back to that action's default with a warning and is persisted
repaired. `portInputConfigSave` clamps out-of-range enum/rate fields,
checks flush/close errors, and replaces the target atomically (temp file +
`MoveFileEx` on Windows, no `remove` beforehand) so a failed save preserves
the old file and reports the OS reason. Unit tests cover transactional
parse, strict diagnostics, backup/suffix/rewrite recovery, binary
rejection, out-of-range save sanitisation and adjacent-path migration;
scripted `--host-input` runs verified recovery from a bad config and
binding repair via `--config`.

Settings UI + robustness + renderer polish (2026-12-16, later): the
Enhancements menu grew to five sub-pages (Display / Camera / Controls /
Audio / System) with a fifth capsule and scrolling lists up to 18 rows
(menuNavigate's port-only skip bounds fixed so greyed camera rows are
never landed on). Display adds CRT upscale, VSync and 2x/4x/8x MSAA
(multisample renderbuffer scene FBO resolved to the screenshot/presentation
texture; immediate-draw FBO binding corrected). Camera adds field of view
(0=default, 55/65/75/85; projection-rescaled from the matrix cotangent),
invert X, and moved the always-available FOV row above the greyed
right-stick-dependent rows. Controls adds live keyboard/gamepad rebinding
via an SDL event sink in the port renderer's event pump (Escape cancels,
Delete/Backspace clears, conflicting bindings swap, persisted through
portSettingsSetKey/PadBinding -> portInputHostRefreshConfig), dead zone
(off/low/med/high) and movement sensitivity (low/normal/high) shaping the
SDL analog stick; host button presses are latched across VIs until the next
logic tick so sub-tick taps are not dropped (scripts stay tick-exact).
Audio gains master volume (scaled into the SDL stream copy only) and mute.
System adds borderless/exclusive fullscreen, real fullscreen display-mode
list for the selected monitor, monitor selection, and render resolution;
`--window-size WxH` sets an explicit windowed/ultrawide size for play and
captures. Config persists all new keys with strict validation and defaults
preserving the old presentation. Save backend now refreshes a last-known-good
`glover.sav.bak` on every valid load and recovers an invalid/missing live
save from it with a path-naming warning; `--print-paths` prints resolved
paths and crash/unhandled-exception handlers write stderr plus
`debug/crash.log` with save/config paths. CI gains
`.github/workflows/port.yml` (Ubuntu headless stub build + tests and MSYS2
MinGW64 full SDL3/OpenGL build + tests); CMake links libm on POSIX. New
regression scripts verify scripted menu persistence, save backup recovery,
and 16:9 (427x240) / 21:9 (560x240) / MSAA+CRT screenshot dimensions and
non-uniform rendering; 25/25 CTests pass locally. Widescreen screenshots of
hub, Atlantis, demo-record, space-boss, intro/outro and menus show the 3D
view widening correctly; no HUD-scale slider or gamma
option was added, and free-look wall collision remains a future polish item.

HUD heart fix (2026-12-16): `hudDrawStatus` reuses `gHudHealthFull` and
`gHudHealthEmpty` for three draws. Keying motion by sprite pointer matched
multiple hearts to the last draw of the same template. `screenSprDrawKeyed`
now uses a persistent identity per health slot, independent of fill state.
For other screen sprites, `screenSprDraw` still uses the sprite pointer.
Verified manually in the hub at 100 Hz: halfway between ticks 99 and 100,
the three centers stayed at x = 32, 48 and 64, matching the tick endpoint.
Check an intermediate presentation for this regression: a bounded run's
final `--screenshot` alone would miss it.

Right-stick camera (2026-12-16): an analog free-look rig
(`port/game/port_camera.c`) integrates the gamepad right stick into yaw and
pitch offsets applied to `gCamEye.pos` after each level update and removed
before the next, so the legacy camera simulation and all scripted cameras
(cutscenes, fixed shots, glides, bearing turns, look view, demos, locks,
transitions) keep sole ownership whenever they are active
(`portCameraFreeLookAllowed`).  It is on by default on gamepads (digital
right-stick C presses suppressed; keyboard IJKL unchanged), configurable via
`right_stick_camera`/`right_stick_camera_invert_y` in config.ini or
`--right-stick-camera`/`--no-right-stick-camera`, and unit-tested ROM-free
(axis shaping, orbit math, gate matrix). The rig ticks once per game frame;
interpolated presentation uses the resulting camera poses.

Timing/camera fix (2026-12-16, later): two field reports -- the right stick
did nothing in play, and the game still felt fast -- traced to (a) the rig
gating on `gPlayer.restPlat != NULL`, but restPlat is never cleared after a
level load (player.c's idiom for a running sequence is
`rest->countdown != 0`), and on `cameoActive` alone (ambient cameos blocked
it; cameo *camera* steps are now caught precisely by `tracking != 1` and
`follow == &gCameoCamPos`); and (b) the windowed loop ticking every game
frame at a flat 30 Hz, ignoring `gFrameInterval`, so 20 Hz level logic ran
1.5x fast.  The windowed loop now runs the virtual 60 Hz VI clock (input
latch and one audio field per VI, a game frame every `gFrameInterval`
fields, re-read after each frame); measured wall-clock: 300 frames in
~15.7 s in a level (20 Hz) and ~10.7 s in the menu (30 Hz).  Headless runs
are unchanged.  `GLOVER_CAMERA_DEBUG=1` logs the rig gate state and latched
stick every 30 ticks for field diagnosis.  20/20 CTests pass.

Name-entry/save fix (2026-12-15, later same day): the port now compiles shared
game code with `-funsigned-char` to match IDO's unsigned `char` (measured from
`string.c` in `notes/SDK_REGION_MAP.md`).  With `-fsigned-char`, the name-entry
table's `0xA3` OK cell compared as a negative char, so pressing A on OK did
nothing and new games could not be created; time-trial name entry had the same
failure.  A scripted `glover_game_new_game_save` integration test now drives
the menus through name entry/difficulty, verifies the GVR8 save slot, and
continues from it; 19/19 CTests pass.

Renderer update (2026-12-15): W5 is implemented as a native OpenGL 3.3
renderer (`port/render/render_gl.c`), not the libultraship/Fast3D
display-list adapter sketched below in D4/W5.  Asset display lists are
converted to native batches once at bank load (`asset_mesh.c`); the game's
draw seams call `port_gfx.h` directly from the native records (MdlMesh
arrays, Vtx quads, Spr/ScreenSpr/Backdrop/Bitmap text, HUD fills), and
textures decode from the native `Texture` records on demand.  The SDL3
window (with a WGL fallback where SDL's GL loading fails) runs the
real-time VI loop; `--screenshot` captures the 320x240 framebuffer
headlessly.  Verified by screenshot captures of the menu, title fade, hub
and Atlantis levels, Mr Tip dialog, and scripted-input gameplay, plus a
windowed smoke run.

Accuracy pass (2026-12-15): the renderer now reproduces the hardware
pipeline state instead of approximating it — fog is per-vertex in
normalised-device z with `gSPFogPosition`'s integer `fm`/`fo`
coefficients (previously linear in world distance, which saturates far
too late), back-face culling follows the geometry mode (asset DLs never
touch the cull bits, so the engine's `G_CULL_BACK` applies; `meshDraw`'s
reversed full batches of ten are reproduced), asset texture wrap modes
come from each display list's render tile (about half the sampled tiles
clamp where the texture record alone would repeat), and world sprites
take the constant fog factor `sprDraw` computes.  Blur trails remain
unfogged and unculled, as their render list clears `G_FOG`/cull.
The audio runtime/mixer is implemented (see the audio pass below); the parity
harness remains.

Fidelity review pass (2026-12-15, later same day): fixed the remaining
state and pass-semantics bugs found by reading the renderer against the
game's RDP state, then re-verified with screenshots, 17/17 CTests and a
windowed smoke run.  The framebuffer clear now enables depth writes first
(the previous frame's 2D pass left the depth mask off, so the depth buffer
was never cleared and geometry inherited stale depth — this was corrupting
hub/Atlantis scenes).  Screen fades render again: translucent model alpha
follows the combiner's primitive alpha `gDrawAlpha` instead of multiplying
vertex alpha (the fade plane's colour-2 alpha byte is 0).  `TEX_EDGE`
(`MDL_FLAG_TOGGLE4`) nodes discard texels below half alpha, so cutout
fences/eyes/signs/tents no longer draw opaque rectangles; third-pass alpha
is texel alpha times node alpha and its colour uses the combiner's
fog/no-fog forms (`TEXEL0 + SHADE` under fog, `TEXEL0` without).  The
2026-12-16 fog correction preserves combiner alpha, interpolates fog
linearly in screen space and assigns zero fog to corners behind the eye.
Previously a corner crossing `w = 0` could flash red across a visible
triangle in the hub, and fog could reveal transparent texels.  World
sprites now use the viewport z scale (`depth / 16352 - 1`) and the
inclusive RDP pixel extent; HUD fill rectangles include both endpoints and
RGBA5551-quantised colours; animated single-tile screen sprites draw the
current frame; `lightsEmit` honours the light-buffer slot cap.  Window
presentation keeps 4:3 (letterbox/pillarbox) at any size, is resizable,
uses nearest filtering at integer multiples of 320x240 and bilinear
otherwise, and disables GL dithering.  The texture-bank bridge now owns
each loaded bank per game slot, resolves object-bank texture keys by
resident slot newest-first like `texFind`, reaps native banks plus
palette-animation records/retired banks on level changes, and invalidates
the GL texture cache on bank reclamation.  Known differences from hardware
(mipmapped RGBA8 textures/framebuffer, no `G_SETTILESIZE` sub-rects, no
RDP edge coverage AA) are listed in `port/README.md`.

Audio pass (2026-12-15, later same day): W6 audio is implemented natively.
The host-compiled `lib/audiodrv` sequencer/synth and libultra libaudio stack
run against a widened `Acmd` carrying native pointers; `port/audio/mixer.c`
transcribes the 16 `aspMain` commands (ADPCM decode, resample, envelope mixer,
main/aux mixers, interleave, buffer save/load, filters, parameter commands)
with the microcode's fixed-point rounding/clamping, using the `aspMain`
resampler coefficient table.  The runtime builds native `SeqBank`/`SeqSong`/
`ALWaveTable` records from the parsed catalog banks and songs and reads wave
samples directly from mapped ROM memory (no PI DMA cache or RSP emulation);
the sequencer's drum-map base is a native pointer and the LP64 reverb delay
indexing bug is fixed.  One audio frame per three VIs is generated on the main
loop, with the cumulative sample target locked to the programmed 22,047 Hz
output (20 audio frames/s, derived from `osViClock` / 2,208 DAC rate) and
rounded to 16-sample boundaries; the resulting PCM is non-silent and the ADPCM
decoder matches the Python asset decoder.  Windowed runs stream S16 stereo via
SDL3's default playback device (`--mute` skips the device, headless still
generates and discards PCM); device failure warns and continues.  Added the
ROM-free `glover_audio_mixer_tests` unit test (synthetic ADPCM layout,
resampler table/ramp, envelope pass-through, interleave/DMEM move); 19/19
CTests pass, and
windowed/headless smoke runs exit 0.  PCM-for-PCM comparison against an
emulator reference remains part of the parity harness.

This is the execution plan for a native x86-64 PC port of Glover built from the
decompiled C in this repository. It builds on the measurements and owner
rulings in [`PORT.md`](PORT.md), which remains the authoritative inventory, and
on the matching tree's contract in [`../HANDOFF.md`](../HANDOFF.md). Where the
two plans differ (most importantly, there is no 32-bit stepping-stone build
here), this document supersedes the "Staged plan" sketch in `PORT.md`.

The short version: compile the game's own C for x86-64 with a thin platform
layer, native asset loaders, a native OpenGL renderer (superseding the
libultraship Fast3D sketch in D4/W5 below), and a C replacement for the
audio microcode; use the existing ROM and a new per-game-frame parity
harness as the reference. Do not recompile or emulate the ROM.

---

## 1. Goals, scope and guardrails

### 1.1 Goals

- Produce `glover.exe` (Windows 10/11 x64) and a Linux x86-64 executable from
  this repository, built with CMake and a modern Clang/GCC toolchain.
- Run all existing game code and content: front end, save slots, options, all
  48 levels, cutscenes, attract demos, credits, bosses and bonus levels.
- Run at the game's native timing: a 60 Hz VI clock, game logic one update per
  frame message (`gFrameInterval` = 2 or 3 VIs), audio generated at 22,050 Hz
  once per three fields.
- Read assets and audio samples directly from a user-supplied Glover (USA,
  rev 0) ROM at startup. The ROM is checked by size and SHA-1; nothing derived
  from it is committed or shipped.
- Keep the game's behaviour, including its bugs and the owner-ruled unassigned
  reads and `gMsgTimeUp` over-read. Optional presentation features (widescreen,
  interpolation, higher frame rate) must be off by default.
- Leave the matching build green. `make verify`, `make objcheck` and
  `make demotest` continue to describe the N64 ROM exactly as they do now.

### 1.2 Non-goals for 1.0

- No recompiled ROM, no CPU/RSP emulator, no N64 memory map, no 32-bit build.
- No N64ModernRuntime/RT64 integration: its retained RDRAM/32-bit display-list
  model is the thing this port removes, and its GPL-3.0 licence would bind the
  port (see `PORT.md`, "Recommended architecture").
- No mod loader, OTR/O2R asset archive, texture packs, online play, or new
  content. The resource layer should make these possible later, not ship them.
- No change to gameplay rules, collision, RNG, physics, save semantics, or
  game balance.
- ARM64 and macOS are not 1.0 targets, but the code should not add new
  assumptions that make them harder (fixed-width types, explicit byte
  conversions, `-fsigned-char`).

### 1.3 Guardrails

1. **The matching tree stays byte-exact.** Port code lives under `port/` and
   `tools/parity/`; changes to shared game or library files are small,
   `#ifdef GLOVER_PORT` seams (or whole-file replacements selected by CMake),
   and each shared change is accompanied by a green `make objcheck` (and
   `make verify` where a ROM is available).
2. **No copyrighted data in the tree.** `baserom.z64`, extracted assets,
   generated asset tables/headers, parity references and screenshots stay
   gitignored. The port requires the user's own ROM at runtime.
3. **Measure parity, do not assume it.** Every gameplay/render/audio stage has
   an exit gate against reference data recorded from the ROM, or against a
   reviewed visual/audio artifact.
4. **No new UB.** Old-code UB that the N64 binary happened to define away
   (uninitialised locals, out-of-bounds table reads, float-to-unsigned,
   pointer/integer casts) gets an explicit, documented port behaviour, not a
   compiler-dependent accident.
5. **Dependencies are pinned and licence-audited.** libultraship is MIT; SDL3
   and other transitive dependencies are compatible licences. GPL-licensed
   code must not be copied into the mixer or anywhere else. The repository's own
   new code remains CC0 1.0 unless the owner decides otherwise.

---

## 2. What we start from

The matching tree is in unusually good shape for a source port:

- All game logic is C: 59 game files, 976,812 B of the 1,005,248 B code segment
  (97.17%); the remaining code is original assembly (RSP microcode, libultra
  `.s`, SN exception code, crt0/header) and linker output. All 185 objects
  (59 game + 126 libraries) are complete.
- `notes/port/summary.md` (inventory after the applied readability items)
  reports: 245 pointer/integer sites with 33 integer slots holding addresses,
  60 in-place relocation stores in 10 functions, 370 remaining hand-built
  display-list word stores, 372 endianness sites, 1,002 SDK/hardware call
  sites, 386 size/layout sites, 401 timing lines and 1,392 behaviour sites.
  `PORT.md` has the site lists and verdicts.
- Asset facts from `tools/gloverassets`: 56 object banks (2,762 display lists,
  17 opcodes, with `G_MODIFYVTX` used 39,890 times), 20 texture banks (1,682
  textures), 48 landscapes, 60 songs, 2 sample tables + 2 wave banks, 44 demo
  records. The Python tools already parse every format and document them in
  their module docstrings.
- The existing demo harness (`tools/demotest/`) already knows the scenarios,
  tracked records, what is volatile, and how to drive mupen64plus-next
  headless. It compares RAM by N64 address at fixed VIs; the port needs a
  different comparison (Section 6), not a different idea.

The work already applied in the matching tree (literal `sizeof` spellings, the
nine pointer retypes, `OS_K0_TO_PHYSICAL`, SDK names, most GBI macros, typed
`landRead*` readers) is the starting point; do not redo it.

### 2.1 What is genuinely N64-specific

The port has to replace only these layers:

| layer | why it cannot stay as-is |
|---|---|
| boot, crt0, threads, scheduler, VI/AI/PI/SI calls | hardware OS and seven threads; blocking cross-thread loops do not work in a flattened host loop without changes |
| in-place asset relocation | file records hold 32-bit offsets in N64 byte order; on LP64 every pointer member changes size |
| display lists and GfxFrame | `Gfx` is 8 bytes on N64 and 16 bytes with native pointers; the frame buffer's raw offsets and list capacity assume 8-byte `Gfx` |
| RSP microcode | F3DEX/Sprite2D/aspMain are replaced by the renderer and a C mixer; `rspboot` disappears |
| libsn debugger | exception vectors and PI file server; only screenshot/demo file I/O is used by the game |
| ABI details | `long` is 64-bit on LP64 (e.g. `Mtx_t`), `Acmd` carries 32-bit addresses, function inline/GNU semantics, float-to-unsigned and uninitialised reads |

Everything else — actors, physics, collision, AI, level scripts, camera,
particles, front-end state machines, text logic, save logic, music sequencer,
sound layer — stays compiled from the existing C.

---

## 3. Architecture

```
                     +----------------------------------------------+
                     | port/app  CLI, config, window/event loop     |
                     +----------------------+-----------------------+
                                            |
          +---------------------------------+--------------------------------+
          |                                                                  |
 +--------v----------+                                           +-----------v----------+
 | port/runtime      |  virtual 60 Hz VI clock, scheduler phases | port/trace           |
 | ROM, heap, input, |  input snapshot, save pump, clock, logs   | canonical frame trace|
 | save, OS shims    |                                           | + deterministic mode |
 +--------+----------+                                           +-----------+----------+
          |                                                                  |
 +--------v------------------------------------------------------------------v----------+
 | Game core: src/game/*.c (unchanged logic) + port/game/*.c (boot and seam functions)   |
 | compiled as C against port/include headers; native records on the host heap          |
 +------+----------------------------------+-----------------------------------+---------+
        |                                  |                                   |
 +------v-----------+            +---------v----------+             +----------v---------+
 | port/assets      |            | port/render        |             | port/audio         |
 | ROM spans, FLA2, |            | C ABI -> pinned    |             | libaudio + driver  |
 | BE readers,      |            | libultraship       |             | built for host,    |
 | native parsers   |            | Fast3D + SDL3      |             | C aspMain mixer,   |
 |                  |            | (Fast3DWindow)     |             | output ring/resamp |
 +--------+---------+            +---------+----------+             +----------+---------+
          |                                |                                   |
     ROM image                      GPU / framebuffer                 SDL3/WASAPI device
```

### 3.1 Decisions

| # | Decision | Rationale |
|---|---|---|
| D1 | **One tree, two builds.** Keep the Makefile matching build untouched. Add a CMake port build that compiles the shared C with `GLOVER_PORT` and port include directories first. | Avoid a permanent fork; every gameplay fix benefits both builds; `make verify`/`objcheck` catch accidental matching-tree changes. |
| D2 | **Target x86-64 LP64 from day one.** No 32-bit `-m32` phase. | Native records, native display lists and native audio commands are needed for the final port anyway. A 32-bit stage doubles platform work, needs multilib, and does not test the pointer-width bugs that matter. |
| D3 | **Native records, explicit file readers.** Game structs stay native C structs. Asset files are decoded by small big-endian readers into fresh native records; no in-place relocation, no casting file bytes onto native records. | Deletes the relocation layer, makes endianness explicit, and removes all layout dependence on 8-byte pointer fields. |
| D4 | **libultraship for the platform boundary, behind our own C ABI.** Pin a verified libultraship commit for the Fast3D renderer, SDL3 window, and controller primitives. Do not adopt its archive/mod/GUI system. | LUS's Fast3D speaks F3DEX 1.x and already uses 16-byte `F3DGfx` with `uintptr_t` words (`w0`, `w1`). Our C game and C++ LUS meet only through `port/render/render_api.h`. |
| D5 | **Own thin runtime for everything N64-shaped.** Virtual VI clock/scheduler, frame loop, ROM loader, heap, input snapshot, save pump, stdio, tracing. | These are Glover-specific or scheduling-sensitive; hiding them in LUS bridges would make parity harder to reason about. |
| D6 | **One deterministic game thread; audio generated on it.** Game updates, frame building and audio-frame generation run in a fixed sequence on the host main loop. Only the device audio callback (ring-buffer consumer) and window events are external. | Eliminates races, makes headless traces reproducible and removes the save/measure/audio thread deadlocks a single-threaded loop would otherwise hit. |
| D7 | **Port GBI header emitting LUS-compatible 16-byte `Gfx`.** A C header in `port/include/PR/gbi.h` defines `Gfx`, constants and `gSP*`/`gDP*`/`gs*` macros with native pointer words; a static assert checks layout against LUS's `F3DGfx`. | Display-list-producing game code stays C and mostly unchanged; only the adapter includes LUS C++ headers. |
| D8 | **Native audio command IR + C mixer.** `Acmd` is widened under `GLOVER_PORT` to carry native pointers; a C `aspMain` mixer executes libaudio's command list in-process. | 32-bit audio command words cannot hold host pointers. The mixer replaces the RSP, not the libaudio synth or Glover sequencer. |
| D9 | **ROM bytes mapped once; `D_B0xxxxxx` become ROM pointers.** Generate a header mapping each asset symbol to `rom_base + offset` from the tracked symbol names (no ROM needed to compile). The existing bank switches and song switches keep working; loaders locate ROM spans by pointer subtraction and parse them. | Smallest diff to `objbank.c`, `texbank.c`, `sound.c`, `audioinit.c`; no separate archive format is needed for 1.0, and ROM-less CI builds still link. |
| D10 | **Parity-first, feature-flagged port.** All port changes are behind `GLOVER_PORT`, `GLOVER_PORT_TRACE`, etc. Defaults preserve original behaviour. | The owner ruling is to keep ROM behaviour, and it gives tests a sharp oracle. |

### 3.2 Repository and build layout

```
CMakeLists.txt                  new; port build only (Makefile is untouched)
cmake/                          presets, dependency setup, platform options
port/
  include/                      C-facing headers compiled ahead of N64 headers:
    common.h                    fixed-width scalar typedefs (no `long` assumptions)
    PR/*.h                      gbi.h, os.h, os_thread.h, os_message.h, os_time.h,
                                os_vi.h, os_cont.h, os_system.h, gu.h, sp.h,
                                libaudio.h, abi.h (only what the game includes)
    port_*.h                    C ABI between game, runtime, render, audio, trace
  app/                          main, CLI, config, lifecycle
  runtime/                      clock, scheduler, frame loop, os shims, input,
                                save, rom/asset map, stdio, logging
  assets/                       fla2, be_reader, objbank, texbank, landload,
                                audio (songs/banks), records, fonts, tables
  render/                       render_api.h (C), fast3d adapter (.cpp),
                                gbi_compat (.c/.h), backdrop, texture bridge,
                                null renderer
  audio/                        audio frame loop, aspMain mixer, output backend,
                                resampler, null output
  game/                         port-side bootstrap and seam functions
  trace/                        trace serializer, pointer identity, schema asserts
  tests/                        unit and integration tests
tools/parity/                   reference recorder, differ, schema, scenarios
third_party/libultraship/       git submodule, pinned commit (see 10.1)
```

Build outputs go to `build-port/` (or the CMake build directory), never
mixing with the Makefile's `build/`.

Generated build-dir files (not committed):

- `generated/bss_unowned.c` — parsed mechanically from `src/bss_unowned.s`
  (304 `.space` labels). Each becomes a zeroed, 16-byte-aligned `u8
  name[size]` definition. X64 alignment is at least as strong as any access.
- `generated/asset_addrs.h` — `D_B0xxxxxx` → `(gPortRom + offset)`, generated
  at configure time from the tracked `D_B0xxxxxx` symbol list (`include/assets.h`
  and the loader files); the offset is encoded in the name. The port cross-checks
  the table against the ROM's asset layout at run time when a ROM is present,
  so compiling the port does not require the ROM.
- `generated/port_sdk_data.c` — the handful of data-only SDK `.s` objects the
  game links against (`parameters.s`: `osTvType`, `osClockRate`,
  `osViModeTable`, etc.) rewritten as portable C data.

### 3.3 Build targets and compiler settings

- CMake 3.28+, Ninja, C11/GNU11 for C, C++20 for LUS. Windows: Clang in
  clang-cl mode with the MSVC 2022 toolchain and vcpkg dependencies; do not
  compile the decompiled C with MSVC's C frontend (it lacks the GNU inline
  semantics and some old-C accommodations). Linux: Clang or GCC with system
  SDL3/dev packages.
- Game C flags: `-fgnu89-inline -fno-strict-aliasing -fwrapv -funsigned-char
  -ffp-contract=off -fno-builtin` (or the compiler's equivalents). IDO's
  `char` is unsigned (measured from `string.c`); this matters for byte-valued
  name-entry glyphs such as the `0xA3` OK cell. No
  `-ffast-math`, no FMA contraction, SSE scalar/double only (x64 default). No
  x87. `-fno-common` by default; resolve any tentative-definition collisions
  explicitly rather than restoring common symbols.
- Warnings for the first pass: `-Wall -Wextra` plus errors on
  pointer/integer truncation in the gameplay library once the ABI work has
  landed (`-Werror=pointer-to-int-cast -Werror=int-to-pointer-cast
  -Werror=shorten-64-to-32` with a reviewed allowlist).
- `sinf`/`cosf` calls from game code map by macro to the libultra C
  implementations compiled for the host (the ROM uses those algorithms).
  `sqrtf` may use the host or the libultra C helper; both are exact for the
  inputs used and are covered by parity. Do not let game macros rename libm
  calls inside LUS, which has its own math.
- `-fsanitize=address,undefined` debug preset for port-side code and asset
  parsers. Known intentional old-code UB gets narrow suppressions with a
  comment, never a blanket disable.
- CMake options: `GLOVER_PORT_HEADLESS` (default OFF), `GLOVER_PORT_TRACE`
  (ON in parity presets), `GLOVER_PORT_AUDIO` (ON), `GLOVER_PORT_SANITIZERS`
  (preset), `GLOVER_PORT_OPENGL` (default ON; SDL3 + OpenGL required,
  otherwise the no-op stub is built), `GLOVER_PORT_SDL3` (auto-detect).
  The earlier `GLOVER_PORT_RENDERER` cache variable is accepted but no
  longer selects a backend; the libultraship/Fast3D notes in D4/W5 are
  historical — the port uses its own native OpenGL 3.3 renderer.

---

## 4. Runtime, scheduler and frame loop

### 4.1 Host loop

The game logic sees a virtual 60 Hz VI clock. Display builds wait for real
time (with an accumulator, not a sleep per frame); headless/trace builds
advance the same virtual clock as fast as possible.

One `tick_vi()` is one NTSC field:

1. Poll host events/input; produce one immutable controller snapshot for the
   four ports (plus any scripted/demo input override).
2. Advance the virtual scheduler counters exactly as `sched.c` does:
   - retrace counter for the frame message,
   - retrace/audio counter for the audio frame message (broadcast every third
     VI),
   - the current frame interval, updated from `gFrameInterval` on the next
     frame message.
3. If the audio message is due, run one synchronous audio frame (Section
   7.3).
4. If the frame message is due and `gGfxTasksPending` permits:
   - controller phase: fill `gContPads`/`gContReadData` equivalent, call
     `padReadDemo` or `padRead` as the game's controller thread does, run the
     save command if one is queued (or let the save pump do it);
   - game phase: run the mode dispatch / `levelUpdate` / frame counters that
     `gameLoop` runs on `SCHED_FRAME_MSG`;
   - graphics phase: run the body of `graphicsThread` that builds this frame's
     display-list tasks, incrementing `gGfxFrameCount` as before;
   - renderer phase: submit the frame's clear/backdrop/scene/2D lists in order
     and present if the frame's swap flag is set.
5. Advance `vi++`, wait for the next deadline if real-time.

The original scheduler broadcasts frame and audio messages to independent
threads, so the relative order of game update, controller read, audio tick and
graphics build is a scheduling detail, not explicit game logic. The host loop
must pick the order that reproduces the ROM's per-game-frame state. This is
settled empirically in M4 (Section 6): a small table of phase orderings is
tested against the reference traces, including whether input for frame N is
sampled before or after the frame's update and whether the audio tick runs
before or after the game update on shared VIs. Once chosen, the ordering is
frozen in `port/runtime/scheduler.c` and covered by the quick trace suite.

Important scheduler details to preserve:

- `gFrameInterval` (2 or 3) lives in `sched.c` in the matching tree. The port
  scheduler file defines it and the game writes it as before.
- A frame message is suppressed while `gGfxTasksPending != 0`, and the
  retrace counter holds at the limit, as in `schedEventThread`. In the
  synchronous port, tasks retire in the renderer phase; set/clear
  `gGfxTasksPending` at the same points so `jalloc`'s use of `gGfxFrameCount`
  and the frame state match.
- Do not shortcut `gGfxFrameCount`, `gUpdatedSinceDraw`, `D_801EC818`,
  `gModeFrames` or `gModeTicks`. The parity harness compares them.
- `measureRetrace` is skipped in the port; its results (`gRetraceTicks`,
  `gCountsPerSecond`) are derived from the virtual clock or filled with the
  NTSC values the game expects. No logic reads them.

The original thread entry bodies in `main.c` and all of `sched.c` are
platform code. The plan is to guard/replace `boot`, `idleproc`, `mainproc`,
`gameLoop`, `controllerThread`, `graphicsThread`, `measureRetrace` and
`sched.c` under `GLOVER_PORT`, while keeping the shared `gfx*` setup helpers
and `levelUpdate` compiled from `main.c`. The port bodies live in
`port/game/main_port.c` and `port/runtime/scheduler.c`.

### 4.2 Boot sequence

Port `main()` replaces crt0, `boot`, `idleproc` and `mainproc`'s bootstrap:

1. Parse arguments; load config; resolve ROM path; verify 8,388,608 bytes and
   SHA-1 `270be17b3c8da9b88a7b99c2a545b0bce16837f4`; map/copy the ROM; build
   the asset span table; open logs.
2. Initialise the renderer (unless headless/null), audio device (unless null),
   input backend.
3. Set platform constants: `osTvType = NTSC`, `osClockRate` (93,750,000),
   `osViModeTable` placeholder data, `osAppNmiBuffer` reset hook as needed.
4. Call the game's initialisation in `mainproc` order, keeping everything that
   affects game state: `profInit` (port shim), scheduler init, message queues,
   `jallocInit(port_heap, port_heap_size)` with a zeroed host allocation,
   graphics task record setup (native), `crcInit`, `initLevelSystems`,
   `atanTableInit`, `mtxStackInit`, `camInit`, `textQueueInit`,
   `textLoadFonts`, `audioInit`, `stopDrawing("main")`,
   `objBankLoad(OBJ_BANK_SYSTEM)`. Skip PI/VI creation and `measureRetrace`.
5. Enter `port_game_loop`: initialise pads twice as `gameLoop` does, probe/load
   or create defaults in the save backend, create the game message queue
   equivalent, start at `GAME_MODE_MENU`, then run the host loop.

The heap is a host allocation owned by the port. Default 32 MiB (tune upward
if full-game allocation high-water exceeds half; Jalloc handles static and
dynamic ends the same way). The allocator algorithm and block tags stay
identical; trace identity for heap pointers uses tag + allocation order, not
addresses.

### 4.3 Blocking and cross-thread loops in game code

Flattening threads exposes every place where one original thread spins waiting
for another. The known sites and their port handling:

| site | original behaviour | port handling |
|---|---|---|
| `savegame.c` blocking wrappers (`while (gSaveQueue[0] != SAVE_CMD_NONE)`) | controller thread pops the command | `port_save_drain()` called inside the wait loop under `GLOVER_PORT`: executes queued EEPROM command immediately against the host EEPROM image and pops it. `saveProbe` and all load/store calls then complete synchronously. |
| `eepDelay` | 20 ms busy-wait on `osGetTime` | no-op under `GLOVER_PORT` (timing only, no game state effect); EEPROM writes hit the in-memory image immediately and are flushed to disk atomically. |
| `measureRetrace` / `gGfxMesgQ` receives | waits for gfx thread messages | not called in port boot; profiler fields filled from virtual clock. |
| `sched.c` scheduler threads/queues | event/gfx/audio threads | file excluded in port; replaced by `port/runtime/scheduler.c`. |
| `controllerThread` frame wait | scheduler client | port controller phase called from the loop. |
| `graphicsThread` frame/done messages | scheduler client; task pending count | port graphics phase builds lists synchronously; renderer submission retires tasks synchronously. |
| audio manager thread and task queues | scheduler audio client and task queue | synchronous audio tick called from host loop; `Acmd` list executed inline by the mixer. |

A source-wide scan for `OS_MESG_BLOCK`, `osRecvMesg`, `while (` spin loops and
`osStartThread` is part of W3 so no hidden cross-thread wait survives.

### 4.4 Platform shims

`port/runtime/os_shims.c` and its headers provide the game-visible SDK
surface, with native types:

- **Memory/cache:** `osInvalDCache`, `osInvalICache`, `osWritebackDCache`,
  `osWritebackDCacheAll` are no-ops; `osVirtualToPhysical` is identity and
  returns `uintptr_t`.
- **Time:** `osGetCount`/`osGetTime` return the virtual clock in headless and
  trace modes and a monotonic host-derived value in display mode (only the
  profiler and debug timing read them; no gameplay value may depend on them).
  `osClockRate` is exported as `u64`.
- **Messages/threads:** minimal queue type for game code that creates queues
  in initialisation; thread creation/starting/stopping are no-ops in the port
  (the loop owns execution). No scheduler preemption.
- **VI/AI/RSP task calls:** no-ops or data-returning shims where a replaced
  function still references them; the port loop/renderer/audio layer are the
  real implementations. All calls in `sched.c` disappear with that file.
- **Controllers:** `osContInit` reports four ports according to the input
  backend; `osContStartReadData` latches the input snapshot; `osContGetReadData`
  copies it into `gContPads` in the N64 `OSContPad` layout. The existing
  `padRead` dead-zone, edge detection, look controls and demo playback stay in
  `input.c`.
- **EEPROM:** `osEepromProbe` returns 0/present; `osEepromLongRead/Write` copy
  between the game buffer and a 4 KiB host EEPROM array (checked bounds, same
  block addressing). The save file wraps that image (Section 7.5).
- **PI/ROM:** the legacy `DMAMemory`/`DMAGetSize`/`loadLandscape`/`loadRecord`
  paths are replaced in the loaders; remaining `osPi*` calls in port code are
  satisfied by ROM span copies. `osPiRawReadIo`, `osCreatePiManager` and the
  boot header read are not called.
- **SN debugger I/O:** `PCopen/PCwrite/PCclose/PCread` map to stdio (or an
  in-memory capture for tests). `libsn.c` and `exception.s` are not compiled.
  Windows-path strings in debug.c are redirected under the user data
  directory.

---

## 5. Work packages

Each package lists its scope, main tasks and exit criteria. Packages W4-W6
can run in parallel after M1; W7 starts as soon as M2 produces frames.

### W1 — Build skeleton and source seams (1.5–2 engineer-weeks)

Tasks:

1. Create the top-level CMake port build with presets for Windows x64,
   Linux x64, Debug, Release, Headless, Sanitizers.
2. Add libultraship as a pinned submodule/dependency with its scripting,
   dynamic loading, MPQ support, editor/GUI and mod-loader features disabled
   where CMake options allow. Record any necessary patch as a tracked patch
   file applied to the pin; do not track a floating branch.
3. Add `port/include/common.h`, the minimal `port/include/PR/` header set, and
   the `GLOVER_PORT` compile definition. Include order is `port/include`,
   `src`'s `include/`, `lib/.../include/` only where required by ported
   library sources.
4. Generate `bss_unowned.c`, `asset_addrs.h` and the SDK data shims at
   configure/build time.
5. Define the port source list: all 59 `src/game/*.c` except `sched.c`; the
   selected portable library C sources (GU math, sinf/cosf, sprite library,
   libaudio, audio driver); no `.s`, no ucode, no libsn, no libgcc. Add seam
   conventions in `port/README.md`.
6. Put placeholder implementations behind the port C ABI so the executable
   links and starts before functionality exists. Build with assertions
   enabled.

Exit criteria:

- `cmake --build` produces a `glover` binary on Windows x64 and Linux x64
  (headless stub is fine).
- `make objcheck` is unchanged and green; `make verify` is green where a ROM
  is present.
- Generated `bss_unowned.c` covers every label in `src/bss_unowned.s`; no
  undefined game-side data symbol remains at link time.

### W2 — Headers, ABI and C semantics (1.5–2 engineer-weeks)

Tasks:

1. **Type and header audit.** Under `GLOVER_PORT`:
   - `Gfx` is 16 bytes: `{ uintptr_t w0, w1; }` with alignment member; check
     `sizeof(Gfx) == sizeof(Fast::F3DGfx) == 2*sizeof(void*)` and matching
     member offsets in the adapter.
   - `Mtx_t` is `s32[4][4]`, not `long`; `Mtx` stays 64 bytes. Audit every
     other `long`/`unsigned long` in game-visible headers and SDK C sources.
     `Vtx`, `Vtx_t`, `Light`, `Ambient`, `Vp`, `Vp_t`, `Tri`, `Uv`, `Mtx`,
     `AnimSeg` get `static_assert`s for size/offset where file or renderer
     layouts depend on them.
   - `Texture` becomes a native record with real pixel/palette pointers (the
     current `s32` members cannot hold host addresses). Stop aliasing
     `Texture` as `TexPalAnim`; palette animation gets a real native record
     or stores a `Texture *` plus range. Under `GLOVER_PORT` only; the matching
     header is unchanged.
   - Native `Bitmap.buf`, `MdlSpr.pic/spr`, `Sprite`/`Widget` fields, screen
     sprite buffer pointers (`dlNext`, limits, `rsp_dl_next`), `ALWaveTable`
     sample base and stored texture-word globals (`gGballTexWord` etc.) become
     native pointer types. Existing native pointer fields stay as they are.
   - `Acmd`/audio ABI: see W6.
2. **Pointer/integer triage.** Work through the 245 sites in
   `notes/port/ptrint.md`. Rules:
   - genuine pointers become pointer types or `uintptr_t` locals;
   - relocation views (`Obj`, `S1`, `Unk80150EA4Obj`, `dlRelocate` walks) are
     deleted with the loaders, not retyped;
   - address arithmetic happens only in `uintptr_t`/`u8 *` byte arithmetic;
   - never store a host pointer in `s32`/`u32`; casts to integer exist only
     for debug formatting.
3. **Raw offsets and views.** Fix the 18 raw-offset accesses and 131
   record-view casts that remain after the loaders are replaced. Same-element
   views over `Vec3f`/`f32[3]` are fine. List-head views need the link member
   first (true natively). Anything reaching through a pointer-bearing record
   by byte offset must use a field access or be inside a replaced loader.
4. **Float and libm semantics.**
   - Compile flags from 3.3.
   - Map game `sinf`/`cosf` to libultra's `sinf.c`/`cosf.c` compiled for the
     host; keep `sqrtf` exact.
   - Replace the 72 float→unsigned stores and 22 float→unsigned casts with
     explicit helpers under `GLOVER_PORT` that reproduce MIPS/x86 truncation
     and wraparound (`(u8)(s32)value`-style, with no UB for the ranges the game
     produces), including negative values; do not rely on compiler codegen.
     Verify helper semantics against ROM traces on scenes that use the values.
   - Preserve double literals and evaluation order; no contraction.
5. **Explicit old-code behaviours.**
   - `gMsgTimeUp`: under `GLOVER_PORT`, widen it to `[7][LANG_COUNT]` with
     rows 1..6 holding the same strings as `gMsgLevelNames[0..5]` (the rows
     the ROM's over-read actually lands on). Code that indexes it stays
     unchanged; the matching build keeps its one-row table.
   - Unassigned reads: enumerate every site from `PORT.md` §8 and list each in
     `notes/port/UNASSIGNED_READS.md` (not yet written; W7 produces the
     measurements). For each, record the path, what the ROM's register/stack
     slot holds and how it was measured. Under `GLOVER_PORT`, initialise the
     local/register to that deterministic value (or to a measured per-path
     value) and comment it. `jalloc`'s never-dereferenced `p++` can be removed
     only if trace parity and behaviour are identical; otherwise initialise a
     dummy local to the measured value. No optimisation flag may decide these.
     Unreachable malformed-content paths still get a defined value and a
     one-time log.
6. **Format strings and debug output.** Audit `sprintf`/`debugPrint` uses
   with `%x`/`%d` on pointers; format them portably in port-only code. Keep
   message text identical where the game stores it (`gGameState.errorText`,
   filenames), since traces may include it.

Exit criteria:

- All game C files and selected library C files compile and link for x64 in a
  headless build.
- Pointer-truncation warnings are gone or on a short, reviewed allowlist.
- Size/offset asserts pass for GBI records, save records, audio records and
  game records used by file/save/trace boundaries.
- Unit tests for float conversion helpers, cache/ROM readers and the
  unassigned-read policy pass.

### W3 — Runtime, input, save, ROM and lifecycle (2 engineer-weeks)

Tasks:

1. **ROM service.** Load/verify the ROM; expose `gPortRom` and generated
   `D_B0xxxxxx` expressions. Provide bounds-checked `rom_span(start, end)` and
   big-endian readers (`u8/s8/u16/s16/u32/s32/u64/f32`, float bits via u32).
   Implement `DMAGetSize`/`DMAMemory` for legacy callers: read the FLA2 magic
   and little-endian unpacked-size word in host order, decompress with the
   existing `lzssDecode` (already endian-neutral), copy raw files otherwise.
   On malformed spans, fail with a clear error rather than reading past the
   ROM.
2. **Heap.** Allocate and zero 32 MiB (configurable constant); wrap
   `jallocInit`. Keep Jalloc's algorithm, block tags, static/dynamic ends and
   tag truncation. Fix `jallocDump` formatting for 64-bit pointers. Add a
   port-only heap dump for failure diagnostics and trace.
3. **Virtual scheduler and frame loop** per Section 4.1. Expose a
   deterministic mode (`--headless --frames N`, no sleeping) and a real-time
   display mode (60 Hz pacing from `QueryPerformanceCounter`/`clock_gettime`
   with an accumulator; never sleep inside game logic).
4. **OS shims** per Section 4.4.
5. **Input backend.** SDL3 events and controllers via the pinned window
   backend or a small direct SDL3 layer. Produce N64 `OSContPad` values:
   - default keyboard mapping for A, B, Z, Start, L/R, D-pad, C-buttons and
     analog stick (WASD/arrows + IJKL-style C cluster, configurable);
   - gamepad mapping (A/B/X/Y to A/B/C-buttons with a modifier or right-stick
     for C-buttons, triggers for L/R/Z, Start, left stick analog);
   - four ports, hotplug, dead zone left to `padRead`, calibration to N64
     [-80, 80] range;
   - config file under the user data directory;
   - scripted input source for headless parity: frame-indexed button/stick
     stream, plus support for the existing `inputs/*.txt` format converted to
     game frames.
   Snapshot input once per VI before the controller/game phases.
6. **Save backend.** 4 KiB EEPROM image loaded from the save file at startup
   (or zeroes for a fresh save); bounds-checked long read/write; atomic write
   (temp file + rename) on change. Implement `port_save_drain()` for
   `savegame.c` and remove `eepDelay` waiting under port. Raw in-memory image
   is persisted in a versioned container (`GVR8` magic, version, 4 KiB image,
   checksum); save/load layout is native little-endian. Add an optional
   emulator-compatible import/export later, not in 1.0.
7. **Debug/stdio.** Implement `PCopen/PCwrite/PCclose/PCread`, redirecting
   legacy host paths into `<user-data>/debug/`; log `debugPrint` output;
   make `debugCrash` log and abort cleanly in debug or show a fatal error in
   release (never silently spin). Renderer-backed screenshots for
   `takeScreenShot` are a later port hook; the existing CPU-framebuffer
   screenshot path is kept only if it still produces meaningful images.
8. **CLI/config/lifecycle.** Commands: run (default), `--headless`, `--trace
   FILE`, `--frames N`, `--rom PATH`, `--save-dir DIR`, `--scenario NAME`,
   `--mute`, `--null-renderer`, `--scale N`, `--fullscreen`; graceful shutdown
   on window close, Esc-to-quit only if mapped in config, and signal handling.
   Cold-start errors (missing/bad ROM, cannot open window/audio) print one
   actionable message.

Exit criteria:

- Headless build boots through init and the front-end loop for at least a
  few thousand VIs with stubbed render/audio; repeated runs are bit-identical
  in all non-volatile state.
- Save/load round-trips across process restarts; fresh saves are created with
  the same defaults the ROM writes.
- Display build opens a window, polls input, and runs the loop at 60 Hz.

### W4 — Native asset pipeline (3–4 engineer-weeks)

All parsers read big-endian file bytes through bounds-checked readers and
allocate native records on the Jalloc heap with the same tags/order the
original loaders use, so heap trace identities line up. Keep raw texel and
palette bytes in N64 order; LUS decodes N64 texture formats from raw bytes.

1. **FLA2 and ROM file layout.** Port `DMAGetSize`/`DMAMemory` (above).
   Landscape and record blocks are indexed by scanning 4-byte big-endian size
   prefixes in the ROM; read/write hosts via ROM offsets. Preserve normal
   error handling (out-of-range count -> `GAME_MODE_ERROR` and error strings).
2. **Texture banks** (`texBankLoad`, 20 banks).
   - Parse count + entries (`texture.py`): id, cycle range, flags, speed,
     phase, width, height, masks, size, mode, fmt, pixel/palette offsets.
   - Allocate native `Texture` records with `pixels`/`palette` pointers into a
     contiguous host buffer (or into each record allocation); fields `fmt` and
     `siz` must hold the values game rendering code expects (`fmt` = CI/IA/
     RGBA, `siz` = 4b/8b/16b).
   - Keep `texFind` bank search order and slot rules, including FONT going to
     `gFontTexBank` slot 0. `gPalAnimTex` points at native records with valid
     palette pointers/ranges.
   - Mark dynamically mutated textures (palette-cycled, `gTexRestart`,
     `gTexBubble`, ball textures, fade texture) with the renderer dirty
     mechanism (W5).
3. **Object banks** (`objBankLoad`, 56 banks).
   - Parse directory `{id, object_off}`; for each object parse its file object
     record (id/root/anim template and fields), native `ActSkel` (root, native
     `ActAnim` template with native `AnimSeg[]`), and node trees.
   - Map file node fields to native `MdlNode`: id→`unk00`, name/alpha/flags
     semantics, key counts, native key tracks (`MdlKey[]` with BE floats
     byte-swapped), mesh (`MdlMesh` with native `Vec3f[]`, `Tri[]`, `RGBA[]`,
     `Uv[]`, saved UV copy as `"OFTC%d"`, `colours2`, native `Texture*[]`),
     sub-sprite entries (resolve texture IDs), display list, child/sibling,
     hit record if present. Derive the exact field mapping from
     `objbank.c`'s relocation views plus `tools/gloverassets/gloverassets/model.py`
     and lock it with per-bank unit tests.
   - **Display-list rebuild.** Walk the 8-byte big-endian command stream until
     `G_ENDDL`, emitting native 16-byte `Gfx` commands. Rebuild rules:
     - copy all 32-bit immediate fields into the low 32 bits of `w0`/`w1` with
       command encoding unchanged (F3DEX_GBI, not F3DEX2);
     - `G_VTX` (opcode 0x04): translate the vertex file offset to a native
       pointer; copy `n` vertices from the bank into native `Vtx` records,
       byte-swapping each `s16` (`ob[3]`, `tc[2]`, `flag`) while leaving colour
       bytes alone; handle shared/reused vertex arrays and 64-entry buffer
       batching;
     - `G_SETTIMG` (0xFD): when followed by `G_SETTILE` (0xF5) replace the
       texture key with the `texFind` pixel pointer; when followed by
       `G_RDPTILESYNC` (0xE8) replace it with the palette pointer; keep the
       remaining texture-load commands (set tile/tile size/load block/load tlut/
       syncs) as native commands with their original immediate values; skip
       the same command counts as `dlRelocate` (0x38/0x30 bytes) when walking;
     - record the five special texture-word globals (`gGballTexWord`,
       `gCballTexWord`, `gShinTexWords[2]`, `gGblBtTexWord`, and palette
       counterparts) as pointers to the rebuilt native words (W5 uses them to
       invalidate textures when ball/glove textures swap);
     - support all 17 asset opcodes: `G_VTX`, `G_TRI1`, `G_TRI2`,
       `G_MODIFYVTX`, `G_CULLDL`, `G_SETGEOMETRYMODE`, `G_CLEARGEOMETRYMODE`,
       `G_SETOTHERMODE_H`, `G_SETTIMG`, `G_SETTILE`, `G_SETTILESIZE`,
       `G_LOADBLOCK`, `G_LOADTLUT`, `G_RDPLOADSYNC`, `G_RDPPIPESYNC`,
       `G_RDPTILESYNC`, `G_ENDDL`.
   - Keep `objFind`, `objFindNode`, `mdlFindNode`, `stopDrawing/startDrawing`
     semantics; free only native allocations (no relocation views remain).
     `fadeCreate` on SYSTEM bank stays.
   - `gGballTexWord`-style globals and texture lookups must keep the same
     results as the original, including when a texture bank is loaded after
     the object bank that references its textures.
4. **Landscape parser** (48 `.lnd` files).
   - The script bytes stay in the `"LandData"` allocation; port `loadLandscape`
     to locate the level's record span by scanning BE size prefixes.
   - `landRead(dst, &p, n)` under `GLOVER_PORT` byte-swaps typed reads; the
     typed controllers `landReadU8/S16/U16/S32/U32/F32/Vec3f/s` dispatch to
     them (this replaces the 289 typed reads at the function, not per call
     site). Handle the remaining raw reads explicitly:
     * `landLoad`'s own header/opcode reads (opcode = BE u16; model name bytes
       unchanged; header word read);
     * `landOpCameo`: tagged `CameoInst` layout or explicit BE readers for its
       `+0xA` halfwords/word fields;
     * width-mismatch sites (`bd->unk5C`, `bd->unk5E`, `plat->spin->snaps`,
       `plat->cat->launchDelay`): reproduce the original value and byte order
       the ROM writes (not a "fixed" widening);
     * raw-offset sites in `landOpPlatAttach` (Buzzer arrays at +0x34/+0x40)
       and `landOpPlatSpin` (+0x38 indexed float): use pointer arithmetic on
       the native record with explicit BE readers, matching original indexing;
     * `ACTION_BACKDROP` texture key into `CamAction.cam` and model key into
       `plat->dest->model`, and the three `nmeai.c` untyped operands: keep the
       original bit reinterpretation in native fields, converting only the BE
       bytes.
   - Port `nmeai.c`'s three `landRead*` helpers the same way; preserve the
     untyped operands' values.
   - The parser must reject/handle truncated scripts the same way the ROM does
     (returning to menu or `GAME_MODE_ERROR`), never read past the allocation.
5. **Demo records** (44 `reckeys/NN.bin`).
   - `loadRecord(count)` scans BE size prefixes, allocates `"RecKey"`, and
     converts pairs of BE `s16` `(frame, buttons)` to host `s16`, replacing the
     word read via `PCwrite`/record writer as needed. Terminating `-1` stays
     `-1`. `padReadDemo` works unchanged.
6. **Audio data** (songs + sample banks).
   - `sndBankInit`/`sndPlaySong`: parse BE `SeqSong` headers, stream tables,
     envelopes, drum maps, `SeqBank` keys/tunes/waves, `ALWaveTable`, ADPCM
     loop/book records into native records. Sample wave data stays in the ROM
     image; native `ALWaveTable.base` points at `gPortRom + wbk offset` (or the
     host copy of the wave bank); loop/book pointers point at native records.
     No relocation passes.
   - Music/sfx pointer tables: read and byte-swap headers/counts/offsets; the
     wave tables and books are small enough to parse into Jalloc/audio heap
     native records once per bank. Preserve audio heap allocation order/sizes
     where trace identity needs it.
   - The 43 sequencer event handlers (sound effect streams in `sfxdata.c`)
     remain compiled game data.
7. **Fonts/textures.**
   - `textLoadFonts`: `sFontBigGlyphs[i].buf` / help glyphs / `unk08` are
     native pointers computed from native `Texture->pixels + offset`; glyph
     offsets table entries are values, not pointers. `text.c`'s internal
     `s32`-vs-two-`u16` union must not depend on endianness: store the fields
     as proper fields or convert with explicit shifts under port.
   - `screenSprTile`: `buf = pixels + j*th*w*2` portable pointer arithmetic.
8. **Fixtures and validation.** Add Python test generators/hashes in
   `tools/parity` or `port/tests` that use `tools/gloverassets` on the user's
   ROM to assert, for every file: object count, node count, mesh count, vertex
   count, display-list command histogram, texture count/format, landscape
   record offsets, song count, wave count. Run under ASan. The parsers are
   complete when every bank/script/song/record loads with no sanitizer error
   and invariants match the Python reference.

Exit criteria:

- All 56 object banks, 20 texture banks, 48 landscapes, 60 songs, 2 ptr/wave
  bank pairs and 44 demo records parse natively.
- No in-place relocation code remains in the port build; no `Obj`/`S1` casting
  in port paths; no raw big-endian asset bytes are interpreted as native
  integers.
- Native heap has enough headroom for the largest level load (raise default
  heap size if needed; track the high-water mark).

### W5 — Renderer (3–4 engineer-weeks, starts with a one-week spike)

**Spike (first week, decision gate).** Integrate the pinned LUS commit in a
small standalone test program: create `Fast3dWindow`, configure the F3DEX 1.x
GBI handler, submit a 16-byte `Gfx` list with `G_MTX`, `G_VTX`, `G_SETTIMG`
(raw texture bytes from a local pointer), `G_SETTILE`/`G_LOADBLOCK`/
`G_LOADTLUT`, `G_SETCOMBINE`, `G_TRI2`, and confirm output. Confirm raw
texture pointer support (Simple Method from the LUS porting guide) and D3D11/
OpenGL backends on Windows and OpenGL on Linux. If a needed LUS API is not
exposed, prefer a small adapter-side patch pinned in `patches/`; if raw
textures/debug textures are not viable, fall back to a tiny texture-resource
shim owned by the adapter. Do not proceed to full renderer work until this
test renders and clears a textured triangle through LUS.

Tasks:

1. **C render ABI** (`port/render/render_api.h`): init/shutdown, create
   window, begin/end frame, submit ordered display-list spans, present,
   resize/fullscreen, capture PNG, texture-dirty notification, debug overlay
   off. All LUS types stay inside `.cpp`; everything else calls C.
2. **Port GBI** (`port/include/PR/gbi.h` + `gbi_compat.c`):
   - `Gfx` layout static-asserted against `Fast::F3DGfx`; constants from
     `lib/libultra/include/PR/gbi.h` (F3DEX_GBI command bytes).
   - Implement `gSP*`/`gDP*`/`gs*` macros in SDK shapes used by game code,
     emitting 16-byte commands with native pointer words. Ensure `gs*` forms
     remain valid static initializers in the three files that have static
     render-state lists.
   - Port `OS_K0_TO_PHYSICAL(ptr)` to `(uintptr_t)(ptr)` for C command operands;
     audit hand-built `w1` stores (370 left in matching tree: main.c -O0
     functions, objbank.c meshDraw/texLoad, hud bar) so every pointer operand
     is widened natively. Where an -O0 function computes a frame-relative
     address, use typed fields/offsets instead of raw integer offsets.
   - Command conformance test list: all commands used by the game, asset lists,
     `sp` library and backdrop; assert LUS interprets each (inspecting output
     or the interpreter state) before gameplay render bring-up.
3. **Frame area and tasks.**
   - Replace raw `GfxFrame` `0x2B230` arithmetic with a typed native frame
     structure (projection matrix, identity/look-at matrices, look-at-hilite
     data, native `Gfx` array, optional vertex staging), or guard the raw
     offsets with port constants. Recalculate list capacity in bytes for
     16-byte `Gfx` (`GFX_DL_MAX` must be checked as bytes, not command count).
   - `gfxCloseTask` records each task's list range and metadata natively;
     graphics phase builds the same task sequence as the original: clear
     (color/z), backdrop (now F3DEX texture rects), world scene, HUD/text/fade,
     profiler/swap. Renderer submits them in order with the same RDP state
     transitions and presents on the swap task.
   - `gDisplayListHead` and all `(Gfx *)ptr + N` arithmetic audited; never
     mix byte offsets and command arrays.
4. **Matrices and GU.**
   - Compile libultra `gu` C sources for the host with port headers
     (`Mtx` = 16 s32, `MtxF` = 16 f32). `guMtxF2L`, `guPerspective`,
     `guLookAt`, `guLookAtHilite`, `guTranslate`, `guMtxCatF/L`,
     `guMtxXFMF`, `guRotateF`, `guScaleF` feed fixed-point matrices to LUS.
   - `buildStatMtx` and frame matrix slots (`gGfxFrame+0x80` in matching
     code) use native typed offsets.
5. **2D path.**
   - Compile `lib/libultra/src/sp` for the host against port GBI/native
     pointers (`Bitmap.buf`, `sp->rsp_dl_next`). Its output is F3DEX texture
     rectangles/loads; test text rendering, HUD, screens and fades.
   - Replace Sprite2D backdrops: under `GLOVER_PORT` re-implement
     `backdropDraw` to emit equivalent F3DEX texture-rectangle commands (using
     the texture's format/size, scale/flip and scroll wrap logic from
     `screen.c`), or add a Sprite2D-to-texrect pre-pass in the adapter.
     Do not teach LUS Sprite2D. Verify each backdrop bitmap, wrap and flip.
6. **Textures and cache invalidation.**
   - Pass raw N64-order pixel/palette bytes to LUS. Verify CI4/CI8 palette
     lookups (RGBA5551 TLUT), RGBA16 and IA16 output.
   - Dynamic content must not use stale cache entries: palette-cycling
     (`texAnimatePalettes`), `texBlur` on `gTexRestart`/`gTexBubble`, ball
     texture scrubbing/palette copy in `ball.c`, texture swaps through
     `gGballTexWord`/etc., and `gFadeTex`. Add a port notification
     (`port_render_invalidate_texture(pixels, palette)`) at each mutation or
     swap site, or a deterministic "dirty textures this frame" list. Unit-test
     by rendering a palette-cycled texture over frames and comparing to
     expected pixels.
7. **Presentation.**
   - Window default 960×720 (4:3), resizable, nearest/linear filtering
     options later; fullscreen letterboxes/pillarboxes to 4:3 by default so
     2D layout is unchanged. Internal 320×240-equivalent LUS viewport scaled
     by integer/window scale; vsync option; uncapped presentation does not
     affect logic pacing.
   - Null/headless renderer accepts lists, advances frame state and exposes
     command statistics for traces.
   - Screenshot capture via renderer readback to `<user-data>/screenshots/`;
     demo debug output optional.
8. **Visual validation.** Capture reference frames from the ROM emulator
   (angrylion VI output) for boot logo, title, presentation, practice, and one
   frame of each world/boss. Use side-by-side/perceptual-diff artifacts (not
   pixel-exact gates). Cover all 17 asset opcodes, `G_MODIFYVTX` UV/colour
   updates, culling, lighting, fog, 2D/text, transparency ordering and
   framebuffer fills.

Exit criteria:

- Window opens on Windows and Linux, accepts input, presents 60 Hz frames.
- Boot/title/attract demo/practice render recognisably faithfully, with
  palette animation, text, HUD, backdrops, transparency and dynamic textures
  correct on review.
- Display-list semantic trace (opcode/state summary) matches expected frame
  structure; no unhandled opcodes or invalid memory accesses under ASan.

### W6 — Audio (3–4 engineer-weeks)

Tasks:

1. **Build the audio stack for the host.**
   - Compile `lib/audiodrv/src/{sequencer,audiomgr,synth}.c` and
     `lib/libultra/src/libaudio/*.c` with port headers and fixed-width types.
     IDO-specific code has no semantic dependence on the compiler; host
     Clang/GCC output must produce the same arithmetic results.
   - Replace audio task queues/threads with the synchronous audio tick.
   - `audioinit.c` keeps config (22,050 Hz, 3 frames per field, 24 tracks,
     0x30000-byte audio heap, 40 DMA buffers, sfx streams/priorities) and
     `sndInit`/`sndPlaySongBank`; remove the wrapper extern lists in favour of
     port asset addresses.
2. **Native audio command ABI.**
   - Under `GLOVER_PORT`, widen `Acmd` (or replace with a C struct with
     `op` + native pointer/size fields) and update the `aSetBuffer`, `aLoadBuffer`,
     `aSaveBuffer`, `aDMEMMove`, `aMix`, `aEnvMixer`, `aResample`, `aADPCMdec`,
     `aInterleave`, `aSetVolume`, `aSetRate`, `aAddMixer`, aux-bus and effect
     commands emitted by libaudio to write 64-bit/native pointers.
   - No libaudio code may pack a host pointer into 32 bits. `amHandleFrameMsg`
     passes the native `Acmd` list directly to the mixer instead of building
     an RSP task.
3. **C `aspMain` mixer.**
   - Implement the 16 audio microcode commands used by libaudio's effect chain
     (ADPCM decode, resample, envelope mixer, main/aux mixers, interleave,
     save/load buffer, filters, parameter commands), following
     `lib/ucode/src/aspMain.s` as the specification. Accumulate in fixed point
     with the same rounding/clamping widths; verify each effect stage against
     small hand-computed cases.
   - Mixer output: 16-bit stereo frames at the virtual AI rate (22,050 Hz),
     matching `frameSamples` and channel ordering. No GPU/OS dependency.
4. **Sample fetch.** Replace `amDma`/PI transfers and ROM cache logic with
   direct host reads from the mapped ROM using native `ALWaveTable.base`
   pointers (or a host copy of the wave banks). Keep ADPCM loop/book state
   native and correct. `osAi*` shims model the deterministic DAC backlog used
   by `amHandleFrameMsg` (`osAiGetLength`, `osAiSetFrequency`,
   `osAiSetNextBuffer`); tune the virtual backlog model until the sequence of
   `frameSamples` matches the reference trace for each frame interval. The
   request ring, pause/resume messages, `sndTick` once per field (about three
   handler calls per 1,104-sample audio frame, scheduled by `alAudioFrame`'s
   sample clock) and 60 Hz field-rate tempo math stay in the game's sequencer.
5. **Audio tick and output.**
   - Every third VI, generate one audio frame on the main loop. The PCM is
     appended to a lock-free ring buffer. A device thread/callback drains it;
     the device thread never reads or writes game/sequencer state.
   - Output backends: SDL3 default (Windows/Linux); optional WASAPI later.
     Open at 48 kHz stereo if the device does not accept 22,050 Hz, with a
     fixed deterministic resampler on the output side; latency 30–60 ms.
     `--mute`/null output still runs generation for traces.
   - Pacing: if the ring is under-run in display mode, repeat the last
     generated frame rather than changing game-time audio ticks; in headless
     mode there is no device and frames are generated on virtual ticks.
6. **Audio parity and measurement.**
   - Trace sequencer/player state per game frame and audio-tick count:
     tracks, clocks, note/instrument state, volume, voices, synth globals,
     effect state, request ring, frame sample counts.
   - Capture ROM PCM from the emulator's audio callback per frame. Compare
     port PCM per audio frame: first require matching frame counts and
     sequencer state; then waveform correlation/RMS within tolerance; aim for
     bit-exact output where the C mixer allows it, but do not block gameplay
     bring-up on bit-exactness.

Exit criteria:

- Boot, attract demos, practice and all 46 demo scenarios keep matching audio
  state; PCM is present, gapless, correctly paced and free of clicks/overruns;
  audio works on both Windows and Linux.

### W7 — Parity harness and QA tooling (2 engineer-weeks, then ongoing)

Build `tools/parity/` on the existing demotest infrastructure. It needs to
answer "what is the first game frame and field where the port differs from the
ROM?" not just "RAM hash differs".

1. **Reference side.**
   - Reuse `tools/demotest/retro.py` and scenario definitions/scenarios where
     possible; do not change demotest's pass/fail criteria.
   - Sample the ROM once per settled game frame (game thread blocked on the
     frame message after processing one frame), not every 4th VI. Record the
     frame key `(frame_index, mode, level, gModeTicks, gModeFrames,
     gFrameInterval, audio_ticks)` and the VI count since boot.
   - Tag every scenario with the exact ROM SHA-1, core version and schema
     hash. References live in gitignored `parity_ref/` and are regenerated
     when any of those change.
   - Scripted keyboard/stick streams keyed by VI are converted once to
     game-frame inputs using the ROM reference run.
2. **Schema and canonical values.**
   - Generate `parity_schema.json` from the C headers using
     `notes/reconcile/inventory.py`'s layout engine (N64 offsets/types for the
     ROM side) and a native field manifest for the port side. Add
     `static_assert(offsetof(...))` generated checks to pin field offsets on
     the port.
   - Cover the 24 tracked records from `demotest` plus: `gGameState`,
     mode/level/frame/random-seed globals, Jalloc live block table, EEPROM
     image hash, audio sequencer/voice state and task sample counts, and the
     texture-binding words (`gGballTexWord` etc.).
   - Canonical encoding: integers numerically, floats as IEEE bit patterns or
     exact values, strings as bytes, no padding. Pointers are never compared
     by address:
     * static/global target → `(symbol, offset)`;
     * Jalloc block target → `(tag, ordinal among live blocks with that tag,
       offset)`;
     * object-bank target → `(bank id, object id/offset)`;
     * code/rodata target → symbol + offset if known;
     * NULL → null.
     Unknown pointers fail loudly with the field path so the schema/identity
     table can be extended.
   - Optional render summary per frame: task count, display-list command
     counts/hash, triangle/vertex counts, texture keys used. This catches
     draw-pass regressions without GPU pixel comparisons.
3. **Port side tracing.**
   - Behind `GLOVER_PORT_TRACE`, emit a binary trace record after each host
     loop iteration plus a human-readable JSONL conversion tool. Include
     scenario input frames, game frame, audio tick count and canonical
     fields.
   - Add `--scenario NAME` support that applies the same pokes/inputs as the
     demotest scenarios (through a port test-hook table, never by raw host
     addresses), or replay equivalent input scripts. Demo playback itself
     stays the game's own `padReadDemo` path.
   - A tester mode runs a scenario headlessly and writes one trace; a differ
     reports first differing frame/field, value pairs, pointer identities,
     and frame-key mismatches (scheduling divergence) separately from value
     mismatches.
4. **Unassigned reads and oddities.**
   - For each site in `notes/port/UNASSIGNED_READS.md`, run the ROM reference
     under emulator breakpoints/watchpoints (or a diagnostic ROM in a scratch
     tree) at the path's PCs and record the actual value produced on each
     scenario that reaches it. Record the measurement method and PC in the
     note. Update the port's deterministic initial values and regenerate
     references/expectations.
   - Add targeted unit/scenario tests for `gMsgTimeUp` on `prevWorld` > 0
     (if reachable via a test poke) and for float→unsigned edge values.
5. **CI and commands.**
   - `tools/parity/record.py` (ROM references), `run.py` (build + port trace +
     diff), `--quick` (boot, demo-16, practice) and full suite (all 46
     scenarios). Playback outputs and reference caches are gitignored.
   - CI jobs: compile/link + unit tests without ROM on every PR; quick parity
     with cached or secret-provided ROM/references; nightly/manual full
     parity; port build artifacts.

Exit criteria:

- A one-command diff tells the first game frame and named field where parity
  breaks, distinguishing game-state, audio-state, heap and scheduling
  divergences.
- Quick suite runs in CI; at least `boot`, `demo-16` and `practice`
  references are recorded and diffable.

### W8 — Parity burn-down and gameplay completion (2–3 engineer-weeks)

1. Run the quick scenarios to first parity, fixing divergences by category
   (asset values, scheduler phase order, input timing, save pump, float math,
   uninitialised reads, texture/audio state).
2. Run all 46 scenarios headless with null renderer/audio device (audio still
   generated and traced) to completion. Triage every mismatch; do not add
   tolerances for game-state fields — they must match.
3. Turn on the renderer and audio device for manual playthrough:
   - front end: logos, title, attract cycle, save-slot select/new/continue,
     name entry, options (sound/music), records, level select, language
     select;
   - each world's three stages, boss and bonus level, wayroom/hub/cave,
     intro, outro, credits/fly-through;
   - pause menu, restart/quit, cheats/debug keys if reachable, time trial,
     practice, demo playback, controller diagram, error screen;
   - save/load across restarts, corrupted-save repair, fresh-save defaults;
   - window resize/fullscreen, focus loss, alt-tab, controller hotplug,
     keyboard mapping, audio device failure/reopen, vsync on/off, 50/60/120/
     144 Hz displays, long soak (30+ minutes, level transitions, repeated
     attract cycles), memory/heap high-water, ASan/UBSan soak.
4. Unassigned-read paths: confirm every measured value in W2/W7; keep a
   one-time log when a buggy path executes so QA sees it.
5. Optional visual/audio polish only after state parity: fog/lighting look,
   texture filtering, backdrop scaling, audio mix balance. Keep fixes
   renderer-side or opt-in; never change simulation state to make a picture
   match.

Exit criteria (M7):

- All 46 scenarios pass frame-by-frame game-state and audio-state parity.
- Manual playthrough of the complete game works on Windows x64 and Linux x64
  with keyboard and gamepad.
- No known crash, hang, save corruption, or sanitizer failure in release-path
  runs.

### W9 — Packaging, docs and release (1–2 engineer-weeks)

1. CMake install rules, packaging (Windows zip with required DLLs, Linux
   tar.gz/AppImage optional), CPack presets, reproducible release builds and
   symbol artifacts.
2. README for players: own-ROM requirement and hash, supported OS/GPU,
   controls, config/save/log locations, known differences, credits/licences.
3. Third-party licence notice file (LUS + Fast3D + SDL3 + others) and SPDX
   headers/attribution for vendored dependencies. Confirm no GPL code or
   game assets are shipped.
4. CI release workflow building Windows and Linux x64 artifacts, running unit
   tests + quick parity (when ROM secret is configured), uploading artifacts
   and attaching checksums; matching CI jobs remain untouched and green.
5. Smoke test on clean Windows 10/11 and Ubuntu LTS machines/VMs: missing ROM
   message, valid ROM launch, play, save, quit, relaunch, continue.

Exit criteria (M8): tagged `v0.1.0` artifacts available for both targets,
documented and smoke-tested; matching build still byte-exact.

### W10 — Optional post-1.0 work (not scheduled)

Widescreen (camera aspect + 2D anchoring), higher
resolution UI, mod/asset archive loader, emulator-compatible save import/
export, ARM64/macOS, custom texture packs, debug overlay. Each is opt-in and
must not alter the default parity configuration.

---

## 6. Parity protocol in detail

This section is the contract between the port and the reference harness.

### 6.1 Sampling points

- **ROM:** at each "settled" point (game thread blocked waiting for its next
  scheduler message after processing a frame message), record once. Count
  settled points since power-on as `frame_index`. Record the VI count and
  frame-key fields.
- **Port:** at the end of each host loop iteration that ran a game update,
  after the graphics phase and before the next VI. Record once. If a port
  frame-key field differs from the reference at the same `frame_index`, report
  a scheduling divergence before comparing values.
- Scenarios whose attract records end or stall, and the 1500-VI cuts used by
  `demotest`, keep the same ending rules as `tools/demotest/scenarios.py`.

### 6.2 Compared state

| class | content | gate |
|---|---|---|
| core/mode | `gGameState`, mode/level/frame counters, `gFrameInterval`, RNG seed, input/Pad state, `gDemoMode` | exact |
| gameplay records | the 24 tracked records from `demotest`, plus player/ball/camera, actors, enemies, bullets, particles, platforms, collectibles, puzzles, sprites and lists reachable from them | exact field-by-field |
| heap | live Jalloc blocks: tag, size, used, static/dynamic side and order; canonical pointers to blocks | exact, except host addresses |
| saves | in-memory EEPROM image and checksums after each save operation; file image on disk | exact within native save format |
| audio state | sequencer tracks/clocks/envelopes, voices, synth/effects globals, request ring, per-tick generated sample count | exact |
| audio signal | PCM samples per audio frame | start with correlation/RMS tolerance; tighten toward exact |
| render | frame task list, command counts/hash per opcode, geometry counts, texture bindings; optional canonical display-list sequence | exact structure per frame; visual review separate |
| screens | reference screenshot vs port screenshot at scenario landmarks | perceptual threshold + human review, artifacts on failure |

Volatile classes from `demotest` (thread records, raw display-list memory,
stack contents, profiler timestamps, framebuffer bytes, OS/audio internal
state that no longer exists) are not compared.

### 6.3 Expected differences to document, not hide

- Native pointer values, heap addresses, object addresses and record sizes.
- Aligned/padded fields not written by game logic.
- Host `sprintf` output for debug-only strings (not part of gameplay state).
- Profiler numbers (`gProf*`), virtual clock counters and `measureRetrace`
  results. The profiler should be off in parity runs.
- Renderer pixels: LUS Fast3D is not angrylion; compare visually/perceptually
  and use semantic draw data for automated checks.

---

## 7. Subsystem details

### 7.1 Game files: what changes and how

| matching file / area | port treatment | shared-tree touches |
|---|---|---|
| `src/game/main.c` | boot/idleproc/mainproc/gameLoop/controllerThread/graphicsThread/measureRetrace replaced by port phases; `levelUpdate`, gfx state helpers stay compiled | `#ifdef GLOVER_PORT` around platform functions; shared `gfx` helpers adapted to port pointer/frame types where needed |
| `src/game/sched.c` | excluded from port; `port/runtime/scheduler.c` owns scheduler phases, `gFrameInterval`, event counters | none (whole-file exclusion; no shared guard needed) |
| `src/game/jalloc.c` | allocator stays (its `JallocBlock.addr` is already a pointer); `DMAGetSize`/`DMAMemory` replaced by ROM/FLA2 service; dump formatting for 64-bit pointers | guard/replace the two DMA functions; port heap initialisation |
| `src/game/objbank.c` | bank/relocation/landscape/record loaders replaced by `port/assets` calls; mesh drawers/find/draw helpers stay | guard `Obj`/`S1` relocation code; replace `dlRelocate`/`mdlRelocate`/`objReloc`/`objBankLoad` bodies; `loadLandscape`/`loadRecord` bodies; no raw offset math in port |
| `src/game/texbank.c` | `texBankLoad` parses native; palette animation uses native record; texture dirty notifications | guard `TexRecord`/loader; header `Texture` port fields; fix `gPalAnimTex` cast |
| `src/game/landload.c` | parser logic stays; `landRead*` and raw opcode/operand reads byte-swap; model names are bytes | guard readers and the raw-width cases listed in W4; no duplicated parser |
| `src/game/nmeai.c` | same reader changes for enemy programs | guard its local readers and 3 untyped operands |
| `src/game/savegame.c` | logic/checksums stay; spin-waits call `port_save_drain`; `eepDelay` no-op | `#ifdef GLOVER_PORT` in wrappers and `eepDelay` |
| `src/game/sound.c`, `audioinit.c` | game sound layer/init stay; local `D_B...[]` externs become generated ROM expressions; audio init reaches port manager | `#ifndef GLOVER_PORT` around local extern lists; port audio manager glue |
| `src/game/screen.c` | sprite/HUD logic stays; `backdropDraw` emits port F3DEX commands instead of Sprite2D; buffers sized for 16-byte `Gfx` | guard backdrop functions; native sprite/display-list pointer fields in `screen.h` |
| `src/game/text.c` | glyph buffers computed from native texture pointers; endian-unsafe text union made portable | port type guards; `textLoadFonts` small port branch if needed |
| `src/game/debug.c` | host file calls through port `PC*`; screenshots via renderer | mostly unchanged; port path mapping in runtime |
| `src/game/messages.c`, `game.c` | `gMsgTimeUp` widened under port; other logic unchanged | guard `gMsgTimeUp` initializer/declaration |
| `src/game/player.c`, `nme.c`, `levelcode.c` | unassigned locals get measured deterministic initial values under port | small `#ifdef GLOVER_PORT` initialisers/comments; no logic changes |
| `src/game/*` float→unsigned sites | explicit helper conversions under port | mechanical guards; matching build keeps exact spelling |
| `include/*.h` | port-native pointer/type definitions only where the N64 type cannot hold host pointers/values; `static_assert`s | `#ifdef GLOVER_PORT` members/typedefs; objcheck after each |
| `lib/libultra/src/{gu,sp,libaudio}` + `sinf/cosf` | compile selected C sources for host with port headers | no matching changes; port GBI/headers supply types/API |
| `lib/audiodrv/src/*` | compile for host; native audio manager/task path and `Acmd` through port glue | small port guards for task submission/DMA hooks or replace via macros in port `abi.h`/`amDma` |
| `lib/libsn`, `lib/ucode`, `lib/libgcc`, all `.s` | excluded | none |
| `src/bss_unowned.s` | not compiled; generated C definitions | none |

### 7.2 Display-list conversion rules (asset lists)

Input command stream: 8-byte big-endian `(w0, w1)`. Output: native 16-byte
`Gfx` commands for LUS's F3DEX 1.x handler.

| asset opcode | conversion |
|---|---|
| `G_VTX` | allocate/copy native `Vtx[]` from bank offset `w1 & 0xFFFFFF`; convert each vertex's `s16` fields with BE reads; set `w1 = (uintptr_t)vertices`; keep `w0` immediate fields (`v0`, `n`, length) |
| `G_TRI1`, `G_TRI2`, `G_MODIFYVTX`, `G_CULLDL`, `G_SETGEOMETRYMODE`, `G_CLEARGEOMETRYMODE`, `G_SETOTHERMODE_H`, `G_SETTILE`, `G_SETTILESIZE`, `G_LOADBLOCK`, `G_LOADTLUT`, syncs, `G_ENDDL` | copy `w0`/`w1` numerical fields |
| `G_SETTIMG` + next `G_SETTILE` | replace texture-key operand with native `Texture->pixels`; commands remain in order |
| `G_SETTIMG` + next `G_RDPTILESYNC` | replace palette-key operand with native `Texture->palette` |
| texture-load sequences | keep the command count/order the original skips (0x38 bytes for image sequences, 0x30 for palette sequences) so subsequent commands line up |
| special model names (`gball`, `cball`, `GShinL`, `GShinR`, first `gbl_bt`) | save pointer to the rebuilt native `G_SETTIMG` word in the corresponding global for later swaps/dirty tracking |

The port must also handle game-built lists, which use pointers for `G_MTX`,
`G_VTX`, `G_MOVEMEM`, `G_DL` and static lists; the port GBI macros emit those
pointers directly.

### 7.3 Audio frame scheduling

- One audio frame is generated every third VI, independent of
  `gFrameInterval`: 20 audio frames/s, 60 fields/s, 22,050 Hz output.
- `alAudioFrame` invokes the game's `sndTick` once per field (calling its
  client handler whenever the sample clock crosses the field length; about
  three times per audio frame). The amount of audio in a frame (`frameSamples`)
  is the frame-aligned value derived from `gAudioFrameSize` and the virtual AI
  backlog (Section W6). The sequencer's tick clock is the 60 Hz field rate, not
  the video refresh rate of the host monitor.
- Every generated audio command is executed into a stereo 16-bit buffer;
  that buffer is queued to the output. `sndPlaySound`/`musicPlay` calls from
  a game update become audible according to the fixed phase order chosen in
  M4; document whether the audio tick at a shared VI sees requests posted by
  that VI's game update.
- No audio logic runs on the device thread.

### 7.4 Save file

`<user-data>/Glover/saves/glover.sav`:

- header: magic `GVR8`, version, payload length, header CRC;
- payload: the 4,096-byte EEPROM image, raw bytes as accessed by the game
  (`SaveSlot`, `HiScore`, `LevelBest`, checksum `s32`s in native little-endian
  layout). Game checksums are computed over these bytes, so internal
  validation is unchanged.
- Writes are synchronous to memory, then atomically flushed to disk.
- Fresh file: 4 KiB zeroes (game probes/checks signature and writes defaults
  as on a new cartridge).
- The port never changes `savegame.c`'s layout/logic; the only save-layer
  change is the EEPROM transport and removal of the 20 ms waits.
- Emulator `.eep` import/export is a post-1.0 convenience (big-endian field
  conversion plus recomputed checksums).

### 7.5 Input mapping

| N64 input | keyboard default | gamepad default |
|---|---|---|
| A / B | X / C (or Z/C) | A / B |
| Z | Left Shift | Left trigger |
| L / R | Q / E | LB / RB |
| Start | Enter | Start |
| D-pad | Arrow keys | D-pad |
| C-buttons | I/J/K/L | Right stick (digital thresholds) + face-button modifier if desired |
| analog stick | WASD | Left stick |

All bindings go in `config.ini` beside `glover.sav` in the save directory
(overridable with `--config`/`$GLOVER_CONFIG`). The game's own
`padRead` clamps and applies its dead zone; the host backend passes raw N64
range values and full-resolution stick data. `gPads[4]`/debug port remain
available only if debug controls are enabled in config.

---

## 8. Milestones and schedule

Estimates assume a small team (2–3 people or agents) working in parallel with
one integrator; single-engineer calendar time is roughly 1.7–2× longer.
Ranges are ±30%.

| milestone | target | gate / evidence |
|---|---|---|
| **M0 Baseline frozen** | week 0.5 | baseline `make verify`, `make objcheck`, `make demotest` green; toolchains/dependency pins/ROM hash recorded; this plan and ADR notes committed |
| **M1 Port skeleton links** | week 2 | CMake headless build on Win64/Linux; generated bss/asset headers; all game C compiles; stub main starts; matching CI still green |
| **M2 Headless boot loop** | week 4 | ROM verified/mapped; boot init and front-end loop run for thousands of VIs with null renderer/audio; deterministic across runs; trace v0 emitted |
| **M3 Assets native** | week 6–7 | all banks/landscapes/songs/records parse and validate under ASan against gloverassets counts; no relocation/endian hazards |
| **M4 Quick logic parity** | week 8–9 | `boot`, `demo-16`, `practice` non-audio state match ROM per game frame; phase order frozen; unassigned reads measured; first-difference diff works |
| **M5 Windowed visuals** | week 10–11 | LUS spike passed; GBI/all 17 opcodes/Sprite2D rewrite; title/attract/practice screens reviewed against references; dynamic textures/palette animation correct |
| **M6 Audio parity** | week 12–13 | audio stack + mixer + output working; audio state matches in quick suite; PCM correlation passes; device output on Win/Linux |
| **M7 Full parity** | week 15–16 | 46/46 scenarios pass state + audio; complete manual playthrough; save/load/input/soak/sanitizer checks pass |
| **M8 Release 0.1** | week 17–18 | tagged Win64 + Linux x64 builds, clean-machine smoke test, player README, licence notices, CI artifacts |

Critical path: M1 → M2 → M3 → M4 → M6 → M7 → M8. W5 (renderer) can start
its LUS spike during M2 and run in parallel with W4/W6 once the GBI layout is
fixed. W7 (parity harness) starts with M2 and feeds every later milestone.

### Parallel work split (if using worktrees/agents)

- **Integrator / build:** W1, W2, CI, merges, parity runs.
- **Assets stream:** W4 (parsers and tests) after W1 headers; depends on D3/D9.
- **Render stream:** W5 after LUS spike and GBI header; can stub game input
  frames until assets land.
- **Audio stream:** W6 after W1 headers; can unit-test mixer against synthetic
  command lists before assets/scheduler are ready.
- **Parity stream:** W7 after W2; records references and builds differ while
  other streams work.

Merge rule: each branch keeps `make objcheck` green; port-only directories
merge freely; shared-tree guards require integrator review and a verified
baseline.

---

## 9. Immediate next steps (first 10 working days)

1. **Day 1 — baseline and pins.** In a Linux/WSL/container checkout with the
   user's ROM, run `make setup`, clean `make`, `make verify`, `make objcheck`,
   `make demotest-ref` and `make demotest-quick`. Record tool versions, LUS
   candidate commit (`759b13401cd6903daa67a00a753066f791622e78` observed on
   2026-12-14 is the validation candidate, not yet adopted), SDL3/vcpkg
   versions, and the ROM hash. Create the plan/ADR link in `notes/README.md`.
2. **Days 2–4 — W1 skeleton.** Add CMake presets, `port/` directory, port
   include tree, `GLOVER_PORT` define, LUS submodule pin, generated
   `bss_unowned.c`/`asset_addrs.h`. Compile the first game files headlessly.
3. **Days 5–6 — header/ABI sweep.** Compile all `src/game` C against port
   headers; fix `Gfx`/`Mtx`/`Texture`/pointer/`Acmd` blockers or log them as
   seam work. Add size/offset asserts and generated checks for `bss_unowned`.
4. **Days 7–8 — minimal runtime.** Implement ROM verify/map, Jalloc heap,
   virtual clock, null renderer/audio, port `main()` and init order. Boot to
   the front-end frame loop with stubbed asset/input paths.
5. **Days 9–10 — trace and audio/asset foundations.** Record trace v0 after
   each simulated frame; start `tools/parity` schema generator; land FLA2/BE
   reader and first parser unit tests; run the LUS spike test in parallel.

---

## 10. Risks, unknowns and decisions

### 10.1 Top risks

| risk | impact | mitigation |
|---|---|---|
| LUS API/version drift or mismatch (native `F3DGfx`, raw texture support, F3DEX handler, Sprite2D gap) | renderer schedule slips | pin a commit; one-week spike before W5 commits; wrap LUS behind C ABI; small tracked patches if needed; fallback is LUS Fast3D + own window/texture glue, not writing a renderer from scratch |
| Asset conversion bugs (node/mesh/DL fields, texture lookup order, vertex byte order) | wrong models, crashes, trace mismatches | native parser unit tests vs `gloverassets` counts/hashes; per-opcode conformance tests; semantic frame traces; visual review against angrylion captures |
| Flattened scheduler differs from threaded ROM timing (phase order, lag, `gGfxFrameCount`) | game-state divergence in simulations/RNG/heap | fixed loop phases validated by W7 traces; compare frame-key fields before values; keep virtual VI clock exact |
| Old-code UB changes under a modern compiler (uninitialised locals, aliasing, overflow, float→unsigned) | subtle gameplay divergence | flags in W2; explicit helpers; measured unassigned values; parity traces catch differences; sanitizer runs on port code |
| Audio mixer work larger than expected / not sample-exact | audio milestone slips, possible gameplay audio-state drift | split audio state parity from PCM tolerance; implement 16 commands incrementally with per-effect unit tests; fixed-point C mixer from `aspMain.s` spec; no device thread touches state |
| Texture cache staleness for animated/modified textures | visible glitches | explicit dirty/invalidate hooks for the known dynamic textures and special DL words; frame-over-frame visual tests |
| Windows toolchain/ABI friction (Clang-CL + LUS + vcpkg) | build delays | validate in W1; keep Linux reference build; avoid MSVC C frontend; pin presets and deps |
| Cross-thread blocking loops missed in flattening | hangs at boot/save/audio | source-wide scan of waits/queues/threads; save pump + synchronous audio tick + boot sequence listed in W3; headless smoke tests |
| Scope creep (widescreen/60fps/modding/save import) | core port delayed | non-goals in section 1.2; optional work only after M7; flags off by default |
| Licence/asset contamination | release blocked | ROM/excluded data gitignored; licence audit; no GPL mixer code; third-party notices |

### 10.2 Decisions for the owner (with proposed defaults)

| question | proposed default |
|---|---|
| libultraship pin | pin the validated commit from the W5 spike; record it in `README`/CMake; candidate observed 2026-12-14: `759b13401cd6903daa67a00a753066f791622e78` |
| rendering backend default | OpenGL 3.3 on Windows and Linux first (D3D11 optional Windows backend after M5) |
| audio device backend | SDL3 default; WASAPI optional later |
| port-layer licence | CC0 1.0 for new port code, third-party notices for dependencies |
| default window | 960×720 windowed, 4:3 letterboxed in fullscreen, resizable |
| Jalloc heap size | 32 MiB host allocation, tuned from high-water data; preserve allocator semantics/tags |
| save file compatibility | native raw 4 KiB EEPROM image in versioned container for 1.0; emulator import/export post-1.0 |
| unassigned-read paths that never occur in valid content | define measured/derived deterministic residue, log once when hit; no crash, no invented gameplay rule |
| release targets | Windows 10/11 x64 and Linux x86-64; ARM64/macOS later |

---

## 11. Definition of done for 1.0

- Windows x64 and Linux x64 release builds run from a clean machine with
  only the user's ROM (verified SHA-1) and open a 60 Hz window.
- All 46 parity scenarios pass exact game-state and audio-state checks per
  game frame; audio PCM meets the agreed tolerance and is glitch-free.
- A complete manual playthrough is possible with keyboard and gamepad:
  title, saves, options, records, every world/stage/boss/bonus, intro, outro,
  credits, time trial, practice, demos.
- Save files persist across restarts; corrupt saves repair like the original;
  no crashes/hangs in 30+ minute soak and sanitizer runs.
- The matching build is still byte-exact and passing CI; no ROM/assets are
  present in commits or release artifacts; licences and notices are complete.
- Player README explains ROM requirement, controls, save/config/log paths,
  supported platforms and known differences (e.g. renderer visual differences
  from N64 angrylion output).

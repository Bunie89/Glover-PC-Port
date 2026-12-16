# Native x64 PC port

The port build lives beside the matching-tree build and never replaces it.
The top-level `Makefile` remains the authority for byte-exact N64 output; this
directory, the new top-level `CMakeLists.txt` and `tools/port/` contain only
port code. The phased plan is [`notes/PC_PORT_PLAN.md`](../notes/PC_PORT_PLAN.md).

## Current status (2026-12-16)

Implemented:

- separate CMake/Ninja build under `build-port/` (matching `build/` untouched);
- ROM loader with byte-order normalisation, cartridge-id check, size and SHA-1
  verification, mapped ROM spans (`gPortRom`), explicit big-endian readers;
- generated build inputs (no ROM required at configure time):
  - `asset_catalog.inc` from `tools/gloverassets/gloverassets/catalog.py`;
  - `asset_addrs.h` mapping every `D_B0xxxxxx` symbol in the tracked sources
    to `(gPortRom + ROM offset)`;
  - `bss_unowned.c` for the unmodeled `.space` labels in `src/bss_unowned.s`;
- native FLA2 (LZSS) unpacking;
- texture banks: all 20 banks parsed into native `gp_texture` records with
  pointers into unpacked N64-order data, plus `texFind`-order lookup sets;
- object banks: all 56 banks parsed without in-place relocation into native
  nodes, keys, meshes, animation templates, sprites, hit records and 16-byte
  native display lists built from the 8-byte F3DEX stream (vertex decoding,
  texture-key replacement, special ball/glove texture-word tracking);
- landscapes: record table split into native records with script spans;
- audio: both `N64 PtrTablesV2` tables + wave banks parsed into native wave,
  loop and ADPCM-book records, samples left in the mapped ROM;
- songs: all 60 SeqSong headers/tables parsed into native pointers;
- native audio runtime (`port/audio/audio_runtime.c`, `port/audio/mixer.c`):
  the host-compiled `lib/audiodrv` sequencer/synth and libultra libaudio
  stack drive a native command ABI (`Acmd` carries native pointer words) and a
  C implementation of the 16 `aspMain` audio commands (ADPCM decode, resample,
  envelope mixer, main/aux mixers, interleave, buffer save/load, filters and
  parameter commands) transcribed from `aspMain.s` fixed-point semantics.
  Native `SeqBank`/`SeqSong`/`ALWaveTable` records are built once from the
  parsed catalog banks and songs, and waves read samples directly from the
  mapped ROM (no PI DMA cache or RSP emulation).  One deterministic audio frame
  is generated on the main loop per three VIs; the cumulative sample count is
  locked to the programmed output rate (22,047 Hz from `osViClock`, 20 audio
  frames/s) rounded to 16-sample boundaries.  Windowed runs stream S16 stereo
  PCM through SDL3's default playback device (a missing/failed device warns
  and continues silently); headless runs generate the same PCM and discard it,
  and `--mute` skips opening the playback device;
- demo records: all 44 input records split and converted to native s16 words;
- all 53 shared `src/game/*.c` files compile against native headers and link;
- native game `.bss` records: actors/lists, textures, text, HUD sprites,
  objects, camera/view state, heap and runtime queues are real LP64 records
  (`port/game/port_bss.c`); only unreferenced ballast stays as byte spans;
- `texBankLoad`/`texFind` are bridged to the native texture layer;
- `objBankLoad` converts `gp_obj_bank` trees, meshes, display lists, sprites,
  hit records and animation templates into native `ActSkel`/`MdlNode` records
  and keeps the special texture-word globals live; object-bank host metadata
  is reclaimed when the game frees its bank slots;
- `loadLandscape`/`loadRecord` are bridged to the native landscape/demo tables
  (`"LandData"`/`"RecKey"` Jalloc blocks), preserving the original error text
  and mode transitions;
- the headless frame loop mirrors `gameLoop`'s mode dispatch (menu, level,
  cutscene, end-of-level/world, next-level, wayroom, error, language) and runs
  a graphics-thread pass (`portGameGfxInit`/`portGameGraphicsFrame`) with native
  `Gfx` buffers, so animation stepping, cutscene camera tracking, mesh
  deformation, HUD/fade updates and the text queue advance as in the ROM;
- host EEPROM save backend (`port/runtime/save.c`): 4 KiB image in a versioned
  `GVR8` v1 container (magic, version, payload length, header CRC-32) written
  atomically by temp file + rename; a valid save also refreshes a
  last-known-good `glover.sav.bak` beside it, and a missing/invalid live
  container recovers from that backup (with a warning containing both paths)
  instead of silently starting from zeroes; fresh files with no backup start
  as zeroes so the game writes its normal default tables; `--save-dir DIR` and
  `$GLOVER_SAVE_DIR` select the directory, otherwise `<user-data>/saves` is
  used (`glover.sav`); EEPROM command queue waits drain synchronously via
  `portSaveDrain`;
- controller input (`port/runtime/input.c`, `input_config.c`, `input_sdl.c`):
  - scripted port-0 streams (`--input FILE` / `--play FILE`): the existing
    `tools/demotest/inputs` VI-duration format and explicit frame-indexed
    streams (`# glover-input: frames` header or `.frames` suffix); scripts are
    sampled into the normal OSContPad snapshot latch, overriding port 0 while
    host input remains on the other ports;
  - optional SDL3 host backend (`--host-input`, compiled when SDL3 is found;
    `GLOVER_PORT_SDL3=OFF` forces the stub): default keyboard mapping plus
    configurable scancode bindings, up to four hot-pluggable gamepads,
    analog-stick calibration to [-80, 80], analog triggers, and an analog
    right-stick camera (on by default: yaw/pitch offsets applied on top of
    the legacy eye each tick and removed before the next, so scripted
    cameras are untouched; it never takes over in cutscenes, fixed shots,
    glides, bearing turns, the look view, demos, locks or transitions, and
    its digital C-button presses are suppressed while it is on -- keyboard
    IJKL C buttons are unaffected); snapshot latched per VI;
  - `config.ini` preset/default bindings in `port_input_config.c`, selected
    from `--config FILE`, `$GLOVER_CONFIG`, or `<save-dir>/config.ini` (beside
    `glover.sav`, so `--save-dir`/`$GLOVER_SAVE_DIR` carry it); a legacy
    `<user-data>/config.ini` is read and copied beside the save on first load
    when the standard file is missing; values are validated strictly with
    `<path>:<line>: <reason>` diagnostics (bad enums/booleans/ranges, unknown
    keys/actions, unterminated quotes, over-long lines/bindings, >1 MiB files
    and embedded NUL/binary data are rejected; a failed parse never leaves
    half-applied values). At startup a damaged/invalid file is renamed aside
    to `<file>.bad` (then `.bad.1`, ...) so the game still boots on defaults
    and the next menu change writes a fresh valid file; invalid key/pad
    binding names are repaired to their defaults with a warning and persisted.
    Saves write a sibling temp file, check flush/close, atomically replace the
    target, and leave the old file untouched with a warning on any failure;
- shared user-data paths (`port/runtime/paths.c`): Windows
  `%LOCALAPPDATA%\Glover`, Linux `$XDG_DATA_HOME/glover` or
  `$HOME/.local/share/glover`, overridable with `--data-dir DIR` or
  `$GLOVER_DATA_DIR`;
- debug/stdio (`port/runtime/debug.c`): `debugPrint` output is appended to
  `<user-data>/debug/glover.log`; `debugCrash` logs the crash text and aborts;
  SN `PCopen`/`PCread`/`PCwrite`/`PCclose` map legacy development-board paths
  into `<user-data>/debug/` by sanitized basename, with byte-count return
  semantics;
- diagnostics (`port/runtime/debug.c`): crashes/unhandled signals write a
  report with the save/config/log paths to stderr and
  `<user-data>/debug/crash.log`; `--print-paths` prints the resolved user
  data, save, config, debug-log and crash-log locations;
- CI (`.github/workflows/port.yml`): a Linux headless stub build + unit tests
  and an MSYS2 MinGW64 full SDL3/OpenGL build + tests (the ROM integration
  tests register automatically only when a verified ROM is present);
- the game boots headlessly through `initLevelSystems`, fonts, the system
  object bank, and 2,000+ front-end ticks (`--game --frames N`);
- `--game --level N` boots all 48 levels directly and runs logic plus graphics
  frames; every level passes 1,200 headless frames and the menu passes 2,400
  frames (including the tip-panel text queue, cameos, puzzle actions,
  demo-record SPBTWEEN and the intro/outro cutscenes);
- headless CLI `glover_port` (output name `glover`) that verifies every catalog
  entry against fixed reference totals, and 25 CTest unit + integration tests
  covering asset parity, the save container (including backup recovery),
  scripted/host input and config parsing/rebinding, the right-stick camera rig
  (axis shaping, orbit math and the scripted-camera gate matrix), transform
  interpolation and offscreen GL
  rendering, scripted Enhancements-menu persistence, and 16:9 / 21:9 / MSAA /
  CRT screenshot checks (see below for the full list);
  motion (when available), debug/PC-file redirection, the audio command
  mixer (ADPCM frame and state layout, resampler table/ramp, envelope mixer,
  interleave/DMEM copy), a scripted new-game name-entry/save/continue round
  trip, and representative level boots (hub, Atlantis, SPBTWEEN demo record,
  space boss, intro cutscene, tips, outro and scripted practice input).

- native OpenGL 3.3 renderer (`port/render/render_gl.c`, `asset_mesh.c`):
  the windowed/real-time loop (`--window`, 60 Hz VI clock with game frames
  every `gFrameInterval` fields -- 30 Hz logic in the front end, 20 Hz in
  levels, as the ROM's scheduler runs them -- Esc/F11, resizable
  4:3 letterboxed/pillarboxed presentation, keyboard/gamepad input on by
  default) and offscreen screenshots (`--screenshot FILE.bmp`, or `.ppm`)
  for headless runs.  Asset display lists are converted once at bank load
  into native triangle batches; deform meshes, world sprites, screen
  sprites, backdrops, text glyphs, shadows/footprints, ribbons, blur trails
  and HUD fills are drawn from the game's native records through the
  `port_gfx.h` seams.  Textures decode from the native `Texture` records
  (N64 byte order) into GL textures on demand, with palette-animation
  re-uploads.  The renderer follows the hardware pipeline state the game
  sets: per-vertex fog from each vertex's normalised-device z using
  `gSPFogPosition`'s integer coefficients, interpolated linearly in screen
  space with zero fog behind the eye (world sprites use a constant
  per-sprite factor), back-face culling from the
  geometry mode (asset batches carry the mode their display list leaves;
  deform meshes reproduce `meshDraw`'s batch-of-ten winding reversal), and
  texture wrap modes from the render tile each asset's display list sets
  (repeat/mirror/clamp per axis; screen-space tiles clamp).  Per-pass
  fragment alpha follows the game's RDP combiners: translucent models blend
  with the primitive alpha (`gDrawAlpha`), third-pass models with texel
  alpha times node alpha, and `MDL_FLAG_TOGGLE4` nodes use the TEX_EDGE
  coverage test (texels below half alpha are discarded) so cutout
  fences/eyes/signs do not draw opaque rectangles.  Third-pass colour uses
  the combiner's fog/no-fog forms (`TEXEL0 + SHADE` under fog, `TEXEL0`
  without); fog mixes RGB while preserving the combiner's alpha.  The
  framebuffer clear restores depth writes first, so each frame gets a clean
  depth buffer; world-sprite depth uses the viewport z scale (`511*32`) and
  its rectangle the inclusive RDP pixel extent; HUD fill rectangles include
  both endpoints and pack RGBA5551 colours like hardware.  Animated
  single-tile screen sprites draw the current frame, and the light-buffer
  slot cap is honoured.  Window presentation keeps 4:3 at any size with
  nearest filtering at integer multiples of 320x240 (crisp 3x default) and
  bilinear otherwise.  The texture-bank bridge owns each loaded bank per
  game slot, resolves object-bank texture keys in resident newest-slot
  order like `texFind`, frees native banks, palette-animation records and
  retired banks on level changes, and invalidates the GL texture cache so
  freed/reused memory cannot alias stale uploads.  `GLOVER_PORT_OPENGL=OFF`
  (or no SDL3/OpenGL at build time) selects the no-op stub in
  `render_gl_stub.c`, which keeps headless runs working.  Additional port
  enhancements: optional 2x/4x/8x MSAA on the scene framebuffer (resolved to
  the presentation texture), a CRT scanline upscale mode, a vertical FOV
  override applied by rescaling the projection matrix (default keeps the ROM's
  `gViewFov`), adjustable fullscreen mode (borderless or exclusive at a
  selected display resolution/monitor), VSync toggle, and `--window-size WxH`
  for explicit windowed/ultrawide captures.  Widescreen was checked at 16:9
  and 21:9 across hub, Atlantis, demo-record, space-boss, intro/outro and the
   Enhancements menus; corner HUD elements follow the window edges while
  the 3D view widens.  No HUD-scale slider or gamma correction option is
  provided yet.

Still not started: the parity harness (W7), including sample-for-sample
comparison of port PCM against an emulator/ROM reference.  The audio mixer is
currently checked against the asset ADPCM decoder and synthetic command tests,
and windowed/headless smoke runs; it still needs reference audio parity
measurement.  (The earlier libultraship/Fast3D display-list plan was dropped in
favour of this native renderer - there is no display-list interpreter.)

Known renderer differences from N64 hardware, all deliberate or accepted:
textures use RGBA8 mipmapped filtering rather than 16-bit RGBA5551 with
tile-only (non-mipmapped) filtering; the framebuffer is 8-bit-per-channel
rather than 16-bit RGBA5551; display-list `G_SETTILESIZE` sub-rectangles are
not applied (asset textures sample the whole record, with render-tile wrap /
clamp); and RDP coverage anti-aliasing is not emulated (crisp pixel edges).
The asset data has only a few DLs whose tile size differs from the texture
record, and those are clamp-wrapped or oversized full-texture cases.

## Build and test

With Clang or GCC and CMake 3.28+ / Ninja (for example MSYS2 MinGW GCC on
Windows, or system GCC/Clang on Linux):

```sh
cmake -S . -B build-port -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-port
ctest --test-dir build-port --output-on-failure
```

The CLI finds `baserom.us.z64` in the current directory, `$GLOVER_ROM`, or
`--rom PATH`. `--game --frames N` boots the native game headlessly and runs N
front-end ticks; `--game --level N --frames M` starts level N directly:

```sh
build-port/glover --rom baserom.us.z64 --check-assets
build-port/glover --list-assets
build-port/glover --rom baserom.us.z64 --check-assets --verbose
build-port/glover --rom baserom.us.z64 --game --frames 600
build-port/glover --rom baserom.us.z64 --save-dir saves --game --level 0 --frames 120
build-port/glover --rom baserom.us.z64 --input tools/demotest/inputs/practice.txt --game --level 9 --frames 240
build-port/glover --rom baserom.us.z64 --data-dir build-port/userdata --host-input --game --level 0 --frames 120
```

Windowed play (SDL3 window + OpenGL + SDL3 audio, keyboard/gamepad on by
default; `--mute` generates audio without opening the playback device):

```sh
build-port/glover --rom baserom.us.z64 --game --window --interpolate
build-port/glover --rom baserom.us.z64 --game --window --interpolate --level 0
build-port/glover --rom baserom.us.z64 --game --window --fps 144 --mute --level 0
build-port/glover --rom baserom.us.z64 --game --window --window-size 1680x720 --level 12
build-port/glover --rom baserom.us.z64 --game --frames 120 --screenshot shot.bmp
build-port/glover --print-paths --save-dir saves
```

`--print-paths` shows the resolved user-data directory, save file, config
path, debug log and crash log; crash reports also list the save/config paths
and are appended to `<user-data>/debug/crash.log` (stderr gets the same
message).  Unhandled signals/exceptions install handlers at debug-init time.

### Display-rate interpolation

`--interpolate` follows the display containing the window, including fractional
refresh rates (60 Hz fallback). `--fps N` enables interpolation with a fixed
presentation target instead (1–1000 Hz). `--no-interpolate` is the default.
The renderer draws between two game snapshots, so motion trails simulation by
one game tick (50 ms in levels, 33 ms in menus). Camera and actor transforms,
deforming vertices, shadows and moving sprites interpolate; visibility, text
and texture choices use the latest tick. Cuts and teleports snap to the new
pose. Input, audio, physics and `--frames` retain their original timing.
Headless runs and the last frame of a bounded run use exact tick poses.

The ball's squash and stretch blend along the impact direction independently
of its spin, including on angled surfaces.

Each HUD heart keeps its own position as the row scales or fades. Taking
damage or healing switches the affected slot between full and empty on the
game tick. The hearts stay 16 pixels apart in the 320×240 game image.

### Enhancements menu

Options has an `ENHANCEMENTS...` row (below the two volume sliders) opening
five sub-pages in the same menu style — wavy capsule backplates behind
each row, stick/d-pad to move, left/right or A to change a value, B to go
back, and lists longer than five rows scroll. The animated Glover-and-ball
cursor sits just left of the selected row's text, as on the title screen,
and follows the centred text (auto-shrinking long labels/values to fit the
320px safe area):

- **Display**: interpolation (off / display refresh / 120 / 144 / 240 Hz),
  texture filtering (nearest / bilinear / trilinear), upscale filtering
  (auto / crisp / smooth / CRT scanlines), widescreen on/off, VSync on/off,
  and anti-aliasing (off / 2x / 4x / 8x MSAA).
- **Camera**: right-stick camera on/off, field of view (default / 55 / 65 /
  75 / 85 degrees), auto-turn follow (full / reduced / off), invert Y,
  invert X, and camera sensitivity (low / normal / high). The auto-turn,
  invert and sensitivity rows only apply while the right-stick camera is
  on; with it off they are greyed out and skipped (FOV and the camera toggle
  stay usable), and the legacy auto-turn runs at full strength. With the
  right stick enabled, Auto-Turn Off holds the viewing direction as you
  move sideways. Manual turns and scripted shots still take precedence.
  Pausing preserves the viewing angle and ignores camera input until resume.
- **Controls**: Keyboard... and Gamepad... sub-pages list every bindable
  action (scrolling); press A/SELECT on a row then the new key/button to
  rebind it live (Escape cancels, Delete/Backspace clears to NONE; a binding
  already used by another action swaps the two), plus stick deadzone
  (off / low / med / high) and movement sensitivity (low / normal / high).
  Captured names and analog shaping apply to the running SDL backend and are
  written back to config.ini immediately.
- **Audio**: master volume (0–100 in 5% steps, applied to the playback
  stream) and mute audio.
- **System**: fullscreen on/off, borderless on/off (exclusive fullscreen uses
  the selected display resolution), display resolution (DESKTOP or a real
  fullscreen mode list for the selected monitor), monitor (auto or display
  index), render resolution (window / 1x / 2x / 4x / 8x), and restore
  defaults.

Settings apply immediately and persist to `config.ini` (`[enhancements]`
plus the `[input]` bindings/right-stick/analog-shaping keys) beside
`glover.sav` in the save directory; the file is rewritten whole so
hand-edited bindings survive. Key/pad rebinding conflicts swap the two
actions instead of silently sharing a key. Out-of-range values from the
menu are clamped to their safe defaults, and write failures leave the live
value applied while warning on stderr and preserving the previous file. CLI
flags (`--interpolate`/`--fps`/`--no-interpolate`, `--mute`,
`--right-stick-camera`/`--no-right-stick-camera`) are session overrides and
do not rewrite the file; changing a value in the menu replaces them for the
rest of the run. Defaults preserve the original presentation: interpolation
off, trilinear textures, automatic upscale filtering, CRT/MSAA off, 4:3,
borderless fullscreen, full auto-turn, normal sensitivity, default FOV,
normal deadzone/movement sensitivity, master volume 100, audio on.

Widescreen is unlocked aspect: the 3D view widens with the window
(vertical FOV unchanged, no stretch, no letterbox bars), the scene
framebuffer keeps its 240-line height and takes its width from the window
aspect (screenshots are then e.g. 427×240 at 16:9). The corner HUD keeps
its original edge insets. Menu text and models stay centred while the
wallpaper aligns right. Turning it on grows the window to 16:9
at its current height; after that it simply follows the window, including
fullscreen. F11 still toggles fullscreen directly. `--window-size WxH` sets
an explicit windowed size (used by the 21:9 screenshot test and handy for
ultrawide displays). Host button presses are also latched across VIs until
the next 20/30 Hz logic tick, so a short tap between ticks is not dropped;
scripted input remains tick-exact.

The ROM is read at runtime and nothing derived from it is written to the tree.
The integration CTest is registered automatically when `baserom.us.z64` (or
`GLOVER_TEST_ROM`) is present. SDL3 is discovered with `find_package(SDL3)`
when available; headless runs without SDL3 still work through the stub.

### Scripted input format

`--input FILE` accepts two text formats:

- Existing demotest VI-duration streams: `<VIs> <buttons> [<stick x> <stick y>]`,
  state held for that many 60 Hz VIs and converted to game frames by sampling
  the second VI of each frame.
- Frame-indexed streams, selected by a `# glover-input: frames` header (or a
  `.frames` suffix): `<game-frame> <buttons> [<stick x> <stick y>]`, each line
  holding until the next, with frame numbers increasing and earlier frames
  neutral; the last entry holds to the end of the run.

Buttons are names joined with `+` (`A B Z START L R DUP DDOWN DLEFT DRIGHT CUP
CDOWN CLEFT CRIGHT`), `-` for none, or `0xNNNN` OSContPad.button masks; stick
axes are -80..80 (right/up positive). `config.ini` uses `[input]` with
`key_<action>`/`pad_<action>` entries for the actions listed in
`port/include/port_input_config.h`.

### Portable Windows build

Use the [Windows build instructions](../README.md#build-and-play) with a
fresh build directory. `GLOVER_WINDOWS_PACKAGE=ON` downloads the official
MinGW SDL3 SDK into that directory, verifies its SHA-256, and uses its
headers, import library, and x64 DLL together. The default option is off
for offline and system-SDL builds.

```sh
cmake --build build-port
ctest --test-dir build-port --output-on-failure
cmake --build build-port --target windows_zip
```

`tools/port/package_windows.py` creates `Glover-PC-Port-Windows-x64.zip`
in the build directory from six named files: the executable, SDL3.dll,
launcher, instructions, and two license files. It tests the extracted
executable with only Windows system directories on PATH. Never zip the
build tree: it may contain screenshots, test saves and local paths.
The `port` workflow uploads the ZIP as a development artifact. Run the
ROM-backed tests locally before publishing a release; CI has no game data.

## Asset policy

Assets are read directly from the user's verified ROM and decoded into native
records; no extracted archive or converted asset is committed or generated at
configure time. Raw texel/palette bytes stay in N64 byte order for the
renderer's decoder; palette rotation keeps them in that order too. The catalog is
generated from the tracked offsets in `tools/gloverassets`, never from a ROM.

## Source layout

```
port/include/       public headers for the port, asset, game, input, debug and save layers
port/runtime/       diagnostic, SHA-1, byte readers, ROM, OS shims, save, input,
                    paths, debug/PC file server
port/assets/        FLA2, catalog, texture/object/landscape/demo/audio/song loaders
port/game/          native BSS/data, asset bridges, frame loop and game seams
port/render/        native OpenGL 3.3 renderer, one-shot asset-mesh conversion,
                    no-op stub fallback
port/audio/         native audio runtime, C aspMain command mixer, song/bank
                    bridge and SDL3 playback stream
port/app/           CLI and game/headless entry point
port/tests/         ROM-free unit tests (assets, save, input, config, debug,
                    audio command mixer)
tools/port/         configure-time generator for tracked data
```

## Adding port code

- Port-only code belongs under `port/` or `tools/`; shared game/library edits
  need a narrow `#ifdef GLOVER_PORT` seam and must leave `make objcheck`/
  `make verify` unchanged.
- Use fixed-width types and explicit big-endian decoding at every file boundary.
- Compile shared game code with `-funsigned-char`: IDO's `char` is unsigned,
  and byte-valued text/name-entry data (such as the `0xA3` OK glyph in
  `namescr.c`) relies on it.
- Never put a host pointer in a 32-bit game field; native records and 16-byte
  `gp_gfx` are the boundary types for port code.
- No game data or ROM-derived output in git.

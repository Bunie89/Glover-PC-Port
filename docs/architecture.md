# Architecture

How the program starts, which threads it runs, what one frame does, how the
game moves between its modes, and how it manages memory.

Main sources: [`../src/game/main.c`](../src/game/main.c) (boot, the threads,
the game loop, the graphics state),
[`../src/game/sched.c`](../src/game/sched.c) (the scheduler),
[`../src/game/game.c`](../src/game/game.c) (modes, level load and free, exits),
[`../src/game/jalloc.c`](../src/game/jalloc.c) (the heap and the ROM loader).
The decompilation's own map of this is
[`../notes/CALL_TREE.md`](../notes/CALL_TREE.md).

## Memory map

| range | what |
|---|---|
| `0x80000000`..`0x80100000` | below the game image: the OS's low memory, the two 320x240 framebuffers (`D_80092030`, `D_800B7830`; `gFramebuffers` in main.c holds their addresses) and the depth buffer |
| `0x80100000`..`0x801F5680` | the image: crt0 ([`../src/entry.s`](../src/entry.s)), `.rodata`, `.text`, `.data` |
| `0x801F5680`..`0x802B0D10` | `.bss`. The entry stub zeroes exactly this range ([`../DECOMPILATION.md`](../DECOMPILATION.md), "Layout") |
| `0x802B0D10`..`0x80400000` | the Jalloc heap: everything above the image (`jallocInit` in `mainproc`) |

The game uses only the first 4 MB. Nothing in `mainproc` looks for the
Expansion Pak.

## Boot

```
entry.s       sp = boot stack, zero .bss, jump to boot
 boot         osInitialize; create thread 1 (idleproc)            main.c
  idleproc    start the PI manager; create thread 3 (mainproc);   main.c
              drop its own priority to 0 and spin
   mainproc   the game's initialisation, then gameLoop            main.c
```

`boot`, `idleproc` and `mainproc` follow the SDK sample programs' boot
sequence instruction for instruction. `mainproc`
([main.c](../src/game/main.c)), in order:

1. `profInit` (the on-screen profiler, [prof.c](../src/game/prof.c)).
2. `schedCreate` with the TV type: NTSC gets VI mode 2, MPAL gets 0x1E. **On a
   PAL console the code reaches `while (1) {}` and hangs.** This is a USA ROM.
3. Graphics: a message queue registered with the scheduler as a client, the
   scheduler's graphics task queue, `osViSetSpecialFeatures`.
4. `jallocInit(&D_802B0D10, 0x80400000 - &D_802B0D10)`, which gives the heap
   everything above `.bss`.
5. Two sets of ten graphics task records (one set per frame being built or
   shown). Each record has a 4 KB microcode slot, a 2 KB data slot, a 1 KB DRAM
   stack, the shared FIFO output buffer and a 3 KB yield buffer.
6. `createMesgQueues` (DMA and SI queues), `measureRetrace` (times one
   retrace with `osGetCount`), `crcInit`, `initLevelSystems` (resets the level
   object lists, [game.c](../src/game/game.c)), `atanTableInit`,
   `mtxStackInit`, `camInit`, `textQueueInit`, `textLoadFonts`, `audioInit`.
7. `stopDrawing("main")`, `objBankLoad(0)` (the "SYSTEM" object bank, which
   also creates the fade actors), then `gameLoop`, which never returns.

## Threads

| thread | id | priority | entry | file | job |
|---|---|---|---|---|---|
| idle | 1 | 1 (then 0) | `idleproc` | main.c | starts the PI manager, then idles |
| main | 3 | 10 | `mainproc` → `gameLoop` | main.c | initialisation, then the game loop: one game update per frame message |
| controller | 6 | `gControllerThreadPri` | `controllerThread` | main.c | per frame: reads the pads, runs the player's input or demo playback, executes one EEPROM command |
| graphics | 4 | `gGraphicsThreadPri` | `graphicsThread` | main.c | per frame: sends last frame's tasks, builds the new display lists |
| scheduler events | 0x13 | 0x78 | `schedEventThread` | sched.c | VI retrace and pre-NMI events, which become messages to the clients |
| scheduler audio | 0x12 | 0x6E | `schedAudioThread` | sched.c | runs audio RSP tasks, yielding a running graphics task |
| scheduler graphics | 0x11 | 0x64 | `schedGfxThread` | sched.c | runs graphics tasks, waits for a free framebuffer, swaps |
| audio manager | 3 | 0x8C | `amMain` | [../src/audio/audiomgr.c](../src/audio/audiomgr.c) | builds an audio frame on each audio message (see [audio.md](audio.md)) |
| SDK | | 0xFE / 0x96 | `viMgrMain`, `__osDevMgrMain` | libultra | VI and PI managers |

The scheduler ([sched.c](../src/game/sched.c)) has the shape of the SDK
sample scheduler (`OSSched`): clients register a message queue, and the
scheduler sends each one a pointer to an `s16` code:

| code | meaning | sent |
|---|---|---|
| 9 | frame | every `gFrameInterval` retraces, but not while graphics tasks are still pending (`gGfxTasksPending`) |
| 1 | audio frame | every third retrace |
| 3 | pre-NMI | the reset button was pressed |
| 2 | graphics task done | posted by each graphics task to `gGfxMesgQ` |

`gFrameInterval` is 2 or 3. `loadLevel` sets 3, so a level runs at one frame
per three retraces (20 frames a second on a 60 Hz NTSC display). Several
front-end screens set 2 ([game.c](../src/game/game.c),
[menu.c](../src/game/menu.c), [records.c](../src/game/records.c)).

**Pre-NMI** (`schedEventThread`): the music stops, the screen fades out,
and 0x14 retraces later the main, graphics and controller threads stop.

**The SN debugger** ([`../src/sn/libsn.c`](../src/sn/libsn.c),
[`../src/sn/exception.s`](../src/sn/exception.s)) has no thread of its own. It
hooks the exception vectors and talks to a PC host over the development
hardware. The game uses its file routines only from the debug tools in
[debug.c](../src/game/debug.c): screenshots (`takeScreenShot`, written to
`c:\n64%04d.bmp`) and demo recording (written to
`c:\n64\oddballs\incbins\records\%s.moo`).

## The game loop

`gameLoop` ([main.c](../src/game/main.c)):

1. `padInit` (twice, as the ROM does), `saveQueueClear`. Starts the
   controller thread, then `saveProbe`, which checks the EEPROM and its
   signature through the controller thread ([save.md](save.md)).
2. Registers its own queue with the scheduler and starts the graphics thread.
3. If the EEPROM carries the game's signature, it loads the high scores, best
   times, save slots and checksums and repairs anything whose checksum fails.
   Otherwise it writes the defaults and sets the initials to "BTA".
4. Sets `gGameState[0].mode = 1` (the front end) and then loops forever. For
   each scheduler message it calls `textQueueReap`. On a frame message (code
   9) it runs the handler for the current mode:

| mode | handler | what |
|---|---|---|
| 1 | `doMenu` ([menu.c](../src/game/menu.c)) | the front end: logos, title, save slots, options, ... ([frontend.md](frontend.md)) |
| 2 | `levelSelect` ([game.c](../src/game/game.c)) | the level-select screen (the LEVEL SELECT cheat) |
| 4 | `levelUpdate`, `func_80180A80`, `levelTransition`, `gameOverUpdate` | playing a level |
| 5 | as 4, except that A/B/Start (or the end of the first actor's animation) requests exit 14 | cutscene levels (INTRO, OUTRO and the other levels from 0x2E up) |
| 7 | `eolScn` | the end-of-level screen |
| 8 | `func_80121FCC` → `stNewLevel(level)` | start the next level |
| 9 | `eowScn` | the end-of-world screen |
| 10 | `func_80122D68` → `stNewLevel(level)` | as 8; set by the hub's portals (exits 6..11) |
| 13 | `errorScn` | an error message ("PRESS A TO CONTINUE"), set by the loaders, e.g. when a level has no landscape file |
| 14 | `selLang` | language select |
| 15 | `timeTrial` | time-trial results |
| 3, 11 | none | `gameModeHasWorld` treats them as world-less; nothing in the C sets them |

`func_80180A80` ([debug.c](../src/game/debug.c)) runs the debug keys
(`debugControls`), the pause menu (`pauseMenuUpdate`), the cheat-code display
and the listener position. It has no name yet because one function does all
four.

`gModeFrames` counts frames in the current mode and stops while the game is
paused (`gPaused`). `gModeTicks` counts all frames, paused ones too.

## One frame of a level: `levelUpdate`

`levelUpdate` ([main.c](../src/game/main.c)) is the whole simulation step. It
runs in this order. "World" steps run only while `gameModeHasWorld()` is true,
and almost everything is skipped while `gWorldFrozen` is set (the third
argument of `levelExitRequest` freezes the world during an exit).

| # | call | file | what |
|---|---|---|---|
| 1 | `ambSndUpdate` | [sound.c](../src/game/sound.c) | ambient and positional sounds follow their sources |
| 2 | `cheatNameScroll` | [cheat.c](../src/game/cheat.c) | the scrolling "CHEAT ON!" text, while one is shown |
| 3 | field of view eased to `gViewFovTarget`, camera zoom scale | main.c | |
| 4 | `debrisUpdateAll`, `texAnimatePalettes`, `texBlur` | [screen.c](../src/game/screen.c), [texbank.c](../src/game/texbank.c), [debug.c](../src/game/debug.c) | 2D debris, palette cycling, the animated "restart.bmp" (and "bubble.bmp" in level 13) |
| 5 | `platRestSequence` | [platform.c](../src/game/platform.c) | world: the "rest" platform sequence |
| 6 | `collectiblesUpdate`, `waterUpdate`, `spikesUpdate`, `pclUpdateAll`, `puzzlesUpdate`, `windUpdate`, `platsUpdate`, `buzzersUpdate`, `tipsUpdate` | collect.c, water.c, spike.c, particle.c, puzzle.c, wind.c, platform.c, worldobj.c | world: garibs and pickups, water, spikes, particles, puzzles, wind, platforms, buzzers, hint-givers |
| 7 | `nmeUpdateAll` | [nme.c](../src/game/nme.c) | enemies (unless a fixed camera shot suspends them) |
| 8 | `footprintReap` | [shadow.c](../src/game/shadow.c) | frees expired footprints and decals |
| 9 | `actorUpdate(&gPlayerActor)`, `actorUpdate(&gBall)` | [actor.c](../src/game/actor.c) | world: physics for Glover and the ball |
| 10 | `actorUpdate(&gCamEye)`, `bulletUpdateAll` | actor.c, [bullet.c](../src/game/bullet.c) | the camera's eye actor, then bullets |
| 11 | `playerControls`, `physicsLateUpdate`, `ballUpdate`, `playerUpdate` | [input.c](../src/game/input.c), actor.c, [ball.c](../src/game/ball.c), [player.c](../src/game/player.c) | world, not in mode 5: input becomes motion, then the ball's rules, then Glover's state machine |
| 12 | `camUpdate`, `camSwing`, `shadowsProbe`, `lightsUpdate` | [camera.c](../src/game/camera.c), shadow.c, [light.c](../src/game/light.c) | camera, shadows, lights |
| 13 | `ventsUpdate`, `quakeUpdate`, `blursUpdate` | [worldobj.c](../src/game/worldobj.c) | vents, screen shake, motion-blur trails |
| 14 | `levelCodeUpdate` | [levelcode.c](../src/game/levelcode.c) | per-level code: a switch on the level number (bosses, the level clock, ...) |
| 15 | `cameoUpdateAll` | [cameo.c](../src/game/cameo.c) | scripted sequences ("cameos") the level file declared |

The profiler brackets most of this as slot 0, labelled "Main".

## One drawn frame: `graphicsThread`

On each frame message, `graphicsThread` ([main.c](../src/game/main.c)):

1. Picks up the draw request: `stopDrawing(label)` and `startDrawing(label)`
   ([objbank.c](../src/game/objbank.c)) take effect only when no task is
   pending. Every loader calls `stopDrawing` with its own name ("loadlevel",
   "stnewlevel", ...).
2. Copies the camera's eye and look-at into `gViewEye`/`gViewAt`
   (`camFaceLookAt`).
3. `gfxSendTasks`: hands **last frame's** tasks to the scheduler.
4. Starts the new frame in `gGfxFrames[gFrameIndex]`, a 0x2B230-byte area per
   frame. The projection matrix is at +0, the identity modelview at +0x40,
   the look-at at +0x4080, and the display lists start at +0x4100. It runs
   `gfxInitState` (RDP and RSP set-up), `gfxClearZBuffer` and
   `gfxClearFramebuffer` (to the fog colour while drawing), then closes task 1.
5. If drawing is on: `gfxSetupView` (perspective from `gViewFov`,
   `gViewNear`, `gViewFar`), the backdrops (`backdropPlaceAll`,
   `backdropDrawAll`), task 2. Then `meshAnimateAll` (UV-animated meshes) and
   the 3D scene (`func_8013C9BC` → `drawScene`, see
   [rendering.md](rendering.md#the-draw-pass)).
6. The 2D passes: `hudDraw`, `textQueueDraw`, `screenSprDrawOver`,
   `screenFadeDraw`, then a task.
7. `profDraw`, then the last task with flag 0x40 (swap the framebuffer when
   done), `screenFadeUpdate`.

The graphics thread therefore builds frame N while the RSP runs frame N-1.
The game loop's `levelUpdate` runs on the main thread in parallel and is not
synchronised with drawing beyond the shared frame message.
`gUpdatedSinceDraw` is set after each update and cleared after each draw.

`gGfxFreeze` (set while a screenshot is taken) skips frames entirely.

## Game flow: levels, exits and modes

### The level table

`gLevels[48]` ([game.c](../src/game/game.c)) gives each level a name, an
object bank, an index into the save slot's progress bits, the
sound-effect falloff range (`sfxRange`), a song and a time limit (`0xFFFF`
means none). The levels:

| index | level |
|---|---|
| 0..7 | HUB 1 .. HUB 8, eight versions of the castle hub. The save slot's `unk13` picks the one a run returns to, and `caveUpdate` raises it as crystals are placed ([save.md](save.md)) |
| 8 | CAVE (where the crystals are placed) |
| 9 | ASSAULT COURSE (the practice level) |
| 10..14 | ATLANTIS 1, 2, 3, BOSS, BONUS |
| 15..19 | CARNIVAL 1, 2, 3, BOSS, BONUS |
| 20..24 | PIRATES 1, 2, 3, BOSS, BONUS |
| 25..29 | PREHIST 1, 2, 3, BOSS, BONUS |
| 30..34 | FEAR 1, 2, 3, BOSS, BONUS |
| 35..41 | SPACE 1, 2, 3, BOSS 1, SPBTWEEN (39), BOSS 2 (40), BONUS (41) |
| 0x2A | WAYROOM (the room between a world's levels) |
| 0x2B | PRESENT (the attract-mode presentation) |
| 0x2C, 0x2D | FLYTHRU, FLYTHRU2 (fly-throughs; FLYTHRU2 runs the credits) |
| 0x2E, 0x2F | INTRO, OUTRO |

`gWorlds[7]` gives each world its object bank, texture bank, five level
indices (three stages, the boss, the bonus) and a backdrop bitmap.
`levelGetWorld` maps a level to its world.

### Starting a level: `stNewLevel` and `loadLevel`

`stNewLevel(level)` ([game.c](../src/game/game.c)) resets per-level state
(gravity 1.2, the frame counters, the random seed, the camera target),
calls `initLevelSystems` (empties every object registry), loads the demo
input when recording or playing a demo, and calls `loadLevel`. Then it
places the HUD sprites, sets the mode (4 below level 0x2E, otherwise 5),
the weather of a few levels, and the level's "visited" bit in the save
slot.

`loadLevel(level)`:

1. Stops drawing and resets counters. It clears the switch cheats that
   last one level (ENEMY BALL .. FISH EYE and FROGGY) and sets
   `gFrameInterval = 3`.
2. Texture bank 2. In demo playback it also loads bank 0x12 with the
   controller diagram that is drawn over the demo.
3. The shared HUD and effect textures (`newshadow.bmp`, `ai_ripple.bmp`,
   `blastring.bmp`, `ai_wake.bmp`, `mrtip.bmp`, `gloveprnt.bmp`, ...).
4. The world's texture and object banks, object bank 1 ("GENERIC"), the
   level's own object bank, `loadCommonModels`.
5. `levelSetup(level)`: `playerInit`, `ballInit`, `camInit`,
   `landLoad(level)` (parses the landscape script, see
   [world.md](world.md#level-loading)), platform shadows.
6. The level's song (`musicPlay`) and the draw distance (`gViewFarSq`).

### Leaving a level: `levelExitRequest` and `levelTransition`

Anything can end a level by calling `levelExitRequest(reason, freeze,
counts)` ([game.c](../src/game/game.c)). It records the reason, may freeze
the world, and sets bit 1 of `exitFlags` when the exit counts towards the
level's completion and best time. Once the screen has faded,
`levelTransition` times the level, frees it (`freeLevel2`) and acts on the
reason:

| reason | raised by | next |
|---|---|---|
| 1 | a level exit object (the usual end of a stage) | mode 7 (end-of-level screen), level + 1 |
| 2 | a level exit object; the end of level 0x27's demo | mode 8, level + 1 (level 0x26 also turns on demo playback) |
| 3 | the warp at a world's end (`gWarpTimer` in `levelTransition`) | the world is marked done. The slot's crystal count goes up the first time. Mode 9 (end of world), then the wayroom if the bonus level is open, otherwise the hub |
| 4 | a level exit object | mode 7, the world's bonus level |
| 5 | the clock ran out ([levelcode.c](../src/game/levelcode.c)), per-level code in [levplat.c](../src/game/levplat.c), a life lost on a bonus level | mode 7, the wayroom |
| 6..11 | level exit objects in the hub (its portals) | mode 10, the wayroom of world 1..6 |
| 12 | a level exit object | mode 8, the CAVE (the ball's position is remembered) |
| 13 | pause menu "RETURN TO CASTLE" | mode 8, the slot's hub level (`levelEndSave` saves the run) |
| 14 | mode 5's skip button | from the INTRO to HUB 1 |
| 15 | pause menu "QUIT GAME", A/B/Start during demo playback, the end of a demo, a cameo, the fly-throughs | mode 1 (front end) |
| 16..20 | level exit objects | mode 8, world level `reason - 16` |
| 21 | a level exit object | mode 8, ASSAULT COURSE |
| 22 | `caveUpdate`, all seven crystals placed | mode 8, OUTRO |
| 23 | the clock ran out in time-trial difficulty | |
| 24 | pause menu "RESTART" (time trial) | mode 8, the same level |

The table comes from `levelTransition` and the callers of `levelExitRequest`
(listed in [`../notes/subsystems/flow.md`](../notes/subsystems/flow.md)).
A level exit object is a platform whose exit reason was set by script opcode
0xA8 (`Plat.unk18`), and `levelExitObjUpdate` ([game.c](../src/game/game.c))
runs it. Depending on the reason and the level, it waits for Glover or the
ball to come inside its radius. For most kinds Glover must also have the
ball. Exit 1 first plays a walk-off (state 0x2B, `gExitWalkTimer`). Exit 3
is the world's end goal, which starts the warp once the ball rests on it. In the hub, while the slot has earned a crystal it has not yet placed in the
cave (`SaveSlot.unk12 != unk13`), the portals to worlds not yet finished do
nothing.

```mermaid
stateDiagram-v2
    [*] --> FrontEnd: gameLoop
    FrontEnd --> Level: stNewLevel (new game, continue, practice, demo)
    FrontEnd --> LevelSelect: LEVEL SELECT cheat
    FrontEnd --> TimeTrial: time trial
    Level --> EndOfLevel: exits 1, 4, 5
    Level --> NextLevel: exits 2, 12..24
    Level --> EndOfWorld: exit 3
    Level --> Wayroom: exits 6..11 (mode 10)
    Level --> FrontEnd: exit 15
    EndOfLevel --> NextLevel
    EndOfWorld --> NextLevel
    NextLevel --> Level: stNewLevel
    Wayroom --> Level: stNewLevel
    Level --> Error: missing level data
```

### The end of the game

`caveUpdate` ([game.c](../src/game/game.c)) runs level 8 (CAVE), where the
crystals are placed. With seven placed, exit 22 starts the OUTRO
(`outroUpdate`). That hands over to `outroSummary`, and then to
`setFlythr2` ([levelcode.c](../src/game/levelcode.c)): FLYTHRU2 runs the
credits and, when the slot has the required bonus bit, shows each cheat's
name and code. [`../notes/subsystems/flow.md`](../notes/subsystems/flow.md)
records a bug in that test: its loop is meant to check every world's bonus
garibs but resets the flag on each pass, so only world 6 counts.

## Memory: the Jalloc heap

[`jalloc.c`](../src/game/jalloc.c) calls itself "Jalloc". It manages one heap
(everything above `.bss`) with a table of 0x500 block entries:

- **Static blocks** are carved from one end of the heap and take table
  entries upwards from 0. **Dynamic blocks** come from the other end and take
  entries downwards from 0x4FF.
- `jalloc(size, clear, name)` rounds the size up to 16 and zeroes the block
  when `clear` is 1. It allocates a **dynamic** block once the mode has been
  running a frame and two frames have been drawn (`gModeFrames != 0 &&
  gGfxFrameCount >= 2`), and a **static** block otherwise. So whatever a
  loader allocates while a scene starts is static, and whatever the game
  allocates during play is dynamic.
- Every block carries a name tag of up to ten characters. The tags are the
  best index to the game's records: "Platform", "Plat_Spin", "Garib",
  "ActBeh%d", "Bullet", "Instruct" and so on. `jallocDump` prints the table,
  and a failed allocation prints the table and hangs.
- `jfree(&ptr)` frees from whichever end holds the block and clears the
  pointer.
- `jallocCheck` is a consistency checker that nothing calls.

**Loading from ROM.** `DMAGetSize(start, end)` and `DMAMemory(dst, start,
end)` read a ROM file through the PI. A file that starts with "FLA2" is
compressed: the second word is the unpacked size (stored little-endian), and
`DMAMemory` reads the whole file into a temporary block ("tempdecomp") and
unpacks it with `lzssDecode` ([lzss.c](../src/game/lzss.c)). The code finds
every asset file through an address compiled into it (`D_B0xxxxxx` = 0xB0000000
plus the ROM offset). There is no file table ([assets.md](assets.md)).

**Banks.** Models and textures arrive in banks: up to five object banks
(`gObjBanks`, [objbank.c](../src/game/objbank.c)) and five texture banks
(`gTexBanks`, [texbank.c](../src/game/texbank.c)) are loaded at once. A level
typically holds the SYSTEM, GENERIC, world-shared and level object banks
([rendering.md](rendering.md#banks)). `freeScn` and `freeLevel2`
([game.c](../src/game/game.c)) free the level's allocations and clear the
bank slots.

## Profiler

[`prof.c`](../src/game/prof.c) times named slots per frame (`profStart(slot,
label)` / `profStop(slot)`) and draws bars (`profDraw`). The labels in use are
"Main" (0), "GRAPHICS" (1), "CONTROL" (2), "NEAR" (3, the 3D scene),
"MUSIC" (7), "RSP" (8) and "RDP" (9).

## Open questions

- `func_80121FCC` and `func_80122D68` (modes 8 and 10) are identical
  one-liners. Why the game has two modes for "start the next level" is not
  known.
- Modes 3 and 11 exist in `gameModeHasWorld` but nothing sets them.
- `func_8013F2E4` zeroes 1 MB at `0x802B0D40` and is never called.
- `D_80200168`, a fourth thread that the pre-NMI handler stops, is not
  identified.

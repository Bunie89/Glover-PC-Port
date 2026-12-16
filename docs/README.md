# How Glover works

> **Snapshot.** These documents describe the tree at commit `f619eb0`
> (main, 2026-12-10, right after the file renames and the header split).
> Function and member names were still being refined when they were written,
> so a name here can lag the code. Every document links the **file** that
> owns each piece and names the function, so if a name has changed,
> searching that file finds it.

This directory is for people who want to understand the game: modders,
porters, people who are curious. The rest of the repository was written for
the people doing the decompilation. Its notes are about proving which bytes
came from which source. These documents are about what the code does.

Each claim here is taken from the C in `src/` or from the decompilation's
notes in `../notes/`. Anything that is not known is labelled as unknown.

## The documents

| document | what it covers |
|---|---|
| [architecture.md](architecture.md) | boot, the threads, the frame loop, the order things update and draw in, game modes and how the game moves between them, memory (the Jalloc heap, banks) |
| [actors.md](actors.md) | the `Actor` record and the blocks attached to it, the actor lists, an actor's life cycle, physics and collision, the ball |
| [player.md](player.md) | Glover: the controls, the state machine, damage and death, power-ups |
| [world.md](world.md) | level loading and the landscape script's opcodes, platforms and their behaviour blocks, garibs and pickups, puzzles, wind, spikes, vents, buzzers, hint-givers |
| [enemies.md](enemies.md) | enemy types, the enemy AI programs (instructions and opcodes), bullets |
| [rendering.md](rendering.md) | object and texture banks, models, the draw pass, the camera, lights, shadows and footprints, particles, water, the RSP microcode |
| [audio.md](audio.md) | the music and sound-effect sequencer (stream format, event opcodes), the audio manager, positional and ambient sounds, cues |
| [frontend.md](frontend.md) | the menus (13 screens), the HUD, text and fonts, languages, the pause menu, cheats |
| [save.md](save.md) | the EEPROM layout and the save slot record |
| [assets.md](assets.md) | the asset region, its file formats, editing assets and rebuilding |
| [build.md](build.md) | building from a clean checkout, the toolchains, the layout, the checks, what is extracted from the ROM and why |

To read them in order, start with architecture.md, then actors.md and
player.md, then whichever subsystem you need.

## Reading the source

### Layout

```
src/game/       the game's own code, one file per original object file
                (actor.c, player.c, platform.c, ...), plus four files that hold
                only data (messages.c, sfxdata.c, acostab.c, atantab.c)
src/*.s         the ROM's own: header.s, entry.s (crt0), linker_debris.s,
                bss_unowned.s
include/        types.h (a typedef for every record), one header per game
                module (actor.h for actor.c, ...), assets.h
lib/<name>/     the libraries, each its own build (Makefile, src/, include/;
                ../notes/LIBRARIES.md):
  libultra/     the N64 SDK: OS, I/O, graphics utilities, libc, and the audio
                (src/libaudio/) and 2D sprite (src/sp/) libraries; the SDK
                headers in include/PR/
  libgcc/       64-bit integer helpers from the compiler runtime
  libsn/        SN Systems' code: libsn.c (PC file server and debugger
                client), exception.s, memmap.c (the host memory map)
  audiodrv/     sequencer.c, audiomgr.c, synth.c: the audio code that was
                compiled with SGI's IDO compiler, not SN's
  ucode/        the RSP microcode (armips source)
linker_scripts/ rom.ld (the whole cartridge layout), symbol files
tools/          build tools and the asset packer (tools/gloverassets/)
```

The file names are ours. The ROM contains no file names for the game's own
code. Each name was chosen from what the file does and from the strings it
prints. [`../notes/FILES.md`](../notes/FILES.md) explains each name and maps
it to the old `code_XXXXXXXX.c` name, which older notes still use.

A module header (`include/<module>.h`) holds the records its module owns, the
prototypes other files call and the globals other files use.
[`../include/README.md`](../include/README.md) has the rules.

### How to read a game file

- Most files open with a long comment that explains why the object file
  starts and ends where it does. That is evidence for the decompilation. You
  can skip it.
- Struct members carry an offset comment (`/* 0x34 */`) and often a list of
  the files that read them. `unkXX` means the member's meaning is not known
  yet, and `padXX` means no code reads it.
- `D_XXXXXXXX` and `func_XXXXXXXX` are globals and functions that have no
  evidence-backed name yet. The number is the address.
- Comments that cite instructions or ROM addresses explain why the C is
  spelled the way it is (it has to compile to the same bytes). They do not
  describe behaviour.
- Odd-looking C, such as an unused variable, a `goto` or a repeated test, is
  usually what the original compiler needs to produce the ROM's bytes. A
  comment at the site explains it.

### The build in one paragraph

The C compiles with SN Systems' 1997 build of GCC 2.7.2 (`cc1n64.exe`, run
under wibo or Wine), each file at its own measured optimisation level. Three audio
files compile with IDO 7.1. The RSP microcode assembles with armips. Everything
links with GNU ld through `linker_scripts/rom.ld`, together with the asset
region, which is packed from files extracted once from your own ROM. The
result is byte-for-byte identical to the original cartridge, and `make verify`
proves it. Details are in [build.md](build.md).

### Where the evidence lives

| what | where |
|---|---|
| why each file is named what it is | [`../notes/FILES.md`](../notes/FILES.md), `../tools/refactor/files.tsv` |
| the program from boot down: threads, game loop, modes, call order | [`../notes/CALL_TREE.md`](../notes/CALL_TREE.md) |
| per-subsystem notes from the naming pass | [`../notes/subsystems/`](../notes/subsystems/) (`core.md`, `flow.md`, `physics.md`, `player.md`, `world.md`, `enemies.md`, `render.md`, `audio.md`, `frontend.md`) |
| the evidence for each name | `../notes/names/*.tsv` (one row per name) and [`../notes/NAMING.md`](../notes/NAMING.md) |
| the RSP microcode | [`../notes/MICROCODE.md`](../notes/MICROCODE.md) |
| the IDO audio objects | [`../notes/IDO_AUDIO.md`](../notes/IDO_AUDIO.md) |
| what is code, what is SDK, what is hand-written assembly | [`../notes/FUNCTION_REGIONS.md`](../notes/FUNCTION_REGIONS.md) |
| bytes the original linker left between objects | [`../notes/LINKER_FILL.md`](../notes/LINKER_FILL.md) |
| the asset formats | [`../tools/gloverassets/README.md`](../tools/gloverassets/README.md) and its module docstrings |
| matching rules, the compiler, the workflow | [`../DECOMPILATION.md`](../DECOMPILATION.md), [`../HANDOFF.md`](../HANDOFF.md) |

Older notes use the old file names (`code_8016A058` and so on).
[`../notes/FILES.md`](../notes/FILES.md) translates them. These documents use
the current names only.

## Words used throughout

| word | meaning |
|---|---|
| Glover | the player character, a magic glove. Its actor is `gPlayerActor`, and its own state is `gPlayer` ([player.md](player.md)) |
| the ball | the ball Glover carries, rolls and throws. Its actor is `gBall`, and its state is `gBallState` ([actors.md](actors.md#the-ball)) |
| garib | the collectible cards. A level's garibs come in groups (`GaribGp`) ([world.md](world.md#garibs-pickups-power-ups)) |
| level | one of 48 entries of `gLevels` (hubs, world stages, bosses, bonus levels, cutscenes) |
| world | 0 is the hub; 1..6 are Atlantis, Carnival, Pirates, Prehistoric, Fear and Space (`gWorlds`) |
| landscape | a level's script file, which the loader parses into platforms, enemies, puzzles and the rest |
| mode | the top-level state of the game loop (`gGameState[0].mode`) |
| Jalloc | the game's heap allocator. Every `jalloc` call has a name tag (`"Platform"`, `"Garib"`, ...) |

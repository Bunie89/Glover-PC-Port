# Building

How to build the ROM from a clean checkout, which tools do what, how the
layout is kept, and how the build proves itself. The authoritative
instructions are the project README's "Building" and "Compiler" sections
([`../DECOMPILATION.md`](../DECOMPILATION.md)). This page summarises them and explains why
things are as they are.

## From a clean checkout

You need:

- **Your own dump** of Glover (USA), `baserom.z64`, sha1
  `270be17b3c8da9b88a7b99c2a545b0bce16837f4` (8,388,608 bytes), in the top
  directory. It is never committed.
- **Linux x86-64** with make, Python 3, a C preprocessor, MIPS binutils and
  armips: from Nix ([`../shell.nix`](../shell.nix)) or the distribution's
  packages (the README lists them for Debian/Ubuntu, Fedora, openSUSE and
  Arch). Windows builds in WSL2; macOS, or anything else, in the container
  of [`../Dockerfile`](../Dockerfile).
- **The period compilers and their runner**, which are not in the
  repository: `make setup` fetches SN Systems GCC 2.7.2 build 0001 into
  `tools/sn272/`, IDO 7.1 into `tools/ido/` and wibo into `tools/bin/`, each
  checked against a pinned hash, and builds armips if there is none.
- For `make verify`'s layout check and for `make split`: **splat**, from
  [`../requirements.txt`](../requirements.txt) in a venv (the Makefile uses
  `.venv/` in the checkout, or one beside it, otherwise `python3`).

Then:

```sh
make setup      # once
make            # first run: extracts the assets and the IPL3 from baserom.z64
make verify     # "OK  build matches baserom byte-for-byte", plus the layout check
```

A clean build takes about 10 seconds. The output is `build/glover.z64`.

## What is extracted from your ROM, and why

Two things in the cartridge are copyrighted data rather than source. The
first `make` extracts each of them from your ROM **once**, into a gitignored
directory, and never overwrites them afterwards:

| what | ROM range | to | why it is not source |
|---|---|---|---|
| the asset files | 0x0F6680..0x800000 | `assets_dump/rom_files/` | textures, models, levels, audio: the game's content, not its code ([assets.md](assets.md)) |
| the IPL3 boot code | 0x000040..0x001000 | `boot_dump/ipl3_6102.bin` | Nintendo's CIC-6102 boot code, not the game's |

Everything else is built from tracked source: the C, the hand-written
assembly (`src/header.s`, `src/entry.s`, libultra's `.s` objects, SN's
exception code, the RSP microcode, the linker debris) and the layout.

## The libraries, and how the game links them

Glover was a game linked against prebuilt libraries, and the tree builds it
that way ([`../notes/LIBRARIES.md`](../notes/LIBRARIES.md)). Each library is
its own component under `lib/`, with its sources (`src/`), its public
headers (`include/`) and its own build file, and produces what the original
link took:

| component | output | what |
|---|---|---|
| [`lib/libultra/`](../lib/libultra/) | `build/lib/libultra_d.a` | the SDK library, debug variant, with its audio (`src/libaudio/`) and sprite (`src/sp/`) objects as members, as in the SDK |
| [`lib/libgcc/`](../lib/libgcc/) | `build/lib/libgcc.a` | the compiler's 64-bit division routines |
| [`lib/libsn/`](../lib/libsn/) | `build/lib/libsn.a` | SN Systems' PC file server and debugger stub |
| [`lib/audiodrv/`](../lib/audiodrv/) | `build/lib/libaudiodrv.a` | the IDO-built audio driver (sequencer, audio manager, synth setup) |
| [`lib/ucode/`](../lib/ucode/) | `build/lib/ucode/*.o` | the RSP microcode, as linkable objects like the SDK's |

The game (`src/game/`) compiles against `include/` and the libraries' public
`include/` directories only. The ROM is the top level: the cartridge header,
the IPL3, crt0, the game's objects, the archives, the linker debris, the
unowned `.bss` and the asset pack, laid out by `rom.ld`.

```sh
make -C lib/libultra    # one library on its own: build/lib/libultra_d.a
make libultra           # the same from the top (libgcc, libsn, audiodrv, ucode alike)
make libs               # every archive
```

Each `lib/<name>/Makefile` lists its sources in the ROM's order, sets their
flags (cc1 levels, `fixup_asm.py --sdk` options, `SDK_COMM_IN_ORDER`, the
IDO flags, armips) and builds its archive. The top-level Makefile includes
them all, so the tree is one make graph (a header edit rebuilds exactly the
objects and archives it reaches); run on its own, a library's Makefile
hands the goal to the top level. An archive stores each object under the
SDK's member name, its source's stem plus `.o` (`vimgr.o`), and the build
fails if two objects of one archive would share a member name.

`make split` (splat) writes a disassembly to `asm/`. That is a development
aid for the decompilation tools only, and the build does not read it.

## The toolchains

| tool | builds | why this one |
|---|---|---|
| **SN Systems GCC 2.7.2.SN32.3.7 build 0001** (`cc1n64.exe`, 19 Feb 1997), under wibo or Wine | every game C file and the SDK libraries | measured: it is the only compiler that matches (24 of 24 test functions; stock GCC 2.7.2 and KMC's build get 23, build 0006 is worse). Glover came from a UK studio, and SN was the European toolchain |
| **IDO 7.1** (`-O2 -mips2 -G 0`) | `lib/audiodrv/src/sequencer.c`, `audiomgr.c`, `synth.c` | those three objects were compiled with SGI's compiler in the original ([`../notes/IDO_AUDIO.md`](../notes/IDO_AUDIO.md)) |
| **armips** | `lib/ucode/src/*.s`: rspboot, F3DEX 1.21 fifo, Sprite2D, aspMain | RSP microcode is assembly in the original ([`../notes/MICROCODE.md`](../notes/MICROCODE.md)) |
| **GNU as / ld** (MIPS binutils) | assembling cc1's output and the `.s` files; the link | |
| **Python** | `tools/fixup_asm.py`, `tools/asm_processor.py`, the asset packer, the checks | |

**The C pipeline** for a game file (the `build/%.c.o` rule in
[`../Makefile`](../Makefile)): `asm_processor.py strip` (cuts out any
`GLOBAL_ASM` pragma), the C preprocessor, `cc1`, then
`tools/fixup_asm.py`, which rewrites GNU `as` input so that it produces what
the period assembler did. For example, GCC's `move` must become `addu`, not
`or`, and the hazard nops must match. Each rewrite is justified by a ROM-wide
count in its comment. Then `asm_processor.py merge` and `as`.

**Optimisation levels are per file**, set by measurement. The game's files
are `-O0` (9), `-O2` (39) or `-O3` (only [maths.c](../src/game/maths.c)),
always with the assembler at `-O1`. Most SDK objects are `-O2` with the
assembler at `-O2`, and four are at `-O1`. The table is in the README. A wrong level fails silently: it
changes a function's length and shifts the ROM. The Makefile's comment at
each per-file line says what was measured. Editing the Makefile does not
rebuild existing objects, so **run a clean build before trusting a green
result**.

**Temp-directory trap:** `cc1n64.exe` takes its temp directory only from
`TMPDIR`. The `cc1-sn0001` wrapper sets it for wibo, which passes it through,
and in the Wine registry for Wine, which does not. Under Wine a missing
`TMPDIR` fails silently at any `-O` above 0, writing no code.

## The layout: rom.ld

[`../linker_scripts/rom.ld`](../linker_scripts/rom.ld) is **the link**: the
whole cartridge in ROM order, kept by hand. It holds the header, the IPL3,
crt0, the main segment's `.rodata`, `.text`, `.data` and `.bss` object by
object, and then the assets, with the original linker's rules written out
and commented at the top. It is also the input list: the Makefile builds
exactly the object files it names, and the archives. A library's objects are
named as archive members, in the same order and with the same gap rule:

    . = ALIGN(16); build/lib/libultra_d.a:vimgr.o(.text);

The archives go to ld after the scripts (`libaudiodrv.a libsn.a
libultra_d.a libgcc.a`, each after the ones that call it), and ld loads a
member because something references it, as in any link against a library.

| ROM range | address | contents |
|---|---|---|
| 0x000000..0x000040 | | cartridge header ([`../src/header.s`](../src/header.s); CRCs filled after the link) |
| 0x000040..0x001000 | 0xA4000040 | IPL3 (extracted) |
| 0x001000..0x001040 | 0x80100000 | crt0 ([`../src/entry.s`](../src/entry.s)) |
| 0x001040..0x0F6680 | 0x80100040 | the main segment: `.rodata`, `.text`, `.data` |
| | 0x801F5680..0x802B0D10 | `.bss` (zeroed by crt0) |
| 0x0F6680..0x800000 | | the assets (`build/assets.o`, packed from `assets_dump/`) |

Other files in `linker_scripts/`: `hardcoded_syms.txt` (the symbols no object
defines, each commented: the boot area, low RAM the game lays out by address,
offsets into the heap, and second names) and `symbol_addrs.txt` (names and
extents for splat). [`../glover.yaml`](../glover.yaml) is splat's input and
must describe the same objects in the same order.

The gaps the original linker left between objects (16-byte alignment, and
fragments of its own memory) are made by an alignment rule and by
[`../src/linker_debris.s`](../src/linker_debris.s)
([`../notes/LINKER_FILL.md`](../notes/LINKER_FILL.md)).
`src/bss_unowned.s` holds the `.bss` variables no C file defines yet.

The asset region must start at 0x0F6680, and the link stops otherwise, so
code that grows the main segment hits that limit. Inside the region, files
may grow freely: the packer moves the files behind them and the code is
relinked against the packer's symbols (`build/assets_syms.ld`).

## The checks

| command | what it proves |
|---|---|
| `make verify` | `build/glover.z64` is byte-identical to `baserom.z64`. `tools/verify.py` attributes any difference to the object and section that produced it. It also runs the layout check and prints progress |
| `make verify-quick` | the hash only |
| `make objcheck` | every C object, rebuilt, matches a verified baseline digest, naming the function that changed (`notes/reconcile/objcheck.py`). For header and declaration changes, which must not move a byte |
| `make symcheck REF=old.elf` | every symbol of a trusted build is at the same address, `.bss` included, which `verify` cannot see |
| `make layout-check` | `rom.ld` lists the objects in the order `glover.yaml` does |
| `make progress` | how much of the code segment is C |
| `make assets-verify` | the asset dump packs back to exactly the ROM's region |
| `link_fill.py --check` | after every link: each piece of linker debris and unowned `.bss` landed at the address in its name |

**Modifying the game.** A changed ROM will fail `make verify` by design.
Edit assets as described in [assets.md](assets.md). For code changes, keep
in mind that the main segment cannot grow past the asset region's start
without moving it. That is a limitation of this layout, which reproduces
the original exactly. It is not a limit of the hardware.

## Compiler warnings that stay

A clean build prints 138 cc1 warnings (2026-12-12; there were 416). IDO
prints none for the three audio objects. (GNU `as` also prints "used $at
without .set noat" for cc1's own output; that is the assembler, not the
source.) Each that remains is either the ROM's or the original's most
plausible spelling; none is silenced with a cast written only for that.

| warnings | where | why it stays |
|---|---|---|
| 84 `passing arg 1 of jfree` | game.c 33, platform.c 18, actor.c 11, landload.c 6, nme.c 4, 12 more files | `jfree(void **p)` frees `*p` and clears it, and every caller passes the address of its own typed pointer (`jfree(&actor->anim)`). That warns in C with any `void **` API; the original most plausibly did the same |
| 8 `declared inline after being called` | actorCapSpeed, ballSetLost, gainLife, initLevelSystems, landRead, nmeAnimPassed, playerLockInput, sfxSlotStop | each is called above its `__inline` definition and emitted out of line where it is defined. Moving the definition up moves the function in `.text` |
| 6 `conflicting types for built-in function` | memcpy (main.c, objbank.c, sched.c, landload.c), strlen (landload.c, text.c) | the conflicting prototype is what keeps the call out of line; with `<string.h>`'s this cc1 expands it (notes/matching/sched.md, "memcpy") |
| 5 for `platCarry` | actor.c | called unprototyped above its definition on purpose: byte-exact only so (include/README.md) |
| 9 `passing arg 1 of mtxStackPush` | draw.c | draw.c works its matrices as flat `f32[16]` (`m0[12] = m2[12]`, its own `guMtxCatF`/`quatToMtx` declarations); `mtxStackPush` takes `MtxF *`. Respelling the locals as `MtxF` is a rewrite of draw.c's matrix code, not a declaration fix |
| 7 frames from `gPclTex` | game.c 4, options.c 2, title.c 1 | a particle texture record (`PclTex`, 0x10) is handed to a sprite as its `WidgetSub *` (0x08, the record's head). The record is not unified with WidgetSub (its +6 is `fixedCount`, WidgetSub's padding), and four of the sites go through the offset names in `hardcoded_syms.txt` |
| 6 `c->volume` | puzzle.c | `Condition.volume` is a box, a sphere or a cylinder; the loader's `CamCond` view (landload.c) and puzzle.c's are not unified |
| 5 relocation view | objbank.c | the bank is relocated "all words" on purpose (notes/PORT.md: leave them) |
| 3 `passing arg 3 of osCreateThread` | sched.c | the thread entries take `Sched *`; sched.c is `-O0`, where a `void *` parameter converted in a local adds code |
| 1 each | game.c `gFadeTex[0].pixels` (Texture.pixels is the display-list word, owner's ruling), main.c `&D_80202260` (a Vec3f's x as a global of its own), screen.c `guMtxL2F` (the game's `MtxF` is a struct; `PR/gu.h`'s is an array), sound.c `sndPlaySongBank` (the song is bytes in the bank), debug.c `PCwrite` (the demo record is `s16`) | |

## Open questions

- Whether the game's other files were built `-O2` with `inline` keywords or
  `-O3` without them is not settled. Both give the same bytes everywhere
  except maths.c, which needs `-O3` ([`../DECOMPILATION.md`](../DECOMPILATION.md),
  "Optimisation levels are per file").
- The original names of the game's source files are unknown. The names in
  `src/game/` are the project's ([`../notes/FILES.md`](../notes/FILES.md)).

# Glover (USA) — matching decompilation

> **About this document:** This is the original README from
> [0perand9/glover-decomp](https://github.com/0perand9/glover-decomp).
> The authorship statement and build instructions below refer to the
> upstream decompilation. For the PC port, see the [project README](README.md).

> **This project is entirely AI-generated.** All the code, tools,
> documentation and commits in this repository were written by Claude
> (Anthropic), working under the project owner's direction and rulings.
> None of it was written by hand.

A byte-exact decompilation of *Glover* (N64, USA rev 0).

```
baserom.z64   sha1 270be17b3c8da9b88a7b99c2a545b0bce16837f4   8,388,608 bytes
              cart NGVE   entry 0x80100000   libultra 1444
```

This README is about the decompilation itself. **To understand how the game
works** (architecture, actors, the player, levels, enemies, rendering, audio,
menus, the save format, assets, the build), read [`docs/`](docs/README.md).
For the current rules, every owner ruling and the open work, read
[`HANDOFF.md`](HANDOFF.md).

Functions and globals are cited here by their address names
(`func_XXXXXXXX`, `D_XXXXXXXX`), which do not change. Most have since been
given real names in the source; `notes/names/*.tsv` maps one to the other.

## Status

**97.17% of the code segment is C**, byte-for-byte identical to the original
ROM, and **100%** of what can be C is (`make progress`, 2026-12-12).

```
built from C                          976,812 B   97.17%
built from assembly                    28,436 B    2.83%
  of which original assembly           24,528 B
  of which linker output                3,908 B
code segment total                  1,005,248 B
C, excluding original assembly
  and linker output                 976,812 of 976,812 B   100.00%
```

The assembly that remains is not work. `tools/progress.py` shows both
categories on their own lines (the rules are in its docstring):

* **Original assembly** (24,528 B): assembly in the original too, built here
  from source that will never be C — the RSP microcode, libultra's `.s`
  objects, SN's exception code, the crt0 and the cartridge header.
* **Linker output** (3,908 B): what the original linker put between objects —
  16-byte alignment zeros, which the build makes with a rule, and fragments of
  the linker's own memory, kept in `src/linker_debris.s` with the documented
  unowned items (`notes/LINKER_FILL.md`).

| | game | SDK libraries | total |
|---|---|---|---|
| source files | 59 | 126 | 185 |
| of those, complete (no assembly left) | 59 | 126 | 185 |
| functions or data still `GLOBAL_ASM` | 0 | 0 | 0 |

Object boundaries: 151 proved, 42 bets, 0 unaligned (see *Finding
translation-unit boundaries*).

The 7.4 MB asset region (textures, audio, level data) is **not**
decompilation work. It is built from 233 extracted files (see *Assets*), so
the percentages above are measured against the ~1 MB of code, not the ROM
size. Figures that include the assets are misleading, and this project does
not quote them.

Matching is finished: the last function, `func_80191284`, landed on
2026-12-10, and the last data blobs became C definitions the same week
(`notes/STITCH_FREE.md`). What is still open is understanding — the naming
pass (`notes/NAMING.md`) and the questions in `HANDOFF.md`, "Where it
stands".

## The ROM is not part of this repository

`baserom.z64` is in `.gitignore`, along with `asm/`, `assets/`,
`assets_dump/` and `boot_dump/`, because everything in those directories is
derived from the copyrighted game image. You supply your own dump. Nothing
here redistributes the game, and nothing under `assets_dump/` or `boot_dump/`
is ever to be committed.

## License

This project's own work is dedicated to the public domain under
[CC0 1.0](LICENSE). That covers what was written here; it grants nothing in
*Glover*, its assets, the N64 SDK or the period compilers, which belong to
their owners and are not in this repository.

## Building

Put `baserom.z64`, your dump of Glover (USA), sha1
`270be17b3c8da9b88a7b99c2a545b0bce16837f4`, in the top directory. Then
install the tools for your system (below), and:

```sh
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
make setup      # once: fetches the period compilers (see below)
make            # first run: extracts the assets and the IPL3 from baserom.z64
make verify     # "OK  build matches baserom byte-for-byte"
```

A clean build takes about 10 seconds. `make split` is not needed to build.

The build runs on Linux x86-64; Windows and macOS use WSL2 or a container.
Each setup below was tested from scratch to a byte-identical ROM, except
where it says otherwise.

### Linux

| distribution | install | tested on |
|---|---|---|
| Debian, Ubuntu | `sudo apt install make python3 python3-venv cpp binutils-mips-linux-gnu git cmake g++` | Ubuntu 24.04 |
| Fedora | `sudo dnf install make python3 cpp binutils-mips64-linux-gnu git cmake gcc-c++` | Fedora 43 |
| openSUSE | `sudo zypper install make python3 cpp cross-mips-binutils git cmake gcc-c++` | Tumbleweed |
| Arch | `sudo pacman -S --needed base-devel git cmake python`, then `mips-linux-gnu-binutils` from the AUR (`yay -S mips-linux-gnu-binutils`, or `makepkg -si` in its AUR checkout) | Arch, 2026-12 |
| Nix, NixOS | `nix-shell` (`shell.nix`: MIPS binutils, make, Python 3, armips, patchelf) | NixOS |

Anything else needs the same things: make, Python 3 with venv, a C
preprocessor, GNU binutils for MIPS (the Makefile finds the
`mips-linux-gnu-`, `mips-unknown-linux-gnu-`, `mips-suse-linux-` and
`mips64-linux-gnu-` prefixes; set `CROSS=` for another), and either armips or
git, cmake and a C++ compiler to build it. Or use the container below.

### Windows

Use WSL2 with Ubuntu. In PowerShell: `wsl --install -d Ubuntu`, then, in the
Ubuntu shell, follow Debian/Ubuntu above. Clone into the Linux file system
(`~/glover`), not under `/mnt/c/`, which is many times slower and loses file
permissions. (Not tested here; WSL's Ubuntu is the same Ubuntu.) Without
WSL, use the container below with Docker Desktop.

### macOS, or any system with Docker

`Dockerfile` is a build environment with everything installed, for any host
that runs Linux x86-64 containers. The checkout is mounted into it, so the
output lands in `build/` as usual:

```sh
docker build --platform linux/amd64 -t glover-build .
docker run --rm -it --platform linux/amd64 -v "$PWD:/glover" glover-build make setup
docker run --rm -it --platform linux/amd64 -v "$PWD:/glover" glover-build make
docker run --rm -it --platform linux/amd64 -v "$PWD:/glover" glover-build make verify
```

The Python packages are in the image, so skip the `.venv` steps. On Linux,
add `--user "$(id -u):$(id -g)"` so the files it writes are yours. Tested
with Docker on Linux; on Apple Silicon, Docker runs the x86-64 image under
emulation, which should work but is untested and slower.

### What `make setup` fetches

`make setup` (`tools/setup_toolchain.py`) fetches what is not in the
repository, each from its public release and checked against a pinned hash:

| tool | to | for |
|---|---|---|
| SN Systems GCC 2.7.2 build 0001, as published by decomp.me | `tools/sn272/n64_sn272_0001/` | the game and the SDK libraries (see *Compiler*) |
| IDO 7.1, statically recompiled (decompals/ido-static-recomp) | `tools/ido/` | the three IDO-built audio objects at `0x801BF800` |
| wibo (decompals/wibo) | `tools/bin/wibo` | running the Windows compiler; Wine also works |
| armips, built from a pinned source commit, only if none is installed | `tools/bin/armips` | the RSP microcode |

It leaves what is already there alone, so it is safe to re-run. On NixOS it
also points the IDO binaries at the Nix loader (`tools/patch_ido.sh`). The
Python packages are only needed for `make verify`'s layout check, `make
split` and the development tools; the Makefile uses `.venv/` in the checkout,
or one beside it, or else `python3`.

### What the build is made of

Like the original, the game is linked against libraries. Each is its own
component under `lib/`, with its own build file and archive
(`notes/LIBRARIES.md`, `docs/build.md`):

| component | builds | |
|---|---|---|
| `lib/libultra/` | `build/lib/libultra_d.a` | the SDK library (debug variant), with its libaudio and sprite objects |
| `lib/libgcc/` | `build/lib/libgcc.a` | the compiler's 64-bit division |
| `lib/libsn/` | `build/lib/libsn.a` | SN Systems' PC file server and debugger stub |
| `lib/audiodrv/` | `build/lib/libaudiodrv.a` | the IDO-built audio driver |
| `lib/ucode/` | `build/lib/ucode/*.o` | the RSP microcode, as objects |

`make -C lib/libultra` (or `make libultra`) builds one library on its own.
`make` builds them all, compiles the game (`src/game/`) against their public
headers, and links.

The ROM is linked from tracked source: the C, the hand-written assembly
(`src/header.s`, `src/entry.s`, libultra's `.s` objects, SN's code, the RSP
microcode, the linker debris) and the layout of the whole cartridge,
`linker_scripts/rom.ld`. Only two inputs are copyrighted data rather than
source. Each is extracted from your ROM **once**, on the first `make`, into a
gitignored directory, and never overwritten after:

| extracted | from ROM | to | |
|---|---|---|---|
| the asset files | `0x0F6680`–`0x800000` | `assets_dump/rom_files/` | the game's textures, models, levels and audio (see *Editing assets*) |
| the IPL3 boot code | `0x000040`–`0x001000` | `boot_dump/ipl3_6102.bin` | Nintendo's CIC-6102 boot code; not the game's, and not something to write as source |

To extract either again, delete it (or run `make assets-extract
ASSETS_FORCE=1` for the assets).

### Commands

```sh
make                 # compile, pack the assets, link -> build/glover.z64
make verify          # prove build/glover.z64 == baserom.z64 (runs layout-check too)
make verify-quick    # hash only, no diff attribution
make objcheck        # rebuild the C objects, compare each with a verified baseline
make symcheck REF=x  # every symbol of a trusted build's ELF x at the same address
                     #   (.bss included, which verify cannot see)
make layout-check    # linker_scripts/rom.ld lists the objects in glover.yaml's
                     #   order (re-splits if the yaml changed)
make progress        # how much is decompiled to C
make demotest        # behaviour tests (below)
make split           # disassemble baserom.z64 -> asm/ (development only)
make assets-views    # PNG/OBJ/WAV views of assets_dump/rom_files (index.html)
make assets-verify   # prove the dump packs back to the ROM's asset region
```

`make split` runs splat over the ROM and writes the disassembly to `asm/`.
The build does not read it; it is for reading code and for the tools that
work from it and from splat's symbol files (`tools/rename.py`,
`tools/diff_func.py`, `tools/callgraph.py`).

### Behaviour tests

`make verify` shows the ROM is the original byte for byte. `make demotest`
shows the built ROM *plays* the same. It runs `build/glover.z64` headless in
an emulator (nixpkgs' libretro mupen64plus-next with the angrylion software
renderer, driven from Python by `tools/demotest/`) through the game's own
recorded demos (the attract demos, the presentation, every level's record)
and a scripted input stream. Every 4 frames it compares the screen and the
game's RAM with references recorded from your ROM.

```sh
make demotest-ref     # once: references from baserom.z64 into demotest_ref/ (gitignored)
make demotest         # all 46 scenarios, about 2 minutes on 32 cores
make demotest-quick   # 3 scenarios, about 35 seconds
```

A failure names the first VI and the first symbol whose value differs
(`gGravity`, then `gPlayerActor+0x5C`, ...). The design, and the evidence
that it is deterministic and catches real changes, are in `notes/DEMOTEST.md`.

The emulator core comes from nixpkgs (`libretro.mupen64plus`). Without Nix,
set `DEMOTEST_CORE` to a `mupen64plus_next_libretro.so` (RetroArch's, for
example), and record the references with the same core you test with. This
has only been run with the nixpkgs core.

### Continuous integration

`.github/workflows/build.yml` runs on every push and pull request:

- **`objects`**, with no ROM: `make setup`, then `make objcheck`, which
  compiles every C object with the period compilers and checks each against
  `notes/reconcile/objcheck.baseline`, the digest of a verified build. Any
  change that moves a byte of any function fails here, by object and
  function. It also runs `tools/check_candidates.py`.
- **`rom`**: the full build and `make verify`, only when the repository has
  a `BASEROM_URL` secret, a URL the workflow can download your dump from (it
  checks the sha1 before using it). Without one, and always for pull
  requests from forks, which get no secrets, it reports that it skipped. The
  ROM is never committed, printed or uploaded.

After a change that is meant to move bytes (and that `make verify` has
accepted), run `python notes/reconcile/objcheck.py save` and commit the two files it
writes (`objcheck.baseline` and `objcheck.linked`) with the change.

## The contract

Two rules govern every change, and the second is the one people
underestimate.

**1. The build must reproduce the ROM byte-for-byte.** Always. There is never
a "broken" period (see *How matching stays guaranteed*).

**2. Byte-exactness is necessary but not sufficient.** The C must be plausible
recovered source: something a 1997 programmer could have written without
knowing what the compiler would do with it. Constructs that exist only to
steer code generation are rejected *even when the output is byte-identical*:
dead branches, no-op statements that nudge the register allocator, a scalar
declared as a one-element array to flip an aliasing flag, one struct field
declared as a separate global, an invented aggregate to host a member whose
base the ROM does not reveal.

The ruling test is whether the ROM's code generation *requires* the
construct, shown by excluding the alternative mechanism — not whether adding
it improves the score. Eleven byte-exact candidates have been rejected under
rule 2, and two constructs that had already landed were later found in
violation and removed. A rejected candidate is preserved with its diagnosis
rather than deleted.

A corollary that has earned its keep: a spelling contradicted by
already-matching code is wrong regardless of its score.

Where the test cannot settle a case, the candidate is held as a pragma with a
`_NEEDS_RULING.c` body in `notes/nearmiss/`, and the project owner decides.
The matching era's near-misses are archived in `notes/history/nearmiss/`.

### Standing decisions

`HANDOFF.md`, "The contract", has every owner ruling in full. These are the
standing ones:

- **A read of an unassigned local is recovered source when the ROM itself
  performs it**: the register is read on a path where nothing wrote it, so
  the original had the same latent bug. Each such site carries the path and
  addresses in a comment. An uninitialised read added to *steer* code
  generation is still rejected.
- **An unused aggregate the stack frame requires is declared**, with the frame
  evidence at the site.
- **A local holding a literal is admissible when the ROM shows the variable**
  (for example, loaded once in the entry block, far from its single use), not
  when it merely scores better. In particular (2026-12-01), a single-use
  literal local is admissible when the ROM loads the constant **before a
  loop's duplicated entry test**, where loop.c never hoists a literal
  (`func_801B70F8`, `func_801B7344`, `func_801B7494`, `func_801B7764`). A load
  after the test is where a hoisted literal would be, and shows nothing.
- **Two linker symbols at one ROM address** are admissible when the address is
  the boundary of two back-to-back ROM files (end of A, start of B) and the
  ROM rebuilds it where cse would have merged one symbol (`func_801326F0`,
  2026-12-01). The names are neutral segment-style placeholders in
  `linker_scripts/hardcoded_syms.txt`.
- **A declaration without a prototype** is admissible when the ROM passes an
  argument as the type it was read with, where the prototype would convert it
  (`func_8015D020` calling `func_8015F910`: `lb` in the ROM, `lbu` with the
  `u8` prototype in scope).
- **A list head and its count as one record** are admissible when the count
  sits directly behind the head in .bss and a function's code needs it to be a
  member, as shown by scheduling against a store the object may alias
  (`SeqList`, `func_8012ACE4`, 2026-12-01). The record is declared once in
  `include/cameo.h`, and every user is respelled to it, each byte-neutral.
- **A test that is dead as compiled** is admissible when it is the missing arm
  of an enumeration whose other arms are in the ROM, and the ROM shows the
  control flow that the arm produces (`func_801BB8D4`'s fourth button,
  2026-12-01). The evidence is written at the site.
- **An assembler rule enters `tools/fixup_asm.py` only when it is measured**:
  a ROM count justifies it, no other object of a from-scratch build changes,
  and the function it lands is exact with it and short without. On that basis
  the hoist out of `bc1tl`/`bc1fl` is in (2026-12-01). Three more rules were
  measured the same way but went in under the blanket instruction below, not
  a ruling of their own.
- **`func_8016A058`**, the largest function in the ROM, landed with tagged
  `ODDITY:` constructs under a one-off ruling. It is not a precedent for any
  other function.

### Landed on a blanket instruction

On 2026-12-07, thirteen byte-exact candidates were being held for the owner,
each with its measurements. The owner's instruction was to merge all of them:
"its okay if some results are weird. those will be fixed later". They are in
the tree **without** having passed the test above one by one, and none of
them is a precedent. Each carries its evidence in a comment at the site.

They were revisited on 2026-12-09 (`notes/BLANKET_REVISIT.md`). The rulings
are in `HANDOFF.md`, "Owner rulings of 2026-12-09".

| what | where | status |
|---|---|---|
| a variable for the red channel, set in both arms | `func_801ABD38` | ruled: the 0xFF is one pseudo across a merge (the `alpha` argument of `func_801835F4`) |
| a repeated `if (k >= 0.0f)` test (the ROM has two branches on one compare) | `func_801B2B58` | ruled: required in kind (a second test of the one compare), not in letter, like `i += nv;`; not re-measured |
| a single-use local holding the ball actor's address | `func_801B4078` | open; `?:` and operand-order spellings ruled out |
| `Plane *p = NULL;`, an initialiser nothing reads | `func_80162FF8` | ruled: required in kind (an earlier reference that flow deletes), not in letter, like `i += nv;` |
| `pl = &D_802902D8;` at the head of a loop body that does not read it | `func_801A7B8C` | open; six more spellings ruled out |
| `goto done` out of two nested list walks | `func_80157708` | ruled: the control flow itself; the goto-free form (a flag) is excluded |
| two left/right pointer pairs declared as arrays of two (`D_8028FBB0`, `D_802902D0`) | `func_8018C700`, `func_8018D39C` | ruled: an aggregate is required; no larger struct is shown |
| three adjacent floats declared as one array (`D_801F1AD8[3]`) | `func_801AEE04` | ruled: an aggregate is required; its extent is not shown (a struct over the whole run is also exact) |
| six functions carved as one object, `src/game/anim.c`, across the unproved run 15/16 seam (see its `glover.yaml` comment) | `func_80133900`–`func_80133E24` | open (not in the revisit's scope) |
| `src/game/maths.c` built `-O3` | `Makefile` | open (not in the revisit's scope) |
| three assembler rules in `tools/fixup_asm.py`, each with its ROM count in its comment: the second nop behind an emptied `bc1fl` slot (pass 0c, 9 of 9 sites), the nop behind a multiply hoisted out of a `j` (pass 0d, 10 of 10), a label kept in front of the HI/LO hazard nop (rule 10, 2 sites, both in the function it lands) | `func_801170DC`, `func_801B1B4C`, `func_80112F80`, `func_80157708`, `func_80160EFC`, `func_801AEE04`, `func_8014B8F8` | open (not in the revisit's scope) |

## Layout

The whole cartridge is one file, `linker_scripts/rom.ld`: every segment and
every object's sections in ROM order, with the original linker's rules
written out and commented. It is the link, kept by hand (not generated), and
**it is the authority**. `glover.yaml` is splat's input for the development
disassembly (`asm/`) and has to describe the same objects in the same order;
`make verify` runs `make layout-check`, so a drift between the two fails the
build.

| ROM range             | VRAM                      | Contents                            |
|-----------------------|---------------------------|-------------------------------------|
| `0x000000`–`0x000040` | —                         | cartridge header, `src/header.s` (CRCs filled after the link) |
| `0x000040`–`0x001000` | `0xA4000040`              | IPL3 boot code, extracted to `boot_dump/` |
| `0x001000`–`0x001040` | `0x80100000`              | crt0, `src/entry.s`                 |
| `0x001040`–`0x0F6680` | `0x80100040`              | main segment: `.rodata/.text/.data` |
| —                     | `0x801F5680`–`0x802B0D10` | `.bss` (0xBB690, zeroed at boot)    |
| `0x0F6680`–`0x800000` | —                         | assets, built from `assets_dump/rom_files` |

The `.bss` bounds are not guessed. They are read out of the entry stub at ROM
`0x1000`, which zeroes exactly that range before calling `main`:

```
lui   $t0, 0x801F ; addiu $t0, $t0, 0x5680     # bss start
lui   $t1, 0x802B ; addiu $t1, $t1, 0x0D10     # bss end
```

### The source tree

```
src/game/          the game's own code (cc1 and SN's assembler), one file per
                   original object: actor.c, camera.c, platform.c, ... and the
                   text-less data objects (messages.c, acostab.c, ...)
src/header.s src/entry.s src/linker_debris.s src/bss_unowned.s
                   the ROM's own: cartridge header, crt0, the SN linker's
                   debris, the .bss no C defines yet
include/           types.h, one header per game module (actor.h, ...),
                   assets.h; include/README.md has the rules
lib/<name>/        a library: Makefile (its build), src/ (sources and
                   private headers), include/ (public headers)
  libultra/        the SDK: src/{os,io,gu,libc,debug,libaudio,sp}, include/PR
  libgcc/          the compiler runtime (64-bit division)
  libsn/           SN Systems: libsn.c (the PC file-server client), exception.s
  audiodrv/        the three audio objects that were compiled by IDO
  ucode/           the RSP microcode (armips)
tools/asm/         macro.inc, the assembler's macros (splat writes it)
```

The game's file names are ours: the ROM names no game source file (only the
SDK objects that assert name theirs). Until 2026-12-10 every game file was
`src/code_XXXXXXXX.c`, after its first address; older notes use those names,
and `notes/FILES.md` is the key. `tools/refactor/files.tsv` is the one table
of names (old name, new path, subsystem, why). Renaming a file again is one
row there, then `python tools/refactor/apply_renames.py build` and `text`
over the documents.

### Two different jobs in one image

The code splits into two halves that are worked differently:

- **Glover's own code**, roughly `0x80100000`–`0x801BB6A0`, reverse-engineered
  from nothing. No reference exists.
- **Prebuilt N64 SDK library objects**, roughly `0x801C4030`–`0x801D4200`:
  libultra (`io`, `os`, `libc`, `gu`), libaudio, the sprite library, and
  libgcc's 64-bit helpers. Public decompilations of these exist and are used
  as a **fact-checking oracle only** (field offsets, symbol names,
  control-flow readings); bodies are derived from the ROM. Those sources carry
  proprietary notices, so no banner, comment prose or body text from them
  enters this tree.

The distinction matters because **the two halves were assembled by different
assemblers.** The SDK objects have no coprocessor-hazard nops, real
`sdc1`/`ldc1`, and inline `li.s`. A score taken with the wrong assembler
settings is noise, not a lower bound: on one object, 32/813 against 652/813.

The boundary is `0x801C4030`, not `0x801BF918`. The band between them is the
audio front end, which is game code; this has caught out two contributors.

The SDK half is finished: every one of its objects is C, and libultra's
hand-written `.s` files stay the assembly they always were.

## Assets

The asset tools are `tools/gloverassets/` (see its README). They unpack the
7.4 MB asset region into the game's own files plus browsable PNG/OBJ/WAV
views, and repack those files byte for byte, including the FLA2 compression.

### The asset region is built from files

The build does not cut the asset region out of `baserom.z64`:

```
baserom.z64 --extract (once)--> assets_dump/rom_files/ + manifest.json
            --pack (every make)--> build/assets.bin + build/assets_syms.ld
            --objcopy----------> build/assets.o  (the layout's .assets segment)
```

The header CRCs are recomputed after the link, because the region starts
inside the megabyte the CIC-6102 boot code checksums. Extraction happens when
`assets_dump/manifest.json` is missing, i.e. on the first `make` of a clean
tree (or at `make split`), and never over an existing dump. Packing takes well
under a second (FLA2 output is cached by content in `build/assets_cache/`) and
replaces `build/assets.bin` only when its bytes change. An unedited dump packs
to exactly the original bytes, so `make verify` is unaffected.

The code reaches every asset file through an address compiled into it
(`D_B0xxxxxx`, 0xB0000000 + ROM offset). Those names are defined by the pack
(`build/assets_syms.ld`), not by numbers: `tools/asset_syms.py` fails the link
if any other linker script assigns one of them, or holds an address inside the
region as a number. A file that outgrows its slot pushes the files behind it
along, and the code is relinked against their new addresses;
`notes/assets_build/` has the shift test that proves every reference follows
(282 of 282).

### Editing assets

1. Run `make` once, so `assets_dump/` exists. Run `make assets-views` if you
   want the PNG/OBJ/WAV views to browse.
2. Edit files under `assets_dump/rom_files/`. Texture and object banks are
   stored decompressed; landscapes and input demos are one file per record;
   the formats are in the module docstrings of `tools/gloverassets/`. The
   views are derived, and editing them changes nothing.
3. Run `make`. The pack recompresses what changed, moves the files behind any
   file that grew, relinks the code against the new addresses and fixes the
   header checksum. `build/glover.z64` is the modified ROM. `make verify` will
   now report a mismatch, as it should.

To go back to the original, re-extract with `make assets-extract
ASSETS_FORCE=1`. This overwrites `rom_files/`, so keep a copy of any edits you
want. Everything under `assets_dump/` is derived from your ROM: never commit
it.

## Compiler

**SN Systems 2.7.2.SN32.3.7 Build 0001** (compiled 19 Feb 1997), a Windows
binary run under wibo or Wine. Established empirically, not guessed:

| Compiler | Result |
|---|---|
| IDO 7.1 / 5.3 | ruled out: never emits a frame pointer, and allocates `$t6`–`$t9` where this ROM uses `$v0`/`$v1` |
| stock GCC 2.7.2.2 / 2.7.2.3 (built from source) | 23/24 |
| gcc2.7.2kmc (decompals build) | 23/24, byte-identical to stock |
| gcc2.8.1pm (Paper Mario build) | far worse; breaks functions that otherwise match |
| SN64-gcc 2.7.2-970404 (Linux recreation) | 0/24, completely different codegen |
| **SN Systems 2.7.2 Build 0001** | **24/24** |

Glover came from a UK studio, and SN Systems (Bristol) was the toolchain
European console developers used, so this fits the history. **Build 0006 is
not equivalent to 0001** and matches strictly worse. (IDO 7.1 is in the build
only for the three audio objects, which the ROM shows were compiled by it.)

The alternatives were measured from local copies under `tools/` that are not
in the repository: `gcc272/` (stock, built from source, which took four fixes
to build a 1997 compiler with a modern one), `gcc272kmc/`, `gcc281pm/` and
`sn64gcc/`. `tools/try_match.sh` honours a `CC1` environment variable, so any
of them can be swapped in for a single test.

The SDK objects need no different compiler. An earlier claim that they were
built by a slightly different 2.7.2 was retracted on 2026-12-07: the source
expression in `libaudio/drvrnew.c` had been misread (the pole is
`(lp->fc * SCALE) >> 15`, not `lp->fc >> 1`), and with it the whole object is
byte-exact under this compiler. The assembler rule proposed for it is kept as
`notes/history/patches/REJECTED-fixup_asm-sdk-narrow-shift.patch`, the record
of a rule rightly refused.

### Running a 1997 Windows compiler

`tools/sn272/cc1-sn0001` runs `cc1n64.exe` under
[wibo](https://github.com/decompals/wibo), a minimal Win32 loader
(`tools/bin/wibo` from `make setup`, or one on `PATH`), and under Wine when
there is no wibo or `SN_RUNNER=wine`. Both give the same bytes; wibo starts
much faster, which more than halves a clean build.

Either way, `cc1n64.exe` resolves its temp directory from `TMPDIR` only. Left
without it, the compiler falls back to `\` and builds a path like
`\/ctaNNNNN`, which neither host can open. wibo passes `TMPDIR` through, and
the wrapper sets it. Wine does not: it sets `TEMP`/`TMP` instead, which this
build ignores, so the wrapper sets `TMPDIR` in the Windows *registry* once per
prefix.

Under Wine the consequence of getting this wrong is nasty: **every `-O` level
above `-O0` fails silently.** The compiler exits 0 having written only a
`.file` directive and no code, which then shifts the whole ROM. (Under wibo
the same fault is an error, exit 33.)

### Optimisation levels are per file

The game was not built with one global `-O` level, and the assembler's level
is set per object **by measurement**, not derived from the compiler's:

    cc1    as     objects
    -O0    -O1      9   game. Delay slots are unfilled in the ROM, so branches
                        must NOT be swapped. -O1 additionally drops the
                        mult/mflo hazard nops GNU as inserts but the period
                        assembler did not.
    -O2    -O1     43   39 game and 4 SDK. Optimised code whose delay slots the
                        ROM still leaves empty in places (after bc1t/bc1f, at
                        some jr $ra): as -O2 would fill them and change the
                        length.
    -O3    -O1      1   game (below).
    -O2    -O2    118   117 SDK and libaudio's copy.c. Delay slots are left for
                        the assembler to fill, so branches must be swapped.

`cc1 -O2 -> as -O2` is the rule for the SDK objects and one game file only;
for the rest of the game it was measured wrong function by function. The
`Makefile` comment at each per-file line says what was measured.

One object, `src/game/maths.c`, is built `-O3` (in this compiler, `-O2` plus
`-finline-functions`) on the ROM's own showing: every small function defined
earlier in the file is expanded at each use, and the only calls the object
makes into itself go to functions defined after their caller or over the size
limit. Every other game object checked so far builds to the same bytes at
`-O2` with its `inline` keywords and at `-O3` without them, so **which of the
two the game really used is an open, project-wide question**, and the keywords
are still in the tree. The working rule is not in doubt: *a body of an earlier
function repeated inside a later one is a plain call in the source.*

Getting a level wrong is silent: it changes a function's length and shifts the
ROM. It also hides, because editing the Makefile does not invalidate existing
objects, so a stale correctly-built `.o` can keep the ROM matching until the
next clean build. **Run a clean build before trusting a green result.**

`-O0` objects bring a second trap. gcc gives a loop its own epilogue block,
reached by an unconditional `j`, and the disassembler reads `j` plus its delay
slot as a function end; one 28-function object came out as 43 symbols. A
pragma for an epilogue block cannot be decompiled, so those merges are
declared explicitly in `linker_scripts/symbol_addrs.txt`.

`tools/MATCHING_GUIDE.md` has the C-level idioms that decide whether an
individual function matches. It is long because every entry is a measured fact
with the alternative it excludes, and several entries are marked
**CORRECTED** or **RETRACTED** where a later measurement overturned an earlier
one. Its closing section, *What closed the "unreachable" functions*, is the
short version: every function this project once recorded as out of reach of C
has landed, and in each case the compiler analysis was sound and the assumed
source was wrong (a body written out where the original called an earlier
function, a block written once where the original had it in both arms of an
`if`, an early `return` where the original had an `if` block, `&&` where it
had `?:`).

## Keeping the match

### How matching stays guaranteed

The project starts from a state where the ROM already matches, and never
leaves it. Regions are promoted step by step:

```
raw blob (.bin)  ->  disassembled (.s)  ->  decompiled (.c)
     ^ links verbatim      ^ reassembles       ^ must compile to
       so it matches         to same bytes       the same bytes
```

Anything not yet understood stayed a raw blob that linked in verbatim, and
each promotion was accepted only if `make verify` still passed. Every region
has now been promoted; only the IPL3 boot code is linked as extracted bytes.

### Tools

All under `tools/` unless a path is given.

| tool | what it does |
|---|---|
| `verify.py` | compares the built ROM with the base, and attributes every differing byte to the object and section that produced it via the linker map |
| `try_match.sh` | scores one candidate function; `SEGSCORE=1` splits at every `jal` to localise the wrong segment, and LCS alignment handles call-free stretches |
| `diff_func.py` | per-word diff that **detects a shifted ROM and says so** instead of reporting nonsense |
| `check_boundaries.py` | turns every declared object boundary into a checked verdict (see *Finding translation-unit boundaries*) |
| `find_boundaries.py` | proposes *undeclared* object boundaries from alignment fill |
| `check_candidates.py` | fails if a preserved near-miss carries no actual code |
| `fixup_asm.py` | bridges GNU `as` to the period assembler; each rewrite is justified by a ROM-wide count in its comment |
| `notes/reconcile/objcheck.py` | behind `make objcheck`: compares every C object, as the linker will write it, with a verified baseline, and names the function that changed |
| `symcheck.py` | behind `make symcheck`: compares two linked ELFs' symbol tables, so a layout change that moves a `.bss` variable (not in the ROM, so invisible to `verify`) fails |
| `link_fill.py` | `--check`, after every link: every piece of `src/linker_debris.s` and `src/bss_unowned.s` landed at the address in its name |
| `layout_check.py` | behind `make layout-check`: the object order of `linker_scripts/rom.ld` against `glover.yaml`'s |
| `intra_object_calls.py`, `o3check.py` | list an object's calls into itself (callee size, defined before or after its caller), and compare an object at `-O2` with its `inline` keywords against `-O3` without them |

`check_candidates.py` exists because the preservation rule was once satisfied
in letter and defeated in substance: four candidates were "preserved" as a
filename, a score and a diagnosis with **no C body**, and three functions had
to be rebuilt from the ROM as a result. A score in a filename with nothing
behind it looks like preserved work and is not.

### Shared declarations

The game's files were matched one at a time, each with its own private copies
of structs, externs and prototypes. These are being reconciled into the module
headers (`include/<module>.h`, one per game file that others use;
`include/README.md` has the rules) without moving a byte. `make objcheck`
compares every rebuilt C object against `notes/reconcile/objcheck.baseline`,
and the tools in `notes/reconcile/` undo their own change when any object
differs. Where the ROM does not decide a type, the choice is marked `CHOICE`
at the member and listed in `notes/reconcile/EXCEPTIONS.md`. Progress and the
remaining order of work are in `notes/reconcile/STATUS.md`.

As of 2026-12-08 the shared headers hold 89 struct types, 308 globals and 366
prototypes. One automated pass (`notes/reconcile/unify.py`, then
`var.py auto`) gave 51 struct names a single definition in place of 170 local
copies, and 99 globals a single declaration in place of 270. Still open:

- 73 struct names are defined in more than one file. Most are generic names
  (`Node`, `List`, `Entry`) that different files use for unrelated records,
  and each needs its own name before anything can be shared.
- 133 global addresses are declared in more than one place, 67 of them with
  types that disagree.

`UNIFY_LOG.md` and `GLOBALS_LOG.md` in `notes/reconcile/` list every case and
why it was left.

### Globals defined in C

Every object's `.rodata` and `.data` is defined in its C. The unreferenced
`$Revision` pair is two `#ident` lines at the head of the file, pooled
constants and strings are literals at their use sites, and each object's
initialised globals are definitions in the ROM's order. The evidence for each
object's extents is in `notes/data/`, `notes/DATA_HIGH_EXTENTS.md` and
`notes/SDK_DATA.md`, and shift tests (`notes/stitchfree/`) show the references
follow when the data moves.

What is not yet C is `.bss` only: 303 variables reserved by name in
`src/bss_unowned.s`, each of which can become a definition in its object's
`.c`. The recipe, and its four limits (GNU ld's common ordering, header
declaration order, splat's address pins, inferred boundaries), are in
`notes/STITCH_FREE.md`.

## Finding translation-unit boundaries

Recovering *where one object file ends and the next begins* is a large part of
the work, because a wrong boundary does not fail the build. It makes a
function's correct source spelling impossible, and the next person spends a
session fighting a contradiction instead of a code-generation problem.

**A passing build is not evidence that a boundary is right.** One object was
carved separately, verified byte-exact at 202/202, and was still wrong: those
functions were the tail of the object below. Both carves verify, so the bytes
cannot discriminate; only a mechanism can.

Oracles, in rough order of strength:

1. **The rcsid partition.** Mapping every `%hi`/`%lo` in `.text` back to its
   `$Revision` string run partitions the text monotonically: no function
   references two runs, and the run ranges are strictly monotonic and
   non-overlapping. This fixes the object *count* and pins each seam to a
   narrow window before anything else is consulted. Parse the ROM for this,
   not the disassembler's output, which bails to `.word` at fill blobs and
   swallows the next function.
2. **Alignment fill.** Objects start 16-byte aligned, and the period linker
   padded up to that boundary **without zeroing**: it emitted whatever was in
   its buffer. So pads in this ROM read as `_imp_??_`, `.idata$4`, `tcstok`,
   `INK 4.20` — fragments of a Windows-hosted linker's own PE image, including
   MSVC-mangled names and its version banner. Fill only exists at an object's
   end, so finding fill finds a boundary.
3. **Optimisation level.** Where two adjacent objects were built at different
   levels, a frequency split locates the seam even with no fill. The `-O0`
   frame-pointer setup `addu $fp,$sp,$zero` occurring 0 times below an
   address and 12 times above it is a proof.
4. **Language.** A blob that programs coprocessor-0 registers or ends in
   `break` cannot be a C object, because the compiler cannot emit those.
5. **Reference closure** over `.rodata`/`.data`/`.bss`, and assert `__FILE__`
   names where the debug library was linked (it was: Glover links
   `libultra_d`).

`check_boundaries.py` verdicts (its docstring has the measurements):

| verdict | meaning | strength |
|---|---|---|
| **PAD** | zero fill before the boundary, ending on a 16-byte line | proof |
| **FILL** | non-zero fill after a completed `jr $ra` | proof |
| **FLUSH** | 16-aligned, but the word before is real code: the previous object happened to end on the line | ~78% bet |
| **SLOT** | a lone *zero* word above a branch, which is that branch's delay slot | bet, since the compiler's nop is always `0x00000000` |
| **UNALIGNED** | not 16-aligned | cannot be an object start |

A lone *non-zero* word above an already-spent delay slot **is** a proof. **A
one-word zero pad is not.**

An unaligned declared boundary cannot be an object start, so it is definitely
wrong. **There are none left**: the last two were resolved by the
optimisation-level and reference-closure oracles respectively.

**One declared object is knowingly unproved.** `src/game/anim.c` holds six
animation functions at `0x80133900`–`0x80133E60`. Rodata runs 15 and 16 meet
somewhere in that range, and nothing found so far says where: both candidate
seams (`0x80133B90`, `0x80133BD0`) are FLUSH, and every other oracle is
silent because the six functions touch no global. They were carved as one
object on the reading that run 15, a pure string table, has no text of its
own. The C is the same under all three readings and links byte-exact; the
`glover.yaml` comment on the segment says what would decide it.

## Matching constraints (do not break these)

Each was found by `make verify` reporting a mismatch, and changing any of them
silently breaks the byte-exact build. The link is `linker_scripts/rom.ld`,
whose header writes out the original linker's rules (every object's sections
on a 16-byte line, `SUBALIGN(1)`, the debris pieces, each object's `.bss`
followed by its COMMON). The build flags that go with it:

1. **`as -no-pad-sections`**: without it the assembler rounds each section's
   *size* up to its alignment, adding 4 bytes to both `.text` and `.rodata`.
2. **`-G 0` on the link**: the default is `-G 8`, and the MIPS backend then
   moves small commons into a synthetic `.scommon` laid out *ahead* of the
   object's COMMON block, putting one queue 4 bytes past its buffer instead of
   16.
3. **`--sort-common=ascending`**: the linker's default is *no sort*, i.e.
   hash-table order, which happened to match the ROM in one object and
   reversed an identically-declared pair in another. This is **not** a claim
   that the original linker sorted; it allocated in order of appearance, and
   ascending coincides with that for objects declared
   smallest-alignment-first.
4. **COMMON named in each object's own `.bss` statement**
   (`<obj>(.bss COMMON .scommon)`): the only way to place a specific object's
   commons. A single `*(COMMON)` gathers all of them into one run.

`glover.yaml` is splat's input for the development disassembly only. Its
options (`section_order`, `subalign: 1`, `bss_contains_common`,
`ld_align_section_vram_end: False`, ...) shape `asm/` and the comparison
script in `build/splat/`, and its object order must match `rom.ld`'s
(`make layout-check`).

## Diagnostics lie about location

Three separate times, a length error surfaced as damage nowhere near its
cause:

- An `as -O2` macro splitting into a `jr $ra` delay slot produced 7587
  differing ranges *beginning in `.rodata`*.
- A three-byte `.rodata` deficit in one object produced 8844
  `jump to a non-instruction-aligned address` errors across ~100 unrelated
  files.
- The same class of error was once diagnosed as "a `jal` target resolving
  differently"; no symbol had moved at all.

**The diagnostic names the file whose jump failed, never the object that
shifted.** If a storm of alignment errors appears, suspect a size mismatch in
whatever was declared last, not the files named. Note also that the compiler
writes its `.align` *before* each constant and not after the last, so a
pool's real length can be shorter than the gap to the next literal suggests.

Relatedly, `objdump -d` collapses runs of identical instructions into `...`,
so repeated nops vanish. Two "missing hazard nops" were chased that were
artifacts of the diff tool, not of the build.

# A native PC source port: what would have to change (2026-12-11)

**Parked** (owner, 2026-12-11). The (a) items below that were applied stay
in the matching tree as readability fixes; the (b) work and the
architecture are not being pursued.

**Execution plan:** [`PC_PORT_PLAN.md`](PC_PORT_PLAN.md) (2026-12-14) turns
this inventory into a phased x64 port plan and supersedes the "Staged plan"
sketch below where they differ.

Inventory only. Nothing in `src/`, `include/`, `lib/` or the build changed;
every experiment below ran in a scratch copy (`/tmp/opencode/port/tree`) and
was reverted. The matching build stays the authority: `make verify`
byte-identical, as before.

The question: compile `src/game`, the IDO audio driver and the parts of
libultra a game needs for a 64-bit little-endian host (x86-64, ARM64)
against a libultra replacement and a renderer. What can be made port-ready
**now, byte-identically** in the matching source (class **(a)**), and what
must differ on a PC and belongs in a port layer behind a build switch,
checked by the demo harness instead of by bytes (class **(b)**).

## How the inventory is made, and how to refresh it

`tools/portscan.py` (its docstring says how to run it) reuses
`notes/reconcile/inventory.py`'s preprocessor, parser and expression typing,
as `tools/magic.py` does, over the 58 files of `src/game`, `lib/audiodrv`
and `lib/libsn`. It walks every expression with its type and records the
sites of each category. Regex passes over the comment-stripped source add
what the parser cannot see: gbi macros, the clock and frame-interval
identifiers, inline assembly, and oddities documented in comments. When
`assets_dump/` exists it also parses every object bank with
`tools/gloverassets` and histograms the F3DEX commands of every display
list. It writes:

| file | what |
|---|---|
| `notes/port/summary.md` | the counts quoted below |
| `notes/port/ptrint.md` | 1: casts, implicit conversions, the integer slots that hold addresses (with a verdict each), KSEG arithmetic, literal addresses |
| `notes/port/reloc.md` | 2: relocating stores by function; the file-layout records with their sizes and pointer members |
| `notes/port/gfx.md` | 3: hand-built words per file and opcode, macro uses, the asset display lists' command histogram, every word store |
| `notes/port/endian.md` | 4: script reads by width, byte reinterpretation, unions, bitfields |
| `notes/port/sdk.md` | 5: every SDK/runtime call by subsystem, literal hardware addresses, the assembly a port replaces |
| `notes/port/sizes.md` | 6: literal sizes against the record they fill, record views, raw offsets |
| `notes/port/timing.md` | 7: frame interval, clocks, retrace, audio rate |
| `notes/port/behave.md` | 8: double literals, float -> unsigned conversions, inline functions, flags per file, oddities |

Every row names its file, line and function. The rules are heuristics, as
in magic.py: the counts are good to a few percent. The verdicts the
conclusions below rest on were checked by hand or measured.

## Headline counts (portscan, this tree)

| # | category | sites | (a) now | (b) port layer | effort |
|---|---|---|---|---|---|
| 1 | pointers held as integers | 282 sites; 49 integer slots holding addresses; 12 KSEG sites | plain-pointer slots retyped (9 measured, all identical); 12 KSEG sites (measured, identical) | 6 slots doing arithmetic on an address; the relocation views | (a) S, (b) M |
| 2 | in-place relocation | 60 sites in 10 functions; 5 loaders; 13 file-layout record types | none worth doing (the integer views are the relocation) | all: parse into native records | L |
| 3 | display lists | 370 hand-built word stores left of 852 (4 with a raw opcode, 9 holding an address); 266 uses of the gbi.h macros; 2,762 asset display lists using 17 opcodes | **applied** (feat/port-gbi): the rest are -O0 functions where the macros change the frame |  `Gfx` is 16 bytes on LP64; asset lists rebuilt at load; Sprite2D | (a) M, (b) M |
| 4 | endianness | 340 script reads of 2..28 bytes (289 now through typed readers, 55 raw), 23 scalar/record reinterpretations, 5 byte assemblies; 10 unions; 0 bitfields | typed script readers (**applied**, identical) | every asset read swaps or parses | M |
| 5 | SDK / hardware | 1,002 call sites (1,196 before the script reads stopped calling memcpy directly) in 18 subsystems; 4 literal hardware addresses (all libsn); 28 assembly files | 20 address-named SDK symbols -> real names (verify identical) | threads, scheduler, PI, VI, SI, AI, RSP tasks, libsn | L (audio), M (rest) |
| 6 | sizes and layout | 107 literal sizes equal to `sizeof` of a record (83 of them pointer-holding records); 51 other literal sizes; 130 record view casts; 18 raw-offset accesses | 107 `sizeof` spellings (measured identical) | layout-dependent views | S |
| 7 | timing | 12 frame-interval sites, 9 clock reads, 12 retrace/timer sites, 30 audio-rate sites, 303 frame-counter lines | none | frame pacing, audio clock | M |
| 8 | behaviour on a host compiler | 1,276 double literals, 94 float -> unsigned conversions, 75 inline functions (15 of them the typed script readers), 21 documented oddities, 1 inline asm | none needed | compiler flags, a few defined values | S-M |
| 9 | microcode | 4 programs | n/a | replaced: F3DEX by the renderer, Sprite2D by 3 renderer commands, aspMain by a C mixer, rspboot dropped | M |

Effort: **S** = a day or two, **M** = a week or two, **L** = more. Each
assumes one person who knows the tree.

---

## 1. Pointers held as integers

**Findings** (`notes/port/ptrint.md`). 282 sites:
* 116 pointer -> integer casts and 60 integer -> pointer casts;
* 77 implicit conversions, 55 of them a pointer passed where an integer
  parameter is declared (mostly `DMAMemory`/`osPiStartDma` device addresses
  and `stopDrawing("label")`);
* 12 KSEG sites and 12 literal addresses.

Per file: objbank 42, main 36, game 28, screen 26, sequencer 20, draw 13,
landload 11, libsn 10, text 10, every other file under 10.

**The 49 integer slots** that hold an address, with the scanner's verdict
(a member is spelled `Rec.member`, a parameter `fn#name`, a local `fn:name`):

* **Ruled** (3):
  * `Gfx.w0`/`Gfx.w1`: display-list words, integers by nature on the N64.
  * `Texture.pixels`/`Texture.palette`: the old `Src.unk1C`/`Src.unk20`.
    The owner's 2026-12-09 ruling keeps them `s32` unless every user can be
    ordinary pointer code.

  On a PC both must be real pointers; see (b).
* **Integer arithmetic on an address** (6). These stay integers on the N64
  and become `uintptr_t` or ROM-offset types in the port:
  * `func_801425D0:base` (the function is never called);
  * `amDma#addr`, a ROM address the audio manager does arithmetic on;
  * `RelocNode.unk14`;
  * `sndBankInit:addr` (the sample base plus a ROM offset);
  * `gFramebuffers[]` (`+ 0x80000000` for the RDP);
  * `snMemTransfer:addr`.
* **Pointer candidates** (40). They split in two:
  * **The relocation views. Leave them.** `Obj.*` (objbank.c), `S1.*`,
    `Unk80150EA4Obj.*`, `objBankLoad:sp10/sp24`, `mdlRelocate:sp` and
    `dlRelocate:t` read the bank "all words" on purpose (`objReloc` masks
    the low 24 bits). Making them pointers would add casts and say nothing
    new. On a PC this code is replaced wholesale (category 2).
  * **The rest are plain pointers kept as integers.** Each was measured
    alone in the scratch copy with `make objcheck`. A negative control (C0)
    does fail, as it must:

| # | change | files | result |
|---|---|---|---|
| R1 | `gPalAnimTex[]` `s32` -> `TexPalAnim *` | texbank.h, texbank.c | 185/185 identical |
| R2 | `Actor.statMtx` `s32` -> pointer | actor.h, draw.c | identical |
| R3 | `TextEntry.font` `s32` -> `struct FontInfo *` | text.h, text.c | identical |
| R4 | `SeqTrack.bank` `s32` -> `struct SeqBank *` (IDO) | sequencer.c | identical |
| R5 | `SeqTrack.pendingWave` `s32` -> `ALWaveTable *` (IDO) | sequencer.c | identical |
| R6 | `gDrawStatMtx` `s32` -> `Mtx *` (with R2) | actor.h, draw.c | identical |
| R7 | `D_8028DA38` -> `Gfx *` in all three files that declare it (today `s32 *`, `s32 *` and `u32`) | game.c, main.c, text.c | identical |
| R8 | `loadLandscape`/`loadRecord` return `u8 *` instead of `s32` | objbank.h, objbank.c | identical |
| R9 | `func_801AEB0C(void *frames)` -> `(s32 frames)`: a frame count stored into `BallState.unk104`, a counter, not a pointer | ball.h, ball.c | identical |
| C0 | control: `count = *data + 1` in texBankLoad | texbank.c | **FAIL** (1 object), as it must |

  Not measured yet, same pattern; each wants its own objcheck:
  * `TexBank.data` and `ObjBank.data` (`s32 data; /* the allocation */`);
  * `meshDraw:sp48` and `meshDrawColour2:sp48` (a `Texture *` held in an
    `s32` local);
  * `pclSpawn#after/#reuse` and `gameLoop#arg`;
  * the locals `nmeCopyMdlNode:i` and `releaseMeshNode:i`.

  The safest are in the -O0 objects (objbank.c, texbank.c), where cc1
  emits the same loads for either type.

**KSEG0 arithmetic** (12 sites). Matrices and sprite records are handed to
the RSP as `(u32)p - 0x80000000`, or with the offset folded into the
constant, as in `(u32)gGfxFrame + 0x800040C0`. The sites are main.c 335,
364, 365, 382, 386, 863; draw.c 972, 980; shadow.c 379, 522; screen.c 680,
694.

**Measured**: all twelve spelled through one macro of the shape of the
SDK's public `OS_K0_TO_PHYSICAL`, `((u32)((char *)(x) - 0x80000000))`, are
byte-identical (`make objcheck` and `make verify`).
* The macro form puts the offset where it belongs:
  `OS_K0_TO_PHYSICAL(gGfxFrame + 0x40)` instead of `+ 0x80000040`.
* Our `os_internal.h` has only the masking `K0_TO_PHYS`, which compiles
  differently. The public SDK macro is not in `lib/libultra/include` yet.
* On a PC the macro is the identity.

**Literal addresses**:
* `0x80400000`, the top of the 4 MB heap, and `&D_802B0D10`, the end of
  `.bss`: four `jallocInit` calls (game.c 349, 667; main.c 1327; menu.c 442).
  On a PC the heap is an allocation of the port's choosing.
* `(s32 *)0xFFB000` (main.c 287): boot's PI read of the cartridge header.
  It goes on a PC.
* libsn's `0xA4600010` (PI status).

**Segmented addresses**: none.
* All 7,949 `G_VTX` addresses in the asset display lists carry segment 0.
  They are bank offsets; `objReloc` keeps the low 24 bits.
* The game sets no segment registers: its `G_MOVEWORD` indices are 0x02,
  0x04, 0x08 and 0x0E, never the segment index.

**Classification**: (a) the nine measured retypes, the remaining plain
pointer candidates, and the KSEG macro. (b) the six arithmetic slots and the
relocation views. **Effort**: (a) S; (b) M, mostly inside category 2.

## 2. In-place relocation of loaded data

**Findings** (`notes/port/reloc.md`): 60 relocating sites in 10 functions.
The loaders, and what each patches in place:

* **`objBankLoad` -> `mdlRelocate` -> `dlRelocate`** (objbank.c:286, :209,
  :139):
  * the directory of `{id, obj}` entries;
  * per object: the root node, and the animation record at +0x48;
  * per node (0x40 bytes): the mesh, the display list, the three key
    tracks, the sprite entries, the first child and the next sibling;
  * per mesh (0x24 bytes): vertices, triangles, colours, UVs, a jalloc'd
    copy of the UVs ("OFTC%d"), the second colour set, and the per-triangle
    texture table (`texFind` per entry);
  * in each display list, every `G_VTX` address (bank offset -> pointer),
    and every `G_SETTIMG` operand: a texture key, replaced by the texture's
    pixels, or by its palette ahead of the TLUT load;
  * for five model names, the address of the patched word is also stored in
    globals (`D_8029F438` ...), so that the ball and glove textures can be
    swapped later.
* **`texBankLoad`** (texbank.c:100), per texture record (a 0x24-byte header,
  then the pixels): `pixels = rec + 0x24`, `palette += rec`, and the
  palette-cycling list.
* **`sndPlaySong` -> `sndRelocate`** (sequencer.c:712, :1736): the song
  header's five tables, then each track, volume and bend stream pointer.
  This happens once; `(u32)song->tracks < 0x400` is the "not yet relocated"
  test.
* **`sndBankInit`** (sequencer.c:1572): the bank's keys, tunes and waves
  tables, and for each wave its sample base, loop and ADPCM book. The sample
  base gets the ROM address of the wave data added, because the samples
  stay in ROM and are streamed by `amDma`.
* **`textLoadFonts`, `screenSprTile`** (text.c:322, screen.c:304):
  `Bitmap.buf` = the texture's pixels + an entry of an offset table.
* **`func_801425D0`** (draw.c:205): relocates a staged node. Never called.

The records whose C layout must equal the file's bytes. Sizes are as cc1
lays them out; reloc.md has the full table with every pointer member.

| record | size | pointer members at fixed offsets |
|---|---|---|
| `ObjBankEntry` | 0x8 | +0x4 |
| `ActSkel` (object) | 0x1C shown (0x4C read) | +0x0C root, +0x18 anim, +0x48 (patched through the `Unk80150EA4Obj` view) |
| `MdlNode` | 0x40 | +0x14 mesh, +0x18 dl, +0x1C/+0x20/+0x24 keys, +0x2C sprites, +0x34 child, +0x38 next, +0x3C hit |
| `MdlMesh` | 0x24 | +0x04 verts, +0x08 tris, +0x0C colours, +0x10 UVs, +0x14 saved UVs (allocated), +0x18 colours 2, +0x20 textures |
| `MdlSpr` | 0x18 | +0x00 texture (a key until texFind), +0x04 sprite |
| `MdlKey` | 0x14 | none (4 floats + time) |
| `Gfx` (asset lists) | 0x8 | w1 of `G_VTX` and `G_SETTIMG` |
| `Vtx` | 0x10 | none (s16 position, s16 UV, colour/normal bytes) |
| `Texture`/`TexRecord` | 0x24 + pixels | +0x1C pixels, +0x20 palette (both `s32` today) |
| `SeqSong` | 0x18 | +0x04/+0x08/+0x0C stream tables, +0x10 envelopes, +0x14 drum maps |
| `SeqBank` | 0x30 | +0x24 keys, +0x28 tunes, +0x2C waves |
| `ALWaveTable` | 0x14 | +0x00 base (a ROM address), +0x0C loop, +0x10 book |
| `ALADPCMloop`, `ALADPCMBook` | 0x2C, 0xC + predictors | none (s16 state and coefficients) |

Two kinds of data do **not** relocate:
* The landscape script (`landLoad`): its operands are parsed with
  `landRead`/`memcpy` into records the game allocates (category 4).
* The demo records: `s16` (frame, buttons) pairs read in place
  (`padReadDemo`, input.c:319).

**Classification**: (b). On LP64 every pointer member is 8 bytes, so the
in-place patching cannot work. Each loader becomes "parse the big-endian
file record into a native record": a `struct XFile { u32 off; ... }` view
per record, and a converter per loader.

The hardest piece is the display lists inside the object banks. Their
`Gfx` is 8 bytes in the file and 16 in a native-pointer renderer, so they
are rebuilt at load:
* each command is copied;
* `G_VTX` and `G_SETTIMG` operands become native pointers;
* the vertex data is byte-swapped into native `Vtx`;
* the five "remember this word" globals must point at the rebuilt words.

The ROM-resident samples need a ROM image, or the wave banks extracted into
memory, because `ALWaveTable.base` is a ROM address `amDma` reads from.

**(a) here**: nothing worth doing. The integer views (`Obj`, `S1`) are the
honest spelling of what the N64 code does. The port replaces the functions,
not their types.

**Effort**: L. Object banks (node trees, meshes, display lists, textures)
take about a week alone; texture banks are S; songs and sound banks are M
and go with the audio work.

## 3. Display lists

**Findings** (`notes/port/gfx.md`).

* **852 hand-built word stores** (`g->w0 = ...; g->w1 = ...;`): main 334,
  screen 196, objbank 146, shadow 70, prof 38, draw 28, light 28, worldobj
  10, text 2.
  * 98 `w0` stores spell the opcode as a raw number with no `G_` name on
    the line: screen 78, shadow 12, objbank 4, light 2, worldobj 1, text 1.
  * 44 `w1` stores hold an address: screen 17, main 8, objbank 4, shadow 4,
    light 4, draw 3, worldobj 3, text 1.
* **Applied 2026-12-11 (feat/port-gbi).** `PR/gbi.h` now carries the
  SDK's gSP*/gDP* macros and their gs* forms (owner ruling), and 482 of the
  852 word stores below are macro calls, byte-identical by objcheck; the
  four file-local copies are gone, and the static render-state lists in
  draw.c, screen.c and worldobj.c are gs* forms. What is left (notes/port/
  gfx.md): main.c's seven -O0 functions that step one function-level `Gfx *`
  (gfxSetRenderMode, gfxRspInit, gfxClearFramebuffer, gfxClearZBuffer,
  gfxSetupViewOrigin, gfxLoadModelIdentity, gfxCloseTask; 222 stores) and
  objbank.c's -O0 meshDraw, meshDrawColour2 and texLoad (146): a macro's
  block-local pointer takes its own stack slot at -O0 and the function
  differs. hudDrawStatus's bar rectangle (2) stays hand-built, its w1
  computed after w0. The text below is the inventory as it was.
* **gbi macros**. `lib/libultra/include/PR/gbi.h` was deliberately minimal:
  constants and the two-word shape only (its header comment said why).
  * So four files carry their own copies of ten macros: prof.c, screen.c,
    shadow.c and worldobj.c define `gDPPipeSync`, `gDPSetRenderMode`,
    `gDPSetCycleType`, `gDPSetFillColor`, `gDPFillRectangle`,
    `gSPDisplayList`, `gDPSetCombine`, `gDPSetPrimColor`, `gSPVertex` and
    `gSP2Triangles`, used 69 times.
  * Several copies are specialised (`gDPSetRenderMode` hard-codes its
    shift and length), and screen.c's and prof.c's `gDPPipeSync` differ
    textually.
* **Opcodes the game builds by hand** (28, with their `w0` store counts):
  * matrices, vertices and triangles: G_MTX 9, G_MOVEMEM 1, G_VTX 7, G_DL 17,
    G_TRI2 5;
  * render state: G_SETOTHERMODE_L 55, G_SETOTHERMODE_H 29, G_TEXTURE 2,
    G_MOVEWORD 29 (perspective normal, fog, number of lights, clip ratios),
    G_SETCOMBINE 25, G_SETPRIMDEPTH 1;
  * syncs: G_RDPLOADSYNC 6, G_RDPPIPESYNC 15, G_RDPTILESYNC 2;
  * textures: G_SETTIMG 5, G_SETTILE 5, G_SETTILESIZE 4, G_LOADTILE 4,
    G_LOADTLUT 2, G_RDPHALF_1 1, G_RDPHALF_2 1;
  * fills and colours: G_FILLRECT 2, G_SETFILLCOLOR 1, G_SETFOGCOLOR 1,
    G_SETPRIMCOLOR 2, G_SETCIMG 2.

  The three **Sprite2D** commands come on top, all in `backdropDraw`
  (screen.c:672): G_SPRITE2D_BASE (0x09) 2, G_SPRITE2D_SCALEFLIP (0xBE) 2,
  G_SPRITE2D_DRAW (0xBD) 3.
* **The sprite library** (`lib/libultra/src/sp`, used by text.c and
  screen.c through `spDraw`) emits F3DEX texture-rectangle sequences:
  G_TEXRECT with G_RDPHALF_1/2, G_SETTIMG, G_LOADBLOCK, G_SETTILE(SIZE),
  syncs, G_SETCOMBINE, G_SETOTHERMODE_H/L, G_SETPRIMCOLOR, G_FILLRECT and
  more.
* **Asset display lists**: 56 object banks, 2,762 lists, 2,922 nodes, 17
  opcodes:
  * geometry: G_VTX 7,949, G_TRI1 25,015, G_TRI2 23,082, **G_MODIFYVTX
    39,890** (per-vertex UV and colour rewrites), G_CULLDL 1,785;
  * state: G_SETGEOMETRYMODE 926, G_CLEARGEOMETRYMODE 2,762,
    G_SETOTHERMODE_H 5,354;
  * textures: G_SETTIMG 10,273, G_SETTILE 22,150, G_SETTILESIZE 5,354,
    G_LOADBLOCK 5,354, G_LOADTLUT 4,919;
  * the three syncs, and G_ENDDL.

  There is no `G_DL` and no `G_MTX` in the assets.
* **Matrices**: fixed-point `Mtx` built by `guMtxF2L` (draw.c, shadow.c)
  into the per-frame area at `gGfxFrame + 0x80`; `guPerspective`,
  `guLookAt`/`guLookAtHilite` and `guTranslate` build the view. Float work
  goes through `guMtxCatF`, `guMtxXFMF`, `guScaleF` and `guTranslateF`.
* **Vertex buffers** are filled field by field (`gVtxHead[i].v.ob/tc/cn`)
  in objbank.c's meshDraw, light.c and worldobj.c.

**The command set a renderer must support** is the union of the above:
* F3DEX 1.21: G_VTX, G_TRI1, G_TRI2, G_MODIFYVTX, G_CULLDL, G_DL, G_ENDDL,
  G_MTX, G_MOVEMEM (lights), G_MOVEWORD (perspective normal, fog, number of
  lights, clip ratios), G_TEXTURE, G_SET/CLEARGEOMETRYMODE,
  G_SETOTHERMODE_H/L, G_RDPHALF_1/2, G_TEXRECT;
* the RDP set and load commands listed above, including G_SETCIMG (the
  frame-buffer clear);
* the three Sprite2D commands.

libultraship's renderer supports `F3DEX_GBI` among its GBI variants
(porting guide, below). Sprite2D is not among them, but it is three
commands used by one function (the backdrops): a port can add them to the
renderer, or rewrite them as texture rectangles in the port layer.
G_MODIFYVTX is used so heavily in the assets that it is the first thing to
check in any renderer.

**Classification**:

* (a) **Respell the hand-built words as gbi macros.** Measured:
  * I rewrote screen.c's `backdropDrawAll` and `backdropDraw` with macros
    of my own in the SDK's shape (the masking `_SHIFTL` form): `gDPPipeSync`,
    `gSPDisplayList`, `gDPSetPrimColor` and the three Sprite2D macros.
    screen.o stayed byte-identical.
  * This needs a project macro header, which is an owner decision: gbi.h is
    minimal on purpose. The macros can be recovered from the words, not
    from the ROM, so it would be a readability header, not a recovery claim.
  * The four file-local copies would then merge into it.
  * For a port this is the single most valuable (a) item: the same call
    sites compile against libultraship's gbi.h, whose `Gfx` holds a native
    pointer.
* (a) **The 98 raw opcodes -> `G_` constants.** These are constant
  expressions, so identical by construction; the macro measurement covers
  them too.
* (b) **The 44 hand-built `w1` addresses and the KSEG arithmetic.** With a
  native `Gfx` they are pointers; the macros hide it.
* (b) **The asset lists** (category 2).

**Effort**: (a) M (852 sites, mechanical, objcheck per function); (b) M with
an existing F3DEX renderer, L without one.

## 4. Endianness

**Findings** (`notes/port/endian.md`): 380 sites.

* **Script reads.** The landscape script is parsed by `landRead(dst, &p,
  n)` (an inline `memcpy`, landload.c:685) and by direct
  `memcpy(dst, *pp, n)` calls.
  * 340 reads of 2..28 bytes before the typed readers (the kinds in the
    first inventory sum to 340; "330" was a slip): 157 of 4 bytes, 85 of
    2, 46 of 12 (a `Vec3f`), 13 of 6, and so on, plus 4 single bytes.
  * 307 of them are in landload.c, 33 in nmeai.c (enemy programs).
  * Since 2026-12-11, 289 go through the typed readers (below); the table
    lists them as "typed script read" and the 55 raw ones by width.
  * 30 copy into a byte offset of a jalloc'd record (`memcpy(inst + 0xA,
    *pp, 2)` in landOpCameo), so the field type is not visible at the site.

  On a little-endian host every multi-byte read needs a swap per field; a
  12-byte read swaps three floats.
* **Opcodes** are direct big-endian reads: `op = *(u16 *)p` (landload.c:408,
  :537) and `*(s16 *)inst` (:727).
* **Byte reinterpretation** (23 sites), among them:
  * `dlRelocate`'s walk of the display-list bytes through `(s32 *)(p + 4)`;
  * debug.c's demo-record writer;
  * `screenFadeIsIn` reading two `s16`s as one `s32` (screen.c:1461);
  * `debugControls` testing two pad bytes as one `u32`;
  * `sndBankInit` reading a tune float's first byte as a signed cent value
    (sequencer.c:1589): the file stores a byte where the record later holds
    a float.
* **The FLA2 header** (jalloc.c:477, :506). The unpacked size is stored
  little-endian, and the code reverses the bytes of a big-endian word by
  hand; the magic is compared as the big-endian word `0x464C4132`. Both
  invert on a little-endian host.
* **Assets read as structs.** There is no site to count; every loader does
  it:
  * object banks: s16/u16/s32/f32 fields, `Vtx`, `Gfx` words;
  * texture headers: u16 sizes;
  * songs: an s32 header;
  * sound banks: `ALWaveTable`, and the ADPCM books and loop states, which
    are s16;
  * demo records: s16 pairs;
  * the EEPROM save image, written and checksummed as raw bytes. That is
    self-consistent on one host, but not interchangeable with an N64 save.
* **Texel data can stay bytes**, provided the renderer decodes N64 textures
  from bytes in N64 order, as Fast3D-style renderers do: then pixels and
  palettes need no swap. Vertices and matrices do.
* **Byte assembly** (5 sites, all libsn). The 12 colour packings into
  display-list words are portable: value arithmetic, not memory order.
* **Unions** (10): `actor.h:87` (s32/f32), `nmeai.h:117/122` (s32, f32,
  Vec3f, Box), `cameo.h:42`, `draw.h:204`, `text.c:50`, `maths.h:156`
  `Axes4` (s8[4] vs s32), `objbank.h:99` (u32/u64), `puzzle.h:63`,
  `puzzle.c:79`.

  Three of them alias a word with its halves or bytes, and **must be
  rewritten for a LE host**:
  * `draw.h:204`, `MdlNode.flags`: a u32 also read as two u16 halves; the
    halves swap on a LE host;
  * `text.c:50`: s32 vs two u16, the same issue;
  * `maths.h:156`, `Axes4`: s8[4] vs s32, the same issue for bytes.
* **Bitfields**: none.
* **Audio command lists.** libaudio's synthesizer writes `Acmd` words for
  aspMain, and `AMAudioMgr.ACMDList` is handed to the task as `u64 *`
  (audiomgr.c:291). A C mixer that executes the commands in-process reads
  them natively, so nothing needs swapping once the RSP is gone.

**Classification**:
* (a) **applied (2026-12-11): typed readers** over `landRead`:
  `landReadU8/S16/U16/S32/U32/F32/Vec3f(dst, pp)` and
  `landReadS16s/U16s/F32s(dst, pp, count)`, `static inline` directly after
  landRead in landload.c (nmeai.c has its own copies over the extern
  landRead). The extra inline level flattens: every handler respelled at
  once gave a byte-identical object, the raw .o included, and landOpGarib's
  `&pos` case still comes out as the ROM has it. The port swaps in eleven
  small functions instead of at 289 sites.
  * Applied: 259 reads in landload.c (landOpScenery 57, landOpPuzzle 29,
    landOpGarib 8, landOpPlatMvSpn 11, landOpPlatRow 36, landOpPlatAttach
    50, landOpPlatOrbit 9, landOpPlatSpin 35, landOpPlatPath 14,
    landOpPlatProps 10) and 30 of 33 in nmeai.c's NMEInitInstruction. A
    record-sized read names the member it fills (`&plat->cat->seat`,
    `&tele->pos`, `&plat->orbit->speed`, `gLandAction->args.w` x5,
    `&gLandAction->cam->unk00.x`, ...); an operand union, the member the
    opcode arm uses.
  * Where the readers cannot go (measured): in landload.h, because
    landload.c includes it ahead of landRead's body, so each reader's saved
    body holds a real call of landRead and nine functions change; in
    landLoad, which is above landRead and calls it out of line.
  * Left, 55 raw reads (`notes/port/endian.md`), each for a reason:
    * landLoad, 16: above landRead (see above).
    * landOpCameo, 20: `memcpy(inst + 0xA, *pp, 2)` into a jalloc'd
      `u8 *`; typing them needs `inst` as a `CameoInst *` with members,
      which is the raw-offset item (rank 9), not a reader change.
    * the model name, 7 (6 outside landLoad): eight bytes of text, nothing
      to swap.
    * a width that differs from the field, 4: `bd->unk5C` and `bd->unk5E`
      (two bytes into a u8 each), `plat->spin->snaps` (two bytes into a
      u8), `plat->cat->launchDelay` (two bytes into an s32: on the N64 the
      halfword lands in the high half). A typed reader would hide what the
      ROM does; the port has to reproduce it by hand.
    * raw-offset destinations, 4: the buzzer's two indexed halfwords and
      spin's indexed float (rank 9).
    * a key read into another type's slot, 2: ACTION_BACKDROP's texture key
      (an s32 into the CamAction's Vec3f, read back as `*(s32 *)a->cam`)
      and `plat->dest->model` (a model key into a pointer slot).
    * nmeai.c, 3: the WANDER arm's second operand and the
      FACE_PLAYER/CHARGE arm's two operands, whose type nothing in the ROM
      shows.
* (b) everything else.

**Effort**: M. The script readers are mechanical; the asset parsers are
budgeted in category 2.

## 5. Hardware and OS dependencies

**Findings** (`notes/port/sdk.md`): 1,002 call sites in 18 subsystems
(1,196 before 194 hand-written `memcpy(dst, *pp, n)` reads became typed
readers; the table below has the earlier memcpy count),
counted in the source, with the address-named calls resolved through
`linker_scripts/hardcoded_syms.txt`:

| subsystem | sites | functions | libultraship | N64ModernRuntime | the port writes |
|---|---|---|---|---|---|
| threads | 21 | osCreateThread, osStartThread, osStopThread, osSetThreadPri | guide: stub thread creation | threads | the frame loop |
| messages/events | 75 | osCreateMesgQueue, osSendMesg, osRecvMesg, osSetEventMesg, osSetIntMask | not listed | message queues | flatten, or a shim |
| timers/clock | 8 | osGetCount, osGetTime, osSetTimer | not listed | timers | the host clock |
| PI / ROM DMA | 14 | osPiStartDma (9), osEPiStartDma, osPiRawReadIo, osCartRomInit, osDriveRomInit, osCreatePiManager | resources from an archive | PI DMA (librecomp) | ROM image reads |
| cache / address | 27 | osInvalDCache, osWritebackDCache(All), osVirtualToPhysical | no-ops | no-ops | no-ops |
| VI | 12 | osCreateViManager, osViSetMode, osViSetEvent, osViSwapBuffer, osViBlack, osViGet*Framebuffer, osViSetSpecialFeatures, osViSetYScale | its own window | VI timing | present/vsync |
| RSP tasks | 8 | osSpTaskLoad, osSpTaskStartGo, osSpTaskYield, osSpTaskYielded | lists go to its renderer | RSP task handling (to RT64) | submit lists |
| AI | 4 | osAiGetLength, osAiSetFrequency, osAiSetNextBuffer | PC audio drivers | audio | the mixer |
| SI controllers | 3 | osContInit, osContStartReadData, osContGetReadData | yes (SDL) | controllers | button mapping |
| SI EEPROM | 11 | osEepromProbe, osEepromLongRead/Write | not listed | EEPROM (librecomp) | a save file |
| libaudio | 62 | 29 functions (alSyn*, alHeap*, the effect units, alAudioFrame, ...) | no (PC drivers only) | audio output only | libaudio built for the host + a mixer |
| gu | 41 | 13 functions | reimplemented | n/a | build ours |
| sprite library | 14 | spInit, spDraw, spFinish, spMove, spScale, spColor, spSetAttribute, spClearAttribute | no | n/a | build ours |
| libc / libm / libgcc | 849 | memcpy 261, sqrtf 170, sinf 87, cosf 26, strlen 34, memFill 23, sprintf 248, __udivdi3 | host | host | flags (category 8) |
| host I/O (SN) | 46 | PCopen/PCwrite/PCclose (debug.c's screenshots and demo recording), libsn's internals | no | no | drop, or stdio |
| boot | 1 | osInitialize | n/a | n/a | main() |

* **Direct hardware access**: only libsn (`0xA4600010`, the PI status, and
  the memory map in `memmap.c`). The game itself touches no register. It
  reads `osTvType` (`D_80000300`) and the 4 MB top.
* **The SN debugger** (`lib/libsn`). `exception.s` hooks the exception
  vectors, and `libsn.c` talks to the PC host over the PI. The game uses
  only `PCopen/PCwrite/PCclose`, from its debug tools (debug.c 337-346 and
  421-445, game.c 2266).

  On a PC: drop it, or map those three calls to stdio for screenshots and
  demo recording. The latter is useful: the demo recorder writes the same
  `.moo` records the harness replays. The `break 1` in libsn.c:346 goes
  with libsn.
* **The scheduler and task submission** (sched.c) have the SDK sample
  scheduler's shape:
  * event, audio and graphics threads;
  * VI and pre-NMI messages to its clients;
  * a running graphics task yielded for an audio task;
  * the framebuffer swapped after the last task (flag 0x40).

  The graphics thread (`graphicsThread`, main.c:1153) builds frame N while
  the RSP runs frame N-1. The game thread (`gameLoop`, main.c:966) runs
  `levelUpdate` on each frame message. The controller thread reads the pads
  and executes one EEPROM command per frame.
* **The assembly a port replaces** (28 files):
  * crt0 and the cartridge header;
  * libsn's exception.s;
  * libultra's 19 `.s` objects: the exception handler, interrupts, cache,
    TLB, count/compare, bcopy/bzero, sqrtf;
  * the four microcode programs.

  `bss_unowned.s` and `linker_debris.s` are data: the unowned .bss becomes
  C definitions, and the debris is dropped.

**Port-layer coverage**, as each project's own documentation describes it:
* **libultraship**, porting guide
  (https://kenix3.github.io/libultraship/PORTING.html):
  * header-compatible reimplementations of SDK functions, for a
    decompilation built natively;
  * a renderer that interprets display lists and supports the `F3DEX_GBI`
    variant (the `GBI_UCODE` option);
  * PC audio drivers only: the game's audio pipeline is left to the port;
  * the guide suggests stubbing thread creation;
  * assets come from an archive (built with its Torch tool), or from raw
    assets the port byte-swaps itself (the guide's "simple method");
  * MIT licence.
* **N64ModernRuntime**, README (https://github.com/N64Recomp/N64ModernRuntime):
  * ultramodern reimplements threads, controllers, audio, message queues,
    timers, RSP task handling and VI timing, for statically recompiled
    projects or direct source ports;
  * the project supplies the renderer (RT64 is recommended);
  * librecomp adds PI DMA and EEPROM/SRAM/Flash saves;
  * GPL-3.0.

**Classification**:
* (a) **The 20 address-named SDK symbols -> their SDK names.** These are
  the 18 `func_801C*`/`func_801D*` aliases in hardcoded_syms.txt
  (`func_801D1C50` -> `osPiStartDma`, `func_801C59C0` -> `guPerspective`,
  ...) plus `D_801F43D0` -> `osClockRate` and `D_801F4790` ->
  `osViModeTable`: 64 occurrences in 7 files and 2 headers.
  * Measured: `make verify` byte-identical.
  * objcheck reports savegame.o and sched.o as changed, because its
    baseline keys relocations by symbol name. The baseline needs refreshing
    in the same commit.
* (b) everything else.

**Effort**: threads, messages and the scheduler M (flattened to one loop,
below); PI, EEPROM, controllers and VI S each; audio L (with categories 7
and 9); libsn S (drop it).

## 6. Size and layout assumptions

**Findings** (`notes/port/sizes.md`).

* **107 literal sizes equal `sizeof` of the record they fill.** 83 of them
  are records that hold pointers:
  * `jalloc(0x98, 1, "Plat_Spin")` 23 times;
  * Actor 8, Footprint 6, Backdrop 6, Plat 6, PlatMvSpn 5, SaveSlot 4,
    Spr 3;
  * ActCol, ActAnim, PlatPath, PlatOrbit, LightNode and BlurTrail 2 each;
  * thirty records once each.

  On LP64 those sizes grow, so every one of them must become `sizeof`.

  **Measured**: all 107 respelled as `sizeof(T)` at once (scratch copy,
  scripted from portscan's list): `make objcheck` 185/185 identical.
* **9 literal sizes equal `n * sizeof`** (arrays of records).
* **51 other literal sizes**, for example:
  * byte buffers, and the 8-byte cheat codes;
  * `memZero(gPlayerStats, 100)`, which is 25 s32s;
  * the 0x2800-byte demo buffer;
  * `jalloc(0x60, 1, "Cameo")` into a `Seq`, which holds pointers;
  * `jalloc(0x1C, 1, "CameoInst")`, filled by byte offset.
* **Script reads are not sizes of host records.** `landRead(&v, pp, 12)`
  copies 12 file bytes into a `Vec3f`. Those literals are the file format:
  they stay file widths (category 4), never `sizeof`.
* **Record views and raw offsets**:
  * 130 record view casts: one record read through another's type, such as
    `(Unk80150EA4Obj *)sp28->unk18`, or the many views of
    `MdlNode`/`MdlMesh` that draw.h lists;
  * 22 same-element views (`Vec3f *` over `f32[3]`), which are portable;
  * 3 list-head views (`(TextEntry *)&gTextQueue`), which need the link
    member first, true on any ABI;
  * 18 raw-offset accesses (`(T *)(p + 0x34)`);
  * 6 sites of address arithmetic in bytes (landload.c 1777, 1779, 2241,
    2365: `(s32)plat->spin + 0x38` indexes a float array inside a record by
    byte offset).

  Every raw offset is wrong on LP64 when a pointer precedes the field.
* **Alignment**: `MdlSpr` is word-aligned, as nme.c's whole-record copy
  needs; `Mtx` is 8-aligned; the frame area offsets (+0x40, +0x4080,
  +0x4100) are fixed in main.c. None of this is a problem natively once the
  records are native.

**Classification**:
* (a) the 107 `sizeof` spellings (measured), the 9 `n * sizeof`, and the
  raw offsets where a member exists (each needs its own objcheck).
* (b) the byte-offset views of records with pointers ahead of the field.

**Effort**: S.

## 7. Timing

**Findings** (`notes/port/timing.md`).

* **The game runs on frame messages, not on time.** The scheduler sends one
  every `gFrameInterval` retraces (sched.c:185, 289, 482), but not while
  graphics tasks are still pending.
  * `loadLevel` sets 3: 20 game frames a second at 60 Hz NTSC (game.c 693,
    1822, 2020, menu.c 385, records.c 154).
  * The front end sets 2: 30 frames a second (game.c 1606, 1931, menu.c
    714, records.c 210).

  All game logic counts frames (`gModeFrames`; 303 lines mention a frame
  counter), so behaviour is defined per game frame. A port must run
  `levelUpdate` exactly once per game frame; rendering faster than that
  uses the optional `--interpolate` presentation path in `port/render/`.
  Only the original game ticks run the stateful graphics pass.
  When a sprite is drawn several times per tick, key interpolation by
  visible instance. For example, `hudDrawStatus` uses three health slots
  but only two sprite templates; each slot needs its own motion history.
  Port presentation options (interpolation, texture/upscale filtering,
  CRT/MSAA, unlocked-aspect widescreen with edge-anchored HUD and
  right-aligned menu wallpaper, VSync, fullscreen mode/resolution/
  monitor, camera FOV/auto-turn/invert/sensitivity, master volume, live
  keyboard/gamepad rebinding, dead zone and movement sensitivity) live
  behind Options > ENHANCEMENTS in `src/game/options.c` (port-only menu
  states; scrolling lists, five capsules, bind-capture prompt) backed by
  `port/runtime/settings.c` and the `[enhancements]`/`[input]` sections of
  config.ini, which lives beside `glover.sav`; a malformed/invalid config
  is backed up to `config.ini.bad` and defaults are used so startup and
  saving keep working. Saves keep `glover.sav.bak` as last-known-good and
  recover from it on corruption; `--print-paths` and crash reports expose
  the resolved save/config/log locations. See port/README.md.
* **Lag is behaviour.** When the RSP is slow, the frame message waits.
  `jalloc` picks the static or dynamic end of the heap by `gModeFrames != 0
  && gGfxFrameCount >= 2` (architecture.md), so which end an allocation
  comes from depends on how many frames have been drawn. A port that never
  lags still takes the same branch after two frames; the demo harness must
  check it.
* **Clock reads** (9):
  * `osGetCount` for the profiler and `measureRetrace` (main.c 1098,
    1279-1283; prof.c 133, 148);
  * `osGetTime` in savegame.c 205 and 207: a wait loop around EEPROM
    writes, in microseconds through `osClockRate`;
  * `osSetTimer` in sched.c:475: a 19.667 ms tick.
* **Audio**:
  * the audio manager builds an audio frame every third retrace (20 a
    second);
  * `sndTick` runs once per field (`gSndFieldRate` is 60 for NTSC and 50
    for PAL, sequencer.c 655-659), and its tempo maths uses the field rate
    (sequencer.c 342, 1655);
  * the output is 22,050 Hz, 3 frames per field (audioinit.c 116, 119);
  * `amHandleFrameMsg` sizes each frame from `osAiGetLength`
    (audiomgr.c:279), the DAC's backlog.
* **PAL**: `mainproc` hangs on a PAL console (`while (1) {}`). The port
  fixes the TV type to NTSC.

**Classification**: (b) all.

**Effort**: M. A host loop that:
* ticks a 60 Hz VI counter;
* posts a frame every `gFrameInterval` VIs, and runs one update and one
  draw for it;
* runs one audio frame every three VIs;
* resamples or paces the audio output.

## 8. Behaviour that may differ on a host compiler

**Findings** (`notes/port/behave.md`).

* **Documented oddities** (21 comment lines). These are unassigned reads
  the ROM itself performs:
  * `pick` in player.c's state update (player.c:3034, ODDITY 3);
  * `dir` (player.c:771) and `trackRot` (player.c:5031);
  * `speed`/`rate` in levelcode.c's carnival boss (:370), and `i`
    (levelcode.c:1191);
  * `target`, `dist` and one more in nme.c (1147, 1185, 1354);
  * jalloc.c's `p++` on an uninitialised pointer (:476). Harmless: it is
    never dereferenced;
  * landload.c's uninitialised `plat` register (:406).

  On the N64 each reads whatever the register or stack slot held. A host
  compiler gives a different value, or under optimisation an arbitrary one.
  A port must pick a value per site: the one the ROM actually produces in
  the demos, found with the harness.
* **The past-the-end table read.** `eowScn` indexes
  `gMsgTimeUp[prevWorld][lang]` (game.c 1894, 1896, 1951), a one-row table,
  so any `prevWorld` above 0 reads the next table in `.rodata`
  (messages.c:56). On a PC the next table is not guaranteed to follow; the
  port must spell out the combined table.
* **Float -> unsigned conversions** (94 sites: light 21, nmetype 11, game
  10, water 10, options 8, ball 7, ...). Colours and alphas are computed in
  float and stored into `u8`/`u16`, and there is `randInt((u32)spread)`.
  * MIPS and x86-64 convert through a signed 32-bit integer, then truncate:
    a small negative value wraps (-1 becomes 255).
  * ARM64's unsigned conversion saturates: a negative value becomes 0.

  Any site whose value can go negative differs on ARM. Each wants a check,
  or an explicit `(u8)(s32)` in the port.
* **Double literals** (1,276: player 245, ball 86, nmetype 82, nme 70, ...).
  The ROM really computes those in double (the decompilation matched
  them), and C gives the same results on the host as long as:
  * the compiler uses SSE/NEON double, never x87 extended precision;
  * it does not contract multiply-adds.

  Required flags: `-ffp-contract=off` (GCC and Clang fuse multiply-adds by
  default on ARM64) and no `-ffast-math`; on 32-bit x86 also
  `-msse2 -mfpmath=sse`.
* **Single-precision libm.** `sqrtf` is exact everywhere. `sinf` and `cosf`
  (113 calls) are libultra's own implementations (`lib/libultra/src/gu/sinf.c`,
  `cosf.c`), which differ from a host libm in the last bits. Build
  libultra's versions for the host to keep results bit-exact.
* **`inline`** (60 functions). cc1 (GCC 2.7) treats a non-static `inline`
  definition as GNU89 inline, emitted externally as well; C99 does not.
  Build with `-fgnu89-inline`, or make them `static inline` in the port.
* **The -O3 object**: maths.c (`-O3 -G0`, Makefile:498; there -O3 only adds
  inlining). No semantic difference on a host. The other per-object levels
  (-O0 for texbank, objbank, input, jalloc and sched; -O2 elsewhere) do not
  matter on a host either.
* **`char` signedness.** IDO's `char` is unsigned (measured: every character
  load in `string.c` is `lbu`; see `notes/SDK_REGION_MAP.md`). The game spells
  most bytes as `u8`/`s8`, but plain `char` appears in names and text, and
  name entry compares `sNameChars` against `0xA3`, so host builds must use
  `-funsigned-char` (or the compiler's equivalent).
* **Aliasing and overflow.** The code reads records through other records'
  types (the 130 view casts), and relies on wrapping arithmetic in places
  (hashes, timers): use `-fno-strict-aliasing -fwrapv`.
* **Inline assembly**: one, `__asm__("break 1")` (libsn.c:346), which goes
  with libsn.

**Classification**: (b). Almost entirely compiler flags, plus a defined
value at each unassigned read.

**Effort**: S for the flags; M for the unassigned-read values, each of
which needs a harness run.

## 9. The microcode

| program | role | port replacement |
|---|---|---|
| `rspboot` | loads each task's microcode | none: there are no tasks |
| `gspF3DEX_fifo` (F3DEX 1.21, FIFO output) | all 3D and RDP output | the renderer's F3DEX interpreter (libultraship: `GBI_UCODE=F3DEX_GBI`). The FIFO is irrelevant on a PC |
| `gspSprite2D` (2.0H, XBUS) | the backdrop task only (`gfxCloseTask(1, 0)`, main.c:1231) | three commands: add them to the renderer, or have the port's `backdropDraw` emit texture rectangles instead (the backdrop is a scaled, flipped sprite; `guSprite2DInit` builds the record it reads) |
| `aspMain` (libaudio's ABI, 16 commands) | executes the `Acmd` lists `alAudioFrame` writes | a C implementation of the 16 `A_*` commands (ADPCM decode, resample, envelope mixer, interleave, load/save buffer, ...), as the sm64 PC port did in its `src/pc/mixer.c` and Ship of Harkinian did after it. Then our `lib/libultra/src/libaudio` builds for the host, apart from the address fields of the command words: they are 32 bits, so the port's `abi.h` passes host pointers to the mixer instead |

**Effort**: M. Most of it is the audio mixer; the reference implementations
show it is a few hundred lines.

---

## The (a) items, ranked: apply these first

Each keeps `make verify` byte-identical. "Measured" means: run in a scratch
copy of this tree, `make objcheck` 185/185 (and `make verify` where noted),
then reverted. A deliberate change (C0) fails the same check.

| rank | item | sites | measurement | risk / note |
|---|---|---|---|---|
| 1 | Spell literal record sizes as `sizeof(T)` (jalloc, memZero, memcpy between records) | 107 | **all 107 at once: identical** | none seen. Not the script reads: those are file widths. **Applied 2026-12-11** (feat/port-fixes): all 107 |
| 2 | Retype the plain pointers held as integers: R1-R9 above (`gPalAnimTex`, `Actor.statMtx`, `TextEntry.font`, `SeqTrack.bank`, `SeqTrack.pendingWave`, `gDrawStatMtx`, `D_8028DA38` in three files, `loadLandscape`/`loadRecord`, `func_801AEB0C`'s frame count) | 9 slots, ~30 lines | **each: identical** | each changes a header, so run objcheck per slot. R7 also removes a three-way declaration conflict. **Applied 2026-12-11**: all nine, one commit each. R7 became `gScreenSprs.unk78` (the member at 0x8028DA38, as screen.c spells it), identical in all three files; `buildStatMtx` allocates `sizeof(Mtx)` |
| 3 | KSEG0 arithmetic through `OS_K0_TO_PHYSICAL` (subtraction form) | 12 | **all 12: identical (objcheck and verify)** | the public SDK macro has to be added to `lib/libultra/include/PR/os.h`. Our `os_internal.h` `K0_TO_PHYS` (a mask) compiles differently and must not be used. **Applied 2026-12-11**: `PR/os.h` (new) has it; all 12 sites |
| 4 | Call the SDK by its names, not `func_801C*`/`func_801D*`/`D_801F43D0`/`D_801F4790` | 20 names, 64 occurrences | **verify: identical** | objcheck's baseline keys relocations by name: refresh it in the same commit (2 objects). **Applied 2026-12-11**: all 20 (66 uses) through `notes/names/sdk.tsv`; rename.py collapses a hardcoded_syms.txt alias. The baseline refresh was the 17 SDK objects defining those addresses (symbol digests), not 2. `func_801C4030` -> `sqrtf` stays a jal with the files' declarations |
| 5 | **Applied** (feat/port-gbi): the macros in `PR/gbi.h`; the hand-built words and the four file-local macro copies respelled | 852 stores, 69 uses | **482 stores respelled, every function identical (objcheck)** | 370 left: the -O0 functions in main.c and objbank.c that step one function-level `Gfx *` (a macro's block-local pointer gets its own stack slot), and hudDrawStatus's bar |
| 6 | The remaining plain pointer candidates (`TexBank.data`, `ObjBank.data`, `meshDraw:sp48`, the `pclSpawn` parameters, `gameLoop#arg`, two locals) | 8 | **measured: 6 identical** | **Applied 2026-12-11**: TexBank.data, ObjBank.data (`void *`), both sp48 (`Texture *`), pclSpawn (`Spr *`, `Pcl *`), gameLoop (`void *`). Not applied: `nmeCopyMdlNode:i`, `releaseMeshNode:i` are loop indices (the scanner read `pp += i` as a conversion) |
| 7 | **Applied** (feat/port-gbi): raw opcodes -> macros or `G_` constants | 98 | 94 gone (macros, and `G_FILLRECT` in hudDrawStatus) | the 4 left are objbank.c's `GVTXW0` uses, whose local macro already spells `G_VTX` |
| 8 | Typed script readers over `landRead` | 340 | **applied 2026-12-11 (feat/port-script): 289 reads, identical (objcheck, verify, raw .o)** | 55 left, each with its reason in section 4: landLoad (above landRead), landOpCameo (raw offsets, rank 9), model names (bytes), 4 width mismatches, 4 raw offsets, 2 keys in other slots, 3 untyped union operands |
| 9 | Raw-offset accesses -> member accesses, where the member exists | 18 + 6 | **measured: none identical** | **Nothing applied 2026-12-11.** A member exists at 4 of the 24: landload.c's Buzzer `unk34[]`/`unk40[]` (landOpPlatAttach) and PlatSpin `angle` (landOpPlatSpin, twice); both index and pointer-plus spellings change func_80186420 / func_801877C0. No member exists at the rest: `gGfxFrame` is a `u8 *` into a padding-only GfxFrame (10), `Poly.v` is a flat `f32[21]` by ruling (6), dlRelocate walks bytes (3, a relocation view), sndBankInit's 2 are relocation adds |

Ranks 1-4, 6 and 9 were applied (or measured and left) on 2026-12-11 in
feat/port-fixes, ranks 5 and 7 in feat/port-gbi, rank 8 in feat/port-script, each byte-identical, and notes/port/ was regenerated
after them; the counts in the sections above are the inventory's, from
before. One new candidate came out of rank 3: with the framebuffer K0
conversion spelled through the macro, `gFramebuffers[]` has no integer
arithmetic left and portscan lists it as a pointer candidate. Measured and
applied 2026-12-12 (feat/warnings): `u16 *gFramebuffers[]`, with
`gFramebuffer0/1` as `u16[]` and GfxTask's framebuffer `u16 *`, byte-identical.

Deliberately not (a):
* the relocation views (`Obj`, `S1`);
* `Texture.pixels` and `palette`: the owner's ruling stands, and the port
  hides them behind its loader;
* the unassigned reads: their port values come from the harness;
* the `gMsgTimeUp` read: the matching source must keep the one-row table.

## The (b) work, by subsystem

| subsystem | what | effort |
|---|---|---|
| asset loaders | object banks (nodes, meshes, display lists rebuilt as native `Gfx`, vertices swapped, texture binding), texture banks, the landscape script readers (340 reads, 289 of them through the typed readers), songs, sound banks, demo records, the FLA2 header | L |
| renderer | the F3DEX command set above + 3 Sprite2D commands; `Gfx` with native pointers; the KSEG macro as the identity; the frame-buffer clear (G_SETCIMG/G_FILLRECT) as a clear | M with libultraship, L with our own |
| OS / scheduler | replace the five threads with one host loop: VI tick, a frame message every `gFrameInterval`, game update, graphics build, an audio frame every third VI, the controller read, one EEPROM command | M |
| audio | libaudio and the IDO driver built for the host, a C aspMain mixer, wave data from the ROM image, output at 22,050 Hz through the platform's audio | L |
| storage | the EEPROM image as a file; PI reads from a user-supplied ROM (as the matching build's asset pipeline already requires) | S |
| input | `osCont*` mapped to the platform's controllers; the pads record layout unchanged | S |
| debug | libsn dropped; `PCopen/PCwrite` to stdio for the demo recorder and screenshots | S |
| compiler | the flags of category 8; values for the unassigned reads; the `gMsgTimeUp` table | S-M |
| layout | raw offsets and record views over pointer-holding records (category 6) | S |

## Recommended architecture

**libultraship for the platform (renderer, window, input, audio output),
plus a thin Glover-specific layer of our own for everything libultra-shaped
that libultraship does not cover, and no recompilation.**

* **Why not recomp, or a recomp+source hybrid?**
  * Every function in the game is C and builds byte-identical. A recompiled
    ROM would be a second, opaque copy of code we already have.
  * Recompilation keeps the 32-bit address model, which is exactly what a
    native port gets rid of.
  * Its one strength, "playable on day one", is already covered: the demo
    harness runs the ROM itself as the reference.
  * N64ModernRuntime's ultramodern does support direct source ports, and its
    threads and message queues would keep sched.c as written. But its
    renderer path (RT64) is built around N64-style display lists in an
    RDRAM image, so a 64-bit source port would still have to keep the
    game's data in a 32-bit-addressable arena to use it.
  * It is also GPL-3.0, which would bind the port.
* **Why libultraship?**
  * Its renderer already speaks F3DEX 1.x (`F3DEX_GBI`), and its gbi.h
    carries native pointers in `Gfx`.
  * It is MIT-licensed.
  * It is what the comparable HarbourMasters ports use.
  * What it leaves to us is what is specific to Glover anyway: the audio
    pipeline, the asset loaders, the scheduler, the three Sprite2D commands.
* **Assets**: start with libultraship's "simple method". The port reads the
  user's ROM at startup (the matching build already insists the ROM is the
  user's own), and the port-layer loaders parse each file into native
  records. An archive exporter can come later if modding wants one; nothing
  in the game needs it.
* **Threads**: flatten them. The game's concurrency has the SDK sample's
  shape: the graphics thread one frame behind the game thread, audio on its
  own clock. A single loop that runs update -> build -> submit -> audio per
  frame reproduces the frame semantics (category 7). The "settled" states
  the harness compares are exactly the points between loop steps.

## Staged plan

0. **Now, in the matching tree.** No behaviour change, `make verify` at each
   step: the (a) items in rank order. Ranks 1-4 are measured and need only
   the owner's go; rank 5 needs a decision on the macro header.
1. **A port build skeleton behind a switch.** `make port` (or CMake), with
   the layer in `src/port/` and the game's sources unchanged:
   * headers that map the SDK API onto the layer;
   * stubs for every call of category 5;
   * the compiler flags of category 8.

   The first target is **32-bit little-endian** (`-m32`). Pointers stay 4
   bytes, so categories 1, 2 and 6 keep working unchanged and only
   endianness (category 4) is in the way. Milestone: boots to the first
   frame.
2. **Assets, endian-correct**: the loaders swap and parse (category 4 and
   the asset half of category 2); the FLA2 header; the script readers; the
   demo records. Milestone: the game state of `boot` and `demo-16` matches
   the ROM per game frame in the harness (no picture yet).
3. **Renderer**: libultraship's F3DEX path, Sprite2D for the backdrops, the
   sprite library built for the host. Milestone: recognisable screens; the
   harness still compares state, not pixels.
4. **Audio**: libaudio and the driver on the host, the aspMain mixer, wave
   data from the ROM image. Milestone: the sequencer state matches per
   frame, and the audio output is plausibly equal (see below).
5. **64-bit**: native pointers in every file record (the category 2
   parsers), the relocation functions replaced, `sizeof` everywhere (done in
   stage 0), the raw offsets fixed. x86-64 first, then ARM64 (the float ->
   unsigned sites and the `char` signedness of category 8).
6. **Polish**: the unassigned-read values settled from the harness, save
   files, widescreen and interpolation as separate opt-ins that are off
   when the harness runs.

## What the demo harness needs for non-matching builds

Today `make demotest` compares a ROM against the ROM: RAM classes by
address, at fixed VIs, at "settled" points. For a PC build it needs:

1. **Alignment by game frame, not by VI.**
   * Key every sample by `(mode, level, gModeFrames)`, plus a frame index
     since boot (the count of game-loop frame messages).
   * On the ROM side, record at each settled point (the game thread blocked
     on `gGameMesgQ`, as now) instead of every 4 VIs.
   * The PC build emits the same record at the end of each loop iteration.

   DEMOTEST.md already names this as the next step.
2. **Comparison by field, not by byte.** Layouts differ: 8-byte pointers,
   native byte order.
   * Generate a field schema for the tracked records from the headers
     (inventory.py already computes the N64 layout of every record).
   * The PC build serialises its records into that N64 layout, big-endian,
     with every pointer replaced by a stable identity: which tracked object
     or which Jalloc block by name, and the offset in it.
   * The harness hashes both sides the same way.
   * Floats compare bit-exact first, with an opt-in ULP tolerance for the
     libm and ARM cases.
3. **Inputs by game frame.** The recorded demos are already keyed by
   `gModeFrames` (`padReadDemo`), so they replay natively. The scripted
   streams (`inputs/*.txt`) are keyed by VI: convert them to game frames
   once, from a ROM run.
4. **The heap by block name.** The PC heap moves, and grows with the
   pointer size: compare Jalloc blocks by tag and order. DEMOTEST.md already
   lists this as unwritten.
5. **Audio, in two layers.**
   * The sequencer's state (`gSndTracks`, the request ring, the volumes) as
     tracked records per game frame. These must match exactly.
   * The output stream: hash the ROM's audio from the libretro core's audio
     callback per audio frame, and compare the PC mixer's output per frame
     with a tolerance. Sample-exact equality needs an aspMain
     implementation bit-exact to the RSP's: aim for it, but do not gate on
     it at first.
6. **Screens** are not comparable pixel for pixel across renderers. Keep
   them as artefacts of a failure (both images side by side) rather than a
   pass/fail criterion, or use a perceptual threshold.
7. **Lag.** On the ROM side, record per game frame how many VIs it took. A
   PC run that never lags may still diverge where game logic reads a
   drawn-frame counter (`gGfxFrameCount` in `jalloc`, `gUpdatedSinceDraw`).
   The first-divergence report should print both.
8. **Values for the unassigned reads.** Run the ROM through the harness with
   a watch on each site (the harness can read the source slot of the
   register at the VI), to learn what the original produced in each demo,
   and give the port that value.

## For the owner's decision

**Decided 2026-12-11** (recorded in `HANDOFF.md`): 1 yes; 2 the SDK's
macros go in `PR/gbi.h` itself, not a project header; 3 stands; 4
libultraship plus our own layer; 5 read the user's ROM; 6 always keep the
ROM's behaviour, with no fix option; 7 still open.

1. **Apply the measured (a) items to the matching tree?** Ranks 1-4: 107
   `sizeof` spellings; nine retypes; the KSEG macro, which adds the SDK's
   public `OS_K0_TO_PHYSICAL` to `PR/os.h`; SDK names for 20 address-named
   symbols, with an objcheck baseline refresh. Each is byte-identical as
   measured.
2. **A project gbi macro header** (rank 5; decided and applied). `PR/gbi.h` says it is minimal on
   purpose, because the macros leave no trace in the ROM. A separate header
   of macros written from the word layouts would not claim to be recovered.
   It would make 852 word stores readable, and it is the main enabler for
   the renderer side of a port.
3. **`Texture.pixels`/`palette`.** The 2026-12-09 ruling keeps them `s32`.
   The port does not need it revisited, because its loader produces native
   records. If the forty casts are ever written as pointer code, the
   ruling's condition is the test.
4. **Architecture and licence**: libultraship (MIT) plus our own layer, as
   recommended, against N64ModernRuntime (GPL-3.0) or a renderer of our own.
5. **Assets at run time**: read the user's ROM (consistent with the
   matching build's policy), or an archive format.
6. **Faithful bugs in the port**: keep the ROM's behaviour at the
   unassigned reads and the `gMsgTimeUp` read (with values measured by the
   harness), or fix them behind an option.
7. **Pinning the emulator** for the harness (DEMOTEST.md's open question)
   matters more once a second build is compared against stored references.

# notes/

What the source comments, the tools and the docs point at. The design of
the game is in `docs/`; how to work on the tree is `HANDOFF.md`. Notes
written before 2026-12-10 name the game's files `code_XXXXXXXX` (their first
address); `FILES.md` maps them to today's names. The matching era's working
material (attempt reports, workspaces, patches, superseded drafts) was
deleted on 2026-12-12 and is in git history; what is still worth reading of
it is in `history/` (its README indexes it).

## Conventions and references

| file | what it is |
|---|---|
| `NAMING.md` | the naming convention: evidence for every name, recorded in `names/` |
| `names/*.tsv`, `names/OWNERS.md` | every name given with its evidence (read by `tools/rename.py`, `symcheck.py`, `objcheck.py`, the demotest); the owner subsystem of each file (`tools/owners.py`) |
| `CALL_TREE.md` | the program from boot down: threads, game loop, modes, frame order, subsystems |
| `subsystems/*.md` | per-subsystem evidence behind the names (flags, states, event bytes, layouts); cited by `include/` and `docs/` |
| `FILES.md` | old `code_XXXXXXXX` name -> today's file, with the evidence for each name (generated from `tools/refactor/files.tsv`) |
| `MAGIC.md`, `magic/` | the magic-number worklist; `magic/` is `tools/magic.py`'s output |
| `PORT.md`, `port/` | inventory for the native PC port; `port/` is `tools/portscan.py`'s output |
| `PC_PORT_PLAN.md` | native x64 PC port plan and status (2026-12-16), including the five-page Enhancements menu (display/camera/controls/audio/system), live rebinding, widescreen corner HUD, MSAA/CRT and save recovery; see [launch instructions](../port/README.md), [display-rate interpolation](../port/README.md#display-rate-interpolation) and [enhancements](../port/README.md#enhancements-menu) |
| `LIBRARIES.md` | the libraries as separate builds: the evidence for the grouping, layout, member names |
| `SDK_REFERENCES.md` | the public SDK decompilations: how they may be used (an oracle, never copied) and what they say about Glover's SDK version |
| `MICROCODE.md` | the four RSP programs, built from armips source (`lib/ucode/`) |
| `IDO_AUDIO.md` | why the three audio-driver objects are IDO's, and how they are built |
| `DEMOTEST.md` | `make demotest`: design and the evidence that it is deterministic and catches changes |
| `REFACTOR_PLAN.md` | refactor step 1 (file names, module headers): the plan, the measurements, the platCarry exception |
| `BLANKET_REVISIT.md` | the measurements behind the 2026-12-09 rulings on what landed on the blanket instruction |

## Evidence the source cites

| file | what it is |
|---|---|
| `matching/<file>.md` | one per source file: how it was matched, the measurements behind its spellings (moved out of the source comments in refactor step 2) |
| `TU_MAP.md` | the `$Revision:` runs and the object boundaries they give (read with LINKER_FILL.md's correction about the 12 bytes) |
| `MAIN_CARVE.md`, `MAIN1D_CARVE.md`, `MAIN1F_CARVE.md`, `REMAINDER_CARVE.md` | how each uncarved blob was cut into objects: the oracles and the arithmetic |
| `FUNCTION_REGIONS.md` | every region of the ROM that is not C and what it is (read by `tools/progress.py`'s categories) |
| `SDK_REGION_MAP.md` | the identification of every object in the SDK region |
| `LINKER_FILL.md` | what lies between objects (alignment fill, linker debris) and how the build makes it |
| `BSS_ALIGNMENT.md` | how `.bss` is aligned for globals and statics (the Makefile's COMM_IN_ORDER) |
| `STITCH_FREE.md` | the recipe for a file that defines its own globals, and its limits |
| `stitchfree/` | its tools (`xref.py`: every relocation of a build; the shift test, `shift_*.sh` + `shiftcheck.py`) and each shift test's result |
| `data/<file>.md` | per object: the extents of its `.data`/`.bss` and the evidence for each boundary (`frontend.md` covers menu, slotsel, title and records) |
| `DATA_HIGH_EXTENTS.md` | the same for the objects at and above 0x8014F400 |
| `LOW_DATA_TABLES.md`, `LOWER_DATA_SEAMS.md` | the bottom of `.data`: the three text-less objects, and the debris seams between objects |
| `SDK_DATA.md` | the SDK objects' data: who owns what |
| `fixup_asm/` | the ROM scans and probes that justify `tools/fixup_asm.py`'s assembler rules (each rule's comment names its script) |
| `assets_build/` | the asset region built from files: decisions, and the shift test that every reference follows its file |

## Tools that live here

`reconcile/` is the declaration-reconciling toolset, still in use:
`objcheck.py` (behind `make objcheck`, with `objcheck.baseline`), `var.py
check` (the `.bss` declaration rule), `inventory.py` (imported by
`tools/magic.py` and `tools/portscan.py`), `retype.py` (member renames in
`tools/rename.py`), `proto.py`, `unify.py`, ...; `reconcile/README.md` lists
them, and `reconcile/EXCEPTIONS.md` is every declaration kept local and why.
`tools/romview.py` saves candidates under `notes/romview/` (created on the
first save).

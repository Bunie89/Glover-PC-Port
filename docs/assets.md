# Assets

Everything from ROM offset 0x0F6680 to the end of the 8 MB cartridge,
7.4 MB of it, is the **asset region**: textures, models, level scripts,
sounds, songs and recorded demos. It is data, not code, and the build packs
it from files you extract once from your own ROM.

The asset tools have their own documentation, which this page does not
repeat: [`../tools/gloverassets/README.md`](../tools/gloverassets/README.md)
(commands, what you get, packing, formats in brief) and the module
docstrings in [`../tools/gloverassets/gloverassets/`](../tools/gloverassets/gloverassets/)
(`fla2.py`, `texture.py`, `model.py`, `audio.py`, `names.py`, `catalog.py`).
The project README's sections "The asset region is built from files" and
"Editing assets" ([`../DECOMPILATION.md`](../DECOMPILATION.md)) describe the build
side.

This page explains how the **game** finds and uses those files.

## How the code finds an asset

There is no file table in the ROM. Every asset is reached through an
address compiled into the code, a symbol `D_B0xxxxxx` (0xB0000000, the PI
address of the cartridge, plus the ROM offset). The symbols are declared in
[`../include/assets.h`](../include/assets.h), and the asset packer defines
them (`build/assets_syms.ld`). That is why a file can grow: the packer moves
the files behind it and the code is relinked against their new addresses.

The loaders choose the file with a `switch`:

| loader | file | what it selects |
|---|---|---|
| `objBankLoad(n)` | [objbank.c](../src/game/objbank.c) | an object bank by number. The case labels print the bank's name ("SYSTEM", "GENERIC", "HUB_PART1", "ATLANTIS_SHARED", ...) |
| `texBankLoad(n)` | [texbank.c](../src/game/texbank.c) | a texture bank by number |
| `loadLandscape(level)` | [objbank.c](../src/game/objbank.c) | walks the landscape block: records stored back to back, each behind a 4-byte size that counts itself; record n is level n |
| `loadRecord(level)` | [objbank.c](../src/game/objbank.c) | the recorded pad input for a level's demo ("RecKey") |
| `musicPlay(song)` | [sound.c](../src/game/sound.c) | a song by number, 1..60 |
| `audioInit` | [audioinit.c](../src/game/audioinit.c) | the music and sound-effect wave banks and sample tables |

All but the audio loaders read through `DMAMemory`
([jalloc.c](../src/game/jalloc.c)), which decompresses files that begin with
"FLA2" ([architecture.md](architecture.md#memory-the-jalloc-heap)). FLA2 is
an LZSS variant that `lzssDecode` ([lzss.c](../src/game/lzss.c)) unpacks.
Only the decompressor is in the ROM. The asset tools contain a compressor
that reproduces all 76 compressed files exactly.

Inside the banks, objects and textures are found by the **CRC-32 of their
file name** (`crcString("exitpost.ndo")`, [crc.c](../src/game/crc.c)), the
same CRC that guards the save file. The asset tools recover names by hashing
every string in the ROM, which covers 179 of the ids. The rest are known
only by id.

## What is in the region

From the gloverassets README (counts are those of the USA ROM):

| `assets_dump/rom_files/` | count | the game's use |
|---|---|---|
| `texbanks/*.bin` | 20 | texture banks, FLA2-compressed in the ROM ([rendering.md](rendering.md#banks)) |
| `objbanks/*.bin` | 56 | object banks: model node trees, meshes, F3DEX display lists ([rendering.md](rendering.md#models)) |
| `landscapes/*.lnd` | 48 | one level script per entry of `gLevels` ([world.md](world.md#level-loading)) |
| `audio/{music,sfx}.ptr`, `.wbk` | 2 + 2 | the sample tables and VADPCM wave data ([audio.md](audio.md)) |
| `songs/song_NN.bin` | 60 | songs in the sequencer's own format ([audio.md](audio.md#the-event-stream)) |
| `reckeys/NN.bin` | 44 | recorded demo input: (frame, buttons) pairs ending with frame -1 ([player.md](player.md#input)) |
| `misc/debris_0F6680.bin` | 1 | bytes the original linker left at the head of the region |

The sound effects themselves are not in the region: their event streams are
code-side data in [sfxdata.c](../src/game/sfxdata.c), and only their samples
are in the `sfx` wave bank.

## Editing and rebuilding

In short (the full procedure is in [`../DECOMPILATION.md`](../DECOMPILATION.md), "Editing
assets"):

1. Build once so `assets_dump/` exists. Run `make assets-views` for PNG, OBJ
   and WAV previews (`assets_dump/index.html`, `viewer.html`).
2. Edit files under `assets_dump/rom_files/`. The views are derived and
   editing them changes nothing.
3. `make`. The pack recompresses what changed, moves the files behind any
   file that grew, relinks the code and fixes the header checksum.
   `build/glover.z64` is your modified ROM. `make verify` will now report a
   mismatch, as it should.

To go back, re-extract with `make assets-extract ASSETS_FORCE=1`. That
overwrites `rom_files/`, so keep copies of your edits.

**Formats you will need for modding:**

- Level scripts: the opcode reference is
  [world.md](world.md#the-opcodes). The extracted `.lnd` files are the raw
  records (with their size word) and no converter exists yet. The format is
  big-endian, a 4-byte word, the file name, opcodes and operands, and
  0x7D00 at the end.
- Enemy programs are inside the level scripts (opcodes 0x83, 0x9A..0x9C):
  [enemies.md](enemies.md#the-programs).
- Songs and sound effects: [audio.md](audio.md#the-event-stream).
- Textures and models: the docstrings of `texture.py` and `model.py`.

Never commit anything under `assets_dump/` or `boot_dump/`. It is derived
from the copyrighted ROM ([`../DECOMPILATION.md`](../DECOMPILATION.md), "The ROM is not
part of this repository").

## Open questions

- No editor or converter exists for landscapes, songs or reckeys. They are
  extracted and repack exactly, but only as raw bytes.
- 1682 textures and 2090 objects are known, but only 179 file names were
  recovered.
- The tables carry no sample rate, so the WAV previews all use 22050 Hz (the
  rate `audioInit` gives the synthesizer) and some play at the wrong pitch.

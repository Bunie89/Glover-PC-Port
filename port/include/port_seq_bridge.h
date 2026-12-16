#ifndef PORT_SEQ_BRIDGE_H
#define PORT_SEQ_BRIDGE_H

/*
 * Native layouts shared between the host-compiled IDO audio driver
 * (lib/audiodrv/src/sequencer.c) and the port's audio asset bridge.
 *
 * The N64 version relocates the raw pointer tables in place; the port builds
 * native records once from the parsed ROM banks, so both sides must agree on
 * the exact native field layout.  The matching build does not include this
 * header (it keeps sequencer.c's original byte-oriented records).
 */

#include "common.h"
#include "PR/libaudio.h"

struct SeqSong {
    s32 numTracks;
    u8 **tracks;
    u8 **volStreams;
    u8 **bendStreams;
    u8 *envelopes;
    s32 *drumMaps;
    const u8 *songBase;      /* original song bytes (for drum-map offsets) */
};
typedef struct SeqSong PortSeqSong;

struct SeqBank {
    u8 pad00[0x10];
    u32 flags;
    u8 pad14[0x20 - 0x14];
    s32 numWaves;
    u8 *keys;
    f32 *tunes;
    ALWaveTable **waves;
};
typedef struct SeqBank PortSeqBank;

#endif /* PORT_SEQ_BRIDGE_H */

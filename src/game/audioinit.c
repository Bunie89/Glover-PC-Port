/*
 * audioinit.c: starts the audio. audioInit loads the music bank and the sound
 * bank from the ROM, fills the sequencer's configuration (AudioConfig) and
 * hands it to sndInit, then gives the sequencer the music bank. romRead is a
 * blocking cartridge read.
 *
 * Matching notes (the carve, the seams, the assembler level):
 * notes/matching/audioinit.md.
 */
/* sndInit is declared below with this file's view of its argument. */
#define LOCAL_PROTOTYPE_sndInit
#include "common.h"
#include "types.h"
#include "PR/os_message.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "audioinit.h"
#include "draw.h"
#include "jalloc.h"
#include "landload.h"
#include "maths.h"
#include "objbank.h"
#include "platform.h"
#include "screen.h"
#include "sequencer.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"
#ifdef GLOVER_PORT
#include "port_audio.h"
#endif

#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* The 0x18-byte I/O message osPiStartDma takes. The size is proved by the
 * frame: the outgoing-argument area ends at $sp+0x20, the block lives at
 * $sp+0x20, and the OSMesg that follows it is at $sp+0x38. The member names
 * and offsets inside it are the SDK's, not something this ROM shows -- the
 * function only ever passes the block's address. */
typedef struct {
    /* 0x00 */ u32    type;
    /* 0x04 */ u32    pri;
    /* 0x08 */ OSMesg retQueue;
    /* 0x0C */ void  *dramAddr;
    /* 0x10 */ u32    devAddr;
    /* 0x14 */ u32    size;
} IoMesg; /* 0x18 */

extern void osInvalDCache(void *vaddr, s32 nbytes);
extern s32 osPiStartDma(IoMesg *mb, s32 pri, s32 dir, u32 devAddr, void *vAddr, u32 nbytes, void *mq);

/* The sequencer's configuration, sndInit's SndConfig (lib/audiodrv/src/sequencer.c).
 * numMesgs and unk2C are not written here: 0 gives the request ring its
 * minimum length. */
typedef struct {
    /* 0x00 */ s32   flags;
    /* 0x04 */ s32   numTracks;
    /* 0x08 */ void *sched;
    /* 0x0C */ s32   pri;
    /* 0x10 */ u8   *heap;
    /* 0x14 */ s32   heapSize;
    /* 0x18 */ u8   *bank;
    /* 0x1C */ u8   *bankBase;
    /* 0x20 */ void *sounds;
    /* 0x24 */ void *soundPrios;
    /* 0x28 */ s32   numMesgs;
    /* 0x2C */ s32   unk2C;
    /* 0x30 */ s32   maxUpdates;
    /* 0x34 */ s32   outputRate;
    /* 0x38 */ s32   maxACMDSize;
    /* 0x3C */ s32   framesPerField;
    /* 0x40 */ s32   numDMABuffers;
    /* 0x44 */ s32   dmaBufferLength;
} AudioConfig; /* 0x48 */

extern u8 gAudioBankData[];
#ifndef GLOVER_PORT
extern u8 D_B04D58A0[], D_B0607280[];
/* Second names for 0xB04DA9A0 and 0xB04E3EE0 (owner ruling 2026-12-01;
 * notes/matching/audioinit.md). */
extern u8 _B04D58A0SegmentRomEnd[], _B04E3EE0SegmentRomStart[];
#endif
extern u8 gAudioThreadPri;
extern u8 gSched[];
extern u8 gAudioHeap[];
/* The sound effects' stream table and per-effect values: src/game/sfxdata.c,
 * the text-less object above this one in .data. */
extern u8 *gSfxStreams[];
extern s32 gSfxPrios[];

/* What sndInit returns: the bytes of the audio heap it used. */
static s32 gAudioHeapUsed = 0;

/* static: alone in this object's .bss, so on its 16-byte start under
 * either alignment rule (notes/BSS_ALIGNMENT.md; symcheck: same address). */
static AudioConfig gAudioConfig;
/* PROTOTYPE EXCEPTION: this file's view of sndInit's argument, AudioConfig,
 * not sequencer.c's SndConfig (owner ruling 2026-12-10: no casts to unify
 * the two views); lib/audiodrv/include/sequencer.h's prototype is kept out by
 * LOCAL_PROTOTYPE_sndInit. */
extern s32 sndInit(AudioConfig *config);

void audioInit(void) {
#ifdef GLOVER_PORT
    portAudioRuntimeInit();
#else
    gMusicBank.bank = gAudioBankData;
    DMAMemory(gMusicBank.bank, D_B04D58A0, _B04D58A0SegmentRomEnd);
    gSfxBank = (u8 *)gMusicBank.bank - (D_B04D58A0 - _B04D58A0SegmentRomEnd);
    DMAMemory(gSfxBank, D_B04DA9A0, D_B04E3EE0);
    gAudioConfig.flags = 0;
    gAudioConfig.numTracks = 24;
    gAudioConfig.sched = gSched;
    gAudioConfig.pri = gAudioThreadPri;
    gAudioConfig.heap = gAudioHeap;
    gAudioConfig.heapSize = 300000;
    gAudioConfig.bank = gSfxBank;
    gAudioConfig.bankBase = D_B0607280;
    gAudioConfig.sounds = gSfxStreams;
    gAudioConfig.soundPrios = gSfxPrios;
    gAudioConfig.outputRate = 22050;
    gAudioConfig.maxUpdates = 0x400;
    gAudioConfig.maxACMDSize = 0x2000;
    gAudioConfig.framesPerField = 3;
    gAudioConfig.numDMABuffers = 40;
    gAudioConfig.dmaBufferLength = 0x600;
    gAudioHeapUsed = sndInit(&gAudioConfig);
    sndLoadBank(gMusicBank.bank, _B04E3EE0SegmentRomStart);
#endif
}

/* Blocking cartridge read, split into 0x4000-byte transfers. */
void romRead(u32 devAddr, void *vAddr, s32 len) {
    IoMesg mb;
    OSMesg msg;
    s32 chunk;

    while (len != 0) {
        if (len > 0x4000) {
            chunk = 0x4000;
        } else {
            chunk = len;
        }
        osInvalDCache(vAddr, chunk);
        osPiStartDma(&mb, 0, 0, devAddr, vAddr, chunk, &gDmaMesgQ);
        osRecvMesg(&gDmaMesgQ, &msg, OS_MESG_BLOCK);
        devAddr += chunk;
        len -= chunk;
        vAddr = (u8 *)vAddr + chunk;
    }
}

/*
 * savegame.c: the EEPROM save. Every save operation is a command byte
 * (SAVE_CMD_*, savegame.h) pushed onto a six-deep queue; controllerThread
 * (main.c) runs the front command between controller reads with the eep*
 * transfer it names. A checksum per block, and saveRepair restores the
 * backup of a block whose checksum fails.
 *
 * Records: SaveSlot (gSaveSlots: six saved, the seventh for unsaved play),
 * HiScore (gHiScores); the best times are bytes (gBestTimes).
 * Entry points: saveProbe, the save and eep functions, saveRecordSlot, saveRepair.
 * The object's extent and evidence: notes/matching/savegame.md.
 */
#include "common.h"
#include "types.h"
#include "PR/os_cont.h"
#include "PR/os_time.h"
#include "actor.h"
#include "anim.h"
#include "bullet.h"
#include "crc.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "landload.h"
#include "light.h"
#include "maths.h"
#include "menu.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "records.h"
#include "savegame.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"

/* EEPROM blocks (8 bytes each) where each part of the save starts. */
#define EEP_BLOCK_SIGNATURE 0
#define EEP_BLOCK_SCORES    1
#define EEP_BLOCK_TIMES     7
#define EEP_BLOCK_SLOTS     0x1F
#define EEP_BLOCK_CHECKSUMS 0x34

#define SAVE_SLOTS          6    /* saved slots; gSaveSlots[6] is never saved */
#define SAVE_SCORES_SIZE    0x30 /* six HiScores */
#define SAVE_TIMES_SIZE     0xC0
#define SAVE_SLOTS_SIZE     0xA8 /* six SaveSlots */
#define SAVE_CHECKSUMS_SIZE 0x20
#define SAVE_QUEUE_DEPTH    6

#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* .data, in the ROM's order (notes/data/savegame.md). */

/* osEepromProbe's result: every EEPROM access is guarded by it. */
static s16 sEepromPresent = 0;

/* The saved blocks, their backups, and their checksums:
 *   gHiScores   SAVE_SCORES_SIZE, sSaveChecksums[6], backup gHiScoresDefault
 *   gBestTimes  SAVE_TIMES_SIZE,  sSaveChecksums[7], backup gBestTimesDefault
 *   gSaveSlots  SAVE_SLOTS_SIZE,  sSaveChecksums[0..5], default sSaveSlotDefault */
extern LevelBest gBestTimes[];

HiScore gHiScores[6] = {
    { 500000, "STE" }, { 400000, "WUK" }, { 300000, "JIM" },
    { 200000, "KEV" }, { 100000, "MAT" }, { 50000, "DIB" },
};
HiScore gHiScoresDefault[6] = {
    { 500000, "STE" }, { 400000, "WUK" }, { 300000, "JIM" },
    { 200000, "KEV" }, { 100000, "MAT" }, { 50000, "DIB" },
};
SaveSlot gSaveSlots[7] = {
    { 13, 0, 0, { 0 }, 0, 0, 0, 0, 1 }, { 13, 0, 0, { 0 }, 0, 0, 0, 0, 1 },
    { 13, 0, 0, { 0 }, 0, 0, 0, 0, 1 }, { 13, 0, 0, { 0 }, 0, 0, 0, 0, 1 },
    { 13, 0, 0, { 0 }, 0, 0, 0, 0, 1 }, { 13, 0, 0, { 0 }, 0, 0, 0, 0, 1 },
    { 13, 0, 0, { 0 }, 0, 0, 0, 0, 1 },
};
static SaveSlot sSaveSlotDefault = { 13, 0, 0, { 0 }, 0, 0, 0, 0, 1 };

/* Which slot is in play. */
s16 gSaveSlotIndex = 0;
/* Two unreferenced bytes the layout requires: notes/matching/savegame.md. */
static s16 D_801EAB26 = 0;

/* The number of commands queued in gSaveQueue. */
static u8 sSaveQueueCount = 0;
/* Set by eepCheckSignature when the EEPROM's four-byte signature matches. */
u8 gSaveSigned = 0;

/* The signature in the EEPROM's first block. */
u8 *gSaveSignature = "GVR8";

/* .bss, in the ROM's order, which is the order savegame.h declares them in.
 * The player's three initials, which saveRecordSlot copies into the slot. */
u8 gInitials[3];
/* The command queue, six deep (declared eight: notes/matching/savegame.md). */
u8 gSaveQueue[8];
/* The eight checksums, one EEPROM transfer: [0..5] the slots, [6] the high
 * scores, [7] the best times. */
static s32 sSaveChecksums[8];

extern s32 sprintf(char *s, const char *fmt, ...);
extern void *memcpy(void *dst, const void *src, u32 n);

static void saveQueuePush(s16 cmd);
#ifdef GLOVER_PORT
static void portSaveDrain(void);
#endif

/* Push one command byte onto the queue. */
static void saveQueuePush(s16 cmd) {
    gSaveQueue[sSaveQueueCount++] = cmd;
}

/* Pop the front command, shuffling the rest down. */
void saveQueuePop(void) {
    s16 i;

    for (i = 0; i < SAVE_QUEUE_DEPTH - 1; i++) {
        gSaveQueue[i] = gSaveQueue[i + 1];
    }
    gSaveQueue[i] = 0;
    sSaveQueueCount--;
}

#ifdef GLOVER_PORT
/* The port has no controller thread; run queued EEPROM commands inline. */
static void portSaveDrain(void) {
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
        switch (gSaveQueue[0]) {
        case SAVE_CMD_WRITE_SCORES:
            eepWriteScores();
            break;
        case SAVE_CMD_READ_SCORES:
            eepReadScores();
            break;
        case SAVE_CMD_WRITE_TIMES:
            eepWriteTimes();
            break;
        case SAVE_CMD_READ_TIMES:
            eepReadTimes();
            break;
        case SAVE_CMD_WRITE_SLOTS:
            eepWriteSlots();
            break;
        case SAVE_CMD_READ_SLOTS:
            eepReadSlots();
            break;
        case SAVE_CMD_CHECK_SIGNATURE:
            eepCheckSignature();
            break;
        case SAVE_CMD_WRITE_SIGNATURE:
            eepWriteSignature();
            break;
        case SAVE_CMD_WRITE_CHECKSUMS:
            eepWriteChecksums();
            break;
        case SAVE_CMD_READ_CHECKSUMS:
            eepReadChecksums();
            break;
        default:
            break;
        }
        saveQueuePop();
    }
}
#endif

void saveProbe(void) {
    sEepromPresent = osEepromProbe(&gSiMesgQ);
    saveQueuePush(SAVE_CMD_CHECK_SIGNATURE);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

/* Empty the queue. */
void saveQueueClear(void) {
    u8 i;

    sSaveQueueCount = 0;
    for (i = 0; i < SAVE_QUEUE_DEPTH; i++) {
        gSaveQueue[i] = 0;
    }
}

/* One request per command, each blocking until the queue drains. */
void saveLoadScores(void) {
    saveQueuePush(SAVE_CMD_READ_SCORES);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

void saveStoreScores(void) {
    saveQueuePush(SAVE_CMD_WRITE_SCORES);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

void saveLoadTimes(void) {
    saveQueuePush(SAVE_CMD_READ_TIMES);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

void saveStoreTimes(void) {
    saveQueuePush(SAVE_CMD_WRITE_TIMES);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

void saveLoadSlots(void) {
    saveQueuePush(SAVE_CMD_READ_SLOTS);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

void saveStoreSlots(void) {
    saveQueuePush(SAVE_CMD_WRITE_SLOTS);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

void saveStoreSignature(void) {
    saveQueuePush(SAVE_CMD_WRITE_SIGNATURE);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

void saveLoadChecksums(void) {
    saveQueuePush(SAVE_CMD_READ_CHECKSUMS);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

void saveStoreChecksums(void) {
    saveQueuePush(SAVE_CMD_WRITE_CHECKSUMS);
#ifdef GLOVER_PORT
    portSaveDrain();
#else
    while (gSaveQueue[0] != SAVE_CMD_NONE) {
    }
#endif
}

/* Spin for 20000 microseconds. The argument is not read: notes/matching/savegame.md. */
#ifdef GLOVER_PORT
/* The host EEPROM service is synchronous and timing has no gameplay effect. */
void eepDelay(s16 arg0) {
    (void)arg0;
}
#else
void eepDelay(s16 arg0) {
    u64 now;
    u64 start;

    start = now = (osGetTime() * 1000000) / osClockRate;
    while (now - start < 20000) {
        now = (osGetTime() * 1000000) / osClockRate;
    }
}
#endif

/* The block transfers. In the first pair the settling delay is outside the
 * guard, in the rest inside it, as in the ROM: notes/matching/savegame.md. */
void eepWriteScores(void) {
    s16 ret;

    if (sEepromPresent != 0) {
        ret = osEepromLongWrite(&gSiMesgQ, EEP_BLOCK_SCORES, (u8 *)gHiScores, SAVE_SCORES_SIZE);
    }
    eepDelay(0x2710);
}

void eepReadScores(void) {
    s16 ret;

    if (sEepromPresent != 0) {
        ret = osEepromLongRead(&gSiMesgQ, EEP_BLOCK_SCORES, (u8 *)gHiScores, SAVE_SCORES_SIZE);
    }
    eepDelay(0x2710);
}

void eepWriteTimes(void) {
    s16 ret;

    if (sEepromPresent != 0) {
        ret = osEepromLongWrite(&gSiMesgQ, EEP_BLOCK_TIMES, (u8 *)gBestTimes, SAVE_TIMES_SIZE);
        eepDelay(0x2710);
    }
}

void eepReadTimes(void) {
    s16 ret;

    if (sEepromPresent != 0) {
        ret = osEepromLongRead(&gSiMesgQ, EEP_BLOCK_TIMES, (u8 *)gBestTimes, SAVE_TIMES_SIZE);
        eepDelay(0x2710);
    }
}

void eepWriteSlots(void) {
    s16 ret;

    if (sEepromPresent != 0) {
        ret = osEepromLongWrite(&gSiMesgQ, EEP_BLOCK_SLOTS, (u8 *)gSaveSlots, SAVE_SLOTS_SIZE);
        eepDelay(0x2710);
    }
}

void eepReadSlots(void) {
    s16 ret;

    if (sEepromPresent != 0) {
        ret = osEepromLongRead(&gSiMesgQ, EEP_BLOCK_SLOTS, (u8 *)gSaveSlots, SAVE_SLOTS_SIZE);
        eepDelay(0x2710);
    }
}

/* Is this cartridge's EEPROM ours? Compare the first four bytes against the
 * first four of the signature string. */
void eepCheckSignature(void) {
    u8 buf[8];
    s16 ret;

    if (sEepromPresent != 0) {
        ret = osEepromLongRead(&gSiMesgQ, EEP_BLOCK_SIGNATURE, buf, 8);
        eepDelay(0x2710);
        if (buf[0] == gSaveSignature[0] && buf[1] == gSaveSignature[1] &&
            buf[2] == gSaveSignature[2] && buf[3] == gSaveSignature[3]) {
            gSaveSigned = 1;
        } else {
            gSaveSigned = 0;
        }
    }
}

/* Stamp the signature into the EEPROM. */
void eepWriteSignature(void) {
    s16 ret;
    u8 buf[8];

    sprintf(buf, gSaveSignature);
    if (sEepromPresent != 0) {
        ret = osEepromLongWrite(&gSiMesgQ, EEP_BLOCK_SIGNATURE, buf, 8);
        eepDelay(0x2710);
    }
}

/* Recompute every checksum and write the checksum block out. */
void eepWriteChecksums(void) {
    s16 ret;
    s32 i;

    sSaveChecksums[6] = crcBuffer((u8 *)gHiScores, SAVE_SCORES_SIZE);
    sSaveChecksums[7] = crcBuffer((u8 *)gBestTimes, SAVE_TIMES_SIZE);
    for (i = 0; i < SAVE_SLOTS; i++) {
        sSaveChecksums[i] = crcBuffer((u8 *)&gSaveSlots[i], 0x1C);
    }
    if (sEepromPresent != 0) {
        ret = osEepromLongWrite(&gSiMesgQ, EEP_BLOCK_CHECKSUMS, (u8 *)sSaveChecksums, SAVE_CHECKSUMS_SIZE);
        eepDelay(0x2710);
    }
}

void eepReadChecksums(void) {
    s16 ret;

    if (sEepromPresent != 0) {
        ret = osEepromLongRead(&gSiMesgQ, EEP_BLOCK_CHECKSUMS, (u8 *)sSaveChecksums, SAVE_CHECKSUMS_SIZE);
        eepDelay(0x2710);
    }
}

/* Two stubs that take an argument and discard it. */
static void func_80133558(s16 arg0) {
}

static void func_80133580(s16 arg0) {
}

/* Record the current run into the slot gSaveSlotIndex selects. */
void saveRecordSlot(u8 arg0) {
    gSaveSlots[gSaveSlotIndex].name[0] = gInitials[0];
    gSaveSlots[gSaveSlotIndex].name[1] = gInitials[1];
    gSaveSlots[gSaveSlotIndex].name[2] = gInitials[2];
    gSaveSlots[gSaveSlotIndex].score = gPlayerStats[PSTAT_SCORE] + gPlayerStats[PSTAT_GARIBS] * 10;
    /* `lbu %lo(gPlayerStats+0xB)`: the low byte of [2], the u8 store narrowing
     * the word read (this file had the byte as a global, D_80290193). */
    gSaveSlots[gSaveSlotIndex].lives = gPlayerStats[PSTAT_LIVES];
    saveStoreSlots();
    saveStoreChecksums();
}

/* Verify every checksum and restore the backup of anything that fails; the
 * best times as six separate row copies, as in the ROM. */
void saveRepair(void) {
    s32 i;
    s32 sum;

    for (i = 0; i < SAVE_SLOTS; i++) {
        sum = crcBuffer((u8 *)&gSaveSlots[i], 0x1C);
        if (sum != sSaveChecksums[i]) {
            memcpy(&gSaveSlots[i], &sSaveSlotDefault, sizeof(SaveSlot));
        }
    }
    sum = crcBuffer((u8 *)gHiScores, SAVE_SCORES_SIZE);
    if (sum != sSaveChecksums[6]) {
        memcpy(gHiScores, gHiScoresDefault, SAVE_SCORES_SIZE);
    }
    sum = crcBuffer((u8 *)gBestTimes, SAVE_TIMES_SIZE);
    if (sum != sSaveChecksums[7]) {
        memcpy(&gBestTimes[5 * 0], &gBestTimesDefault[5 * 0], 0x1E);
        memcpy(&gBestTimes[5 * 1], &gBestTimesDefault[5 * 1], 0x1E);
        memcpy(&gBestTimes[5 * 2], &gBestTimesDefault[5 * 2], 0x1E);
        memcpy(&gBestTimes[5 * 3], &gBestTimesDefault[5 * 3], 0x1E);
        memcpy(&gBestTimes[5 * 4], &gBestTimesDefault[5 * 4], 0x1E);
        memcpy(&gBestTimes[5 * 5], &gBestTimesDefault[5 * 5], 0x1E);
    }
}

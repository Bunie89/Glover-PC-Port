/*
 * sound.c: the game's sound layer, on top of the sequencer (lib/audiodrv/src/).
 *
 * - Positional sounds: sfxPlayAt / sfxPlayAtRadius start a sound whose
 *   volume falls off to nothing at gSfxRange from the camera and whose pan
 *   follows its bearing; an SfxSlot (sfxSlotStart, sfxSlotUpdate,
 *   sfxSlotStop) keeps one such sound going and re-levels it every frame.
 * - The "AmbSnd" registry (gAmbSnds): sounds registered with a position or a
 *   platform and repeat timing; ambSndUpdate runs it once a frame from
 *   levelUpdate.
 * - Music: musicPlay loads song 1..60 from the ROM behind the sound bank and
 *   plays it (gMusic).
 * - Cues: a table of sounds started and stopped at music-clock positions
 *   (cueTableSet, cueUpdate).
 *
 * Matching notes: notes/matching/sound.md.
 */
#include "common.h"
#include "types.h"
#include "PR/os_system.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "camera.h"
#include "draw.h"
#include "game.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "nmetype.h"
#include "objbank.h"
#include "platform.h"
#include "records.h"
#include "screen.h"
#include "sequencer.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#include "wind.h"

/* The head of this object's .rodata run: the "$Revision:" pair every source
 * file in this ROM emits (notes/matching/sound.md). */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* Pan and pitch arguments of the sound calls: 0x80 is the centre, and the
 * player's pitch offset is (pitch - SFX_CENTRE) / 10. */
#define SFX_CENTRE 0x80
/* A sound's volume is its level times this, capped at 0xFF. */
#define SFX_VOL_SCALE 1.8
/* The effect mix a positional sound starts with in a reverberant place. */
#define SFX_REVERB_MIX 0x1E
/* Bearing to pan: a quarter turn added to the camera's heading, and the
 * radians-to-pan scale (written divided; the compiler folds it). */
#define HALF_PI 1.570796327
#define PAN_PER_RADIAN (255.0 / 3.141592654)

/* This object's .bss, in the order include/sound.h declares it: the sound
 * registry, the music data, an unreferenced word, the bank, the song, a
 * word (notes/matching/sound.md). */
AmbSndList gAmbSnds;
u8 *gSfxBank;
u8 D_80290414[4];
PtrBank gMusicBank;
Song gMusic;
s32 gMusicSong;

/* One entry of a cue table: a sound to start when the music clock reaches
 * (start, startSub) and to stop when it reaches (end, endSub).  A negative
 * start ends the table. */
typedef struct Cue {
    /* 0x00 */ s16 start;
    /* 0x02 */ s16 startSub;
    /* 0x04 */ s16 end;
    /* 0x06 */ s16 endSub;
    /* 0x08 */ s16 sound;
    /* 0x0A */ u8  vol;
    /* 0x0B */ u8  pitch;
    /* 0x0C */ s32 handle;
} Cue; /* 0x10 */

/* This object's .data, in the ROM's order (the order of these lines is the
 * layout).
 *
 * The distance at which a positioned sound has faded to nothing, and the
 * flag that starts them with an effect mix of SFX_REVERB_MIX (game.c sets it
 * from the level). */
s32 gSfxRange = 800;
s32 gSfxReverb = 0;
/* How many slots hold a sound handle; how many cues of the running table
 * have started; the table running. */
static s32 gSfxSlotsPlaying = 0;
static u16 gCueCount = 0;
static Cue *gCueTable = NULL;
/* The two cue tables, each closed by an entry whose start is -1 (the test
 * cueUpdate stops on). The handles are zero until a cue plays.
 * src/game/game.c starts them (cueTableSet) and declares them u8[]. */
Cue gIntroCues[64] = {
    { 1, 0, 190, 0, 296, 40, 0, 0 },
    { 3, 0, -1, 0, 224, 90, 0, 0 },
    { 13, 0, -1, 0, 225, 80, 0, 0 },
    { 27, 0, -1, 0, 227, 90, 0, 0 },
    { 73, 0, -1, 0, 226, 70, 0, 0 },
    { 100, 0, -1, 0, 224, 60, 0, 0 },
    { 131, 0, -1, 0, 228, 90, 0, 0 },
    { 139, 0, -1, 0, 225, 80, 0, 0 },
    { 160, 0, -1, 0, 227, 90, 0, 0 },
    { 173, 0, -1, 0, 228, 60, 0, 0 },
    { 182, 0, -1, 0, 224, 90, 0, 0 },
    { 232, 0, -1, 0, 257, 70, 80, 0 },
    { 237, 0, -1, 0, 137, 70, 0, 0 },
    { 296, 0, -1, 0, 310, 90, 160, 0 },
    { 300, 0, -1, 0, 310, 90, 155, 0 },
    { 311, 0, -1, 0, 168, 127, 0, 0 },
    { 317, 0, -1, 0, 201, 127, 0, 0 },
    { 317, 0, -1, 0, 309, 127, 0, 0 },
    { 318, 0, 448, 0, 287, 90, 0, 0 },
    { 338, 0, 445, 0, 294, 96, 0, 0 },
    { 445, 0, -1, 0, 295, 127, 0, 0 },
    { 472, 0, -1, 0, 186, 127, 0, 0 },
    { 472, 0, -1, 0, 88, 127, 0, 0 },
    { 491, 0, -1, 0, 219, 127, 200, 0 },
    { 493, 0, -1, 0, 292, 100, 0, 0 },
    { 506, 0, -1, 0, 293, 100, 0, 0 },
    { 563, 0, -1, 0, 309, 100, 0, 0 },
    { 563, 0, -1, 0, 201, 127, 0, 0 },
    { 564, 0, 576, 0, 287, 90, 0, 0 },
    { 582, 0, 631, 0, 160, 100, 0, 0 },
    { 632, 0, -1, 0, 299, 100, 0, 0 },
    { 639, 0, -1, 0, 300, 100, 0, 0 },
    { 669, 0, -1, 0, 301, 100, 0, 0 },
    { 706, 0, -1, 0, 182, 80, 152, 0 },
    { 711, 0, -1, 0, 182, 80, 150, 0 },
    { 772, 0, -1, 0, 288, 100, 0, 0 },
    { 808, 0, -1, 0, 325, 100, 0, 0 },
    { 821, 0, -1, 0, 152, 120, 0, 0 },
    { 831, 0, -1, 0, 176, 100, 0, 0 },
    { 841, 0, -1, 0, 176, 100, 0, 0 },
    { 851, 0, -1, 0, 176, 100, 0, 0 },
    { 872, 0, -1, 0, 297, 100, 0, 0 },
    { 898, 0, -1, 0, 298, 100, 0, 0 },
    { 908, 0, -1, 0, 298, 80, 0, 0 },
    { 914, 0, -1, 0, 298, 50, 0, 0 },
    { 918, 0, -1, 0, 88, 70, 0, 0 },
    { 935, 0, -1, 0, 298, 50, 0, 0 },
    { 939, 0, -1, 0, 298, 50, 0, 0 },
    { 954, 0, -1, 0, 298, 80, 0, 0 },
    { 959, 0, -1, 0, 298, 60, 0, 0 },
    { 965, 0, -1, 0, 298, 30, 0, 0 },
    { 972, 0, -1, 0, 298, 80, 0, 0 },
    { 984, 0, -1, 0, 298, 30, 0, 0 },
    { 1005, 0, -1, 0, 168, 100, 80, 0 },
    { 1035, 0, -1, 0, 171, 100, 0, 0 },
    { 1037, 0, -1, 0, 261, 100, 0, 0 },
    { 1051, 0, -1, 0, 298, 100, 0, 0 },
    { 1063, 0, -1, 0, 298, 80, 0, 0 },
    { 1071, 0, -1, 0, 298, 50, 0, 0 },
    { 1079, 0, -1, 0, 298, 20, 0, 0 },
    { 1083, 0, -1, 0, 298, 20, 0, 0 },
    { 1087, 0, 1210, 0, 287, 90, 0, 0 },
    { 1151, 0, -1, 0, 28, 120, 20, 0 },
    { -1, 0, -1, -1, 0, 40, 0, 0 },
};
Cue gOutroCues[62] = {
    { 0, 2, 3, 0, 319, 66, 0, 0 },
    { 0, 9, -1, -1, 320, 42, 0, 0 },
    { 0, 12, -1, -1, 320, 48, 0, 0 },
    { 0, 15, -1, -1, 320, 56, 0, 0 },
    { 0, 19, -1, -1, 320, 63, 0, 0 },
    { 0, 22, -1, -1, 320, 69, 0, 0 },
    { 1, 0, -1, -1, 320, 75, 0, 0 },
    { 1, 3, -1, -1, 320, 82, 0, 0 },
    { 1, 6, -1, -1, 320, 89, 0, 0 },
    { 1, 10, -1, -1, 320, 97, 0, 0 },
    { 3, 3, -1, -1, 321, 101, 0, 0 },
    { 3, 8, -1, -1, 321, 127, 0, 0 },
    { 3, 15, -1, -1, 321, 91, 0, 0 },
    { 3, 20, -1, -1, 321, 60, 0, 0 },
    { 4, 5, -1, -1, 322, 52, 0, 0 },
    { 4, 12, -1, -1, 322, 53, 0, 0 },
    { 4, 21, -1, -1, 323, 68, 0, 0 },
    { 4, 22, -1, -1, 322, 57, 0, 0 },
    { 5, 5, -1, -1, 323, 63, 0, 0 },
    { 5, 6, -1, -1, 322, 56, 0, 0 },
    { 5, 13, -1, -1, 324, 83, 0, 0 },
    { 5, 16, -1, -1, 322, 57, 0, 0 },
    { 5, 19, -1, -1, 324, 63, 0, 0 },
    { 6, 0, -1, -1, 322, 59, 0, 0 },
    { 6, 8, -1, -1, 323, 91, 0, 0 },
    { 6, 11, -1, -1, 322, 60, 0, 0 },
    { 6, 17, -1, -1, 324, 73, 0, 0 },
    { 6, 19, -1, -1, 322, 61, 0, 0 },
    { 7, 1, -1, -1, 323, 83, 0, 0 },
    { 7, 3, -1, -1, 322, 61, 0, 0 },
    { 7, 17, -1, -1, 323, 68, 0, 0 },
    { 8, 4, -1, -1, 324, 80, 0, 0 },
    { 8, 22, -1, -1, 324, 75, 0, 0 },
    { 9, 14, -1, -1, 325, 96, 0, 0 },
    { 11, 14, -1, -1, 326, 81, 0, 0 },
    { 11, 15, 13, 2, 327, 157, 0, 0 },
    { 13, 3, -1, -1, 328, 110, 0, 0 },
    { 14, 11, -1, -1, 329, 99, 0, 0 },
    { 14, 22, -1, -1, 330, 96, 0, 0 },
    { 20, 22, -1, -1, 331, 70, 0, 0 },
    { 21, 5, -1, -1, 331, 88, 0, 0 },
    { 21, 18, -1, -1, 331, 121, 0, 0 },
    { 21, 22, -1, -1, 331, 117, 0, 0 },
    { 22, 1, -1, -1, 331, 112, 0, 0 },
    { 22, 13, -1, -1, 332, 127, 0, 0 },
    { 22, 5, -1, -1, 331, 103, 0, 0 },
    { 22, 9, -1, -1, 331, 96, 0, 0 },
    { 23, 13, -1, -1, 331, 88, 0, 0 },
    { 23, 17, -1, -1, 331, 82, 0, 0 },
    { 23, 21, -1, -1, 331, 75, 0, 0 },
    { 24, 0, -1, -1, 331, 69, 0, 0 },
    { 24, 8, -1, -1, 333, 120, 0, 0 },
    { 23, 22, 24, 18, 327, 120, 0, 0 },
    { 24, 18, -1, -1, 328, 61, 0, 0 },
    { 25, 5, -1, -1, 334, 96, 0, 0 },
    { 26, 5, -1, -1, 335, 96, 0, 0 },
    { 28, 7, -1, -1, 336, 91, 0, 0 },
    { 29, 14, -1, -1, 337, 78, 0, 0 },
    { 30, 4, -1, -1, 337, 78, 0, 0 },
    { 30, 20, -1, -1, 337, 78, 0, 0 },
    { 34, 1, -1, -1, 270, 100, 0, 0 },
    { -1, 0, -1, -1, 0, 40, 0, 0 },
};


/* __inline: ambSndUpdate's copy is what shows it (notes/matching/sound.md). */
__inline void ambSndUnlink(AmbSnd *n) {
    n->next->prev = n->prev;
    n->prev->next = n->next;
    gAmbSnds.count--;
}

/* The chained assignment stores next before prev, the ROM's order. */
void ambSndInit(void) {
    gAmbSnds.sentinel.prev = gAmbSnds.sentinel.next = &gAmbSnds.sentinel;
    gAmbSnds.count = 0;
}

/* The songs in the ROM, as the cart-domain addresses of their first bytes;
 * each ends where the next begins.  D_B04DA9A0..D_B04E3EE0 is the sample
 * bank, whose length is the offset of the song area in the heap. */
#ifndef GLOVER_PORT
extern u8 D_B06F8720[], D_B06FB420[];
extern u8 D_B06FE820[], D_B0701460[], D_B0706220[], D_B070C5E0[];
extern u8 D_B07126C0[], D_B07187E0[], D_B071D800[], D_B07245A0[];
extern u8 D_B07282E0[], D_B072DDC0[], D_B07318E0[], D_B07356A0[];
extern u8 D_B07371E0[], D_B073B320[], D_B073E7A0[], D_B07437C0[];
extern u8 D_B0747080[], D_B074C440[], D_B074F5C0[], D_B0752EC0[];
extern u8 D_B0756920[], D_B0758340[], D_B0758CE0[], D_B075C440[];
extern u8 D_B07630A0[], D_B0763DA0[], D_B0765980[], D_B07669C0[];
extern u8 D_B07683A0[], D_B0768D40[], D_B076A8A0[], D_B076D5A0[];
extern u8 D_B076D820[], D_B076DB00[], D_B076DF20[], D_B076E440[];
extern u8 D_B076E700[], D_B076EA80[], D_B076EDC0[], D_B076F0E0[];
extern u8 D_B076F340[], D_B076F540[], D_B076F7C0[], D_B076FB00[];
extern u8 D_B076FD80[], D_B076FF00[], D_B0770200[], D_B0770540[];
extern u8 D_B0770900[], D_B0770CA0[], D_B0771020[], D_B0771340[];
extern u8 D_B07717E0[], D_B0771A60[], D_B0771D60[], D_B0772040[];
extern u8 D_B0775580[], D_B0777420[];
#endif

s32  sprintf(void *buf, void *fmt, ...);

/* Changes the music to song `song` (1..60; 0 just stops it): fades and
 * stops the current one, waits for the player to let go of it, reads the new
 * song's bytes out of the ROM over the old and starts it.  The case labels
 * are in the ROM's order (notes/matching/sound.md).  Song 0x1A plays at a
 * different tempo on a PAL machine. */
#ifdef GLOVER_PORT
/* Host-compiled sequencer/bank bridge: native songs are loaded from the
 * parsed ROM catalog and played through sndPlaySongBank. */
extern void portAudioMusicPlay(u8 song);
void musicPlay(u8 song) {
    portAudioMusicPlay(song);
}
#else
void musicPlay(u8 song) {
    u8 *start;
    u8 *end;

    sndSetFxMix(gMusic.handle, 0);
    sndSetVolume(gMusic.handle, 0x50);
    if (song == gMusicSong) {
        return;
    }
    gMusicSong = song;
    sndStop(gMusic.handle, 1);
    while (sndIsPlaying(gMusic.handle)) {
    }
    if (song == 0) {
        return;
    }
    switch (song) {
    case 28:
        start = D_B07630A0;
        end = D_B0763DA0;
        break;
    case 29:
        start = D_B0763DA0;
        end = D_B0765980;
        break;
    case 30:
        start = D_B0765980;
        end = D_B07669C0;
        break;
    case 31:
        start = D_B07669C0;
        end = D_B07683A0;
        break;
    case 32:
        start = D_B07683A0;
        end = D_B0768D40;
        break;
    case 33:
        start = D_B0768D40;
        end = D_B076A8A0;
        break;
    case 1:
        start = D_B06F8720;
        end = D_B06FB420;
        break;
    case 2:
        start = D_B06FB420;
        end = D_B06FE820;
        break;
    case 3:
        start = D_B06FE820;
        end = D_B0701460;
        break;
    case 4:
        start = D_B0701460;
        end = D_B0706220;
        break;
    case 5:
        start = D_B0706220;
        end = D_B070C5E0;
        break;
    case 6:
        start = D_B070C5E0;
        end = D_B07126C0;
        break;
    case 7:
        start = D_B07126C0;
        end = D_B07187E0;
        break;
    case 8:
        start = D_B075C440;
        end = D_B07630A0;
        break;
    case 9:
        start = D_B07187E0;
        end = D_B071D800;
        break;
    case 10:
        start = D_B071D800;
        end = D_B07245A0;
        break;
    case 11:
        start = D_B0758CE0;
        end = D_B075C440;
        break;
    case 12:
        start = D_B07245A0;
        end = D_B07282E0;
        break;
    case 13:
        start = D_B07282E0;
        end = D_B072DDC0;
        break;
    case 14:
        start = D_B072DDC0;
        end = D_B07318E0;
        break;
    case 15:
        start = D_B07318E0;
        end = D_B07356A0;
        break;
    case 16:
        start = D_B07356A0;
        end = D_B07371E0;
        break;
    case 17:
        start = D_B07371E0;
        end = D_B073B320;
        break;
    case 18:
        start = D_B073B320;
        end = D_B073E7A0;
        break;
    case 19:
        start = D_B073E7A0;
        end = D_B07437C0;
        break;
    case 20:
        start = D_B07437C0;
        end = D_B0747080;
        break;
    case 21:
        start = D_B0747080;
        end = D_B074C440;
        break;
    case 22:
        start = D_B074C440;
        end = D_B074F5C0;
        break;
    case 23:
        start = D_B074F5C0;
        end = D_B0752EC0;
        break;
    case 24:
        start = D_B0752EC0;
        end = D_B0756920;
        break;
    case 25:
        start = D_B076A8A0;
        end = D_B076D5A0;
        break;
    case 26:
        start = D_B0756920;
        end = D_B0758340;
        break;
    case 27:
        start = D_B0758340;
        end = D_B0758CE0;
        break;
    case 42:
        start = D_B076FB00;
        end = D_B076FD80;
        break;
    case 43:
        start = D_B076FD80;
        end = D_B076FF00;
        break;
    case 44:
        start = D_B076FF00;
        end = D_B0770200;
        break;
    case 45:
        start = D_B0770200;
        end = D_B0770540;
        break;
    case 34:
        start = D_B0770540;
        end = D_B0770900;
        break;
    case 35:
        start = D_B0770900;
        end = D_B0770CA0;
        break;
    case 36:
        start = D_B0770CA0;
        end = D_B0771020;
        break;
    case 37:
        start = D_B0771020;
        end = D_B0771340;
        break;
    case 38:
        start = D_B0771340;
        end = D_B07717E0;
        break;
    case 39:
        start = D_B07717E0;
        end = D_B0771A60;
        break;
    case 40:
        start = D_B0771A60;
        end = D_B0771D60;
        break;
    case 41:
        start = D_B0771D60;
        end = D_B0772040;
        break;
    case 46:
        start = D_B076D5A0;
        end = D_B076D820;
        break;
    case 47:
        start = D_B076D820;
        end = D_B076DB00;
        break;
    case 48:
        start = D_B076DB00;
        end = D_B076DF20;
        break;
    case 49:
        start = D_B076DF20;
        end = D_B076E440;
        break;
    case 50:
        start = D_B076F0E0;
        end = D_B076F340;
        break;
    case 51:
        start = D_B076F340;
        end = D_B076F540;
        break;
    case 52:
        start = D_B076F540;
        end = D_B076F7C0;
        break;
    case 53:
        start = D_B076F7C0;
        end = D_B076FB00;
        break;
    case 54:
        start = D_B076E440;
        end = D_B076E700;
        break;
    case 55:
        start = D_B076E700;
        end = D_B076EA80;
        break;
    case 56:
        start = D_B076EA80;
        end = D_B076EDC0;
        break;
    case 57:
        start = D_B076EDC0;
        end = D_B076F0E0;
        break;
    case 58:
        start = D_B0772040;
        end = D_B0775580;
        break;
    case 59:
        start = D_B0775580;
        end = D_B0777420;
        break;
    case 60:
        start = D_B0777420;
        end = D_B077BBE0;
        break;
    default:
        debugPrint(sprintf(gDebugBuf, "Error, so song specified\n"));
        return;
    }
    gMusic.data = gSfxBank + (D_B04E3EE0 - D_B04DA9A0);
    DMAMemory(gMusic.data, start, end);
    gMusic.handle = sndPlaySongBank(gMusicBank.bank, gMusic.data);
    while (!sndIsPlaying(gMusic.handle)) {
    }
    sndSetVolume(gMusic.handle, 0x50);
    if (song == 0x1A && D_80000300 == OS_TV_PAL) {
        sndSetTempo(gMusic.handle, 0x6A);
    }
}
#endif /* !GLOVER_PORT */


f32  sqrtf(f32 x);

/* Starts sound `sound` at `pos`, at a volume that falls off linearly from
 * `vol` to nothing at gSfxRange units from the camera and panned by the
 * bearing of the source from the camera's heading, with pitch `pitch`.
 * Returns the handle, 0 when out of range.  The locals' roles are the ROM's
 * (notes/matching/sound.md). */
s32 sfxPlayAt(s16 sound, Vec3f *pos, s16 vol, s16 pitch) {
    Vec3f delta;
    f32 level;
    f32 dist;
    f32 t;
    s32 handle;

    level = vol;
    dist = vec3DistSq(&gCamEye.pos, pos);
    if ((f32)(gSfxRange * gSfxRange) < dist) {
        return 0;
    }
    dist = sqrtf(dist);
    t = (f32)gSfxRange - dist;
    t = t / (f32)gSfxRange;
    level = level * t;
    vecXZSub(&delta, pos, &gCamEye.pos);
    dist = angleWrap(atan2Table(delta.x, delta.z));
    t = angleDist(angleWrap(gCamEye.rot.y + HALF_PI), dist) * PAN_PER_RADIAN;
    if (sound != 0) {
        level = level * SFX_VOL_SCALE;
        if (level > 255.0f) {
            level = 255.0f;
        }
        handle = sndStartSound(sound, (u8)level, t, 0, SND_PRIO_DEFAULT);
        sndSetPitch(handle, (f32)(pitch - SFX_CENTRE) / 10.0);
        sndSetTempo(handle, pitch);
    } else {
        handle = 0;
    }
    if (gSfxReverb != 0 || gCamEye.stats->waterState != WATER_OUT) {
        sndSetFxMix(handle, SFX_REVERB_MIX);
    }
    return handle;
}

/* The same for a source with a size: inside `radius` the sound is at full
 * volume, and the fall-off is over the distance beyond it. */
static s32 sfxPlayAtRadius(s16 sound, Vec3f *pos, s16 vol, s16 pitch, f32 radius) {
    Vec3f delta;
    f32 level;
    f32 dist;
    f32 t;
    s32 handle;

    level = vol;
    if (vec3Dist(&gCamEye.pos, pos) - radius < 0.0f) {
        dist = 0.0f;
    } else {
        dist = vec3Dist(&gCamEye.pos, pos) - radius;
    }
    if ((f32)gSfxRange < dist) {
        return 0;
    }
    t = (f32)gSfxRange - dist;
    t = t / (f32)gSfxRange;
    level = level * t;
    vecXZSub(&delta, pos, &gCamEye.pos);
    dist = angleWrap(atan2Table(delta.x, delta.z));
    t = angleDist(angleWrap(gCamEye.rot.y + HALF_PI), dist) * PAN_PER_RADIAN;
    if (sound != 0) {
        level = level * SFX_VOL_SCALE;
        if (level > 255.0f) {
            level = 255.0f;
        }
        handle = sndStartSound(sound, level, t, 0, SND_PRIO_DEFAULT);
        sndSetPitch(handle, (f32)(pitch - SFX_CENTRE) / 10.0);
        sndSetTempo(handle, pitch);
    } else {
        handle = 0;
    }
    if (gSfxReverb != 0 || gCamEye.stats->waterState != WATER_OUT) {
        sndSetFxMix(handle, SFX_REVERB_MIX);
    }
    return handle;
}


/* (Re)starts a slot: sound `sound` at volume `vol` from `pos` with pitch
 * `pitch`, replacing whatever the slot was playing.  The slot's level is then
 * vol * SFX_VOL_SCALE capped at 0xFF.  __inline: two callers carry a copy,
 * and one of them decides that the scaled volume goes back into `vol`
 * (notes/matching/sound.md). */
__inline void sfxSlotStart(SfxSlot *s, s16 sound, s16 vol, Vec3f *pos, s16 pitch) {
    if (sound != 0) {
        if (s->handle != 0) {
            sfxSlotStop(s);
        }
        s->handle = sfxPlayAtRadius(sound, pos, vol, pitch, s->radius);
        vol = (f32)vol * SFX_VOL_SCALE;
        if (vol > 0xFF) {
            vol = 0xFF;
        }
        s->level = vol;
        s->pos = pos;
        s->sound = sound;
        s->pitch = pitch;
        if (s->handle != 0) {
            gSfxSlotsPlaying++;
        }
    }
}

/* Stops a slot's sound, if it has one, and clears the slot.  __inline, not
 * static: ambSndStopAll and ambSndUpdate carry copies and the out-of-line
 * body is called too. */
__inline void sfxSlotStop(SfxSlot *s) {
    if (s->handle != 0) {
        sndStop(s->handle, 0);
        gSfxSlotsPlaying--;
    }
    s->vol = s->level;
    s->level = 0;
    s->handle = 0;
}

/* Per-frame update of a positional slot: recomputes the fall-off and the
 * pan from where the camera now is, starts the sound if it has come into
 * range and stops it when it has gone out.  It is sfxPlayAt and
 * sfxPlayAtRadius in one body, chosen by whether the slot has a radius; one
 * float does every job (notes/matching/sound.md). */
void sfxSlotUpdate(SfxSlot *s) {
    Vec3f delta;
    f32 f;

    if (s->sound == 0) {
        return;
    }
    if (s->handle == 0 && s->level == 0) {
        return;
    }
    if (s->radius != 0.0f) {
        if (vec3Dist(&gCamEye.pos, s->pos) - s->radius < 0.0f) {
            f = 0.0f;
        } else {
            f = vec3Dist(&gCamEye.pos, s->pos) - s->radius;
        }
        if ((f32)gSfxRange < f) {
            if (s->handle != 0) {
                sndStop(s->handle, 0);
                s->handle = 0;
                gSfxSlotsPlaying--;
            }
            return;
        }
    } else {
        f = vec3DistSq(&gCamEye.pos, s->pos);
        if ((f32)(gSfxRange * gSfxRange) < f) {
            if (s->handle != 0) {
                sndStop(s->handle, 0);
                s->handle = 0;
                gSfxSlotsPlaying--;
            }
            return;
        }
        f = sqrtf(f);
    }
    f = (f32)gSfxRange - f;
    f = f / (f32)gSfxRange;
    s->vol = (f32)s->level * f;
    vecXZSub(&delta, s->pos, &gCamEye.pos);
    f = angleWrap(atan2Table(delta.x, delta.z));
    f = angleDist(angleWrap(gCamEye.rot.y + HALF_PI), f) * PAN_PER_RADIAN;
    if (s->handle == 0) {
        s->handle = sndStartSound(s->sound, s->vol, f, 0, SND_PRIO_DEFAULT);
        if (gSfxReverb != 0 || gCamEye.stats->waterState != WATER_OUT) {
            sndSetFxMix(s->handle, SFX_REVERB_MIX);
        }
        gSfxSlotsPlaying++;
    } else {
        sndSetVolume(s->handle, s->vol);
    }
    sndSetPan(s->handle, f);
    sndSetPitch(s->handle, (f32)(s->pitch - SFX_CENTRE) / 10.0);
    sndSetTempo(s->handle, s->pitch);
}

/* Sets the distance beyond which a positional sound is not started. */
void sfxSetRange(s32 range) {
    gSfxRange = range;
}


/* Registers a sound with no position: starts `sound` at vol * SFX_VOL_SCALE
 * (capped at 0xFF) and pan `pan`, and links a node for it into the registry
 * in front of its first node. */
void ambSndAdd(s32 sound, s32 vol, s32 pan) {
    AmbSnd *first = gAmbSnds.sentinel.prev;
    AmbSnd *n = jalloc(sizeof(AmbSnd), 1, "AmbSnd");

    n->next = first;
    n->prev = first->prev;
    first->prev->next = n;
    first->prev = n;
    gAmbSnds.count++;
    vol = (f32)vol * SFX_VOL_SCALE;
    if (vol > 0xFF) {
        vol = 0xFF;
    }
    n->slot.handle = sndStartSound(sound, vol, pan, 0, SND_PRIO_DEFAULT);
    n->slot.pos = &gVec3Zero;
    n->slot.baseLevel = vol;
    n->slot.vol = vol;
    n->slot.sound = sound;
    gSfxSlotsPlaying++;
}


/* Registers a positional sound.  `pos` is its position, or its offset from
 * platform `platId` when that is non-zero; delay/delayRand and period are
 * the repeat timing (see AmbSnd).  It starts at once unless it has a random
 * delay and no fixed period.  The parameter types are measured
 * (notes/matching/sound.md). */
void ambSndAddAt(s32 sound, s32 vol, Vec3f *pos, s16 pitch, s16 delay, s16 delayRand, s16 period, s16 platId, s16 arg8, f32 radius) {
    AmbSnd *first = gAmbSnds.sentinel.prev;
    AmbSnd *n = jalloc(sizeof(AmbSnd), 1, "AmbSnd");

    n->next = first;
    n->prev = first->prev;
    first->prev->next = n;
    first->prev = n;
    gAmbSnds.count++;
    if (platId != 0) {
        n->offset = *pos;
        n->plat = platFind(platId);
    } else {
        n->pos = *pos;
        n->plat = NULL;
    }
    n->slot.level = vol;
    n->slot.sound = sound;
    n->slot.pitch = pitch;
    if (period != 0 || (delay == 0 && delayRand == 0)) {
        sfxSlotStart(&n->slot, sound, vol, &n->pos, pitch);
        if (n->slot.handle != 0 && n->slot.sound == 0x1C) {
            sndSetFxMix(n->slot.handle, 0x28);
        }
        n->timer = period;
    } else {
        n->timer = delay + randInt(delayRand);
        n->slot.pos = &n->pos;
    }
    n->slot.radius = radius;
    n->level = vol;
    n->delay = delay;
    n->delayRand = delayRand;
    n->period = period;
    n->unk4A = arg8;
}

/* Silences every registered sound and detaches it from its position.  The
 * guard is the ROM's (beql past the clearing stores). */
void ambSndStopAll(void) {
    AmbSnd *n;

    for (n = gAmbSnds.sentinel.prev; n != &gAmbSnds.sentinel; n = n->prev) {
        if (n->slot.handle != 0) {
            sfxSlotStop(&n->slot);
        }
        n->slot.pos = &gVec3Zero;
    }
}



/* Per-frame update of the registry.  While gWorldFrozen is set or an exit is
 * pending (gGameState[0].exitFlags bit 0) it only re-applies the master level
 * gSfxVolumeNow.  Otherwise each node is either a fixed sound (position
 * &gVec3Zero), re-levelled -- sound 0xDF also has its pitch and level
 * swept by two slow oscillators -- or a positional one, which follows its
 * platform, is updated by sfxSlotUpdate and runs its repeat timer: a periodic
 * sound (period) is faded out and restarted, a one-shot (delay) is fired and
 * re-armed, and a faded-out sound with no timing left is unlinked and
 * freed.  `n` is on the stack because jfree takes its address. */
void ambSndUpdate(void) {
    AmbSnd *n;
    AmbSnd *next;
    f32 f;
    s32 v;

    if (gWorldFrozen != 0 || (gGameState[0].exitFlags & EXIT_FLAG_PENDING)) {
        for (n = gAmbSnds.sentinel.prev; n != &gAmbSnds.sentinel; n = n->prev) {
            if (n->slot.handle != 0) {
                sndSetVolume(n->slot.handle, n->slot.vol * gSfxVolumeNow / 0x8000);
            }
        }
        return;
    }
    for (n = gAmbSnds.sentinel.prev; n != &gAmbSnds.sentinel; n = next) {
        next = n->prev;
        if (n->slot.pos == &gVec3Zero) {
            if (n->slot.sound == 0xDF) {
                f = sineWave(50.0f, gModeFrames, 0) * 30.0f + 128.0f;
                sndSetPitch(n->slot.handle, (f - 128.0f) / 10.0);
                sndSetTempo(n->slot.handle, f);
                f = (sineWave(60.0f, gModeFrames, 0) + 1.0f) / 4.0f + 0.5;
                f = f * (f32)n->slot.baseLevel;
                v = f;
                sndSetVolume(n->slot.handle, v);
                n->slot.vol = v;
            } else if (n->slot.handle != 0) {
                sndSetVolume(n->slot.handle, n->slot.vol * gSfxVolumeNow / 0x8000);
            }
        } else {
            if (n->plat != NULL) {
                vec3RotateQuat(&n->pos, &n->offset, &n->plat->act.orient);
                n->pos.x += n->plat->act.pos.x;
                n->pos.y += n->plat->act.pos.y;
                n->pos.z += n->plat->act.pos.z;
            }
            if (n->slot.level != 0) {
                sfxSlotUpdate(&n->slot);
            }
            if (n->period != 0) {
                if (n->timer != 0) {
                    n->timer--;
                    if (n->timer != 0) {
                        continue;
                    }
                }
                if (n->slot.handle != 0) {
                    if (n->slot.sound == 0x1C) {
                        n->slot.level -= 2;
                    } else {
                        n->slot.level -= 20;
                    }
                    if (n->slot.level <= 0) {
                        sfxSlotStop(&n->slot);
                        if (n->delay != 0 || n->delayRand != 0) {
                            n->timer = n->delay + randInt(n->delayRand);
                        } else {
                            ambSndUnlink(n);
                            jfree(&n);
                        }
                    }
                } else {
                    sfxSlotStart(&n->slot, n->slot.sound, n->level, &n->pos, n->slot.pitch);
                    n->timer = n->period;
                    if (n->slot.handle != 0 && n->slot.sound == 0x1C) {
                        sndSetFxMix(n->slot.handle, 0x28);
                    }
                }
            } else if (n->delay != 0) {
                n->timer--;
                if (n->timer == 0) {
                    if (n->slot.radius != 0.0f) {
                        sfxPlayAtRadius(n->slot.sound, &n->pos, n->slot.level, n->slot.pitch, n->slot.radius);
                    } else {
                        sfxPlayAt(n->slot.sound, &n->pos, n->slot.level, n->slot.pitch);
                    }
                    n->timer = n->delay + randInt(n->delayRand);
                }
            }
        }
    }
}

/* Starts sound `sound` at volume `vol`, pan `pan` (SFX_CENTRE is the centre)
 * and pitch `pitch`, and returns the player's handle.  __inline: cueUpdate
 * carries a copy. */
__inline s32 sfxPlay(s32 sound, u8 vol, u8 pan, u8 pitch) {
    s32 handle;

    handle = sndStartSound(sound, vol, pan, 0, SND_PRIO_DEFAULT);
    sndSetPitch(handle, (f32)(pitch - SFX_CENTRE) / 10.0);
    sndSetTempo(handle, pitch);
    return handle;
}

/* Installs a cue table (see cueUpdate) and rewinds its counter. */
void cueTableSet(Cue *table) {
    gCueCount = 0;
    gCueTable = table;
}

/* Whether the music clock gModeFrames has reached position (pos, sub).  The
 * built-in table gIntroCues counts in whole units offset by 4; any other
 * table counts 20 to the unit plus 0.8 per sub-unit.  __inline: cueUpdate's
 * two copies decide the spelling (notes/matching/sound.md). */
__inline s32 cueReached(s16 pos, s16 sub) {
    f32 f;

    if (gCueTable == gIntroCues) {
        if (gModeFrames == pos + 4) {
            return 1;
        }
    } else {
        pos = pos * 20;
        f = (f32)sub * 0.8;
        pos = pos + f;
        if (gModeFrames == pos) {
            return 1;
        }
    }
    return 0;
}

/* Runs the installed cue table against the music clock, once a frame:
 * first stops every cue whose end has come (all of them while an exit is
 * pending; a cue whose end is -1 only then), then, unless an exit is
 * pending, starts every cue whose beginning has come.  gCueCount counts the
 * starts. */
void cueUpdate(void) {
    Cue *e;

    e = gCueTable;
    if (e == NULL) {
        return;
    }
    for (; e->start >= 0; e++) {
        if (e->end != -1 || (gGameState[0].exitFlags & EXIT_FLAG_PENDING)) {
            if ((gGameState[0].exitFlags & EXIT_FLAG_PENDING) || cueReached(e->end, e->endSub)) {
                sndStop(e->handle, 0);
            }
        }
    }
    if (gGameState[0].exitFlags & EXIT_FLAG_PENDING) {
        return;
    }
    for (e = gCueTable; e->start >= 0; e++) {
        if (cueReached(e->start, e->startSub)) {
            e->handle = sfxPlay(e->sound, e->vol, SFX_CENTRE,
                                      e->pitch ? e->pitch : SFX_CENTRE);
            if (e->sound == 0x1C) {
                sndSetFxMix(e->handle, 0x3C);
            }
            gCueCount++;
            if (e->start == -1) {
                gCueTable = NULL;
                return;
            }
        }
    }
}

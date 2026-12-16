#ifndef LANDLOAD_H
#define LANDLOAD_H

/*
 * src/game/landload.c (world): landLoad, landOp*: "Parsing landscape file
 * %s"
 */

#include "types.h"
#include "maths.h"

/* Blur: one definition for 2 files (80182090, 80179810). The text is src/game/landload.c's. */
#ifdef GLOVER_PORT
#include "worldobj.h"
/* The platform's Blur block is the native BlurTrail plus the extra f32 the
 * ROM stores at +0x578 (past the 0x578-byte node); keep the extra field
 * after the native node instead of clobbering its tail bytes. */
struct Blur {
    BlurTrail trail;
    f32 unk578;
};
#else
struct Blur {
    /* 0x000 */ u8  unk000[0x577];
    /* 0x577 */ u8  idleFrames;
    /* 0x578 */ f32 unk578;
    /* 0x57C */ u8  unk57C[4];
};
#endif

/* "Plat_Tele" (jalloc(0x18, ..) in landLoad): a platform's warp trigger,
 * Plat.tele. An actor touching the platform arms it in its ActStats.warp
 * (actorTouchWarp); actorWarpUpdate shrinks the actor over shrinkFrames, moves
 * it onto `plat` and grows it back over growFrames. One record for the loader,
 * actor.c (which had it as `Trig`) and puzzle.c; the field types are actor.c's,
 * the only reader (the loader only stores them). */
struct PlatTele {
    /* 0x00 */ Vec3f pos;
    /* 0x0C */ u16   flags;          /* TRIG_* (actor.c): which actors it applies to */
    /* 0x0E */ s16   live;           /* 1: armed (puzzle ACTION_SWITCH sets it) */
    /* 0x10 */ s16   shrinkFrames;
    /* 0x12 */ s16   growFrames;
    /* 0x14 */ Plat *plat;           /* where it sends the actor */
};

void landLoad(s32 level);
void platAddPathPoint(Plat *plat, f32 x, f32 y, f32 z, s32 wait);
void platPlace(Plat *plat, Vec3f *pos, f32 lift);
void landRead(void *dst, u8 **pp, s32 n);

extern Vec3f gBallStart;
extern Vec3f gSavedBallPos;
extern s32 gBallTaken;
extern s32 gBallInactive;
extern s32 gSavedBallLevel;

/* The shared buffer every file formats its debug output into; the result
 * goes to debugPrint / debugCrash in main.c. */
extern u8 gDebugBuf[];

#endif /* LANDLOAD_H */

/*
 * actor.c -- the actor layer: list membership, motion, platform carrying,
 * warp triggers and teardown.
 *
 * Records: Actor, ActorList, ActBeh, ActStats (include/actor.h), and the
 * platforms' warp triggers (Tele, include/landload.h). Entry points: actorUpdate, one actor's frame (run
 * by levelUpdate and by the enemy, bullet and particle updates);
 * physicsLateUpdate, once a frame after the player's controls; actorLink,
 * actorUnlink and actorFree; the motion helpers (actorAccel*, actorCap*,
 * actorSteerAngle, actorPushAlongHeading).
 *
 * The object owns rodata run 27, so constants are plain literals. The
 * `__inline` helpers exist out of line and are also open-coded further down,
 * as the ROM has them. Object boundaries and the matching notes:
 * notes/matching/actor.md.
 */
#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "collect.h"
#include "collide.h"
#include "crc.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "nme.h"
#include "nmeai.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "records.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#include "wind.h"

#ifdef GLOVER_PORT
/* actorUpdate calls platCarry before its definition, originally through an
 * implicit declaration (notes/matching/actor.md).  Modern C requires the
 * declaration; spell the exact native ABI signature here rather than a
 * header so the matching tree and the call's ABI are unchanged. */
void platCarry(Vec3f *pos, Vec3f *carryPos, Vec3f *vel, Vec3f *rot,
               Vec3f *targetRot, Quat *orient, u8 steerY, s32 flags,
               Plat *standOn, Plat *hangFrom);
#endif

/* The plane an actor rests against: unit normal, then the plane constant. */
typedef struct ObjPlane {
    /* 0x00 */ Vec3f n;
    /* 0x0C */ f32 d;
    /* 0x10 */ u8 pad10[0x64];
    /* 0x74 */ u8 surf;
} Floor;

/* Tele.flags (the "Plat_Tele" warp trigger, include/landload.h): which actors it applies to (actorTouchWarp) and what it does
 * with them (actorWarpUpdate). */
#define TRIG_BALL         0x01
#define TRIG_GLOVER       0x02
#define TRIG_OTHERS       0x04 /* any actor of a kind other than 3 and 4 */
#define TRIG_BALL_IN_PLAY 0x08 /* the ball while Glover is in PLAYER_STATE_BALL */
#define TRIG_STOP         0x10 /* the velocity is zeroed at the move */
#define TRIG_ONTO_PLAT    0x20 /* stood on the destination platform */
#define TRIG_SWAP         0x40 /* Glover and the ball change places */

/* The actor behaviours, one ActBeh per kind (59 x 0x50 bytes): ballInit
 * gives the ball [0], nmeChangeType an enemy [kind]. This object's .data,
 * defined in the ROM's order; its ownership and the views other files link to
 * (hardcoded_syms.txt): notes/matching/actor.md. */
ActBeh gActBeh[59] = {
    /*  0 */ { 10.0f, 0.5f, 26.0f, 13.0f, 0.1f, 0.99f, 0.94f, 0.95f, 0.8f,
             { STEER_OFF, STEER_OFF, STEER_OFF }, 0, 1.0f, 1.5f, 0.4f, 0.9f, 0.1f, 10.0f, 0.88f,
             0x60493D, 9.0f, 4.0f },
    /*  1 */ { 14.0f, 0.26455027f, 26.0f, 13.0f, 0.1f, 0.99f, 0.97f, 0.97f, -1.0f,
             { STEER_OFF, STEER_OFF, STEER_OFF }, 0, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x40493D, 14.0f, 4.0f },
    /*  2 */ { 7.0f, 0.75f, 26.0f, 13.0f, 0.1f, 0.99f, 0.9f, 0.95f, 0.99f,
             { STEER_OFF, STEER_OFF, STEER_OFF }, 0, 1.0f, 1.2f, 0.45f, 1.2f, 0.12f, 8.0f, 0.88f,
             0x60493D, 6.0f, 4.0f },
    /*  3 */ { 10.0f, 0.5f, 36.4f, 18.2f, 0.1f, 0.99f, 0.95f, 0.95f, 0.6f,
             { STEER_OFF, STEER_OFF, STEER_OFF }, 0, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x404D3D, 6.0f, 4.0f },
    /*  4 */ { 3.0f, 0.5f, 26.0f, 13.0f, 0.1f, 0.99f, 0.7f, 0.9f, 0.7f,
             { STEER_OFF, STEER_OFF, STEER_OFF }, 0, 1.0f, 1.4f, 0.3f, 0.7f, 0.01f, -30.0f, 0.9f,
             0x60497D, 25.0f, 4.0f },
    /*  5 */ { 12.0f, 0.5f, 26.0f, 13.0f, 0.1f, 0.99f, 0.94f, 0.9f, 0.6f,
             { STEER_OFF, STEER_OFF, STEER_OFF }, 0, 1.0f, 1.0f, 0.1f, 0.7f, 0.01f, 10.0f, 0.88f,
             0x60493D, 9.0f, 4.0f },
    /*  6 */ { 9.0f, 0.5f, 36.4f, 18.2f, 0.1f, 0.99f, 0.94f, 0.95f, 0.6f,
             { STEER_OFF, STEER_OFF, STEER_OFF }, 0, 1.0f, 1.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x60493D, 9.0f, 4.0f },
    /*  7 */ { 100.0f, 1.0f, 20.0f, 3.0f, 0.0f, 0.0f, 0.6f, 0.8f, 0.1f,
             { STEER_HALF, STEER_HALF, STEER_HALF }, 0, 0.08f, 2.5f, 0.3f, 3.0f, 0.01f, -30.0f, 0.95f,
             0x840091C, 17.0f, 4.0f },
    /*  8 */ { 16.0f, 1.2f, 20.0f, 12.0f, 0.0f, 0.0f, 0.92f, 0.95f, 0.8f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.2f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x840493D, 12.0f, 4.0f },
    /*  9 */ { 10.0f, 5.0f, 20.0f, 20.0f, 0.0f, 0.0f, 0.9f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.2f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x40091D, 10.0f, 4.0f },
    /* 10 */ { 100.0f, 1.2f, 30.0f, 18.0f, 0.0f, 0.0f, 0.85f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x46091D, 12.0f, 4.0f },
    /* 11 */ { 1000.0f, 0.8f, 10.0f, 4.0f, 0.0f, 0.0f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x42081D, 15.0f, 4.0f },
    /* 12 */ { 999999.0f, 0.2f, 20.0f, 4.0f, 0.0f, 0.0f, 0.85f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x1066090D, 15.0f, 4.0f },
    /* 13 */ { 10000.0f, 0.7f, 20.0f, 4.0f, 0.5f, 0.99f, 0.7f, 0.8f, 0.1f,
             { STEER_HALF, STEER_HALF, STEER_HALF }, 0, 0.6f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x40091D, 12.0f, 4.0f },
    /* 14 */ { 200.0f, 5.0f, 20.0f, 4.0f, 0.2f, 0.99f, 0.9f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x42091D, 12.0f, 4.0f },
    /* 15 */ { 10.0f, 1.5f, 20.0f, 3.0f, 0.1f, 0.99f, 0.3f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.25f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x46081D, 5.0f, 4.0f },
    /* 16 */ { 10.0f, 1.0f, 20.0f, 1.3f, 0.5f, 0.99f, 0.85f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.25f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x46091D, 14.0f, 4.0f },
    /* 17 */ { 10000.0f, 5.0f, 20.0f, 4.0f, 0.0f, 0.0f, 0.3f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x52080C, 10.0f, 4.0f },
    /* 18 */ { 10.0f, 0.1f, 20.0f, 3.0f, 0.0f, 0.0f, 0.9f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.05f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x400104, 12.0f, 4.0f },
    /* 19 */ { 10.0f, 1.0f, 20.0f, 1.0f, 0.5f, 0.99f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x42091D, 8.0f, 4.0f },
    /* 20 */ { 500.0f, 8.0f, 20.0f, 1.8f, 0.5f, 0.99f, 0.6f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x52011D, 12.0f, 4.0f },
    /* 21 */ { 10.0f, 2.3f, 20.0f, 1.0f, 0.5f, 0.99f, 0.7f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x46091D, 15.0f, 4.0f },
    /* 22 */ { 10000.0f, 16.0f, 20.0f, 20.0f, 0.0f, 0.0f, 0.1f, 0.8f, 0.1f,
             { STEER_FULL, STEER_FULL, STEER_OFF }, 0, 0.9f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x40090C, 10.0f, 4.0f },
    /* 23 */ { 1000.0f, 1.0f, 20.0f, 7.0f, 0.5f, 0.99f, 0.85f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x8040091D, 30.0f, 4.0f },
    /* 24 */ { 10000.0f, 1.0f, 10.0f, 6.0f, 0.0f, 0.0f, 0.5f, 0.8f, 0.1f,
             { STEER_HALF, STEER_HALF, STEER_HALF }, 0, 0.3f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x400D0C, 14.0f, 4.0f },
    /* 25 */ { 100.0f, 1.0f, 20.0f, 5.0f, 0.0f, 0.99f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_HALF }, 0, 0.25f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x400D1C, 15.0f, 4.0f },
    /* 26 */ { 10.0f, 1.0f, 20.0f, 12.0f, 0.5f, 0.99f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_HALF }, 0, 0.25f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x400D1D, 9.0f, 4.0f },
    /* 27 */ { 10.0f, 1.0f, 20.0f, 2.0f, 0.5f, 0.99f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x40091D, 12.0f, 4.0f },
    /* 28 */ { 100.0f, 0.08f, 20.0f, 3.0f, 0.0f, 0.0f, 0.93f, 0.8f, 0.99f,
             { STEER_HALF, STEER_HALF, STEER_HALF }, 0, 0.1f, 2.5f, 0.3f, 3.0f, 0.01f, -30.0f, 0.95f,
             0x40491C, 27.0f, 4.0f },
    /* 29 */ { 100.0f, 5.0f, 20.0f, 4.0f, 0.0f, 0.0f, 0.9f, 0.8f, 0.4f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.4f, 2.5f, 0.3f, 1.0f, 0.02f, 10.0f, 0.88f,
             0xA40091D, 16.0f, 4.0f },
    /* 30 */ { 10.0f, 0.5f, 20.0f, 1.0f, 0.2f, 0.99f, 0.6f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x40091D, 12.0f, 4.0f },
    /* 31 */ { 999999.0f, 0.5f, 20.0f, 1.0f, 0.2f, 0.99f, -3.0f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x10C, 12.0f, 4.0f },
    /* 32 */ { 10000.0f, 2.2f, 20.0f, 1.2f, 0.0f, 0.0f, 0.9f, 0.8f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.05f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x2001D, 15.0f, 4.0f },
    /* 33 */ { 10000.0f, 0.9f, 20.0f, 1.6f, 0.0f, 0.0f, 0.7f, 0.8f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.08f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x2011D, 45.0f, 4.0f },
    /* 34 */ { 10000.0f, 4.6f, 40.0f, 2.0f, 0.0f, 0.0f, 0.7f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x8091D, 75.0f, 4.0f },
    /* 35 */ { 10000.0f, 0.8f, 20.0f, 4.0f, 0.0f, 0.0f, 0.8f, 0.95f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.07f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x8002011D, 38.0f, 4.0f },
    /* 36 */ { 10000.0f, 1.8f, 20.0f, 1.8f, 0.0f, 0.0f, 0.9f, 0.8f, 0.0f,
             { STEER_HALF, STEER_HALF, STEER_HALF }, 0, 0.08f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x6000C, 13.0f, 4.0f },
    /* 37 */ { 10.0f, 1.0f, 20.0f, 6.0f, 0.0f, 0.0f, 0.9f, 0.8f, 0.0f,
             { STEER_HALF, STEER_HALF, STEER_HALF }, 0, 0.15f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0xC, 25.0f, 4.0f },
    /* 38 */ { 10000.0f, 3.4f, 20.0f, 3.4f, 0.0f, 0.0f, -3.0f, 0.95f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.07f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0xC, 250.0f, 4.0f },
    /* 39 */ { 10000.0f, 5.0f, 40.0f, 15.0f, 0.0f, 0.0f, 0.8f, 0.8f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.12f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0xC, 250.0f, 4.0f },
    /* 40 */ { 10000.0f, 0.95f, 20.0f, 3.0f, 0.0f, 0.0f, 0.8f, 0.95f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.11f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x2011D, 32.0f, 4.0f },
    /* 41 */ { 10.0f, 0.95f, 20.0f, 2.0f, 0.0f, 0.0f, 0.8f, 0.95f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.2f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x11D, 20.0f, 4.0f },
    /* 42 */ { 10000.0f, 1.0f, 20.0f, 20.0f, 0.0f, 0.0f, 0.5f, 0.995f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.3f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x104, 18.8f, 4.0f },
    /* 43 */ { 10000.0f, 1.0f, 20.0f, 6.0f, 0.0f, 0.0f, 0.5f, 0.8f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.3f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x6010C, 7.0f, 4.0f },
    /* 44 */ { 10.0f, 4.0f, 20.0f, 8.0f, 0.0f, 0.0f, 0.6f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_HALF }, 0, 0.6f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x4, 6.0f, 4.0f },
    /* 45 */ { 10.0f, 0.1f, 20.0f, 0.3f, 0.0f, 0.0f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.02f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x15, 5.0f, 4.0f },
    /* 46 */ { 10.0f, 0.2f, 20.0f, 3.0f, 0.0f, 0.0f, 0.9f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.02f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x4, 6.0f, 4.0f },
    /* 47 */ { 10.0f, 0.2f, 20.0f, 2.5f, 0.0f, 0.0f, 0.9f, 0.8f, 0.3f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.04f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x4, 6.0f, 4.0f },
    /* 48 */ { 10.0f, 3.0f, 20.0f, 6.0f, 0.0f, 0.0f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.2f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x15, 3.0f, 4.0f },
    /* 49 */ { 10.0f, 3.0f, 20.0f, 6.0f, 0.0f, 0.0f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.2f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x15, 3.0f, 4.0f },
    /* 50 */ { 10.0f, 0.2f, 20.0f, 0.4f, 0.0f, 0.0f, 0.5f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.05f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x15, 1.5f, 4.0f },
    /* 51 */ { 10.0f, 1.0f, 20.0f, 3.0f, 0.0f, 0.0f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_HALF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x104, 8.0f, 4.0f },
    /* 52 */ { 10.0f, 0.05f, 20.0f, 0.5f, 0.0f, 0.0f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.2f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x15, 3.0f, 4.0f },
    /* 53 */ { 10.0f, 1.0f, 20.0f, 3.0f, 0.0f, 0.0f, 0.8f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_HALF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x4, 8.0f, 4.0f },
    /* 54 */ { 10.0f, 0.05f, 20.0f, 0.5f, 0.0f, 0.0f, 0.9f, 0.8f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.2f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x115, 5.0f, 4.0f },
    /* 55 */ { 10.0f, 10.0f, 20.0f, 10.0f, 0.0f, 0.0f, -1.0f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 2.0f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x4, 8.0f, 4.0f },
    /* 56 */ { 10.0f, 0.8f, 20.0f, 5.0f, 0.0f, 0.0f, 0.85f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x15, 3.0f, 4.0f },
    /* 57 */ { 10.0f, 0.8f, 20.0f, 1.0f, 0.0f, 0.0f, 0.85f, 0.8f, 0.1f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.4f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x15, 3.0f, 4.0f },
    /* 58 */ { 10.0f, 0.05f, 20.0f, 0.5f, 0.0f, 0.0f, 0.9f, 0.8f, 0.0f,
             { STEER_OFF, STEER_HALF, STEER_OFF }, 0, 0.1f, 2.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
             0x11D, 7.0f, 4.0f },
};
/* 0 freezes every actor's motion (debug.c's pad combination toggles it). */
u8 gPhysicsOn = 1;
/* Selects actorCollideAndFall's ground-plane push-out and its slide on a
 * low-grip floor; nothing writes it. */
static s32 sLowGripSlide = 1;
/* The height of Glover's probe actor above him (physicsLateUpdate, player.c). */
f32 gProbeHeight = 3.0f;

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define VCOPY(d, s) { *(d) = *(s); }
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define ABS(x) ((x) > 0.0f ? (x) : -(x))

extern f32   sqrtf(f32 arg0);
extern f32   sinf(f32 arg0);
extern f32   cosf(f32 arg0);
extern s32   sprintf(void *buf, void *fmt, ...);

/* Forward declarations for functions defined in this file,
 * generated from the definitions so they cannot drift. */
__inline void modelUnlinkSprites(MdlNode *node, s32 release);
static void velRemovePush(f32 *vel, f32 *push);
static s32 actorCollideAndFall(Actor *actor);
static void actorMove(Actor *actor);
static s32 actorWarpUpdate(Actor *actor);
static void actorPushAlongHeadingXZ(Actor *pusher, Actor *actor, f32 accel, f32 maxSpeed);
static __inline void modelFreeSprites(MdlNode *node);
static void actorAccelOnSurfaceQuat(Actor *actor, Vec3f *normal, f32 accel, f32 maxSpeed, Quat *orient, s32 cap3D);

/* The "$Revision:" pair at the head of this object's .rodata (run 27); it
 * must stay ahead of everything that emits rodata (notes/STITCH_FREE.md). */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* Euler angles to a quaternion, one axis at a time in gEulerOrder's order.
 * `__inline`: out of line here and open-coded at the end of actorUpdate. */
__inline void eulerToQuat(Quat *q, f32 *angles) {
    Quat axis;
    Quat turn;
    s32 i;

    *q = gQuatIdentity;
    for (i = 0; i < 3; i++) {
        if (angles[gEulerOrder[i]] != 0.0f) {
            switch (gEulerOrder[i]) {
            case 0:
                axis.xyz.x = 1.0f;
                axis.xyz.y = 0.0f;
                axis.xyz.z = 0.0f;
                break;
            case 1:
                axis.xyz.x = 0.0f;
                axis.xyz.y = 1.0f;
                axis.xyz.z = 0.0f;
                break;
            case 2:
                axis.xyz.x = 0.0f;
                axis.xyz.y = 0.0f;
                axis.xyz.z = 1.0f;
                break;
            }
            axis.w = angles[gEulerOrder[i]];
            axisAngleToQuat(&turn, &axis);
            quatMul(q, q, &turn);
        }
    }
}

/* Is Glover, with the ball in hand, in one of the states that hold him in
 * place? `__inline`: out of line here and open-coded in actorTouchWarp. */
__inline s32 playerHoldsBall(void) {
    s16 state;

    if (gPlayer.letGoFrames == 0 && gBall.owner == &gPlayerActor) {
        state = gPlayerActor.stats->state;
        if (state == PLAYER_STATE_BALL || state == PLAYER_STATE_AIM_LONG) {
            return 1;
        }
        if (state == PLAYER_STATE_AIM_HIGH || state == 12) {
            return 1;
        }
        if (state == 14 || state == 15) {
            return 1;
        }
        if (state == 16 || state == 43) {
            return 1;
        }
        if (state == 33) {
            return 1;
        }
    }
    return 0;
}

void modelAllocSprites(MdlNode *node) {
    s32 i;
    Spr *spr;

    if (node->nSub > 0) {
        for (i = 0; i < node->nSub; i++) {
            spr = (Spr *)jalloc(sizeof(Spr), 1, "Obj_Sprite");
            spr->pic = node->sub[i].pic;
            spr->pos = gVec3Zero;
            if ((node->sub[i].flags & 8) == 0) {
                node->sub[i].flags |= 8;
                if (spr->pic->width == 0x10) {
                    node->sub[i].width = node->sub[i].width * 2;
                }
                if (spr->pic->height == 0x10) {
                    node->sub[i].height = node->sub[i].height * 2;
                }
            }
            spr->b = 0xFF;
            spr->g = 0xFF;
            spr->r = 0xFF;
            spr->a = 0x80;
            if (node->alpha < 0xFF) {
                spr->flags = SPR_FLAG_LATE;
            } else {
                spr->flags = 0;
            }
            spr->offsetX = -spr->pic->width / 2;
            spr->offsetY = -spr->pic->height / 2;
            sprLink(spr, 0);
            node->sub[i].spr = spr;
        }
    }
    if (node->child != 0) {
        modelAllocSprites(node->child);
    }
    if (node->next != 0) {
        modelAllocSprites(node->next);
    }
}

void actorListsInit(void) {
    gActors.count = 0;
    gActors.sentinel.next = gActors.sentinel.prev = &gActors.sentinel;
    gPlaneActorList.count = 0;
    gPlaneActorList.sentinel.planeNext = gPlaneActorList.sentinel.planePrev = &gPlaneActorList.sentinel;
    gActorSortList.count = 0;
    gActorSortList.sentinel.sortNext = gActorSortList.sentinel.sortPrev = &gActorSortList.sentinel;
    gActorSortList.sentinel.eyeDistSq = 0.0f;
}

void actorSortInsert(Actor *actor) {
    Actor *at;

    if (gActorSortList.count != 0) {
        for (at = &gActorSortList.sentinel; at != gActorSortList.sentinel.sortPrev; at = at->sortNext) {
            if (actor->eyeDistSq < at->eyeDistSq) {
                break;
            }
        }
    } else {
        at = &gActorSortList.sentinel;
    }
    gActorSortList.count += 1;
    actor->sortNext = at;
    actor->sortPrev = at->sortPrev;
    at->sortPrev->sortNext = actor;
    at->sortPrev = actor;
}

void actorLink(Actor *actor) {
    Actor *before;
    Actor *head;
    MdlNode *root;

    before = gActors.sentinel.next;
    if (actor->next == 0) {
        if ((actor->flags & ACTOR_FLAG_NO_PLANES) == 0) {
            head = gPlaneActorList.sentinel.planeNext;
            gPlaneActorList.count += 1;
            actor->planeNext = head;
            actor->planePrev = head->planePrev;
            head->planePrev->planeNext = actor;
            head->planePrev = actor;
        }
        if (actor->model != 0) {
            root = actor->model->root;
            if ((root->flags.h.h32 & 2) != 0) {
                before = &gActors.sentinel;
            }
            if (root != 0) {
                modelAllocSprites(root);
            }
        }
        gActors.count += 1;
        actor->next = before;
        actor->prev = before->prev;
        before->prev->next = actor;
        before->prev = actor;
    }
}

/* Recompute the actor's bounding radius from its collision spheres: the
 * farthest reach of any sphere, measured from the actor for spheres flagged
 * 0x10 (which are in world space) and from the origin for the rest. VSUB's
 * pointer form is the ROM's operand order (notes/matching/actor.md). */
void actorUpdateRadius(Actor *actor) {
    Vec3f offset;
    f32 max;
    f32 reach;
    s32 i;

    max = 0.0f;
    for (i = 0; i < actor->col->sphereCount; i++) {
        if (actor->col->spheres[i].flags & HIT_ABSOLUTE) {
            VSUB(&offset, &actor->pos, &actor->col->spheres[i].pos);
            reach = sqrtf(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
        } else {
            reach = sqrtf(actor->col->spheres[i].pos.x * actor->col->spheres[i].pos.x +
                      actor->col->spheres[i].pos.y * actor->col->spheres[i].pos.y +
                      actor->col->spheres[i].pos.z * actor->col->spheres[i].pos.z);
        }
        reach += actor->col->spheres[i].radius;
        if (max < reach) {
            max = reach;
        }
    }
    actor->radius = max;
}

/* Unlink every sprite of a model tree from the draw list, and with release set
 * free them too. `__inline`: the ROM has this out of line
 * here and also open-coded once in actorUnlink, with the release test folded
 * away and the two recursive calls left as calls. */
__inline void modelUnlinkSprites(MdlNode *node, s32 release) {
    s32 i;

    if (node->sub != 0) {
        for (i = 0; i < node->nSub; i++) {
            if (node->sub[i].spr != 0) {
                sprUnlink(node->sub[i].spr);
            }
            if (release != 0) {
                jfree(&node->sub[i].spr);
            }
        }
    }
    if (node->child != 0) {
        modelUnlinkSprites(node->child, release);
    }
    if (node->next != 0) {
        modelUnlinkSprites(node->next, release);
    }
}

/* Take an actor off the two lists actorLink put it on and unlink its
 * model's sprites. */
void actorUnlink(Actor *actor) {
    if (actor->next != 0) {
        actor->prev->next = actor->next;
        actor->next->prev = actor->prev;
        gActors.count -= 1;
        actor->next = 0;
    }
    if (actor->planeNext != 0) {
        actor->planePrev->planeNext = actor->planeNext;
        actor->planeNext->planePrev = actor->planePrev;
        gPlaneActorList.count -= 1;
        actor->planeNext = 0;
    }
    if (actor->model != 0) {
        if (actor->model->root != 0) {
            modelUnlinkSprites(actor->model->root, 0);
        }
    }
}

/* Add push to vel where they oppose; otherwise take, per axis, whichever is
 * larger in push's direction. `__inline`: platCarry carries a copy. */
__inline void velAddPush(f32 *vel, f32 *push) {
    s32 i;

    if (vel[0] * push[0] + vel[1] * push[1] + vel[2] * push[2] < 0.0f) {
        vel[0] += push[0];
        vel[1] += push[1];
        vel[2] += push[2];
    } else {
        for (i = 0; i < 3; i++) {
            if ((0.0f < push[i] && vel[i] < push[i]) || (push[i] < 0.0f && push[i] < vel[i])) {
                vel[i] = push[i];
            }
        }
    }
}

/* The counterpart: subtract push from vel, cancelling any axis on which
 * vel already runs past push in push's direction. */
static void velRemovePush(f32 *vel, f32 *push) {
    s32 i;

    if (vel[0] * push[0] + vel[1] * push[1] + vel[2] * push[2] < 0.0f) {
        vel[0] -= push[0];
        vel[1] -= push[1];
        vel[2] -= push[2];
    } else {
        for (i = 0; i < 3; i++) {
            if ((0.0f < push[i] && vel[i] < push[i]) || (push[i] < 0.0f && push[i] < vel[i])) {
                vel[i] = 0.0f;
            } else {
                vel[i] -= push[i];
            }
        }
    }
}

/* The velocity a platform imparts to something at point `at`: stored into
 * out (with store set) or added to it.  A platform with no pull just hands over its own
 * motion, turned by its orientation when it has a parent; one with a pull
 * (Plat.pull) drags toward (positive) or away from its centre on the ground
 * plane, never faster than the pull and never past the centre. */
void platVelocityAt(Vec3f *out, Plat *plat, Vec3f *at, s32 store) {
    Vec3f v;
    f32 len;

    if (plat->pull == 0.0f) {
        if (plat->spin != 0) {
            vec3RotateQuat(&v, &plat->carry, &plat->act.orient);
        } else {
            v = plat->carry;
        }
    } else {
        vecXZAdd(&v, &plat->act.pos, &plat->carry);
        vecXZSub(&v, &v, at);
        len = sqrtf(v.x * v.x + v.z * v.z);
        if (len == 0.0f) {
            return;
        }
        v.x *= 1.0f / len;
        v.z *= 1.0f / len;
        if (0.0f < plat->pull) {
            len = (plat->pull < len) ? plat->pull : len;
        } else {
            len = (plat->pull < -len) ? -len : plat->pull;
        }
        v.x *= len;
        v.z *= len;
        v.y = 0.0f;
    }
    if (store != 0) {
        *out = v;
    } else {
        out->x += v.x;
        out->y += v.y;
        out->z += v.z;
    }
}

/* One frame of an actor: unlink it when liveState is 2 (re-arming an enemy);
 * otherwise the squash pulse, the speed caps, the collision spheres eased to
 * their target radius, the ride on a platform (platCarry), warp triggers,
 * the move, gravity and collision (actorCollideAndFall), the slide down a
 * slope too steep to stand on, the on-ground flag, Glover's last standing
 * place, and the orientation rebuilt from the Euler angles.
 *
 * platCarry is called here before anything declares it, and must be: with
 * its prototype in scope its u8 argument is narrowed and the function
 * changes. No header may declare it. Spellings: notes/matching/actor.md. */
void actorUpdate(Actor *actor) {
    f32 len;
    f32 lim;
    s32 i;
    s32 j;

    if (actor->pos.y < -10000.0f) {
        actor->pos.y = -10000.0f;
    }
    if (actor->liveState == 2) {
        actor->liveState = 0;
        actorUnlink(actor);
        if (actor->stats != NULL && actor->stats->enemyIndex != -1 &&
            gNmes[actor->stats->enemyIndex].ai.effectTime[NME_EFFECT_FROG] != 0) {
            nmeFreeModel(actor, NME_NMEFROG);
            objFind(&actor->model, crcString(gNmeModelNames[gNmes[actor->stats->enemyIndex].actor.kind]),
                          gNmeModelNames[gNmes[actor->stats->enemyIndex].actor.kind], 1);
            gNmes[actor->stats->enemyIndex].ai.flags &= ~NME_FLAG_FROG;
            nmeChangeType(&gNmes[actor->stats->enemyIndex], actor->kind);
            nmeSetStep(&gNmes[actor->stats->enemyIndex], 0, 1);
            actor->anim->frame = 1.0f;
            actor->liveState = 0;
            actorUnlink(actor);
            gNmes[actor->stats->enemyIndex].ai.effectTime[NME_EFFECT_FROG] = 0;
        }
        return;
    }
    if (actor->stats != NULL && actor->stats->squash.f != 0.0f) {
        if (actor->stats->squashFrame >= 0) {
            if (actor->beh->squashFreq > 0.0f) {
                len = sineWave(actor->beh->squashFreq, actor->beh->squashFreq * 1.570796327 + actor->stats->squashFrame * 10, 0);
            } else {
                len = sineWave(-actor->beh->squashFreq,
                                  actor->beh->squashFreq * -0.5235987756666667 + actor->stats->squashFrame * 10, 0);
            }
            actor->stats->squash.f *= actor->beh->squashDecay;
            if (actor->stats->squashFrame++ >= 5 && actor->stats->squash.f < actor->beh->squashStop) {
                actor->stats->squash.f = 0.0f;
                actor->stats->stretchXZ = 1.0f;
                actor->stats->stretchY = 1.0f;
            } else {
                len *= actor->stats->squash.f;
                actor->stats->stretchXZ = len + 1.0f;
                actor->stats->stretchY = 1.0f - len;
            }
        } else {
            j = 0;
            for (i = 0; i < 2; i++) {
                (&actor->stats->stretchXZ)[i] -= ((&actor->stats->stretchXZ)[i] - 1.0f) / 2.0f;
                if (ABS((&actor->stats->stretchXZ)[i] - 1.0f) < 0.01) {
                    j++;
                }
            }
            if (j == 2) {
                actor->stats->squash.f = 0.0f;
                actor->stats->stretchXZ = 1.0f;
                actor->stats->stretchY = 1.0f;
            }
        }
    }
    actor->prevVel = actor->vel;
    if ((actor->flags & ACTOR_FLAG_CAP_3D) || (!(actor->flags & ACTOR_FLAG_NO_SPEED_CAP) && actor->kind == ACTOR_KIND_PROJECTILE)) {
        len = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y + actor->vel.z * actor->vel.z);
        if (actor->beh->maxSpeed < len) {
            actor->vel.x *= actor->beh->maxSpeed / len;
            actor->vel.y *= actor->beh->maxSpeed / len;
            actor->vel.z *= actor->beh->maxSpeed / len;
        }
    } else if (!(actor->flags & ACTOR_FLAG_NO_SPEED_CAP)) {
        len = sqrtf(actor->vel.x * actor->vel.x + actor->vel.z * actor->vel.z);
        if (actor->beh->maxSpeed < len) {
            actor->vel.x *= actor->beh->maxSpeed / len;
            actor->vel.z *= actor->beh->maxSpeed / len;
        }
    }
    if (actor->col != NULL) {
        for (j = 0; j < actor->col->sphereCount; j++) {
            if (actor->col->spheres[j].targetRadius != actor->col->spheres[j].radius) {
                actor->col->spheres[j].radius +=
                    MIN(MAX(-actor->beh->sphereRate, (actor->col->spheres[j].targetRadius - actor->col->spheres[j].radius) / 4.0f),
                        actor->beh->sphereRate);
            }
        }
        platCarry(&actor->pos, &actor->carryPos, &actor->vel, &actor->rot, &actor->targetRot, &actor->orient,
                      actor->beh->steer[1], actor->flags, actor->col->plats[0], actor->col->plats[1]);
        actor->col->contactFlags = 0;
    }
    if (actor->stats != NULL && actor->stats->warp != NULL && actor->kind != ACTOR_KIND_PROJECTILE && actorWarpUpdate(actor)) {
        return;
    }
    if (actor == &gPlayerActor && gPlayer.catapult != NULL && gPlayer.catapult->cat->launchTimer > 0) {
        if (gPlayerActor.stats->state == PLAYER_STATE_BALL) {
            gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
        } else {
            gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
        }
    }
    actorMove(actor);
    actorCollideAndFall(actor);
    if ((actor->flags & ACTOR_FLAG_CAP_3D) || actor->kind == ACTOR_KIND_PROJECTILE) {
        len = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y + actor->vel.z * actor->vel.z);
        if (!(actor->flags & ACTOR_FLAG_NO_SPEED_CAP) && actor->beh->maxSpeed < len) {
            actor->vel.x *= actor->beh->maxSpeed / len;
            actor->vel.y *= actor->beh->maxSpeed / len;
            actor->vel.z *= actor->beh->maxSpeed / len;
        }
    } else {
        len = sqrtf(actor->vel.x * actor->vel.x + actor->vel.z * actor->vel.z);
        if (!(actor->flags & ACTOR_FLAG_NO_SPEED_CAP) && actor->beh->maxSpeed < len) {
            actor->vel.x *= actor->beh->maxSpeed / len;
            actor->vel.z *= actor->beh->maxSpeed / len;
        }
    }
    if ((actor != &gPlayerActor || gPlayerActor.stats->state != PLAYER_STATE_SLIDE) && (actor->flags & ACTOR_FLAG_HIT_WORLD)) {
        if (len < actor->beh->minSpeed * 1.5 &&
            (len == 0.0f || actor->damping < actor->beh->damping ||
             (actor->col->planes[0] != NULL && gSurfTypes[actor->col->planes[0]->surf].slopeDiv != 1.0f &&
              actor != &gPlayerActor))) {
            if (actor->col->planes[0] != NULL) {
                lim = actor->beh->minSpeed / gSurfTypes[actor->col->planes[0]->surf].minSpeedDiv;
                if (len < lim * 1.5 &&
                    1.0f - (1.0f - actor->beh->slopeLimit) / gSurfTypes[actor->col->planes[0]->surf].slopeDiv <
                        actor->col->planes[0]->n.y &&
                    actor->col->isFloor[0] == 1) {
                    if (len < lim) {
                        VSUB(&actor->vel, &gVec3Zero, &actor->col->planes[0]->n);
                        VSCALE(&actor->vel, gGravity);
                    } else {
                        VSCALE(&actor->vel, 0.95);
                    }
                }
            }
        }
    }
    if (!(actor->flags & ACTOR_FLAG_NO_SPEED_CAP) && 15.0 < actor->vel.y) {
        actor->vel.y = 15.0f;
    }
    actor->speed = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y + actor->vel.z * actor->vel.z);
    if (actor == &gPlayerActor && (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) && gPlayerActor.col->planes[0] != NULL) {
        gPlayerActor.col->onGround = 1;
    } else if (actor->col != NULL) {
        actor->col->wasOnGround = actor->col->onGround;
        if (actor->flags & ACTOR_FLAG_HIT_WORLD) {
            actor->col->onGround = 0;
            i = 0;
            if (actor->col->planes[0] == NULL && (actor->col->contactFlags & 2)) {
                actor->col->onGround = 1;
            } else {
                while ((actor->col->planes[i] != NULL) & (i < 4)) {
                    if (actor->col->planes[i]->n.y < 0.75 &&
                        gSurfTypes[actor->col->planes[i]->surf].grip >= 1.0f) {
                        i++;
                    } else {
                        actor->col->onGround = 1;
                        break;
                    }
                }
            }
            if (actor == &gPlayerActor) {
                if (((gPlayerActor.stats->state != PLAYER_STATE_SLIDE) & (gPlayerActor.stats->state != PLAYER_STATE_SKID)) && gPlayer.otherGlove == 0 &&
                    (gPlayerActor.col->planes[0] == NULL ||
                     gSurfTypes[gPlayerActor.col->planes[0]->surf].slip <= 1.0f)) {
                    gPlayerActor.damping *= 0.99;
                }
                if (gPlayerActor.col->onGround == 0 && gPlayerActor.col->contactFlags != 0 &&
                    vec3DistSq(&gPlayerActor.pos, &gPlayerActor.prevPos) < 0.01) {
                    gPlayerActor.col->onGround = 1;
                }
            }
        } else {
            actor->col->onGround = 0;
        }
    }
    if (actor->stats != NULL && actor->col != NULL && actor->stats->warp != NULL) {
        actor->col->onGround = 0;
        actor->col->contactFlags = 0;
    }
    if (actor == &gPlayerActor && gPlayerActor.stats->state != PLAYER_STATE_SLIDE && gPlayerActor.col->onGround != 0) {
        if (gPlayerActor.col->planes[0] != NULL &&
            gPlayer.unk4A8.x * gPlayerActor.col->planes[0]->n.x +
                    gPlayer.unk4A8.z * gPlayerActor.col->planes[0]->n.z <
                0.0f) {
            vecXZAccScaled(&actor->vel, &gPlayerActor.col->planes[0]->n, -gGravity);
        }
        if (gPlayerActor.stats->state != PLAYER_STATE_HURT && gPlayer.stateFrames >= 3 && gPlayerActor.stats->unk0B == 0) {
            gPlayer.unk4CC = gPlayerActor.col->plats[0];
            if (gPlayerActor.col->plats[0] != NULL) {
                VSUB(&gPlayer.unk4C0, &gPlayerActor.pos, &gPlayerActor.col->plats[0]->act.pos);
            } else {
                gPlayer.unk4C0 = gPlayerActor.pos;
            }
        }
    }
    if (gPhysicsOn == 0) {
        actor->vel.x = actor->vel.y = actor->vel.z = 0.0f;
        actor->speed = 0.0f;
    }
    if (!(actor->flags & ACTOR_FLAG_SPIN)) {
        eulerToQuat(&actor->orient, &actor->rot.x);
    }
}
/* Collision and gravity for one actor; returns 1 when it slid on a slippery
 * floor. Under HIT_ACTORS / HIT_WORLD it re-finds what it touches (and rolls
 * it under ACTOR_FLAG_ROLL); under ACTOR_FLAG_GRAVITY it falls, or is pushed
 * out along the planes it stands on. Spellings: notes/matching/actor.md. */
static s32 actorCollideAndFall(Actor *actor) {
    Vec3f onPlane;
    Vec3f push;
    Vec3f v;
    s32 ret = 0;
    s32 pushes = 0;
    s32 i;
    s32 pushOut;
    f32 grav;
    f32 minY;
    f32 d;

    if (actor->flags & (ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD)) {
        actor->speed = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y + actor->vel.z * actor->vel.z);
        actor->col->plats[1] = actor->col->plats[0];
        actor->col->plats[0] = NULL;
        actor->col->plats[3] = actor->col->plats[2];
        actor->col->plats[2] = 0;
        if (actor->stats != NULL) {
            actor->stats->unk0B = 0;
        }
        actor->col->contactFlags = 0;
        actorPlaceSpheres(actor);
        actorUpdateRadius(actor);
        if (actor->flags & ACTOR_FLAG_HIT_WORLD) {
            actorCollideWorld(actor);
        }
        if (actor->flags & ACTOR_FLAG_HIT_ACTORS) {
            actorCollideActors(actor);
        }
        if (actor->flags & ACTOR_FLAG_ROLL) {
            if (actor->kind == ACTOR_KIND_BALL) {
                if (gPlayer.catapult == NULL) {
                    if ((gPlayerActor.stats->state != PLAYER_STATE_AIM_HIGH) & (gPlayerActor.stats->state != PLAYER_STATE_ON_BALL)) {
                        if (actor->col->planes[0] != NULL) {
                            actorRoll(actor, 0.0f, 0.0f);
                        } else if (actor->col->contactFlags != 0) {
                            actorRoll(actor, actor->vel.x, actor->vel.z);
                        }
                    }
                }
            } else {
                actorRollWithPlatform(actor);
            }
        }
        if (actor == &gPlayerActor) {
            if (gPlayer.catapult != NULL && gPlayer.catapult->cat->launchTimer > 0) {
                if (gPlayerActor.stats->state == PLAYER_STATE_BALL) {
                    gBall.col->plats[0] = gPlayerActor.col->plats[0] = gPlayer.catapult;
                } else {
                    gPlayerActor.col->plats[0] = gPlayer.catapult;
                }
            }
            if (gPlayer.unk4BC != NULL) {
                gPlayerActor.col->plats[0] = gPlayer.unk4BC;
            }
            if (gPlayer.unk4D0 != NULL) {
                actor->col->plats[0] = gPlayer.unk4D0;
            }
        }
    }
    if (actor->flags & ACTOR_FLAG_GRAVITY) {
        if (gPhysicsOn != 1) {
            return ret;
        }
        if (actor->flags & ACTOR_FLAG_HALF_GRAVITY) {
            grav = gGravity / 2.0f;
        } else {
            grav = gGravity;
        }
        if (actor->flags & ACTOR_FLAG_NO_SPEED_CAP) {
            minY = -100000.0f;
        } else if (!(actor->flags & 0x200000) && actor->stats != NULL && actor->stats->waterState != WATER_OUT) {
            minY = -3.75f;
            grav /= 2.5;
        } else {
            minY = -15.0f;
        }
        if (actor == &gBall) {
            if (gBallState.state == BALL_STATE_INSIDE) {
                actorUpdateRadius(actor);
                actor->pos.x += actor->owner->pos.x;
                actor->pos.y += actor->owner->pos.y;
                actor->pos.z += actor->owner->pos.z;
                actor->pos.x -= actor->owner->prevPos.x;
                actor->pos.y -= actor->owner->prevPos.y;
                actor->pos.z -= actor->owner->prevPos.z;
                d = actor->owner->radius - 3.5;
                d -= actor->owner->stats->squash.f * 16.0f;
                actorConfineToSphere(actor, &actor->owner->pos,
                              d);
                actorRoll(actor, actor->vel.x, actor->vel.z);
            }
            for (i = 0; i < actor->col->sphereCount; i++) {
                if (actor->col->planes[i] != NULL && actor->col->sphereIdx[i] != 0) {
                    VSUB(&v, &actor->pos, &actor->col->points[i]);
                    if (actor->col->isFloor[i] != 0) {
                        if (i == 0) {
                            v.x *= actor->col->planes[0]->n.y * gGravity / 15.0f;
                            v.y *= actor->col->planes[0]->n.y * gGravity / 15.0f;
                            v.z *= actor->col->planes[0]->n.y * gGravity / 15.0f;
                            vecXZAddTo(&actor->vel, &v);
                        }
                    } else {
                        v.x *= actor->speed * gGravity / 20.0f;
                        v.y *= actor->speed * gGravity / 20.0f;
                        v.z *= actor->speed * gGravity / 20.0f;
                        vecXZAddTo(&actor->vel, &v);
                        actorRoll(actor, actor->vel.x, actor->vel.z);
                    }
                }
            }
        }
        if (actor->col == NULL) {
            d = MAX(actor->vel.y - grav, minY);
            actor->vel.y = d;
            return 0;
        }
        for (i = 0; i < 4; i++) {
            if (actor->col->planes[i] != NULL && actor->col->planes[i]->n.y > 0.0f &&
                (actor->col->isFloor[i] == 1 || actor->beh->bounce == 0.0f)) {
                break;
            }
        }
        if (actor == &gPlayerActor && (gPlayerActor.flags & ACTOR_FLAG_HIT_WORLD) && gPlayer.unk4E4 != NULL) {
            if (gPads[gPadPort].stickMag == 0.0f && gPlayerActor.col->planes[0] != NULL) {
                vec3AddScaled(&actor->vel, &gVec3Zero, (Vec3f *)gPlayer.unk4E4, -gGravity);
                return ret;
            }
            vec3AccScaled(&gPlayerActor.vel, (Vec3f *)gPlayer.unk4E4, -gGravity);
        } else if (i == 4 || !(actor->flags & ACTOR_FLAG_HIT_WORLD)) {
            d = MAX(actor->vel.y - grav, minY);
            actor->vel.y = d;
        } else {
            if (sLowGripSlide != 0) {
                if (actor->col->planes[0] != NULL && gSurfTypes[actor->col->planes[0]->surf].grip < 1.0f) {
                    if (sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y + actor->vel.z * actor->vel.z) <
                        actor->beh->minSpeed) {
                        vec3AccScaled(&actor->vel, &actor->col->planes[0]->n, -grav);
                    }
                    ret = 1;
                    if ((actor == &gPlayerActor && gPads[gPadPort].stickMag != 0.0f) ||
                        (actor == &gBall &&
                         ((gPlayerActor.stats->state == PLAYER_STATE_BALL) | (gPlayerActor.stats->state == PLAYER_STATE_ON_BALL)) &&
                         gPads[gPadPort].stickMag != 0.0f)) {
                    } else {
                        actor->vel.y = MAX(actor->vel.y - grav / 2.0f, minY);
                    }
                } else {
                    actor->vel.y = MAX(actor->vel.y - grav, minY);
                }
            }
            push.x = push.y = push.z = 0.0f;
            for (i = 0; i < 4; i++) {
                if (actor->col->planes[i] != NULL && actor->col->planes[i]->n.y > 0.0f &&
                    (actor->col->isFloor[i] == 1 || actor->beh->bounce == 0.0f)) {
                    if (gSurfTypes[actor->col->planes[i]->surf].grip < 1.0f ||
                        (actor == &gPlayerActor && gPlayerActor.stats->state == PLAYER_STATE_SLIDE) ||
                        actor->col->planes[i]->n.y <=
                            1.0f - (1.0f - actor->beh->slopeLimit) / gSurfTypes[actor->col->planes[i]->surf].slopeDiv) {
                        pushOut = 1;
                    } else if (actor->vel.y > 0.0f) {
                        pushOut = 1;
                    } else {
                        pushOut = 0;
                    }
                    if (pushOut) {
                        VADD(&v, &actor->pos, &gSphereOffset[actor->col->sphereIdx[i]]);
                        d = -(v.x * actor->col->planes[i]->n.x +
                              (v.y - grav) * actor->col->planes[i]->n.y +
                              v.z * actor->col->planes[i]->n.z + actor->col->planes[i]->d);
                        onPlane.x = v.x + d * actor->col->planes[i]->n.x;
                        if ((actor == &gPlayerActor && gPads[gPadPort].stickMag != 0.0f &&
                             gPlayerActor.stats->state != PLAYER_STATE_SLIDE) ||
                            (actor == &gBall &&
                             ((gPlayerActor.stats->state == PLAYER_STATE_BALL) | (gPlayerActor.stats->state == PLAYER_STATE_ON_BALL)) &&
                             gPads[gPadPort].stickMag != 0.0f)) {
                            onPlane.y = v.y - grav * 0.65 * gSurfTypes[actor->col->planes[i]->surf].grip +
                                     d * actor->col->planes[i]->n.y;
                        } else {
                            onPlane.y = v.y - grav * gSurfTypes[actor->col->planes[i]->surf].grip +
                                     d * actor->col->planes[i]->n.y;
                        }
                        onPlane.z = v.z + d * actor->col->planes[i]->n.z;
                        VSUB(&v, &onPlane, &actor->col->points[i]);
                        if (v.y < 0.0f) {
                            pushes++;
                            push.x += v.x;
                            push.y += v.y;
                            push.z += v.z;
                        }
                    }
                }
            }
            if (pushes == 0) {
                return ret;
            }
            if (sLowGripSlide != 0) {
                vecXZAccScaled(&actor->vel, &push, 1.0 / (f32)pushes);
                return ret;
            }
            vec3AccScaled(&actor->vel, &push, 1.0 / (f32)pushes);
        }
    }
    return ret;
}
/* One tick of an actor's motion: move by the velocity, damp each axis, then
 * turn -- by the spin under ACTOR_FLAG_SPIN, otherwise each Euler angle by
 * its own rate, steering toward its target where the behaviour asks for it.
 * Spellings: notes/matching/actor.md. */
static void actorMove(Actor *actor) {
    Quat turn;
    s32 i;

    for (i = 0; i < 3; i++) {
        (&actor->prevPos.x)[i] = (&actor->pos.x)[i];
        (&actor->pos.x)[i] += (&actor->vel.x)[i];
        if (actor->col != 0 && actor->col->planes[0] == 0 &&
            (actor->kind != ACTOR_KIND_PROJECTILE || (actor->flags & 0x200000)) && actor->kind != 0) {
            (&actor->vel.x)[i] *= 1.0f - (1.0f - actor->beh->damping) / 4.0f;
        } else if (i == 1 && !(actor->flags & ACTOR_FLAG_CAP_3D)) {
            (&actor->vel.x)[i] *= actor->beh->damping;
        } else if (actor->col != 0 && actor->col->planes[0] != 0) {
            (&actor->vel.x)[i] *=
                1.0f - (1.0f - actor->damping) / ((gSurfTypes[actor->col->planes[0]->surf].slip < 1.0f)
                                                   ? 1.0f
                                                   : gSurfTypes[actor->col->planes[0]->surf].slip);
        } else {
            (&actor->vel.x)[i] *= actor->damping;
        }
    }
    if (actor->flags & ACTOR_FLAG_SPIN) {
        axisAngleToQuat(&turn, &actor->spin);
        quatMul(&actor->orient, &turn, &actor->orient);
        actor->spin.w *= actor->beh->spinDamping;
    } else {
        for (i = 0; i < 3; i++) {
            (&actor->rot.x)[i] += actor->rotVel[i];
            (&actor->rot.x)[i] = angleWrap((&actor->rot.x)[i]);
            if (actor->beh->steer[i] != STEER_OFF) {
                actorSteerAngle(actor, i);
            }
            actor->rotVel[i] *= actor->beh->spinDamping;
            if (gPhysicsOn == 0) {
                actor->rotVel[i] = 0.0f;
            }
        }
    }
}

/* An actor with an armed trigger (stats->warp) is teleported: it shrinks
 * over warpTimer frames, is moved (onto the trigger's platform, swapped with
 * the other of Glover and the ball, or to the trigger's point) with the
 * camera dragged along, and grows back. Returns 1 while shrinking.
 * Spellings (the spark loop, the jitter variable): notes/matching/actor.md. */
static s32 actorWarpUpdate(Actor *actor) {
    Vec3f pos;
    Tele *trig;
    s32 i;
    s32 jitter;

    if (actor->stats == 0) {
        return 0;
    }
    if (actor->stats->warp != 0) {
        for (i = 0; i < 1; i++) {
            pos = actor->pos;
            jitter = randInt(31) - 15;
            pos.x += jitter;
            jitter = randInt(31) - 15;
            pos.y += jitter;
            jitter = randInt(31) - 15;
            pos.z += jitter;
            pclSpawn(PCL_BSTAR, &pos, &gVec3Zero, 0, 0);
        }
        if (actor->stats->warpTimer == 0) {
            trig = actor->stats->warp;
            actor->stats->warpTimer = -trig->growFrames;
            if (actor->stats->warpTimer == 0) {
                if (actor == &gBall) {
                    gBall.scale.x = gBall.scale.y = gBall.scale.z =
                        gBall.col->spheres[0].radius * 0.05 / 9.0;
                } else {
                    actor->scale.x = actor->scale.y = actor->scale.z = 0.05f;
                }
                actor->stats->warp = 0;
            }
            if (trig->plat != 0) {
                if (trig->plat->spin != 0) {
                    if (trig->plat->spin->angle.y != 0.0f) {
                        vec3RotateY(&pos, &trig->pos, trig->plat->spin->angle.y);
                    } else if (trig->plat->spin->angle.x != 0.0f) {
                        vec3RotateAxis(&pos, &trig->pos, trig->plat->spin->angle.x, AXIS_X);
                    } else if (trig->plat->spin->angle.z != 0.0f) {
                        vec3RotateAxis(&pos, &trig->pos, trig->plat->spin->angle.z, AXIS_Z);
                    }
                    actor->pos.x = pos.x + trig->plat->act.pos.x;
                    actor->pos.y = pos.y + trig->plat->act.pos.y;
                    actor->pos.z = pos.z + trig->plat->act.pos.z;
                } else {
                    actor->pos.x = trig->pos.x + trig->plat->act.pos.x;
                    actor->pos.y = trig->pos.y + trig->plat->act.pos.y;
                    actor->pos.z = trig->pos.z + trig->plat->act.pos.z;
                }
                if (trig->flags & TRIG_ONTO_PLAT) {
                    actor->col->plats[1] = actor->col->plats[0] = trig->plat;
                    if (trig->plat->str != 0) {
                        actor->pos.y = trig->plat->act.pos.y +
                                        trig->plat->halfExt.y * trig->plat->act.scale.y / trig->plat->str->a.y;
                    } else {
                        actor->pos.y = trig->plat->act.pos.y + trig->plat->halfExt.y;
                    }
                }
            } else if (trig->flags & TRIG_SWAP) {
                if (actor == &gPlayerActor) {
                    pos = gBall.pos;
                    gBall.pos = gPlayerActor.pos;
                    gPlayerActor.pos = pos;
                    gBall.stats->warpTimer = -trig->growFrames;
                    gBall.stats->warp = trig;
                    gBall.col->spheres[0].radius = gBall.col->spheres[0].targetRadius = 0.0f;
                } else if (actor == &gBall) {
                    pos = gBall.pos;
                    gBall.pos = gPlayerActor.pos;
                    gPlayerActor.pos = pos;
                    gPlayerActor.stats->warpTimer = -trig->growFrames;
                    gPlayerActor.stats->warp = trig;
                    gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = 0.0f;
                }
            } else {
                actor->pos = trig->pos;
            }
            if (gCamera.follow == &actor->pos) {
                gCamEye.pos.x += actor->pos.x;
                gCamEye.pos.y += actor->pos.y;
                gCamEye.pos.z += actor->pos.z;
                gCamEye.pos.x -= actor->prevPos.x;
                gCamEye.pos.y -= actor->prevPos.y;
                gCamEye.pos.z -= actor->prevPos.z;
                gCamera.lookAt.pos.x += actor->pos.x;
                gCamera.lookAt.pos.y += actor->pos.y;
                gCamera.lookAt.pos.z += actor->pos.z;
                gCamera.lookAt.pos.x -= actor->prevPos.x;
                gCamera.lookAt.pos.y -= actor->prevPos.y;
                gCamera.lookAt.pos.z -= actor->prevPos.z;
            }
            if (trig->flags & TRIG_STOP) {
                actor->vel.x = actor->vel.y = actor->vel.z = 0.0f;
            }
            actor->pos.y += actor->radius;
            actor->prevPos = actor->pos;
            sfxPlayAt(SFX_WARP_OUT, &actor->pos, 100, 0x80);
            if (actor == &gPlayerActor) {
                powerUpEnd(POWERUP_STICKY);
            }
            return 0;
        }
        if (actor->stats->warpTimer > 0) {
            actor->stats->warpTimer--;
            if (actor == &gBall) {
                gBall.scale.x = gBall.scale.y = gBall.scale.z =
                    (f32)(gBall.stats->warpTimer * 0.05 * gBall.col->spheres[0].radius) /
                    (gBall.stats->warp->shrinkFrames * 9.0);
            } else {
                actor->scale.x = actor->scale.y = actor->scale.z =
                    (f32)(actor->stats->warpTimer * 0.05) / actor->stats->warp->shrinkFrames;
            }
            return 1;
        }
        actor->stats->warpTimer++;
        if (actor == &gBall) {
            gBall.scale.x = gBall.scale.y = gBall.scale.z =
                (f32)((gBall.stats->warp->growFrames + gBall.stats->warpTimer) * 0.05 *
                      gBall.col->spheres[0].radius) /
                (gBall.stats->warp->growFrames * 9.0);
        } else {
            actor->scale.x = actor->scale.y = actor->scale.z =
                (f32)(actor->stats->warp->growFrames + actor->stats->warpTimer) * 0.05 / actor->stats->warp->growFrames;
        }
        if (actor->stats->warpTimer == 0) {
            if (actor == &gBall) {
                gBall.scale.x = gBall.scale.y = gBall.scale.z =
                    gBall.col->spheres[0].radius * 0.05 / 9.0;
            } else {
                actor->scale.x = actor->scale.y = actor->scale.z = 0.05f;
            }
            actor->stats->warp = 0;
        }
    }
    return 0;
}

/* Carry a position with the platform it stands on (standOn) or hangs from
 * (hangFrom): the platform's pull (platVelocityAt), its own and its parents'
 * movement since last frame, then its turn about its origin applied to the
 * position, the velocity, and the facing or orientation. A platform with a
 * catapult or flags 0xA000 turns about all three axes, any other about the
 * one axis that changed. Called unprototyped from actorUpdate (see there);
 * spellings: notes/matching/actor.md. */
void platCarry(Vec3f *pos, Vec3f *carryPos, Vec3f *vel, Vec3f *rot, Vec3f *targetRot, Quat *orient,
                   u8 steerY, s32 flags, Plat *standOn, Plat *hangFrom) {
    f32 flat[3];
    Quat turn;
    Vec3f rel;
    Vec3f push;
    Plat *plat;
    Plat *parent;
    f32 len;
    f32 ang;
    s32 n;
    s32 axis;
    s32 i;

    if (standOn != 0 && (standOn->flags & PLAT_FLAG_CARRIES)) {
        if (standOn->spin != 0) {
            rel.x = pos->x - standOn->act.pos.x;
            rel.y = pos->y - standOn->act.pos.y;
            rel.z = pos->z - standOn->act.pos.z;
            vec3RotateY(&rel, &rel, standOn->spin->angle.y - standOn->spin->prevAngle.y);
            carryPos->x = rel.x + standOn->act.pos.x;
            carryPos->y = rel.y + standOn->act.pos.y;
            carryPos->z = rel.z + standOn->act.pos.z;
        } else {
            *carryPos = *pos;
        }
        platVelocityAt(&push, standOn, pos, 1);
        pos->x += push.x;
        pos->y += push.y;
        pos->z += push.z;
        if (hangFrom != standOn) {
            velRemovePush(&vel->x, &push.x);
        }
    }
    if (hangFrom != 0 && standOn != hangFrom && (hangFrom->flags & PLAT_FLAG_CARRIES)) {
        platVelocityAt(&push, hangFrom, pos, 1);
        velAddPush(&vel->x, &push.x);
    }
    if (standOn != 0) {
        plat = standOn;
    } else if (hangFrom != 0) {
        plat = hangFrom;
    } else {
        return;
    }
    if (-10.0f < plat->act.pos.y - plat->act.prevPos.y) {
        pos->x += plat->act.pos.x;
        pos->y += plat->act.pos.y;
        pos->z += plat->act.pos.z;
        pos->x -= plat->act.prevPos.x;
        pos->y -= plat->act.prevPos.y;
        pos->z -= plat->act.prevPos.z;
        for (parent = plat->parent; parent != 0; parent = parent->parent) {
            pos->x += parent->act.pos.x;
            pos->y += parent->act.pos.y;
            pos->z += parent->act.pos.z;
            pos->x -= parent->act.prevPos.x;
            pos->y -= parent->act.prevPos.y;
            pos->z -= parent->act.prevPos.z;
        }
        if (plat->cat != 0 || (plat->flags & 0xA000)) {
            if (plat->spin->angle.y != plat->spin->prevAngle.y) {
                vec3RotateY(vel, vel, plat->spin->angle.y - plat->spin->prevAngle.y);
                if (!(flags & 0x20)) {
                    rot->y += plat->spin->angle.y - plat->spin->prevAngle.y;
                    targetRot->y += plat->spin->angle.y - plat->spin->prevAngle.y;
                }
                flat[0] = pos->x - plat->act.pos.x;
                flat[1] = pos->z - plat->act.pos.z;
                len = sqrtf(flat[0] * flat[0] + flat[1] * flat[1]);
                ang = angleWrap(atan2Table(flat[1], flat[0]) -
                                    (plat->spin->angle.y - plat->spin->prevAngle.y));
                flat[0] = len * cosf(ang);
                flat[1] = len * sinf(ang);
                pos->x = flat[0] + plat->act.pos.x;
                pos->z = flat[1] + plat->act.pos.z;
            }
            if (plat->spin->angle.x != plat->spin->prevAngle.x) {
                rel.x = pos->x - plat->act.pos.x;
                rel.y = pos->y - plat->act.pos.y;
                rel.z = pos->z - plat->act.pos.z;
                vec3RotateAxis(&rel, &rel, -plat->spin->angle.y, AXIS_Y);
                flat[0] = rel.y;
                flat[1] = rel.z;
                len = sqrtf(flat[0] * flat[0] + flat[1] * flat[1]);
                ang = angleWrap(atan2Table(flat[1], flat[0]) +
                                    (plat->spin->angle.x - plat->spin->prevAngle.x));
                flat[0] = len * cosf(ang);
                flat[1] = len * sinf(ang);
                rel.y = flat[0];
                rel.z = flat[1];
                vec3RotateAxis(&rel, &rel, plat->spin->angle.y, AXIS_Y);
                pos->x = plat->act.pos.x + rel.x;
                pos->y = plat->act.pos.y + rel.y;
                pos->z = plat->act.pos.z + rel.z;
            }
            if (plat->spin->angle.z != plat->spin->prevAngle.z) {
                rel.x = pos->x - plat->act.pos.x;
                rel.y = pos->y - plat->act.pos.y;
                rel.z = pos->z - plat->act.pos.z;
                vec3RotateAxis(&rel, &rel, -plat->spin->angle.y, AXIS_Y);
                flat[0] = rel.x;
                flat[1] = rel.y;
                len = sqrtf(flat[0] * flat[0] + flat[1] * flat[1]);
                ang = angleWrap(atan2Table(flat[1], flat[0]) +
                                    (plat->spin->angle.z - plat->spin->prevAngle.z));
                flat[0] = len * cosf(ang);
                flat[1] = len * sinf(ang);
                rel.x = flat[0];
                rel.y = flat[1];
                vec3RotateAxis(&rel, &rel, plat->spin->angle.y, AXIS_Y);
                pos->x = plat->act.pos.x + rel.x;
                pos->y = plat->act.pos.y + rel.y;
                pos->z = plat->act.pos.z + rel.z;
            }
        } else if (plat->spin != 0) {
            if (plat->spin->angle.y != plat->spin->prevAngle.y) {
                vec3RotateY(vel, vel, plat->spin->angle.y - plat->spin->prevAngle.y);
                if (flags & 0x4000) {
                    gUpAxisAngle.w = plat->spin->angle.y - plat->spin->prevAngle.y;
                    axisAngleToQuat(&turn, &gUpAxisAngle);
                    quatMul(orient, &turn, orient);
                } else if (steerY != 0) {
                    rot->y += plat->spin->angle.y - plat->spin->prevAngle.y;
                    targetRot->y += plat->spin->angle.y - plat->spin->prevAngle.y;
                }
            }
            axis = 10;
            n = 0;
            for (i = 0; i < 3; i++) {
                if ((&plat->spin->angle.x)[i] == (&plat->spin->prevAngle.x)[i]) {
                    flat[n++] = (&pos->x)[i] - (&plat->act.pos.x)[i];
                } else {
                    axis = i;
                }
            }
            if (axis != 10) {
                rel.x = pos->x - plat->act.pos.x;
                rel.y = pos->y - plat->act.pos.y;
                rel.z = pos->z - plat->act.pos.z;
                vec3RotateAxis(&rel, &rel, (&plat->spin->angle.x)[axis] - (&plat->spin->prevAngle.x)[axis], axis);
                pos->x = plat->act.pos.x + rel.x;
                pos->y = plat->act.pos.y + rel.y;
                pos->z = plat->act.pos.z + rel.z;
            }
        }
    }
}

/* Steer Euler angle `axis` toward its target the short way round, by at
 * most the behaviour's turn rate (halved for STEER_HALF), or by the whole
 * remaining difference once that is smaller. Spelling:
 * notes/matching/actor.md. */
void actorSteerAngle(Actor *actor, s32 axis) {
    f32 div;
    f32 cur;

    div = 1.0f;
    if (actor->beh->steer[axis] == STEER_HALF) {
        div = 2.0f;
    }
    (&actor->targetRot.x)[axis] = angleWrap((&actor->targetRot.x)[axis]);
    if (angleDist((&actor->rot.x)[axis], (&actor->targetRot.x)[axis]) <= 0.01) {
        (&actor->rot.x)[axis] = (&actor->targetRot.x)[axis];
    } else {
        cur = (&actor->rot.x)[axis];
        if (cur < (&actor->targetRot.x)[axis]) {
            if ((&actor->targetRot.x)[axis] - cur > 3.141592654) {
                (&actor->rot.x)[axis] =
                    cur - ((actor->beh->turnSpeed > angleDist(cur, (&actor->targetRot.x)[axis]) / div)
                               ? angleDist((&actor->rot.x)[axis], (&actor->targetRot.x)[axis]) / div
                               : actor->beh->turnSpeed);
            } else {
                (&actor->rot.x)[axis] =
                    cur + ((actor->beh->turnSpeed > angleDist(cur, (&actor->targetRot.x)[axis]) / div)
                               ? angleDist((&actor->rot.x)[axis], (&actor->targetRot.x)[axis]) / div
                               : actor->beh->turnSpeed);
            }
        } else if ((&actor->targetRot.x)[axis] < cur) {
            if (cur - (&actor->targetRot.x)[axis] > 3.141592654) {
                (&actor->rot.x)[axis] =
                    cur + ((actor->beh->turnSpeed > angleDist(cur, (&actor->targetRot.x)[axis]) / div)
                               ? angleDist((&actor->rot.x)[axis], (&actor->targetRot.x)[axis]) / div
                               : actor->beh->turnSpeed);
            } else {
                (&actor->rot.x)[axis] =
                    cur - ((actor->beh->turnSpeed > angleDist(cur, (&actor->targetRot.x)[axis]) / div)
                               ? angleDist((&actor->rot.x)[axis], (&actor->targetRot.x)[axis]) / div
                               : actor->beh->turnSpeed);
            }
        }
    }
    (&actor->rot.x)[axis] = angleWrap((&actor->rot.x)[axis]);
}

/* Accelerate the actor along its heading and cap its ground (XZ) speed at
 * maxSpeed. accel is reused for the XZ speed, as the ROM's register is
 * (notes/matching/actor.md). */
void actorAccelForward(Actor *actor, f32 accel, f32 maxSpeed) {
    f32 yaw;

    yaw = actor->rot.y;
    actor->vel.x += accel * sinf(yaw);
    actor->vel.z += accel * cosf(yaw);
    actor->speed = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y +
                        actor->vel.z * actor->vel.z);
    if (!(actor->flags & ACTOR_FLAG_NO_SPEED_CAP)) {
        accel = sqrtf(actor->vel.x * actor->vel.x + actor->vel.z * actor->vel.z);
        if (maxSpeed < accel) {
            actor->vel.x *= maxSpeed / accel;
            actor->vel.z *= maxSpeed / accel;
            actor->speed = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y +
                                actor->vel.z * actor->vel.z);
        }
    }
}

/* Accelerate the actor along the way it faces -- its orientation under
 * ACTOR_FLAG_SPIN, otherwise pitch then yaw -- and cap the speed. actorCapSpeed
 * is defined below this, so here it is a real call (notes/matching/actor.md). */
void actorAccelFacing(Actor *actor, f32 accel, f32 maxSpeed) {
    Vec3f dir;
    f32 yaw;

    dir.y = dir.x = 0.0f;
    dir.z = 1.0f;
    if (actor->flags & ACTOR_FLAG_SPIN) {
        vec3RotateQuat(&dir, &dir, &actor->orient);
    } else {
        yaw = actor->rot.y;
        vec3RotateAxis(&dir, &dir, actor->rot.x, AXIS_X);
        vec3RotateY(&dir, &dir, yaw);
    }
    dir.x *= accel;
    dir.y *= accel;
    dir.z *= accel;
    actor->vel.x += dir.x;
    actor->vel.y += dir.y;
    actor->vel.z += dir.z;
    actorCapSpeed(actor, maxSpeed);
}

/* Refresh the actor's speed from its velocity and, unless
 * ACTOR_FLAG_NO_SPEED_CAP, scale the velocity down to maxSpeed. This and
 * actorCapGroundSpeed are `__inline`: out of line here and open-coded in the
 * three functions below. */
__inline void actorCapSpeed(Actor *actor, f32 maxSpeed) {
    actor->speed = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y +
                        actor->vel.z * actor->vel.z);
    if (!(actor->flags & ACTOR_FLAG_NO_SPEED_CAP) && maxSpeed < actor->speed) {
        actor->vel.x *= maxSpeed / actor->speed;
        actor->vel.y *= maxSpeed / actor->speed;
        actor->vel.z *= maxSpeed / actor->speed;
        actor->speed = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y +
                            actor->vel.z * actor->vel.z);
    }
}

/* The ground-plane form: only the XZ speed is tested and only x and z are
 * scaled, by maxSpeed over the 3D speed already in Actor.speed. */
__inline void actorCapGroundSpeed(Actor *actor, f32 maxSpeed) {
    if (!(actor->flags & ACTOR_FLAG_NO_SPEED_CAP) &&
        maxSpeed < sqrtf(actor->vel.x * actor->vel.x + actor->vel.z * actor->vel.z)) {
        actor->vel.x *= maxSpeed / actor->speed;
        actor->vel.z *= maxSpeed / actor->speed;
        actor->speed = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y +
                            actor->vel.z * actor->vel.z);
    }
}

/* The same push along an arbitrary orientation, capped in 3D (cap3D) or on
 * the ground plane; both caps are open-coded here. */
void actorAccelQuat(Actor *actor, f32 accel, f32 maxSpeed, Quat *orient, s32 cap3D) {
    Vec3f dir;

    dir.y = dir.x = 0.0f;
    dir.z = 1.0f;
    vec3RotateQuat(&dir, &dir, orient);
    dir.x *= accel;
    dir.y *= accel;
    dir.z *= accel;
    actor->vel.x += dir.x;
    actor->vel.y += dir.y;
    actor->vel.z += dir.z;
    if (cap3D != 0) {
        actorCapSpeed(actor, maxSpeed);
    } else {
        actorCapGroundSpeed(actor, maxSpeed);
    }
}

/* Push actor by accel along pusher's heading, capped at maxSpeed in 3D ... */
void actorPushAlongHeading(Actor *pusher, Actor *actor, f32 accel, f32 maxSpeed) {
    actor->vel.x += accel * sinf(pusher->rot.y);
    actor->vel.z += accel * cosf(pusher->rot.y);
    actorCapSpeed(actor, maxSpeed);
}

/* ... and capped on the ground plane only. */
static void actorPushAlongHeadingXZ(Actor *pusher, Actor *actor, f32 accel, f32 maxSpeed) {
    actor->vel.x += accel * sinf(pusher->rot.y);
    actor->vel.z += accel * cosf(pusher->rot.y);
    actorCapGroundSpeed(actor, maxSpeed);
}

/* Is other within maxAngle radians of straight ahead of actor?  vecXZSub
 * leaves the XZ offset in offset, atan2Table turns it into a bearing. */
s32 actorFacesActor(Actor *actor, Actor *other, f32 maxAngle) {
    Vec3f offset;

    vecXZSub(&offset, &other->pos, &actor->pos);
    if (angleDist(actor->rot.y, angleWrap(atan2Table(offset.x, offset.z))) < maxAngle) {
        return 1;
    }
    return 0;
}

/* The same test against a bare position. */
s32 actorFacesPoint(Actor *actor, Vec3f *point, f32 maxAngle) {
    Vec3f offset;

    vecXZSub(&offset, point, &actor->pos);
    if (angleDist(actor->rot.y, angleWrap(atan2Table(offset.x, offset.z))) < maxAngle) {
        return 1;
    }
    return 0;
}

/* Once a frame, after the actors have moved: Glover's two feelers, the
 * states in which Glover and the ball are tied to each other or to what holds
 * them, the ball's drag on a floor, and the camera's target, height and
 * sideways lead. Needs tools/fixup_asm.py's pass 0d; spellings:
 * notes/matching/actor.md. */
void physicsLateUpdate(void) {
    Vec3f v;
    Vec3f w;
    Quat turn;
    s32 i;
    f32 f;
    f32 d;
    f32 max;
    f32 len;

    gCamera.lookAt.prevPos = gCamera.lookAt.pos;
    if (gGameState[0].level >= LEVEL_INTRO) {
        return;
    }
    v.x = v.y = 0.0f;
    v.z = 5.0f;
    vec3RotateY(&v, &v, gPlayerActor.rot.y);
    VADD(&gPlayer.unk030.pos, &gPlayerActor.pos, &v);
    v.x = 0.0f;
    v.z = 18.0f;
    v.y = gProbeHeight;
    vec3RotateY(&v, &v, gPlayerActor.rot.y);
    VADD(&gPlayer.probe.pos, &gPlayerActor.pos, &v);
    if (gPlayerActor.stats->state == PLAYER_STATE_LEDGE_GRAB) {
        if (gPlayer.stateFrames < 0xC) {
            for (i = 0; i < 4; i++) {
                gPlayer.unk4D4[i] = gPlayerActor.col->planes[i];
            }
        } else {
            for (i = 0; i < 4; i++) {
                if (gPlayerActor.col->planes[i] != NULL && gPlayerActor.col->planes[i] != gPlayer.unk4D4[i]) {
                    playerSetState(PLAYER_STATE_LEDGE_DROP);
                    break;
                }
            }
        }
        gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_ON_BALL) {
        vecXZCopy(&gPlayerActor.pos, &gBall.pos);
        f = gBall.col->spheres[0].radius + gPlayerActor.col->spheres[0].radius + 2.0;
        if (gPlayerActor.pos.y - gBall.pos.y < f) {
            gPlayerActor.pos.y = gBall.pos.y + f - 5.0;
            if (gBall.vel.y > 0.0f) {
                gPlayerActor.vel.y = gBall.vel.y * 1.2;
            } else {
                gPlayerActor.vel.y = 0.0f;
            }
        }
    }
    if (gBallState.state == BALL_STATE_HELD) {
        gBallState.unk18 = 0;
        if (gBallState.holdSphere == -1) {
            if (gBallState.holder->actor.kind == NME_CHUCK) {
                vecXZCopy(&gBallState.holder->actor.pos, &gBall.pos);
                vecXZCopy(&gBall.vel, &gBallState.holder->actor.vel);
                gBallState.holder->actor.vel.y = gBall.vel.y;
                gBallState.holder->actor.pos.y =
                    gBall.pos.y + gBall.col->spheres[0].radius +
                    gBallState.holder->actor.col->spheres[0].radius - gBallState.holder->actor.col->spheres[0].pos.y - 5.0f;
            } else {
                vec3RotateY(&w, &gBallState.holdOffset, gBallState.holder->actor.rot.y);
                VADD(&v, &gBallState.holder->actor.pos, &w);
                VSUB(&w, &gBall.pos, &v);
                VSCALE(&w, 0.5);
                VSUB(&gBall.pos, &gBall.pos, &w);
            }
        } else {
            VCOPY(&gBall.pos, &gBallState.holder->actor.col->spheres[gBallState.holdSphere].pos);
            vec3RotateQuat(&v, &gBallState.holdOffset, &gBallState.holder->actor.orient);
            VADD(&gBall.pos, &gBall.pos, &v);
            VADD(&gBall.pos, &gBall.pos, &gBallState.holder->actor.vel);
        }
        if (gBallState.holder->actor.kind == NME_BUGLE) {
            vec3Normalize(&w);
            actorSquash(&gBall, &w, -3.0f, 0.5f);
            if (vec3Dist(&gBall.pos, &gBallState.holder->actor.pos) <
                gBallState.holder->actor.radius - 4.0f) {
                gBallState.state = BALL_STATE_INSIDE;
                gBall.flags |= ACTOR_FLAG_GRAVITY;
                VSUB(&gBall.vel, &gBall.pos, &gBall.prevPos);
                gBall.flags &= ~(ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
            }
        } else {
            gUpAxisAngle.w = gBallState.holder->actor.rot.y - gBallState.holderRot.y;
            axisAngleToQuat(&turn, &gUpAxisAngle);
            quatMul(&gBall.orient, &turn, &gBall.orient);
        }
    }
    if (gPlayer.unk16 == 3 || gPlayer.unk16 == 4) {
        if (gPlayer.unk16 == 3) {
            playerLockInput(2);
            gPlayer.stateLock = 2;
            gPlayerActor.targetRot.y = gPlayer.ridden->rot.y;
        }
        if (gPlayer.rideSphere == -1) {
            if (gPlayer.ridden->flags & ACTOR_FLAG_SPIN) {
                vec3RotateQuat(&w, &gPlayer.rideOffset, &gPlayer.ridden->orient);
            } else {
                vec3RotateY(&w, &gPlayer.rideOffset, gPlayer.ridden->rot.y);
            }
            VADD(&v, &gPlayer.ridden->pos, &w);
            VSUB(&w, &gPlayerActor.pos, &v);
            if (gPlayer.unk16 != 4) {
                VSCALE(&w, 0.5);
            }
            VSUB(&gPlayerActor.pos, &gPlayerActor.pos, &w);
        } else {
            VCOPY(&gPlayerActor.pos, &gPlayer.ridden->col->spheres[gPlayer.rideSphere].pos);
            vec3RotateQuat(&v, &gPlayer.rideOffset, &gPlayer.ridden->orient);
            VADD(&gPlayerActor.pos, &gPlayerActor.pos, &v);
        }
        gPlayerActor.vel = gPlayer.ridden->vel;
    }
    if (((gPlayerActor.stats->state == PLAYER_STATE_BALL) | (gPlayerActor.stats->state == 0xC)) || gPlayerActor.stats->state == 0xF) {
        playerEaseToPushSpot();
    }
    if ((gPlayerActor.stats->state == PLAYER_STATE_AIM_HIGH) | (gPlayerActor.stats->state == 0x2B)) {
        ballCarry();
        gBall.vel = gPlayerActor.vel;
    }
    if (gPlayerActor.stats->state == 0xE) {
        vecXZCopy(&gPlayerActor.pos, &gBall.pos);
        vecXZCopy(&gPlayerActor.vel, &gBall.vel);
        if (gBallState.extraSphereFrames == 0 && gPads[gPadPort].stickMag < 5.0f) {
            VEC_SCALE_XZ(&gBall.vel, 0.7);
        }
        d = gBall.pos.y - 6.0 + gBall.col->spheres[0].radius;
        if (gPlayerActor.pos.y < d) {
            gPlayerActor.pos.y = d;
            if (gPlayerActor.vel.y < 0.0f) {
                gPlayerActor.vel.y = 0.0f;
            }
        }
    } else if (gCamera.tracking != 0 &&
               (gCamera.follow != &gPlayerActor.pos || gPlayerActor.stats->state != PLAYER_STATE_AIM_HIGH)) {
        vec3AccScaled(&gCamera.lookAt.pos, gCamera.lead, 0.4f);
    }
    if (gBall.speed != 0.0f && gBall.col->wasOnGround == 0 &&
        ((gPlayerActor.stats->state != PLAYER_STATE_BALL) & (gPlayerActor.stats->state != 0xE)) && gBall.col->onGround != 0 &&
        gBall.col->planes[0] != NULL && gBall.col->planes[0]->n.y > 0.9) {
        d = ABS(VDOT(&gBall.vel, &gBall.col->planes[0]->n));
        d /= gBall.speed;
        VEC_SCALE_XZ(&gBall.vel, MIN(1.6 - d, 0.9));
    }
    if (gCamera.tracking != 0) {
        camFaceLookAt();
        if (gCamera.shotTimer == 0 && gCamera.unk1B8 == 0) {
            if (gCamera.follow == &gPlayerActor.pos && ballCameraWanted()) {
                gCamera.follow = &gBall.pos;
                gCamera.lead = &gBall.vel;
            } else if (gCamera.follow == &gBall.pos &&
                       ((gPlayerActor.stats->state == PLAYER_STATE_AIM_HIGH) | (gPlayerActor.stats->state == 0x10))) {
                gCamera.follow = &gPlayerActor.pos;
                gCamera.lead = &gPlayerActor.vel;
            }
            if ((gCamera.follow == &gPlayerActor.pos || gCamera.follow == &gBall.pos) &&
                gPlayerActor.stats->state == 0xE) {
                gCamera.lookY = gBall.pos.y + (gPlayerActor.pos.y - gBall.pos.y) / 2.0f;
            } else {
                gCamera.lookY = gCamera.follow->y + gCamera.lookHeight;
            }
            gCamera.lookHeight = gCamera.dist / 11.0f;
            if (gCamera.lookAt.pos.y < gCamera.lookY) {
                gCamera.lookAt.pos.y +=
                    (gCamera.lookSpeed / 2.0f > (gCamera.lookY - gCamera.lookAt.pos.y) / 3.0f)
                        ? (gCamera.lookY - gCamera.lookAt.pos.y) / 3.0f
                        : gCamera.lookSpeed / 2.0f;
            }
            if (gCamera.lookAt.pos.y > gCamera.lookY) {
                gCamera.lookAt.pos.y -=
                    (gCamera.lookSpeed / 2.0f > (gCamera.lookAt.pos.y - gCamera.lookY) / 3.0f)
                        ? (gCamera.lookAt.pos.y - gCamera.lookY) / 3.0f
                        : gCamera.lookSpeed / 2.0f;
            }
            gCamEye.vel.y *= 0.8;
            if (gCamera.sideLeadOn != 0 && gGameState[0].cameoActive == 0) {
                if (gPlayerActor.stats->state != PLAYER_STATE_ON_BALL) {
                    d = angleDiff(gCamEye.rot.y, angleWrap(gPlayerActor.rot.y + 3.141592654));
                } else {
                    d = angleDiff(gCamEye.rot.y, gPlayerActor.rot.y);
                }
                f = ABS(3.141592654 - ABS(d));
                if (f < 0.4 || f > 2.741592654) {
                    gCamera.sideLeadTarget = 0.0f;
                } else if ((f > 0.5 && f < 2.641592654) || (f < 2.641592654 && f > 0.5)) {
                    if (d > 0.0f) {
                        gCamera.sideLeadTarget = MIN(gCamera.dist / 10.0f, 40.0f);
                    } else {
                        gCamera.sideLeadTarget = MAX(-40.0f, -gCamera.dist / 10.0f);
                    }
                }
                d = (gCamera.sideLeadTarget - gCamera.sideLead) / 10.0f;
                if (d > 0.0f) {
                    d = MIN(d, 0.5);
                } else {
                    d = MAX(-0.5, d);
                }
                gCamera.sideLeadVel = (gCamera.sideLeadVel + d) * 0.6;
                gCamera.sideLead += gCamera.sideLeadVel;
                v.x = gCamera.sideLead;
                v.y = 0.0f;
                v.z = 0.0f;
                vec3RotateY(&v, &v, gCamEye.rot.y);
            } else {
                v.x = v.y = v.z = 0.0f;
            }
        } else {
            v.x = v.y = v.z = 0.0f;
        }
        if (gCamera.unk1B8 == 0) {
            vecXZSub(&w, gCamera.follow, &gCamera.lookAt.pos);
            vecXZAddTo(&w, &v);
            if (gCamera.lookSpeedDelay != 0) {
                gCamera.lookSpeedDelay--;
            } else if (gCamera.lookSpeed < 20.0f) {
                gCamera.lookSpeed += MIN((20.0f - gCamera.lookSpeed) / 8.0f, 1.0f);
            }
            max = gCamera.lookSpeed;
            len = sqrtf(w.x * w.x + w.z * w.z);
            if (max < len) {
                vecXZAccScaled(&gCamera.lookAt.pos, &w, max / len);
            } else {
                vecXZAddTo(&gCamera.lookAt.pos, &w);
            }
        }
        gCamera.sideLeadOn = 1;
    }
}

/* An actor has touched a surface: if its trigger is live and applies to this
 * kind of actor in Glover's current state, arm it in the actor's stats (and
 * in Glover's and the ball's when one stands in for the other) and play the
 * trigger sound. Returns whether it fired. playerHoldsBall is open-coded
 * here (notes/matching/actor.md). */
s32 actorTouchWarp(Actor *actor, Plat *plat) {
    Tele *trig;

    if (plat->tele != 0) {
        if (plat->tele->live != 1) {
            return 0;
        }
        trig = plat->tele;
        if ((actor->kind == ACTOR_KIND_GLOVER && (trig->flags & TRIG_GLOVER) && !playerHoldsBall() &&
             gPlayerActor.stats->state != PLAYER_STATE_ON_BALL && gPlayerActor.stats->state != PLAYER_STATE_THROW_LONG) ||
            (actor->kind == ACTOR_KIND_BALL &&
             (((trig->flags & TRIG_BALL) && gPlayerActor.stats->state != PLAYER_STATE_AIM_LONG && gPlayerActor.stats->state != PLAYER_STATE_BALL) ||
              (gPlayerActor.stats->state == PLAYER_STATE_BALL && (trig->flags & TRIG_BALL_IN_PLAY)))) ||
            ((trig->flags & TRIG_OTHERS) && actor->kind != 3 && actor->kind != ACTOR_KIND_PROJECTILE)) {
            if (actor == &gBall) {
                switch (gPlayerActor.stats->state) {
                case 0xE:
                    playerSetState(9);
                    gPlayerActor.flags &= ~ACTOR_FLAG_HALF_GRAVITY;
                    break;
                case PLAYER_STATE_ON_BALL:
                    playerSetState(PLAYER_STATE_WALK);
                    gBall.owner = 0;
                    break;
                }
            } else if (actor == &gPlayerActor) {
                gPlayerStats[PSTAT_HURT_FRAMES] = 0;
                gPlayerActor.alpha = 100;
            }
            if (gPlayerActor.stats->state == PLAYER_STATE_BALL && (actor == &gPlayerActor || actor == &gBall)) {
                if (gPlayerActor.stats->warp != 0) {
                    return 0;
                }
                if (gBall.stats->warp != 0) {
                    return 0;
                }
                gPlayerActor.stats->warp = trig;
                gPlayerActor.stats->warpTimer = trig->shrinkFrames;
                gBall.stats->warp = trig;
                gBall.stats->warpTimer = trig->shrinkFrames;
            } else {
                if (trig->flags & TRIG_SWAP) {
                    gPlayer.blendTimer = trig->shrinkFrames + trig->growFrames;
                    if (actor == &gPlayerActor) {
                        gBall.stats->warp = trig;
                        gBall.stats->warpTimer = trig->shrinkFrames + 1;
                    } else if (actor == &gBall) {
                        gPlayerActor.stats->warp = trig;
                        gPlayerActor.stats->warpTimer = trig->shrinkFrames + 1;
                    }
                }
                actor->stats->warp = trig;
                actor->stats->warpTimer = trig->shrinkFrames;
            }
            sfxPlayAt(SFX_WARP_IN, &actor->pos, 100, 0x80);
            return 1;
        }
    }
    return 0;
}

/* Free the actor's blocks selected by `blocks`, one bit each (the statMtx
 * always). `__inline`: actorFree carries a copy with 0x1F folded through. */
__inline void actorFreeBlocks(Actor *actor, s32 blocks) {
    if (actor->model != 0) {
        jfree(&actor->statMtx);
    }
    if (blocks & ACTOR_PART_BEH) {
        jfree(&actor->beh);
    }
    if (blocks & ACTOR_PART_COL) {
        jfree(&actor->col);
    }
    if (blocks & ACTOR_PART_ANIM) {
        jfree(&actor->anim);
    }
    if (blocks & ACTOR_PART_SHADOW) {
        jfree(&actor->shadow);
    }
    if (blocks & ACTOR_PART_STATS) {
        jfree(&actor->stats);
    }
}

/* Free the deform buffer of every node in a model tree, children first. */
void modelFreeDeform(MdlNode *node) {
    if (node->child != 0) {
        modelFreeDeform(node->child);
    }
    if (node->next != 0) {
        modelFreeDeform(node->next);
    }
    jfree(&node->mesh->uvsSaved);
}

/* Free every sprite of a model tree, logging each. `__inline`: actorFree
 * carries a copy, and the format string is emitted once, here. */
static __inline void modelFreeSprites(MdlNode *node) {
    s32 i;

    if (node->sub != 0) {
        for (i = 0; i < node->nSub; i++) {
            jfree(&node->sub[i].spr);
            debugPrint(sprintf(gDebugBuf, "Freeing sprite %d from %s\n", i, node->name));
        }
    }
    if (node->child != 0) {
        modelFreeSprites(node->child);
    }
    if (node->next != 0) {
        modelFreeSprites(node->next);
    }
}

/* Destroy an actor: unlink it, free its blocks, its model's sprites and its
 * planes, then the record itself. */
void actorFree(Actor *actor) {
    actorUnlink(actor);
    actorFreeBlocks(actor, ACTOR_PART_BEH | ACTOR_PART_COL | ACTOR_PART_ANIM | ACTOR_PART_SHADOW | ACTOR_PART_STATS);
    if (actor->model != 0) {
        if (actor->model->root != 0) {
            modelFreeSprites(actor->model->root);
        }
        jfree(&actor->planes);
    }
    jfree(&actor);
}

/* Accelerate the actor along the direction gUpAxisAngle (its angle set here)
 * tilted so that up is the surface normal. A normal pointing straight down
 * has no cross product to tilt about: a half turn about x instead, with the
 * angle mirrored. Assignment order: notes/matching/actor.md. */
void actorAccelOnSurface(Actor *actor, Vec3f *normal, f32 accel, f32 maxSpeed, f32 angle, s32 cap3D) {
    Quat dir;
    Quat tilt;
    Quat tiltAxis;

    if (normal->y == -1.0f) {
        gUpAxisAngle.w = angleWrap(6.283185308 - angle);
        tiltAxis.w = 3.1415927f;
        tiltAxis.xyz.x = 1.0f;
        tiltAxis.xyz.y = 0.0f;
        tiltAxis.xyz.z = 0.0f;
    } else {
        gUpAxisAngle.w = angle;
        vecXZPerp((Vec3f *)&tiltAxis, normal);
        vecXZNormalize((Vec3f *)&tiltAxis);
        tiltAxis.w = acosTable(normal->y);
    }
    axisAngleToQuat(&dir, &gUpAxisAngle);
    axisAngleToQuat(&tilt, &tiltAxis);
    quatMul(&dir, &tilt, &dir);
    actorAccelQuat(actor, accel, maxSpeed, &dir, cap3D);
}

/* The same with the caller's own orientation in place of gUpAxisAngle. */
static void actorAccelOnSurfaceQuat(Actor *actor, Vec3f *normal, f32 accel, f32 maxSpeed, Quat *orient, s32 cap3D) {
    Quat dir;
    Quat tilt;
    Quat tiltAxis;

    dir = *orient;
    if (normal->y == -1.0f) {
        tiltAxis.w = 3.1415927f;
        tiltAxis.xyz.x = 1.0f;
        tiltAxis.xyz.y = 0.0f;
        tiltAxis.xyz.z = 0.0f;
    } else {
        vecXZPerp((Vec3f *)&tiltAxis, normal);
        vecXZNormalize((Vec3f *)&tiltAxis);
        tiltAxis.w = acosTable(normal->y);
    }
    axisAngleToQuat(&tilt, &tiltAxis);
    quatMul(&dir, &tilt, &dir);
    actorAccelQuat(actor, accel, maxSpeed, &dir, cap3D);
}

/* Give the actor a random unit spin axis: three components in -10..10,
 * normalised by vec3Normalize. */
void actorRandomSpinAxis(Actor *actor) {
    actor->spin.xyz.x = randInt(21) - 10;
    actor->spin.xyz.y = randInt(21) - 10;
    actor->spin.xyz.z = randInt(21) - 10;
    vec3Normalize(&actor->spin.xyz);
}


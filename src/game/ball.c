/*
 * ball.c -- the ball: its set-up, its frame, hits, destruction and growth,
 * Glover pushing and carrying it, and the roll every rolling actor uses.
 *
 * Records: BallState and gBallState, the ball's actor gBall, the hit marks
 * gBallHitMarks (include/ball.h). Entry points: ballInit (from the level
 * loader), ballUpdate (once a frame, levelUpdate), ballHit / ballDestroy
 * (collisions, bullets), ballCarry and playerEaseToPushSpot (from
 * physicsLateUpdate and player.c), actorRoll / actorRollWithPlatform (from
 * actorCollideAndFall), actorSquash, actorThrowPieces.
 *
 * The object owns rodata run 46, so constants are plain literals. Its carve
 * and its upper seam (the one bet in that carve): notes/matching/ball.md.
 */

#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "cheat.h"
#include "collect.h"
#include "collide.h"
#include "crc.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "landload.h"
#include "light.h"
#include "maths.h"
#include "menu.h"
#include "nme.h"
#include "nmeai.h"
#include "nmetype.h"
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
#include "water.h"
#include "wind.h"

/* This object's .bss, in the order include/ball.h first declares it (one run
 * in address order; COMM_IN_ORDER keeps it): the hold height and its target,
 * the ball kinds' model records, the seven looks (gBallTextures[kind], bound
 * by ballInit), the state, the hit marks and the ball. */
f32 gBallHoldOffset;
f32 gBallHoldTarget;
TexWord *gGballTexWord;
struct ActSkel *gBoulderBitModel;
Texture *gBallTextures[BALL_KIND_COUNT];
TexWord *gCballTexWord;
struct ActSkel *gSnowBitModel;
BallState gBallState;
struct ActSkel *gBallSpareModel;
TexWord *gGblBtPalWord;
/* Four actors: 0x8029F5D8 + 4 * 0xE4 is 0x8029F968, the next variable. */
Actor gBallHitMarks[4];
TexWord *gGblBtTexWord;
TexWord *gGballPalWord;
struct ActSkel *gFragModel;
/* The ball. */
Actor gBall;
TexWord *gCballPalWord;
struct ActSkel *gBallBitModel;

/* The surface an actor stands on, as src/game/input.c has it: a material
 * byte at +0x74 indexing gSurfTypes. */
typedef struct ObjPlane {
    /* 0x00 */ Vec3f n;             /* the plane's normal (src/game/platform.c): actorTopPlane
                                     * compares .y, lwc1 0x4 at 0x801B33D0 */
    /* 0x0C */ u8 pad0C[0x68];
    /* 0x74 */ u8 surf;
} Plane;

/* gActBehRadius: gActBeh's sphereRadius words as an array of 0x50-byte
 * records (hardcoded_syms.txt), the stock radius per ball kind. */
typedef struct Rank {
    /* 0x00 */ f32 sphereRadius;
    /* 0x04 */ u8 unk04[0x4C];
} Rank;

/* Completes bullet.h's `struct Mode` (D_80290300.unk0AC): what
 * ballCameraWanted reads at +4 is Glover's state (the block is his stats). */
typedef struct Mode {
    /* 0x00 */ u8 unk00[4];
    /* 0x04 */ s16 unk04;
} Mode;

/* FREE-STANDING EXCEPTION (notes/reconcile/EXCEPTIONS.md): gBallState.kind
 * as a scalar of its own, for ballSetKind, which matches only so
 * (notes/matching/ball.md); everything else reads the member. */
#ifdef GLOVER_PORT
/* gBallKind is BallState.kind; gActBehRadius is gActBeh + 0x48. */
#define gBallKind gBallState.kind
#define gActBehRadius ((Rank *)((u8 *)gActBeh + 0x48))
#else
extern s8 gBallKind;
extern Rank gActBehRadius[];
#endif

/* This object's .data, defined in the ROM's order (notes/matching/ball.md).
 * The hit marks' extra scale and the value it moves a quarter of the way to
 * (input.c sets the second for the look-around view). */
static f32 sHitMarkScale = 0.003f;
f32 gHitMarkScaleTarget = 0.003f;
/* Per ball kind: the potion player.c casts with it (gPlayerStats[PSTAT_CAST])
 * and ballEndGrowth starts. Six: the next symbol is twelve bytes on. */
s16 gBallKindPowerUp[6] = { 7, 9, -1, 12, -1, -1 };
/* ballUpdate sets it to 8 or -1 by cheat 0x10; nothing reads it. */
static s16 D_801F1AA4 = -1;
/* Two more per-kind tables, read by ballUpdate (added into the rolling
 * sound's pitch from the first, a volume factor out of 256 from the second). Eight
 * each by their extent; the last element of each is zero and whether it is
 * an element or the two bytes of alignment ahead of the next array the ROM
 * cannot say. */
static s16 sRollPitch[8] = { 60, -30, 70, 90, 28, 30, 28, 0 };
static s16 sRollVolume[8] = { 0x14C, 0x1400, 0x14C, 0x100, 0, 0x100, 0, 0 };
/* The ball's tuning, all read by ballUpdate: the growth per frame (0.05,
 * 0.2 in level 0x1C), the growth's divisor, the frames a change of look
 * runs, the divisor of the circling sparkle's turn. */
static f32 sGrowStep = 0.05f;
static f32 sGrowthScale = 1.0f;
static f32 sLookBlendFrames = 20.0f;
static f32 sSparkleTurnDiv = 2.0f;
/* The periods of the circling sparkle's three colour channels: one array, as
 * the ROM requires an aggregate here (owner ruling of 2026-12-09;
 * notes/matching/ball.md). */
static f32 sSparklePeriods[3] = { 2.1f, 4.1f, 6.1f };
static s32 sPowerUpBobPeriod = 3;
/* The factor playerEaseToPushSpot eases (the first) toward the second. */
static f32 sPushEase = 0.3f;
static f32 sPushEaseTarget = 0.3f;
/* How far the ball is held above (or sunk below) the hand: sBallHoldHeight is
 * the full hold height, lower with the power-up gPlayerStats[9]; each frame
 * the hold moves at most sBallHoldStep either way. */
static f32 sBallHoldHeight = 16.5f;
static f32 sBallHoldStep = 6.0f;

static s32 ballPushSpot(Vec3f *target, Vec3f *ahead);
f32 sinf(f32 x);
f32 cosf(f32 x);
static void ballShrink(f32 pieceSpeed, f32 targetStep, f32 radiusStep);
int sprintf(char *dst, const char *fmt, ...);

#define ABS(x) ((x) > 0.0f ? (x) : -(x))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

/* The "$Revision:" pair at the head of this object's .rodata (run 46); it
 * must stay ahead of everything that emits rodata, and the units below are
 * in rodata order (notes/STITCH_FREE.md, notes/matching/ball.md). */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* Set the ball up for a level: its hit allowance from the save slot's
 * difficulty, the four hit marks unlinked and given their turns, the seven
 * looks bound, the ball's actor (gActBeh[0], radius, the three extra
 * spheres, shadow) and its state cleared. From level 0x2E on the ball has no
 * flags. Store order: notes/matching/ball.md. */
void ballInit(void) {
    char name[0x20];
    Quat q;
    s32 i;

    if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_EASY) {
        gBallState.maxHits = 4;
    } else if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_NORMAL) {
        gBallState.maxHits = 3;
    } else {
        gBallState.maxHits = 2;
    }
    for (i = 0; i < 4; i++) {
        actorUnlink(&gBallHitMarks[i]);
    }
    gBallState.hits = 0;
    gBallHitMarks[0].spin.xyz.x = 0.201828f;
    gBallHitMarks[0].spin.xyz.y = -0.235466f;
    gBallHitMarks[0].spin.xyz.z = -0.235466f;
    gBallHitMarks[0].spin.w = 0.921074f;
    gBallHitMarks[1].spin.xyz.x = -0.409999f;
    gBallHitMarks[1].spin.xyz.y = 0.0585713f;
    gBallHitMarks[1].spin.xyz.z = -0.585713f;
    gBallHitMarks[1].spin.w = 0.696714f;
    gBallHitMarks[2].spin.xyz.x = 0.412968f;
    gBallHitMarks[2].spin.xyz.y = 0.132924f;
    gBallHitMarks[2].spin.xyz.z = 0.825935f;
    gBallHitMarks[2].spin.w = 0.360027f;
    gBallHitMarks[3].spin.xyz.x = -0.308204f;
    gBallHitMarks[3].spin.xyz.y = 0.0f;
    gBallHitMarks[3].spin.xyz.z = 0.308204f;
    gBallHitMarks[3].spin.w = 0.900012f;
    for (i = 0; i < 4; i++) {
        quatToAxisAngle(&q, &gBallHitMarks[i].spin);
        vec3Normalize(&q.xyz);
        axisAngleToQuat(&gBallHitMarks[i].spin, &q);
    }
    sprintf(name, "newball2.bmp");
    texFind(&gBallTextures[BALL_KIND_NORMAL], crcString(name), 1);
    sprintf(name, "bowling.bmp");
    texFind(&gBallTextures[BALL_KIND_BOWLING], crcString(name), 1);
    sprintf(name, "power.bmp");
    texFind(&gBallTextures[BALL_KIND_POWER], crcString(name), 1);
    sprintf(name, "beach.bmp");
    texFind(&gBallTextures[BALL_KIND_BEACH], crcString(name), 1);
    sprintf(name, "bearing.bmp");
    texFind(&gBallTextures[BALL_KIND_BEARING], crcString(name), 1);
    sprintf(name, "snow2.bmp");
    texFind(&gBallTextures[BALL_KIND_SNOW], crcString(name), 1);
    sprintf(name, "cball.bmp");
    texFind(&gBallTextures[BALL_KIND_CBALL], crcString(name), 1);
    gBall.beh = gActBeh;
    gBall.damping = gBall.beh->damping;
    gBall.kind = ACTOR_KIND_BALL;
    gBall.flags = 0x60493D;
    gBall.pos.x = 10.0f;
    gBall.col->spheres[0].radius = gBall.col->spheres[0].targetRadius = gPlayerSizeScale * 9.0 / 0.05;
    gBall.col->spheres[1].radius = gBall.col->spheres[1].targetRadius = 4.0f;
    gBall.col->spheres[1].pos.y = 7.5f;
    gBall.col->spheres[1].targetRadius = 5.6f;
    gBallSphereActors[0].vel = gBall.col->spheres[1].pos;
    gBall.col->spheres[2].radius = gBall.col->spheres[2].targetRadius = 4.0f;
    gBall.col->spheres[2].pos.x = 4.0f;
    gBall.col->spheres[2].pos.y = -2.0f;
    gBall.col->spheres[2].pos.z = 3.0f;
    gBall.col->spheres[2].targetRadius = 5.7f;
    gBallSphereActors[1].vel = gBall.col->spheres[2].pos;
    gBall.col->spheres[3].radius = gBall.col->spheres[3].targetRadius = 4.0f;
    gBall.col->spheres[3].pos.x = -2.0f;
    gBall.col->spheres[3].pos.y = 0.0f;
    gBall.col->spheres[3].pos.z = -5.5f;
    gBall.col->spheres[3].targetRadius = 6.5f;
    gBallSphereActors[2].vel = gBall.col->spheres[3].pos;
    gBall.col->sphereCount = 1;
    gBall.shadow->size = gBall.col->spheres[0].radius * 0.85;
    gBall.shadow->groundDist = -1.0f;
    gBall.liveState = 1;
    gBallState.state = BALL_STATE_FREE;
    gBallState.holder = 0;
    gBallState.growth = 0.0f;
    gBallState.extraSphereFrames = 0;
    gBallState.unk160 = 0;
    actorUpdateRadius(&gBall);
    gBall.alpha = 100;
    gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
    if (gGameState[0].level >= LEVEL_INTRO) {
        gBall.flags = 0;
    }
    gBall.owner = NULL;
}

void ballSproutSpheres(s32 frames) {
    s32 i;

    for (i = 0; i < 3; i++) {
        actorLink(&gBallSphereActors[i]);
    }
    gBallState.extraSphereFrames = frames;
    gBallState.extraSphereScale = 0.0f;
    gBall.col->sphereCount = 4;
    *gGballTexWord = gTexRestart->pixels;
    *gGballPalWord = gTexRestart->palette;
    *gCballTexWord = gTexRestart->pixels;
    *gCballPalWord = gTexRestart->palette;
    *gGblBtTexWord = gTexRestart->pixels;
    *gGblBtPalWord = gTexRestart->palette;
}

/* A hit on the ball, unless it is in its grace frames: a grown ball
 * shrinks; otherwise, for kinds other than 1 and 3, the last allowed hit (any
 * hit for kind 6) destroys it, and any other gives it a hit mark, 60 frames'
 * grace and the hit sound. The one `&&`: notes/matching/ball.md. */
void ballHit(void) {
    if (gBallState.hitGrace == 0) {
        if (gBallState.growth != 0.0f
            && gBall.col->spheres[0].radius > gActBehRadius[gBallState.kind].sphereRadius + 0.7) {
            ballShrink(1.0f, 3.0f, 1.5f);
        } else if (gBallState.kind != BALL_KIND_BOWLING && gBallState.kind != BALL_KIND_BEARING) {
            if (gBallState.hits == gBallState.maxHits || gBallState.kind == BALL_KIND_CBALL) {
                ballDestroy();
            } else {
                if (gBallState.growth != 0.0f) {
                    ballShrink(1.0f, 3.0f, 1.5f);
                }
                sfxPlayAt(0x8B, &gBall.pos, 100, 128);
                actorLink(&gBallHitMarks[gBallState.hits++]);
                gBallState.hitGrace = 60;
                if (playerHoldsBall() != 0) {
                    playerSetState(9);
                }
                sfxSlotStart(&gBallState.sfx[1], 0x5B, 100, &gBall.pos, 0xA0);
            }
        }
    }
}

f32 sqrtf(f32 x);

#define CLAMP(x, lo, hi) MIN(MAX(lo, x), hi)
/* A vector copied through two addresses, as the header's vector macros take
 * theirs (src/game/nmetype.c and src/game/cameo.c have the same macro).
 * Required at 0x801B0108: see ballUpdate. */
#define VCOPY(d, s) { *(d) = *(s); }

/* The ball's frame: the hit marks' scale, the grace frames' sparks and
 * push, the rolling sound, the circling sparkle, the change of look, growth
 * on snow and the pops, opacity, the three extra spheres while extraSphereFrames runs,
 * the carried power-up, scale and shadow, the pull to Glover, the burst while
 * destroyed, and the countdown to playerLoseLife. Needs tools/fixup_asm.py's
 * rule for a multiply hoisted out of a `j`; spellings (the vector macros,
 * maxSpeed, mark): notes/matching/ball.md. */
void ballUpdate(void) {
    Vec3f v;
    Vec3f w;
    Pcl *pcl;
    s32 i;
    s32 mark;
    f32 spread;

    if (sHitMarkScale != gHitMarkScaleTarget) {
        sHitMarkScale += (gHitMarkScaleTarget - sHitMarkScale) / 4.0f;
    }
    if (gCheatsOn & CHEAT_BIT(CHEAT_POWERBALL)) {
        D_801F1AA4 = 8;
    } else {
        D_801F1AA4 = -1;
    }
    if (gBallState.hitGrace != 0) {
        gBallState.hitGrace--;
        if (gBallState.lostTimer == 0) {
            v.x = 0.0f;
            v.y = -1.0f;
            v.z = 0.0f;
            mark = MAX(gBallState.hits - 1, 0);
            vec3RotateQuat(&v, &v, &gBallHitMarks[mark].orient);
            v.x *= 4.0f;
            v.y *= 4.0f;
            v.z *= 4.0f;
            v.x += (f32)(randInt(0x65) - 0x32) / 50.0;
            v.y += (f32)(randInt(0x65) - 0x32) / 50.0;
            v.z += (f32)(randInt(0x65) - 0x32) / 50.0;
            vec3AddScaled(&w, &gBallHitMarks[mark].pos, &v, gBall.radius / sqrtf(v.x * v.x + v.y * v.y + v.z * v.z));
            pcl = pclSpawn(PCL_P, &w, &v, 0, 0);
            if (pcl != NULL) {
                pcl->spr.a = pcl->spr.anim.desc.alphaStart = gBallState.hitGrace * 3 + 0x3C;
                pcl->spr.anim.desc.alphaEnd = 0;
            }
            vec3AccScaled(&gBall.vel, &v, -0.05f);
            if (gBall.beh->squashMax != 0.0f && gModeFrames % 3 == 0 && randInt(10) < 7) {
                vec3Normalize(&v);
                actorSquash(&gBall, &v, (f32)randInt(7) * 0.01 + 0.07, gBall.beh->squashMax);
            }
            gBallState.sfx[1].level = gBallState.hitGrace * 3;
            gBallState.sfx[1].pitch = gBallState.hitGrace + 0xA0;
        } else {
            gBallState.sfx[1].level = gBallState.hitGrace * 1.6 + 80.0;
            gBallState.sfx[1].pitch = (gBallState.hitGrace >> 1) + 0xC8;
        }
        sfxSlotUpdate(&gBallState.sfx[1]);
    } else if (gBallState.sfx[1].handle != 0) {
        sfxSlotStop(&gBallState.sfx[1]);
    }
    if (gBall.col->onGround != 0 && gBall.col->isFloor[0] != 0) {
        gBallState.sfx[0].level = CLAMP((gBall.speed - gGravity) * 5.0f, 0, 100);
        if (gBallState.sfx[0].level > 0) {
            gBallState.sfx[0].level = MIN(gBallState.sfx[0].level * sRollVolume[gBallState.kind] / 256, 100);
        }
        gBallState.sfx[0].pitch = CLAMP(sRollPitch[gBallState.kind] + gBall.speed * 30.0f, 0, 254);
        if (gBallState.sfx[0].handle == 0) {
            sfxSlotStart(&gBallState.sfx[0], SFX_ROLL, gBallState.sfx[0].level, &gBall.pos, gBallState.sfx[0].pitch);
        } else {
            sfxSlotUpdate(&gBallState.sfx[0]);
        }
    } else if (gBallState.sfx[0].handle != 0) {
        gBallState.sfx[0].level -= 0x1E;
        if (gBallState.sfx[0].level <= 0) {
            sfxSlotStop(&gBallState.sfx[0]);
        } else {
            sfxSlotUpdate(&gBallState.sfx[0]);
        }
    }
    if (gBallState.unk160 != 0) {
        if (gBallState.unk160 > 0) {
            v.x = 0.0f;
            v.y = sineWave(5.0f, 0.0f, gModeFrames) * 5.0f;
            v.z = gBall.radius + 4.0f;
            vec3RotateY(&v, &v, gModeFrames / sSparkleTurnDiv);
            v.x += gBall.pos.x;
            v.y += gBall.pos.y;
            v.z += gBall.pos.z;
            w.x = 0.0f;
            w.y = 5.0f;
            w.z = 0.0f;
            pcl = pclSpawn(PCL_PUFF, &v, &w, 0, 0);
            if (pcl != NULL) {
                pcl->spr.anim.life = 0x14;
                pcl->spr.anim.desc.life = 0x14;
                pcl->life = 0x14;
                pcl->act.timer = 0x14;
                pcl->spr.r = sineWave(sSparklePeriods[0], gModeFrames, 0) * 26.0f + 230.0f;
                pcl->spr.g = sineWave(sSparklePeriods[1], gModeFrames, 0) * 26.0f + 230.0f;
                pcl->spr.b = sineWave(sSparklePeriods[2], gModeFrames, 0) * 26.0f + 230.0f;
                pcl->act.flags &= ~0x800000;
                pcl->act.damping = pcl->act.beh->damping = 0.8f;
                pcl->spr.anim.desc.alphaEnd = 0;
                pcl->spr.flags |= SPR_FLAG_LATE;
            }
        }
        if (gBallState.unk160 < 0) {
            gBallState.unk160++;
        }
    }
    if (gGameState[0].level == LEVEL_PREHIST_BOSS) {
        sGrowStep = 0.2f;
    } else {
        sGrowStep = 0.05f;
    }
    if (gBallState.growth == 0.0f && gBallState.lookFrames <= sLookBlendFrames) {
        ballBlendPalette(gBallState.kind, gBallState.prevKind, gBallState.lookFrames / sLookBlendFrames);
    }
    gBallState.lookFrames++;
    if (gBallInactive != 0) {
        gBall.flags &= ~(ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
        if (gBallTaken == 0) {
            gBall.pos = gBallStart;
            gBall.stats->squash.i = gBall.stats->squashFrame = 0;
            return;
        }
    }
    if (sLookBlendFrames < gBallState.lookFrames && !(gCheatsOn & CHEAT_BIT(CHEAT_ENEMY_BALL)) && gBallState.unk160 == 0 && gBallState.kind != BALL_KIND_CBALL &&
        gBall.col->planes[0] != NULL &&
        (gBall.col->planes[0]->surf == SURF_SNOW || gBall.col->planes[0]->surf == SURF_SNOW_SLIPPERY) &&
        sqrtf(gBall.vel.x * gBall.vel.x + gBall.vel.z * gBall.vel.z) > 3.0f) {
        if (gBallState.growth == 0.0f) {
            powerUpStart(POWERUP_SNOW, 1);
        } else {
            gBall.col->spheres[0].targetRadius =
                MIN(gBall.col->spheres[0].targetRadius + sGrowStep, (gGameState[0].level == LEVEL_PREHIST_BOSS) ? 40.0f : 18.0f);
        }
    }
    if (gBallState.growth != 0.0f) {
        gBallState.growth =
            MAX(0.01, (gBall.col->spheres[0].radius - gActBehRadius[gBallState.kind].sphereRadius) / sGrowthScale);
        ballBlendPalette(BALL_KIND_SNOW, gBallState.kind, gBallState.growth);
        gBall.beh->mass = (gBall.col->spheres[0].radius - 9.0) * 10.0 / 18.0 + 10.0;
        gBall.beh->accel = 4.5 / gBall.col->spheres[0].radius;
        if (gGameState[0].level != LEVEL_PREHIST_BOSS || (gPlayerActor.pos.z < -42.0f && gBall.pos.z < -42.0f)) {
            if ((gBallState.unk10C & 8) ||
                (gBall.col->planes[0] != NULL &&
                 sqrtf(gBall.prevVel.x * gBall.prevVel.x + gBall.prevVel.y * gBall.prevVel.y +
                       gBall.prevVel.z * gBall.prevVel.z) > 10.0f)) {
                ballShrink(1.0f, 3.0f, 1.5f);
            }
        } else {
            if (gBallState.unk10C & 8) {
                ballShrink(1.0f, 3.0f, 1.5f);
            }
            if (gBall.col->planes[0] != NULL) {
                if (sqrtf(gBall.prevVel.x * gBall.prevVel.x + gBall.prevVel.y * gBall.prevVel.y +
                          gBall.prevVel.z * gBall.prevVel.z) > 5.0f &&
                    gBall.col->planes[0]->n.y < 0.5) {
                    sfxPlayAt(0xC6, &gBall.pos, 100, 0x80);
                    actorThrowPieces(&gBall, gSnowBitModel, 8, 5.0f);
                    powerUpEnd(POWERUP_SNOW);
                    gBall.pos = gPlayerActor.pos;
                    gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
                    gBall.pos = gPlayerActor.pos;
                    gBall.pos.y += 100.0f;
                    colourPuffRing(&gBall.pos);
                }
            }
        }
    }
    if ((gPlayerActor.stats->state == PLAYER_STATE_BALL || gPlayerActor.stats->state == PLAYER_STATE_ON_BALL) && gPads[gPadPort].stickMag == 0.0f) {
        gBall.damping = MAX(0.0f, 1.0f - (1.0f - gBall.beh->damping) * 4.0f);
    } else {
        gBall.damping = gBall.beh->damping;
    }
    if (gBallState.ownerTimer != 0) {
        gBallState.ownerTimer--;
        if (gBallState.ownerTimer == 0) {
            gBall.owner = NULL;
        }
    }
    if (gBallState.kind == BALL_KIND_CBALL && gBallState.lostTimer == 0) {
        gBall.alpha = sineWave(5.0f, 0.0f, gModeFrames) * 30.0f + 110.0f;
        gBall.shadow->alpha = gBall.shadow->alphaTo = (f32)gBall.alpha * 1.8;
        if (gBallState.lostTimer == 0 && gModeFrames % 3 == 0) {
            v.x = gBall.pos.x + randInt(0xF) - 7.0f;
            v.y = gBall.pos.y + randInt(0xF) - 7.0f;
            v.z = gBall.pos.z + randInt(0xF) - 7.0f;
            vecXZCopy(&w, &gBall.vel);
            w.y = gBall.vel.y + gGravity;
            pclSpawn(PCL_FARDUS, &v, &w, 0, 0);
        }
    }
    if (gBallState.extraSphereFrames != 0) {
        if (gBallState.extraSphereFrames < 0x28) {
            gBallState.extraSphereScale = MAX(0, gBallState.extraSphereScale - 0.025);
        } else {
            gBallState.extraSphereScale = MIN(gBallState.extraSphereScale + 0.05, 1.0);
        }
        for (i = 0; i < 3; i++) {
            gBall.col->spheres[i + 1].radius =
                (gBall.col->spheres[i + 1].targetRadius + sineWave(i / 2 + 3, i, gModeFrames) * 1.2) *
                gBall.scale.x * gBallState.extraSphereScale / 0.05;
            VCOPY(&gBall.col->spheres[i + 1].pos, &gBallSphereActors[i].vel);
            VSCALE(&gBall.col->spheres[i + 1].pos, gBall.scale.x * gBallState.extraSphereScale * 1.2 / 0.05);
            vec3RotateQuat(&v, &gBall.col->spheres[i + 1].pos, &gBall.orient);
            VADD(&gBallSphereActors[i].pos, &gBall.pos, &v);
            gBallSphereActors[i].orient = gBall.orient;
            gBallSphereActors[i].scale.x = gBallSphereActors[i].scale.y = gBallSphereActors[i].scale.z =
                gBall.col->spheres[i + 1].radius * 0.05 / 9.0;
        }
        gBallState.extraSphereFrames--;
        if (gBallState.extraSphereFrames == 0) {
            *gGballTexWord = gBallTextures[gBallState.kind]->pixels;
            *gGballPalWord = gBallTextures[gBallState.kind]->palette;
            *gCballTexWord = gBallTextures[gBallState.kind]->pixels;
            *gCballPalWord = gBallTextures[gBallState.kind]->palette;
            *gGblBtTexWord = gBallTextures[gBallState.kind]->pixels;
            *gGblBtPalWord = gBallTextures[gBallState.kind]->palette;
            gBall.col->sphereCount = 1;
            for (i = 0; i < 3; i++) {
                actorUnlink(&gBallSphereActors[i]);
            }
        }
    }
    if (gBallState.powerUpActor.model != NULL) {
        if (gBallState.powerUpActor.kind - 1000 == 0xE) {
            v.x = gPlayerActor.radius + 5.0f;
        } else {
            v.x = gBall.radius + 6.0f;
        }
        v.y = sineWave(sPowerUpBobPeriod, 0.0f, gModeFrames) * 4.0f;
        v.z = 0.0f;
        vec3RotateY(&v, &v, -gBallState.powerUpActor.rot.y);
        if (gBallState.powerUpActor.kind - 1000 == 0xE && gBall.radius <= 0.1) {
            gBallState.powerUpActor.pos.x = gPlayerActor.pos.x + v.x;
            gBallState.powerUpActor.pos.y = gPlayerActor.pos.y + v.y;
            gBallState.powerUpActor.pos.z = gPlayerActor.pos.z + v.z;
        } else {
            gBallState.powerUpActor.pos.x = gBall.pos.x + v.x;
            gBallState.powerUpActor.pos.y = gBall.pos.y + v.y;
            gBallState.powerUpActor.pos.z = gBall.pos.z + v.z;
        }
        gBallState.powerUpActor.rot.y = angleWrap(gBallState.powerUpActor.rot.y + 0.3);
        eulerToQuat(&gBallState.powerUpActor.orient, &gBallState.powerUpActor.rot.x);
        if (D_8028F1FC[gBallState.powerUpActor.kind] < 0x1E) {
            gBallState.powerUpActor.scale.x -= 0.01;
            gBallState.powerUpActor.scale.y -= 0.01;
            gBallState.powerUpActor.scale.z -= 0.01;
        }
        if (D_8028F1FC[gBallState.powerUpActor.kind] >= 0x10 && !(gModeFrames & 1)) {
            v.x = v.z = 0.0f;
            v.y = 5.0f;
            pclSpawnShort(PCL_GLOW, &gBallState.powerUpActor.pos, &v, gBallState.powerUpActor.kind - 1000);
        }
    }
    if (gBall.stats->warp == NULL) {
        if (gCheatsOn & CHEAT_BIT(CHEAT_ENEMY_BALL)) {
            gBall.scale.x = gBall.scale.y = gBall.scale.z =
                gBall.col->spheres[0].radius * D_801EFDE8[gCheatEnemyBall].x / gActBehRadius[gCheatEnemyBall].sphereRadius;
            if (gPlayer.restPlat->rest->countdown <= 0) {
                gBall.col->spheres[0].targetRadius = gActBehRadius[gCheatEnemyBall].sphereRadius;
            }
        } else {
            if ((gCheatsOn & CHEAT_BIT(CHEAT_BIG_BALL)) && gPlayer.restPlat->rest->countdown <= 0 && gPlayerStats[PSTAT_POWERUP(POWERUP_VANISH)] == 0) {
                gBall.col->spheres[0].targetRadius = 20.0f;
            }
            gBall.scale.x = gBall.scale.y = gBall.scale.z = gBall.col->spheres[0].radius * 0.05 / 9.0;
        }
    }
    gBall.shadow->size = gBall.col->spheres[0].radius * 0.85;
    if (gBallState.boomerFrames > 0) {
        if (gBallState.boomerFrames >= 0x32) {
            f32 speed;
            f32 maxSpeed;

            nmeReleaseBall();
            gBall.flags &= ~ACTOR_FLAG_GRAVITY;
            v.x = gPlayerActor.pos.x - gBall.pos.x;
            v.y = gPlayerActor.pos.y - gBall.pos.y;
            v.z = gPlayerActor.pos.z - gBall.pos.z;
            vec3Normalize(&v);
            v.x *= 1.5;
            v.y *= 1.5;
            v.z *= 1.5;
            gBall.vel.x += v.x;
            gBall.vel.y += v.y;
            gBall.vel.z += v.z;
            speed = VEC_LEN(&gBall.vel);
            maxSpeed = 0.6f;
            if (speed > maxSpeed) {
                VSCALE(&gBall.vel, MAX(0.9, maxSpeed / speed));
            }
            gBall.speed = VEC_LEN(&gBall.vel);
        } else {
            gBallState.boomerFrames++;
        }
    }
    if (gBallState.state == BALL_STATE_DESTROYED) {
        if (gPlayer.deathTimer == 0 && gControlMode != CONTROL_MODE_BALL_CAM) {
            if (gPlayerActor.stats->state != PLAYER_STATE_LOCATE) {
                playerSetState(PLAYER_STATE_LOCATE);
            } else {
                sprAnimStart(gPlayer.thought[1], &gGaribSprites[1], 0);
                gPlayer.locateGaribs = 0;
            }
        }
        gPlayerActor.vel.y -= gGravity;
        if (gBallState.lostTimer <= 0) {
            return;
        }
        gBall.flags &= ~(ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS);
        if (gBall.beh->squashMax != 0.0f) {
            pcl = pclSpawn(PCL_P, &gBall.pos, &gBall.vel, 0, 0);
            if (pcl != NULL) {
                pcl->spr.anim.desc.alphaEnd = 0;
                vec3Negate(&pcl->act.vel);
            }
            if ((gBallState.lostTimer & 3) == 0) {
                v.x = randInt(10) - 5;
                v.y = randInt(10) - 5;
                v.z = randInt(10) - 5;
                vec3Normalize(&v);
                actorSquash(&gBall, &v, (f32)(randInt(4) + 4) / 10.0, 10.0f);
                spread = (0x50 - gBallState.lostTimer) * 10;
                v.x = (randInt((u32)spread) - spread / 2.0f) / 15.0f;
                v.z = (randInt((u32)spread) - spread / 2.0f) / 15.0f;
                v.y = randInt((u32)spread) / 50.0f;
                gBall.vel = v;
            }
        } else {
            gBall.pos = gBall.prevPos;
        }
    }
    if (gBallState.lostTimer > 0) {
        gBallState.lostTimer--;
        if (gBallState.lostTimer == 0) {
            playerLoseLife();
        }
    }
}

/* Destroy the ball: a grown one throws pieces and ends its growth; kinds 6,
 * 1 and 3 shatter (ballShatter), the others burst (BALL_STATE_DESTROYED)
 * with the ball lost for 60 frames. */
void ballDestroy(void) {
    if (gBallState.state != BALL_STATE_DESTROYED) {
        if (gBallState.growth != 0.0f) {
            if (gBall.col->spheres[0].radius > gActBehRadius[gBallState.kind].sphereRadius + 0.7) {
                actorThrowPieces(&gBall, gSnowBitModel, 8, 1.0f);
            }
            powerUpEnd(POWERUP_SNOW);
        }
        if (gBallState.kind == BALL_KIND_CBALL || gBallState.kind == BALL_KIND_BOWLING || gBallState.kind == BALL_KIND_BEARING) {
            ballShatter();
        } else {
            gBallState.state = BALL_STATE_DESTROYED;
            gBall.flags &= ~ACTOR_FLAG_HIT_ACTORS;
            gBall.vel.y += 0.5;
            sfxPlayAt(0x8B, &gBall.pos, 100, 128);
            sfxSlotStart(gPlayer.sfx, SFX_BALL_GONE, 100, &gPlayerActor.pos, 0x8C);
            ballSetLost(60);
            gPlayer.locateGaribs = 0;
            if (gPlayer.deathTimer == 0 && gControlMode != CONTROL_MODE_BALL_CAM) {
                playerSetState(PLAYER_STATE_LOCATE);
            }
            gPlayerActor.vel.x *= 0.4;
            gPlayerActor.vel.y *= 0.4;
            gPlayerActor.vel.z *= 0.4;
            gBallState.hitGrace = 60;
            sfxSlotStart(&gBallState.sfx[1], 0x5B, 100, &gBall.pos, 0xA0);
        }
    }
}

/* The ball is lost for `frames` frames: taken from Glover and from an enemy
 * holder. `__inline`: ballShatter carries a copy; frames is an s32
 * (notes/matching/ball.md). */
__inline void ballSetLost(s32 frames) {
    gPlayer.blendTimer = frames;
    gBallState.lostTimer = frames;
    if (playerHoldsBall() == 1) {
        gPlayer.stateLock = 10;
        playerSetState(9);
#ifdef GLOVER_PORT
        gPlayerActor.flags = gPlayerActor.flags & ~0x40;
#else
        D_80290300.flags = D_80290300.flags & ~0x40;
#endif
    }
    gBall.owner = 0;
    if (gBallState.holder != 0) {
        nmeReleaseBall();
    }
    if (gPlayer.ridden != NULL) {
        nmeReleaseGlover();
    }
}

/* Turns the actor toward `dir` at `speed`, clamped to `max` (a negative speed
 * sets the turn directly). When the actor is the one gBall is tied to
 * and is of kind 0x1C, gBall is also pushed along `dir`, upward by at
 * least 2. */
void actorSquash(Actor *actor, Vec3f *dir, f32 speed, f32 max) {
    Quat axis;

    if (speed >= 0.0f) {
        speed *= actor->beh->squashScale;
        if (actor->stats->squash.f == 0.0f || actor->stats->squashFrame >= 4) {
            if (gBall.owner == actor && actor->kind == NME_BUGLE && gBallState.kind != BALL_KIND_BOWLING) {
                gBall.vel.x += speed * dir->x * 8.0f;
                gBall.vel.y += MAX(2.0f, ABS(speed * dir->y * 8.0f));
                gBall.vel.z += speed * dir->z * 8.0f;
            }
        }
        speed = MIN(speed, max);
        if (speed < ABS(actor->stats->squash.f)) {
            return;
        }
        if (actor->beh->squashFreq > 0.0f) {
            actor->stats->stretchXZ = speed + 1.0f;
            actor->stats->stretchY = 1.0f - speed;
        }
        actor->stats->squashFrame = 0;
    } else {
        actor->stats->stretchXZ = max;
        speed = -speed;
        actor->stats->stretchY = speed;
        actor->stats->squashFrame = -1;
    }
    vecXZPerp(&axis.xyz, dir);
    axis.w = acosTable(dir->y);
    vec3Normalize(&axis.xyz);
    axisAngleToQuat(&actor->stats->squashRot, &axis);
    actor->stats->squash.f = speed;
}

/* An enemy lets the ball go: no velocity, no holder, its owner kept for
 * ownerFrames, the ball's default flags back. */
void ballRelease(s16 ownerFrames) {
    gBall.vel = gVec3Zero;
    gBallState.state = BALL_STATE_FREE;
    gBallState.holder = 0;
    gBallState.holdOffset = gVec3Zero;
    gBallState.ownerTimer = ownerFrames;
    gBall.flags = gBall.flags | gBall.beh->flags;
}

void ballLetGo(void) {
#ifdef GLOVER_PORT
    gPlayerActor.shadow->alphaTo = 0xFF;
    gPlayerActor.shadow->alphaStep = 30;
#else
    D_80290300.unk0A4->alphaTo = 0xFF;
    D_80290300.unk0A4->alphaStep = 30;
#endif
    gBall.shadow->alphaTo = 0xFF;
    gBall.shadow->alphaStep = 30;
#ifdef GLOVER_PORT
    playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
#else
    playerScaleSize(&D_80290300.unk0B0->spheres[0].targetRadius, 13.0f);
#endif
    gPlayer.letGoFrames = 7;
    if (gCamera.follow == &gBall.pos) {
#ifdef GLOVER_PORT
        gCamera.follow = &gPlayerActor.pos;
        gCamera.lead = &gPlayerActor.vel;
#else
        gCamera.follow = &D_80290300.unk00C;
        gCamera.lead = &D_80290300.unk030;
#endif
    }
#ifdef GLOVER_PORT
    gPlayerActor.damping = gPlayerDamping;
#else
    D_80290300.unk048 = gPlayerDamping;
#endif
    if (gBallState.unk160 > 0) {
        gBallState.unk160 = 0;
    }
}

/* The ball's moveSpeed by kind, stored once on entering player state 14
 * (Glover above the ball, bouncing it). The case order is the ROM's
 * (notes/matching/ball.md). */
f32 ballBounceMoveSpeed(void) {
    switch (gBallKind) {
    case BALL_KIND_BOWLING:
    case BALL_KIND_BEARING:
        return 7.0f;
    case BALL_KIND_BEACH:
        return 6.0f;
    case BALL_KIND_CBALL:
        return 5.0f;
    case BALL_KIND_NORMAL:
    case BALL_KIND_POWER:
    case BALL_KIND_SNOW:
        return 8.0f;
    }
    return 0.0f;
}

/* The ball's moveSpeed while Glover pushes it: PLAYER_STATE_BALL's body
 * stores it every frame. */
f32 ballPushSpeed(void) {
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] != 0) {
        return 14.0f;
    }
    switch (gBallState.kind) {
    case BALL_KIND_NORMAL:
    case BALL_KIND_BOWLING:
    case BALL_KIND_POWER:
    case BALL_KIND_BEARING:
    case BALL_KIND_BEACH:
    case BALL_KIND_SNOW:
        return 7.0f;
    case BALL_KIND_CBALL:
        return 8.4f;
    }
    return 0.0f;
}

/* 1 when Glover stands on the ball: after a run of vetoes, within 0.8 of
 * the ball's radius across, and above it by less than the two radii + 5 (3
 * more when the ball's stats waterState is set). */
s32 ballPlayerOnTop(void) {
    f32 reach;
    f32 dy;

    if (gBallState.growth != 0.0f && gPlayerActor.stats->state == PLAYER_STATE_POUND) {
        return 0;
    }
    if (gBallInactive != 0) {
        return 0;
    }
    if (!(gBall.flags & ACTOR_FLAG_HIT_ACTORS)) {
        return 0;
    }
    if (gBall.pos.y + gBall.col->spheres[0].radius + gPlayerActor.vel.y > gPlayerActor.pos.y) {
        return 0;
    }
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_VANISH)] != 0) {
        return 0;
    }
    if (gPlayer.stateFrames < 2) {
        return 0;
    }
    if (gBall.stats->warp != NULL) {
        return 0;
    }
    if (gPlayerActor.stats->warp != NULL) {
        return 0;
    }
    if (gBallState.state == BALL_STATE_HELD || gBallState.state == BALL_STATE_INSIDE) {
        return 0;
    }
    if (gPlayerActor.vel.y > 0.0f && gPlayerActor.stats->state != PLAYER_STATE_POUND_LAND && gPlayer.unk532 == 0) {
        return 0;
    }
    if (gBall.col->onGround == 0 && gBall.stats->waterState == WATER_OUT) {
        return 0;
    }
    if (!(vecXZDist(&gPlayerActor.pos, &gBall.pos) < gBall.col->spheres[0].radius * 0.8)) {
        return 0;
    }
    if (gPlayer.unk532 != 0
        && gPlayerActor.pos.y - gPlayerActor.radius - gPlayerActor.vel.y > gBall.pos.y) {
        return 1;
    }
    reach = gPlayerActor.radius + gBall.col->spheres[0].radius + 5.0;
    dy = gPlayerActor.pos.y - gBall.pos.y;
    if (gBall.stats->waterState != WATER_OUT) {
        reach += 3.0;
    }
    if (ABS(dy) < reach) {
        return 1;
    }
    return 0;
}

/* Ease Glover toward the push spot (ballPushSpot) by sPushEase, which eases
 * toward 1 while the ball runs toward him and toward the stick's push
 * otherwise. The dot product's spelling: notes/matching/ball.md. */
void playerEaseToPushSpot(void) {
    Vec3f step;
    Vec3f target;
    Vec3f ahead;
    Vec3f toAhead;
    s32 aligned;
    s32 snap;
    f32 ease;
    f32 dot;

    snap = 0;
    aligned = ballPushSpot(&target, &ahead);
    gPlayerActor.vel.y = 0.0f;
#ifdef GLOVER_PORT
    if ((gPlayerActor.flags & 0x2000) || gPlayer.catapult != NULL) {
#else
    if ((D_80290300.flags & 0x2000) || gPlayer.catapult != NULL) {
#endif
        gPlayerActor.pos = target;
        return;
    }
    toAhead.x = ahead.x - gPlayerActor.pos.x;
    toAhead.y = ahead.y - gPlayerActor.pos.y;
    toAhead.z = ahead.z - gPlayerActor.pos.z;
    if (aligned != 0) {
        dot = toAhead.x * gBall.vel.x + toAhead.z * gBall.vel.z;
        if (dot < gPlayerActor.vel.y) {
            snap = 1;
            sPushEaseTarget = 1.0f;
        }
    } else {
        dot = toAhead.x * gBall.vel.x + toAhead.z * gBall.vel.z;
        if (dot > gPlayerActor.vel.y) {
            snap = 1;
            sPushEaseTarget = 1.0f;
        }
    }
    if (snap == 0) {
        sPushEaseTarget = MIN(gPads[gPadPort].stickMag / 100.0f / 2.0f, 1.0f);
    }
    sPushEase += (sPushEaseTarget - sPushEase) / 4.0f;
    ease = sPushEase < 0.3 ? 0.3f : sPushEase;
    if (gPads[gPadPort].stickMag != 0.0f) {
        sPushEaseTarget = ease = sPushEase = 1.0f;
    }
    step.x = target.x - gPlayerActor.pos.x;
    step.y = target.y - gPlayerActor.pos.y;
    step.z = target.z - gPlayerActor.pos.z;
    step.x *= ease;
    step.y *= ease;
    step.z *= ease;
    gPlayerActor.pos.x += step.x;
    gPlayerActor.pos.y += step.y;
    gPlayerActor.pos.z += step.z;
    if (gPlayerActor.stats->state == PLAYER_STATE_BALL && gBall.col->onGround == 0
        && gPlayerActor.pos.y < gBall.pos.y && gBallState.kind != BALL_KIND_BEACH) {
        gPlayerActor.pos.y = gBall.pos.y;
    }
}

/* The spot behind the ball, opposite Glover's facing at the ball's radius
 * (target), and the same offset turned along the ball's motion (ahead);
 * returns 1 when the ball is still or moves within 1 rad of Glover's yaw.
 * Needs tools/fixup_asm.py's pass 0c; spellings: notes/matching/ball.md. */
static s32 ballPushSpot(Vec3f *target, Vec3f *ahead) {
    Vec3f off;
    Vec3f offAhead;
    f32 dx;
    f32 dz;
    f32 heading;

    off.x = 0.0f;
    off.y = 0.0f;
    off.z = MAX(-5.0, gBall.col->spheres[0].radius - 9.0) / (0.05 * 0.05) * gPlayerSizeScale * MIN(0.05, gPlayerActor.scale.x);
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0) {
        if (gBall.col->spheres[0].radius < 9.0) {
            off.y = 9.0 - gBall.col->spheres[0].radius;
        }
        off.z -= 2.0f;
    }
    vec3RotateAxis(&off, &off, -gPlayerActor.rot.x, AXIS_X);
    offAhead = off;
    vec3RotateY(&off, &off, angleWrap(gPlayerActor.rot.y + 3.141592654));
    target->x = gBall.pos.x + off.x;
    target->y = gBall.pos.y + off.y;
    target->z = gBall.pos.z + off.z;
    dx = gBall.pos.x - gBall.prevPos.x;
    dz = gBall.pos.z - gBall.prevPos.z;
    heading = angleWrap(atan2Table(dx, dz));
    vec3RotateY(&offAhead, &offAhead, heading);
    ahead->x = gBall.pos.x + offAhead.x;
    ahead->y = gBall.pos.y + offAhead.y;
    ahead->z = gBall.pos.z + offAhead.z;
    if ((dx == 0.0f && dz == 0.0f) || angleDist(heading, gPlayerActor.rot.y) < 1.0f) {
        return 1;
    }
    return 0;
}

/* Put Glover on the push spot. */
void playerSnapToPushSpot(void) {
    Vec3f ahead;

    ballPushSpot(&gPlayerActor.pos, &ahead);
}

/* The ball while Glover carries it: the hold height steered by his
 * animation (raised for a throw, dropped for a slam, bounced, sunk), then
 * the ball put at the hand. Spellings: notes/matching/ball.md. */
void ballCarry(void) {
    Vec3f v;
    s32 moved;
    f32 y;
    f32 vy;
    f32 t;

    moved = 0;
    v.x = 0.0f;
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0) {
        sBallHoldHeight = 14.5f;
    } else {
        sBallHoldHeight = 16.5f;
    }
    switch (gPlayerActor.anim->seg) {
    case 0x10:
        gBall.spin.w *= 0.8;
        if (gPlayerActor.anim->speed > 0.0f && nmeAnimPassed(1285.0f, &gPlayerActor)) {
            gBallHoldOffset = 0.0f;
            playerScaleSize(&gBallHoldTarget, (sBallHoldHeight - 3.0f) + (gBall.col->spheres[0].radius - gPlayerSizeScale * 9.0 / 0.05) * 0.9);
        } else if (gPlayerActor.anim->speed < 0.0f && gPlayerActor.anim->frame <= 1286.0f &&
                   gPlayerActor.anim->speed + 1286.0f < gPlayerActor.anim->frame) {
            gBallHoldTarget = 0.0f;
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, gBall.col->spheres[0].targetRadius + 0.05);
        }
        if (ABS(gBall.radius - 9.0) > 0.2) {
            y = gPlayerActor.pos.y;
            vy = gPlayerActor.vel.y;
            playerEaseToPushSpot();
            moved = 1;
            gPlayerActor.pos.y = y;
            gPlayerActor.vel.y = vy;
        }
        gBallHoldOffset += CLAMP((gBallHoldTarget - gBallHoldOffset) / 2.0f, -sBallHoldStep, sBallHoldStep);
        break;
    case 0xE:
        v.x = 1.0f;
        v.y = 0.0f;
        v.z = 0.0f;
        vec3RotateY(&gBall.spin.xyz, &v, gPlayerActor.rot.y);
        gBall.spin.w = -4.05 / gBall.radius;
        gBallHoldOffset += CLAMP((gBallHoldTarget - gBallHoldOffset) / 2.0f, -sBallHoldStep, sBallHoldStep);
        break;
    case 0x41:
        gBallHoldTarget = 0.0f;
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, gBall.col->spheres[0].targetRadius + 0.05);
        if (gBallHoldOffset != gBallHoldTarget) {
            gBallHoldOffset += CLAMP((gBallHoldTarget - gBallHoldOffset) / 2.0f, -sBallHoldStep, sBallHoldStep);
        }
        if (ABS(gBall.radius - 9.0) > 0.2) {
            y = gPlayerActor.pos.y;
            vy = gPlayerActor.vel.y;
            playerEaseToPushSpot();
            moved = 1;
            gPlayerActor.pos.y = y;
            gPlayerActor.vel.y = vy;
        }
        break;
    case 0x38:
        if (gPlayerActor.anim->frame < 413.0f) {
            gBallHoldOffset = 0.0f;
            playerScaleSize(&gBallHoldTarget, sBallHoldHeight + (gBall.col->spheres[0].radius - gPlayerSizeScale * 9.0 / 0.05) * 0.85);
        } else if (gBallHoldOffset != gBallHoldTarget) {
            gBallHoldOffset += CLAMP((gBallHoldTarget - gBallHoldOffset) / 2.0f, -sBallHoldStep, sBallHoldStep);
            gBall.spin.xyz = gUpAxisAngle.xyz;
            t = ABS(gBall.spin.w);
            if (t <= 0.01) {
                sfxPlayAt(0xA8, &gBall.pos, 100, 0x80);
            }
            gBall.spin.w = 2.0f;
        }
        break;
    case 0x40:
        if (gBallState.unk160 > 0) {
            ballEndGrowth();
        }
        playerScaleSize(&gBallHoldTarget, sBallHoldHeight + (gBall.col->spheres[0].radius - gPlayerSizeScale * 9.0 / 0.05) * 0.85);
        if (gBallHoldOffset != gBallHoldTarget) {
            gBallHoldOffset += CLAMP((gBallHoldTarget - gBallHoldOffset) / 2.0f, -sBallHoldStep, sBallHoldStep);
        }
        break;
    case 3:
        gBallHoldOffset -= 0.5;
        break;
    default:
        gBallHoldOffset = 0.0f;
        break;
    }
    v.y = 0.0f;
    if (gBallHoldOffset != 0.0f) {
        v.z = 0.0f;
    } else {
        v.z = gBall.col->spheres[0].radius - gPlayerSizeScale * 9.0 / 0.05;
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0) {
            v.z -= 2.0f;
        }
        vec3RotateAxis(&v, &v, 1.0f - gPlayerActor.rot.x, AXIS_X);
        vec3RotateY(&v, &v, angleWrap(gPlayerActor.rot.y + 3.141592654));
    }
    v.y -= gBallHoldOffset;
    if (moved) {
        gBall.pos.y = gPlayerActor.pos.y - v.y;
    } else {
        gBall.pos.x = gPlayerActor.pos.x - v.x;
        gBall.pos.y = gPlayerActor.pos.y - v.y;
        gBall.pos.z = gPlayerActor.pos.z - v.z;
    }
    ballTurnWithPlayer();
    if (gPlayerActor.stats->state != 0x2B) {
        gBall.spin.w = 0.0f;
    }
}

/* Turn the ball's orientation with Glover's change of yaw and pitch since
 * the last frame (D_80290300 is gPlayerActor + 0x28). Why the member and the
 * store order: notes/matching/ball.md. */
void ballTurnWithPlayer(void) {
    Quat pitchAxis;
    Quat turn;

#ifdef GLOVER_PORT
    gUpAxisAngle.w = gPlayerActor.rot.y - gPlayer.unk520.y;
    axisAngleToQuat(&turn, &gUpAxisAngle);
    quatMul(&gBall.orient, &turn, &gBall.orient);
    pitchAxis.xyz.z = -sinf(gPlayerActor.rot.y);
    pitchAxis.xyz.x = cosf(gPlayerActor.rot.y);
    pitchAxis.xyz.y = 0.0f;
    pitchAxis.w = gPlayerActor.rot.x - gPlayer.unk520.x;
#else
    gUpAxisAngle.w = D_80290300.unk054 - gPlayer.unk520.y;
    axisAngleToQuat(&turn, &gUpAxisAngle);
    quatMul(&gBall.orient, &turn, &gBall.orient);
    pitchAxis.xyz.z = -sinf(D_80290300.unk054);
    pitchAxis.xyz.x = cosf(D_80290300.unk054);
    pitchAxis.xyz.y = 0.0f;
    pitchAxis.w = D_80290300.unk050 - gPlayer.unk520.x;
#endif
    axisAngleToQuat(&turn, &pitchAxis);
    quatMul(&gBall.orient, &turn, &gBall.orient);
}

/* Should the camera follow the ball: Glover in PLAYER_STATE_BALL, 5, 14 or
 * 15? `ret` is the ROM's (notes/matching/ball.md). */
s32 ballCameraWanted(void) {
    s16 state;
    s32 ret;

    ret = 0;
    if (gBallInactive == 0) {
#ifdef GLOVER_PORT
        state = gPlayerActor.stats->state;
#else
        state = D_80290300.unk0AC->unk04;
#endif
        if (state == 3 || state == 5 || state == 14 || state == 15) {
            ret = 1;
        }
    }
    return ret;
}

void actorTopPlane(Actor *actor, Plane **best, s32 *bestIdx);
void quatSlerp(Quat *from, Quat *to, f32 t, Quat *res);

/* An actor's spin from its motion (dx, dz). Rolling (ACTOR_FLAG_SPIN) on a
 * surface, it turns about normal x direction by distance / radius, the motion
 * taken relative to a pushing platform and slowed and blended on slippery
 * surfaces; in the air about the horizontal axis across its path; without
 * the flag it turns its heading instead. The repeated `k >= 0.0f` test is
 * required by the ROM (owner ruling of 2026-12-09, HANDOFF.md); spellings:
 * notes/matching/ball.md. */
void actorRoll(Actor *actor, f32 dx, f32 dz) {
    Vec3f move;
    Vec3f platMove;
    Quat spin;
    Quat from;
    Quat to;
    Plane *plane;
    s32 idx;
    Plat *plat;
    f32 len;
    f32 k;
    f32 slow;

    plane = NULL;
    if (actor->radius == 0.0f) {
        return;
    }
    if (actor->flags & ACTOR_FLAG_SPIN) {
        if (actor->col->planes[0] != NULL) {
            actorTopPlane(actor, &plane, &idx);
            if (plane->n.y <= 0.0f) {
                k = actor->vel.x * plane->n.x + actor->vel.y * plane->n.y + actor->vel.z * plane->n.z;
                if (k >= 0.0f) {
                    if (k >= 0.0f) {       /* the repeated test: owner ruling 2026-12-09 */
                        return;
                    }
                }
            }
            if (actor->col->isFloor[idx] == 0) {
                plat = actor->col->plats[2];
            } else {
                plat = actor->col->plats[0];
            }
            if (dx == 0.0f && dz == 0.0f) {
                if (actor->col != NULL && actor->col->plats[1] != NULL && (actor->col->plats[1]->flags & PLAT_FLAG_CARRIES)) {
                    move.x = actor->pos.x - actor->carryPos.x;
                    move.y = actor->pos.y - actor->carryPos.y;
                    move.z = actor->pos.z - actor->carryPos.z;
                } else {
                    move.x = actor->pos.x - actor->prevPos.x;
                    move.y = actor->pos.y - actor->prevPos.y;
                    move.z = actor->pos.z - actor->prevPos.z;
                }
            } else {
                move.x = dx;
                move.y = 0.0f;
                move.z = dz;
            }
            if (plat != NULL && (plat->flags & PLAT_FLAG_CARRIES) && plat->pull == 0.0f) {
                if (plat->spin != NULL) {
                    vec3RotateQuat(&platMove, &plat->carry, &plat->act.orient);
                    move.x -= platMove.x;
                    move.y -= platMove.y;
                    move.z -= platMove.z;
                } else {
                    move.x -= plat->carry.x;
                    move.y -= plat->carry.y;
                    move.z -= plat->carry.z;
                }
            }
            k = move.x * plane->n.x + move.y * plane->n.y + move.z * plane->n.z;
            len = sqrtf(MAX(0.0f, move.x * move.x + move.y * move.y + move.z * move.z - k * k));
            if (len != 0.0f) {
                move.x *= 1.0f / len;
                move.y *= 1.0f / len;
                move.z *= 1.0f / len;
                k = gSurfTypes[plane->surf].slip / 3.0f;
                slow = 1.0f;
                slow /= MAX(1.0f, k);
                len *= slow;
                vec3Cross(&spin.xyz, &plane->n, &move);
                spin.w = len / actor->radius;
            } else {
                spin.w = spin.xyz.x = spin.xyz.y = spin.xyz.z = 0.0f;
            }
            slow = 1.0f;
            slow /= MAX(1.0f, (gSurfTypes[plane->surf].slip - 1.0f) * 3.0f);
            if (slow == 1.0f) {
                actor->spin = spin;
                return;
            }
            axisAngleToQuat(&to, &spin);
            axisAngleToQuat(&from, &actor->spin);
            quatSlerp(&from, &to, slow, &spin);
            if (len == 0.0f && spin.w >= 0.999) {
                spin = gQuatIdentity;
            }
            quatToAxisAngle(&actor->spin, &spin);
        } else {
            len = sqrtf(dx * dx + dz * dz);
            actor->spin.w = len / actor->radius;
            if (len != 0.0f) {
                actor->spin.xyz.x = dz / len;
                actor->spin.xyz.y = 0.0f;
                actor->spin.xyz.z = -dx / len;
            }
        }
    } else {
        len = sqrtf(dx * dx + dz * dz);
        actor->rot.x = angleWrap(actor->rot.x + len / actor->radius);
        if (len > 0.1 || (actor == &gBall && gPlayerActor.stats->state == PLAYER_STATE_ON_BALL && len != 0.0f)) {
            actor->targetRot.y = angleWrap(atan2Table(dz, -dx) + 4.712388981);
        }
    }
}

/* Pushes the actor by the platform it rides (the platform's velocity, rotated
 * by a spinning platform's angle) less its own last move, scaled down on soft
 * surfaces.  The divisor is clamped to at least 1 per use: the ROM tests
 * f < 1.0 twice and divides on the false arm each time. */
void actorRollWithPlatform(Actor *actor) {
    Plat *plat = actor->col->plats[0];
    f32 x;
    f32 z;
    f32 ang;
    f32 vx;
    f32 vz;

    if ((actor->flags & ACTOR_FLAG_SPIN) && actor->col->planes[0] != NULL) {
        actorRoll(actor, 0.0f, 0.0f);
        return;
    }
    if (plat != NULL && (plat->flags & PLAT_FLAG_CARRIES) && plat->pull == 0.0f) {
        if (plat->spin != NULL) {
            ang = -plat->spin->angle.y;
            vx = -plat->carry.x;
            vz = -plat->carry.z;
            x = cosf(ang) * vx - sinf(ang) * vz;
            z = cosf(ang) * vz + sinf(ang) * vx;
        } else {
            x = -plat->carry.x;
            z = -plat->carry.z;
        }
        x -= actor->prevPos.x - actor->pos.x;
        z -= actor->prevPos.z - actor->pos.z;
    } else {
        x = actor->pos.x - actor->prevPos.x;
        z = actor->pos.z - actor->prevPos.z;
    }
    if (actor->col->planes[0] != NULL && gSurfTypes[actor->col->planes[0]->surf].slip > 1.0f) {
        f32 f = gSurfTypes[actor->col->planes[0]->surf].slip / 2.0f;

        x /= (f < 1.0f) ? 1.0f : f;
        z /= (f < 1.0f) ? 1.0f : f;
    }
    actorRoll(actor, x, z);
}

/* Of the up to four planes the actor touches, the one whose normal points
 * most upward, and its index. The compare's order: notes/matching/ball.md. */
void actorTopPlane(Actor *actor, Plane **best, s32 *bestIdx) {
    s32 i;

    *best = actor->col->planes[0];
    *bestIdx = 0;
    for (i = 1; i < 4; i++) {
        Plane *plane = actor->col->planes[i];

        if (plane != NULL) {
            if (plane->n.y > (*best)->n.y) {
                *best = plane;
                *bestIdx = i;
            }
        }
    }
}

/* The ball shatters (kinds 6, 1, 3): out of sight, pieces thrown by kind,
 * lost for 30 frames, contacts cleared, BALL_STATE_DESTROYED. */
void ballShatter(void) {
    s32 i;

    gBall.col->spheres[0].radius = gBall.col->spheres[0].targetRadius = 0.0f;
    gBall.alpha = 0;
    gBall.scale.x = gBall.scale.y = gBall.scale.z = 0.0f;
    switch (gBallState.kind) {
    case BALL_KIND_CBALL:
        sfxPlayAt(0x8A, &gBall.pos, 100, 128);
        actorThrowPieces(&gBall, gBallBitModel, 10, 1.0f);
        break;
    case BALL_KIND_BOWLING:
        sfxPlayAt(0x13A, &gBall.pos, 100, 128);
        actorThrowPieces(&gBall, gBallBitModel, 10, 1.2f);
        break;
    case BALL_KIND_BEARING:
        sfxPlayAt(0x8A, &gBall.pos, 100, 150);
        actorThrowPieces(&gBall, gBallBitModel, 8, 0.8f);
        break;
    }
    ballSetLost(30);
    gBall.flags &= ~ACTOR_FLAG_HIT_WORLD;
    for (i = 0; i < 4; i++) {
        gBall.col->planes[i] = NULL;
    }
    gBall.col->onGround = 0;
    gBallState.state = BALL_STATE_DESTROYED;
    gBallState.unk160 = 0;
    sfxSlotStart(gPlayer.sfx, SFX_BALL_GONE, 100, &gPlayerActor.pos, 0x8C);
}

/* Throws n particles out of the actor in a ring: each one starts at the
 * actor, flies up and out at a random height, turned about y by a step of
 * 2pi/n from pi with a little jitter, and is scaled by `speed`.  The mode-6
 * test is inverted against intuition but is the ROM's: the non-player case
 * and mode 6 both get 100. */
void actorThrowPieces(Actor *actor, struct ActSkel *model, s32 n, f32 speed) {
    s32 i;
    f32 step;
    f32 ang;
    Pcl *pcl;
    Vec3f dir;
    Vec3f pos;

    step = 6.283185308 / n;
    ang = 3.1415927f;
    for (i = 0; i < n; i++) {
        pos = actor->pos;
        dir.x = 0.0f;
        dir.y = randInt(8) + 10;
        dir.z = randInt(6) + 5;
        dir.x *= 0.7;
        dir.y *= 0.7;
        dir.z *= 0.7;
        vec3RotateY(&dir, &dir, ang + (randInt(11) - 5) / 20.0f);
        ang += step;
        pcl = pclSpawn(PCL_BURSTER, &pos, &dir, 0, 0);
        if (pcl != NULL) {
            pcl->act.model = model;
            pcl->act.timer = pcl->life -= 4;
            pcl->act.damping = 0.92f;
            pcl->act.flags = (pcl->act.flags | 0x12000) & ~ACTOR_FLAG_HIT_WORLD;
            pcl->act.scale.x *= (randInt(6) + 6) / 35.0f * speed;
            pcl->act.scale.y *= (randInt(6) + 6) / 35.0f * speed;
            pcl->act.scale.z *= (randInt(6) + 6) / 35.0f * speed;
            if (actor == &gBall && gBallState.kind != BALL_KIND_CBALL) {
                pcl->act.alpha = 0xFF;
            } else {
                pcl->act.alpha = 100;
            }
            pcl->act.rotVel[0] = randInt(10) / 5.0f;
            pcl->act.rotVel[1] = randInt(10) / 5.0f;
        }
    }
}

/* Every pixel of gBallTextures[tex] keeps its low nibble and takes the
 * current kind's pixel + 1 (at most 15) as its high nibble. The clamp's
 * spelling: notes/matching/ball.md. */
void ballTextureMixKind(s32 tex) {
    s32 j;
    s32 i;

    for (j = 0; j < 16; j++) {
        for (i = 0; i < 16; i++) {
            s32 px = i * 16 + j;
            s32 shade;

            ((u8 *)gBallTextures[tex]->pixels)[px] = ((u8 *)gBallTextures[tex]->pixels)[px] & 0xF;
            shade = (((u8 *)gBallTextures[gBallState.kind]->pixels)[px] & 0xF) + 1;
            ((u8 *)gBallTextures[tex]->pixels)[px] =
                ((u8 *)gBallTextures[tex]->pixels)[px] + ((shade < 16 ? shade : 15) << 4);
        }
    }
}

/* Blend texture dst's colour table between its first row and texture src's
 * by t (RGBA5551); from t = 0.99 to 2 the first row is copied down. The int
 * arguments and the reuse of c0: notes/matching/ball.md. */
void ballBlendPalette(s32 dst, s32 src, f32 t) {
    s32 i;
    s32 j;

    for (i = 0; i < 16; i++) {
        if (t >= 0.99) {
            if (t <= 2.0f) {
                for (j = 1; j < 16; j++) {
                    ((u16 *)gBallTextures[dst]->palette)[j * 16 + i] = ((u16 *)gBallTextures[dst]->palette)[i];
                }
            }
        } else {
            for (j = 1; j < 16; j++) {
                u16 c0 = ((u16 *)gBallTextures[dst]->palette)[i];
                u16 c1 = ((u16 *)gBallTextures[src]->palette)[j - 1];
                f32 r = (c0 >> 11) * t + (c1 >> 11) * (1.0f - t);
                f32 g = ((c0 & 0x7C0) >> 6) * t + ((c1 & 0x7C0) >> 6) * (1.0f - t);
                f32 b = ((c0 & 0x3E) >> 1) * t + ((c1 & 0x3E) >> 1) * (1.0f - t);

                c0 = (((s32)r << 11) + ((s32)g << 6) + ((s32)b << 1)) | 1;
                ((u16 *)gBallTextures[dst]->palette)[j * 16 + i] = c0;
            }
        }
    }
}

/* Change the ball's kind: kind 6 brings its own model, the other kinds'
 * power-up timers are cleared, and the look blends from the old kind. Why
 * gBallKind here, and gBallSpareModel's bound: notes/matching/ball.md. */
void ballSetKind(s32 kind) {
    s32 i;
    s32 old;

    if ((kind == BALL_KIND_CBALL && gBallKind != kind) || (gBallKind == BALL_KIND_CBALL && kind != BALL_KIND_CBALL)) {
        struct ActSkel *model = gBallSpareModel;

        gBallSpareModel = gBall.model;
        gBall.model = model;
        actorUnlink(&gBall);
        actorLink(&gBall);
    }
    for (i = 1; i < 7; i++) {
        if (i != kind) {
            /* the fifteen words from gPlayerStats[5] (bullet.c's
             * gloverAddEffectTime walks them), entries 7..12 here */
            gPlayerStats[i + 11] = 0;
        }
    }
    old = gBallKind;
    gBallState.lookFrames = 0;
    gBallKind = kind;
    gBallState.prevKind = old;
    ballBlendPalette(gBallKind, old, 0);
}

/* End the ball's growth: the sound, the kind's potion (powerUpStart), a
 * spin, and unk160 counting up from -20. The store order:
 * notes/matching/ball.md. */
void ballEndGrowth(void) {
    sfxPlayAt(0xB0, &gBall.pos, 100, 128);
    gBallState.growth = 0.0f;
    powerUpStart(gBallKindPowerUp[gBallState.kind], -1);
    /* The ROM copies three floats here as one aggregate (three lw/sw) and
     * stores the fourth separately: an axis and an angle (axisAngleToQuat
     * takes them as such). This is one of the sites that gave Quat its
     * Vec3f first member (include/maths.h). */
    gBall.spin.xyz = gUpAxisAngle.xyz;
    gBallState.unk160 = -20;
    gBall.spin.w = 2.0f;
    pclBurst(&gBall.pos, 5, PCL_STAR);
}

void ballPlaceHitMarks(void) {
    s32 i;

    for (i = 0; i < gBallState.hits; i++) {
        gBallHitMarks[i].pos = gBall.pos;
        gBallHitMarks[i].scale = gBall.scale;
        gBallHitMarks[i].scale.x += sHitMarkScale;
        gBallHitMarks[i].scale.y += sHitMarkScale;
        gBallHitMarks[i].scale.z += sHitMarkScale;
        quatMul(&gBallHitMarks[i].orient, &gBall.orient, &gBallHitMarks[i].spin);
        *gBallHitMarks[i].stats = *gBall.stats;
    }
}

/* Shrink a grown ball: pieces while it is above its kind's stock radius,
 * the target and the radius lowered, and the growth ended once the target is
 * down to the stock radius. Spellings: notes/matching/ball.md. */
static void ballShrink(f32 pieceSpeed, f32 targetStep, f32 radiusStep) {
    if ((f64) gBall.col->spheres[0].radius > (f64) gActBehRadius[gBallState.kind].sphereRadius + 0.7) {
        actorThrowPieces(&gBall, gSnowBitModel, 8, pieceSpeed);
    }
    gBall.col->spheres[0].targetRadius -= targetStep;
    gBall.col->spheres[0].radius -= radiusStep;
    if (gBall.col->spheres[0].targetRadius <= gActBehRadius[gBallState.kind].sphereRadius) {
        powerUpEnd(POWERUP_SNOW);
    }
}

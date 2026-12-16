/*
 * levelcode.c -- each level's own frame code, and the level clock.
 *
 * levelCodeUpdate runs once a frame in a level: the current level's own
 * function (a switch on the level; the boss fights carnivalBossUpdate,
 * piratesBossUpdate, prehistBossUpdate, fearBossUpdate, the flying level
 * spaceBoss2Update, wayroomUpdate, the credits fly-through flythru2Update,
 * and others' functions), then the level's clock, which ends the level
 * when it runs out. setFlythr2 starts LEVEL_FLYTHRU2.
 *
 * Records: the level table's timeLimit (Level, game.c), the bosses' Nme
 * records (gNmes[0]). Entry points: levelCodeUpdate, setFlythr2.
 *
 * How it was carved and matched: notes/matching/levelcode.md.
 */
#include "common.h"
#include "types.h"
#include "PR/os_system.h"
#include "PR/os_cont.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "cameo.h"
#include "camera.h"
#include "cheat.h"
#include "collect.h"
#include "collide.h"
#include "crc.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "jalloc.h"
#include "levplat.h"
#include "light.h"
#include "lzss.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "messages.h"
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
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#ifdef GLOVER_PORT
#include "wind.h"
#endif
#include "worldobj.h"

/* This object's .bss, in first-declaration order (the .bss rule). It
 * stands above include/levelcode.h because most of it is static, which a
 * header cannot declare ahead of the definition. */
static s16 sClockFrames;
static Plat *sFearPlate;
static Vec3f sFearBoltFrom;
static Vec3f sFearBoltTo;
static Vec3f sSpaceLook;
static Vec3f sSpaceEyeOffset;
static Vec3f sSpaceEye;
static Vec3f sSpaceLookAt;
static f32 sSpaceAngles[3];
static s32 sSpaceFireTimer;
static Spr sSpaceSight;
static u8 sSpaceSightTarget;
static s32 sSpacePanelIn;
static s32 sCheatShowIndex;
static s32 sCheatShowAlpha;
static f32 sCheatShowSlide;
static s32 sCheatShowOff;
s32 gSpaceShield;
s16 gClock;
static Actor sBossProp;
Actor gBossWeapon;
Spr *gFearHands[2];
static Vec3f sBossCamFollow;

#include "levelcode.h"

/* What D_80299244 points to: this file reads the float at +4 and stores
 * the one at +0x10. */
typedef struct Unk80299244 {
    /* 0x00 */ u8  pad00[4];
    /* 0x04 */ f32 cornerY;
    /* 0x08 */ u8  pad08[8];
    /* 0x10 */ f32 sizeY;
} Unk80299244;
#ifdef GLOVER_PORT
/* Splat's D_801EE8E4 is gActBeh[51].accel seen as a Vec3f. */
#define D_801EE8E4 (*(Vec3f *)((u8 *)gActBeh + 0xFF4))
/* Splat's D_80299244 is gWindList.sentinel.prev. */
#define D_80299244 ((Unk80299244 *)gWindList.sentinel.prev)
#else
extern Unk80299244 *D_80299244;
#endif


/* This object's .data, in the ROM's order (the order of the definitions is
 * the layout). gClockDelay and gTimeUpTimer are game.c's too. */
static f32 sClockPulse = 0.0f;
s16 gClockDelay = 4;
static s16 sClockStartSfx = 177;
static s16 sClockTickSfx = 180;
static s16 sTimeUpFrames = 60;
s16 gTimeUpTimer = 0;
static Quat sPiratesSpinAxis = { { 102.0f, -46.0f, 55.0f }, -0.057119865f };
static u8 sCarnivalBlastTimer = 0;
static u8 sCarnivalLaunchTimer = 0;
static u8 sCarnivalWeightFollow = 0;
static u8 sCarnivalFinalSpin = 0;
/* UNKNOWN: a word nothing references, kept for the address behind it. */
static s32 D_801E76F4 = 1;
static s16 sFearPlateTimer = 0;
static u8 sFearPlayerZap = 0;
static u8 sFearBallZap = 0;
static u8 D_801E76FC = 0;
static u8 sFearDeathTimer = 0;
static s32 sFearChargeSfx = 0;
static s32 sFearThunderDone = 0;
static u8 sFearBoltTimer = 0;
/* UNKNOWN: 0x20 bytes nothing references; read as halfwords, five (x, 122,
 * z) triples and a zero. The element type is a guess. */
static s16 D_801E770C[16] = {
    -315, 122, -56, -189, 122, -179, 0, 122, -222, 0, 0, 0, 317, 122, -54, 0,
};
static f32 sSpaceEyeLag = 0.9f;
static f32 sSpaceLookLag = 0.8f;
static f32 sSpacePitchDiv = 2000.0f;
static f32 sSpaceYawDiv = 2000.0f;
static s32 sSpaceFireDelay = 15;
static f32 sSpacePitchStart = 6.25f;
static u8 sSpaceSightAlpha = 0xF0;
static f32 sSpacePanelRate = 7.0f;



#ifdef GLOVER_PORT
/* Splat's D_801F0320 is &gBulletSprites[10]. */
#define D_801F0320 gBulletSprites[10]
#else
extern WidgetDesc D_801F0320;
#endif


extern Level gLevels[];

extern LevelBest gBestTimes[];








#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif




f32 sqrtf(f32 x);
MdlNode *mdlFindNode(MdlNode *arg0, s32 arg1);
s32 sprintf(char *s, const char *fmt, ...);
static void piratesBossUpdate(void);
static void carnivalBossUpdate(void);
static void fearBossUpdate(void);
static void prehistBossUpdate(void);
static void piratesBonusUpdate(void);
static void wayroomUpdate(void);
static void spaceBoss2Update(void);
static void flythru2Update(void);
f32 findFloor(Vec3f *pos, struct ObjPlane **arg1, void **arg2, struct ActCol *col);
static void platGoToStop(Plat *o, s32 stop);
static void platIdGoToStop(s16 id, s16 stop);

/* The head of this object's .rodata run (notes/STITCH_FREE.md). */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* The per-level frame: unless the level is over (gWorldFrozen), the level's own
 * frame function; then the level's clock. The clock starts gClockDelay seconds
 * in (a "second" is sClockFrames frames, 20 or 17 by osTvType), counts
 * gClock down from the level table's limit with a tick sound, pulses the
 * digits for ten frames after each tick (sClockPulse), and at zero ends the
 * level: gWorldFrozen is set, "time up" grows in over ten frames and
 * levelExitRequest is called when gTimeUpTimer has run down. A limit of -1 is no
 * clock, except that in the time trial the level gets one anyway (4 at
 * frame 0, then the best time on record).
 * What the ROM decided: notes/matching/levelcode.md. */
void levelCodeUpdate(void) {
    char buf[8];

    if (gWorldFrozen == 0) {
        switch (gGameState[0].level) {
        case LEVEL_ATLANTIS_BOSS:
            break;
        case LEVEL_SPBTWEEN:
            spBtweenUpdate();
            break;
        case LEVEL_CARNIVAL_BOSS:
            carnivalBossUpdate();
            break;
        case LEVEL_PIRATES_BOSS:
            piratesBossUpdate();
            break;
        case LEVEL_FEAR_BOSS:
            fearBossUpdate();
            break;
        case LEVEL_PREHIST_BOSS:
            prehistBossUpdate();
            break;
        case LEVEL_SPACE_BOSS_2:
            spaceBoss2Update();
            break;
        case LEVEL_ATLANTIS_BONUS:
            atBonus();
            break;
        case LEVEL_CARNIVAL_BONUS:
            carnivalBonusUpdate();
            break;
        case LEVEL_PREHIST_BONUS:
            prehistBonusUpdate();
            break;
        case LEVEL_FEAR_BONUS:
            fearBonusUpdate();
            break;
        case LEVEL_PIRATES_BONUS:
            piratesBonusUpdate();
            break;
        case LEVEL_WAYROOM:
            wayroomUpdate();
            break;
        case LEVEL_PRESENT:
            presentUpdate();
            break;
        case LEVEL_FLYTHRU:
            flythruUpdate();
            break;
        case LEVEL_FLYTHRU2:
            flythru2Update();
            break;
        }
    }
    textSetFont(TEXT_FONT_BIG);
    if (gGameState[0].level == LEVEL_CARNIVAL_BONUS) {
        sprintf(buf, "%d/%d", gCarnivalHits, gCarnivalShots);
        textPrint(0xA0, 0xD2, 0xFF, 0xFF, 0xFF, 0xFF, 0.8f, 0.8f, TEXT_STATE_NEW, buf, TEXT_ALIGN_CENTER);
    }
    if (gModeFrames == 0) {
        gTimeUpTimer = 0;
        gClock = gLevels[gGameState[0].level].timeLimit;
        if (D_80000300 == OS_TV_PAL) {
            sClockFrames = 17;
        } else {
            sClockFrames = 20;
        }
        if (gClock == -1 && gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_TIME_TRIAL && gGameState[0].world != WORLD_HUB && gGameState[0].level < LEVEL_INTRO && gGameState[0].level != LEVEL_WAYROOM && gDemoMode == 0) {
            gClock = gClockDelay = 4;
        } else if (gClock != -1) {
            gClockDelay = 0;
        }
    }
    if (gModeFrames == gClockDelay * sClockFrames) {
        gClock = gLevels[gGameState[0].level].timeLimit;
        if (gClock == -1 && gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_TIME_TRIAL && gGameState[0].world != WORLD_HUB && gGameState[0].level < LEVEL_INTRO && gGameState[0].level != LEVEL_WAYROOM && gDemoMode == 0) {
            gClock = gBestTimes[gLevels[gGameState[0].level].progressIndex].score;
        }
        if (gClock == -1) {
            return;
        }
        screenObjAdd(&D_801F92F8, "clock.bmp", 0xA0, 0x1E, 2, 1);
    }
    if (gClock == -1) {
        return;
    }
    if (gGameState[0].exitFlags & EXIT_FLAG_PENDING) {
        return;
    }
    if (gWorldFrozen == 0 && gModeFrames % sClockFrames == 0 && gModeFrames != 0 && gExitWalkTimer == 0 && gWarpTimer == 0 && gClock > 0) {
        if (gClockDelay != 0 && gClockDelay * sClockFrames >= gModeFrames) {
            sfxPlay(sClockStartSfx, 0xC8, 0x80, 0x80);
        } else if (gModeFrames % (sClockFrames * 2) != 0) {
            sfxPlay(sClockTickSfx, 0x8C, 0x80, 0x82);
        } else {
            sfxPlay(sClockTickSfx, 0x8C, 0x80, 0x6E);
        }
        gClock--;
        sClockPulse = 10.0f;
        if (gClock == 0 && gModeFrames >= gClockDelay * sClockFrames) {
            gWorldFrozen = 1;
            gTimeUpTimer = sTimeUpFrames;
        }
    }
    if (sClockPulse != 0.0f) {
        if (gModeFrames >= gClockDelay * sClockFrames - 1) {
            if (gClockDelay != 0 && gClockDelay * sClockFrames + 15 >= gModeFrames) {
                textPrint(0xA0, 0x6E, 0xFF, 0xFF, 0xFF, 255.0f - (11.0f - sClockPulse) * 25.0f, ((10.0f - sClockPulse) / 10.0f + 1.0f) * 2.0f, ((10.0f - sClockPulse) / 10.0f + 1.0f) * 2.0f, TEXT_STATE_NEW, gMsgGo[gGameState[0].language], TEXT_ALIGN_CENTER);
            }
            sprintf(buf, "%d:%02d", (gClock + 1) / 60, (gClock + 1) % 60);
            textPrint(0xA0, 50.0f - (10.0f - sClockPulse) * 4.0f, 0xFF, 0xFF, 0xFF, 255.0f - (11.0f - sClockPulse) * 25.0f, (10.0f - sClockPulse) / 10.0f + 0.8, (10.0f - sClockPulse) / 10.0f + 0.8, TEXT_STATE_NEW, buf, TEXT_ALIGN_CENTER);
        } else {
            sprintf(buf, "%d", gClock);
            textPrint(0xA0, 0x6E, 0xFF, 0xFF, 0xFF, 255.0f - (11.0f - sClockPulse) * 25.0f, ((10.0f - sClockPulse) / 10.0f + 1.0f) * 2.0f, ((10.0f - sClockPulse) / 10.0f + 1.0f) * 2.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_CENTER);
        }
        sClockPulse -= 1.0f;
    }
    if (gModeFrames >= gClockDelay * sClockFrames) {
        sprintf(buf, "%d:%02d", (s16)(gClock / 60), (s16)(gClock % 60));
        textPrint(0xA0, 0x32, 0xFF, 0xFF, 0xFF, 0xFF, 0.8f, 0.8f, TEXT_STATE_NEW, buf, TEXT_ALIGN_CENTER);
    } else {
        playerLockInput(2);
        if (gClock == 1) {
            sprintf(buf, gMsgGo[gGameState[0].language]);
        } else {
            sprintf(buf, "%d", gClock - 1);
        }
        textPrint(0xA0, 0x6E, 0xFF, 0xFF, 0xFF, 0xFF, 2.0f, 2.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_CENTER);
    }
    if (gClock == 0 && gModeFrames >= gClockDelay * sClockFrames) {
        if (gMusicSong != gGameState[0].world * 4 + 0x1E) {
            musicPlay(gGameState[0].world * 4 + 0x1E);
        }
        textPrint(0xA0, 0x78, 0xFF, 0xFF, 0xFF, 0xFF, MIN((f32)(sTimeUpFrames + 1 - gTimeUpTimer) / 10.0, 1.0), MIN((f32)(sTimeUpFrames + 1 - gTimeUpTimer) / 10.0, 1.0), TEXT_STATE_NEW, gMsgTimeUp[0][gGameState[0].language], TEXT_ALIGN_CENTER);
    }
    if (gTimeUpTimer != 0) {
        gTimeUpTimer--;
        if (gTimeUpTimer == 0) {
            if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_TIME_TRIAL) {
                levelExitRequest(EXIT_TIME_TRIAL_UP, 0, 0);
            } else {
                levelExitRequest(EXIT_DONE_TO_WAYROOM, 0, 0);
            }
        }
    }
}

/* The frame of LEVEL_PIRATES_BOSS: keep the player and the ball inside a
 * circle of radius 1100 about the origin (their positions are normalised and
 * scaled back out to it), and while enemy 0 is not in state 1 turn object 1:
 * for the first 60 frames (the enemy's unk188 counts them) about
 * sPiratesSpinAxis, by pi, and after that not at all.
 * What the ROM decided: notes/matching/levelcode.md. */
static void piratesBossUpdate(void) {
    Plat *o;

    if (VEC_LEN_XZ(&gPlayerActor.pos) > 1100.0f) {
        vecXZNormalize(&gPlayerActor.pos);
        VEC_SCALE_XZ(&gPlayerActor.pos, 1100.0f);
    }
    if (VEC_LEN_XZ(&gBall.pos) > 1100.0f) {
        vecXZNormalize(&gBall.pos);
        VEC_SCALE_XZ(&gBall.pos, 1100.0f);
    }
    if (gNmes[0].actor.liveState != 1) {
        o = platFind(1);
        if (gNmes[0].ai.unk188++ < 60) {
            vec3Normalize((Vec3f *)&sPiratesSpinAxis);
            o->spin->limit = 3.1415927f;
            o->act.flags |= ACTOR_FLAG_SPIN;
            axisAngleToQuat(&o->act.spin, &sPiratesSpinAxis);
        } else {
            o->act.spin.w = 0.0f;
        }
    }
}


/* Set an actor's speed (ActBeh.moveSpeed, with accel at 0.8 of it) and the rate
 * of its animation segment 15 from one of three presets.
 * `__inline`, not static: the ROM has it out of line and open-coded three
 * times in carnivalBossUpdate. `speed` and `rate` are read unassigned for
 * other kinds, as in the ROM (notes/matching/levelcode.md). */
__inline void carnivalBossSetSpeed(Actor *a, s32 kind) {
    f32 speed;
    f32 rate;

    switch (kind) {
    case 3:
        speed = rate = 1.0f;
        break;
    case 2:
        speed = 1.6f;
        rate = 1.4f;
        break;
    case 1:
        speed = 2.3f;
        rate = 2.0f;
        break;
    }
    a->beh->moveSpeed = speed;
    a->beh->accel = a->beh->moveSpeed * 0.8;
    a->anim->segs[15].speed = rate;
}

/* The frame of LEVEL_CARNIVAL_BOSS: the fight with enemy 0 and its boxing
 * glove on a spring (gBossWeapon, "spring.ndo", later "boxingg.ndo"), with a
 * second actor, sBossProp ("klospie.ndo"), that is put on the enemy's
 * collision record 1 while its animation 0 is between frames 41 and 51 and
 * thrown at the player after that. Frame 0 sets both up; every frame the
 * camera follows the player from half his position; the ball, rolling fast
 * enough over object 1, 2 or 6, sets the glove off (`hit`), and what the
 * glove then does depends on the enemy's health (3 it is launched, 2 it
 * becomes the boxing glove, 1 it drops as a weight). sCarnivalLaunchTimer
 * and sCarnivalBlastTimer are its two fuses, sCarnivalWeightFollow and
 * sCarnivalFinalSpin flags of the last phase.
 * What the ROM decided: notes/matching/levelcode.md. */
static void carnivalBossUpdate(void) {
    s16 hit = 0;
    Nme *o = gNmes;
    NmeAi *ai = &o->ai;
    Actor *a = &o->actor;
    Plat *p;
    Bullet *c;
    Vec3f dir;
    Vec3f push;

    if (gModeFrames == 0) {
        carnivalBossSetSpeed(a, gNmes[0].actor.stats->health);
        sCarnivalLaunchTimer = 0;
        sCarnivalBlastTimer = 0;
        sCarnivalWeightFollow = 0;
        sCarnivalFinalSpin = 0;
        sBossProp.flags |= ACTOR_FLAG_NO_PLANES;
        actorLoadModel(&sBossProp, "klospie.ndo", 0.0f, 600.0f, 0.0f, 0x11);
        sBossProp.scale.x = 0.05f;
        sBossProp.scale.y = 0.05f;
        sBossProp.scale.z = 0.05f;
        actorLink(&sBossProp);
        actorLoadModel(&gBossWeapon, "spring.ndo", 0.0f, 0.0f, 0.0f, 0x17);
        gBossWeapon.scale.x = 0.05f;
        gBossWeapon.scale.y = 0.05f;
        gBossWeapon.scale.z = 0.05f;
        gBossWeapon.flags |= ACTOR_FLAG_NO_PLANES;
        actorLink(&gBossWeapon);
        gBossWeapon.beh->sphereRadius = 20.0f;
        gBossWeapon.beh->damping = 0.9f;
        gBossWeapon.beh->maxSpeed = 28.0f;
        gBossWeapon.beh->moveSpeed = 28.0f;
        gBossWeapon.col->spheres[0].radius = 20.0f;
        gBossWeapon.beh->bounce = 0.5f;
        gBossWeapon.damping = 0.9f;
        gBossWeapon.rot.x = 1.5707964f;
        sfxSlotStart(&o->sfx[0], 0x20, 0x64, &gVec3Zero, 0x64);
    }
    actorUpdate(&gBossWeapon);
    if (nmeAnimPassed(228.0f, &o->actor)) {
        sfxPlayAt(0xDB, &o->actor.pos, 0x64, 0x80);
    }
    if (gBall.col->wasOnGround == 0 && gBall.col->plats[2] != NULL && gBall.col->plats[2]->id == 10) {
        p = platFindNext(&gPlatList.sentinel, 10);
        push.y = 0.0f;
        vecXZCopy(&dir, &gBall.pos);
        vec3RotateY(&dir, &dir, p->spin->turn.y);
        vecXZSub(&push, &dir, &gBall.pos);
        VEC_SCALE_XZ(&push, VEC_LEN_XZ(&gBall.pos) / 300.0f);
        velAddPush(&gBall.vel.x, &push.x);
    }
    if (gCameos.head.next->frame == 0) {
        sBossCamFollow = gPlayerActor.pos;
        VSCALE(&sBossCamFollow, 0.5);
        sBossCamFollow.y += VEC_LEN_XZ(&gPlayerActor.pos) / 6.0f;
        gCamera.follow = &sBossCamFollow;
        gCamera.baseHeight = 100.0f - VEC_LEN_XZ(&gPlayerActor.pos) / 3.0f;
        gCamera.wantDist = VEC_LEN_XZ(&gPlayerActor.pos) * 0.9 + 100.0;
        gCamera.bearingTurn = 1;
        gCamera.bearing = atan2Table(gPlayerActor.pos.x, gPlayerActor.pos.z);
        gCamera.bearingSpeed = 1.3f;
    }
    if (o->ai.instr.op == NME_OP_PLAY_ANIM && o->ai.instr.unk1C.i == 0 && a->anim->seg == 0xF) {
        actorAccelForward(a, a->beh->accel, a->beh->moveSpeed);
    }
    if (a->anim->seg == 0) {
        if (a->anim->frame >= 41.0f && a->anim->frame < 51.0f) {
            sBossProp.pos = a->col->spheres[1].pos;
        } else {
            sBossProp.pos.y = -200.0f;
        }
        if (a->anim->frame >= 51.0f && a->anim->frame < a->anim->speed + 51.0f) {
            c = bulletFire(&o->actor, BULLET_KLOSPIE, 0);
            c->act.spin.xyz.x = 1.0f;
            c->act.spin.xyz.y = 0.0f;
            c->act.spin.xyz.z = 0.0f;
            c->act.spin.w = 0.3f;
            c->act.beh->spinDamping = 1.0f;
            dir.y = 0.0f;
            vecXZSub(&dir, &gPlayerActor.pos, &c->act.pos);
            push = dir;
            vec3Normalize(&dir);
            VSCALE(&dir, VEC_LEN_XZ(&push) / 12.0f);
            dir.y = 8.0f;
            c->act.vel = dir;
            VSUB(&push, &gPlayerActor.pos, &gPlayerPrevPos);
            VSCALE(&push, 1.5);
            VADD(&c->act.vel, &c->act.vel, &push);
            sfxPlayAt(0xA7, &c->act.pos, 0x64, 0x64);
        }
    }
    if (gBall.col->plats[2] != NULL && (playerHoldsBall() == 0 || gPlayerActor.stats->state == 0x10) && VEC_LEN_XZ(&gBall.vel) > 3.0f) {
        if (gBall.col->plats[2]->id == 1 && o->actor.stats->health >= 2) {
            p = platFindNext(&gPlatList.sentinel, 4);
            if (p->path->wait == -0x65) {
                p->path->wait = 1;
                hit = 1;
                platFindNext(&gPlatList.sentinel, 1)->path->wait = 1;
                platFindNext(&gPlatList.sentinel, 2)->path->wait = 1;
            }
        }
        if (gBall.col->plats[2]->id == 2 && o->actor.stats->health >= 2) {
            p = platFindNext(&gPlatList.sentinel, 3);
            if (p->path->wait == -0x65) {
                p->path->wait = 1;
                hit = 1;
                platFindNext(&gPlatList.sentinel, 1)->path->wait = 1;
                platFindNext(&gPlatList.sentinel, 2)->path->wait = 1;
            }
        }
        if (gBall.col->plats[2]->id == 6 && sCarnivalFinalSpin != 0 && o->actor.stats->health == 1) {
            gBossWeapon.orient = gQuatIdentity;
            sCarnivalWeightFollow = 1;
            p = platFindNext(&gPlatList.sentinel, 0x14);
            p->path->wait = 0x32;
            dir.y = 0.0f;
            vecXZCopy(&dir, &a->pos);
            vec3Normalize(&dir);
            vec3RotateY(&dir, &dir, 3.1415927f);
            VEC_SCALE_XZ(&dir, 100.0f);
            vecXZCopy(&p->path->stops[0]->pos, &dir);
            vecXZCopy(&p->path->stops[1]->pos, &dir);
            vecXZCopy(&p->path->stops[2]->pos, &dir);
            hit = 1;
            sfxPlayAt(0x5D, &gBall.pos, 0x96, 0x80);
        }
        if (hit) {
            switch (o->actor.stats->health) {
            case 3:
                gBossWeapon.pos = gBall.col->plats[2]->act.pos;
                VEC_SCALE_XZ(&gBossWeapon.pos, 1.2);
                gBossWeapon.pos.y += 70.0f;
                sCarnivalLaunchTimer = 20;
                break;
            case 2:
                objFind(&gBossWeapon.model, crcString("boxingg.ndo"), 0, 0);
                animReset(&gBossWeapon);
                gBossWeapon.col->sphereCount = 2;
                mdlFindNode(gBossWeapon.model->root, crcString("bglvh"))->hit = &gBossWeapon.col->spheres[1];
                gBossWeapon.col->spheres[1].flags = HIT_IGNORE_WORLD | HIT_ABSOLUTE;
                gBossWeapon.col->spheres[1].targetRadius = gBossWeapon.col->spheres[1].radius = 20.0f;
                gBossWeapon.pos = gBall.col->plats[2]->act.pos;
                VSCALE(&gBossWeapon.pos, 1.4);
                gBossWeapon.pos.y += 70.0f;
                animPlay(&gBossWeapon, 0, 0, 0, 0.6f);
                animPlay(&gBossWeapon, 1, 0, 1, 0.6f);
                sfxPlayAt(0xA9, &gBossWeapon.pos, 0x96, 0x80);
                dir.x = gBossWeapon.pos.x - a->pos.x;
                dir.z = gBossWeapon.pos.z - a->pos.z;
                gBossWeapon.rot.y = gBossWeapon.targetRot.y = atan2Table(dir.x, dir.z);
                gBossWeapon.rot.x = 6.05f;
                gBossWeapon.flags &= ~ACTOR_FLAG_GRAVITY;
                gBossWeapon.beh->spinDamping = 0.0f;
                break;
            case 1:
                vecXZCopy(&gBossWeapon.pos, &a->pos);
                gBossWeapon.scale.x = gBossWeapon.scale.y = gBossWeapon.scale.z = 0.0001f;
                gBossWeapon.pos.y = 500.0f;
                gBossWeapon.col->spheres[0].radius = 90.0f;
                gBossWeapon.col->sphereCount = 1;
                gBossWeapon.beh->sphereRadius = 90.0f;
                gBossWeapon.damping = 1.0f;
                gBossWeapon.beh->damping = 1.0f;
                gBossWeapon.flags |= ACTOR_FLAG_GRAVITY;
                break;
            }
        }
    }
    if (o->actor.stats->health == 2) {
        if (animAtFrame(&gBossWeapon, 10.0f)) {
            sfxPlayAt(0x13, &gBossWeapon.pos, 0xAA, 0x80);
        }
        if (vec3Dist(&gBossWeapon.col->spheres[1].pos, &a->pos) < 50.0f) {
            animPlay(a, 4, 0, 0, 0.0f);
            pclBurst(&a->pos, 5, PCL_STAR);
            o->ai.pause = -1;
            o->ai.step = 0xD;
            o->ai.stepLeft = 1;
            o->actor.stats->health--;
            o->actor.stats->unk30 = 0x14;
            carnivalBossSetSpeed(a, o->actor.stats->health);
            sfxPlayAt(0x21, &a->pos, 0xA0, 0x80);
            platFindNext(&gPlatList.sentinel, 1)->path->stops[0]->pos.y -= 1000.0f;
            platFindNext(&gPlatList.sentinel, 2)->path->stops[0]->pos.y -= 1000.0f;
        }
    }
    if (o->actor.stats->health == 1) {
        if (sCarnivalFinalSpin != 0) {
            p = platFindNext(&gPlatList.sentinel, 6);
            if (gModeFrames & 8) {
                p->act.pos.y = 151.0f;
            } else {
                p->act.pos.y = 800.0f;
            }
            p = platFindNext(p, 6);
            if (gModeFrames & 8) {
                p->act.pos.y = 800.0f;
            } else {
                p->act.pos.y = 151.0f;
            }
        }
        p = platFindNext(&gPlatList.sentinel, 5);
        if (sCarnivalWeightFollow != 0) {
            vecXZCopy(&gBossWeapon.pos, &a->pos);
            p->act.pos = gBossWeapon.pos;
            p->act.orient = gBossWeapon.orient;
        }
        if (gBossWeapon.pos.y < 70.0f) {
            if (gBossWeapon.vel.y == -15.0) {
                vecXZCopy(&dir, &a->pos);
                dir.y = 50.0f;
                pclRingScaled(&dir, 6, 0.0f, 8.0f);
                pclRingScaled(&dir, 4, 0.0f, 10.0f);
                quakeStartAt(&dir, 8, 2000.0f, 800.0f, 1, 2);
                a->pos.y = -200.0f;
                o->actor.stats->health = 0;
                if (a->liveState != 2) {
                    sfxPlayAt(0x82, &gBossWeapon.pos, 0x8C, 0x80);
                }
                nmeKill(o);
                musicPlay(gGameState[0].world * 4 + 0x20 + randInt(2));
                platFindNext(&gPlatList.sentinel, 10)->spin->damping = 0.97f;
                platFind(5)->flags &= ~PLAT_FLAG_INTANGIBLE;
            } else {
                platFind(5)->flags |= PLAT_FLAG_INTANGIBLE;
            }
            if (gBossWeapon.vel.y < -5.0f) {
                gBossWeapon.pos.y -= gBossWeapon.vel.y;
                gBossWeapon.vel.y = -gBossWeapon.vel.y * 0.3;
            } else {
                gBossWeapon.vel.x = gBossWeapon.vel.y = gBossWeapon.vel.z = 0.0f;
                gBossWeapon.flags &= ~ACTOR_FLAG_GRAVITY;
                gBossWeapon.pos.y = 70.0f;
            }
        } else {
            platFind(5)->flags |= PLAT_FLAG_INTANGIBLE;
        }
        if (gBossWeapon.beh->sphereRadius == 90.0f && gBossWeapon.vel.y == -15.0) {
            gBossWeapon.pos.y -= 3.0f;
        }
    }
    if (o->actor.stats->health == 3) {
        if (gBossWeapon.col->onGround != 0) {
            gBossWeapon.beh->spinDamping = 0.0f;
            if (gBossWeapon.col->wasOnGround == 0) {
                sfxPlayAt(0xBF, &gBossWeapon.pos, 0x64, 0x80);
            }
        } else {
            gBossWeapon.beh->spinDamping = 0.9f;
        }
    }
    if (sCarnivalLaunchTimer != 0) {
        sCarnivalLaunchTimer--;
        if (sCarnivalLaunchTimer == 0) {
            vecXZCopy(&gBossWeapon.vel, &gBossWeapon.pos);
            VEC_SCALE_XZ(&gBossWeapon.vel, 0.8);
            vec3RotateY(&gBossWeapon.vel, &gBossWeapon.vel, 3.1415927f);
            sCarnivalBlastTimer = 0x50;
            gBossWeapon.vel.y = 13.0f;
            gBossWeapon.flags |= ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD;
            gBossWeapon.rotVel[0] = 0.1f;
            gBossWeapon.rotVel[1] = 0.2f;
            sfxPlayAt(0xA9, &gBossWeapon.pos, 0x96, 0x80);
        }
    }
    if (sCarnivalBlastTimer != 0) {
        sCarnivalBlastTimer--;
        if (sCarnivalBlastTimer < 20) {
            gBossWeapon.pos.y += (gModeFrames & 1) * 5;
            gBossWeapon.rotVel[0] = 0.3f;
            gBossWeapon.rotVel[1] = 0.2f;
        }
        if (sCarnivalBlastTimer < 4) {
            screenFadeSet(0xFA, 0x78, 0x50, 0x104, -30);
        }
        if (sCarnivalBlastTimer == 0) {
            pclSpawn(PCL_POPA, &gBossWeapon.pos, &gVec3Zero, 0, 0);
            pclSpawn(PCL_POPB, &gBossWeapon.pos, &gVec3Zero, 0, 0);
            pclRingScaled(&gBossWeapon.pos, 6, 0.0f, 8.0f);
            pclRingScaled(&gBossWeapon.pos, 6, 8.0f, 2.0f);
            quakeStartAt(&gBossWeapon.pos, 6, 1500.0f, 700.0f, 1, 2);
            gBossWeapon.pos.y = -200.0f;
            if (vecXZDist(&a->pos, &gBossWeapon.pos) < 100.0f) {
                animPlay(a, 4, 0, 0, 0.0f);
                o->ai.pause = -1;
                o->ai.step = 0;
                o->ai.stepLeft = 1;
                gBossWeapon.flags &= ~(ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
                gBossWeapon.pos.y = 500.0f;
                o->actor.stats->health--;
                o->actor.stats->unk30 = 0x14;
                carnivalBossSetSpeed(a, o->actor.stats->health);
            }
            if (vecXZDist(&gPlayerActor.pos, &gBossWeapon.pos) < 100.0f) {
                playerDamage(0, 1);
            }
            if (vecXZDist(&gBall.pos, &gBossWeapon.pos) < 100.0f) {
                ballDestroy();
            }
            sfxPlayAt(0x22, &a->pos, 0x96, 0x80);
        }
    }
    p = platFindNext(&gPlatList.sentinel, 10);
    o->sfx[0].pitch = p->spin->turn.y * 1000.0f;
    o->sfx[0].level = MIN(p->spin->turn.y * 2.0f, 1.0f) * 1000.0f;
    if (a->anim->seg == 1 && a->anim->frame >= 94.0f && a->anim->frame < 102.0f) {
        p = platFindNext(&gPlatList.sentinel, 10);
        if (o->actor.stats->health == 1) {
            p->spin->turn.y += 0.004;
            sCarnivalFinalSpin = 1;
            p->spin->damping = 1.0f;
        } else {
            p->spin->turn.y += 0.008;
            p->spin->damping = 0.99f;
        }
    }
    if (a->liveState == 1 && ai->instr.op == NME_OP_PLAY_ANIM && ai->stepTime == 1 && ai->instr.unk1C.i == 5) {
        sfxPlayAt(0x1C, &a->pos, 0x82, 0x80);
    }
    if (a->anim->seg == 0xF && a->liveState != 2) {
        if (animAtFrame(a, 16.0f)) {
            sfxPlayAt(0x1D, &a->pos, 0x78, 0x80);
        }
        if (animAtFrame(a, 32.0f)) {
            sfxPlayAt(0x1E, &a->pos, 0x78, 0x80);
        }
    }
}

/* The frame of LEVEL_FEAR_BOSS: the fight with enemy 0 on a ring of eight
 * electric plates (objects 1..8). Frame 0 finds the two "frankhands.bmp"
 * sprites (gFearHands) and sets up sBossProp ("elecplat.ndo"). The camera
 * looks at a fifth of the player's position. When the player stands on a
 * plate that is down, the plate opposite goes down too and a bolt is drawn
 * between the two (sFearBoltFrom, sFearBoltTo); the enemy is stunned if it is on
 * that line. While its animation 4 runs it charges (the screen flashes, bolts
 * to the nearest plate, sFearPlate); in animation 0 its hands arc and the
 * plate nearest the player is electrified for 0x140 frames (sFearPlateTimer).
 * Being near it eight frames running costs the player or the ball a life
 * (sFearPlayerZap, sFearBallZap). When object 0x14 reaches stop 1 the enemy dies in a
 * 100-frame sequence (sFearDeathTimer).
 * What the ROM decided: notes/matching/levelcode.md. */
static void fearBossUpdate(void) {
    Plat *p = gPlayerActor.col->plats[0];
    Actor *a = &gNmes[0].actor;
    Nme *o = gNmes;
    Spr *w;
    s32 i;
    s32 n;
    s32 r;
    u8 k;
    f32 d;
    f32 best;
    Vec3f at;
    Vec3f point;
    Texture *handsTex;

    if (gModeFrames == 0) {
        sFearDeathTimer = 0;
        n = 0;
        texFind(&handsTex, crcString("frankhands.bmp"), 1);
        for (w = gSprs.sentinel.next; w != &gSprs.sentinel; w = w->next) {
            if (w->pic == handsTex) {
                gFearHands[n] = w;
                n++;
            }
            if (n == 2) {
                break;
            }
        }
        ambSndAdd(0x3F, 0x32, 0x80);
        sBossProp.flags |= ACTOR_FLAG_NO_PLANES;
        actorLoadModel(&sBossProp, "elecplat.ndo", 0.0f, -900.0f, 0.0f, 0x15);
        animPlay(&sBossProp, 0, 1, 0, 1.4f);
        sFearPlateTimer = 0;
        sBossProp.scale.x = 0.13f;
        sBossProp.scale.y = 0.24f;
        sBossProp.scale.z = 0.13f;
        actorLink(&sBossProp);
        nmeStartAttack(o);
        gNmes[0].ai.step = 2;
    }
    if (gCameos.head.next->frame == 0) {
        gCamera.follow = &sBossCamFollow;
        sBossCamFollow.x = gPlayerActor.pos.x / 5.0f;
        sBossCamFollow.y = gPlayerActor.pos.y;
        sBossCamFollow.z = gPlayerActor.pos.z / 5.0f;
    }
    gCamera.baseHeight = 400.0f;
    gCamera.wantDist = 100.0f;
    if (gPlayerActor.pos.y > -100.0f) {
        sBossCamFollow.y += (gPlayerActor.pos.y - -100.0f) * 2.0f;
    }
    gCamera.bearingTurn = 1;
    gCamera.bearing = atan2Table(gPlayerActor.pos.x, gPlayerActor.pos.z);
    gCamera.bearingSpeed = 0.7f;
    if (p != NULL && gPlayerActor.col->wasOnGround == 0 && gPlayerActor.stats->state == PLAYER_STATE_POUND_LAND && gPlayer.stateFrames == 1 && p->path->reached < 4 && p->id > 0) {
        if (p->id < 5) {
            p->path->wait = 1;
            p->path->dir = 1;
            sFearBoltFrom = p->act.pos;
            sFearBoltFrom.y = -365.0f;
            p = platFindNext(&gPlatList.sentinel, p->id + 4);
            p->path->dir = -1;
            p->path->wait = 1;
            sFearBoltTo = p->act.pos;
            sFearBoltTo.y = -365.0f;
            ribbonQueue(&sFearBoltTo, &sFearBoltFrom, 0xCD, 0xCD, 0xFF, 10, 5, 6, 1.0f, 2.0f);
            sfxPlayAt(0x3E, &a->pos, 0x82, 0x80);
            sFearBoltTimer = 5;
        } else if (p->id < 9) {
            p->path->wait = 1;
            p->path->dir = 1;
            sFearBoltFrom = p->act.pos;
            sFearBoltFrom.y = -365.0f;
            p = platFindNext(&gPlatList.sentinel, p->id - 4);
            p->path->dir = -1;
            p->path->wait = 1;
            sFearBoltTo = p->act.pos;
            sFearBoltTo.y = -365.0f;
            ribbonQueue(&sFearBoltTo, &sFearBoltFrom, 0xCD, 0xCD, 0xFF, 10, 5, 6, 1.0f, 2.0f);
            sfxPlayAt(0x3E, &a->pos, 0x82, 0x80);
            sFearBoltTimer = 5;
        }
    }
    if (sFearBoltTimer != 0) {
        sFearBoltTimer--;
        if (a->anim->seg != 4 && a->anim->seg != 0 && a->anim->seg != 3 && a->anim->seg != 9 && a->anim->seg != 12 && a->anim->seg != 10 && a->anim->seg != 11) {
            vecXZSub(&at, &sFearBoltFrom, &sFearBoltTo);
            VEC_SCALE_XZ(&at, 0.1);
            vecXZCopy(&point, &sFearBoltTo);
            for (k = 0; k < 10; k++) {
                if (vecXZDist(&point, &a->pos) < a->col->spheres[0].radius * 2.0f) {
                    a->vel.x = a->vel.y = a->vel.z = 0.0f;
                    a->targetRot.y = a->rot.y;
                    nmeHit(o);
                    sfxPlayAt(0x42, &a->pos, 0x6E, 0x80);
                }
                vecXZAddTo(&point, &at);
            }
        }
    }
    if (gNmes[0].ai.attackTime != 0) {
        gNmes[0].ai.returnStep = 4;
    }
    if (a->anim->seg == 4 && gNmes[0].ai.effectTime[NME_EFFECT_STUN] == 0) {
        if (sFearChargeSfx == 0 && randInt(20) == 0) {
            sFearChargeSfx = sfxPlayAt(0x3E, &a->pos, 0x82, 0x80);
        }
        best = 10000.0f;
        for (p = gPlatList.sentinel.next; p != &gPlatList.sentinel; p = p->next) {
            if (p->id >= 1 && p->id <= 8) {
                d = vecXZDist(&gPlayerActor.pos, &p->act.pos);
                if (d < best) {
                    best = d;
                    sFearPlate = p;
                }
            }
        }
        gGameState[0].fade = 0;
        gGameState[0].fadeTarget = 0;
        if (gNmes[0].ai.stepTime >= 10) {
            gGameState[0].fade = 0x7D;
        } else {
            gGameState[0].fade = 0xCD;
        }
        gGameState[0].fade = gGameState[0].fade * 0.5;
        if (gModeFrames % 5 == 0) {
            if (sFearThunderDone == 0) {
                sFearThunderDone = 1;
                sfxPlay(0xF8, randInt(20) + 150, 0x80, randInt(26) + 140);
            }
            gGameState[0].fade = 0xCD;
            at.x = at.z = 0.0f;
            at.y = 400.0f;
            if (randInt(10) & 1) {
                fadeSetRgb(0xF5, 0xF5, 0xFF);
            } else {
                fadeSetRgb(0, 0, 0);
            }
            for (i = 0; i < 2; i++) {
                point = a->pos;
                point.y += randInt(50);
                ribbonQueue(&point, &at, 0xCD, 0xCD, 0xFF, 10, 1, 5, 1.0f, 2.0f);
            }
        }
    } else {
        sFearChargeSfx = 0;
        sFearThunderDone = 0;
    }
    if (gNmes[0].ai.instr.op == NME_OP_FOLLOW_PLAYER) {
        if (gNmes[0].ai.attackTime != 0) {
            gNmes[0].ai.instr.op = NME_OP_MOVE_TO_XZ;
            gNmes[0].ai.instr.unk04.v = sFearPlate->act.pos;
        }
        if (gNmes[0].ai.instr.op == NME_OP_FOLLOW_PLAYER && gNmes[0].ai.attackTime == 0) {
            gNmes[0].ai.instr.op = NME_OP_MOVE_TO_XZ;
            best = 10000.0f;
            for (p = gPlatList.sentinel.next; p != &gPlatList.sentinel; p = p->next) {
                if (p->id >= 1 && p->id <= 8) {
                    d = vecXZDist(&gPlayerActor.pos, &p->act.pos);
                    if (d < best) {
                        best = d;
                        sFearPlate = p;
                    }
                }
            }
            gNmes[0].ai.instr.unk04.v = sFearPlate->act.pos;
        }
    }
    if (gNmes[0].ai.instr.op == NME_OP_MOVE_TO_XZ && gNmes[0].ai.attackTime == 0 && a->col->plats[2] != NULL) {
        nmeSetStep(gNmes, 6, 0);
        nmeExecInstruction(gNmes);
    }
    if (sFearPlateTimer > 0) {
        sFearPlateTimer--;
        if (sFearPlateTimer == 0) {
            for (i = 1; i < 9; i++) {
                sFearPlate = platFindNext(&gPlatList.sentinel, i);
                sFearPlate->flags &= ~PLAT_FLAG_HARMFUL;
                sBossProp.pos.x = 0.0f;
                sBossProp.pos.y = -900.0f;
                sBossProp.pos.z = 0.0f;
            }
            sfxSlotStop(&o->sfx[0]);
        }
    }
    if (gPlayer.unk4D0 != NULL && (gPlayer.unk4D0->flags & PLAT_FLAG_HARMFUL)) {
        playerDamage(1, 1);
    }
    if (gNmes[0].ai.instr.op == NME_OP_ANIM_DUST && gNmes[0].ai.stepTime == 1) {
        sfxPlayAt(0x42, &a->pos, 0x78, 0x80);
    }
    if (a->anim->seg == 0 && o->ai.effectTime[NME_EFFECT_STUN] == 0) {
        ribbonQueue(&gFearHands[0]->pos, &gFearHands[1]->pos, 0x96, 0xB4, 0xFA, 8, 1, 2, 1.0f, 1.0f);
        if ((gModeFrames & 1) && sFearPlateTimer == 0 && vecXZDist(&sFearPlate->act.pos, &gNmes[0].actor.pos) < 150.0f) {
            if (o->sfx[0].handle == 0) {
                sfxSlotStart(&o->sfx[0], 0x3C, 0x64, &sFearPlate->act.pos, 0x80);
            }
            sBossProp.pos = sFearPlate->act.pos;
            sBossProp.orient = sFearPlate->act.orient;
            sFearPlateTimer = 0x140;
            sFearPlate->flags |= PLAT_FLAG_HARMFUL;
        }
    }
    if (a->anim->seg == 4 || a->anim->seg == 9 || a->anim->seg == 12 || a->anim->seg == 0) {
        i = randInt(60);
        if (i < 3 && (gModeFrames & 3)) {
            if (i == 0) {
                sfxPlayAt(0x3D, &a->pos, 0x3C, 0x80);
            } else if (i == 1) {
                sfxPlayAt(0x3E, &a->pos, 0x3C, 0x80);
            } else if (i == 2) {
                sfxPlayAt(0x37, &a->pos, 0x3C, 0x80);
            }
        }
        a->flags |= ACTOR_FLAG_BURSTS_BALL;
        a->col->spheres[2].targetRadius = 35.0f;
        a->col->spheres[3].targetRadius = 35.0f;
        if (gBall.col->plats[0] == NULL) {
            d = 35.0f;
            if (vecXZDist(&a->pos, &gPlayerActor.pos) < d) {
                sFearPlayerZap++;
                ribbonQueue(&gFearHands[randInt(10) % 2]->pos, &gPlayerActor.pos, 0xB4, 0xB4, 0xFA, 6, 1, 6, 1.0f, 1.0f);
                if (sFearPlayerZap == 8) {
                    playerDamage(0, 1);
                    sFearPlayerZap = 0;
                }
            } else {
                sFearPlayerZap = 0;
            }
            d = 111.0f;
            if (D_801E76FC != 0) {
                d = 70.0f;
            }
            if (vecXZDist(&a->pos, &gBall.pos) < d) {
                sFearBallZap++;
                ribbonQueue(&gFearHands[randInt(10) % 2]->pos, &gBall.pos, 0xB4, 0xB4, 0xFA, 6, 1, 6, 1.0f, 1.0f);
                if (sFearBallZap == 8) {
                    ballDestroy();
                    sFearBallZap = 0;
                }
            } else {
                sFearBallZap = 0;
            }
        }
    } else {
        a->flags &= ~ACTOR_FLAG_BURSTS_BALL;
        a->col->spheres[2].targetRadius = 17.0f;
        a->col->spheres[3].targetRadius = 17.0f;
    }
    if (a->anim->seg == 1 && nmeAnimPassed(229.0f, a) != 0) {
        quakeStartAt(&a->pos, 0xF, 2000.0f, 1000.0f, 1, 3);
        sfxPlayAt(0x36, &a->pos, 0x78, 0x80);
        if (gPlayerActor.col->onGround != 0) {
            gPlayerActor.vel.y = 10.0f;
            gPlayerActor.vel.x = randInt(8) - 4;
            gPlayerActor.vel.z = randInt(8) - 4;
        }
        if (gBall.col->onGround != 0) {
            gBall.vel.y = 10.0f;
            gBall.vel.x = randInt(8) - 4;
            gBall.vel.z = randInt(8) - 4;
        }
    }
    if (platFindNext(&gPlatList.sentinel, 0x14)->path->reached == 1) {
        if (sFearDeathTimer == 0) {
            gNmes[0].ai.pause = 15000;
            animPlay(&gNmes[0].actor, 0xA, 0, 0, 0.0f);
            animPlay(&gNmes[0].actor, 0xB, 1, 1, 0.0f);
            sFearDeathTimer = 100;
            sfxSlotStart(&o->sfx[0], 0x3C, 0xA0, &gPlayerActor.pos, 0x80);
        }
        if (sFearDeathTimer > 30) {
            for (i = 1; i < 9; i++) {
                p = platFindNext(&gPlatList.sentinel, i);
                at = p->act.pos;
                at.y += p->halfExt.y;
                k = randInt(12);
                if (k != 0) {
                    r = randInt(35) - 36;
                    if (k == 1) {
                        ribbonQueue(&at, &gNmes[0].actor.col->spheres[1].pos, 0x96, 0x96, r, 5, 1, 6, 1.4f, 2.0f);
                    }
                    if (k == 2) {
                        ribbonQueue(&at, &gFearHands[0]->pos, 0x96, 0x96, r, 5, 1, 6, 1.4f, 2.0f);
                    }
                    if (k == 3) {
                        ribbonQueue(&at, &gFearHands[1]->pos, 2, 0x96, r, 5, 1, 6, 1.4f, 2.0f);
                    }
                    if (gModeFrames & 1) {
                        screenFadeSet(0x78, 0x78, 0xFF, 0xAA, -30);
                    } else {
                        screenFadeSet(0, 0, 0, 0x78, -30);
                    }
                    if (randInt(100) == 1) {
                        sfxPlayAt(0x3D, &at, 0x78, 0x80);
                    }
                }
            }
        }
    }
    if (sFearDeathTimer > 1) {
        sFearDeathTimer--;
        if (sFearDeathTimer == 20) {
            gNmes[0].actor.vel.x = gNmes[0].actor.vel.y = gNmes[0].actor.vel.z = 0.0f;
            gNmes[0].actor.anim->loop = 0;
            animPlay(&gNmes[0].actor, 2, 0, 1, 0.0f);
            gNmes[0].actor.flags &= ~(ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
            gNmes[0].actor.col->spheres[1].flags |= HIT_IGNORE_WORLD;
            gNmes[0].actor.col->spheres[2].flags |= HIT_SOFT;
            gNmes[0].actor.col->spheres[3].flags |= HIT_SOFT;
            sfxPlayAt(0x43, &gPlayerActor.pos, 0xC8, 0x80);
            platFindNext(&gPlatList.sentinel, 0x1E)->path->wait = 1;
        }
        if (sFearDeathTimer == 10) {
            musicPlay(gGameState[0].world * 4 + 0x20 + randInt(2));
        }
        if (sFearDeathTimer >= 25 && sFearDeathTimer <= 27) {
            screenFadeSet(0, 0, 0, 0xFF, -30);
        }
        if (sFearDeathTimer >= 21 && sFearDeathTimer <= 24) {
            screenFadeSet(0xB4, 0xB4, 0xFF, 0xFF, -30);
        }
        sfxSlotStop(&o->sfx[0]);
    }
    p = platFindNext(&gPlatList.sentinel, 0x15);
    if (p->path->reached == 1 && p->path->wait == 2) {
        platIdGoToStop(1, 0);
        platIdGoToStop(2, 1);
        platIdGoToStop(3, 2);
        platIdGoToStop(4, 3);
        platIdGoToStop(5, 4);
        platIdGoToStop(6, 3);
        platIdGoToStop(7, 2);
        platIdGoToStop(8, 1);
    }
    for (i = 1; i < 9; i++) {
        p = platFindNext(&gPlatList.sentinel, i);
        if (p->act.speed != 0.0f && (gModeFrames & 3) == 0 && randInt(10) < 5) {
            vecXZCopy(&at, &p->act.pos);
            at.y = -390.0f;
            pclRingScaled(&at, 2, 0.0f, 4.0f);
        }
    }
    if (animAtFrame(a, 15.0f)) {
        sfxPlayAt(0x40, &a->pos, 0x64, 0x80);
    }
    if (animAtFrame(a, 34.0f)) {
        sfxPlayAt(0x40, &a->pos, 0x64, 0x80);
    }
    if (animAtFrame(a, 59.0f)) {
        sfxPlayAt(0x40, &a->pos, 0x64, 0x80);
    }
    if (animAtFrame(a, 89.0f)) {
        sfxPlayAt(0x40, &a->pos, 0x64, 0x80);
    }
    if (animAtFrame(a, 106.0f)) {
        sfxPlayAt(0x41, &a->pos, 0x64, 0x80);
    }
}

/* Send the first object with this id (src/game/platform.c's search, started
 * from the list's sentinel) towards a stop of its path. No NULL check: the
 * ROM hands platFindNext's result straight on. */
static void platIdGoToStop(s16 id, s16 stop) {
    platGoToStop(platFindNext(&gPlatList.sentinel, id), stop);
}

/* Make an object's PlatPath head for stop `stop`: start its countdown, and aim one
 * short of the stop from below (direction 1) or one past it from above
 * (direction -1); nothing if it is the stop last reached.
 * `stop` is compared as (s16): notes/matching/levelcode.md. */
static void platGoToStop(Plat *o, s32 stop) {
    if (o->path->reached != (s16)stop) {
        o->path->wait = 1;
        if (o->path->reached < (s16)stop) {
            o->path->target = stop - 1;
            o->path->dir = 1;
        } else {
            o->path->target = stop + 1;
            o->path->dir = -1;
        }
    }
}

/* On frame 0 give every moving object a shadow record (actorAllocParts with
 * flag 8) and the floor under it; then set the camera's unk160 and the
 * +0x10 of what D_80299244 points to, from the height of water 0x9F. */
static void piratesBonusUpdate(void) {
    Plat *o;
    void *floorObj;

    if (gModeFrames == 0) {
        for (o = gPlatList.sentinel.next; o != &gPlatList.sentinel; o = o->next) {
            actorAllocParts(&o->act, ACTOR_PART_SHADOW);
            o->act.shadow->groundDist = findFloor(&o->act.pos, &o->act.shadow->ground, &floorObj, NULL);
        }
    }
    gCamera.baseHeight = 200.0f;
    D_80299244->sizeY = waterFind(0x9F)->level - D_80299244->cornerY;
}

/* On frame 0, for each of five bits of the save slot (bit i of unk08, or for
 * i == 3 bit 3 of unk04, each shifted up by five per world), exchange the
 * positions of objects 11 + i and 21 + i.
 * The exchange is written out in both arms (notes/matching/levelcode.md). */
static void wayroomUpdate(void) {
    s16 i;
    Plat *a;
    Plat *b;
    Vec3f tmp;

    if (gModeFrames == 0) {
        for (i = 0; i < 5; i++) {
            if (i == 3) {
                if ((gSaveSlots[gSaveSlotIndex].levelsDone >> ((gGameState[0].world - 1) * 5 + 3)) & 1) {
                    a = platFind(0xE);
                    b = platFind(0x18);
                    tmp = a->act.pos;
                    a->act.pos = b->act.pos;
                    b->act.pos = tmp;
                }
            } else {
                if ((gSaveSlots[gSaveSlotIndex].levelsAllGaribs >> ((gGameState[0].world - 1) * 5 + i)) & 1) {
                    a = platFind(i + 0xB);
                    b = platFind(i + 0x15);
                    tmp = a->act.pos;
                    a->act.pos = b->act.pos;
                    b->act.pos = tmp;
                }
            }
        }
    }
}

/* The frame of LEVEL_PREHIST_BOSS: the fight with enemy 0, whose hits are
 * counted down in its ActStats.health (three of them). The camera is pinned
 * (unk130/unk134) and the eye moved when the player is inside a box; while
 * the enemy has hits left it starts its attack when the player comes near
 * and takes a hit when the ball, moving faster than 3 and bigger than 9,
 * touches it (flag 0x4000000): the ball is then thrown back to the player.
 * With no hits left it sheds sparks from its collision records, and once
 * its animation has run out, bursts: a sound, a fanfare, the screen
 * flash, object 0x14 sent on its path and twenty more chunks.
 * `i` is read unassigned on one path, as the ROM does
 * (notes/matching/levelcode.md, with what else the ROM decided). */
static void prehistBossUpdate(void) {
    Nme *o = &gNmes[0];
    Bullet *c;
    Plat *p;
    s32 i;
    Box box;
    Vec3f toBoss;

    if (gCameos.head.next->frame != 0) {
        return;
    }
    gCamera.mode = 1;
    gCamera.glideTo.x = gPlayerActor.pos.x;
    gCamera.glideTo.y = 250.0f;
    gCamera.glideTo.z = 830.0f;
    box.pos.x = -316.0f;
    box.pos.y = -370.0f;
    box.pos.z = -611.0f;
    box.size.x = 690.0f;
    box.size.y = 480.0f;
    box.size.z = 920.0f;
    if (boxContains(&box, &gPlayerActor.pos) && gControlMode != CONTROL_MODE_LOOK) {
        gCamEye.pos.x = -250.0f;
        gCamEye.pos.y = 260.0f;
        gCamEye.pos.z = -309.0f;
    }
    box.pos.x = -320.0f;
    box.pos.y = -250.0f;
    box.pos.z = 200.0f;
    box.size.x = 630.0f;
    box.size.y = 370.0f;
    box.size.z = 300.0f;
    if (boxContains(&box, &gPlayerActor.pos)) {
        if (playerHoldsBall() == 1 || gPlayerActor.stats->state == PLAYER_STATE_ON_BALL) {
            playerSetState(9);
        }
    }
    if (o->actor.stats->unk30 != 0) {
        o->actor.stats->unk30--;
    }
    if (o->actor.stats->health != 0) {
        if (gPlayerActor.pos.z < 55.0f && o->ai.attackTime == 0 && gPlayer.deathTimer == 0 && o->ai.cooldown == 0) {
            nmeStartAttack(o);
            nmeSetStep(o, 0, 0);
        }
        if (o->ai.attackTime != 0 && (gPlayer.deathTimer != 0 || gPlayerStats[PSTAT_HURT_FRAMES] != 0)) {
            nmeEndAttack(o);
            o->ai.cooldown = 400;
            nmeSetStep(o, o->ai.step, 0);
        }
        if (o->actor.flags & ACTOR_FLAG_TOUCHED_BALL) {
            if (o->actor.anim->seg != 12 && o->actor.anim->seg != 3 && VEC_LEN_XZ(&gBall.vel) > 3.0f && gBall.col->spheres[0].radius > 9.0) {
                sfxPlayAt(0x75, &o->actor.pos, 0x64, 0x46);
                o->ai.instr.op = NME_OP_ANIM_DUST;
                animPlay(&o->actor, 0xC, 0, 0, 0.0f);
                animPlay(&o->actor, 3, 0, 1, 0.0f);
                animPlay(&o->actor, 5, 0, 1, 0.0f);
                o->ai.stepLeft = 0x78;
                o->actor.stats->health--;
                o->actor.stats->unk30 = 0x14;
                if (o->actor.stats->health == 0) {
                    sfxPlayAt(0x37, &o->actor.pos, 0x64, 0x80);
                    animPlay(&o->actor, 0xC, 0, 0, 0.0f);
                    animPlay(&o->actor, 2, 0, 1, 0.0f);
                    o->ai.pause = 200;
                }
            }
            sfxPlayAt(0xC6, &gBall.pos, 0x64, 0x80);
            actorThrowPieces(&gBall, gSnowBitModel, 8, 5.0f);
            powerUpEnd(POWERUP_SNOW);
            gBall.pos = gPlayerActor.pos;
            gBall.pos.y += 100.0f;
            gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
            colourPuffRing(&gBall.pos);
        }
        if (gPlayerActor.pos.z > 400.0f && o->actor.anim->seg == 5) {
            VSUB(&toBoss, &o->actor.pos, &gPlayerActor.pos);
            o->actor.targetRot.y = atan2Table(toBoss.x, toBoss.z) + 3.141592654;
            if (o->actor.anim->frame > 83.0f && o->actor.anim->frame < 90.0f && gModeFrames % 5 == 0) {
                c = bulletFire(&o->actor, BULLET_FIREBALL, 0);
                c->act.scale.x = 0.5f;
                c->act.scale.y = 0.5f;
                c->act.scale.z = 0.5f;
            }
        }
    } else {
        if (gBall.pos.z > 480.0f && gPlayerActor.pos.z <= 0.0f && gBall.vel.z > -2.0f) {
            gBall.vel.z -= 0.5;
        }
        if (o->actor.stats->health == 0 && o->actor.anim->ended != 0) {
            o->ai.pause = 200;
            o->actor.col->spheres[0].flags |= HIT_IGNORE_PLAYER | HIT_IGNORE_BALL;
            for (i = 0; i < 2; i++) {
                if (randInt(2) != 0) {
                    c = bulletNew(0x11);
                    c->act.pos = (&o->actor.col->spheres[1])[i].pos;
                    c->act.pos.y += 10.0f;
                    c->act.vel.x = randInt(4) - 2;
                    c->act.vel.z = randInt(4) - 2;
                    c->act.vel.y = 6.0f;
                    bulletSetup(c, 0, 0);
                    bulletLink(c);
                    c->sub[0].scaleX = c->sub[0].scaleY = randInt(0x38) + 0x9C;
                }
            }
        }
    }
    if ((o->actor.stats->health == 2 && (gModeFrames & 1)) || o->actor.stats->health == 1) {
        for (i = 0; i < 2; i++) {
            if (i == 1 && o->actor.stats->health == 2) {
                continue;
            }
            c = bulletNew(0x11);
            c->act.pos = o->actor.col->spheres[3].pos;
            c->act.pos.y += 10.0f;
            c->act.pos.x += i * 10;
            c->act.vel.x = randInt(4) - 2;
            c->act.vel.z = randInt(4) - 2;
            c->act.vel.y = 6.0f;
            bulletSetup(c, 0, 0);
            bulletLink(c);
            c->sub[0].scaleX = c->sub[0].scaleY = randInt(0x38) + 0x9C;
        }
    }
    if (o->actor.stats->health == 0 && o->actor.anim->ended == 0) {
        if (o->sfx[0].handle == 0 && o->actor.anim->frame < 207.0f) {
            sfxSlotStart(&o->sfx[0], 0x24, 0x46, &gVec3Zero, 0x46);
        }
        c = bulletNew(4);
        c->act.pos = o->actor.col->spheres[3].pos;
        c->act.pos.y += 10.0f;
        c->act.pos.x += i * 10;
        c->act.vel.x = randInt(8) - 2;
        c->act.vel.z = randInt(8) - 2;
        c->act.vel.y = randInt(6) + 4;
        bulletSetup(c, 0, 0);
        bulletLink(c);
        c->sub[0].scaleX = c->sub[0].scaleY = randInt(0x38) + 0x100;
        c->sub[0].anim.desc.scaleStart = randInt(0x38) + 0x100;
        c->sub[0].anim.desc.scaleEnd = randInt(0x38) + 0x100;
        if (animAtFrame(&o->actor, 207.0f) != 0) {
            sfxSlotStop(&o->sfx[0]);
            sfxPlayAt(0x6A, &o->actor.pos, 0x82, 0x80);
            musicPlay(gGameState[0].world * 4 + 0x20 + randInt(2));
            screenFadeSet(0xC8, 0x32, 0x32, 0xC8, -0x1E);
            p = platFindNext(&gPlatList.sentinel, 0x14);
            p->path->stops[0]->pos.x = 0.0f;
            p->act.pos.x = 0.0f;
            p->path->wait = 5;
            for (i = 0; i < 20; i++) {
                c = bulletNew(4);
                c->act.pos = o->actor.col->spheres[3].pos;
                c->act.vel.x = randInt(0x28) - 0x14;
                c->act.vel.y = randInt(0x28) - 0x14;
                c->act.vel.z = randInt(0x28) - 0x14;
                bulletSetup(c, 0, 0);
                bulletLink(c);
                c->sub[0].anim.desc.scaleStart = randInt(0x100) + 0xD4;
                c->sub[0].anim.desc.scaleEnd = randInt(0x38) + 0x100;
                c->sub[1].anim.desc.scaleStart = randInt(0x100) + 0xD4;
                c->sub[1].anim.desc.scaleEnd = randInt(0x38) + 0x100;
            }
        }
    }
}

/* The frame of LEVEL_SPACE_BOSS_2, where the player flies. Frame 0 sets up the eye's
 * offset, the three angles and the panel behind the craft (foreground actor
 * 1, "panelback.ndo", which then slides in to z = 300). Every frame the
 * player is put where object *gPlayer.restPlat is and objects 4 and 5 take
 * the rotation of objects 1 and 2. From frame 11 on (and while the game
 * state's cameoActive is clear): the sight sSpaceSight fades towards
 * sSpaceSightTarget, the stick turns the craft within limits, the camera
 * looks 40 ahead and the eye follows at sSpaceEyeOffset, button 2 raises the
 * shield gSpaceShield (foreground actor 0 fades in, its seven vertex colours
 * pulsing) and otherwise button 0 fires (bulletFire with 0x19, at most every
 * sSpaceFireDelay frames).
 * What the ROM decided: notes/matching/levelcode.md. */
static void spaceBoss2Update(void) {
    s32 i;
    s8 *col;

    if (gModeFrames == 0) {
        sSpacePanelIn = 0;
        sSpaceFireTimer = 0;
        gCamEye.flags &= ~ACTOR_FLAG_HIT_WORLD;
        sSpaceEyeOffset.x = 0.0f;
        sSpaceEyeOffset.y = 150.0f;
        sSpaceEyeOffset.z = -50.0f;
        sSpaceAngles[0] = sSpaceAngles[1] = sSpaceAngles[2] = 0.0f;
        sSpaceAngles[0] = sSpacePitchStart;
        sSpaceAngles[1] = 6.2831855f;
        memZero(&sSpaceSight, sizeof(Spr));
        sSpaceSightTarget = 0;
        for (i = 1; i < 6; i++) {
            if (i != 3) {
                platFind(i)->act.flags |= ACTOR_FLAG_SPIN;
            }
        }
        fgObjCreate("panelback.ndo", 0.0f, 0.0f, 300.0f, 0.0f, 3.1415927f, 0.0f, 1.0f, 1.0f, 1.0f, 0);
    }
    if (gModeFrames == 300) {
        gPlayerActor.alpha = 0;
    }
    if (gFgObjs[1] != NULL && sSpacePanelIn == 0) {
        gFgObjs[1]->pos.z = MIN((gPlayerActor.pos.z - gCamEye.pos.z) * sSpacePanelRate, 300.0f);
        if (gFgObjs[1]->pos.z >= 299.0f) {
            sSpacePanelIn = 1;
        }
    }
    gPlayerActor.anim->speed = 0.0f;
    gPlayerActor.anim->frame = 0.0f;
    for (i = 0; i < gFgObjCount; i++) {
        eulerToQuat(&gFgObjs[i]->orient, &gFgObjs[i]->rot.x);
    }
    gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
    gPlayerActor.pos = gPlayer.restPlat->act.pos;
    platFind(4)->act.orient = platFind(1)->act.orient;
    platFind(5)->act.orient = platFind(2)->act.orient;
    if (gGameState[0].cameoActive == 0 && gModeFrames > 10) {
        if (sSpaceSight.next == NULL) {
            sprAnimStart(&sSpaceSight, &D_801F0320, 0);
            sSpaceSight.r = 0xFF;
            sSpaceSight.g = 0xFF;
            sSpaceSight.b = 0xFF;
            sSpaceSight.a = 0;
            sSpaceSight.offsetX = -sSpaceSight.pic->width / 2;
            sSpaceSightTarget = sSpaceSightAlpha;
            sSpaceSight.offsetY = -sSpaceSight.pic->height / 2;
            sprLink(&sSpaceSight, NULL);
        }
        sSpaceSight.a = sSpaceSight.a + MIN(MAX(-20.0, ((f32)sSpaceSightTarget - (f32)sSpaceSight.a) / 4.0), 20.0);
        if (sSpaceFireTimer != 0) {
            sSpaceFireTimer--;
        }
        gPlayerActor.stats->state = PLAYER_STATE_SCRIPTED;
        if (gWorldFrozen == 0) {
            sSpaceAngles[1] -= gPads[gPadPort].stickX / sSpaceYawDiv;
            sSpaceAngles[1] = MIN(MAX(4.712388981, sSpaceAngles[1]), 7.853981635);
            sSpaceAngles[0] += gPads[gPadPort].stickY / sSpacePitchDiv;
            sSpaceAngles[0] = MIN(MAX(5.89048622625, sSpaceAngles[0]), 7.0685834715);
            eulerToQuat(&gPlayerActor.orient, sSpaceAngles);
        }
        sSpaceLook.x = sSpaceLook.y = 0.0f;
        sSpaceLook.z = 40.0f;
        vec3RotateQuat(&sSpaceLook, &sSpaceLook, &gPlayerActor.orient);
        vec3RotateQuat(&sSpaceEye, &sSpaceEyeOffset, &gPlayerActor.orient);
        VADD(&sSpaceEye, &sSpaceEye, &gPlayerActor.pos);
        vec3Combine(&gCamEye.pos, &gCamEye.pos, sSpaceEyeLag, &sSpaceEye, 1.0f - sSpaceEyeLag);
        VADD(&sSpaceLook, &sSpaceLook, &gCamEye.pos);
        sSpaceSight.pos = sSpaceLook;
        if (gQuake.timer < 3) {
            vec3Combine(&sSpaceLook, gCamera.follow, sSpaceLookLag, &sSpaceLook, 1.0f - sSpaceLookLag);
            sSpaceLookAt = sSpaceLook;
            camFixedShot(gCamEye.pos.x, gCamEye.pos.y, gCamEye.pos.z, &sSpaceLookAt, &gVec3Zero, 10, 0);
            camFaceLookAt();
        }
        if (gPads[gPadPort].down[PAD_Z] != 0) {
            gSpaceShield = 1;
            sSpaceSightTarget = 0;
        } else {
            gSpaceShield = 0;
            sSpaceSightTarget = sSpaceSightAlpha;
        }
        if (gFgObjs[0] != NULL) {
            if (gSpaceShield != 0) {
                gFgObjs[0]->alpha = gFgObjs[0]->alpha + MIN(MAX(-20, (100 - gFgObjs[0]->alpha) / 4), 20);
                col = (s8 *)gFgObjs[0]->model->root->mesh->colours2;
                col[0] = sineWave(5.0f, gModeFrames, 0) * 63.0f + 192.0f;
                col[1] = 0;
                col[2] = 0;
                col += 4;
                col[0] = sineWave(5.0f, gModeFrames, 0) * 63.0f + 192.0f;
                col[1] = 0;
                col[2] = 192.0f - sineWave(6.0f, gModeFrames, 0) * 63.0f;
                col += 4;
                col[0] = sineWave(5.0f, gModeFrames, 60) * 63.0f + 192.0f;
                col[1] = 192.0f - sineWave(6.0f, gModeFrames, 80) * 63.0f;
                col[2] = 0;
                col += 4;
                col[0] = 0;
                col[1] = sineWave(5.0f, gModeFrames, 20) * 63.0f + 192.0f;
                col[2] = 0;
                col += 4;
                col[0] = 0;
                col[1] = 0;
                col[2] = sineWave(5.0f, gModeFrames, 40) * 63.0f + 192.0f;
                col += 4;
                col[0] = sineWave(5.0f, gModeFrames, 60) * 63.0f + 192.0f;
                col[1] = sineWave(5.0f, gModeFrames, 80) * 63.0f + 192.0f;
                col[2] = 0;
                col += 4;
                col[0] = 0;
                col[1] = sineWave(5.0f, gModeFrames, 80) * 63.0f + 192.0f;
                col[2] = 192.0f - sineWave(6.0f, gModeFrames, 60) * 63.0f;
            } else {
                gFgObjs[0]->alpha = gFgObjs[0]->alpha * 5 / 6;
            }
        }
        if (gSpaceShield == 0 && D_801F19B8 < 8 && sSpaceFireTimer == 0 && gPads[gPadPort].pressed[PAD_A] != 0) {
            sSpaceFireTimer = sSpaceFireDelay;
            bulletFire(&gPlayerActor, BULLET_GBALL2, 0);
        }
    } else {
        gPlayerStats[PSTAT_HURT_FRAMES] = 3;
    }
}

/* The frame of the fly-through setFlythr2 starts. In its first ten frames
 * it looks at bit 4 + 5 * i of the save slot's unk08 for six worlds
 * (sCheatShowOff is left saying whether the LAST of them is clear: it is zeroed
 * on every pass of the loop). If that leaves sCheatShowOff zero, from frame 1300
 * on it shows the cheats of gCheats one after another, a new one every
 * 100 frames: the cheat's code copied to gCheatCode and drawn as a
 * line sliding in from the right, its text sliding in from the left, both
 * fading over the last 20 frames. Then enemy 0 is held between 20 and 40
 * above its floor, and a button (or a text record that opens with a space)
 * ends the fly-through.
 * What the ROM decided: notes/matching/levelcode.md. */
static void flythru2Update(void) {
    s32 i;
    s32 t;
    s32 mask;

    if (gModeFrames < 10) {
        sCheatShowIndex = 0;
        for (i = 0; i < 6; i++) {
            sCheatShowOff = 0;
            mask = 1 << (i * 5 + 4);
            if ((gSaveSlots[gSaveSlotIndex].levelsAllGaribs & mask) == 0) {
                sCheatShowOff = 1;
            }
        }
    }
    if (sCheatShowOff == 0) {
        t = gModeFrames % 100;
        if (t == 0 && gModeFrames > 1300) {
            sCheatShowAlpha = 0xFF;
            sCheatShowSlide = 320.0f;
            sCheatShowIndex = (sCheatShowIndex + 1) % 26;
        }
        if (t > 80) {
            sCheatShowAlpha -= 15;
            if (sCheatShowAlpha < 0) {
                sCheatShowAlpha = 0;
            }
        }
        if (gModeFrames >= 1300) {
            sCheatShowSlide = sCheatShowSlide + MIN(MAX(-50.0f, -sCheatShowSlide / 4.0f), 50.0f);
            if (sCheatShowSlide < 1.0f) {
                sCheatShowSlide = 1.0f;
            }
            for (i = 0; i < 8; i++) {
                gCheatCode[i] = gCheats[sCheatShowIndex].code[i];
            }
            cheatCodeDraw();
            memFill(gCheatCode, 0xFF, 8);
            textSetFont(TEXT_FONT_HELP);
            textPrint(sCheatShowSlide + 160.0f, 0x6E, 0xFF, 0xFF, 0xFF, sCheatShowAlpha, 1.0f, 1.0f, TEXT_STATE_NEW, gCheatCodeGlyphs, TEXT_ALIGN_CENTER);
            textSetFont(TEXT_FONT_BIG);
            textPrint(160.0f - sCheatShowSlide, 0x87, 0xFF, 0xFF, 0xFF, sCheatShowAlpha, 1.0f, 1.0f, TEXT_STATE_NEW, gCheats[sCheatShowIndex].name, TEXT_ALIGN_CENTER);
        }
    }
    if (gNmes[0].actor.shadow->groundDist < 20.0f && gNmes[0].actor.shadow->groundDist != -1.0f) {
        gNmes[0].actor.vel.y += 0.75;
    }
    if (gNmes[0].actor.shadow->groundDist > 40.0f) {
        gNmes[0].actor.vel.y -= 0.2;
    }
    if (*gCreditsList[gCreditsLine].name == ' ' || (gPad0Present != 0 && !(gGameState[0].exitFlags & EXIT_FLAG_PENDING) && gGameState[0].starFade == 0 && gGameState[0].fade == 0 && (padABStartPressed(gPadPort) != 0 || (gContPads[gPadPort].button & A_BUTTON) || (gContPads[gPadPort].button & B_BUTTON)))) {
        D_801EE8E4.x /= 2.0f;
        D_801EE8E4.z /= 2.0f;
        levelExitRequest(EXIT_QUIT, 1, 1);
    }
    if (gModeFrames > 20) {
        creditsPageDraw();
    }
}

/* Starts LEVEL_FLYTHRU2, the credits fly-through ("setflythr2"): resets the
 * exit flags, the two frame counters and the level systems, doubles the x
 * and z of D_801EE8E4 (flythru2Update halves them again) and starts the
 * credits. */
void setFlythr2(void) {
    stopDrawing("setflythr2");
    textSetFont(TEXT_FONT_BIG);
    gGameState[0].exitFlags = 0;
    gModeTicks = 0;
    gModeFrames = 0;
    initLevelSystems();
    D_801EE8E4.x *= 2.0f;
    D_801EE8E4.z *= 2.0f;
    stNewLevel(LEVEL_FLYTHRU2);
    creditsPageInit();
    screenFadeIn();
    gPauseBlocked = 1;
}


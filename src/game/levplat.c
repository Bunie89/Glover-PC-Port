/*
 * levplat.c: the per-level code of four bonus levels and of SPBTWEEN, called
 * from levelCodeUpdate by level: atBonus ("ATLANTIS BONUS", stopDrawing
 * label "atbonus"), carnivalBonusUpdate (CARNIVAL BONUS: Glover on a turret
 * shooting thirty targets down), prehistBonusUpdate (PREHIST BONUS),
 * fearBonusUpdate (FEAR BONUS), spBtweenUpdate (SPBTWEEN, between the space
 * bosses), and the ball-camera pair ballCamModeEnter / ballCamModeExit (Glover
 * hidden and the camera on the ball, and back).
 *
 * The assembler stays at -O1 for this object, and its .bss is defined above
 * its own header (statics among it): notes/matching/levplat.md.
 */
/* The "$Revision:" pair every game object puts at the head of its .rodata
 * run (rcsid run 8); it has to stay ahead of anything here that emits
 * rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"
#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "cameo.h"
#include "camera.h"
#include "crc.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "jalloc.h"
#include "landload.h"
#include "main.h"
#include "maths.h"
#include "nme.h"
#include "nmeai.h"
#include "nmetype.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "sound.h"
#include "water.h"

/* This object's .bss, defined above include/levplat.h because most of it is
 * static and its order is the order of first declaration. */
static Vec3f sCarnivalLookAt;
static Vec3f sCarnivalEyeOffset;
static Vec3f sCarnivalEye;
static Vec3f sCarnivalVec;
static s32 sCarnivalFireTimer;
static s32 sCarnivalExitTimer;
static f32 sCarnivalShake;
static s32 sAtBonusFallFrames;
static s32 sSpBtweenFrames;
s32 gCarnivalShots;
s32 gCarnivalHits;
#include "levplat.h"

#ifdef GLOVER_PORT
/* Splat's three words are gActBeh[28..30].sphereRadius; the last is
 * gNmes[1].actor.vel.x. */
#define D_801EE1F8 (*(f32 *)((u8 *)gActBeh + 0x908))
#define D_801EE248 (*(f32 *)((u8 *)gActBeh + 0x958))
#define D_801EE298 (*(f32 *)((u8 *)gActBeh + 0x9A8))
#define D_80299A40 (&gNmes[1].actor.vel.x)
#else
extern f32    D_801EE1F8;
extern f32    D_801EE248;
extern f32    D_801EE298;
extern f32    D_80299A40[];
#endif

/* This object's .data: the levels' tuning words, in the ROM's order. */
static f32 sCarnivalYawDiv = 2000.0f;
static f32 sCarnivalPitchDiv = 2000.0f;
static f32 sCarnivalRecoil = -4.0f;
static f32 sCarnivalRecoilReturn = 0.8f;
static f32 sCarnivalEyeLag = 0.9f;
static s32 sCarnivalFireDelay = 5;
static s32 sCarnivalShakeRange = 4;
static f32 sCarnivalTurnSoundGain = 5000.0f;
/* UNKNOWN: two zero bytes nothing references; an s16 at 0x801E6752 behind
 * the float would otherwise sit at 0x801E6750. */
static s16 D_801E6750 = 0;
static s16 sCarnivalTurnSound = 304;
static f32 sAtBonusBeltDamping = 0.9f;
static f32 sAtBonusRaftDamping = 0.9f;
static f32 sAtBonusPush = 10.0f;
/* UNKNOWN: a word nothing references; its bytes are 4.0f, which is why it
 * is an f32 here (as input.c's D_801EC790). */
static f32 D_801E6760 = 4.0f;
static s32 sAtBonusEyeMaxZ = 100;
static s32 sAtBonusPlayerMaxZ = 100;
static s32 sAtBonusLookMaxZ = 0;
static s32 sAtBonusEyeMinZ = -3700;
static s32 sAtBonusPlayerMinZ = -4100;
static s32 sAtBonusLookMinZ = -3865;
static f32 sSpBtweenKick = 17.0f;
static f32 sSpBtweenRangeSq = 900.0f;

/* CARNIVAL BONUS: Glover rides a turret (platform 1) the stick turns; the
 * camera sits behind it, the turning plays a sound, and a button fires a ball with
 * one of three models and a ring of sparks. Platforms 0x46..0x77 are the
 * thirty targets: when all have been knocked to their second stop for 60
 * frames the level ends. gCarnival* count the hits and the shots for the
 * HUD. `speed` doubles as the sparks' base angle: the ROM keeps both in one
 * register (notes/matching/levplat.md). */
void carnivalBonusUpdate(void) {
    Plat *gun;
    Plat *plat;
    Bullet *bullet;
    Pcl *pcl;
    ActCol *col;
    PlatSpin *spin;
    s32 i;
    s32 n;
    f32 t;
    f32 speed;
    s32 vol;

    gun = platFind(1);
    n = 0;
    if (gModeFrames == 0) {
        gCamEye.flags = gCamEye.flags & ~ACTOR_FLAG_HIT_WORLD;
        gCarnivalHits = 0;
        sCarnivalExitTimer = 0;
        gCarnivalShots = 0;
        sCarnivalFireTimer = 0;
        gun->spin->angle.x = 5.9f;
        gPlayerActor.owner = &gBall;
        animPlay(&gPlayerActor, 0xF, 0, 0, 0.0f);
        sCarnivalEyeOffset.x = 0.0f;
        sCarnivalShake = 0.0f;
        sCarnivalEyeOffset.y = 40.0f;
        sCarnivalEyeOffset.z = -60.0f;
    }
    gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
    for (i = 0x46; i < 0x50; i++) {
        plat = platFind(i);
        if (plat->path->target == 1 ||
            (plat->path->reached == 1 && plat->act.speed == 0.0f)) {
            n = n + 1;
        }
    }
    for (i = 0x5A; i < 0x64; i++) {
        plat = platFind(i);
        if (plat->path->target == 1 ||
            (plat->path->reached == 1 && plat->act.speed == 0.0f)) {
            n = n + 1;
        }
    }
    for (i = 0x6E; i < 0x78; i++) {
        plat = platFind(i);
        if (plat->path->target == 1 ||
            (plat->path->reached == 1 && plat->act.speed == 0.0f)) {
            n = n + 1;
        }
    }
    if (gCarnivalHits != n) {
        gCarnivalHits = (n < gCarnivalHits) ? gCarnivalHits - 1 : gCarnivalHits + 1;
    }
    if (gCarnivalHits == 0x1E) {
        if (sCarnivalExitTimer == 0) {
            sCarnivalExitTimer = 0x3C;
        } else {
            sCarnivalExitTimer = sCarnivalExitTimer - 1;
            if (sCarnivalExitTimer == 0) {
                levelExitRequest(EXIT_DONE_TO_WAYROOM, 1, 1);
            }
        }
    } else {
        sCarnivalExitTimer = 0;
    }
    if (gGameState[0].cameoActive != 0) {
        gCamera.lookSpeed = 0.0f;
        gCamera.lookSpeedDelay = 5;
    }
    gPlayerActor.flags = 0;
    gPlayerActor.stats->state = PLAYER_STATE_SCRIPTED;
    gun->act.flags = gun->act.flags | ACTOR_FLAG_SPIN;
    gun->spin->prevAngle.y = gun->spin->angle.y;
    gun->spin->prevAngle.x = gun->spin->angle.x;
    if (gWorldFrozen == 0) {
        if (gCameos.head.next == NULL || gCameos.head.next->frame == 0) {
            gun->spin->angle.y = angleWrap(
                gun->spin->angle.y -
                (f32)gPads[gPadPort].stickX / sCarnivalYawDiv);
            t = gun->spin->angle.x +
                (f32)gPads[gPadPort].stickY / sCarnivalPitchDiv;
            if (t < 5.4977871445 || t < 6.282185308) {
                if (t < 5.4977871445) {
                    t = 5.4977871445;
                }
                gun->spin->angle.x = t;
            } else {
                t = 6.282185308;
                gun->spin->angle.x = t;
            }
        }
    }
    speed = angleDist(gun->spin->prevAngle.y, gun->spin->angle.y);
    speed = (speed > angleDist(gun->spin->prevAngle.x, gun->spin->angle.x))
                ? speed
                : angleDist(gun->spin->prevAngle.x, gun->spin->angle.x);
    if (speed != 0.0f) {
        if (gPlayer.sfx[0].handle == 0) {
            sfxSlotStart(gPlayer.sfx, sCarnivalTurnSound, 0, &gPlayerActor.pos, 0x80);
        }
        gPlayer.sfx[0].level = (speed * sCarnivalTurnSoundGain < 100.0f)
                                  ? (s32)(speed * sCarnivalTurnSoundGain)
                                  : 100;
        gPlayer.sfx[0].pitch = (s32)(speed * 1000.0f + 128.0f);
    } else if (gPlayer.sfx[0].handle != 0) {
        gPlayer.sfx[0].level = gPlayer.sfx[0].level - 5;
        if (gPlayer.sfx[0].level <= 0) {
            sfxSlotStop(gPlayer.sfx);
        }
    }
    if (gun->spin->angle.x != gun->spin->prevAngle.x ||
        gun->spin->angle.y != gun->spin->prevAngle.y) {
        sCarnivalShake = ((f32)randInt((sCarnivalShakeRange << 1) | 1) -
                      (f32)sCarnivalShakeRange) / 10.0;
    } else {
        sCarnivalShake = sCarnivalShake / 2.0f;
    }
    plat = platFind(2);
    plat->spin->angle.y = gun->spin->angle.y;
    sCarnivalVec.x = -12.0f;
    sCarnivalVec.y = -5.0f;
    sCarnivalVec.z = -2.0f;
    vec3RotateY(&plat->act.pos, &sCarnivalVec, plat->spin->angle.y);
    plat = platFind(3);
    plat->spin->angle.y = gun->spin->angle.y;
    sCarnivalVec.x = 12.0f;
    sCarnivalVec.y = -5.0f;
    sCarnivalVec.z = -2.0f;
    vec3RotateY(&plat->act.pos, &sCarnivalVec, plat->spin->angle.y);
    eulerToQuat(&gun->act.orient, &gun->spin->angle.x);
    gPlayerActor.orient = gun->act.orient;
    sCarnivalVec.x = 0.0f;
    sCarnivalVec.z = 0.0f;
    sCarnivalVec.y = 13.0f;
    vec3RotateQuat(&sCarnivalVec, &sCarnivalVec, &gPlayerActor.orient);
    gPlayerActor.pos.x = sCarnivalVec.x + gun->act.pos.x;
    gPlayerActor.pos.y = sCarnivalVec.y + gun->act.pos.y;
    gPlayerActor.pos.z = sCarnivalVec.z + gun->act.pos.z;
    if (gCameos.head.next->frame != 0) {
        return;
    }
    sCarnivalLookAt.x = sCarnivalLookAt.y = 0.0f;
    sCarnivalLookAt.z = 40.0f;
    vec3RotateQuat(&sCarnivalLookAt, &sCarnivalLookAt, &gPlayerActor.orient);
    vec3RotateQuat(&sCarnivalEye, &sCarnivalEyeOffset, &gPlayerActor.orient);
    sCarnivalLookAt.x = sCarnivalLookAt.x + gPlayerActor.pos.x;
    sCarnivalLookAt.y = sCarnivalLookAt.y + gPlayerActor.pos.y;
    sCarnivalLookAt.z = sCarnivalLookAt.z + gPlayerActor.pos.z;
    sCarnivalEye.x = sCarnivalEye.x + gPlayerActor.pos.x;
    sCarnivalEye.y = sCarnivalEye.y + gPlayerActor.pos.y;
    sCarnivalEye.z = sCarnivalEye.z + gPlayerActor.pos.z;
    vec3Combine(&gCamEye.pos, &gCamEye.pos, sCarnivalEyeLag, &sCarnivalEye,
                  1.0f - sCarnivalEyeLag);
    camFixedShot(gCamEye.pos.x, gCamEye.pos.y, gCamEye.pos.z, &sCarnivalLookAt,
                  &gVec3Zero, 0xA, 0);
    if (gWorldFrozen != 0) {
        return;
    }
    if (gCameos.head.next != NULL && gCameos.head.next->frame != 0) {
        return;
    }
    if (sCarnivalFireTimer != 0) {
        sCarnivalFireTimer = sCarnivalFireTimer - 1;
    }
    gun->act.pos.x = gun->act.pos.x * sCarnivalRecoilReturn;
    gun->act.pos.y = gun->act.pos.y * sCarnivalRecoilReturn;
    gun->act.pos.z = gun->act.pos.z * sCarnivalRecoilReturn;
    if (gBullets.count < 8 && sCarnivalFireTimer == 0 &&
        gPads[gPadPort].pressed[PAD_A] != 0) {
        sCarnivalVec.x = sCarnivalVec.y = 0.0f;
        sCarnivalVec.z = sCarnivalRecoil;
        vec3RotateQuat(&sCarnivalVec, &sCarnivalVec, &gPlayerActor.orient);
        gun->act.pos.x = gun->act.pos.x + sCarnivalVec.x;
        gun->act.pos.y = gun->act.pos.y + sCarnivalVec.y;
        gCarnivalShots = gCarnivalShots + 1;
        sCarnivalFireTimer = sCarnivalFireDelay;
        gun->act.pos.z = gun->act.pos.z + sCarnivalVec.z;
        bullet = bulletFire(&gPlayerActor, BULLET_GBALL, 0);
        if (bullet != NULL) {
            switch (randInt(0xF)) {
            case 0:
                objFind(&bullet->act.model, crcString(gNmeModelNames[28]),
                              gNmeModelNames[28], 1);
                col = bullet->act.col;
                bullet->act.radius = D_801EE1F8;
                col->spheres[0].radius = D_801EE1F8;
                bullet->act.spin.w = 0.6f;
                sfxPlayAt(0x19, &bullet->act.pos, 0x50,
                              (s16)(randInt(0x18) + 0x74));
                break;
            case 1:
                objFind(&bullet->act.model, crcString(gNmeModelNames[29]),
                              gNmeModelNames[29], 1);
                col = bullet->act.col;
                bullet->act.radius = D_801EE248;
                col->spheres[0].radius = D_801EE248;
                sfxPlayAt(0x13, &bullet->act.pos, 0x50,
                              (s16)(randInt(0x18) + 0x74));
                break;
            case 2:
                objFind(&bullet->act.model, crcString(gNmeModelNames[30]),
                              gNmeModelNames[30], 1);
                col = bullet->act.col;
                bullet->act.radius = D_801EE298;
                col->spheres[0].radius = D_801EE298;
                sfxPlayAt(0x15, &bullet->act.pos, 0x50,
                              (s16)(randInt(0x18) + 0x74));
                break;
            }
            sfxPlayAt(0x1B, &bullet->act.pos, 0x50,
                          (s16)(randInt(0x18) + 0x74));
            pclSpawn(PCL_POPB, &bullet->act.pos, &gVec3Zero, 0, 0);
            speed = randInt(0x3E) / 10;
            for (i = 0; i < 5; i++) {
                sCarnivalVec.x = sCarnivalVec.z = 0.0f;
                sCarnivalVec.y = 8.0f;
                vec3RotateAxis(&sCarnivalVec, &sCarnivalVec,
                              speed + (f64)(i * 2) * 3.141592654 / 5.0, AXIS_Z);
                vec3RotateQuat(&sCarnivalVec, &sCarnivalVec, &gPlayerActor.orient);
                sCarnivalEye.x = sCarnivalVec.x + bullet->act.pos.x;
                sCarnivalEye.y = sCarnivalVec.y + bullet->act.pos.y;
                sCarnivalEye.z = sCarnivalVec.z + bullet->act.pos.z;
                pcl = pclSpawn(PCL_P, &sCarnivalEye, &sCarnivalVec, 0, 0);
                if (pcl != NULL) {
                    pcl->act.timer = 5;
                    pcl->act.beh->damping = 0.6f;
                    pcl->act.damping = 0.6f;
                }
            }
            for (i = 0; i < 0xA; i++) {
                sCarnivalVec = bullet->act.vel;
                sCarnivalVec.x = sCarnivalVec.x + (f32)(randInt(0xF) - 7);
                sCarnivalVec.y = sCarnivalVec.y + (f32)(randInt(0xF) - 7);
                sCarnivalVec.z = sCarnivalVec.z + (f32)(randInt(0xF) - 7);
                if (i < 5) {
                    pcl = pclSpawn(PCL_P, &bullet->act.pos, &sCarnivalVec, 0, 0);
                    if (pcl != NULL) {
                        pcl->act.timer = 8;
                        pcl->act.beh->damping = 0.6f;
                        pcl->act.damping = 0.6f;
                    }
                } else {
                    pcl = pclSpawn(PCL_STAR, &bullet->act.pos, &sCarnivalVec, 0, 0);
                    if (pcl != NULL) {
                        pcl->act.flags = pcl->act.flags & ~0x800000;
                        pcl->act.beh->damping = 0.6f;
                        pcl->act.damping = 0.6f;
                    }
                }
            }
        }
    }
    spin = platFind(0x3C)->spin;
    t = (f32)gModeFrames / 30000.0f;
    t = (t < 0.025) ? t * 0.55 + 0.015 : 0.02875;
    spin->speed = t;
    spin = platFind(0x9D)->spin;
    t = (f32)gModeFrames / 30000.0f;
    t = (t < 0.025) ? -(t + 0.015) * 0.66 : -0.0264;
    spin->speed = t;
    spin = platFind(0x81)->spin;
    t = (f32)gModeFrames / 30000.0f;
    t = (t < 0.025) ? (t + 0.015) * 0.7 : 0.028;
    spin->speed = t;
    gun->act.pos.y = gun->act.pos.y + sCarnivalShake;
    sCarnivalVec.x = 0.0f;
    sCarnivalVec.y = 13.0f;
    sCarnivalVec.z = 0.0f;
    vec3RotateQuat(&sCarnivalVec, &sCarnivalVec, &gPlayerActor.orient);
    gPlayerActor.pos.x = sCarnivalVec.x + gun->act.pos.x;
    gPlayerActor.pos.y = sCarnivalVec.y + gun->act.pos.y;
    gPlayerActor.pos.z = sCarnivalVec.z + gun->act.pos.z;
}

void fearBonusUpdate(void) {
    gCamera.sideLeadOn = 0;
    ballCamModeEnter();
    if (gBallState.lostTimer != 0) {
        if (gCamera.mode == 0) {
            if (gCamera.shotTimer == 0) {
                camFixedShot(gCamEye.pos.x, gCamEye.pos.y, gCamEye.pos.z,
                              &gCamera.lookAt.pos, &gVec3Zero, 0x3C, 0);
            }
        }
    }
}

/* PREHIST BONUS: Glover is hidden and the ball steered; a fixed camera
 * shot while the ball is lost, and the level ends when the ball passes
 * z 3750. The 5.8 is a double, as the ROM's arithmetic is. */
void prehistBonusUpdate(void) {
    if (gBallState.lostTimer != 0) {
        if (gCamera.mode == 0) {
            if (gCamera.shotTimer == 0) {
                camFixedShot(gCamEye.pos.x, gCamEye.pos.y, gCamEye.pos.z,
                              &gCamera.lookAt.pos, &gVec3Zero, 0x3C, 0);
            }
        }
    }
    if (gBallState.lostTimer != 0) {
        gCamEye.pos.z = gCamEye.pos.z + 5.8;
    }
    ballCamModeEnter();
    if (gBall.pos.z > 3750.0f) {
        levelExitRequest(EXIT_DONE_TO_WAYROOM, 1, 1);
    }
}

/* Hides Glover and points the camera at the ball (gControlMode 2, the
 * ball-camera mode); the scale is one chained assignment, the ROM's
 * store order. */
void ballCamModeEnter(void) {
    gPlayerActor.alpha = 0;
    gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = 0.0f;
    if (gControlMode == CONTROL_MODE_NORMAL) {
        if (gPlayer.inputLock == 0) {
            gCamera.follow = &gBall.pos;
            gCamera.lead = &gBall.vel;
            gControlMode = CONTROL_MODE_BALL_CAM;
        }
    }
    if (gBall.owner != &gPlayerActor) {
        playerSetState(PLAYER_STATE_BALL);
    }
}

/* Brings Glover back and the camera onto him (gControlMode 1). The chain
 * comes first: the ROM's addresses are formed off its head
 * (notes/matching/levplat.md). */
void ballCamModeExit(void) {
    gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = 0.05f;
    gPlayerActor.alpha = 0xFF;
    gCamera.follow = &gPlayerActor.pos;
    gCamera.lead = &gPlayerActor.vel;
    if (gControlMode == CONTROL_MODE_LOOK) {
        lookViewExit();
    }
    gControlMode = CONTROL_MODE_NORMAL;
}

/* ATLANTIS BONUS: the camera and Glover are held between the level's z
 * bounds; on the first frame platform 1 gets a "Plat_Push" and platform 2 is
 * hung under a new "Plat" (id 3) that carries it along a two-point path;
 * then 1 and 3 run as belts in opposite directions.
 * `pushKind` is a local the ROM shows (a callee-saved register holding 1,
 * which a bare literal does not get): notes/matching/levplat.md. */
void atBonus(void) {
    Plat *n;
    Plat *p;
    Plat *under;
    Vec3f pos;
    s32 kind;
    s32 pushKind;

    if (gPlayerActor.stats->waterState == WATER_UNDER && (gGameState[0].exitFlags & EXIT_FLAG_PENDING) == 0) {
        sAtBonusFallFrames = sAtBonusFallFrames + 1;
        if (sAtBonusFallFrames >= 0x15) {
            levelExitRequest(EXIT_DONE_TO_WAYROOM, 0, 0);
        }
    }
    if (gCamEye.pos.z >= (f32)sAtBonusEyeMaxZ) {
        gCamEye.pos.z = (f32)sAtBonusEyeMaxZ;
    } else if (gCamEye.pos.z <= (f32)sAtBonusEyeMinZ) {
        gCamEye.pos.z = (f32)sAtBonusEyeMinZ;
    }
    if (gCamera.lookAt.pos.z >= (f32)sAtBonusLookMaxZ) {
        gCamera.lookAt.pos.z = (f32)sAtBonusLookMaxZ;
        gCamera.lookSpeed = 0.0f;
        gCamera.lookSpeedDelay = 2;
    }
    if (gCamera.lookAt.pos.z <= (f32)sAtBonusLookMinZ) {
        gCamera.lookAt.pos.z = (f32)sAtBonusLookMinZ;
        gCamera.lookSpeed = 0.0f;
        gCamera.lookSpeedDelay = 2;
    }
    if (gPlayerActor.pos.z > (f32)sAtBonusPlayerMaxZ ||
        gPlayerActor.pos.z < (f32)sAtBonusPlayerMinZ) {
        levelExitRequest(EXIT_DONE_TO_WAYROOM, 0, 0);
    }
    if (gPlayer.otherGlove != 0) {
        gPlayer.unk540[2] = gPlayer.unk540[2] + 1;
    }
    gCamera.sideLeadOn = 0;
    if (gPlayerActor.col->planes[0] != 0 && gPlayerActor.vel.y < 0.0f) {
        gPlayerActor.vel.x = gPlayerActor.vel.x * 0.6;
        gPlayerActor.vel.z = gPlayerActor.vel.z * 0.6;
    }
    if (gModeFrames == 0) {
        sAtBonusFallFrames = 0;
        stopDrawing("atbonus");
        n = gPlatList.sentinel.next;
        if (n != &gPlatList.sentinel) {
            do {
                if (n->id == 1 || n->id == 2) {
                    n->flags = n->flags & ~PLAT_FLAG_STATIC;
                    pos = n->act.pos;
                    pushKind = 1;
                    kind = n->id;
                    if (kind == pushKind) {
                        n->push = jalloc(sizeof(PlatPush), 1, "Plat_Push");
                        ((u8 *)n->push)[1] = kind;
                        platPlace(n, &pos, 0.0f);
                        n->maxSpeed = 1000.0f;
                    } else if (kind == 2) {
                        p = jalloc(sizeof(Plat), 1, "Plat");
                        p->act.kind = ACTOR_KIND_PLAT;
                        p->flags = p->flags | PLAT_FLAG_NO_MODEL;
                        actorAllocParts(&p->act, 0);
                        p->act.damping = 1.0f;
                        platAdd(p);
                        p->id = 3;
                        p->maxSpeed = 1000.0f;
                        platAddPathPoint(p, pos.x, pos.y, 600.0f, 0);
                        platAddPathPoint(p, pos.x, pos.y, -4900.0f, 0);
                        p->path->accel = 0.001f;
                        n->parent = p;
                        platAddPathPoint(n, 0.0f, 0.0f, 0.0f, -0x64);
                        platAddPathPoint(n, 0.0f, -30.0f, 0.0f, 0x41);
                        platPlace(p, &pos, 0.0f);
                        platPlace(n, &gVec3Zero, 0.0f);
                        n->id = 0;
                        n->path->accel = 0.015f;
                        n->maxSpeed = 3.0f;
                    }
                }
                n = n->next;
            } while (n != &gPlatList.sentinel);
        }
        startDrawing("atbonus");
    }
    under = gPlayerActor.col->plats[0];
    if (under != NULL && under->parent != NULL && under->parent->id == 3 &&
        under->path->wait < -99) {
        under->path->wait = 0x19;
    }
    n = gPlatList.sentinel.next;
    if (n != &gPlatList.sentinel) {
        do {
            if (n->id == 1) {
                n->act.vel.z = 1.0f / sAtBonusBeltDamping;
                if (n->act.pos.z > 200.0f) {
                    n->act.pos.z = -4500.0f;
                }
                n->push->unk04 = sAtBonusPush;
                n->act.damping = sAtBonusBeltDamping;
            }
            if (n->id == 3) {
                n->path->stops[0]->pos.y = n->act.pos.y;
                n->path->stops[1]->pos.y = n->act.pos.y;
                n->act.vel.z = -2.0f / sAtBonusRaftDamping;
                if (n->act.pos.z < -4500.0f) {
                    n->act.pos.z = 200.0f;
                }
                n->act.damping = sAtBonusRaftDamping;
            }
            n = n->next;
        } while (n != &gPlatList.sentinel);
    }
}

/* SPBTWEEN: when Glover comes within range of platform 4 he is seated on
 * it; it is pushed back twice by shots (frames 0x1E and 0x3C), and at 0x46
 * gNmes[1] is stepped and followed by the camera. Platform
 * 5 keeps platform 4's z. D_80299A40 is reached through its own symbol
 * (notes/matching/levplat.md). */
void spBtweenUpdate(void) {
    Plat *cannon;
    Plat *follower;
    Bullet *bullet;
    Vec3f seat;

    cannon = platFind(4);
    follower = platFind(5);
    if (gModeFrames < 0x82) {
        gCamera.lookAt.pos.x = -8.1f;
        gCamera.lookAt.pos.y = 22.7f;
        gCamera.lookAt.pos.z = 268.0f;
        if (gModeFrames == 1) {
            gCamEye.pos = gCamera.glideTo;
        }
    }
    gCamEye.flags = gCamEye.flags & ~ACTOR_FLAG_HIT_WORLD;
    if (gPlayerActor.stats->state == PLAYER_STATE_SCRIPTED) {
        sSpBtweenFrames = sSpBtweenFrames + 1;
        if (cannon->act.pos.z > -100.0f) {
            cannon->act.pos.z = cannon->act.pos.z - (cannon->act.pos.z + 100.0f) / 4.0f;
        }
        if (sSpBtweenFrames == 0x1E || sSpBtweenFrames == 0x3C) {
            bullet = bulletFire(&gPlayerActor, BULLET_GBALL2, 0);
            cannon->act.pos.z = cannon->act.pos.z + sSpBtweenKick;
            if (sSpBtweenFrames == 0x1E) {
                D_80299A40[0] = D_80299A40[0] + 15.0f;
            } else {
                D_80299A40[0] = D_80299A40[0] - 15.0f;
            }
            if (bullet != NULL) {
                bullet->act.pos.z = bullet->act.pos.z - 50.0f;
                bullet->act.vel.y = bullet->act.vel.y + 5.0f;
            }
        }
        if (sSpBtweenFrames >= 0x46) {
            if (sSpBtweenFrames == 0x46) {
                nmeSetStep(&gNmes[1], 4, 1);
                gCamera.follow = &gNmes[1].actor.pos;
                gCamera.lead = &gNmes[1].actor.vel;
                gCamera.glideTo = gCamEye.pos;
            }
            gCamera.mode = 1;
        }
        gPlayerActor.targetRot.y = 3.1415927f;
        seat = cannon->act.pos;
        seat.y = seat.y + 17.0f;
        seat.z = seat.z + 4.0f;
        if (sSpBtweenFrames >= 0x1E) {
            gPlayerActor.pos.z = cannon->act.pos.z + 4.0f;
        } else {
            vec3Combine(&gPlayerActor.pos, &gPlayerActor.pos, 0.7f, &seat,
                          0.3f);
        }
    } else if (vec3DistSq(&gPlayerActor.pos, &cannon->act.pos) < sSpBtweenRangeSq) {
        sSpBtweenFrames = 0;
        gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
        gPlayerActor.stats->state = PLAYER_STATE_SCRIPTED;
        animPlay(&gPlayerActor, 0x3E, 0, 0, 0.0f);
        gPlayerActor.flags = gPlayerActor.flags & ~(ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_WORLD);
    }
    follower->act.pos.z = cannon->act.pos.z;
}

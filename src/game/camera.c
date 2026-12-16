/*
 * The camera. gCamEye is the scene's eye, an Actor moved by the physics like
 * any other (it has collision spheres and is pushed off walls); gCamera
 * (Camera, include/camera.h) is the camera's state: the point it looks at
 * (an Actor of its own, lookAt, following the player or the ball), the
 * distance and height it keeps, a fixed shot it can be sent to and what that
 * replaced, and the turn the player asks for with the shoulder buttons.
 *
 * Entry points: camInit (boot), camFixedShot, camUpdate and camSwing
 * (levelUpdate), camGlideFrom, camFaceLookAt (graphicsThread).
 *
 * Measurements: notes/matching/camera.md.
 */
#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "collide.h"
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
#include "wind.h"

/* This object's .bss: the scene's eye, the camera, and a word only input.c
 * reads (notes/matching/camera.md). */
Actor gCamEye;
Camera gCamera;
s32 gLookLeaving;

/* A surface an actor touches; it opens with the plane's normal. */
typedef struct ObjPlane {
    /* 0x00 */ Vec3f n;
} Plane;

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

/* This object's .data, in the ROM's order: the camera's height and
 * distance, and the zoom step (0..2). */
s32 gCamHeight = -30;
s32 gCamDist = 100;
s16 gCamZoom = 1;
/* The zoom factor of each step. */
f32 gCamZoomScale[3] = { 0.8f, 1.2f, 1.6f };
/* Three words nothing references. */
static f32 D_801EEB88[3] = { 0.2f, 0.5f, 0.7f };
/* The zoom factors gCamZoomScale is rescaled from (main.c). */
f32 gCamZoomScaleBase[3] = { 0.8f, 1.2f, 1.6f };
/* The same three values, nothing references them. */
static f32 D_801EEBA0[3] = { 0.2f, 0.5f, 0.7f };
/* Set: the zoom button only makes a sound. */
u8 gCamZoomLocked = 0;
/* A word nothing references. */
static f32 D_801EEBB0 = 20.0f;
/* The run-turn: the speed above which the eye turns behind the player, the
 * factor, the angle window, the turn of this frame, and the slope rise. */
static f32 gCamRunTurnSpeed = 0.6f;
static f32 gCamRunTurnFactor = 1.0f;
static f32 gCamRunTurnWindow = 0.3f;
static f32 gCamRunTurn = 0.0f;
static f32 gCamSlopeRise = 0.0f;
/* camSwing's hold-offs of the two shoulder buttons: this object's last two
 * .data bytes, and two globals, not an array (notes/matching/camera.md). */
u8 gCamSwingHoldLeft = 0;
u8 gCamSwingHoldRight = 0;

f32  sqrtf(f32);
f32  sinf(f32);
f32  cosf(f32);
#ifdef GLOVER_PORT
/* Enhancements: scale for the automatic turn behind the player below
 * (1.0 = the ROM's camera; the right-stick rig's owner setting). */
f32 portCameraAutoTurnFactor(void);
#endif
/* collide.c's, spelled for this file's use (notes/matching/camera.md). */
f32  findFloor(Vec3f *arg0, void **arg1, void **arg2, struct ActCol *arg3);
static void camReset(void);

/* run 28 opens with this pair */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* Sets the two camera records up from nothing: the scene's eye (gCamEye,
 * through camReset) and the camera's look-at actor, which starts at
 * (33, 30, -48) following the player. */
void camInit(void) {
    memZero(&gCamEye, sizeof(Actor));
    actorAllocParts(&gCamEye, ACTOR_PART_BEH | ACTOR_PART_COL | ACTOR_PART_STATS);
    gCamEye.kind = 0;
    camReset();
    memZero(&gCamera.lookAt, sizeof(Actor));
    actorAllocParts(&gCamera.lookAt, ACTOR_PART_BEH);
    gCamera.lookAt.pos.x = 33.0f;
    gCamera.lookAt.pos.y = 30.0f;
    gCamera.lookAt.pos.z = -48.0f;
    gCamera.lookAt.damping = 0.2f;
    gCamera.lookAt.beh->spinDamping = 0.8f;
    gCamera.lookAt.beh->maxSpeed = 30.0f;
    gCamera.lookAt.beh->damping = gCamera.lookAt.damping;
    gCamera.follow = &gPlayerActor.pos;
    gCamera.baseHeight = (f32)gCamHeight;
    gCamera.wantDist = (f32)gCamDist * gCamZoomScale[gCamZoom];
}

/* The defaults of the scene's eye and of the camera's state. (4.0f / 15.0f
 * is a spelling of the ROM's value: notes/matching/camera.md.) */
static void camReset(void) {
    gCamEye.col->spheres[0].radius = 40.0f;
    gCamEye.col->spheres[0].targetRadius = 40.0f;
    gCamHeight = -30;
    gCamDist = 100;
    gCamEye.flags = ACTOR_FLAG_HIT_WORLD;
    gCamera.sideLeadOn = 1;
    gCamera.unk1B8 = 0;
    gCamera.mode = 0;
    gCamEye.col->sphereCount = 1;
    gCamEye.damping = 4.0f / 15.0f;
    gCamEye.beh->bounce = -1.0f;
    gCamEye.beh->spinDamping = 0.8f;
    gCamEye.beh->damping = gCamEye.damping;
    if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
        gCamEye.beh->maxSpeed = 200.0f;
    } else {
        gCamEye.beh->maxSpeed = 20.0f;
    }
    gCamEye.beh->turnSpeed = 0.05f;
    gCamEye.beh->steer[0] = 1;
    gCamEye.liveState = 1;
    gCamera.dist = 250.0f;
    gCamera.height = 0.0f;
    gCamera.bearingHold = 0;
    gCamera.lookSpeed = 2.0f;
    gCamera.tracking = 1;
    lookViewExit();
    gCamera.lead = &gPlayerActor.vel;
}

/* Sends the camera to a fixed shot for `frames` frames: the scene's eye goes
 * to (x, y, z), stopped, looking at *follow, led by *lead. What it replaces
 * is saved for camUpdate to put back. Outside level 0x2B the player's input
 * is locked meanwhile and shotFreeze set to `arg6`. (The order of the saves is
 * the ROM's: notes/matching/camera.md.) */
void camFixedShot(f32 x, f32 y, f32 z, Vec3f *follow, Vec3f *lead, s32 frames, s32 arg6) {
    gCamera.shotTimer = frames;
    gCamera.savedFollow = gCamera.follow;
    gCamera.savedLead = gCamera.lead;
    gCamera.savedMode = gCamera.mode;
    gCamera.savedEye = gCamEye.pos;
    gCamEye.pos.x = x;
    gCamEye.pos.y = y;
    gCamEye.pos.z = z;
    gCamEye.vel.x = gCamEye.vel.y = gCamEye.vel.z = 0.0f;
    gCamera.follow = follow;
    gCamera.lead = lead;
    gCamera.savedLookY = gCamera.lookY;
    gCamera.savedLookAt = gCamera.lookAt.pos;
    gCamera.lookAt.pos = *follow;
    if (gGameState[0].level != LEVEL_PRESENT) {
        playerLockInput(frames + 10);
        gCamera.shotFreeze = arg6;
    }
}

#define ABS(x) ((x) > 0 ? (x) : -(x))

static s32 camPushOffWalls(void);

/* The camera's update, once a frame: the scene's eye (gCamEye) follows
 * the look-at point at the distance dist and the height height.
 *  - a fixed shot (camFixedShot) counts down and what it replaced is put
 *    back;
 *  - button 13 steps the zoom (gCamZoom, three steps, into gCamZoomScale),
 *    or only makes a sound while gCamZoomLocked is set;
 *  - turnTimer turns the eye sideways until its bearing is turnTo;
 *  - the height follows the ground under the player (or under the ball, when
 *    the player's state is 3, 5 or 0x14): the eye's distance to a point one
 *    unit above the actor is compared with its distance to the point one
 *    ground normal away, so a slope facing the eye raises it (gCamSlopeRise);
 *  - mode 1 (mode) glides the eye to glideTo; otherwise it is pushed along
 *    its bearing to keep the distance, turned towards bearing on request
 *    (bearingTurn), turned behind the player while he runs, and levelled.
 *  - while riseFrames counts, baseHeight (the height) grows towards 500, and with
 *    no ground under the player (shadow->groundDist == -1) wantDist (the distance)
 *    halves down to 10; otherwise both come from the zoom step.
 *
 *
 * `p` is assigned where it is declared and never read there: owner ruling
 * of 2026-12-09 (required in kind, not in letter). The other forms are the
 * ROM's: notes/matching/camera.md. */
void camUpdate(void) {
    Vec3f sp10;
    Vec3f sp20;
    Vec3f sp30;
    Vec3f sp40;
    Actor *who = &gPlayerActor;
    Plane *p = NULL;        /* never read: owner ruling 2026-12-09 */
    f32 a;
    f32 b;
    f32 d;
    f32 lim;
    f32 dist;
    f32 spd;

    if (gGameState[0].level >= LEVEL_INTRO) {
        return;
    }
    if (gCamera.tracking != 1) {
        return;
    }
    if (gCamera.shotTimer != 0) {
        gCamera.shotTimer--;
        if (gCamera.shotTimer == 0) {
            gCamera.shotFreeze = 0;
            gCamera.follow = gCamera.savedFollow;
            gCamera.lead = gCamera.savedLead;
            gCamera.mode = gCamera.savedMode;
            gCamEye.pos = gCamera.savedEye;
            gCamera.lookAt.pos = gCamera.savedLookAt;
            gCamera.lookAt.pos.y = gCamera.savedLookY;
            if (gCamera.mode == 1) {
                gCamera.glideTo = gCamera.savedGlideTo;
            }
            if (gCamera.follow == &gBall.pos) {
                if (gBall.owner != who) {
                    gCamera.follow = &who->pos;
                    gCamera.lead = &who->vel;
                }
            }
        }
    }
    if (gPads[gPadPort].pressed[PAD_CDOWN] != 0) {
        if (gCamZoomLocked == 0) {
            gCamZoom++;
            sfxPlay(0xDB, 100, 0x80, 100);
            if (gCamZoom >= 3) {
                gCamZoom = 0;
            }
        } else {
            sfxPlay(0x6F, 100, 0x80, 100);
        }
    }
    if (gCamera.turnTimer != 0) {
        gCamera.turnTimer--;
        sp20.x = sp20.y = sp20.z = 0.0f;
        sp20.z = angleDiff(gCamera.turnTo, gCamEye.rot.y);
        if (ABS(sp20.z) < 0.05) {
            gCamera.turnTimer = 0;
        }
        sp20.z *= 5.0;
        vec3RotateY(&sp20, &sp20, angleWrap(gCamEye.rot.y - 1.570796327));
        gCamEye.vel.x += sp20.x;
        gCamEye.vel.y += sp20.y;
        gCamEye.vel.z += sp20.z;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_BALL || gPlayerActor.stats->state == PLAYER_STATE_AIM_LONG || gPlayerActor.stats->state == PLAYER_STATE_ON_BALL) {
        who = &gBall;
    }
    if (gCamera.mode == 0 && gCamera.shotTimer == 0 && gCamera.wallStop == 0) {
        if (gCamera.slopeRise != 0 && gPlayerStats[8] == 0) {
            if (who->col->planes[0] != NULL && who->shadow->ground != NULL) {
                if (who->col->contactFrames[0] >= 2) {
                    p = who->shadow->ground;
                    sp40.x = sp40.z = 0.0f;
                    sp40.y = 1.0f;
                    sp30.x = who->pos.x + sp40.x;
                    sp30.y = who->pos.y + sp40.y;
                    sp30.z = who->pos.z + sp40.z;
                    d = vec3Dist(&sp30, &gCamEye.pos);
                    sp30.x = p->n.x + who->pos.x;
                    sp30.y = p->n.y + who->pos.y;
                    sp30.z = p->n.z + who->pos.z;
                    gCamSlopeRise = (vec3Dist(&sp30, &gCamEye.pos) - d) * 15.0f;
                    if (gCamSlopeRise >= 0.0f) {
                        gCamSlopeRise = MIN(9.0f, gCamSlopeRise);
                    } else {
                        gCamSlopeRise = MAX(gCamSlopeRise, -6.0f);
                    }
                }
            } else if (who->col->contactFrames[0] >= 2) {
                gCamSlopeRise = 0.0f;
            }
        } else {
            gCamSlopeRise = 0.0f;
        }
        gCamera.height = (gCamSlopeRise + 3.0f) * 10.0f * gPlayerSizeScale / 0.05;
        gCamera.height += gCamera.baseHeight;
        lim = 5.0f;
        if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
            lim = 50.0f;
        }
        if (gCamera.dist > gCamera.wantDist + 1.0f) {
            gCamera.dist -= MIN(gCamera.dist - gCamera.wantDist, lim);
        } else if (gCamera.dist < gCamera.wantDist - 1.0f) {
            gCamera.dist += MIN(gCamera.wantDist - gCamera.dist, lim);
        }
    }
    VSUB(&sp10, &gCamEye.pos, &gCamera.lookAt.pos);
    a = atan2Table(sp10.x, sp10.z);
    gCamera.prevYaw = gCamEye.rot.y;
    gCamEye.rot.y = angleWrap(a + 3.141592654);
    if (gCamera.mode == 1) {
        VSUB(&sp10, &gCamEye.pos, &gCamera.glideTo);
        gCamera.height = 0.0f;
        sp10.x *= 0.25;
        sp10.y *= 0.25;
        sp10.z *= 0.25;
        sp10.y += sp10.y;
        if (sp10.x * sp10.x + sp10.y * sp10.y + sp10.z * sp10.z > 400.0f) {
            vec3Normalize(&sp10);
            sp10.x *= 20.0f;
            sp10.y *= 20.0f;
            sp10.z *= 20.0f;
        }
        VSUB(&gCamEye.pos, &gCamEye.pos, &sp10);
    } else if (gCamera.shotTimer == 0) {
        if (gCamera.bearingTurn == 1) {
            gCamera.heldBearing = gCamera.bearing;
            VSUB(&sp20, &gPlayerActor.pos, &gCamEye.pos);
            b = angleDiff(angleWrap(atan2Table(sp20.x, sp20.z)), gCamera.bearing);
            if (b > 0.01) {
                sp20.x = sp20.y = sp20.z = 0.0f;
                sp20.z = MIN(gCamera.bearingSpeed, b * 3.0f) * 10.0f;
                vec3RotateY(&sp20, &sp20, angleWrap(gCamEye.rot.y + 1.570796327));
                gCamEye.vel.x += sp20.x;
                gCamEye.vel.y += sp20.y;
                gCamEye.vel.z += sp20.z;
            } else if (b < -0.01) {
                sp20.x = sp20.y = sp20.z = 0.0f;
                sp20.z = MIN(gCamera.bearingSpeed, -b * 3.0f) * 10.0f;
                vec3RotateY(&sp20, &sp20, angleWrap(gCamEye.rot.y - 1.570796327));
                gCamEye.vel.x += sp20.x;
                gCamEye.vel.y += sp20.y;
                gCamEye.vel.z += sp20.z;
            }
        }
        dist = sqrtf(sp10.x * sp10.x + sp10.z * sp10.z);
        spd = 10.0f;
        if (gGameState[0].level == LEVEL_SPACE_BOSS_2 && gGameState[0].cameoActive == 0) {
            spd = 100.0f;
        }
        gCamEye.beh->maxSpeed = spd * 2.0f;
        if (dist > gCamera.dist + gPlayerSizeScale * 10.0f / 0.05) {
            actorAccelForward(&gCamEye, MIN((dist - (gCamera.dist + gPlayerSizeScale * 10.0f / 0.05)) / 2.0, spd), gCamEye.beh->maxSpeed);
        }
        if (dist < gCamera.dist - gPlayerSizeScale * 10.0f / 0.05) {
            actorAccelForward(&gCamEye, -MIN((gCamera.dist - gPlayerSizeScale * 10.0f / 0.05 - dist) / 2.0, spd), gCamEye.beh->maxSpeed);
        }
        gCamera.wallStop = camPushOffWalls();
        if (gCamera.bearingHold == 0) {
            sp20.x = gCamera.follow->x - gCamEye.pos.x;
            sp20.y = gCamera.follow->y - gCamEye.pos.y;
            sp20.z = gCamera.follow->z - gCamEye.pos.z;
            gCamera.heldBearing = angleWrap(atan2Table(sp20.x, sp20.z));
            if (gCamera.bearingTurn == 0) {
                if (gCamera.wallStop == 0 && gWorldFrozen == 0 &&
                    sqrtf(gPlayerActor.vel.x * gPlayerActor.vel.x + gPlayerActor.vel.z * gPlayerActor.vel.z) > gCamRunTurnSpeed &&
                    gPlayerActor.stats->state != PLAYER_STATE_PUSH) {
                    a = angleDiff(gCamEye.rot.y, angleWrap(gPlayerActor.rot.y));
                    if (ABS(a) > gCamRunTurnWindow && ABS(a) < 3.141592654 - gCamRunTurnWindow) {
                        if (ABS(a) < 1.570796327) {
                            gCamRunTurn = ABS(a / 1.570796327);
                        }
                        if (ABS(a) > 1.570796327) {
                            gCamRunTurn = (3.141592654 - ABS(a)) / 1.570796327;
                        }
                        gCamRunTurn = ABS(gCamRunTurn);
                        gCamRunTurn = gCamRunTurn * gCamZoomScale[gCamZoom];
                        if (a > 0.0f) {
                            sp20.x = sp20.y = sp20.z = 0.0f;
                            sp20.z = gCamRunTurnFactor * sqrtf(gPlayerActor.vel.x * gPlayerActor.vel.x + gPlayerActor.vel.z * gPlayerActor.vel.z) * gCamRunTurn;
#ifdef GLOVER_PORT
                            sp20.z *= portCameraAutoTurnFactor();
#endif
                            vec3RotateY(&sp20, &sp20, angleWrap(gCamEye.rot.y + 1.570796327));
                            gCamEye.vel.x += sp20.x;
                            gCamEye.vel.y += sp20.y;
                            gCamEye.vel.z += sp20.z;
                        } else {
                            sp20.x = sp20.y = sp20.z = 0.0f;
                            sp20.z = gCamRunTurnFactor * sqrtf(gPlayerActor.vel.x * gPlayerActor.vel.x + gPlayerActor.vel.z * gPlayerActor.vel.z) * gCamRunTurn;
#ifdef GLOVER_PORT
                            sp20.z *= portCameraAutoTurnFactor();
#endif
                            vec3RotateY(&sp20, &sp20, angleWrap(gCamEye.rot.y - 1.570796327));
                            gCamEye.vel.x += sp20.x;
                            gCamEye.vel.y += sp20.y;
                            gCamEye.vel.z += sp20.z;
                        }
                    }
                }
                if (gCamera.bearingTurn == 0 && gCamera.unk164 != 0 && gCamera.wallStop == 0 &&
                    gPads[gPadPort].stickMag == 0.0f) {
                    a = angleDiff(gCamEye.rot.y, angleWrap(gPlayerActor.rot.y));
                    if (a > 0.0f) {
                        sp20.x = sp20.y = sp20.z = 0.0f;
                        if (a > 0.2) {
                            sp20.z = 2.0f;
                        } else {
                            sp20.z = a * 10.0;
                        }
#ifdef GLOVER_PORT
                        sp20.z *= portCameraAutoTurnFactor();
#endif
                        vec3RotateY(&sp20, &sp20, angleWrap(gCamEye.rot.y + 1.570796327));
                        gCamEye.vel.x += sp20.x;
                        gCamEye.vel.y += sp20.y;
                        gCamEye.vel.z += sp20.z;
                    } else {
                        sp20.x = sp20.y = sp20.z = 0.0f;
                        if (-a > 0.2) {
                            sp20.z = 2.0f;
                        } else {
                            sp20.z = -a * 10.0;
                        }
#ifdef GLOVER_PORT
                        sp20.z *= portCameraAutoTurnFactor();
#endif
                        vec3RotateY(&sp20, &sp20, angleWrap(gCamEye.rot.y - 1.570796327));
                        gCamEye.vel.x += sp20.x;
                        gCamEye.vel.y += sp20.y;
                        gCamEye.vel.z += sp20.z;
                    }
                }
            }
        }
    }
    if (gCamera.shotTimer == 0 && gCamera.wallStop == 0 && gCamera.mode == 0) {
        sp10.y -= gCamera.dist / 3.0f + gCamera.height;
        gCamEye.vel.y -= sp10.y / 8.0f;
    }
    if (gCamera.riseFrames != 0) {
        if (gPlayerActor.shadow->groundDist == -1.0f) {
            gCamera.wantDist = MAX(10.0, gCamera.wantDist / 2.0);
            if (gCamera.baseHeight < 100.0f) {
                gCamera.baseHeight = 100.0f;
            } else {
                gCamera.baseHeight = MIN(gCamera.baseHeight * 1.3, 500.0);
            }
            if (gCamEye.vel.y < 0.0f) {
                gCamEye.vel.y = 0.0f;
            }
        } else {
            if (gCamera.baseHeight < 10.0f) {
                gCamera.baseHeight = 10.0f;
            } else {
                gCamera.baseHeight = MIN(gCamera.baseHeight * 1.05, 500.0);
            }
        }
        gCamera.riseFrames++;
    } else {
        gCamera.baseHeight = (f32)gCamHeight;
        gCamera.wantDist = (f32)gCamDist * gCamZoomScale[gCamZoom];
    }
    if (gCamera.turnTimer == 0) {
        gCamera.prevBearingHold = gCamera.bearingHold;
        gCamera.bearingHold = 0;
        gCamera.bearingTurn = 0;
        gCamera.mode = 0;
        gCamera.slopeRise = 1;
    }
    gCamera.slopeRise = 1;
}

/* Pushes the scene's eye off the walls it touches: the up to four contact
 * planes, each weighted by how deep the eye is in it, are summed; head on
 * and close (returns 1) the eye stops and wallDepth becomes how much nearer
 * it has to keep to the player; otherwise the sum joins the velocity. (The
 * spelling of 2pi/3 and `d`: notes/matching/camera.md.) */
static s32 camPushOffWalls(void) {
    Vec3f sp10;
    Vec3f sp20;
    s32 ret;
    s32 near;
    s32 i;
    Plane *p;
    f32 r;
    f32 a;
    f32 b;
    f32 c;
    f32 m;
    f32 d;

    ret = 0;
    near = 0;
    gCamera.wallNear += (gCamera.wallNearTarget - gCamera.wallNear) / 8.0f;
    sp20.x = sp20.y = sp20.z = 0.0f;
    r = gCamEye.col->spheres[0].radius / 2.0f;
    m = gCamEye.col->spheres[0].radius - r;
    for (i = 0; i < 4; i++) {
        p = gCamEye.col->planes[i];
        if (p == NULL) {
            break;
        }
        sp10 = p->n;
        sp10.x *= 2.0f - gCamera.wallDepth[i] / m;
        sp10.y *= 2.0f - gCamera.wallDepth[i] / m;
        sp10.z *= 2.0f - gCamera.wallDepth[i] / m;
        sp20.x += sp10.x;
        sp20.y += sp10.y;
        sp20.z += sp10.z;
        if (gCamera.wallDepth[i] < r / 2.0f) {
            near = 1;
        }
    }
    gCamera.wallNearTarget = 0.0f;
    if (i != 0) {
        a = angleWrap(atan2Table(gCamEye.vel.z, gCamEye.vel.x));
        b = angleWrap(atan2Table(sp20.z, sp20.x));
        c = angleWrap(atan2Table(gCamEye.pos.z - gCamera.lookAt.pos.z, gCamEye.pos.x - gCamera.lookAt.pos.x));
        if (angleDist(a, b) > 2.0 * 3.141592654 / 3.0 && angleDist(c, b) > 1.570796327) {
            if (near) {
                sp10.x = gCamEye.pos.x - gPlayerActor.pos.x;
                sp10.z = gCamEye.pos.z - gPlayerActor.pos.z;
                gCamEye.vel.x = gCamEye.vel.y = gCamEye.vel.z = 0.0f;
                d = sqrtf(sp10.x * sp10.x + sp10.z * sp10.z);
                gCamera.wallNearTarget = MIN(gCamera.dist - d, 120.0f);
                if (gCamera.wallNearTarget < 0.0f) {
                    gCamera.wallNearTarget = 0.0f;
                }
                ret = 1;
            }
        } else if (angleDist(a, b) < 1.570796327 && angleDist(c, b) > 1.570796327) {
            sp20.x *= 1.0f / i;
            sp20.y *= 1.0f / i;
            sp20.z *= 1.0f / i;
            gCamera.wallNearTarget = 0.0f;
            gCamEye.vel.x += sp20.x;
            gCamEye.vel.y += sp20.y;
            gCamEye.vel.z += sp20.z;
        } else {
            sp20.x *= 1.0f / i;
            sp20.y *= 1.0f / i;
            sp20.z *= 1.0f / i;
            sp20.x *= 6.0f;
            sp20.y *= 6.0f;
            sp20.z *= 6.0f;
            gCamera.wallNearTarget = 0.0f;
            gCamEye.vel.x += sp20.x;
            gCamEye.vel.y += sp20.y;
            gCamEye.vel.z += sp20.z;
        }
    }
    return ret;
}

/* Lets the player swing the scene's eye round the look-at point with the two
 * shoulder buttons: a sideways push of 16 units, plus, while bearingHold is set, a
 * push that takes the eye's bearing from the look-at point back to heldBearing.
 * The push is turned along the walls the eye touches (the sum of its contact
 * planes' normals) or dropped if it runs straight into them, in which case
 * the button is held off for 20 calls (gCamSwingHoldLeft/9 count them down).
 *
 *
 * sp50 is read on one path where nothing assigned it, and sp30 is declared
 * and never used: both the ROM's, landed on the owner's standing decisions
 * of 2026-11-29 (notes/matching/camera.md). */
void camSwing(void) {
    Vec3f sp10;
    Vec3f sp20;
    Vec3f sp30;     /* never used: see above */
    Vec3f sp40;
    Vec3f sp50;     /* read without being assigned on one path: see above */
    Vec3f sp60;
    void *sp70;
    void *sp74;
    s32 n;
    s32 i;
    f32 a;
    f32 d;
    f32 h;

    n = 0;
    if (gCamera.shotTimer != 0 && (gCamera.shotFreeze & 1)) {
        gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
        gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
    }
    if (gCamera.bearingTurn == 1) {
        return;
    }
    if (gCamera.mode == 1) {
        return;
    }
    if (gControlMode == CONTROL_MODE_LOOK) {
        return;
    }
    if (gCamera.shotTimer != 0) {
        return;
    }
    sp40.x = sp40.y = sp40.z = 0.0f;
    sp60.x = sp60.y = sp60.z = 0.0f;
    if (gCamSwingHoldLeft != 0) {
        gCamSwingHoldLeft--;
        gPads[gPadPort].ignore[PAD_CLEFT] = 1;
    }
    if (gCamSwingHoldRight != 0) {
        gCamSwingHoldRight--;
        gPads[gPadPort].ignore[PAD_CRIGHT] = 1;
    }
    if (gCamera.bearingHold == 1) {
        if (gPads[gPadPort].down[PAD_CRIGHT] != 0 || gPads[gPadPort].down[PAD_CLEFT] != 0) {
            sp60.x = gCamera.follow->x - gCamEye.pos.x;
            sp60.y = gCamera.follow->y - gCamEye.pos.y;
            sp60.z = gCamera.follow->z - gCamEye.pos.z;
            gCamera.heldBearing = angleWrap(atan2Table(sp60.x, sp60.z));
        }
        if (gCamera.bearingTurn == 0) {
            sp60.x = gCamera.follow->x - gCamEye.pos.x;
            sp60.y = gCamera.follow->y - gCamEye.pos.y;
            sp60.z = gCamera.follow->z - gCamEye.pos.z;
            d = angleDiff(angleWrap(atan2Table(sp60.x, sp60.z)), gCamera.heldBearing);
            sp60.x = sp60.y = sp60.z = 0.0f;
            if (d > 0.0f) {
                sp60.z = d * 10.0f * 4.0f;
                vec3RotateY(&sp60, &sp60, angleWrap(gCamEye.rot.y + 1.570796327));
            } else {
                sp60.z = -d * 10.0f * 4.0f;
                vec3RotateY(&sp60, &sp60, angleWrap(gCamEye.rot.y - 1.570796327));
            }
            sp50 = sp60;        /* 0x80164C04..18, the only stores to sp50 */
        }
    }
    if (gCamera.riseFrames == 0) {
        if (gPads[gPadPort].down[PAD_CRIGHT] != 0) {
            sp10.x = sinf(gCamEye.rot.y - 1.570796327) * 4.0 * 4.0;
            sp10.y = 0.0f;
            sp10.z = cosf(gCamEye.rot.y - 1.570796327) * 4.0 * 4.0;
            sp40 = sp10;
        } else if (gPads[gPadPort].down[PAD_CLEFT] != 0) {
            sp10.x = sinf(gCamEye.rot.y + 1.570796327) * 4.0 * 4.0;
            sp10.y = 0.0f;
            sp10.z = cosf(gCamEye.rot.y + 1.570796327) * 4.0 * 4.0;
            sp40 = sp10;
        }
    }
    if (gCamera.bearingHold == 1) {
        /* 0x80164D5C tests bearingHold alone; bearingTurn is not looked at again */
        sp40.x += sp50.x;
        sp40.y += sp50.y;
        sp40.z += sp50.z;
    }
    sp20.x = sp20.y = sp20.z = 0.0f;
    for (i = 0; i < 4; i++) {
        if (gCamEye.col->planes[i] == NULL) {
            break;
        }
        sp20.x += gCamEye.col->planes[i]->n.x;
        sp20.y += gCamEye.col->planes[i]->n.y;
        sp20.z += gCamEye.col->planes[i]->n.z;
        n++;
    }
    if (n != 0) {
        vec3Normalize(&sp20);
        vec3Negate(&sp20);
        sp10 = sp40;
        vec3Normalize(&sp10);
        a = angleWrap(acosTable(sp10.x * sp20.x + sp10.y * sp20.y + sp10.z * sp20.z));
        if (a > 1.0f) {
            a = sqrtf(sp40.x * sp40.x + sp40.y * sp40.y + sp40.z * sp40.z);
            sp20.x *= a * 1.3;
            sp20.y *= a * 1.3;
            sp20.z *= a * 1.3;
            sp40.x -= sp20.x;
            sp40.y -= sp20.y;
            sp40.z -= sp20.z;
            vec3Normalize(&sp40);
            sp40.x *= a;
            sp40.y *= a;
            sp40.z *= a;
        } else {
            gCamEye.vel.x = gCamEye.vel.y = gCamEye.vel.z = 0.0f;
            if (a > 0.0f) {
                if (gPads[gPadPort].down[PAD_CLEFT] != 0) {
                    gCamSwingHoldLeft = 20;
                    gPads[gPadPort].ignore[PAD_CLEFT] = 1;
                }
                if (gPads[gPadPort].down[PAD_CRIGHT] != 0) {
                    gCamSwingHoldRight = 20;
                    gPads[gPadPort].ignore[PAD_CRIGHT] = 1;
                }
                return;
            }
        }
    }
    gCamEye.vel.x += sp40.x;
    gCamEye.vel.y += sp40.y;
    gCamEye.vel.z += sp40.z;
    if (n != 0) {
        h = findFloor(&gCamEye.pos, &sp70, &sp74, gCamEye.col);
        if (h < 30.0f && h >= 0.0f) {
            gCamEye.pos.y += 30.0f - h;
            gCamEye.vel.y /= 2.0f;
        }
    }
}

/* Glide the camera (mode 1) to the player's side of *from: the point at
 * from's x and z and the player's height, pushed wantDist along the line
 * to the player and raised by gCamHeight. (`to` is filled x, z, y: the
 * ROM's order.) */
void camGlideFrom(Vec3f *from) {
    Vec3f to;
    Vec3f away;

    gCamera.mode = 1;
    to.x = from->x;
    to.z = from->z;
    to.y = gPlayerActor.pos.y;
    away.x = gPlayerActor.pos.x - to.x;
    away.y = gPlayerActor.pos.y - to.y;
    away.z = gPlayerActor.pos.z - to.z;
    vec3Normalize(&away);
    away.x *= gCamera.wantDist;
    away.z *= gCamera.wantDist;
    vecXZAdd(&to, &gPlayerActor.pos, &away);
    to.y += (f32)gCamHeight;
    gCamera.glideTo = to;
}

/* Turns the scene's eye to face the camera's look-at point: yaw from the
 * horizontal offset, pitch from its length against the height; the angles
 * it replaces are kept in prevYaw and prevPitch. (`a` is the ROM's:
 * notes/matching/camera.md.) */
void camFaceLookAt(void) {
    Vec3f d;
    f32 angle;

    d.x = gCamEye.pos.x - gCamera.lookAt.pos.x;
    d.y = gCamEye.pos.y - gCamera.lookAt.pos.y;
    d.z = gCamEye.pos.z - gCamera.lookAt.pos.z;
    angle = atan2Table(d.x, d.z);
    gCamera.prevYaw = gCamEye.rot.y;
    gCamEye.rot.y = angleWrap(angle + 3.141592654);
    angle = atan2Table(sqrtf(d.x * d.x + d.z * d.z), d.y);
    gCamera.prevPitch = gCamEye.rot.x;
    gCamEye.rot.x = angleWrap(angle - 1.570796327);
}

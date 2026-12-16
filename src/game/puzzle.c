/*
 * puzzle.c: the level script's puzzles. A Puzzle ("Puzzle") holds a list of
 * Conditions and a list of Actions; when its conditions hold (all, or
 * `needed` of them) and it has repeats left, each action's delay is loaded,
 * and an action is carried out when its delay runs out. Conditions test
 * platforms, script variables (gPuzzleVars), enemies, volumes, pickups and
 * power-ups; actions drive platforms, the camera, variables, fog, score,
 * enemies, vents, buzzers, winds, garibs and pickups.
 *
 * Records: Puzzle, CondList, Condition, ActionList, Action, CamAction
 * (include/puzzle.h; the kinds are enum CondKind and enum ActionKind).
 * Entry points: puzzleListInit, puzzleNew, condListAdd, actionListAdd (the
 * loader), puzzlesUpdate (each frame).
 */

#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "cameo.h"
#include "camera.h"
#include "collect.h"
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
#include "nmetype.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "puzzle.h"
#include "records.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#include "wind.h"
#include "worldobj.h"

/* The camera position ACTION_CAM_MARK remembers and its frame, the puzzles,
 * and the script's hundred variables (include/puzzle.h). */
Vec3f gPuzzleCamPos;
s32 gPuzzleCamFrame;
PuzzleList gPuzzleList;
s32 gPuzzleVars[100];

/* The volumes behind Condition.volume: a box (the _IN_BOX kinds), the same
 * record read as a centre and a radius (_IN_SPHERE), an upright cylinder. */
typedef struct CondSphere {
    /* 0x00 */ Box box;
    /* 0x18 */ f32 radius;
} CondSphere;

typedef struct CondCyl {
    /* 0x00 */ f32 x;
    /* 0x04 */ f32 z;
    /* 0x08 */ f32 radius;
    /* 0x0C */ f32 top;
    /* 0x10 */ f32 bottom;
} CondCyl;

f32 sqrtf(f32 x);

/* A Vec3f read as three floats by index, as an array member: the ROM
 * needs the array form (notes/matching/puzzle.md). */
typedef union Vec3fA {
    Vec3f xyz;
    f32   v[3];
} Vec3fA;
#define VEC_AT(vec, i) (((Vec3fA *)&(vec))->v[i])

#define ABS(x) ((x) > 0.0f ? (x) : -(x))

static void puzzleAdd(Puzzle *n);
static void actionsStep(ActionList *l);
static void actionsStart(ActionList *l);

void ambSndUnlink(AmbSnd *n);
void ambSndAddAt(s32 arg0, s32 arg1, Vec3f *arg2, s16 arg3, s16 arg4, s16 arg5, s16 arg6, s16 arg7, s16 arg8,
                   f32 arg9);

static void actionDo(Action *a);
static s32 condListTest(CondList *l);
static s32 conditionTest(Condition *c);

/* Inserts at the head of the caller's list. */
void condListAdd(DLink *n, CondList *l) {
    if (n->next == NULL) {
        l->count++;
        n->prev = &l->sentinel;
        n->next = l->sentinel.next;
        l->sentinel.next->prev = n;
        l->sentinel.next = n;
    }
}

/* The mirror of condListAdd: appends at the tail, and on a list whose count
 * is at +0x28 rather than +0x10. */
void actionListAdd(DLink *n, ActionList *l) {
    if (n->next == NULL) {
        l->count++;
        n->next = &l->sentinel;
        n->prev = l->sentinel.prev;
        l->sentinel.prev->next = n;
        l->sentinel.prev = n;
    }
}

static void condListInit(CondList *l) {
    l->count = 0;
    l->sentinel.prev = &l->sentinel;
    l->sentinel.next = &l->sentinel;
    l->repeats = -1;
}

static void actionListInit(ActionList *l) {
    l->count = 0;
    l->sentinel.prev = &l->sentinel;
    l->sentinel.next = &l->sentinel;
}

/* Clears the variables and the registry. The do/while and the chained
 * assignment are the ROM's (notes/matching/puzzle.md). */
void puzzleListInit(void) {
    s32 i = 99;

    do {
        gPuzzleVars[i--] = 0;
    } while (i >= 0);
    gPuzzleList.count = 0;
    gPuzzleList.sentinel.next = gPuzzleList.sentinel.prev = &gPuzzleList.sentinel;
}

/* The "$Revision:" pair every game object puts at the head of its .rodata
 * run (rcsid run 40); it has to stay ahead of anything here that emits
 * rodata. The floating constants are plain literals, pooled per function. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

Puzzle *puzzleNew(void) {
#ifdef GLOVER_PORT
    Puzzle *n = jalloc(sizeof(Puzzle), 1, "Puzzle");
#else
    Puzzle *n = jalloc(0x50, 1, "Puzzle");
#endif

    puzzleAdd(n);
    n->conds.count = 0;
    n->conds.sentinel.prev = &n->conds.sentinel;
    n->conds.sentinel.next = &n->conds.sentinel;
    n->conds.repeats = -1;
    n->actions.count = 0;
    n->actions.sentinel.prev = &n->actions.sentinel;
    n->actions.sentinel.next = &n->actions.sentinel;
    return n;
}

/* Inserts at the head of the file-scope registry puzzleListInit initialises. */
static void puzzleAdd(Puzzle *n) {
    if (n->next == NULL) {
        gPuzzleList.count++;
        n->prev = &gPuzzleList.sentinel;
        n->next = gPuzzleList.sentinel.next;
        gPuzzleList.sentinel.next->prev = n;
        gPuzzleList.sentinel.next = n;
    }
}

void puzzlesUpdate(void) {
    Puzzle *n;

    gCamZoomLocked = 0;
    for (n = gPuzzleList.sentinel.next; n != &gPuzzleList.sentinel; n = n->next) {
        if (n->conds.repeats != 0 && condListTest(&n->conds)) {
            n->conds.repeats--;
            actionsStart(&n->actions);
        }
        if (n->actions.running) {
            actionsStep(&n->actions);
        }
    }
}

static void actionsStep(ActionList *l) {
    Action *n;
    s32 done = 0;

    for (n = (Action *)l->sentinel.next; n != (Action *)&l->sentinel; n = (Action *)n->links.next) {
        if (n->timer != -1) {
            if (n->timer == 0) {
                actionDo(n);
            }
            n->timer--;
        } else {
            done++;
        }
    }
    if (done == l->count) {
        l->running = 0;
    }
}

static void actionsStart(ActionList *l) {
    Action *n;

    l->running = 1;
    for (n = (Action *)l->sentinel.next; n != (Action *)&l->sentinel; n = (Action *)n->links.next) {
        if (n->timer == -1) {
            if (n->flags & ACTION_FLAG_RANDOM_DELAY) {
                n->timer = n->delay + randInt(6) * 5;
            } else {
                n->timer = n->delay;
            }
        }
    }
}

/* Carries out one action: Action.kind is what to do, target what to do it
 * to (a platform id, a variable, a group), value the amount, flags its
 * ACTION_FLAG_* bits; the camera kinds carry a CamAction. Kinds with no case
 * of their own act on every platform with the target id.
 * Matching notes (case order, the two platform variables, store orders):
 * notes/matching/puzzle.md. */
static void actionDo(Action *a) {
    Vec3f v;
    Vec3f d;
    AmbSnd *q;
    Plat *it;
    Plat *p;
    VentNode *n;
    BuzzerNode *o;
    AmbSnd *r;
    Wind *b;
    Collect *g;
    s32 i;

    if (actionHasCamAction(a->kind)) {
        if (gCamera.turnTimer != 0) {
            return;
        }
        gCamera.unk1A0 = 0;
    }
    if (a->kind == ACTION_PATH_SPEED && a->target < 0) {
        p = platFind(-a->target);
        p->act.pos.y += p->act.vel.y = a->value;
        return;
    }
    if (a->kind == ACTION_SWITCH) {
        if (a->flags & ACTION_FLAG_VENTS) {
            n = &gVentList.sentinel;
            do {
                n = ventFindNext(n, a->target);
                if (n != NULL) {
                    n->on = a->value;
                    if (n->on == 0 && n->sfx.handle != 0) {
                        sfxSlotStop(&n->sfx);
                    }
                }
            } while (n != NULL);
        }
        if (a->flags & ACTION_FLAG_BUZZERS) {
            o = &gBuzzerList.sentinel;
            do {
                o = buzzerFindNext(o, a->target);
                if (o != NULL) {
                    o->on = a->value;
                    if (o->on == 0) {
                        if (o->sfx.handle != 0) {
                            sfxSlotStop(&o->sfx);
                        }
                    } else if (o->lit != 0) {
                        sfxSlotStart(&o->sfx, 60, 100, &o->mid, 0x80);
                    }
                }
            } while (o != NULL);
        }
    }
    switch (a->kind) {
    case ACTION_SCORE:
        scoreAdd(a->value);
        break;
    case ACTION_FOG:
        gFog.r = a->args.w[0];
        gFog.g = a->args.w[1];
        gFog.b = a->args.w[2];
        gFog.min = a->args.w[3];
        gViewFar = a->args.w[4];
        D_8028D7E0 = gFog;
        break;
    case ACTION_BACKDROP:
        texFind(&gBackdrops.sentinel.next->tex, *(s32 *)a->cam, 1);
        gBackdrops.sentinel.next->tex->height--;
        break;
    case ACTION_SOUND:
        if (a->args.w[1] > 0) {
            ambSndAddAt(a->args.w[0], a->args.w[1], &a->cam->unk00, a->args.w[2], a->args.w[3], a->args.w[4],
                          a->args.w[5], a->value, a->target, 0.0f);
        } else if (a->args.w[1] < 0) {
            if (a->value != 0.0f) {
                p = platFind(a->value);
                vec3RotateQuat(&v, &a->cam->unk00, &p->act.orient);
                v.x += p->act.pos.x;
                v.y += p->act.pos.y;
                v.z += p->act.pos.z;
                sfxPlayAt(a->args.w[0], &v, -a->args.w[1], a->args.w[2]);
            } else {
                sfxPlayAt(a->args.w[0], &a->cam->unk00, -a->args.w[1], a->args.w[2]);
            }
        } else {
            r = &gAmbSnds.sentinel;
            do {
                r = ambSndFindNext(r, a->target);
                q = r;
                if (q != NULL) {
                    if (q->slot.handle != 0) {
                        sfxSlotStop(&q->slot);
                    }
                    ambSndUnlink(q);
                    jfree((void **)&q);
                }
            } while (r != NULL);
        }
        break;
    case 38:
        gBallInactive = 0;
        gBall.flags |= ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD;
        break;
    case ACTION_CAM_DIST:
        gCamDist = a->value;
        if (gCameos.count != 0 && gCameos.head.next->frame != 0) {
            gCamera.dist = a->value;
        }
        break;
    case ACTION_CAM_HEIGHT:
        gCamHeight = a->value;
        break;
    case ACTION_PICKUP:
        g = collectNew(a->target, &a->args.vec, 0, a->flags);
        g->tag = a->value;
        g->act.scale.x = g->act.scale.y = g->act.scale.z = 0.0f;
        pclBurst(&g->act.pos, 6, PCL_STAR);
        screenFadeSet(0, 0, 0xFF, 0xF5, -0x1E);
        break;
    case ACTION_CAMEO:
        cameoStart(a->target);
        break;
    case ACTION_GRAVITY:
        gGravity = a->value;
        break;
    case ACTION_QUAKE:
        quakeStart(a->args.w[0], a->args.w[1], a->args.w[2], a->args.w[3], 3);
        break;
    case ACTION_WATER_LEVEL:
        waterFind(a->target)->levelTo = a->value;
        break;
    case ACTION_VAR_SET:
        if (a->flags & ACTION_FLAG_VALUE_IS_VAR) {
            gPuzzleVars[a->target] = gPuzzleVars[(s32)a->value];
        } else {
            gPuzzleVars[a->target] = a->value;
        }
        break;
    case ACTION_VAR_ADD:
        if (a->flags & ACTION_FLAG_VALUE_IS_VAR) {
            gPuzzleVars[a->target] += gPuzzleVars[(s32)a->value];
        } else {
            gPuzzleVars[a->target] += a->value;
        }
        break;
    case ACTION_VAR_SUB:
        if (a->flags & ACTION_FLAG_VALUE_IS_VAR) {
            gPuzzleVars[a->target] -= gPuzzleVars[(s32)a->value];
        } else {
            gPuzzleVars[a->target] -= a->value;
        }
        break;
    case ACTION_CAM_MARK:
        if (gPlayerActor.stats->warp == NULL && gControlMode != CONTROL_MODE_LOOK && gPlayer.restPlat->rest->countdown == 0) {
            gPuzzleCamPos = a->args.vec;
            gCamZoomLocked = 1;
            gPuzzleCamFrame = gModeFrames;
        }
        break;
    case ACTION_CAM_SHOT:
        if (gCamera.shotTimer == 0 && gPlayerActor.stats->warp == NULL && gControlMode != CONTROL_MODE_LOOK &&
            gPlayer.restPlat->rest->countdown == 0) {
            if (gModeFrames == gPuzzleCamFrame) {
                camFixedShot(gPuzzleCamPos.x, gPuzzleCamPos.y, gPuzzleCamPos.z, &a->args.vec, &gVec3Zero, a->value,
                              a->flags);
            } else {
                camFixedShot(gCamEye.pos.x, gCamEye.pos.y, gCamEye.pos.z, &a->args.vec, &gVec3Zero,
                              a->value, a->flags);
            }
            gCamZoomLocked = 1;
        }
        break;
    case ACTION_NME_STEP:
        for (i = 0; i < gNmeCount; i++) {
            if (gNmes[i].ai.id == a->target) {
                nmeSetStep(&gNmes[i], a->value, 1);
            }
        }
        break;
    case ACTION_NME_APPEAR:
        for (i = 0; i < gNmeCount; i++) {
            if (gNmes[i].ai.id == a->target && gNmes[i].actor.liveState == 0) {
                gNmes[i].actor.liveState = 1;
                nmeLoadType(&gNmes[i], gNmes[i].actor.kind);
                gNmes[i].actor.pos = a->args.vec;
                gNmes[i].actor.scale.x = gNmes[i].actor.scale.y = gNmes[i].actor.scale.z =
                    gNmeTypes[gNmes[i].actor.kind].scale;
                actorLink(&gNmes[i].actor);
                pclBurst(&gNmes[i].actor.pos, 6, PCL_STAR);
                if (gGameState[0].level == LEVEL_CARNIVAL_1) {
                    screenFadeSet(0xFF, 0, 0, 0xF5, -0x1E);
                }
            }
        }
        break;
    case ACTION_WIND:
        b = &gWindList.sentinel;
        while ((b = windFindNext(b, a->target)) != NULL) {
            b->on = a->value;
        }
        break;
    case ACTION_GARIB_RELEASE:
        if (a->flags >= 0) {
            garibGpRelease(a->target, a->value);
            a->flags--;
        }
        break;
    case ACTION_CAM_BASE_HEIGHT:
        gCamera.baseHeight = a->cam->unk00.x;
        break;
    case ACTION_CAM_WANT_DIST:
        gCamZoomLocked = 1;
        gCamera.wantDist = a->cam->unk00.x;
        break;
    case 32:
        gCamera.mode = 1;
        gCamZoomLocked = 1;
        if (a->cam->unk00.z != 0.0f) {
            v.x = a->cam->unk00.x;
            v.z = a->cam->unk00.y;
            v.y = gPlayerActor.pos.y;
            d.x = gPlayerActor.pos.x - v.x;
            d.y = gPlayerActor.pos.y - v.y;
            d.z = gPlayerActor.pos.z - v.z;
            vec3Normalize(&d);
            d.x *= a->cam->unk00.z;
            d.z *= a->cam->unk00.z;
            vecXZSub(&v, &v, &d);
        } else {
            v.x = a->cam->unk00.x;
            v.z = a->cam->unk00.y;
            v.y = gPlayerActor.pos.y;
            d.x = gPlayerActor.pos.x - v.x;
            d.y = gPlayerActor.pos.y - v.y;
            d.z = gPlayerActor.pos.z - v.z;
            vec3Normalize(&d);
            d.x *= gCamera.wantDist;
            d.z *= gCamera.wantDist;
            vecXZAdd(&v, &gPlayerActor.pos, &d);
        }
        v.y += gCamera.baseHeight;
        gCamera.glideTo = v;
        break;
    case 27:
        if (gCamera.prevBearingHold != 1) {
            v.x = gCamera.follow->x - gCamEye.pos.x;
            v.y = gCamera.follow->y - gCamEye.pos.y;
            v.z = gCamera.follow->z - gCamEye.pos.z;
            gCamera.heldBearing = angleWrap(atan2Table(v.x, v.z));
            gCamera.bearingTurn = 0;
        }
        gCamera.bearingHold = 1;
        break;
    case 29:
        if (a->cam->unk0C < 0.0f) {
            gCamera.bearingSpeed = -a->cam->unk0C;
            gCamera.sideLeadOn = 0;
        } else {
            gCamera.bearingSpeed = a->cam->unk0C;
        }
        gCamera.bearingTurn = 1;
        gCamera.bearing = a->cam->unk00.x;
        break;
    case ACTION_CAM_GLIDE:
        gCamera.mode = 1;
        gCamera.glideTo = a->cam->unk00;
        gCamZoomLocked = 1;
        break;
    case 31:
        gCamera.slopeRise = 0;
        gCamera.glideTo = a->cam->unk00;
        break;
    default:
        it = &gPlatList.sentinel;
        do {
            it = platFindNext(it, a->target);
            if (it != NULL) {
                p = it;
                if (a->kind == ACTION_PATH_SPEED || a->kind == ACTION_PATH_GOTO) {
                    it->pathStop = 0;
                    if (a->flags & ACTION_FLAG_STOP_AT_NEXT) {
                        it->pathStop = PLAT_STOP_AT_NEXT;
                    } else if (a->flags & ACTION_FLAG_STOP_AT_FIRST) {
                        it->pathStop = PLAT_STOP_AT_FIRST;
                    }
                } else if (a->kind == ACTION_ORBIT_SPEED) {
                    it->orbitStop = 0;
                    if (a->flags & ACTION_FLAG_STOP_AT_NEXT) {
                        it->orbitStop = PLAT_STOP_AT_NEXT;
                    } else if (a->flags & ACTION_FLAG_STOP_AT_FIRST) {
                        it->orbitStop = PLAT_STOP_AT_FIRST;
                    }
                } else if (a->kind == ACTION_SPIN_SPEED || a->kind == ACTION_SPIN_GOTO) {
                    it->spinStop = 0;
                    if (a->flags & ACTION_FLAG_STOP_AT_NEXT) {
                        it->spinStop = PLAT_STOP_AT_NEXT;
                    } else if (a->flags & ACTION_FLAG_STOP_AT_FIRST) {
                        it->spinStop = PLAT_STOP_AT_FIRST;
                    }
                }
                switch (a->kind) {
                case ACTION_CARRY:
                    p->carry = a->args.vec;
                    if (sqrtf(p->carry.x * p->carry.x + p->carry.y * p->carry.y + p->carry.z * p->carry.z) != 0.0f) {
                        p->flags |= PLAT_FLAG_CARRIES;
                    } else {
                        p->flags &= ~PLAT_FLAG_CARRIES;
                    }
                    break;
                case ACTION_VELOCITY:
                    p->act.vel = a->args.vec;
                    break;
                case ACTION_PATH_DIR:
                    p->path->dir = a->value;
                    break;
                case ACTION_PATH_SPEED:
                    if (a->value != 0.0f || (a->flags & ACTION_FLAG_NOW)) {
                        if ((a->flags & ACTION_FLAG_NOW) && a->value != 0.0f && p->path->wait != 0) {
                            p->path->wait = 1;
                        }
                        if (a->value != -1.0f) {
                            p->maxSpeed = a->value;
                        }
                        if ((a->flags & ACTION_FLAG_NOW) && p->act.speed > p->maxSpeed) {
                            p->act.vel.x *= p->maxSpeed / p->act.speed;
                            p->act.vel.y *= p->maxSpeed / p->act.speed;
                            p->act.vel.z *= p->maxSpeed / p->act.speed;
                            p->act.speed = p->maxSpeed;
                        }
                    }
                    break;
                case ACTION_SPIN_SPEED:
                    if (a->value != 0.0f || (a->flags & ACTION_FLAG_NOW)) {
                        p->spin->speed = a->value;
                        if (a->flags & ACTION_FLAG_NOW) {
                            if (a->value != 0.0f && p->spin->wait != 0) {
                                p->spin->wait = 1;
                            }
                            for (i = 0; i < 3; i++) {
                                if (p->spin->axes.b[i] != 0) {
                                    (&p->spin->turn.x)[i] = a->value;
                                }
                            }
                        }
                    }
                    break;
                case ACTION_SPIN_PAUSE:
                    p->spin->pause = a->value;
                    if (a->value == 0.0f) {
                        p->spin->wait = a->value;
                    }
                    break;
                case ACTION_ORBIT_SPEED:
                    if (a->value != 0.0f || (a->flags & ACTION_FLAG_NOW)) {
                        p->orbit->speed = a->value;
                        if (p->orbit->speed == 0.0f) {
                            p->act.vel = gVec3Zero;
                        }
                    }
                    break;
                case ACTION_PATH_GOTO:
                    p->path->target = (p->path->numPoints + (s32)a->value - 1) % p->path->numPoints;
                    p->path->wait = 1;
                    break;
                case ACTION_SPIN_AXIS:
                    p->spin->axes.b[0] = p->spin->axes.b[1] = p->spin->axes.b[2] = 0;
                    p->spin->axes.b[(s32)a->value] = 1;
                    break;
                case ACTION_SPIN_GOTO:
                    p->spin->nextStop = a->value;
                    break;
                case ACTION_SWITCH:
                    if (a->flags & ACTION_FLAG_FAN) {
                        if (a->value == 2.0f) {
                            p->fan->on = 1 - p->fan->on;
                        } else {
                            p->fan->on = a->value;
                        }
                        if (p->fan->on != 0 && p->fan->strength < 0.0f) {
                            p->act.flags |= 0x400;
                        }
                    }
                    if (a->flags & ACTION_FLAG_TELEPORT) {
                        p->tele->live = a->value;
                    }
                    if (a->flags & ACTION_FLAG_CATAPULT) {
                        p->cat->on = a->value;
                    }
                    if (a->flags & ACTION_FLAG_HARMFUL) {
                        if (a->value != 0.0f) {
                            p->flags |= PLAT_FLAG_HARMFUL;
                        } else {
                            p->flags &= ~PLAT_FLAG_HARMFUL;
                        }
                    }
                    break;
                case ACTION_SHOW:
                    if (a->value != 0.0f) {
                        p->act.alpha = 100;
                        p->flags &= ~PLAT_FLAG_INTANGIBLE;
                    } else {
                        if (p->sfx.handle != 0) {
                            sfxSlotStop(&p->sfx);
                        }
                        if (p->dest != NULL) {
                            p->flags |= PLAT_FLAG_DESTROY;
                        } else {
                            p->act.alpha = 0;
                            p->flags |= PLAT_FLAG_INTANGIBLE;
                        }
                    }
                    break;
                case ACTION_FALLS:
                    if (a->value != 0.0f) {
                        p->act.flags |= ACTOR_FLAG_GRAVITY;
                    } else {
                        p->act.flags &= ~ACTOR_FLAG_GRAVITY;
                    }
                    break;
                case ACTION_CAM_SHOT_PLAT:
                    if (gCamera.shotTimer == 0) {
                        if (a->args.vec.x == 0.0f && a->args.vec.y == 0.0f && a->args.vec.z == 0.0f) {
                            camFixedShot(gCamEye.pos.x, gCamEye.pos.y, gCamEye.pos.z, &p->act.pos,
                                          &p->act.vel, a->value, a->flags);
                        } else {
                            camFixedShot(a->args.vec.x, a->args.vec.y, a->args.vec.z, &p->act.pos,
                                          &p->act.vel, a->value, a->flags);
                        }
                    }
                    break;
                }
            }
        } while (it != NULL);
        break;
    }
}

static s32 condListTest(CondList *l) {
    DLink *n;
    s32 i;

    if (l->needed == COND_NEEDED_ALL) {
        for (n = l->sentinel.next; n != &l->sentinel; n = n->next) {
            if (!conditionTest((Condition *)n)) {
                return 0;
            }
        }
        return 1;
    }
    i = 0;
    for (n = l->sentinel.next; n != &l->sentinel; n = n->next) {
        if (conditionTest((Condition *)n) == 1) {
            i++;
            if (i == l->needed) {
                return 1;
            }
        }
    }
    return 0;
}

/* Evaluates one condition (enum CondKind). The world kinds return at once;
 * every other kind is about the platforms with the id Condition.subject, all
 * of which have to pass. Matching notes (the two platform variables, which
 * tests are joined, COND_COLLECTIBLE running on into COND_VAR_EQ):
 * notes/matching/puzzle.md. */
static s32 conditionTest(Condition *c) {
    Vec3f v;
    Plat *p;
    Plat *it;
    Collect *n;
    GaribGp *g;
    Garib *s;
    s32 i;

    switch (c->kind) {
    case COND_POWERUP:
        if (c->value != 0) {
            return gPlayerStats[5 + c->subject] > 0;
        }
        return gPlayerStats[5 + c->subject] == 0;
    case COND_COLLECTIBLE:
        switch (c->value) {
        case 0:
            for (n = gCollectList.sentinel.prev; n != &gCollectList.sentinel; n = n->prev) {
                if (n->tag == c->subject) {
                    return 1;
                }
            }
            return 0;
        case 1:
            for (n = gCollectList.sentinel.prev; n != &gCollectList.sentinel; n = n->prev) {
                if (n->tag == c->subject) {
                    return 0;
                }
            }
            return 1;
        case 2:
            for (g = gGaribGpList.sentinel.next; g != &gGaribGpList.sentinel; g = g->next) {
                if (g->id == c->subject) {
                    for (s = g->list.sentinel.next; s != &g->list.sentinel; s = s->next) {
                        if (s->state != GARIB_HIDDEN) {
                            return 1;
                        }
                    }
                }
            }
            return 0;
        case 3:
            for (g = gGaribGpList.sentinel.next; g != &gGaribGpList.sentinel; g = g->next) {
                if (g->id == c->subject) {
                    for (s = g->list.sentinel.next; s != &g->list.sentinel; s = s->next) {
                        if (s->state != GARIB_HIDDEN) {
                            return 0;
                        }
                    }
                }
            }
            return 1;
        }
    case COND_VAR_EQ:
        if (c->subject >= 100) {
            return gPuzzleVars[c->subject - 100] == gPuzzleVars[c->value];
        }
        return gPuzzleVars[c->subject] == c->value;
    case COND_VAR_NE:
        if (c->subject >= 100) {
            return gPuzzleVars[c->subject - 100] != gPuzzleVars[c->value];
        }
        return gPuzzleVars[c->subject] != c->value;
    case COND_VAR_GT:
        if (c->subject >= 100) {
            return gPuzzleVars[c->subject - 100] > gPuzzleVars[c->value];
        }
        return gPuzzleVars[c->subject] > c->value;
    case COND_VAR_LT:
        if (c->subject >= 100) {
            return gPuzzleVars[c->subject - 100] < gPuzzleVars[c->value];
        }
        return gPuzzleVars[c->subject] < c->value;
    case COND_NMES_DEAD:
        if (c->value != 0) {
            for (i = 0; i < gNmeCount; i++) {
                if (gNmes[i].ai.id == c->subject && gNmes[i].actor.liveState != 0) {
                    return 0;
                }
            }
            return 1;
        }
        for (i = 0; i < gNmeCount; i++) {
            if (gNmes[i].ai.id == c->subject && gNmes[i].actor.liveState != 0) {
                return 1;
            }
        }
        return 0;
    case COND_ALWAYS:
        return 1;
    case COND_PLAYER_IN_BOX:
        return boxContains(c->volume, &gPlayerActor.pos);
    case COND_PLAYER_IN_CYLINDER:
        v.x = ((CondCyl *)c->volume)->x;
        v.z = ((CondCyl *)c->volume)->z;
        if (vecXZDist(&v, &gPlayerActor.pos) < ((CondCyl *)c->volume)->radius &&
                gPlayerActor.pos.y <= ((CondCyl *)c->volume)->top &&
            ((CondCyl *)c->volume)->bottom <= gPlayerActor.pos.y) {
            return 1;
        }
        return 0;
    case COND_PLAYER_IN_SPHERE:
        return vec3DistSq(&gPlayerActor.pos, c->volume) < ((CondSphere *)c->volume)->radius * ((CondSphere *)c->volume)->radius;
    case COND_BALL_IN_BOX:
        return boxContains(c->volume, &gBall.pos);
    case COND_BALL_IN_SPHERE:
        return vec3DistSq(&gBall.pos, c->volume) < ((CondSphere *)c->volume)->radius * ((CondSphere *)c->volume)->radius;
    case COND_CAMERA_IN_BOX:
        return boxContains(c->volume, &gCamEye.pos);
    case COND_CAMERA_IN_SPHERE:
        return vec3DistSq(&gCamEye.pos, c->volume) < ((CondSphere *)c->volume)->radius * ((CondSphere *)c->volume)->radius;
    default:
        break;
    }
    it = &gPlatList.sentinel;
    do {
        it = platFindNext(it, c->subject);
        if (it != NULL) {
            p = it;
            switch (c->kind) {
            case COND_PATH_STOPPED_AT:
                if (p->path->reached != c->value) {
                    return 0;
                }
                if (p->act.speed != 0.0f) {
                    return 0;
                }
                break;
            case COND_PATH_ARRIVES:
                if (c->value == -1) {
                    if (p->act.speed == 0.0f) {
                        return 0;
                    }
                    v.x = p->act.pos.x - p->path->stops[p->path->reached]->pos.x;
                    v.y = p->act.pos.y - p->path->stops[p->path->reached]->pos.y;
                    v.z = p->act.pos.z - p->path->stops[p->path->reached]->pos.z;
                    if (p->act.speed <= sqrtf(v.x * v.x + v.y * v.y + v.z * v.z)) {
                        return 1;
                    }
                    return 0;
                }
                if (p->path->reached != c->value ||
                    p->path->wait != p->path->stops[p->path->reached]->wait) {
                    return 0;
                }
                break;
            case COND_SPIN_STOPPED_AT:
                if (c->value == -1) {
                    if (p->spin->speed != 0.0f) {
                        return 0;
                    }
                } else {
                    if (((p->spin->nextStop + p->spin->numStops - 1) % p->spin->numStops != c->value)) {
                        return 0;
                    }
                    if (p->spin->speed != 0.0f) {
                        return 0;
                    }
                }
                break;
            case COND_SPIN_ARRIVES:
                if (((p->spin->nextStop + p->spin->numStops - 1) % p->spin->numStops != c->value) ||
                    p->spin->wait != p->spin->pause) {
                    return 0;
                }
                break;
            case COND_ORBIT_WAITING_AT:
                if (((p->orbit->nextStop + p->orbit->numStops - 1) % p->orbit->numStops != c->value) ||
                    p->orbit->wait == 0) {
                    return 0;
                }
                break;
            case COND_ORBIT_ARRIVES:
                if (((p->orbit->nextStop + p->orbit->numStops - 1) % p->orbit->numStops != c->value) ||
                    p->orbit->wait != p->orbit->pause) {
                    return 0;
                }
                break;
            case COND_PLAYER_ON:
                if ((gPlayerActor.col->plats[0] == p && c->value != 0) ||
                    (gPlayerActor.col->plats[0] != p && c->value == 0)) {
                    return 1;
                }
                return 0;
            case COND_PLAYER_ON_CHANGE:
                if ((c->value == 0 && gPlayerActor.col->plats[1] == p && gPlayerActor.col->plats[0] != p) ||
                    (gPlayerActor.col->plats[0] == p && gPlayerActor.col->plats[1] != p &&
                     (c->value == 1 ||
                         (c->value == 2 && gPlayer.stateFrames < 3 && gPlayerActor.stats->state == PLAYER_STATE_POUND_LAND)))) {
                    return 1;
                }
                return 0;
            case COND_BALL_ON:
                if ((gBall.col->plats[0] == p && c->value != 0) ||
                    (gBall.col->plats[0] != p && c->value == 0)) {
                    return 1;
                }
                return 0;
            case COND_BALL_ON_CHANGE:
                if ((c->value != 0 && gBall.col->plats[0] == p && gBall.col->plats[1] != p) ||
                    (c->value == 0 && gBall.col->plats[1] == p && gBall.col->plats[0] != p)) {
                    return 1;
                }
                return 0;
            case COND_NME_ON:
                if (c->value != 0) {
                    for (i = 0; i < gNmeCount; i++) {
                        if (gNmes[i].actor.col->plats[0] == p) {
                            return 1;
                        }
                    }
                    return 0;
                }
                for (i = 0; i < gNmeCount; i++) {
                    if (gNmes[i].actor.col->plats[0] == p) {
                        break;
                    }
                }
                if (i != gNmeCount) {
                    return 0;
                }
                break;
            case COND_NME_ON_CHANGE:
                if (c->value != 0) {
                    for (i = 0; i < gNmeCount; i++) {
                        if (gNmes[i].actor.col->plats[0] == p &&
                                gNmes[i].actor.col->plats[1] != p) {
                            return 1;
                        }
                    }
                    return 0;
                }
                for (i = 0; i < gNmeCount; i++) {
                    if (gNmes[i].actor.col->plats[1] == p && gNmes[i].actor.col->plats[0] !=
                            p) {
                        return 1;
                    }
                }
                return 0;
            case COND_PLAYER_TOUCHES:
                if ((gPlayerActor.col->plats[2] == p && c->value != 0) ||
                    (gPlayerActor.col->plats[2] != p && c->value == 0)) {
                    return 1;
                }
                return 0;
            case COND_PLAYER_TOUCH_CHANGE:
                if ((c->value != 0 && gPlayerActor.col->plats[2] == p && gPlayerActor.col->plats[3] != p) ||
                    (c->value == 0 && gPlayerActor.col->plats[3] == p && gPlayerActor.col->plats[2] != p)) {
                    return 1;
                }
                return 0;
            case COND_BALL_TOUCHES:
                if ((gBall.col->plats[2] == p && c->value != 0) ||
                    (gBall.col->plats[2] != p && c->value == 0)) {
                    return 1;
                }
                return 0;
            case COND_BALL_TOUCH_CHANGE:
                if ((c->value != 0 && gBall.col->plats[2] == p && gBall.col->plats[3] != p) ||
                    (c->value == 0 && gBall.col->plats[3] == p && gBall.col->plats[2] != p)) {
                    return 1;
                }
                return 0;
            case COND_NME_TOUCHES:
                if (c->value != 0) {
                    for (i = 0; i < gNmeCount; i++) {
                        if (gNmes[i].actor.col->plats[2] == p) {
                            return 1;
                        }
                    }
                    return 0;
                }
                for (i = 0; i < gNmeCount; i++) {
                    if (gNmes[i].actor.col->plats[2] == p) {
                        break;
                    }
                }
                if (i != gNmeCount) {
                    return 0;
                }
                break;
            case COND_NME_TOUCH_CHANGE:
                if (c->value != 0) {
                    for (i = 0; i < gNmeCount; i++) {
                        if (gNmes[i].actor.col->plats[2] == p &&
                                gNmes[i].actor.col->plats[3] != p) {
                            return 1;
                        }
                    }
                    return 0;
                }
                for (i = 0; i < gNmeCount; i++) {
                    if (gNmes[i].actor.col->plats[3] == p && gNmes[i].actor.col->plats[2] !=
                            p) {
                        return 1;
                    }
                }
                return 0;
            case COND_AT_BOUND:
                if (c->value < 3) {
                    if (p->parent != NULL) {
                        if (VEC_AT(p->act.pos, c->value) - VEC_AT(p->parent->act.pos, c->value) !=
                                p->conf->bounds[c->value]) {
                            return 0;
                        }
                    } else {
                        if (VEC_AT(p->act.pos, c->value) != p->conf->bounds[c->value]) {
                            return 0;
                        }
                    }
                } else {
                    if (p->parent != NULL) {
                        if (VEC_AT(p->act.pos, c->value - 3) - VEC_AT(p->parent->act.pos, c->value - 3) !=
                                p->conf->bounds[c->value - 3] + p->conf->bounds[c->value]) {
                            return 0;
                        }
                    } else {
                        if (VEC_AT(p->act.pos, c->value - 3) != p->conf->bounds[c->value - 3] +
                                p->conf->bounds[c->value]) {
                            return 0;
                        }
                    }
                }
                break;
            case COND_REACHES_BOUND:
                if (c->value < 3) {
                    if (p->parent != NULL) {
                        if (ABS(VEC_AT(p->act.pos, c->value) - VEC_AT(p->parent->act.pos, c->value) -
                                p->conf->bounds[c->value]) > 0.0001 ||
                            ABS(VEC_AT(p->act.carryPos, c->value) - VEC_AT(p->parent->act.carryPos, c->value) -
                                p->conf->bounds[c->value]) <= 0.0001) {
                            return 0;
                        }
                    } else {
                        if (ABS(VEC_AT(p->act.pos, c->value) - p->conf->bounds[c->value]) > 0.0001 ||
                            ABS(VEC_AT(p->act.prevPos, c->value) - p->conf->bounds[c->value]) <= 0.0001) {
                            return 0;
                        }
                    }
                } else {
                    if (p->parent != NULL) {
                        if (ABS(VEC_AT(p->act.pos, c->value - 3) - VEC_AT(p->parent->act.pos, c->value -
                                3) - p->conf->bounds[c->value - 3] - p->conf->bounds[c->value]) > 0.0001 ||
                            ABS(VEC_AT(p->act.carryPos, c->value - 3) - VEC_AT(p->parent->act.carryPos, c->value -
                                3) - p->conf->bounds[c->value - 3] - p->conf->bounds[c->value]) <= 0.0001) {
                            return 0;
                        }
                    } else {
                        if (ABS(VEC_AT(p->act.pos, c->value - 3) - p->conf->bounds[c->value - 3] -
                                p->conf->bounds[c->value]) > 0.0001 ||
                            ABS(VEC_AT(p->act.prevPos, c->value - 3) - p->conf->bounds[c->value - 3] -
                                p->conf->bounds[c->value]) <= 0.0001) {
                            return 0;
                        }
                    }
                }
                break;
            case COND_NEVER:
                return 0;
            }
        }
    } while (it != NULL);
    return 1;
}

s32 actionHasCamAction(s16 a) {
    s32 r = 0;

    if (a == ACTION_CAM_BASE_HEIGHT || a == ACTION_CAM_WANT_DIST || a == 27 || a == ACTION_CAM_GLIDE || a == 29 || a == 30 ||
        a == 31 || a == 32 || a == ACTION_FOG || a == ACTION_SOUND || a == ACTION_BACKDROP) {
        r = 1;
    }
    return r;
}

s32 condHasCamCond(s16 a) {
    s32 r = 0;

    if (a == COND_ALWAYS || a == COND_PLAYER_IN_BOX || a == COND_PLAYER_IN_SPHERE || a == COND_BALL_IN_BOX || a == COND_BALL_IN_SPHERE || a == COND_CAMERA_IN_BOX ||
        a == COND_CAMERA_IN_SPHERE || a == COND_PLAYER_IN_CYLINDER) {
        r = 1;
    }
    return r;
}

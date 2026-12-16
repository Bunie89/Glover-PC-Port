/*
 * collide.c -- collision: actors against the world's triangles and against
 * each other, and the triangles themselves.
 *
 * Records: ObjPlane, seen here as Poly (the plane, then the corners, the unit
 * edges and their lengths, the projection terms); SurfType and gSurfTypes
 * (include/collide.h). Entry points: actorCollideWorld and
 * actorCollideActors (from actorCollideAndFall), findFloor (shadows, the
 * camera, the loaders), polysFromMesh, polyInit, polyUpdate and
 * polyDropSharedEdges (building a level's or a platform's triangles),
 * actorPlaceSpheres, actorConfineToSphere.
 *
 * The object owns rodata run 26, so constants are plain literals. Its
 * boundaries, optimisation level and rodata: notes/matching/collide.md.
 */
#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "collide.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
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
#include "records.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#include "wind.h"

/* This object's .data, defined in the ROM's order (its ownership:
 * notes/matching/collide.md). include/collide.h declares gGravity,
 * gCollideRecordOnly, gSphereOffset, gSpherePos and gSurfTypes;
 * src/game/player.c declares gContactCount itself. */
f32 gGravity = 1.2f;
u8 gCollideRecordOnly = 0;
static f32 sSweepSteps = 10.0f;
/* Two tables of eight vectors (0x60 bytes each, the distance to the next).
 * src/game/collect.c reaches [3] of the second at 0x801ED710. */
Vec3f gSphereOffset[8] = {
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
};
Vec3f gSpherePos[8] = {
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f },
};
/* The surface kinds, indexed by a plane's material byte (stride 0x1C, as the
 * ROM indexes it). Fourteen: 0x188 bytes, to this object's own words. */
SurfType gSurfTypes[14] = {
    { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 10.0f, 1.0f },
    { 0.5f, 1.0f, 1.0f, 0.25f, 1.0f, 14.0f, 1.0f },
    { 6.0f, 1.0f, 6.0f, 36.0f, 1.0f, 10.0f, 3.0f },
    { 0.3f, 0.6f, 1.0f, 0.09f, 1.0f, 17.0f, 1.0f },
    { 1.0f, 0.7f, 1.0f, 1.0f, 1.0f, 14.0f, 1.0f },
    { 0.6f, 0.8f, 1.0f, 0.36f, 1.0f, 12.0f, 1.0f },
    { 1.0f, 0.5f, 1.0f, 1.0f, 1.0f, 17.0f, 1.0f },
    { 1.0f, 1.0f, 1.0f, 1.0f, 0.2f, 10.0f, 1.0f },
    { 3.0f, 1.0f, 3.0f, 9.0f, 1.0f, 10.0f, 1.5f },
    { 0.5f, 0.7f, 1.0f, 1.0f, 1.0f, 15.0f, 1.0f },
    { 0.9f, 0.9f, 0.9f, 0.81f, 1.0f, 15.0f, 1.0f },
    { 7.0f, 1.0f, 7.0f, 49.0f, 1.0f, 10.0f, 4.0f },
    { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 10.0f, 1.0f },
    { 1.0f, 1.0f, 1.0f, 1.0f, 0.9f, 10.0f, 1.0f },
};
/* Part of the contact state actorCollideWorld clears and actorCollidePoly
 * fills (the rest is in .bss, below). */
u32 gContactCount = 0;
static u32 sBounceCount = 0;
static u32 sEdgeSphere = 0;
static s32 sImpactCount = 0;

typedef struct ObjPlane {
    /* 0x00 */ Vec3f n;
    /* 0x0C */ f32 d;
    /* 0x10 */ f32 v[21];
    /* 0x64 */ f32 e1u;
    /* 0x68 */ f32 e2u;
    /* 0x6C */ f32 e1v;
    /* 0x70 */ f32 e2v;
    /* 0x74 */ u8  surf;
    /* 0x75 */ u8  axisU;
    /* 0x76 */ u8  axisV;
    /* 0x77 */ u8  pad77;
} Poly;

/* findFloor's view of an ActCol: the first contact plane, its contact
 * point's y and the platform stood on. */
typedef struct Ctx {
    /* 0x000 */ Poly  *unk000;
    /* 0x004 */ u8     pad004[0x10];
    /* 0x014 */ f32    unk014;
    /* 0x018 */ u8     pad018[0x160];
    /* 0x178 */ Plat *unk178;
} Ctx;

#define ABS(x) ((x) > 0.0f ? (x) : -(x))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

extern f32 sqrtf(f32);
extern f32 sinf(f32);
extern f32 cosf(f32);
#ifdef GLOVER_PORT
extern int sprintf(char *dst, const char *fmt, ...);
#endif

/* Forward declarations for functions defined in this file,
 * generated from the definitions so they cannot drift. */
f32 findFloor(Vec3f *pos, Poly **floor, Plat **floorPlat, Ctx *cache);
static f32 polyFloorDist(Vec3f *pos, Poly *poly, f32 *hit, f32 maxDist);
void vec3Reflect(Vec3f *v, Vec3f *normal);
static f32 polyEdgeDist(Vec3f *point, Poly *poly, f32 radius, Vec3f *hit);

extern void quatToMtx(Quat *q, f32 *m);

/* The "$Revision:" pair at the head of this object's .rodata (run 26); it
 * must stay ahead of everything that emits rodata (notes/STITCH_FREE.md). */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

void actorConfineToSphere(Actor *actor, Vec3f *centre, f32 radius) {
    Vec3f dir;
    f32 dist;
    f32 inv;
    f32 dot;

    dir.x = centre->x - actor->pos.x;
    dir.y = centre->y - actor->pos.y;
    dir.z = centre->z - actor->pos.z;
    dist = sqrtf(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (dist == 0.0f) {
        return;
    }
    inv = 1.0f / dist;
    dir.x *= inv;
    dir.y *= inv;
    dir.z *= inv;
    if (radius - actor->radius < dist) {
        if (actor->pos.y < centre->y) {
            actor->col->onGround = 1;
        }
        vec3AccScaled(&actor->pos, &dir, dist + actor->radius - radius);
        dot = actor->vel.x * dir.x + actor->vel.y * dir.y + actor->vel.z * dir.z;
        if (dot < 0.0f) {
            vec3AccScaled(&actor->vel, &dir, -dot);
        }
        vec3AccScaled(&actor->vel, &dir, dist + actor->radius - radius);
    }
}


/* Collide an actor with every other actor on the list, sphere against
 * sphere, and resolve each contact: damage, the touched bits, the end of a
 * one-hit actor, Glover's pound on an enemy, the hurts Glover takes and what
 * the ball's touch does; then the exchange of velocity along the contact
 * normal, weighted by the two masses, and the separation. Spellings
 * (candidate, push, rsum, sep's rounding): notes/matching/collide.md. */
void actorCollideActors(Actor *actor) {
    Vec3f delta;
    Vec3f negDelta;
    Vec3f relVel;
    Vec3f velA;
    Vec3f impulse;
    Vec3f posA;
    Vec3f posB;
    Vec3f offsetA;
    Vec3f offsetB;
    Actor *other;
    u32 i;
    u32 j;
    s32 candidate;
    s32 soft;
    s32 enemy;
    s32 push = 1;
    f32 dist;
    f32 rsum;
    f32 massSum;
    f32 share;
    f32 sep;

    if (actor->beh->mass == 0.0f) {
        return;
    }
    for (other = gActors.sentinel.next; other != &gActors.sentinel; other = other->next) {
        candidate = 0;
        if ((other->flags & ACTOR_FLAG_HIT_ACTORS) && other->beh->mass != 0.0f && other->kind != 0 && other != actor) {
            candidate = 1;
            if (other->stats != NULL && other->stats->warp != NULL) {
                if ((actor == &gPlayerActor && other == &gBall) || (actor == &gBall && other == &gPlayerActor)) {
                    if (vec3Dist(&gPlayerActor.pos, &gBall.pos) <=
                        gPlayerActor.radius + gBall.col->spheres[0].radius) {
                        gPlayer.unk532 = 1;
                    }
                }
                continue;
            }
            if (other->owner == actor || other == actor->owner) {
                continue;
            }
        }
        if (candidate) {
            delta.x = actor->pos.x - other->pos.x;
            delta.y = actor->pos.y - other->pos.y;
            delta.z = actor->pos.z - other->pos.z;
            if (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z > (actor->radius + other->radius) * (actor->radius + other->radius)) {
                continue;
            }
            for (i = 0; i < actor->col->sphereCount; i++) {
                if (other == &gBall && (actor->col->spheres[i].flags & HIT_IGNORE_BALL)) {
                    continue;
                }
                if (other == &gPlayerActor && (actor->col->spheres[i].flags & HIT_IGNORE_PLAYER)) {
                    continue;
                }
                posA = gSpherePos[i];
                offsetA = gSphereOffset[i];
                for (j = 0; j < other->col->sphereCount; j++) {
                    soft = 0;
                    if (actor == &gBall && (other->col->spheres[j].flags & HIT_IGNORE_BALL)) {
                        continue;
                    }
                    if (actor == &gPlayerActor && (other->col->spheres[j].flags & HIT_IGNORE_PLAYER)) {
                        continue;
                    }
                    if (actor->col->spheres[i].flags & HIT_SOFT) {
                        soft = 1;
                    }
                    if (other->col->spheres[j].flags & HIT_SOFT) {
                        soft = 1;
                    }
                    if (other->col->spheres[j].flags & HIT_ABSOLUTE) {
                        posB = other->col->spheres[j].pos;
                        offsetB.x = posB.x - other->pos.x;
                        offsetB.y = posB.y - other->pos.y;
                        offsetB.z = posB.z - other->pos.z;
                    } else if (other->col->spheres[j].flags & HIT_CENTRED) {
                        offsetB.x = offsetB.y = offsetB.z = 0.0f;
                        posB = other->pos;
                    } else {
                        vec3RotateQuat(&offsetB, &other->col->spheres[j].pos, &other->orient);
                        posB.x = other->pos.x + offsetB.x;
                        posB.y = other->pos.y + offsetB.y;
                        posB.z = other->pos.z + offsetB.z;
                    }
                    rsum = actor->col->spheres[i].radius;
                    rsum += other->col->spheres[j].radius;
                    delta.x = posA.x - posB.x;
                    delta.y = posA.y - posB.y;
                    delta.z = posA.z - posB.z;
                    dist = sqrtf(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
                    if (dist <= rsum) {
                        if (rsum / 2.0f <= actor->speed + other->speed) {
                            vec3AddScaled(&actor->pos, &actor->prevPos, &actor->vel, 0.5f);
                            posA.x = actor->pos.x + offsetA.x;
                            posA.y = actor->pos.y + offsetA.y;
                            posA.z = actor->pos.z + offsetA.z;
                            delta.x = posA.x - posB.x;
                            delta.y = posA.y - posB.y;
                            delta.z = posA.z - posB.z;
                            dist = sqrtf(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
                        }
                        other->stats->health -= actor->stats->damage;
                        actor->col->contactFlags |= 8;
                        other->col->contactFlags |= 8;
                        if (actor->flags & ACTOR_FLAG_ONE_HIT) {
                            actor->timer = 1;
                        }
                        if (other->flags & ACTOR_FLAG_ONE_HIT) {
                            other->timer = 1;
                        }
                        if (gPlayerActor.stats->state == PLAYER_STATE_POUND) {
                            enemy = -1;
                            if (actor == &gPlayerActor) {
                                if (other->stats->enemyIndex != -1) {
                                    enemy = other->stats->enemyIndex;
                                } else if (other == &gBall) {
                                    gBallState.unk10C |= 8;
                                    if (gBallState.holder != NULL && gBallState.holder->actor.stats != NULL &&
                                        gBallState.holder->actor.stats->enemyIndex != -1) {
                                        gNmes[gBallState.holder->actor.stats->enemyIndex].ai.flags |= NME_FLAG_HIT;
                                    }
                                }
                            } else if (other == &gPlayerActor) {
                                if (actor->stats->enemyIndex != -1) {
                                    enemy = actor->stats->enemyIndex;
                                } else if (actor == &gBall) {
                                    gBallState.unk10C |= 8;
                                    if (gBallState.holder != NULL && gBallState.holder->actor.stats != NULL &&
                                        gBallState.holder->actor.stats->enemyIndex != -1) {
                                        gNmes[gBallState.holder->actor.stats->enemyIndex].ai.flags |= NME_FLAG_HIT;
                                    }
                                }
                            }
                            if (enemy != -1 && gNmes[enemy].actor.liveState != 2) {
                                gNmes[enemy].ai.flags |= NME_FLAG_HIT;
                                if (!(gNmes[enemy].ai.flags & NME_FLAG_NO_HIT)) {
                                    nmeHit(&gNmes[enemy]);
                                }
                                if ((gNmes[enemy].ai.flags & NME_FLAG_KILLABLE) || gNmes[enemy].ai.effectTime[NME_EFFECT_FROG] != 0) {
                                    nmeKill(&gNmes[enemy]);
                                    return;
                                }
                            }
                        }
                        if (!soft) {
                            if (actor == &gPlayerActor && (other->flags & ACTOR_FLAG_KILLS_PLAYER) &&
                                (other->stats == NULL || other->stats->enemyIndex == -1 ||
                                 (!(gNmes[other->stats->enemyIndex].ai.flags & NME_FLAG_CAPTURED) &&
                                  gNmes[other->stats->enemyIndex].ai.effectTime[NME_EFFECT_STUN] == 0))) {
                                if ((other->flags & ACTOR_FLAG_CRUSHES) && gPlayerActor.col->onGround != 0 &&
                                    other->vel.y < -gGravity) {
                                    playerDamage(PLAYER_HIT_CRUSH, -1);
                                } else {
                                    playerDamage(0, -1);
                                }
                                return;
                            }
                            if (other == &gPlayerActor && (actor->flags & ACTOR_FLAG_KILLS_PLAYER) &&
                                (actor->stats == NULL || actor->stats->enemyIndex == -1 ||
                                 (!(gNmes[actor->stats->enemyIndex].ai.flags & NME_FLAG_CAPTURED) &&
                                  gNmes[actor->stats->enemyIndex].ai.effectTime[NME_EFFECT_STUN] == 0))) {
                                if ((actor->flags & ACTOR_FLAG_CRUSHES) && gPlayerActor.col->onGround != 0 &&
                                    actor->vel.y < -gGravity) {
                                    playerDamage(PLAYER_HIT_CRUSH, -1);
                                } else {
                                    playerDamage(0, -1);
                                }
                                return;
                            }
                            if (gPlayerActor.stats->state != PLAYER_STATE_POUND &&
                                !(gPlayerActor.stats->prevState == PLAYER_STATE_POUND && gPlayer.stateFrames < 6)) {
                                if (actor == &gPlayerActor && (other->flags & ACTOR_FLAG_HURTS_PLAYER) &&
                                    (other->stats == NULL || other->stats->enemyIndex == -1 ||
                                     (!(gNmes[other->stats->enemyIndex].ai.flags & NME_FLAG_CAPTURED) &&
                                      gNmes[other->stats->enemyIndex].ai.effectTime[NME_EFFECT_STUN] == 0))) {
                                    playerDamage(0, 1);
                                    return;
                                }
                                if (other == &gPlayerActor && (actor->flags & ACTOR_FLAG_HURTS_PLAYER) &&
                                    (actor->stats == NULL || actor->stats->enemyIndex == -1 ||
                                     (!(gNmes[actor->stats->enemyIndex].ai.flags & NME_FLAG_CAPTURED) &&
                                      gNmes[actor->stats->enemyIndex].ai.effectTime[NME_EFFECT_STUN] == 0))) {
                                    playerDamage(0, 1);
                                    return;
                                }
                            }
                        }
                        if (actor->kind == ACTOR_KIND_BALL) {
                            other->flags |= ACTOR_FLAG_TOUCHED_BALL;
                            if (!soft) {
                                if (gGameState[0].level == LEVEL_SPACE_BOSS_2 && other->stats->health == 1) {
                                    actor->timer = 1;
                                    bulletMissileEnd(actor);
                                }
                                if (other->stats == NULL || other->stats->enemyIndex == -1 ||
                                    gNmes[other->stats->enemyIndex].ai.effectTime[NME_EFFECT_STUN] == 0) {
                                    if (other->flags & ACTOR_FLAG_BURSTS_BALL) {
                                        ballDestroy();
                                        return;
                                    }
                                    if (other->flags & ACTOR_FLAG_HITS_BALL) {
                                        ballHit();
                                    }
                                    if (other->flags & (ACTOR_FLAG_KILLS_PLAYER | ACTOR_FLAG_HURTS_PLAYER | 0x8000000)) {
                                        if (playerHoldsBall() != 0) {
                                            if (other->flags & ACTOR_FLAG_KILLS_PLAYER) {
                                                playerDamage(0, -1);
                                            } else if (other->flags & ACTOR_FLAG_HURTS_PLAYER) {
                                                playerDamage(0, 1);
                                            } else {
                                                playerSetState(9);
                                            }
                                        }
                                        if (other->kind == NME_CANNON && other->speed > 6.0f) {
                                            gNmes[other->stats->enemyIndex].ai.effectTime[NME_EFFECT_STUN] = 50;
                                        }
                                    }
                                }
                            }
                        } else if (other->kind == ACTOR_KIND_BALL) {
                            actor->flags |= ACTOR_FLAG_TOUCHED_BALL;
                            if (!soft) {
                                if (gGameState[0].level == LEVEL_SPACE_BOSS_2 && actor->stats->health == 1) {
                                    other->timer = 1;
                                    bulletMissileEnd(other);
                                }
                                if (actor->stats == NULL || actor->stats->enemyIndex == -1 ||
                                    gNmes[actor->stats->enemyIndex].ai.effectTime[NME_EFFECT_STUN] == 0) {
                                    if (actor->flags & ACTOR_FLAG_BURSTS_BALL) {
                                        ballDestroy();
                                        return;
                                    }
                                    if (actor->flags & ACTOR_FLAG_HITS_BALL) {
                                        ballHit();
                                    }
                                    if (actor->flags & (ACTOR_FLAG_KILLS_PLAYER | ACTOR_FLAG_HURTS_PLAYER | 0x8000000)) {
                                        if (playerHoldsBall() != 0) {
                                            if (actor->flags & ACTOR_FLAG_KILLS_PLAYER) {
                                                playerDamage(0, -1);
                                            } else if (actor->flags & ACTOR_FLAG_HURTS_PLAYER) {
                                                playerDamage(0, 1);
                                            } else {
                                                playerSetState(9);
                                            }
                                        }
                                        if (actor->kind == NME_CANNON && actor->speed > 6.0f) {
                                            gNmes[actor->stats->enemyIndex].ai.effectTime[NME_EFFECT_STUN] = 50;
                                        }
                                    }
                                }
                            }
                        }
                        if (actor == &gPlayerActor) {
                            other->flags |= ACTOR_FLAG_TOUCHED_PLAYER;
                        } else if (other == &gPlayerActor) {
                            actor->flags |= ACTOR_FLAG_TOUCHED_PLAYER;
                        }
                        if (push) {
                            if (other->kind == NME_DENNIS && (actor == &gBall || actor == &gPlayerActor)) {
                                if (other->vel.y < -gGravity * 1.5) {
                                    actor->vel.x = actor->vel.y = actor->vel.z = 0.0f;
                                    actor->vel.x = actor->pos.x - other->pos.x;
                                    actor->vel.y = actor->pos.y - other->pos.y;
                                    actor->vel.z = actor->pos.z - other->pos.z;
                                    actor->vel.x *= 5.0f;
                                    actor->vel.y *= 5.0f;
                                    actor->vel.z *= 5.0f;
                                    actor->vel.y = -other->vel.y * 2.0f;
                                }
                            }
                            if ((actor == &gBall && other == &gPlayerActor) || (actor == &gPlayerActor && other == &gBall)) {
                                gPlayer.unk532 = 1;
                            }
                            massSum = actor->beh->mass + other->beh->mass;
                            if (dist < 0.1) {
                                dist = 0.1f;
                            }
                            delta.x *= 1.0f / dist;
                            delta.y *= 1.0f / dist;
                            delta.z *= 1.0f / dist;
                            relVel.x = actor->vel.x - other->vel.x;
                            relVel.y = actor->vel.y - other->vel.y;
                            relVel.z = actor->vel.z - other->vel.z;
                            impulse = delta;
                            if (actor->beh->squashMax != 0.0f) {
                                actorSquash(actor, &delta,
                                              sqrtf(relVel.x * relVel.x + relVel.y * relVel.y + relVel.z * relVel.z) * other->beh->mass / 250.0f,
                                              actor->beh->squashMax);
                            }
                            if (other->beh->squashMax != 0.0f) {
                                negDelta.x = -delta.x;
                                negDelta.y = -delta.y;
                                negDelta.z = -delta.z;
                                actorSquash(other, &negDelta,
                                              sqrtf(relVel.x * relVel.x + relVel.y * relVel.y + relVel.z * relVel.z) * actor->beh->mass / 250.0f,
                                              other->beh->squashMax);
                            }
                            share = actor->beh->mass * 2.0f * (impulse.x * relVel.x + impulse.y * relVel.y + impulse.z * relVel.z) / massSum;
                            impulse.x *= share;
                            impulse.y *= share;
                            impulse.z *= share;
                            vec3AddScaled(&velA, &relVel, &impulse, -other->beh->mass / actor->beh->mass);
                            if (other->kind == ACTOR_KIND_PROJECTILE) {
                                velA.x *= 2.0f;
                                velA.y *= 2.0f;
                                velA.z *= 2.0f;
                                if (other->flags & ACTOR_FLAG_ONE_HIT) {
                                    other->owner = actor;
                                }
                            }
                            if (actor->kind == ACTOR_KIND_PROJECTILE) {
                                impulse.x *= 2.0f;
                                impulse.y *= 2.0f;
                                impulse.z *= 2.0f;
                                if (actor->flags & ACTOR_FLAG_ONE_HIT) {
                                    actor->owner = other;
                                }
                            }
                            actor->vel.x = velA.x + other->vel.x;
                            actor->vel.y = velA.y + other->vel.y;
                            actor->vel.z = velA.z + other->vel.z;
                            other->vel.x = impulse.x + other->vel.x;
                            other->vel.y = impulse.y + other->vel.y;
                            other->vel.z = impulse.z + other->vel.z;
                            if (actor->col->onGround != 0 && actor->vel.y < 0.0f) {
                                actor->vel.y *= 0.25;
                            }
                            if (other->col->onGround != 0 && other->vel.y < 0.0f) {
                                other->vel.y *= 0.25;
                            }
                            if (!(actor->flags & ACTOR_FLAG_ONE_HIT) && !(other->flags & ACTOR_FLAG_ONE_HIT)) {
                                if (actor->beh->mass != 999999.0f) {
                                    sep = (rsum - dist) * other->beh->mass / massSum;
                                    if (sep > 0.0f) {
                                        sep += 0.5;
                                    } else {
                                        sep -= 0.5;
                                    }
                                    vec3AccScaled(&actor->pos, &delta, sep);
                                }
                                if (other->beh->mass != 999999.0f) {
                                    sep = (dist - rsum) * actor->beh->mass / massSum;
                                    if (sep > 0.0f) {
                                        sep += 0.5;
                                    } else {
                                        sep -= 0.5;
                                    }
                                    vec3AccScaled(&other->pos, &delta, sep);
                                }
                            }
                        }
                        if (other->stats->health < 0) {
                            other->flags |= ACTOR_FLAG_NO_HEALTH;
                        }
                    }
                }
            }
        }
    }
}

/* A mesh's triangles into polys: scaled, turned by rot and returned with the
 * largest corner distance. With finish set, each also gets its normal, is
 * moved to pos and completed (polyInit), and the shared edges are dropped,
 * as platform.c's platBuildPlanes does for a platform. */
f32 polysFromMesh(MdlMesh *mesh, Vec3f *pos, Poly *polys, Vec3f *scale, Quat *rot, s32 finish) {
    Vec3f e1;
    Vec3f e2;
    f32 mtx[16];
    Poly *poly;
    s32 i;
    s32 j;
    f32 x;
    f32 y;
    f32 z;
    f32 len;
    f32 max;

    quatToMtx(rot, mtx);
    max = 0.0f;
    for (i = 0; i < mesh->count; i++) {
        poly = &polys[i];
        for (j = 0; j < 3; j++) {
            x = scale->x * mesh->verts[mesh->tris[i].v[j]].x;
            y = scale->y * mesh->verts[mesh->tris[i].v[j]].y;
            z = scale->z * mesh->verts[mesh->tris[i].v[j]].z;
            *(poly->v + j * 3) = mtx[0] * x + mtx[4] * y + mtx[8] * z;
            *(poly->v + j * 3 + 1) = mtx[1] * x + mtx[5] * y + mtx[9] * z;
            *(poly->v + j * 3 + 2) = mtx[2] * x + mtx[6] * y + mtx[10] * z;
            len = sqrtf(*(poly->v + j * 3) * *(poly->v + j * 3) +
                        *(poly->v + j * 3 + 1) * *(poly->v + j * 3 + 1) +
                        *(poly->v + j * 3 + 2) * *(poly->v + j * 3 + 2));
            if (max < len) {
                max = len;
            }
        }
        if (finish != 0) {
            e1.x = *(poly->v + 3) - *(poly->v + 0);
            e1.y = *(poly->v + 4) - *(poly->v + 1);
            e1.z = *(poly->v + 5) - *(poly->v + 2);
            e2.x = *(poly->v + 6) - *(poly->v + 0);
            e2.y = *(poly->v + 7) - *(poly->v + 1);
            e2.z = *(poly->v + 8) - *(poly->v + 2);
            vec3Cross((Vec3f *)&poly->n.x, &e1, &e2);
            vec3Normalize((Vec3f *)&poly->n.x);
            for (j = 0; j < 3; j++) {
                *(poly->v + j * 3) += pos->x;
                *(poly->v + j * 3 + 1) += pos->y;
                *(poly->v + j * 3 + 2) += pos->z;
            }
            polyInit(poly);
        }
    }
    if (finish != 0) {
        for (i = 0; i < mesh->count; i++) {
            polyDropSharedEdges(mesh->count, polys, i);
        }
    }
    return max;
}

/* Mark the edges of polys[index] that need no test of their own: an edge
 * shared with a later coplanar triangle is dropped from both (its length set
 * to -1.0f, which polyEdgeDist skips), and a degenerate triangle loses all
 * three. Spellings (edge[], next, count): notes/matching/collide.md. */
void polyDropSharedEdges(s32 count, Poly *polys, s32 index) {
    u8 edge[3] = { 0, 2, 1 };
    Poly *poly;
    u32 j;
    u32 k;
    u32 l;
    u32 m;
    u32 next;
    s32 far;
    f32 dist;

    poly = &polys[index];
    if (vec3Dist((Vec3f *)(poly->v + 0), (Vec3f *)(poly->v + 3)) < 0.001 ||
        vec3Dist((Vec3f *)(poly->v + 0), (Vec3f *)(poly->v + 6)) < 0.001 ||
        vec3Dist((Vec3f *)(poly->v + 6), (Vec3f *)(poly->v + 3)) < 0.001) {
        *(poly->v + 18) = *(poly->v + 19) = *(poly->v + 20) = -1.0f;
        return;
    }
    for (j = index + 1; j < count; j++) {
        far = 0;
        for (k = 0; k < 3; k++) {
            dist = *(polys[j].v + k * 3) * poly->n.x + *(polys[j].v + k * 3 + 1) * poly->n.y +
                *(polys[j].v + k * 3 + 2) * poly->n.z + poly->d;
            if (ABS(dist) > 0.01) {
                far = 1;
            }
        }
        if (far == 1) {
            continue;
        }
        for (k = 0; k < 3; k++) {
            for (l = 0; l < 3; l++) {
                if (vec3Dist((Vec3f *)(poly->v + k * 3), (Vec3f *)(polys[j].v + l * 3)) < 0.01) {
                    next = (k + 1) % 3;
                    for (m = 0; m < 3; m++) {
                        if (vec3Dist((Vec3f *)(poly->v + next * 3), (Vec3f *)(polys[j].v + m * 3)) < 0.01) {
                            *(poly->v + k + 18) = -1.0f;
                            *(polys[j].v + edge[l + m - 1] + 18) = -1.0f;
                        }
                    }
                }
            }
        }
    }
}

/* The contact state actorCollideWorld clears and actorCollidePoly fills, one
 * actor at a time: the planes recorded as contacts (gContactCount), the
 * bounces among them (sBounceCount) and the impacts in all (sImpactCount),
 * the sphere that hit an edge (sEdgeSphere), last frame's contacts
 * (sPrevContacts), the edge hit (point sEdgeHit, plane sEdgePoly, distance
 * sEdgeDist), the steepest contact with an edge near the entry position
 * (sEntryEdgePoly), the position and ground speed at entry (sEntryPos,
 * sEntrySpeedXZ), the sum of the bounces (gBounceSum) and the platforms'
 * push (sPlatPush). gCollideRecordOnly is set for the camera's two actors,
 * which only record.
 *
 * This object's .bss, in address order (COMM_IN_ORDER keeps the definition
 * order; no header declares them). All static except gBounceSum: a static is
 * aligned to the largest power of two dividing its size, at most 4
 * (notes/BSS_ALIGNMENT.md), which would put it at 0x8028F8AC; it is at
 * 0x8028F8B0, on the global ladder's 8. */
static Poly *sPrevContacts[4];
static Vec3f sEdgeHit;
static Poly *sEntryEdgePoly;
static Vec3f sEntryPos;
Vec3f gBounceSum;
static Poly *sEdgePoly;
static f32 sEdgeDist;
static f32 sEntrySpeedXZ;
static Vec3f sPlatPush;
static s32 actorCollidePoly(Actor *actor, Poly *poly, Plat *plat);

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define IMPACT(a, k) \
    (ABS((a)->vel.x * (a)->col->planes[k]->n.x + (a)->vel.y * (a)->col->planes[k]->n.y + \
         (a)->vel.z * (a)->col->planes[k]->n.z) * 15.0f)

/* The actor against the world: actorCollidePoly for every triangle in reach
 * (the plane actors' and the platforms'), then what it recorded is resolved:
 * the impact sound, the bounce, an edge hit swept back, the frames in
 * contact, and the push out of two planes at once. The two `goto done` leave
 * both list walks (owner ruling of 2026-12-09, HANDOFF.md). Needs
 * tools/fixup_asm.py's pass 0d; spellings: notes/matching/collide.md. */
void actorCollideWorld(Actor *actor) {
    Vec3f hit;
    Vec3f moved;
    Vec3f away;
    Vec3f v;
    Vec3f centre;
    Actor *other;
    Plat *plat;
    u32 i;
    u32 j;
    s32 res;
    s32 skip;
    f32 entryVelY;
    f32 reach;
    f32 volume;
    f32 len;

    entryVelY = actor->vel.y;
    gContactCount = sBounceCount = sImpactCount = 0;
    sEntryEdgePoly = NULL;
    gBounceSum.x = gBounceSum.y = gBounceSum.z = sPlatPush.x = sPlatPush.y = sPlatPush.z = sEdgeDist = 0.0f;
    sEntryPos = actor->pos;
    sEntrySpeedXZ = sqrtf(actor->vel.x * actor->vel.x + actor->vel.z * actor->vel.z);
    for (j = 0; j < 4; j++) {
        sPrevContacts[j] = actor->col->planes[j];
        actor->col->planes[j] = NULL;
    }
    if (actor == &gCamEye || actor == &gPlayer.probe) {
        gCollideRecordOnly = 1;
    } else {
        gCollideRecordOnly = 0;
    }
    for (other = gPlaneActorList.sentinel.planeNext; other != &gPlaneActorList.sentinel; other = other->planeNext) {
        if (other == actor) {
            continue;
        }
        reach = actor->radius + other->radius;
        reach = reach * reach;
        if (actor == &gCamEye && (other->flags & ACTOR_FLAG_CAMERA_PASSES)) {
            continue;
        }
        if (vec3DistSq(&actor->pos, &other->pos) > reach) {
            continue;
        }
        for (i = 0; i < other->model->root->mesh->count; i++) {
            res = actorCollidePoly(actor, &other->planes[i], NULL);
            if (res & 1) {
                return;
            }
            if (res & 2) {
                goto done;
            }
            if (res & 4) {
                other->alpha = 0xD2;
            }
        }
    }
    for (plat = gPlatList.sentinel.next; plat != &gPlatList.sentinel; plat = plat->next) {
        if (plat->flags & (PLAT_FLAG_INTANGIBLE | PLAT_FLAG_NO_MODEL)) {
            continue;
        }
        if (actor == &gCamEye && (plat->act.flags & ACTOR_FLAG_CAMERA_PASSES)) {
            continue;
        }
        v.x = actor->pos.x - plat->act.pos.x;
        v.y = actor->pos.y - plat->act.pos.y;
        v.z = actor->pos.z - plat->act.pos.z;
        if (v.x * v.x + v.y * v.y + v.z * v.z >
            (actor->radius + plat->act.radius) * (actor->radius + plat->act.radius)) {
            continue;
        }
        if (plat->planesFrame < gModeFrames) {
            platUpdatePlanes(plat);
        }
        for (i = 0; i < plat->act.model->root->mesh->count; i++) {
            res = actorCollidePoly(actor, &plat->act.planes[i], plat);
            if (res & 1) {
                return;
            }
            if (res & 2) {
                goto done;
            }
            if (res & 4) {
                plat->act.alpha = 0xD2;
            }
        }
    }
    if (gCollideRecordOnly != 0) {
        return;
    }
done:
    if (actor->kind == ACTOR_KIND_BALL || gGameState[0].level == LEVEL_CARNIVAL_BONUS) {
        if (sImpactCount != 0 || (actor->col->planes[0] != NULL && sPrevContacts[0] == NULL)) {
            volume = 0.0f;
            for (j = 0; j < gContactCount; j++) {
                if (volume < MIN(IMPACT(actor, j), 100.0f)) {
                    volume = MIN(IMPACT(actor, j), 100.0f);
                }
            }
            if (actor == &gBall) {
                if (gBallState.growth != 0.0f) {
                    sfxPlayAt(SFX_BOUNCE_SNOW, &actor->pos, volume, randInt(0x38) + 100);
                } else {
                    switch (gBallState.kind) {
                    case BALL_KIND_NORMAL:
                        sfxPlayAt(SFX_BOUNCE, &gBall.pos, volume, randInt(0x38) + 100);
                        break;
                    case BALL_KIND_BOWLING:
                        sfxPlayAt(SFX_BOUNCE_BOWLING, &gBall.pos, volume, randInt(0x28) + 20);
                        break;
                    case BALL_KIND_POWER:
                        sfxPlayAt(SFX_BOUNCE_POWER, &gBall.pos, volume, randInt(0x38) + 100);
                        break;
                    case BALL_KIND_BEARING:
                        sfxPlayAt(SFX_BOUNCE_BEARING, &gBall.pos, volume, randInt(0x24) + 110);
                        break;
                    case BALL_KIND_BEACH:
                        sfxPlayAt(SFX_BOUNCE_BEACH, &gBall.pos, volume, randInt(0x38) + 100);
                        break;
                    case BALL_KIND_CBALL:
                        sfxPlayAt(SFX_BOUNCE_CBALL, &gBall.pos, volume, randInt(0x24) + 110);
                        break;
                    }
                }
            } else {
                sfxPlayAt(SFX_BOUNCE, &actor->pos, volume, 0x80);
            }
        }
    }
    if (sBounceCount != 0) {
        if (actor->vel.y < -3.0) {
            actor->damping = actor->beh->damping;
        }
        gBounceSum.x *= actor->speed * actor->beh->bounce / sBounceCount;
        gBounceSum.y *= actor->speed * actor->beh->bounce / sBounceCount;
        gBounceSum.z *= actor->speed * actor->beh->bounce / sBounceCount;
        actor->vel = gBounceSum;
    } else {
        if (actor->flags & ACTOR_FLAG_GRAVITY) {
            VSUB(&actor->vel, &actor->pos, &actor->prevPos);
        } else {
            vecXZSub(&actor->vel, &actor->pos, &actor->prevPos);
        }
        if (gPhysicsOn != 0 && (actor->flags & ACTOR_FLAG_GRAVITY) && ABS(actor->vel.y) < 0.1) {
            actor->vel.y = actor->vel.y - gGravity / 7.0f;
        }
        len = sqrtf(actor->vel.x * actor->vel.x + actor->vel.z * actor->vel.z);
        if (len != 0.0f && sEntrySpeedXZ < len) {
            actor->vel.x *= sEntrySpeedXZ / len;
            actor->vel.z *= sEntrySpeedXZ / len;
        }
        if (actor->stats != NULL && actor->stats->unk08 != 0) {
            vec3Normalize(&actor->vel);
            actor->vel.x *= actor->speed;
            actor->vel.y *= actor->speed;
            actor->vel.z *= actor->speed;
        }
    }
    moved.x = actor->pos.x - actor->prevPos.x;
    moved.y = actor->pos.y - actor->prevPos.y;
    moved.z = actor->pos.z - actor->prevPos.z;
    if (sqrtf(moved.x * moved.x + moved.z * moved.z) < actor->beh->minSpeed) {
        actor->vel.x = actor->vel.z = 0.0f;
    }
    velAddPush(&actor->vel.x, &sPlatPush.x);
    if (sEdgeDist != 0.0f) {
        skip = 0;
        if (sEntryEdgePoly != NULL) {
            skip = 1;
            if ((gContactCount == 0 || actor->col->onGround == 0) && actor->vel.y < -3.75 &&
                (gContactCount == 0 || (gContactCount == 1 && actor->col->planes[0] == sEntryEdgePoly))) {
                for (i = 0; i <= sSweepSteps; i++) {
                    vec3Combine(&v, &actor->pos, i / sSweepSteps, &actor->prevPos, 1.0 - i / sSweepSteps);
                    VADD(&v, &v, &gSphereOffset[sEdgeSphere]);
                    if (polyEdgeDist(&v, sEntryEdgePoly, actor->col->spheres[sEdgeSphere].radius, &hit) != 0.0f) {
                        skip = 0;
                        sEdgeHit = hit;
                        actor->pos = v;
                        break;
                    }
                }
            }
        }
        for (j = 0; j < 4; j++) {
            if (actor->col->planes[j] != NULL && sEdgePoly != actor->col->planes[j]) {
                if (sEdgePoly->n.x * actor->col->planes[j]->n.x + sEdgePoly->n.y * actor->col->planes[j]->n.y +
                    sEdgePoly->n.z * actor->col->planes[j]->n.z > 0.95) {
                    if (ABS(sEdgePoly->d - actor->col->planes[j]->d) <= 0.5) {
                        skip = 1;
                    }
                }
            }
        }
        if (!skip) {
            hit = actor->pos;
            away.x = actor->pos.x - sEdgeHit.x;
            away.y = actor->pos.y - sEdgeHit.y;
            away.z = actor->pos.z - sEdgeHit.z;
            if (actor == &gBall) {
                if (gContactCount == 0 && away.y < 0.0f && actor->vel.y < 0.0f) {
                    centre = *(Vec3f *)&sEdgePoly->v[0];
                    VADD(&centre, &centre, (Vec3f *)&sEdgePoly->v[3]);
                    VADD(&centre, &centre, (Vec3f *)&sEdgePoly->v[6]);
                    VSCALE(&centre, 1.0 / 3.0);
                    VSUB(&centre, &centre, &actor->pos);
                    if (VDOT(&away, &centre) > 0.0f && VDOT(&actor->vel, &centre) > 0.0f) {
                        debugPrint(sprintf(gDebugBuf, "COLLISION PROB FOUND!!!!!!!!!!!!!!!!!!!!\n"));
                        vec3Negate(&away);
                    }
                }
            }
            if ((gContactCount == 0 || actor->col->onGround == 0) && actor->vel.y < -3.75) {
                actor->prevPos = actor->pos;
            }
            VADD(&away, &away, &gSphereOffset[sEdgeSphere]);
            vec3Normalize(&away);
            vec3AddScaled(&actor->pos, &sEdgeHit, &away, actor->col->spheres[sEdgeSphere].radius);
            VSUB(&actor->pos, &actor->pos, &gSphereOffset[sEdgeSphere]);
            if (sEntryEdgePoly != NULL) {
                actor->vel.x = v.x - sEdgeHit.x;
                actor->vel.y = v.y - sEdgeHit.y;
                actor->vel.z = v.z - sEdgeHit.z;
                vec3Normalize(&actor->vel);
                actor->vel.x *= actor->speed * actor->beh->bounce;
                actor->vel.y *= actor->speed * actor->beh->bounce;
                actor->vel.z *= actor->speed * actor->beh->bounce;
            } else {
                VSUB(&actor->vel, &actor->pos, &actor->prevPos);
                if ((gContactCount == 0 || actor->col->onGround == 0) && entryVelY < -3.75) {
                    vec3Normalize(&actor->vel);
                    actor->vel.x *= actor->speed * actor->beh->bounce;
                    actor->vel.y *= actor->speed * actor->beh->bounce;
                    actor->vel.z *= actor->speed * actor->beh->bounce;
                }
                len = sqrtf(actor->vel.x * actor->vel.x + actor->vel.z * actor->vel.z);
                if (len != 0.0f && sEntrySpeedXZ < len) {
                    actor->vel.x *= sEntrySpeedXZ / len;
                    actor->vel.z *= sEntrySpeedXZ / len;
                }
            }
        }
    }
    if (gContactCount == 0) {
        if (sPrevContacts[0] != NULL) {
            actor->col->contactFrames[0] = 0;
        } else {
            actor->col->contactFrames[0]++;
        }
    }
    for (i = 0; i < gContactCount; i++) {
        for (j = 0; j < 4; j++) {
            if (actor->col->planes[i] == sPrevContacts[j] && actor->col->planes[i] != NULL) {
                actor->col->contactFrames[i]++;
                break;
            }
        }
        if (j == 4) {
            actor->col->contactFrames[i] = 0;
        }
    }
    if (gContactCount < 2) {
        return;
    }
    skip = 1;
    for (i = 0; i < gContactCount; i++) {
        len = (&gSpherePos[actor->col->sphereIdx[i]])->x * actor->col->planes[i]->n.x +
              (&gSpherePos[actor->col->sphereIdx[i]])->y * actor->col->planes[i]->n.y +
              (&gSpherePos[actor->col->sphereIdx[i]])->z * actor->col->planes[i]->n.z + actor->col->planes[i]->d;
        if (len < actor->col->spheres[actor->col->sphereIdx[i]].radius - 0.1) {
            len = actor->col->spheres[actor->col->sphereIdx[i]].radius - len - 0.1 + 1.0;
            skip = 0;
            break;
        }
    }
    if (skip) {
        return;
    }
    v.x = v.y = v.z = 0.0f;
    for (i = 0; i < gContactCount; i++) {
        v.x += actor->col->planes[i]->n.x;
        v.y += actor->col->planes[i]->n.y;
        v.z += actor->col->planes[i]->n.z;
    }
    vec3Normalize(&v);
    vec3AccScaled(&actor->pos, &v, len);
    vec3AccScaled(&actor->vel, &v, len / 2.5);
}

/* Reflect the unit vector v in the plane of `normal`. `__inline`: open-coded
 * in actorCollidePoly and out of line here, as the ROM has it. */
__inline void vec3Reflect(Vec3f *v, Vec3f *normal) {
    f32 dot;

    vec3Normalize(v);
    dot = -(v->x * normal->x + v->y * normal->y + v->z * normal->z);
    vec3AccScaled(v, normal, dot + dot);
    vec3Normalize(v);
}

static f32 polyEdgeDist(Vec3f *point, Poly *poly, f32 radius, Vec3f *hit) {
    Vec3f delta;
    f32 along;
    f32 distSq;
    s16 i;

    for (i = 0; i < 3; i++) {
        if (*(poly->v + i + 18) == -1.0f) {
            continue;
        }
        along = *(poly->v + i * 3 + 9) * point->x + *(poly->v + i * 3 + 10) * point->y + *(poly->v + i * 3 + 11) * point->z -
            (*(poly->v + i * 3) * *(poly->v + i * 3 + 9) + *(poly->v + i * 3 + 1) * *(poly->v + i * 3 + 10) +
             *(poly->v + i * 3 + 2) * *(poly->v + i * 3 + 11));
        if (along < 0.0f || along > *(poly->v + i + 18)) {
            continue;
        }
        vec3AddScaled(hit, (Vec3f *)&poly->v[i * 3], (Vec3f *)&poly->v[i * 3 + 9], along);
        delta.x = point->x - hit->x;
        delta.y = point->y - hit->y;
        delta.z = point->z - hit->z;
        distSq = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
        if (distSq < radius * radius) {
            return sqrtf(distSq);
        }
    }
    return 0.0f;
}

/* A vector against a plane's normal. */
#define PDOT(v, p) ((v)->x * (p)->n.x + (v)->y * (p)->n.y + (v)->z * (p)->n.z)

/* One actor against one triangle (plat: the platform it belongs to, or
 * NULL). Returns bit 0: stop testing this actor; bit 1: four contacts, stop;
 * bit 2: the triangle made ripples. Each sphere, last to first, is walked
 * back toward prevPos if it crossed the plane, projected, and tested against
 * the triangle: off it, the edges (recorded for actorCollideWorld); on it, a
 * contact, the actor put back on the surface and its velocity reflected,
 * with the bounce's or the landing's surface effects. Then what the surface
 * does to the actor (SURF_DEADLY, SURF_HURT) and the actor to the platform
 * (flags, push, tilt, spin); a spinning platform carries it round.
 * Spellings (declaration order, fa/fb/fc, refl[], the empty then-arm):
 * notes/matching/collide.md. */
static s32 actorCollidePoly(Actor *actor, Poly *poly, Plat *plat) {
    Vec3f pos;
    Vec3f proj;
    Vec3f hit;
    Vec3f w;
    Vec3f refl[10];
    Vec3f dir;
    Vec3f turn;
    Vec3f relVel;
    Vec3f fromCentre;
    Vec3f bounceVel;
    Vec3f moved;
    u32 others[3];
    Quat axisAngle;
    Quat platTurn;
    Quat tiltTurn;
    u32 axis;
    s32 bounced;
    s32 res;
    s32 i;
    Vec3f *normal;
    s32 onTop;
    u32 k;
    u32 j;
    u32 m;
    f32 depth;
    f32 radius;
    f32 u;
    f32 v;
    f32 s;
    f32 t;
    f32 dist;
    f32 fa;
    f32 fb;
    f32 fc;
    f32 vn;

    bounced = 0;
    res = 0;
    if ((poly->e1v == 0.0f && poly->e2v == 0.0f) || (poly->e1u == 0.0f && poly->e2u == 0.0f)) {
        return 0;
    }
    normal = (Vec3f *)poly;
    for (i = actor->col->sphereCount - 1; i >= 0; i--) {
        if (actor->col->spheres[i].flags & HIT_IGNORE_WORLD) {
            continue;
        }
        if (res & 2) {
            return res;
        }
        if (bounced) {
            actor->vel = bounceVel;
        }
        pos = gSpherePos[i];
        depth = -(pos.x * normal->x + pos.y * normal->y + pos.z * normal->z + poly->d);
        radius = actor->col->spheres[i].radius;
        if (depth > 0.0f) {
            if (!(-(actor->prevPos.x * normal->x + actor->prevPos.y * normal->y + actor->prevPos.z * normal->z + poly->d) <= 0.0f)) {
                continue;
            }
            axis = 0;
            while (depth > 0.0f) {
                vec3Combine(&pos, &pos, 0.9f, &actor->prevPos, 0.1f);
                depth = -(pos.x * normal->x + pos.y * normal->y + pos.z * normal->z + poly->d);
                if (++axis == 20) {
                    pos = actor->prevPos;
                    depth = -(pos.x * normal->x + pos.y * normal->y + pos.z * normal->z + poly->d);
                    break;
                }
            }
        }
        if (radius < -depth) {
            continue;
        }
        vec3AddScaled(&proj, &pos, normal, depth);
        u = (&proj.x)[poly->axisU] - poly->v[poly->axisU];
        v = (&proj.x)[poly->axisV] - poly->v[poly->axisV];
        t = -1.0f;
        if (poly->e1u == 0.0f) {
            s = u / poly->e2u;
            if (s >= -0.001 && s <= 1.001) {
                t = (v - s * poly->e2v) / poly->e1v;
            }
        } else {
            s = (v * poly->e1u - u * poly->e1v) / (poly->e2v * poly->e1u - poly->e2u * poly->e1v);
            if (s >= -0.001 && s <= 1.001) {
                t = (u - s * poly->e2u) / poly->e1u;
            }
        }
        if (t < -0.001 || t + s > 1.001) {
            dist = polyEdgeDist(&pos, poly, radius, &hit);
            if (dist == 0.0f) {
                continue;
            }
            if (normal->y > 0.2 && actor->vel.y < 0.0f) {
                actor->col->contactFlags |= 2;
            } else {
                actor->col->contactFlags |= 4;
            }
            sEdgeHit = hit;
            sEdgeDist = dist;
            sEdgePoly = poly;
            sEntryEdgePoly = NULL;
            sEdgeSphere = i;
            if (plat != NULL && plat->path != NULL && plat->path->wait == -3 && actor->kind == ACTOR_KIND_BALL) {
                if (gGameState[0].level == LEVEL_CARNIVAL_BONUS) {
                    sfxPlayAt(0x6E, &actor->pos, 100, 0x80);
                } else if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
                    bulletMissileEnd(actor);
                    actor->timer = 1;
                }
                if (actor != &gBall) {
                    actor->kind = ACTOR_KIND_PROJECTILE;
                }
                plat->path->wait = 1;
                plat->pathStop = PLAT_STOP_AT_NEXT;
            }
            if (actor->flags & ACTOR_FLAG_ONE_HIT) {
                actor->timer = 1;
                res |= 1;
            }
            bounced = 0;
        } else {
            dist = polyEdgeDist(&sEntryPos, poly, radius, &hit);
            if (dist != 0.0f) {
                sEdgeHit = hit;
                sEdgeDist = dist;
                sEdgePoly = poly;
                sEdgeSphere = i;
                if (sEntryEdgePoly == NULL || sEntryEdgePoly->n.y > poly->n.y) {
                    sEntryEdgePoly = poly;
                }
            }
            actor->col->planes[gContactCount] = poly;
            actor->col->contactFlags |= 1;
            actor->col->points[gContactCount] = proj;
            actor->col->sphereIdx[gContactCount] = i;
            if (normal->y > 0.0f) {
                actor->col->isFloor[gContactCount] = 1;
            }
            gContactCount++;
            if (gContactCount == 4) {
                res |= 2;
            }
            if (gCollideRecordOnly != 0) {
                if (actor == &gCamEye) {
                    gCamera.wallDepth[gContactCount - 1] = -depth;
                }
                return res;
            }
            vec3AddScaled(&actor->pos, &proj, normal, radius);
            VSUB(&actor->pos, &actor->pos, &gSphereOffset[i]);
            if (actor->flags & ACTOR_FLAG_ONE_HIT) {
                actor->timer = 1;
                bounced = 0;
                res |= 1;
            } else {
                refl[sBounceCount] = actor->vel;
                if (plat != NULL) {
                    VSUB(&refl[sBounceCount], &refl[sBounceCount], &plat->act.vel);
                }
                vec3Reflect(&refl[sBounceCount], normal);
                if (sEdgeDist == 0.0f && ABS(actor->vel.y) < 2.0 && actor->vel.y < 0.0f) {
                    refl[sBounceCount].y = 0.0f;
                }
                bounced = 1;
                if ((actor->flags & ACTOR_FLAG_GRAVITY) && ABS(actor->vel.y) < gGravity && actor->speed < gGravity * 2) {
                    bounced = 0;
                } else {
                    if (sPrevContacts[0] != NULL) {
                        for (axis = 0; axis < 4; axis++) {
                            if (sPrevContacts[axis] == poly) {
                                if (actor->col->contactFrames[axis] > 0) {
                                    bounced = 0;
                                }
                            }
                        }
                    }
                    dir = actor->vel;
                    vec3Normalize(&dir);
                    fa = dir.x * normal->x + dir.y * normal->y + dir.z * normal->z;
                    if (fa > -0.3 || (fa > -0.8 && (actor->beh->bounce <= 0.0f || actor->col->onGround != 0))) {
                        bounced = 0;
                    }
                }
                if (bounced == 1) {
                    if (poly->surf == SURF_WATER) {
                        waterSplash(pos.y + depth + 2.0f, actor, (Vec3f *)poly, 1);
                    }
                    if (poly->surf == SURF_RIPPLE) {
                        waterRipples(proj.x + poly->n.x, proj.y + poly->n.y, proj.z + poly->n.z,
                                      MIN(MAX(ABS(PDOT(&actor->vel, poly)) / 4.0f, 1.0f), 5.0f), 2, (Vec3f *)poly,
                                      gTexBlastRing, 0x800);
                        res |= 4;
                    }
                    if (actor->beh->squashMax != 0.0f && !(actor->flags & ACTOR_FLAG_NO_BOUNCE_SQUASH)) {
                        actorSquash(actor, normal, -(actor->vel.x * normal->x + actor->vel.y * normal->y + actor->vel.z * normal->z) / 25.0f,
                                      actor->beh->squashMax);
                    }
                    if (plat != NULL) {
                        if (plat->flags & PLAT_FLAG_CARRIES) {
                            platVelocityAt(&sPlatPush, plat, &actor->pos, 0);
                        }
                        for (k = 0; k < 3; k++) {
                            if (plat->bounceAxes[k] != 0) {
                                Vec3f *rv;

                                sfxPlayAt(0x12, &actor->pos, 100, randInt(0x32) + 100);
                                rv = &refl[sBounceCount];
                                (&rv->x)[k] *= plat->bounce;
                            }
                        }
                    }
                    if (actor->beh->bounce >= 0.0f) {
                        bounceVel = refl[sBounceCount];
                        bounceVel.x *= actor->speed * gSurfTypes[poly->surf].bounce;
                        bounceVel.y *= actor->speed * gSurfTypes[poly->surf].bounce;
                        bounceVel.z *= actor->speed * gSurfTypes[poly->surf].bounce;
                        actor->col->isFloor[gContactCount - 1] = 0;
                        vec3AccScaled(&gBounceSum, &refl[sBounceCount], gSurfTypes[poly->surf].bounce);
                        sBounceCount++;
                        sImpactCount++;
                    } else {
                        bounced = 0;
                        sImpactCount++;
                    }
                }
                if (bounced == 0 || actor->beh->bounce <= 0.0f) {
                    if (poly->surf == SURF_WATER) {
                        waterWake(&pos, &actor->vel, plat, pos.y + depth + 2.0f, sEntrySpeedXZ, (Quat *)poly);
                    }
                    if (poly->surf == SURF_RIPPLE) {
                        vn = PDOT(&actor->vel, poly);
                        if (vn < -0.5) {
                            waterRipples(proj.x + poly->n.x, proj.y + poly->n.y, proj.z + poly->n.z,
                                          MIN(MAX(ABS(vn) / 4.0f, 1.0f), 5.0f), 1, (Vec3f *)poly, gTexBlastRing, 0x800);
                            res |= 4;
                        }
                    }
                    if (poly->n.y > 0.3 || (actor->flags & ACTOR_FLAG_CAP_3D)) {
                        actor->col->plats[0] = plat;
                    }
                }
            }
        }
        if (actor == &gBall && gBallState.kind == BALL_KIND_CBALL && gPlayerActor.anim->seg != 0x41 && gWarpTimer == 0) {
            VSUB(&moved, &gBall.pos, &gBall.prevPos);
            fa = ABS(PDOT(&moved, poly));
            fa = MAX(fa, ABS(PDOT(&gBall.vel, poly)));
            if (gSurfTypes[poly->surf].breakSpeed < fa ||
                (gSurfTypes[poly->surf].breakSpeed < gBall.speed && gSurfTypes[poly->surf].breakSpeed / 1.5 < fa)) {
                ballShatter();
                res |= 1;
                break;
            }
        }
        actorPlaceSpheres(actor);
        if (poly->surf == SURF_DEADLY) {
            if (actor->flags & ACTOR_FLAG_DIES_ON_DEADLY) {
                actor->timer = 1;
                if (actor == &gBall) {
                    ballDestroy();
                    res |= 1;
                    break;
                }
                if (actor == &gPlayerActor) {
                    playerDamage(0, -1);
                    break;
                }
                if (actor->stats->enemyIndex != -1) {
                    nmeKill(&gNmes[actor->stats->enemyIndex]);
                    break;
                }
                goto plat_part;
            }
        }
        if (poly->surf == SURF_HURT) {
            if (actor == &gPlayerActor ||
                (actor == &gBall && gBall.owner == &gPlayerActor && gPlayer.letGoFrames == 0)) {
                playerDamage(0, 1);
                break;
            }
        }
    plat_part:
        if (plat == NULL) {
            continue;
        }
        if ((plat->flags & PLAT_FLAG_BREAKABLE) && (actor->flags & 0x200)) {
            if (actor->speed > 1.0f || (actor->kind == NME_SWISH && i != 0)) {
                plat->flags |= PLAT_FLAG_DESTROY;
            }
        }
        if ((plat->flags & PLAT_FLAG_BOWLING_BREAKS) && actor == &gBall && gBallState.kind == BALL_KIND_BOWLING && actor->speed > 6.0f) {
            if (actor->owner == NULL || (actor->owner == &gPlayerActor && gPlayer.letGoFrames != 0)) {
                plat->flags |= PLAT_FLAG_DESTROY;
            }
        }
        if ((actor->flags & 0x400) && (plat->act.flags & 0x400)) {
            actor->col->plats[0] = plat;
        }
        actor->col->plats[2] = plat;
        if (plat->flags & 8) {
            actor->stats->unk0B = 1;
        }
        if (plat->flags & PLAT_FLAG_HARMFUL) {
            if (actor == &gPlayerActor) {
                playerDamage(1, 1);
                res |= 1;
                break;
            }
            if (actor == &gBall) {
                ballDestroy();
                res |= 1;
                break;
            }
        }
        if (actorTouchWarp(actor, plat) != 0) {
            bounced = 0;
            res |= 1;
            break;
        }
        if (plat->crumb != NULL && plat->crumb->breakAt > 0 && plat->crumb->timer == 0 &&
            !(actor->flags & ACTOR_FLAG_TOUCHED_PLAYER)) {
            plat->crumb->timer = 1;
        }
        if (plat != NULL && plat->path != NULL && plat->path->wait == -3 && actor->kind == ACTOR_KIND_BALL) {
            if (gGameState[0].level == LEVEL_CARNIVAL_BONUS) {
                sfxPlayAt(0x6E, &actor->pos, 100, 0x80);
            } else if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
                bulletMissileEnd(actor);
                actor->timer = 1;
            }
            if (actor != &gBall) {
                actor->kind = ACTOR_KIND_PROJECTILE;
            }
            plat->path->wait = 1;
            plat->pathStop = PLAT_STOP_AT_NEXT;
        }
        if (plat->spin != NULL) {
            turn = plat->spin->turn;
            axis = 0;
            m = 0;
            for (j = 0; j < 3; j++) {
                if (plat->spin->axes.b[j] == 0) {
                    others[m++] = j;
                } else {
                    axis = j;
                }
            }
        }
        if (actor->beh->mass != 0.0f) {
            if (plat->push == NULL || plat->push->unk04 == 0.0f || (actor->flags & ACTOR_FLAG_TOUCHED_PLAYER) ||
                (actor == &gPlayerActor &&
                 (gPlayerActor.stats->state == PLAYER_STATE_BALL || gPlayerActor.stats->state == PLAYER_STATE_AIM_LONG || gPlayerActor.stats->state == PLAYER_STATE_AIM_HIGH))) {
            } else {
                VSUB(&relVel, &actor->vel, &plat->act.vel);
                onTop = 0;
                if (actor->col->plats[0] == plat || actor->col->plats[1] == plat) {
                    onTop = 1;
                    if (plat->act.vel.y <= 0.0f) {
                        relVel.y = -gGravity;
                    } else {
                        relVel.y = -plat->act.vel.y - gGravity;
                    }
                    if ((plat->act.flags & 0x200000) && (actor->flags & 0x200000)) {
                        onTop = 0;
                        if (actor->stats->waterState != WATER_OUT) {
                            relVel.y = relVel.y / 2.0f;
                        } else {
                            plat->act.vel.y *= 0.9;
                            relVel.y /= 1.2;
                        }
                    }
                }
                relVel.x *= actor->beh->mass / plat->push->unk04;
                relVel.y *= actor->beh->mass / plat->push->unk04;
                relVel.z *= actor->beh->mass / plat->push->unk04;
                if (!onTop) {
                    fb = -(normal->x * relVel.x + normal->y * relVel.y + normal->z * relVel.z) - 0.2;
                } else {
                    fb = -relVel.y;
                }
                if (fb > 0.0f) {
                    w = *normal;
                    w.x *= -fb;
                    w.y *= -fb;
                    w.z *= -fb;
                    for (j = 0; j < 3; j++) {
                        if (plat->push->axes[j] == 0) {
                            (&w.x)[j] = 0.0f;
                        }
                    }
                    VADD(&plat->act.vel, &plat->act.vel, &w);
                    plat->act.speed = sqrtf(plat->act.vel.x * plat->act.vel.x + plat->act.vel.y * plat->act.vel.y +
                                            plat->act.vel.z * plat->act.vel.z);
                    if (plat->maxSpeed < plat->act.speed) {
                        plat->act.vel.x *= plat->maxSpeed / plat->act.speed;
                        plat->act.vel.y *= plat->maxSpeed / plat->act.speed;
                        plat->act.vel.z *= plat->maxSpeed / plat->act.speed;
                        plat->act.speed = plat->maxSpeed;
                    }
                }
            }
            if (plat->flags & PLAT_FLAG_SELF_RIGHTING) {
                vecXZSub(&fromCentre, &actor->pos, &plat->act.pos);
                fa = sqrtf(fromCentre.x * fromCentre.x + fromCentre.z * fromCentre.z);
                if (fa != 0.0f) {
                    axisAngle.xyz.z = fromCentre.x / fa;
                    axisAngle.xyz.x = -fromCentre.z / fa;
                    axisAngle.xyz.y = 0.0f;
                    axisAngle.w = actor->beh->mass * actor->vel.y * fa / plat->spin->unk70;
                    axisAngleToQuat(&tiltTurn, &axisAngle);
                    axisAngleToQuat(&platTurn, &plat->act.spin);
                    quatMul(&axisAngle, &platTurn, &tiltTurn);
                    quatToAxisAngle(&plat->act.spin, &axisAngle);
                }
            }
            if ((plat->flags & PLAT_FLAG_TURN_CAPPED) && !(actor->flags & ACTOR_FLAG_TOUCHED_PLAYER)) {
                VSUB(&w, &actor->vel, &plat->act.vel);
                if (actor->flags & ACTOR_FLAG_GRAVITY) {
                    w.y -= gGravity;
                }
                fa = sqrtf((&w.x)[others[0]] * (&w.x)[others[0]] + (&w.x)[others[1]] * (&w.x)[others[1]]);
                if (fa != 0.0f) {
                    (&w.x)[others[0]] /= fa;
                    (&w.x)[others[1]] /= fa;
                }
                fb = (&w.x)[others[0]] * (&poly->n.x)[others[0]] + (&w.x)[others[1]] * (&poly->n.x)[others[1]];
                if (!(fb >= 0.0f)) {
                    VSUB(&dir, &proj, &plat->act.pos);
                    if (plat->spin->angle.y != 0.0f) {
                        vec3RotateY(&dir, &dir, -plat->spin->angle.y);
                    }
                    fc = sqrtf((&dir.x)[others[0]] * (&dir.x)[others[0]] +
                               (&dir.x)[others[1]] * (&dir.x)[others[1]]) * (-fb * fa);
                    fb = (&w.x)[others[0]] * (&dir.x)[others[1]] - (&w.x)[others[1]] * (&dir.x)[others[0]];
                    if (!(ABS(fb) < 0.25)) {
                        fc *= fb;
                        plat->spin->unk20 = 0;
                        fc *= actor->beh->mass;
                        fc /= plat->spin->unk70 * 100000.0f;
                        if (axis == 1) {
                            plat->spin->turn.y += fc;
                        } else {
                            (&plat->spin->turn.x)[axis] -= fc;
                        }
                    }
                }
            }
        }
        if (plat->spin == NULL || (plat->flags & PLAT_FLAG_SELF_RIGHTING)) {
            continue;
        }
        if (!(others[0] < 3 && others[1] < 3)) {
            if (res & 1) {
                break;
            }
            continue;
        }
        if ((&turn.x)[axis] == 0.0f) {
            continue;
        }
        if (actor->col->plats[3] == plat) {
            continue;
        }
        VSUB(&hit, &proj, &plat->act.pos);
        (&hit.x)[axis] = 0.0f;
        fc = sqrtf(hit.x * hit.x + hit.y * hit.y + hit.z * hit.z);
        fa = atan2Table((&hit.x)[others[1]], (&hit.x)[others[0]]);
        if (axis == 1) {
            fa += turn.y;
        } else {
            fa -= (&turn.x)[axis];
        }
        (&dir.x)[others[0]] = (&hit.x)[others[0]] - fc * cosf(fa);
        (&dir.x)[others[1]] = (&hit.x)[others[1]] - fc * sinf(fa);
        (&dir.x)[axis] = 0.0f;
        vec3Normalize(&dir);
        VSUB(&hit, &actor->pos, &proj);
        VADD(&hit, &hit, &gSphereOffset[i]);
        if ((&turn.x)[axis] != 0.0f && (plat->flags & PLAT_FLAG_TURN_CAPPED)) {
            for (j = 0; actor->col->planes[j] != NULL; j++) {
                if (poly != actor->col->planes[j]) {
                    if (VDOT(&dir, (Vec3f *)actor->col->planes[j]) < -0.5) {
                        (&plat->spin->turn.x)[axis] = -(&plat->spin->turn.x)[axis] * actor->beh->bounce;
                    }
                }
            }
        }
        if (axis == 1) {
            continue;
        }
        dir.x *= fc * ABS((&turn.x)[axis]);
        dir.y *= fc * ABS((&turn.x)[axis]);
        dir.z *= fc * ABS((&turn.x)[axis]);
        VADD(&actor->vel, &actor->vel, &dir);
        VSUB(&actor->prevPos, &actor->prevPos, &dir);
        if (sBounceCount != 0) {
            VADD(&bounceVel, &bounceVel, &dir);
            VSUB(&gBounceSum, &gBounceSum, &refl[sBounceCount - 1]);
            vec3AccScaled(&dir, &refl[sBounceCount - 1], actor->speed);
            vec3Normalize(&dir);
            VADD(&gBounceSum, &gBounceSum, &dir);
        }
        actor->speed = sqrtf(actor->vel.x * actor->vel.x + actor->vel.y * actor->vel.y + actor->vel.z * actor->vel.z);
    }
    if (bounced) {
        actor->vel = bounceVel;
    }
    return res;
}

/* The highest floor (normal.y > 0) below pos among the plane actors' and the
 * platforms' triangles: its height below pos, or -1 when there is none, and
 * the triangle and its platform through floor and floorPlat. cache's floor is
 * taken while pos is still above it. */
f32 findFloor(Vec3f *pos, Poly **floor, Plat **floorPlat, Ctx *cache) {
    Vec3f offset;
    Vec3f hit;
    Actor *other;
    Plat *plat;
    Poly *poly;
    f32 dist;
    f32 best;
    u32 i;

    best = 1000000.0f;
    hit = *pos;
    *floor = NULL;
    *floorPlat = NULL;
    if (cache != NULL) {
        poly = cache->unk000;
        if (poly != NULL && poly->n.y >= 0.95 && pos->y >= cache->unk014) {
            *floor = poly;
            *floorPlat = cache->unk178;
            return pos->y - cache->unk014;
        }
    }

    for (other = gPlaneActorList.sentinel.planeNext; other != &gPlaneActorList.sentinel; other = other->planeNext) {
        vecXZSub(&offset, pos, &other->pos);
        if (offset.x * offset.x + offset.z * offset.z > other->radius * other->radius) {
            continue;
        }
        if (pos->y - other->pos.y - other->radius > best) {
            continue;
        }
        for (i = 0; i < other->model->root->mesh->count; i++) {
            dist = polyFloorDist(pos, &other->planes[i], (f32 *)&hit, best);
            if (dist != 1000000.0f) {
                best = dist;
                *floor = &other->planes[i];
            }
        }
    }

    for (plat = gPlatList.sentinel.next; plat != &gPlatList.sentinel; plat = plat->next) {
        if (plat->flags & (PLAT_FLAG_INTANGIBLE | PLAT_FLAG_NO_MODEL)) {
            continue;
        }
        if (pos->y - plat->act.pos.y - plat->act.radius > best) {
            continue;
        }
        vecXZSub(&offset, pos, &plat->act.pos);
        if (offset.x * offset.x + offset.z * offset.z > plat->act.radius * plat->act.radius) {
            continue;
        }
        if (plat->planesFrame < gModeFrames) {
            platUpdatePlanes(plat);
        }
        for (i = 0; i < plat->act.model->root->mesh->count; i++) {
            dist = polyFloorDist(pos, &plat->act.planes[i], (f32 *)&hit, best);
            if (dist != 1000000.0f) {
                best = dist;
                *floor = &plat->act.planes[i];
                *floorPlat = plat;
            }
        }
    }

    dist = -1.0f;
    if (best != 1000000.0f) {
        dist = best;
    }
    return dist;
}

static f32 polyFloorDist(Vec3f *pos, Poly *poly, f32 *hit, f32 maxDist) {
    f32 height;
    f32 u;
    f32 v;
    f32 du;
    f32 dv;

    if (poly->n.y <= 0.0f) {
        return 1000000.0f;
    }
    {
        height = pos->x * poly->n.x + pos->y * poly->n.y + pos->z * poly->n.z + poly->d;
        height = height / poly->n.y;
        if (height > 0.0f && height < maxDist) {
            hit[1] = pos->y - height;
            du = hit[poly->axisU] - poly->v[poly->axisU];
            dv = hit[poly->axisV] - poly->v[poly->axisV];
            v = -1.0f;
            if (poly->e1u == 0.0f) {
                u = du / poly->e2u;
                if (u >= -0.001 && u <= 1.001) {
                    v = (dv - u * poly->e2v) / poly->e1v;
                }
            } else {
                u = (dv * poly->e1u - du * poly->e1v) / (poly->e2v * poly->e1u - poly->e2u * poly->e1v);
                if (u >= -0.001 && u <= 1.001) {
                    v = (du - u * poly->e2u) / poly->e1u;
                }
            }
            if (v < -0.001) {
                return 1000000.0f;
            }
            if (v + u > 1.001) {
                return 1000000.0f;
            }
            return height;
        }
    }
    return 1000000.0f;
}

void polyInit(Poly *poly) {
    u32 i;
    f32 maxN;

    poly->d = -(*(poly->v + 0) * poly->n.x + *(poly->v + 1) * poly->n.y + *(poly->v + 2) * poly->n.z);

    maxN = MAX(ABS(poly->n.x), MAX(ABS(poly->n.y), ABS(poly->n.z)));
    if (maxN == ABS(poly->n.x)) {
        poly->axisU = 1;
        poly->axisV = 2;
    } else if (maxN == ABS(poly->n.y)) {
        poly->axisU = 2;
        poly->axisV = 0;
    } else {
        poly->axisU = 0;
        poly->axisV = 1;
    }

    poly->e1u = *(poly->v + 3 + poly->axisU) - *(poly->v + poly->axisU);
    poly->e2u = *(poly->v + 6 + poly->axisU) - *(poly->v + poly->axisU);
    poly->e1v = *(poly->v + 3 + poly->axisV) - *(poly->v + poly->axisV);
    poly->e2v = *(poly->v + 6 + poly->axisV) - *(poly->v + poly->axisV);

    for (i = 0; i < 3; i++) {
        *(poly->v + i * 3 + 9) = *(poly->v + (i + 1) % 3 * 3) - *(poly->v + i * 3);
        *(poly->v + i * 3 + 10) = *(poly->v + (i + 1) % 3 * 3 + 1) - *(poly->v + i * 3 + 1);
        *(poly->v + i * 3 + 11) = *(poly->v + (i + 1) % 3 * 3 + 2) - *(poly->v + i * 3 + 2);
        *(poly->v + i + 18) = sqrtf(*(poly->v + i * 3 + 9) * *(poly->v + i * 3 + 9) +
                                    *(poly->v + i * 3 + 10) * *(poly->v + i * 3 + 10) +
                                    *(poly->v + i * 3 + 11) * *(poly->v + i * 3 + 11));
        if (*(poly->v + i + 18) != 0.0f) {
            *(poly->v + i * 3 + 9) = *(poly->v + i * 3 + 9) / *(poly->v + i + 18);
            *(poly->v + i * 3 + 10) = *(poly->v + i * 3 + 10) / *(poly->v + i + 18);
            *(poly->v + i * 3 + 11) = *(poly->v + i * 3 + 11) / *(poly->v + i + 18);
        }
    }
}

void polyUpdate(Poly *poly) {
    u32 i;
    f32 maxN;

    poly->d = -(*(poly->v + 0) * poly->n.x + *(poly->v + 1) * poly->n.y + *(poly->v + 2) * poly->n.z);

    maxN = MAX(ABS(poly->n.x), MAX(ABS(poly->n.y), ABS(poly->n.z)));

    if (maxN == ABS(poly->n.x)) {
        poly->axisU = 1;
        poly->axisV = 2;
    } else if (maxN == ABS(poly->n.y)) {
        poly->axisU = 2;
        poly->axisV = 0;
    } else {
        poly->axisU = 0;
        poly->axisV = 1;
    }

    poly->e1u = *(poly->v + 3 + poly->axisU) - *(poly->v + poly->axisU);
    poly->e2u = *(poly->v + 6 + poly->axisU) - *(poly->v + poly->axisU);
    poly->e1v = *(poly->v + 3 + poly->axisV) - *(poly->v + poly->axisV);
    poly->e2v = *(poly->v + 6 + poly->axisV) - *(poly->v + poly->axisV);

    for (i = 0; i < 3; i++) {
        *(poly->v + i * 3 + 9) = *(poly->v + (i + 1) % 3 * 3) - *(poly->v + i * 3);
        *(poly->v + i * 3 + 10) = *(poly->v + (i + 1) % 3 * 3 + 1) - *(poly->v + i * 3 + 1);
        *(poly->v + i * 3 + 11) = *(poly->v + (i + 1) % 3 * 3 + 2) - *(poly->v + i * 3 + 2);
        if (*(poly->v + i + 18) != 0.0f) {
            *(poly->v + i * 3 + 9) = *(poly->v + i * 3 + 9) / *(poly->v + i + 18);
            *(poly->v + i * 3 + 10) = *(poly->v + i * 3 + 10) / *(poly->v + i + 18);
            *(poly->v + i * 3 + 11) = *(poly->v + i * 3 + 11) / *(poly->v + i + 18);
        }
    }
}

void actorPlaceSpheres(Actor *actor) {
    Vec3f *pos;
    Vec3f *offset;
    u32 i;

    pos = gSpherePos;
    offset = gSphereOffset;
    for (i = 0; i < actor->col->sphereCount; i++) {
        if (actor->col->spheres[i].flags & HIT_CENTRED) {
            pos[i] = actor->pos;
            offset[i].x = offset[i].y = offset[i].z = 0.0f;
        } else if (actor->col->spheres[i].flags & HIT_ABSOLUTE) {
            pos[i] = actor->col->spheres[i].pos;
            offset[i].x = pos[i].x - actor->pos.x;
            offset[i].y = pos[i].y - actor->pos.y;
            offset[i].z = pos[i].z - actor->pos.z;
        } else {
            vec3RotateQuat(&offset[i], &actor->col->spheres[i].pos, &actor->orient);
            pos[i].x = offset[i].x + actor->pos.x;
            pos[i].y = offset[i].y + actor->pos.y;
            pos[i].z = offset[i].z + actor->pos.z;
        }
    }
}

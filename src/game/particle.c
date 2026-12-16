/*
 * The particle system: a pool of 120 particles (Pcl: an actor plus a
 * sprite, include/particle.h), each of one of 24 kinds (PclKind: actor
 * flags, lifetime, radius, damping, the kind it turns into when it dies)
 * drawing an animated sprite from one of 38 textures (PclTex, frames named
 * "<name>NN.bmp").
 *
 * Entry points: pclInit (the scene loaders), pclSpawn, pclUpdateAll
 * (levelUpdate), and the patterns built on pclSpawn: pclRingScaled, pclRing,
 * pclRingRandom, pclBurst, pclRing5; colourPuffRing.
 *
 * Object boundaries, rodata ownership and measurements:
 * notes/matching/particle.md.
 */

#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "bullet.h"
#include "camera.h"
#include "crc.h"
#include "draw.h"
#include "game.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "maths.h"
#include "menu.h"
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
#include "wind.h"
#include "worldobj.h"

/* A particle kind (gPclKinds, indexed by Pcl.kind). */
typedef struct PclKind {
    /* 0x00 */ u32 actFlags;  /* the actor's flags */
    /* 0x04 */ u16 life;      /* lifetime in frames, */
    /* 0x06 */ s16 lifeRand;  /* plus randInt(lifeRand) */
    /* 0x08 */ f32 radius;
    /* 0x0C */ f32 damping;
    /* 0x10 */ s32 next;      /* the kind it turns into when it dies, or PCL_NONE */
} PclKind; /* 0x14 */


/* run 48 opens with this pair; this object owns the run, so its float
 * constants are plain literals (notes/matching/particle.md) */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* One animated texture of the particle system: the frames' pictures, how
 * many, and the base name they are found by. */
typedef struct PclTex {
    /* 0x00 */ Texture **frames;
    /* 0x04 */ s16  count;
    /* 0x06 */ s16  fixedCount;     /* set when count is given and not to be counted */
    /* 0x08 */ char name[8];
} PclTex; /* 0x10 */

/* This object's .data, in the ROM's order (notes/matching/particle.md). */

/* Set to turn particles off: pclSpawn makes none. */
static s32 gPclOff = 0;
/* The textures; pclInit counts and binds their frames. options.c points
 * sprites at [33] and [34]. */
PclTex gPclTex[PCL_TEX_COUNT] = {
    { NULL, 0, 0, "smoke" },
    { NULL, 0, 0, "smk" },
    { NULL, 0, 0, "plat" },
    { NULL, 0, 0, "ai_spl" },
    { NULL, 0, 0, "bstar" },
    { NULL, 0, 0, "glow" },
    { NULL, 0, 0, "newisp" },
    { NULL, 0, 0, "photon" },
    { NULL, 0, 0, "sfair" },
    { NULL, 0, 0, "fardus" },
    { NULL, 0, 0, "score" },
    { NULL, 4, 4, "fardus" },
    { NULL, 0, 0, "acard00" },
    { NULL, 0, 0, "ballg2" },
    { NULL, 0, 0, "popa" },
    { NULL, 0, 0, "popb" },
    { NULL, 0, 0, "egg" },
    { NULL, 0, 0, "tear" },
    { NULL, 0, 0, "p" },
    { NULL, 0, 0, "marble" },
    { NULL, 0, 0, "firea" },
    { NULL, 0, 0, "fireb" },
    { NULL, 0, 0, "splat" },
    { NULL, 0, 0, "heart" },
    { NULL, 0, 0, "star" },
    { NULL, 0, 0, "balls" },
    { NULL, 0, 0, "bubble" },
    { NULL, 0, 0, "glob" },
    { NULL, 0, 0, "eolgb" },
    { NULL, 0, 0, "eolcl" },
    { NULL, 0, 0, "trop00" },
    { NULL, 0, 0, "puff" },
    { NULL, 0, 0, "cross" },
    { NULL, 0, 0, "horn00" },
    { NULL, 0, 0, "note00" },
    { NULL, 0, 0, "ohno" },
    { NULL, 0, 0, "rgarib" },
    { NULL, 0, 0, "traj" },
};
/* What each kind's sprite animates from, indexed like gPclKinds; each
 * entry names a gPclTex record through a cast. */
WidgetDesc gPclSprites[PCL_KIND_COUNT] = {
    { (WidgetSub *)&gPclTex[0], 0, 5, 160, 16, 32, 64, 1, 0 },
    { (WidgetSub *)&gPclTex[1], 32, 2, 160, 32, 96, 96, 1, 0 },
    { (WidgetSub *)&gPclTex[2], 0, 1, 128, 128, 32, 32, 0, 0 },
    { (WidgetSub *)&gPclTex[3], 0, 5, 248, 32, 54, 32, 1, 0 },
    { NULL, 0, 0, 0, 0, 0, 0, 0, 0 },
    { (WidgetSub *)&gPclTex[4], 0, 2, 255, 50, 96, 96, 1, 0 },
    { (WidgetSub *)&gPclTex[5], 16, 1, 255, 50, 96, 96, 1, 0 },
    { (WidgetSub *)&gPclTex[6], 16, 2, 255, 255, 64, 64, 1, 0 },
    { (WidgetSub *)&gPclTex[7], 0, 4, 255, 128, 80, 32, 1, 0 },
    { (WidgetSub *)&gPclTex[8], 0, 3, 255, 30, 128, 128, 1, 0 },
    { (WidgetSub *)&gPclTex[9], 32, 2, 200, 100, 112, 112, 1, 0 },
    { (WidgetSub *)&gPclTex[11], 0, 2, 255, 255, 96, 96, 1, 0 },
    { (WidgetSub *)&gPclTex[8], 0, 5, 255, 100, 128, 64, 1, 0 },
    { (WidgetSub *)&gPclTex[37], 0, 7, 128, 128, 32, 32, 1, 0 },
    { (WidgetSub *)&gPclTex[14], 0, 5, 255, 255, 64, 100, 0, 0 },
    { (WidgetSub *)&gPclTex[15], 0, 5, 255, 0, 2, 200, 1, 0 },
    { (WidgetSub *)&gPclTex[18], 0, 4, 255, 255, 64, 64, 1, 0 },
    { (WidgetSub *)&gPclTex[22], 16, 2, 255, 255, 64, 64, 0, 0 },
    { (WidgetSub *)&gPclTex[23], 16, 5, 255, 0, 64, 128, 1, 0 },
    { (WidgetSub *)&gPclTex[24], 0, 5, 255, 0, 64, 16, 1, 0 },
    { (WidgetSub *)&gPclTex[26], 0, 0, 155, 155, 32, 32, 1, 0 },
    { (WidgetSub *)&gPclTex[31], 0, 5, 255, 0, 48, 0, 1, 0 },
    { (WidgetSub *)&gPclTex[37], 0, 5, 255, 0, 32, 32, 1, 0 },
    { (WidgetSub *)&gPclTex[10], 0, 5, 255, 0, 64, 64, 1, 0 },
};
/* The kinds, indexed by PclKindId. */
static PclKind gPclKinds[PCL_KIND_COUNT] = {
    { 0x0, 20, 0, 5.0f, 0.7f, 24 },
    { 0x0, 0, 0, 5.0f, 0.9f, 24 },
    { 0x1, 20, 0, 5.0f, 0.8f, 24 },
    { 0x1, 20, 0, 5.0f, 0.8f, 24 },
    { 0x1, 13, 6, 5.0f, 0.87f, 24 },
    { 0x800000, 0, 0, 5.0f, 0.7f, 24 },
    { 0x0, 30, 8, 5.0f, 0.7f, 24 },
    { 0x0, 18, 8, 5.0f, 1.0f, 24 },
    { 0x40000091, 30, 10, 7.0f, 0.8f, 5 },
    { 0x0, 12, 0, 5.0f, 0.8f, 24 },
    { 0x0, 0, 0, 5.0f, 0.8f, 24 },
    { 0x0, 0, 0, 5.0f, 0.8f, 24 },
    { 0x800000, 6, 0, 5.0f, 1.0f, 24 },
    { 0x40000010, 60, 0, 5.0f, 1.0f, 5 },
    { 0x0, 3, 0, 0.0f, 1.0f, 24 },
    { 0x0, 4, 0, 0.0f, 1.0f, 24 },
    { 0x1000000, 20, 0, 0.0f, 1.0f, 24 },
    { 0x800000, 0, 0, 0.0f, 0.0f, 24 },
    { 0x0, 14, 10, 0.0f, 0.8f, 24 },
    { 0x800000, 8, 0, 0.0f, 0.0f, 24 },
    { 0x0, 1000, 5, 0.0f, 1.0f, 24 },
    { 0x0, 10, 5, 0.0f, 0.7f, 24 },
    { 0x0, 12, 0, 5.0f, 0.8f, 24 },
    { 0x0, 40, 0, 5.0f, 1.0f, 24 },
};

/* This object's .bss: each particle's ActBeh, then the pool. */
ActBeh gPclBeh[PCL_MAX];
Pcl gPcls[PCL_MAX];

int sprintf(char *dst, const char *fmt, ...);

/* Sets the particle system up. Counts the frames of every texture whose
 * count is not given, by asking for "<name>01.bmp", "<name>02.bmp", ... until
 * one is missing; allocates one array for all the frames ("SFL_Tex") and
 * shares it out, binding each frame; then clears the 120 particles and gives
 * each its ActBeh. (The loop forms: notes/matching/particle.md.) */
void pclInit(void) {
    char name[0x100];
    Texture *pic;
    s32 i;
    s32 n;
    s32 total;
    s32 more;

    total = 0;
    for (i = 0; i < PCL_TEX_COUNT; i++) {
        more = 1;
        if (gPclTex[i].fixedCount != 0) {
            total += gPclTex[i].count;
        } else {
            n = 0;
            while (more == 1) {
                sprintf(name, "%s%02d.bmp", gPclTex[i].name, n + 1);
                texFind(&pic, crcString(name), 0);
                if (pic == 0) {
                    more = 0;
                } else {
                    n++;
                }
            }
            gPclTex[i].count = n;
            total += n;
        }
    }
#ifdef GLOVER_PORT
    gPclTex[0].frames = jalloc(total * (s32)sizeof(Texture *), 0, "SFL_Tex");
#else
    gPclTex[0].frames = jalloc(total * 4, 0, "SFL_Tex");
#endif
    for (i = 0; i < PCL_TEX_COUNT; i++) {
        if (i != 0) {
            gPclTex[i].frames = gPclTex[i - 1].frames + gPclTex[i - 1].count;
        }
        if (gPclTex[i].count != 0) {
            for (n = 0; n < gPclTex[i].count; n++) {
                sprintf(name, "%s%02d.bmp", gPclTex[i].name, n + 1);
                texFind(&pic, crcString(name), 1);
                gPclTex[i].frames[n] = pic;
            }
        }
    }
    for (n = 0; n < PCL_MAX; n++) {
        gPcls[n].inUse = 0;
        memZero(&gPcls[n].act, sizeof(Actor));
        gPcls[n].act.beh = &gPclBeh[n];
        gPcls[n].act.kind = 3;
        gPcls[n].act.damping = 0.7f;
        gPcls[n].act.beh->spinDamping = 1.0f;
        gPcls[n].act.flags = ACTOR_FLAG_GRAVITY | ACTOR_FLAG_NO_PLANES;
        gPcls[n].act.beh->mass = 0.0f;
        gPcls[n].act.beh->maxSpeed = 10.0f;
        gPcls[n].act.beh->bounce = 0.9f;
        gPcls[n].act.beh->minSpeed = 0.2f;
        gPcls[n].act.beh->slopeLimit = 0.1f;
        gPcls[n].act.beh->damping = gPcls[n].act.damping;
        gPcls[n].act.beh->squashMax = 0.0f;
        gPcls[n].act.orient = gQuatIdentity;
        gPcls[n].act.scale.x = 1.0f;
        gPcls[n].act.scale.y = 1.0f;
        gPcls[n].act.scale.z = 1.0f;
        gPcls[n].spr.next = NULL;
    }
}

/* Makes a particle of the given kind at `pos`, moving by `vel`, and returns
 * it; NULL when particles are off, when the place is too far from the camera
 * (1500 units, except in level 0x28) or behind it, or when the pool is full.
 * `reuse` is a particle to reuse instead of taking a free one (pclRetire
 * passes the dying one); `after` is the sprite the new one is linked behind.
 * Kinds from PCL_SCORE up are PCL_SCORE drawn with frame kind - PCL_SCORE.
 * The chained assignments are the ROM's store order. */
Pcl *pclSpawn(s32 kind, Vec3f *pos, Vec3f *vel, Spr *after, Pcl *reuse) {
    Pcl *p = reuse;
    s32 i;

    if (gPclOff != 0) {
        return NULL;
    }
    if (gGameState[0].level != LEVEL_SPACE_BOSS_2) {
        if (vec3DistSq(&gCamEye.pos, pos) > 2250000.0f) {
            return NULL;
        }
    }
    if (!actorFacesPoint(&gCamEye, pos, 3.1415927f)) {
        return NULL;
    }
    if (p == NULL) {
        i = 0;
        while (gPcls[i].inUse != 0) {
            i++;
        }
        if (i >= PCL_MAX) {
            return NULL;
        }
        p = &gPcls[i];
    }
    p->act.vel = *vel;
    if (kind >= PCL_SCORE) {
        p->kind = PCL_SCORE;
        p->act.vel.y = 1.0f;
    } else {
        p->kind = kind;
        p->spr.anim.frame = 0;
    }
    p->act.model = NULL;
    p->act.rot.x = 0.0f;
    p->act.rot.y = 0.0f;
    p->act.rot.z = 0.0f;
    p->act.scale.x = 1.0f;
    p->act.scale.y = 1.0f;
    p->act.scale.z = 1.0f;
    p->act.radius = gPclKinds[p->kind].radius;
    p->act.flags = gPclKinds[p->kind].actFlags;
    p->act.damping = p->act.beh->damping = gPclKinds[p->kind].damping;
    p->act.pos = *pos;
    p->act.prevPos = *pos;
    p->act.liveState = p->inUse = 1;
    p->act.timer = p->life = gPclKinds[p->kind].life + randInt(gPclKinds[p->kind].lifeRand);
    if (gPclSprites[p->kind].frames != NULL && gPclSprites[p->kind].frames->frames != NULL) {
        sprAnimStart(&p->spr, &gPclSprites[p->kind], p->life);
        if (kind >= PCL_SCORE) {
            p->spr.anim.frame = kind - PCL_SCORE;
            p->spr.pic = p->spr.anim.desc.frames->frames[p->spr.anim.frame];
        }
        p->spr.b = p->spr.g = p->spr.r = 0xFF;
        p->spr.offsetX = -p->spr.pic->width / 2;
        p->spr.offsetY = -p->spr.pic->height / 2;
        p->spr.pos = p->act.pos;
        sprLink(&p->spr, after);
    } else {
        p->spr.pic = NULL;
        p->spr.anim.desc.mode = SPR_ANIM_OFF;
        p->act.alpha = 0x64;
    }
    if (p->act.flags & (ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD)) {
        actorAllocParts(&p->act, ACTOR_PART_COL);
        p->act.col->spheres[0].radius = p->act.col->spheres[0].targetRadius = p->act.radius;
    }
    if (p->kind == PCL_TRAJ) {
        actorAllocParts(&p->act, ACTOR_PART_SHADOW | ACTOR_PART_STATS);
    }
    return p;
}

/* Retires a particle: replaces it by its kind's successor (PclKind.next),
 * or frees it when there is none. `__inline`: pclUpdateAll has the body
 * open-coded twice and the ROM has the function as well. */
__inline void pclRetire(Pcl *p) {
    if (gPclKinds[p->kind].next != PCL_NONE) {
        p->inUse = 0;
        sprUnlink(&p->spr);
        pclSpawn(gPclKinds[p->kind].next, &p->act.pos, &gVec3Zero, 0, p);
    } else {
        sprUnlink(&p->spr);
        actorUnlink(&p->act);
        p->inUse = 0;
        if (p == gPlayer.ballCopy) {
            gPlayer.ballCopy = NULL;
        }
        actorFreeBlocks(&p->act, ACTOR_PART_COL | ACTOR_PART_ANIM | ACTOR_PART_SHADOW | ACTOR_PART_STATS);
    }
}

/* The particles' frame. For each one in use: a PCL_TRAJ particle sheds a
 * PCL_TRAIL one of its own colour; a particle whose kind has frames but
 * which has no picture is retired at once; otherwise PCL_BURSTER shrinks,
 * the sprite follows the actor, the actor is moved (actorUpdate) unless flag
 * 0x800000 says not to, PCL_BUBBLE pulses its size and wanders, and the
 * lifetime in act.timer counts down -- at zero PCL_BURSTER bursts (one
 * smoke particle, or a ring of three and a double-size one) and the particle
 * is retired. */
void pclUpdateAll(void) {
    Vec3f wander;
    Pcl *spawned;
    s32 i;
    f32 pulse;
    Vec3f *scale;

    for (i = 0; i < PCL_MAX; i++) {
        if (gPcls[i].inUse) {
            if (gPcls[i].kind == PCL_TRAJ) {
                spawned = pclSpawn(PCL_TRAIL, &gPcls[i].act.pos, &gVec3Zero, 0, 0);
                if (spawned != NULL) {
                    spawned->spr.r = gPcls[i].spr.r;
                    spawned->spr.g = gPcls[i].spr.g;
                    spawned->spr.b = gPcls[i].spr.b;
                }
            }
            if (gPclSprites[gPcls[i].kind].frames != NULL && gPclSprites[gPcls[i].kind].frames->frames != NULL &&
                gPcls[i].spr.pic == NULL) {
                pclRetire(&gPcls[i]);
            } else {
                if (gPcls[i].kind == PCL_BURSTER) {
                    /* through a pointer: notes/matching/particle.md */
                    scale = &gPcls[i].act.scale;
                    scale->x *= 0.94;
                    scale->y *= 0.94;
                    scale->z *= 0.94;
                }
                if (gPcls[i].spr.pic != NULL) {
                    gPcls[i].spr.pos = gPcls[i].act.pos;
                }
                if (!(gPcls[i].act.flags & 0x800000)) {
                    actorUpdate(&gPcls[i].act);
                }
                if (gPcls[i].kind == PCL_BUBBLE) {
                    pulse = sineWave(10.0f, gPcls[i].act.timer * 6, 0) * 7.0f;
                    gPcls[i].spr.scaleX = pulse + 32.0f;
                    gPcls[i].spr.scaleY = 32.0f - pulse;
                    if (randInt(3) == 1) {
                        wander.x = 0.7f;
                        wander.z = 0.0f;
                        vec3RotateY(&wander, &wander, gModeFrames);
                        gPcls[i].act.vel.x *= 0.5;
                        gPcls[i].act.vel.z *= 0.5;
                        gPcls[i].act.vel.x += wander.x;
                        gPcls[i].act.vel.z += wander.z;
                    }
                }
                if (gPcls[i].act.timer > 0) {
                    gPcls[i].act.timer--;
                    if (gPcls[i].act.timer == 0) {
                        if (gPcls[i].kind == PCL_BURSTER) {
                            if (gPcls[i].act.flags & 0x2000) {
                                pclSpawn(PCL_SMOKE, &gPcls[i].act.pos, &gVec3Zero, 0, 0);
                            } else {
                                pclRing(&gPcls[i].act.pos, 3, 5.0f);
                                spawned = pclSpawn(PCL_SMOKE, &gPcls[i].act.pos, &gVec3Zero, 0, 0);
                                if (spawned != NULL) {
                                    spawned->spr.scaleX *= 2;
                                    spawned->spr.scaleY *= 2;
                                    spawned->spr.anim.desc.scaleStart *= 2;
                                    spawned->spr.anim.desc.scaleEnd *= 2;
                                }
                            }
                        }
                        pclRetire(&gPcls[i]);
                    }
                }
            }
        }
    }
}

/* n smoke particles thrown out in a ring from a random start angle, every
 * second one flipped, each `scale` times the size and speed. */
void pclRingScaled(Vec3f *pos, s32 n, f32 y, f32 scale) {
    Vec3f v;
    f32 step;
    f32 ang;
    s32 i;
    f32 r;
    Pcl *p;

    step = 6.283185308 / n;
    ang = randInt(6);
    /* a variable, loaded before the loop test: owner ruling 2026-12-01 */
    r = 4.0f;
    for (i = 0; i < n; i++) {
        v = gVec3Zero;
        v.x = r * scale;
        vec3RotateY(&v, &v, ang);
        v.y = y;
        ang = angleWrap(ang + step);
        p = pclSpawn(PCL_SMOKE, pos, &v, 0, 0);
        if (p != NULL) {
            if (i & 1) {
                p->spr.flags |= SPR_FLAG_FLIP_Y;
            }
            p->spr.scaleX *= scale;
            p->spr.scaleY *= scale;
            p->spr.anim.desc.scaleEnd *= scale;
            p->spr.anim.desc.scaleStart *= scale;
        }
    }
}

/* n smoke particles thrown out in a ring, every second one flipped. */
void pclRing(Vec3f *pos, s32 n, f32 y) {
    Vec3f v;
    f32 step;
    f32 ang;
    s32 i;
    f32 r;
    Pcl *p;

    step = 6.283185308 / n;
    ang = randInt(6);
    /* a variable, loaded before the loop test: owner ruling 2026-12-01 */
    r = 4.0f;
    for (i = 0; i < n; i++) {
        v = gVec3Zero;
        v.x = r;
        vec3RotateY(&v, &v, ang);
        v.y = y;
        ang = angleWrap(ang + step);
        p = pclSpawn(PCL_SMOKE, pos, &v, 0, 0);
        if (p != NULL && (i & 1)) {
            p->spr.flags |= SPR_FLAG_FLIP_Y;
        }
    }
}

/* n PCL_AI_SPL particles thrown out in a ring at random speeds. */
void pclRingRandom(Vec3f *pos, s32 n, f32 y) {
    Vec3f v;
    f32 step;
    f32 ang;
    s32 i;
    f32 r;
    Pcl *p;

    step = 6.283185308 / n;
    ang = randInt(6);
    /* a variable, loaded before the loop test: owner ruling 2026-12-01 */
    r = 4.0f;
    for (i = 0; i < n; i++) {
        v = gVec3Zero;
        v.x = r + randInt(3);
        vec3RotateY(&v, &v, ang);
        v.y = y + randInt(9);
        ang = angleWrap(ang + step);
        p = pclSpawn(PCL_AI_SPL, pos, &v, 0, 0);
        if ((i & 1) && p != NULL) {
            p->spr.flags |= SPR_FLAG_FLIP_X;
        }
    }
}

/* Six colour puffs thrown out in a ring from the point 5 units from `pos`
 * towards the camera. */
void colourPuffRing(Vec3f *pos) {
    Vec3f vel;
    Vec3f at;
    s32 i;

    at.x = gCamEye.pos.x - pos->x;
    at.y = gCamEye.pos.y - pos->y;
    at.z = gCamEye.pos.z - pos->z;
    vec3Normalize(&at);
    at.x *= 5.0f;
    at.y *= 5.0f;
    at.z *= 5.0f;
    at.x += pos->x;
    at.y += pos->y;
    at.z += pos->z;
    for (i = 0; i < 6; i++) {
        vel = gVec3Zero;
        vel.x = 6.0f;
        vel.y = 3.0f;
        vec3RotateY(&vel, &vel, i);
        colourPuffSpawn(&at, &vel, 4.0f);
    }
}

/* n particles of `kind` thrown up and out in a ring; PCL_STAR ones are
 * moved by physics, faster and twice the size. */
void pclBurst(Vec3f *pos, s32 n, s16 kind) {
    Vec3f v;
    f32 step;
    f32 ang;
    s32 i;
    f32 r;
    Pcl *p;

    step = 6.283185308 / n;
    ang = (f32)randInt(0x3E) / 10.0;
    /* a variable, loaded before the loop test: owner ruling 2026-12-01 */
    r = 4.0f;
    for (i = 0; i < n; i++) {
        v = gVec3Zero;
        v.x = r;
        vec3RotateY(&v, &v, ang);
        v.y = (randInt(10) / 40.0f + 1.0f) * 10.0f;
        ang += step;
        p = pclSpawn(kind, pos, &v, 0, 0);
        if (kind == PCL_STAR && p != NULL) {
            p->act.flags &= ~0x800000;
            p->act.damping = 0.9f;
            p->act.beh->damping = 0.9f;
            p->act.vel.y = 8.0f;
            p->act.vel.x *= 2;
            p->act.vel.z *= 2;
            p->spr.anim.desc.scaleStart *= 2;
            p->spr.anim.desc.scaleEnd *= 2;
            p->spr.scaleX *= 2;
            p->spr.scaleY *= 2;
        }
    }
}

/* Five double-size smoke particles in a ring 16 units out from `pos`,
 * drifting outwards. */
void pclRing5(Vec3f *pos, f32 y) {
    Vec3f v;
    Vec3f dir;
    f32 step;
    f32 ang;
    s32 i;
    Pcl *p;

    step = 6.283185308 / 5;
    ang = randInt(6);
    for (i = 0; i < 5; i++) {
        v.x = 16.0f;
        v.z = 0.0f;
        vec3RotateY(&v, &v, ang);
        v.y = y;
        vecXZCopy(&dir, &v);
        dir.x *= 0.2;
        dir.y = 0.0f;
        dir.z *= 0.2;
        v.x += pos->x;
        v.y += pos->y;
        v.z += pos->z;
        ang += step;
        p = pclSpawn(PCL_SMOKE, &v, &dir, 0, 0);
        if (p != NULL) {
            if (i & 1) {
                p->spr.flags |= SPR_FLAG_FLIP_X;
            }
            p->spr.scaleX *= 2;
            p->spr.scaleY *= 2;
            p->spr.anim.desc.scaleEnd *= 2;
            p->spr.anim.desc.scaleStart *= 2;
        }
    }
}

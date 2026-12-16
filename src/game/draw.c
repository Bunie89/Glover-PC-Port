/*
 * Actors' models and the draw pass. actorAllocParts gives an actor its
 * optional sub-records ("ActBeh%d", "ActCol%d", "Act_Anim", "Act_Shad",
 * "Act_Stats"); actorLoadModel binds a model from the object banks;
 * loadCommonModels loads the models every level uses. Every frame
 * buildStatMtx bakes the matrices of static actors, and drawScene ("NEAR")
 * draws the actor lists in passes (opaque, translucent, the third pass with
 * the shadows, footprints and ribbons, the overlay list) through actorDraw,
 * which animates the model (animStep) and draws its node tree
 * (mdlDrawNode: key tracks, matrices, display lists or meshes). meshWaveUv
 * and meshScrollUv animate a mesh's texture coordinates.
 *
 * Main records: MdlNode, ActSkel, ActCol, ActShad (include/draw.h).
 * Object boundaries, rodata ownership and measurements: notes/matching/draw.md.
 */
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "PR/os.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "crc.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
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
#include "prof.h"
#include "records.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"
#include "worldobj.h"
#ifdef GLOVER_PORT
#include "port_gfx.h"
#include <string.h>
#endif

/* This object's .data, in the ROM's order. Pieces nothing references are
 * marked UNKNOWN; each is the smallest declaration that keeps the next
 * address. */
static s32 gActColCount = 0;
static s32 gActBehCount = 0;
s32 D_801EC818 = 0;
/* UNKNOWN: 0x44 zero bytes. */
static s32 D_801EC81C[17] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
s32 gFgObjCount = 0;
/* UNKNOWN: two zero bytes; the u8 behind them would otherwise sit at
 * 0x801EC864. */
static s16 D_801EC864 = 0;
static u8 sDrawNoCull = 0;
static s32 gMdlDepth = 0;
s32 gFrameMtxCount = 0;
static s32 gMtxLoadDepth = 0;
/* UNKNOWN: a zero word. */
static s32 D_801EC874 = 0;
s16 gDrawAlpha = 0x8F;
static s16 gDrawActorAlpha = 0;
static u8 sDrawNoStatMtx = 0;
/* UNKNOWN: two display lists nothing references by name, the first for a
 * fogged and the second for a plain shaded opaque surface. */
static Gfx D_801EC880[6] = {
    gsDPPipeSync(),
    gsDPSetCycleType(G_CYC_2CYCLE),
    gsSPSetGeometryMode(G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH | G_CULL_BACK | G_FOG),
    gsDPSetRenderMode(G_RM_FOG_SHADE_A, G_RM_AA_ZB_OPA_SURF2),
    gsDPSetCombineMode(G_CC_DECALRGB, G_CC_MODULATERGB2),
    gsSPEndDisplayList(),
};
static Gfx D_801EC8B0[6] = {
    gsDPPipeSync(),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsSPSetGeometryMode(G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH | G_CULL_BACK),
    gsDPSetRenderMode(G_RM_AA_ZB_OPA_SURF, G_RM_AA_ZB_OPA_SURF2),
    gsDPSetCombineMode(G_CC_MODULATERGB, G_CC_MODULATERGBA),
    gsSPEndDisplayList(),
};
/* UNKNOWN: a zero word. */
static s32 D_801EC8E0 = 0;
static u8 gDrawStateDirty = 1;
static f32 sMeshWaveUDiv = 1.0f;
static f32 sMeshWaveVDiv = 0.5f;
static s32 sMeshWaveAbsolute = 0;

/* run 20 opens with this pair; this object owns the run, so its float
 * constants are plain literals (notes/matching/draw.md) */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* The flags word at MdlNode+0x30 is tested both as a full word (& 0x82) and as
 * its high half (& 8, & 0x80): the ROM uses lw for one and lhu for the
 * other, which is what the union spells. */
typedef struct Anim {
    /* 0x00 */ u8   pad00[0x10];
    /* 0x10 */ s16  nPos;
    /* 0x12 */ s16  nRot;
    /* 0x14 */ u8   pad14[0xC];
    /* 0x20 */ MdlKey *pos;
    /* 0x24 */ MdlKey *rot;
} Anim;

/* The relocatable object the loader walks in mdlNodeReloc: an s32 byte size
 * followed by the node itself, so the next object starts `size` bytes on.
 * RelocNode is MdlNode (include/draw.h) as the loader sees it before its pointers
 * are fixed up: every pointer an offset, a u32. */
typedef struct RelocNode {
    /* 0x00 */ u8   pad00[0x0C];
    /* 0x0C */ u8   relocated;
    /* 0x0D */ u8   pad0D[0x7];
    /* 0x14 */ u32  mesh;
    /* 0x18 */ u32  pad18;
    /* 0x1C */ u32  scale;
    /* 0x20 */ u32  pos;
    /* 0x24 */ u32  rot;
    /* 0x28 */ u8   pad28[0xA];
    /* 0x32 */ s16  flags;
    /* 0x34 */ struct RelocNode *child;
    /* 0x38 */ struct RelocNode *next;
} RelocNode;

typedef struct RelocNodeSub {
    /* 0x00 */ u32 unk00;
    /* 0x04 */ u32 verts;
    /* 0x08 */ u32 tris;
} RelocNodeSub;

typedef struct Chunk {
    /* 0x00 */ s32  size;
    /* 0x04 */ RelocNode node;
} Chunk;

/* Three globals that have to be one struct, not three scalars. As separate
 * scalars gcc 2.7 proves the loads cannot alias the neighbouring struct
 * stores and hoists them; as struct members MEM_IN_STRUCT_P pins them where
 * the ROM has them. The same rule applies to the fog block below. */
typedef struct Vec3fG {
    /* 0x00 */ f32 x;
    /* 0x04 */ f32 y;
    /* 0x08 */ f32 z;
} Vec3fG;

extern Chunk  *gRelocBase;
extern RelocNode   *gRelocNode;

/* D_80269F80, D_80269F84 and D_8026A054 are this object's fields at +0x10,
 * +0x14 and +0xE4. The target's `addiu $v0,$v0,-0xE4` is cc1's related-value
 * CSE, which only fires when the addresses share one symbol. */
extern u8      gMicrocodeDefault;
extern u8      gDrawPass3;
extern u8      gVtxBufs[];
extern u8     *gVtxHead;
extern Gfx    *gDisplayListHead;
#ifdef GLOVER_PORT
/* Splat's D_80289310 is SprList.count at gSprs + 0x38. */
#define D_80289310 gSprs.count
#else
extern s32     D_80289310;
#endif
extern Vec3fG  gDrawScale;
extern Mtx    *gDrawStatMtx;
extern u8      gDrawUseStatMtx;
extern Vec3fG  gMdlScale[];
extern Actor  *gDrawActor;

extern void guTranslateF(f32 *m, f32 x, f32 y, f32 z);
extern void guScaleF(f32 *m, f32 x, f32 y, f32 z);
extern void quatToMtx(Quat *q, f32 *m);
extern void guMtxCatF(f32 *d, f32 *a, f32 *b);
/* Variadic, as every other TU declares it: loadCommonModels calls it with two
 * arguments. Checked: the cc1 -O2 -G0 output for the rest of this file is
 * byte-identical under this prototype, so actorAllocParts is unaffected. */
extern s32  sprintf(void *buf, void *fmt, ...);
extern void quatSlerp(MdlKey *a, MdlKey *b, f32 t, Quat *out);
extern void guRotateF(f32 *m, f32 a, f32 x, f32 y, f32 z);
extern void mtxToQuat(f32 *m, Quat *q);
extern int  abs(int x);

/* Forward declarations for functions defined in this file,
 * generated from the definitions so they cannot drift. */
static s32 mdlNodeReloc(RelocNode **pp, s16 arg);
static void mdlDrawNode(MdlNode *m, f32 t, s16 c, s16 d);
void playerOrientFromNode(Anim *o, f32 t, s16 lo, s16 hi, f32 dt);
static s32 actorInRange(Actor *a);

/* Relocation pass over one freshly DMA'd object and its two children.
 * gRelocBase is the bump pointer into the staging buffer and the base every
 * stored offset is fixed up by; it advances past this object before the
 * recursion. Nothing calls it. (The spellings: notes/matching/draw.md.) */
static s32 mdlNodeReloc(RelocNode **pp, s16 arg) {
    Chunk *c;
    s32 size;
    u32 base;

    c = gRelocBase;
    size = c->size;
    gRelocNode = &c->node;
    *pp = &c->node;
    if (c->node.relocated != 0) {
        return 0;
    }
    c->node.flags = arg;
    base = (u32)gRelocBase;
    (*pp)->mesh = base + (*pp)->mesh;
    (*pp)->scale = base + (*pp)->scale;
    (*pp)->pos = base + (*pp)->pos;
    (*pp)->rot = base + (*pp)->rot;
    ((RelocNodeSub *)(*pp)->mesh)->verts = base + ((RelocNodeSub *)(*pp)->mesh)->verts;
    ((RelocNodeSub *)(*pp)->mesh)->tris = base + ((RelocNodeSub *)(*pp)->mesh)->tris;
    gRelocBase = (Chunk *)(base + size);
    if ((*pp)->child != NULL) {
        mdlNodeReloc(&(*pp)->child, arg);
    }
    if ((*pp)->next != NULL) {
        mdlNodeReloc(&(*pp)->next, arg);
    }
    (*pp)->relocated = 1;
    return size;
}

/* Attach an actor's optional sub-objects, one per flag bit. Each allocation
 * names itself: the "%d" ones format a running counter into a stack buffer
 * first, so gActBehCount and gActColCount are post-incremented in the call.
 *
 * Which stores are chained decides the register allocation. unkBC/unkC0/unkC4
 * and unk0C/unk0D are chained so each keeps one base register; the rest are
 * separate statements, and the ROM reloads the base for each one. */
void actorAllocParts(Actor *actor, s32 flags) {
    char buf[0x18];
    s32 i;

    actor->scale.x = actor->scale.y = actor->scale.z = 1.0f;
    if (flags & ACTOR_PART_BEH) {
        sprintf(buf, "ActBeh%d", gActBehCount++);
        actor->beh = jalloc(sizeof(ActBeh), 1, buf);
        actor->beh->unk2C = 2.5f;
    }
    if (flags & ACTOR_PART_COL) {
        sprintf(buf, "ActCol%d", gActColCount++);
        actor->col = jalloc(sizeof(ActCol), 1, buf);
        actor->col->sphereCount = 1;
        actor->col->spheres[0].flags = HIT_CENTRED;
        for (i = 0; i < 4; i++) {
            actor->col->planes[i] = 0;
            actor->col->contactFrames[i] = 0;
        }
    }
    if (flags & ACTOR_PART_ANIM) {
        if (actor->model != 0 && actor->model->anim != 0) {
            actor->anim = jalloc(sizeof(ActAnim), 1, "Act_Anim");
            animReset(actor);
        }
    }
    if (flags & ACTOR_PART_SHADOW) {
        actor->shadow = jalloc(sizeof(ActShad), 1, "Act_Shad");
        actor->shadow->quad = gShadQuad;
        actor->shadow->alpha = actor->shadow->alphaTo = 0xFF;
        actor->shadow->alphaStep = 0xA;
    }
    if (flags & ACTOR_PART_STATS) {
        actor->stats = jalloc(sizeof(ActStats), 1, "Act_Stats");
        actor->stats->enemyIndex = -1;
        actor->stats->squash.i = 0;
        actor->stats->stretchXZ = 1.0f;
        actor->stats->stretchY = 1.0f;
    }
    actor->liveState = 1;
    actor->alpha = 0x64;
}

/* Load a model by name into an actor and place it. The chained assignment on
 * unkBC/unkC0/unkC4 is required: it emits the stores in C4, C0, BC order off
 * one register, which three separate statements do not. */
void actorLoadModel(Actor *actor, u8 *name, f32 x, f32 y, f32 z, s32 parts) {
    objFind(&actor->model, crcString(name), name, 1);
    if (actor->model != NULL) {
        actorAllocParts(actor, parts);
        actor->pos.x = x;
        actor->pos.y = y;
        actor->pos.z = z;
        actor->scale.x = actor->scale.y = actor->scale.z = 1.0f;
        actor->orient = gQuatIdentity;
    }
}

/* Loads the models every level uses: Glover (or the robot or the hoop, by
 * level), the ball and the actors that share its model, the plasters, the
 * debris models and every bullet kind's model. (Measurements and the
 * literals' placement: notes/matching/draw.md.) */

static __inline void loadModel(Actor *a, u8 *name) {
    s32 handle;

    handle = crcString(name);
    objFind(&a->model, handle, name, 1);
}

void loadCommonModels(void) {
    u8 buf[0x10];
    Actor *p;
    s32 i;
    s32 handle;
    s8 type;

    p = &gPlayerActor;
    p->next = 0;
    p->flags |= ACTOR_FLAG_NO_PLANES;
    type = gGameState[0].level;
    if (type == LEVEL_SPACE_BOSS_2) {
        loadModel(p, "robot.ndo");
        if (p->model != NULL) {
            actorAllocParts(p, -1);
            p->pos.x = 0.0f;
            p->pos.y = 0.0f;
            p->pos.z = 0.0f;
            p->scale.x = p->scale.y = p->scale.z = 1.0f;
            p->orient = gQuatIdentity;
        }
        p->scale.x = p->scale.y = p->scale.z = 0.5f;
        nmeUniqueModel(p, 0x26);
    } else {
        if (type >= LEVEL_FLYTHRU && type <= LEVEL_FLYTHRU2) {
            loadModel(p, "hoop.ndo");
            if (p->model != NULL) {
                actorAllocParts(p, -1);
                p->pos.x = 0.0f;
                p->pos.y = 0.0f;
                p->pos.z = 0.0f;
                p->scale.x = p->scale.y = p->scale.z = 1.0f;
                p->orient = gQuatIdentity;
            }
        } else {
            loadModel(p, "goodglov.ndo");
            if (p->model != NULL) {
                actorAllocParts(p, -1);
                p->pos.x = 0.0f;
                p->pos.y = 0.0f;
                p->pos.z = 0.0f;
                p->scale.x = p->scale.y = p->scale.z = 1.0f;
                p->orient = gQuatIdentity;
            }
        }
        p->scale.x = p->scale.y = p->scale.z = 0.05f;
    }
    actorLink(p);

    p = &gBall;
    p->next = 0;
    p->flags |= ACTOR_FLAG_NO_PLANES;
    loadModel(p, "gball.ndo");
    if (p->model != NULL) {
        actorAllocParts(p, ACTOR_PART_COL | ACTOR_PART_SHADOW | ACTOR_PART_STATS);
        p->pos.x = 0.0f;
        p->pos.y = 0.0f;
        p->pos.z = 0.0f;
        p->scale.x = p->scale.y = p->scale.z = 1.0f;
        p->orient = gQuatIdentity;
    }
    actorLink(p);                              /* 0x80142D04 jal, a0=s0 in slot */
    /* 0x80142D2C lwc1 $f0,0.05 (pool 607C) ; 0x80142D3C/44/4C swc1 to
     * F978+C4,C0,BC via $at.  Chained (C4,C0,BC store order) as everywhere in
     * this TU.  This literal is NOT loop-invariant code: it is generated here,
     * below the a0/a1 setup sched1 hoists over it only because 988/990 (the
     * loop-1 invariants) carry higher LUIDs -- see header. */
    p->scale.x = p->scale.y = p->scale.z = 0.05f;

    sprintf(buf, "crystalball.ndo");
    handle = crcString(buf);
    objFind(&gBallSpareModel, handle, buf, 0);
    sprintf(buf, "ballbit.ndo");
    handle = crcString(buf);
    objFind(&gBallBitModel, handle, buf, 0);
    sprintf(buf, "snowbit.ndo");
    handle = crcString(buf);
    objFind(&gSnowBitModel, handle, buf, 0);
    sprintf(buf, "boulderbit.ndo");
    handle = crcString(buf);
    objFind(&gBoulderBitModel, handle, buf, 0);
    sprintf(buf, "frag.ndo");
    handle = crcString(buf);
    objFind(&gFragModel, handle, buf, 0);
    sprintf(buf, "explosion.ndo");
    handle = crcString(buf);
    objFind(&gExplosionModel, handle, buf, 0);
    sprintf(buf, "nmefrog.ndo");
    handle = crcString(buf);
    objFind(&gNmeFrogModel, handle, buf, 0);

    for (i = 0; i < 3; i++) {
        p = &gBallSphereActors[i];
        p->next = 0;
        p->flags |= ACTOR_FLAG_NO_PLANES;
        loadModel(p, "gball.ndo");
        if (p->model != NULL) {
            actorAllocParts(p, 0);
            p->pos.x = 0.0f;
            p->pos.y = 0.0f;
            p->pos.z = 0.0f;
            /* a literal inside the loop: notes/matching/draw.md */
            p->scale.x = p->scale.y = p->scale.z = 1.0f;
            p->orient = gQuatIdentity;
        }
        /* 0x80142F20-28 swc1 $f20 (1/45 = 0x3CB60B61, pool 6078); hoisted the
         * same way, lands at 0x80142D24 right after the 1.0. */
        p->scale.x = p->scale.y = p->scale.z = 0.022222222f;
    }

    for (i = 0; i < 4; i++) {
        p = &gBallHitMarks[i];
        p->next = 0;
        p->flags |= ACTOR_FLAG_NO_PLANES;
        loadModel(p, "plaster.ndo");
        if (p->model != NULL) {
            actorAllocParts(p, ACTOR_PART_STATS);
            p->pos.x = 0.0f;
            p->pos.y = 0.0f;
            p->pos.z = 0.0f;
            p->scale.x = p->scale.y = p->scale.z = 1.0f;
            p->orient = gQuatIdentity;
        }
        p->scale.x = p->scale.y = p->scale.z = 0.05f;
    }

    for (i = 0; i < 30; i++) {
        if (gBulletKinds[i].count == 0) {
            handle = crcString(gBulletKinds[i].modelName);
            objFind(&gBulletKinds[i].model, handle, gBulletKinds[i].modelName, 0);
        }
    }
}

/* The current matrix this file hands on is the matrix stack's (gMtxStack,
 * src/game/maths.c): gMtxStack.cur, which mtxStackCopyTop fills. */


extern void mtxStackCopyTop(void);
extern void guMtxF2L(f32 mf[4][4], void *m);

/* Gives every actor of kind 0x3C in the gActors list a baked matrix:
 * statMtx is (re)allocated as a "statMtx" Mtx and filled with
 * translate * rotate * scale, built on the matrix stack and converted to
 * fixed point. Every other actor's statMtx is cleared. actorDraw builds
 * no transform for an actor that has one (while sDrawNoStatMtx is 0).
 *
 * (The `continue` in the else arm is the ROM's: notes/matching/draw.md.) */
void buildStatMtx(void) {
    f32 m0[16];
    f32 m1[16];
    f32 m2[16];
    ActorList *l;
    Actor *p;

    l = &gActors;
    for (p = l->sentinel.next; p != &gActors.sentinel; p = p->next) {
        if (p->kind == ACTOR_KIND_LAND) {
            if (p->model != NULL) {
                jfree((void **)&p->statMtx);
            }
            p->statMtx = jalloc(sizeof(Mtx), 1, "statMtx");
        } else {
            p->statMtx = NULL;
            continue;
        }
        guTranslateF(m2, p->pos.x, p->pos.y, p->pos.z);
        mtxStackPush(m2);
        quatToMtx(&p->orient, m0);
        mtxStackPush(m0);
        guScaleF(m1, p->scale.x, p->scale.y, p->scale.z);
        mtxStackPush(m1);
        mtxStackCopyTop();
        guMtxF2L(gMtxStack.cur.m, p->statMtx);
        mtxStackPop();
        mtxStackPop();
        mtxStackPop();
    }
}

/* The frame's render-pass driver: opaque list, the 120-slot object array and
 * the wrapped list, then the same three again for the translucent pass, then
 * the reflection pass, then the sorted list. Emits the fog colour and
 * fog-position commands around the first pass and closes with a pipe sync and
 * a cycle-type SETOTHERMODE_H.
 *
 * (A Gfx * local per site and the list walks' form: notes/matching/draw.md.) */
void drawScene(void) {
    Actor *q;
    Actor *p;
    Bullet *w;
    ActorList *l2;
    BulletList *lw;
    MdlNode *m;
    u16 fl;
    void *sp;
    s32 i;

    profStart(PROF_NEAR, "NEAR");
    if (gBallState.hits != 0) {
        ballPlaceHitMarks();
    }
    gActorSortList.count = 0;
    gActorSortList.sentinel.sortPrev = &gActorSortList.sentinel;
    gActorSortList.sentinel.sortNext = &gActorSortList.sentinel;
    l2 = &gActors;
    for (p = l2->sentinel.next; p != &gActors.sentinel; p = p->next) {
        p->eyeDistSq = vec3DistSq(&p->pos, &gCamEye.pos);
        actorSortInsert(p);
    }
    profStop(PROF_NEAR);
    gFrameMtxCount = 0;
    gRenderZBuffer = 1;
    sDrawNoCull = 0;
    gVtxHead = gVtxBufs + gFrameIndex * 12800;
    profStart(PROF_NEAR, "NEAR");
    gMicrocode = gMicrocodeDefault;
    gfxInitState();
    gfxSetRenderMode();
    gfxSetupView();
    gfxLoadModelIdentity();
    if (gFog.enable != 0) {
        gDPSetFogColor(gDisplayListHead++, gFog.r, gFog.g, gFog.b, 0xFF);
        gSPFogPosition(gDisplayListHead++, gFog.min, gFog.max);
    }
    for (q = gActorSortList.sentinel.sortNext; q != &gActorSortList.sentinel; q = q->sortNext) {
        m = q->model->root;
        if ((m->flags.w & (MDL_FLAG_TRANSLUCENT | MDL_FLAG_PASS3)) == 0) {
            if ((m->flags.h.h32 & MDL_FLAG_UNLIT) == 0) {
                lightsEmit(q);
            }
            actorDraw(q);
        }
    }
    for (i = 0; i < 120; i++) {
        if (gPcls[i].inUse != 0 && gPcls[i].act.model != 0) {
            lightsEmit(&gPcls[i].act);
            actorDraw(&gPcls[i].act);
        }
    }
    lw = &gBullets;
    for (w = lw->sentinel.prev; w != &gBullets.sentinel; w = w->prev) {
        if (w->act.model != 0 && (w->act.model->root->flags.h.h32 & MDL_FLAG_TRANSLUCENT) == 0) {
            lightsEmit(&w->act);
            actorDraw(&w->act);
        }
    }
    if (D_80289310 != 0) {
        sp = sprDrawList();
        gMicrocode = gMicrocodeDefault;
        gDPPipeSync(gDisplayListHead++);
        gfxInitState();
        gfxSetRenderMode();
        gfxSetupView();
        gfxLoadModelIdentity();
    }
    for (q = gActorSortList.sentinel.sortPrev; q != &gActorSortList.sentinel; q = q->sortPrev) {
        m = q->model->root;
        if ((m->flags.w & (MDL_FLAG_TRANSLUCENT | MDL_FLAG_PASS3)) == MDL_FLAG_TRANSLUCENT) {
            if ((m->flags.h.h32 & MDL_FLAG_UNLIT) == 0) {
                lightsEmit(q);
            }
            actorDraw(q);
        }
    }
    lw = &gBullets;
    for (w = lw->sentinel.prev; w != &gBullets.sentinel; w = w->prev) {
        if (w->act.model != 0 && (w->act.model->root->flags.h.h32 & MDL_FLAG_TRANSLUCENT) != 0) {
            lightsEmit(&w->act);
            actorDraw(&w->act);
        }
    }
    if (D_80289310 != 0) {
        sprDrawListFrom(sp);
    }
    if (gGameState[0].mode >= GAME_MODE_LEVEL && gGameState[0].mode <= GAME_MODE_CUTSCENE) {
        drawResetState();
        gDrawPass3 = 1;
        for (q = gActorSortList.sentinel.sortNext; q != &gActorSortList.sentinel; q = q->sortNext) {
            fl = q->model->root->flags.h.h32;
            if ((fl & MDL_FLAG_PASS3) != 0) {
                if ((fl & MDL_FLAG_UNLIT) == 0) {
                    lightsEmit(q);
                }
                drawSetTranslucent(q->alpha);
                actorDraw(q);
            }
        }
        gDrawPass3 = 0;
        gTexMirror = 1;
        shadowsDraw();
        footprintsDraw();
        ribbonsDraw();
        blursDraw();
        gTexMirror = 0;
    }
    gfxSetupViewOrigin();
    sDrawNoCull = 1;
    gfxSetRenderMode();
    for (i = 0; i < gFgObjCount; i++) {
        gFgObjs[i]->eyeDistSq = 0;
        if ((gFgObjs[i]->model->root->flags.h.h32 & MDL_FLAG_UNLIT) == 0) {
            lightsEmit(gFgObjs[i]);
        }
        actorDraw(gFgObjs[i]);
    }
    gfxCloseTask(0, 0);
    profStop(PROF_NEAR);
    gDPPipeSync(gDisplayListHead++);
    gDPSetCycleType(gDisplayListHead++, G_CYC_1CYCLE);
}

/* Draw one actor: build its transform, push the animation blend matrices,
 * then hand the model to mdlDrawNode and pop back.
 *
 * (`t`, the scale records and the locals' order: notes/matching/draw.md.) */
void actorDraw(Actor *a) {
    f32 m0[16];
    f32 m1[16];
    f32 m2[16];
    Quat q;
    f32 val;
    ActStats *p;
    Mtx *t;

    val = 0.0f;
    t = a->statMtx;
    gDrawStatMtx = t;
    if (t != NULL && sDrawNoStatMtx == 0) {
        gDrawUseStatMtx = 1;
    } else {
        gDrawUseStatMtx = 0;
    }
    /* one test, not nested ifs: tools/asm_processor.py would take the call
     * in a lone `if` line for actorInRange's definition
     * (notes/matching/draw.md) */
    if (sDrawNoCull == 0 && actorInRange(a) == 0) return;
    if (gWorldFrozen == 0 && gUpdatedSinceDraw != 0) {
        p = a->stats;
        if (p == NULL || p->enemyIndex == -1 || gNmes[p->enemyIndex].ai.effectTime[0] == 0) {
            animStep(a);
        }
    }
    if (a->alpha == 0) {
        return;
    }
    gMtxLoadDepth = 0;
    if (sDrawNoStatMtx == 1 || gDrawUseStatMtx == 0) {
        guTranslateF(m2, a->pos.x, a->pos.y, a->pos.z);
        mtxStackPush(m2);
        p = a->stats;
        if (p != NULL && p->squash.f != 0.0f) {
            guScaleF(m1, p->stretchXZ, p->stretchY, p->stretchXZ);
            quatToMtx(&a->stats->squashRot, m0);
            guMtxCatF(m1, m0, m1);
            mtxStackPush(m1);
            q = a->stats->squashRot;
            q.w = -q.w;
            quatToMtx(&q, m2);
            mtxStackPush(m2);
        }
        quatToMtx(&a->orient, m0);
        mtxStackPush(m0);
        gDrawScale.x = a->scale.x;
        gDrawScale.y = a->scale.y;
        gDrawScale.z = a->scale.z;
        gMdlScale[0].x = gMdlScale[0].y = gMdlScale[0].z = 1.0f;
        gMdlDepth = 0;
        val = 0.0f;
        if (a->anim != NULL && a->anim->segs != 0) {
            val = a->anim->frame;
        }
    }
    gDrawActor = a;
    gDrawActorAlpha = a->alpha;
    if (a->model->root != NULL) {
        mdlDrawNode(a->model->root, val, 0, 0);
    }
    if (sDrawNoStatMtx == 1 || gDrawUseStatMtx == 0) {
        mtxStackPop();
        mtxStackPop();
        if (a->stats != NULL && a->stats->squash.f != 0.0f) {
            mtxStackPop();
            mtxStackPop();
        }
    }
}

/* The matrix stack's current matrix: `cur` of the MtxStack that
 * src/game/maths.c declares at gMtxStack. */

extern void mtxStackCopyTop(void);
extern void meshDrawColour2(MdlNode *m);
extern void meshDraw(MdlNode *m);
extern void guMtxXFMF(f32 mf[4][4], f32 x, f32 y, f32 z, f32 *ox, f32 *oy, f32 *oz);

/* Draws one node of an actor's model and recurses into its child (child) and
 * its sibling (next). The three key tracks are sampled at `t` -- position,
 * scale, rotation, each a binary search for the key followed by the linear
 * scan playerOrientFromNode has on its own -- and composed into
 * translate * rotate * scale on the matrix stack. Then the render state the
 * node's flags ask for is brought up to date (or, in the reflection pass
 * gDrawPass3, just the node's alpha set as the primitive colour), the matrix
 * is converted and loaded, and the node's display list or its deform mesh is
 * drawn. After that the points riding the node (Sub, unk3C) are given their
 * size, alpha and world position, and the matrix is popped again. With
 * gDrawUseStatMtx set (an actor that carries a ready-made matrix, gDrawStatMtx) no
 * matrix is built: that one is copied into the frame's matrix buffer instead.
 * (Measurements: notes/matching/draw.md.) */
static void mdlDrawNode(MdlNode *m, f32 t, s16 c, s16 d) {
    Quat q;
    f32 m0[16];
    f32 m1[16];
    f32 m2[16];
    Vec3f pos;
    f32 px, py, pz;
    f32 sx, sy, sz;
    f32 frac;
    s32 dt;
    s32 alpha;
    s32 sa;
    s32 k;
    s16 i0, i1;
    s16 lo, hi;
    Spr *part;
    Plat *plat;

    i0 = -1;
    sx = 1.0f;
    sy = 1.0f;
    sz = 1.0f;
    if (sDrawNoStatMtx == 1 || gDrawUseStatMtx == 0) {
        i1 = -1;
        if (m->nPos >= 2) {
            lo = 0;
            hi = m->nPos - 1;
            while (lo <= hi) {
                k = (lo + hi) >> 1;
                if ((f32)m->pos[k].t == t) {
                    break;
                }
                if (t < (f32)m->pos[k].t) {
                    hi = k - 1;
                } else {
                    lo = k + 1;
                }
            }
            if (lo > 0) {
                lo = lo - 1;
            }
            for (k = lo; k < m->nPos; k++) {
                if (t < (f32)m->pos[k].t) {
                    i0 = k;
                    i1 = k - 1;
                    break;
                }
            }
            if (i1 != -1) {
                dt = m->pos[i0].t - m->pos[i1].t;
                frac = (f32)abs(dt);
                frac = (t - (f32)m->pos[i1].t) / frac;
            } else {
                i0 = m->nPos - 1;
                i1 = i0;
                frac = 1.0f;
            }
            pos.x = m->pos[i1].v[0] + (m->pos[i0].v[0] - m->pos[i1].v[0]) * frac;
            pos.y = m->pos[i1].v[1] + (m->pos[i0].v[1] - m->pos[i1].v[1]) * frac;
            pos.z = m->pos[i1].v[2] + (m->pos[i0].v[2] - m->pos[i1].v[2]) * frac;
            px = pos.x;
            py = pos.y;
            pz = pos.z;
        } else {
            px = m->pos[0].v[0];
            py = m->pos[0].v[1];
            pz = m->pos[0].v[2];
        }

        i0 = -1;
        if (m->nScale >= 2) {
            i1 = -1;
            lo = 0;
            hi = m->nScale - 1;
            while (lo <= hi) {
                k = (lo + hi) >> 1;
                if ((f32)m->scale[k].t == t) {
                    break;
                }
                if (t < (f32)m->scale[k].t) {
                    hi = k - 1;
                } else {
                    lo = k + 1;
                }
            }
            if (lo > 0) {
                lo = lo - 1;
            }
            for (k = lo; k < m->nScale; k++) {
                if (t < (f32)m->scale[k].t) {
                    i0 = k;
                    i1 = k - 1;
                    break;
                }
            }
            if (i1 != -1) {
                dt = m->scale[i0].t - m->scale[i1].t;
                frac = (f32)abs(dt);
                frac = (t - (f32)m->scale[i1].t) / frac;
            } else {
                i0 = m->nScale - 1;
                i1 = i0;
                frac = 1.0f;
            }
            pos.x = m->scale[i1].v[0] + (m->scale[i0].v[0] - m->scale[i1].v[0]) * frac;
            pos.y = m->scale[i1].v[1] + (m->scale[i0].v[1] - m->scale[i1].v[1]) * frac;
            pos.z = m->scale[i1].v[2] + (m->scale[i0].v[2] - m->scale[i1].v[2]) * frac;
            sx = pos.x;
            sy = pos.y;
            sz = pos.z;
        } else {
            sx = m->scale[0].v[0];
            sy = m->scale[0].v[1];
            sz = m->scale[0].v[2];
        }

        if (m->nRot >= 2) {
            if (m->flags.h.h32 & MDL_FLAG_SPIN) {
                t = (f32)(gModeFrames % 40 + 1);
            }
            i0 = -1;
            i1 = -1;
            lo = 0;
            hi = m->nRot - 1;
            while (lo <= hi) {
                k = (lo + hi) >> 1;
                if ((f32)m->rot[k].t == t) {
                    break;
                }
                if (t < (f32)m->rot[k].t) {
                    hi = k - 1;
                } else {
                    lo = k + 1;
                }
            }
            if (lo > 0) {
                lo = lo - 1;
            }
            for (k = lo; k < m->nRot; k++) {
                if (t < (f32)m->rot[k].t) {
                    i0 = k;
                    i1 = k - 1;
                    break;
                }
            }
            if (i1 != -1) {
                dt = m->rot[i0].t - m->rot[i1].t;
                frac = (f32)abs(dt);
                frac = (t - (f32)m->rot[i1].t) / frac;
            } else {
                i0 = m->nRot - 1;
                i1 = i0;
                frac = 1.0f;
            }
            quatSlerp(&m->rot[i1], &m->rot[i0], frac, &q);
            quatToMtx(&q, m0);
            if (m->hit != NULL && m->hit->rotPlat != 0) {
                quatMul(&platFind(m->hit->rotPlat)->act.orient, &gDrawActor->orient, &q);
            }
        } else {
            quatToMtx((Quat *)m->rot, m0);
            if (m->hit != NULL && m->hit->rotPlat != 0) {
                quatMul(&platFind(m->hit->rotPlat)->act.orient, &gDrawActor->orient, (Quat *)m->rot);
            }
        }

        guTranslateF(m2, px * gDrawScale.x * gMdlScale[gMdlDepth].x,
                          py * gDrawScale.y * gMdlScale[gMdlDepth].y,
                          pz * gDrawScale.z * gMdlScale[gMdlDepth].z);
        m0[12] = m2[12];
        m0[13] = m2[13];
        m0[14] = m2[14];
        m0[15] = m2[15];
        mtxStackPush(m0);
        guScaleF(m1, sx * gDrawScale.x, sy * gDrawScale.y, sz * gDrawScale.z);
        mtxStackPush(m1);
    }

    gDrawStateDirty = 0;
    if (gDrawPass3 == 0) {
        if (m->flags.h.h32 & MDL_FLAG_TOGGLE4) {
            if (gRenderTexEdge == 0) {
                gRenderTexEdge = 1;
                gDrawStateDirty = 1;
            }
        } else {
            if (gRenderTexEdge == 1) {
                gRenderTexEdge = 0;
                gDrawStateDirty = 1;
            }
        }
        if (m->flags.h.h32 & MDL_FLAG_TRANSLUCENT) {
            if (gRenderXlu == 0) {
                gRenderXlu = 1;
                gDrawStateDirty = 1;
            }
            if (m->dl == NULL) {
                gRenderXlu = 1;
            }
            frac = (f32)gDrawActorAlpha / 100.0f;
            frac = frac * (f32)m->alpha;
            if (255.0f < frac) {
                frac = 255.0f;
            }
            alpha = (s32)frac;
            if (alpha != gDrawAlpha) {
                gDrawStateDirty = 1;
            }
            gDrawAlpha = alpha;
        } else {
            if (gRenderXlu == 1) {
                gRenderXlu = 0;
                gDrawStateDirty = 1;
            }
        }
        if (gDrawStateDirty != 0) {
            gfxSetRenderMode();
        }
    } else {
        gDPSetPrimColor(gDisplayListHead++, 0, 0, 0xFF, 0xFF, 0xFF, m->alpha);
    }

#ifdef GLOVER_PORT
    {
        f32 modelRow[4][4];

        if (sDrawNoStatMtx == 1 || gDrawUseStatMtx == 0) {
            mtxStackCopyTop();
            memcpy(modelRow, gMtxStack.cur.m, sizeof(modelRow));
            if (sDrawNoStatMtx == 1 && gDrawStatMtx != NULL) {
                guMtxF2L(gMtxStack.cur.m, gDrawStatMtx);
            }
            gFrameMtxCount++;
        } else {
            portGfxDecodeMtx(gDrawStatMtx, modelRow);
            gFrameMtxCount++;
        }
        gMtxLoadDepth++;
        if (portGfxReady()) {
            f32 alphaScale = gDrawPass3 != 0
                                 ? (f32)m->alpha / 255.0f
                                 : (f32)(gDrawAlpha & 0xFF) / 255.0f;
            int translucent = (m->flags.h.h32 & MDL_FLAG_TRANSLUCENT) != 0 ||
                              gDrawPass3 != 0;
            int cutout = gRenderTexEdge != 0;
            int alphaMode = 0;

            /* Reproduce the game's per-pass RDP alpha semantics: the
             * translucent pass takes its alpha from the primitive alpha
             * (gDrawAlpha), the third pass multiplies texel alpha by the
             * node alpha, and TEX_EDGE (MDL_FLAG_TOGGLE4) discards texels
             * below half alpha. */
            if (gDrawPass3 != 0) {
                alphaMode = PORT_GFX_ALPHA_TEX | PORT_GFX_PASS3_COLOR;
            } else if ((m->flags.h.h32 & MDL_FLAG_TRANSLUCENT) != 0) {
                alphaMode = cutout ? (PORT_GFX_ALPHA_TEX | PORT_GFX_ALPHA_CUTOUT)
                                   : 0;
            } else if (cutout) {
                alphaMode = PORT_GFX_ALPHA_CUTOUT;
            }
            portGfxMotionKey(gDrawActor, m);
            if (m->dl != NULL) {
                portGfxDrawAssetNode(m, (const f32 (*)[4])modelRow,
                                     alphaScale, translucent, alphaMode);
            } else if (m->mesh != NULL && m->mesh->count != 0) {
                int useColours2 = (m->flags.h.h32 & MDL_FLAG_COLOUR2) != 0;
                portGfxDrawMeshNode(m, (const f32 (*)[4])modelRow,
                                     useColours2, alphaScale, translucent,
                                     alphaMode);
            }
            portGfxMotionKey(NULL, NULL);
        }
    }
#else
    if (sDrawNoStatMtx == 1 || gDrawUseStatMtx == 0) {
        mtxStackCopyTop();
        guMtxF2L(gMtxStack.cur.m, (Mtx *)(gGfxFrame + 0x80) + gFrameMtxCount);
        if (sDrawNoStatMtx == 1 && gDrawStatMtx != NULL) {
            guMtxF2L(gMtxStack.cur.m, gDrawStatMtx);
        }
        gSPMatrix(gDisplayListHead++, OS_K0_TO_PHYSICAL((Mtx *)(gGfxFrame + 0x80) + gFrameMtxCount++),
                  G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
        gMtxLoadDepth++;
    } else {
        ((Mtx *)(gGfxFrame + 0x80))[gFrameMtxCount] = *gDrawStatMtx;
        gSPMatrix(gDisplayListHead++, OS_K0_TO_PHYSICAL((Mtx *)(gGfxFrame + 0x80) + gFrameMtxCount++),
                  G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
        gMtxLoadDepth++;
    }

    if (m->dl != NULL) {
        gSPDisplayList(gDisplayListHead++, m->dl);
    } else if (m->mesh->count != 0) {
        if (m->flags.h.h32 & MDL_FLAG_COLOUR2) {
            if ((m->flags.h.h32 & MDL_FLAG_UNLIT) == 0) {
                gSPSetGeometryMode(gDisplayListHead++, G_LIGHTING);
            } else {
                gSPClearGeometryMode(gDisplayListHead++, G_LIGHTING);
            }
            meshDrawColour2(m);
        } else {
            if ((m->flags.h.h32 & MDL_FLAG_UNLIT) == 0) {
                gSPSetGeometryMode(gDisplayListHead++, G_LIGHTING);
            } else {
                gSPClearGeometryMode(gDisplayListHead++, G_LIGHTING);
            }
            meshDraw(m);
        }
    }
#endif /* !GLOVER_PORT */

    if (m->nSub > 0) {
        for (k = 0; k < m->nSub; k++) {
            part = m->sub[k].spr;
            if (part != NULL) {
                part->scaleX = (s32)((f32)m->sub[k].width * gDrawScale.x * sx);
                m->sub[k].spr->scaleY = (s32)((f32)m->sub[k].height * gDrawScale.y * sy);
                sa = m->alpha * gDrawActor->alpha / 100;
                m->sub[k].spr->a = (sa < 0x100) ? sa : 0xFF;
                if (sa >= 0xFF) {
                    m->sub[k].spr->flags = m->sub[k].spr->flags & ~SPR_FLAG_LATE;
                } else {
                    m->sub[k].spr->flags = m->sub[k].spr->flags | SPR_FLAG_LATE;
                }
                guMtxXFMF(gMtxStack.cur.m, (f32)m->sub->x, (f32)m->sub->y, (f32)m->sub->z,
                          &pos.x, &pos.y, &pos.z);
                part->pos = pos;
            }
        }
    }

    if (m->hit != NULL) {
        guMtxXFMF(gMtxStack.cur.m, 0.0f, 0.0f, 0.0f, &pos.x, &pos.y, &pos.z);
        m->hit->prevPos = m->hit->pos;
        m->hit->pos = pos;
        if (m->hit->posPlat != 0) {
            plat = platFind(m->hit->posPlat);
            plat->act.pos = pos;
        }
    }

    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
    gMtxLoadDepth--;
    if (sDrawNoStatMtx == 1 || gDrawUseStatMtx == 0) {
        mtxStackPop();
        if (m->child != NULL) {
            gMdlDepth++;
            gMdlScale[gMdlDepth].x = sx;
            gMdlScale[gMdlDepth].y = sy;
            gMdlScale[gMdlDepth].z = sz;
            mdlDrawNode(m->child, t, c, d);
            gMdlDepth--;
        }
        mtxStackPop();
        if (m->next != NULL) {
            mdlDrawNode(m->next, t, c, d);
        }
    }
}

/* Clamps the deform mesh's wave table back after meshWaveUv has pushed it.
 * For each triangle it measures the widest spread of the three vertices' wave
 * pairs, converts that against the triangle's largest extent in x and in z
 * (scaled by the actor's unkBC/unkC4 when those are set), adds the resulting
 * per-vertex step to all three pairs, and walks the three back down again by
 * the measured spread if any of them crossed 0x7FFF.
 *
 * (Its two cursors over one table: notes/matching/draw.md.) */
void meshScrollUv(Actor *a, f32 sx, f32 sz) {
    Vec3f *p[3];
    MdlNode *mdl;
    Uv *w;
    Uv *wv;
    f32 t;
    s32 i;
    s32 j;
    s32 dx;
    s32 dz;
    s32 ax;
    s32 az;
    s32 f0;
    s32 f1;
    u16 e0;
    u16 e1;
    u16 e;

    mdl = a->model->root;
    w = mdl->mesh->uvs;
    if (w == NULL) {
        return;
    }
    wv = w;
    for (i = 0; i < mdl->mesh->count; i++) {
        p[0] = &mdl->mesh->verts[mdl->mesh->tris[i].v[0]];
        p[1] = &mdl->mesh->verts[mdl->mesh->tris[i].v[1]];
        p[2] = &mdl->mesh->verts[mdl->mesh->tris[i].v[2]];
        e0 = abs(wv[0].u - wv[1].u);
        e = abs(wv[0].u - wv[2].u);
        if (e > e0) {
            e0 = e;
        }
        e1 = abs(wv[0].v - wv[1].v);
        e = abs(wv[0].v - wv[2].v);
        if (e > e1) {
            e1 = e;
        }
        wv += 3;
        t = p[0]->x - p[1]->x;
        dx = (0.0f < t) ? (s32)t : (s32)(-t);
        t = p[0]->x - p[2]->x;
        ax = (0.0f < t) ? (s32)t : (s32)(-t);
        if (dx < ax) {
            dx = ax;
        }
        t = p[0]->z - p[1]->z;
        dz = (0.0f < t) ? (s32)t : (s32)(-t);
        t = p[0]->z - p[2]->z;
        az = (0.0f < t) ? (s32)t : (s32)(-t);
        if (dz < az) {
            dz = az;
        }
        if (a->scale.x != 0.0f) {
            dx = (s32)((f32)dx * a->scale.x);
        }
        if (a->scale.z != 0.0f) {
            dz = (s32)((f32)dz * a->scale.z);
        }
        if (dz != 0) {
            ax = (s32)(sx * (f32)e0 / (f32)dz);
        }
        if (dx != 0) {
            az = (s32)(sz * (f32)e1 / (f32)dx);
        }
        f0 = 0;
        f1 = 0;
        for (j = 0; j < 3; j++) {
            w->u += ax;
            if (w->u > 0x7FFF) {
                f0 = 1;
            }
            w->v += az;
            if (w->v > 0x7FFF) {
                f1 = 1;
            }
            w++;
        }
        if (f0 != 0) {
            if (ax > 0) {
                for (j = 1; j < 4; j++) {
                    w[-j].u -= e0;
                }
            } else {
                for (j = 1; j < 4; j++) {
                    w[-j].u += e0;
                }
            }
        }
        if (f1 != 0) {
            if (az > 0) {
                for (j = 1; j < 4; j++) {
                    w[-j].v -= e1;
                }
            } else {
                for (j = 1; j < 4; j++) {
                    w[-j].v += e1;
                }
            }
        }
    }
}

/* Animates a deform mesh: for each triangle and each of its three vertices,
 * feeds the vertex through the wave table and accumulates the result into
 * that vertex's u16 pair. sMeshWaveAbsolute selects between the additive "ripple"
 * pass and the absolute "flow" pass, which rebases each pair off the stored
 * base pair instead of adding to it. */
void meshWaveUv(MdlNode *m) {
    Uv *wave;
    Uv *base;
    s32 i;
    s32 j;
    s32 d;
    Vec3f *v;

    wave = m->mesh->uvs;
    base = m->mesh->uvsSaved;
    if (sMeshWaveAbsolute == 0) {
        for (i = 0; i < m->mesh->count; i++) {
            for (j = 0; j < 3; j++) {
                v = &m->mesh->verts[m->mesh->tris[i].v[j]];
                d = (s32)(sineWave(20.0f, (f32)(s16)(v->x + v->y + v->z), gModeFrames) * 8.0f);
                wave->u += d;
                d = (s32)(sineWave(20.0f, (f32)((s16)(v->x + v->y + v->z) / 2), gModeFrames) * 8.0f);
                wave->v += d;
                wave++;
            }
        }
    } else {
        for (i = 0; i < m->mesh->count; i++) {
            for (j = 0; j < 3; j++) {
                v = &m->mesh->verts[m->mesh->tris[i].v[j]];
                wave->u = (u32)((f32)base->u + sineWave(20.0f, (v->x + v->z) / sMeshWaveUDiv, gModeFrames) * 300.0f);
                wave->v = (u32)((f32)base->v + sineWave(25.0f, (v->x + v->z) / sMeshWaveVDiv + 37.699111848, gModeFrames) * 300.0f);
                wave++;
                base++;
            }
        }
    }
}

/* Is the actor within its radius plus the draw distance of the camera? The
 * frame holds a local array the body never reads (notes/matching/draw.md). */
static s32 actorInRange(Actor *a) {
    f32 scratch[16];
    f32 d;

    d = a->radius + (f32)gViewFar;
    if (d * d < a->eyeDistSq) {
        return 0;
    }
    return 1;
}

/* Samples an animation's position and rotation tracks at `t + dt`, wrapping
 * back to `lo` once the clock passes `lo`..`hi`. Each track is searched for
 * the first key past the clock; the pair around it is interpolated (linearly
 * for position, through quatSlerp for the quaternion) and the result is
 * composed into the matrix mtxToQuat publishes. A track with fewer than
 * two keys just uses its first key. */
void playerOrientFromNode(Anim *o, f32 t, s16 lo, s16 hi, f32 dt) {
    Quat q;
    f32 m0[16];
    f32 m1[16];
    f32 m2[16];
    f32 pos[3];
    f32 px, py, pz;
    f32 time;
    f32 frac;
    s32 d;
    s16 i0, i1;
    s32 k;

    i1 = -1;
    i0 = -1;
    time = t + dt;
    if ((f32)hi < time) {
        time = (f32)lo;
    }
    if (o->nPos >= 2) {
        for (k = 0; k < o->nPos; k++) {
            if (time < (f32)o->pos[k].t) {
                i0 = k;
                i1 = k - 1;
                break;
            }
        }
        if (i1 != -1) {
            d = o->pos[i0].t - o->pos[i1].t;
            frac = (f32)abs(d);
            frac = (time - (f32)o->pos[i1].t) / frac;
        } else {
            i0 = o->nPos - 1;
            i1 = i0;
            frac = 1.0f;
        }
        pos[0] = o->pos[i1].v[0] + (o->pos[i0].v[0] - o->pos[i1].v[0]) * frac;
        pos[1] = o->pos[i1].v[1] + (o->pos[i0].v[1] - o->pos[i1].v[1]) * frac;
        pos[2] = o->pos[i1].v[2] + (o->pos[i0].v[2] - o->pos[i1].v[2]) * frac;
        px = pos[0];
        py = pos[1];
        pz = pos[2];
    } else {
        px = o->pos[0].v[0];
        py = o->pos[0].v[1];
        pz = o->pos[0].v[2];
    }

    if (o->nRot >= 2) {
        i0 = -1;
        i1 = -1;
        for (k = 0; k < o->nRot; k++) {
            if (time < (f32)o->rot[k].t) {
                i0 = k;
                i1 = k - 1;
                break;
            }
        }
        if (i1 != -1) {
            d = o->rot[i0].t - o->rot[i1].t;
            frac = (f32)abs(d);
            frac = (time - (f32)o->rot[i1].t) / frac;
        } else {
            i0 = o->nRot - 1;
            i1 = i0;
            frac = 1.0f;
        }
        quatSlerp(&o->rot[i1], &o->rot[i0], frac, &q);
        quatToMtx(&q, m0);
    } else {
        quatToMtx((Quat *)o->rot, m0);
    }

    guTranslateF(m2, (f32)(px * 0.1), (f32)(py * 0.1), (f32)(pz * 0.1));
    guRotateF(m1, 180.0f, 0.0f, 1.0f, 0.0f);
    guMtxCatF(m0, m1, m0);
    guMtxCatF(m1, m0, m0);
    mtxToQuat(m0, &gPlayerActor.orient);
}

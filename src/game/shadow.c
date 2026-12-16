/*
 * Footprints and shadows. A Footprint ("Footprint", include/shadow.h) is a
 * textured quad lying on a surface, optionally riding a platform, that
 * fades in and out and grows towards a size; footprints, platform shadows,
 * blast rings and the water's ripple rings are all one list of them
 * (gFootprints), drawn and aged by footprintsDraw. Actor shadows are drawn
 * by shadowsDraw from each actor's ActShad, whose ground the per-frame
 * shadowsProbe finds (findFloor).
 *
 * Entry points: footprintListInit, footprintInit + footprintLink (makers in
 * several files), footprintReap, footprintsDraw, platShadowsCreate,
 * shadowsDraw, shadowsProbe, footprintStep (the player's steps),
 * drawSetTranslucent and drawResetState (drawScene's third pass).
 *
 * Object boundaries, rodata ownership and measurements:
 * notes/matching/shadow.md.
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
#include "collect.h"
#include "collide.h"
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
#include "records.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"
#ifdef GLOVER_PORT
#include "port_gfx.h"
#endif
#include "worldobj.h"

/* One collision triangle, what findFloor hands back: the plane's normal
 * first. */
struct ObjPlane {
    /* 0x00 */ Vec3f n;
    /* 0x0C */ f32   d;
    /* 0x10 */ Vec3f v[3];
    /* 0x34 */ u8    pad34[0x40];
    /* 0x74 */ u8    surf;          /* the surface kind */
}; /* 0x78 */

/* This object's .bss: the footprint list. */
FootprintList gFootprints;

extern Gfx *gDisplayListHead;

f32 findFloor(Vec3f *pos, struct ObjPlane **pl, void **plat, struct ActCol *col);

/* This object's .data, in the ROM's order. Two bytes nothing references. */
static u8 D_801F0230[2] = { 0, 0 };
/* footprintDraw stores the picture's format here. */
static s16 D_801F0232 = 0;
/* The shadow quad every ActShad starts from: a unit square in the ground
 * plane, normal straight up. */
ShadQuad gShadQuad = { {
    { { { 1, 0, 1 }, 0, { 0, 0 }, { 0x00, 0x7F, 0x00, 0xFF } } },
    { { { 1, 0, -1 }, 0, { 0, 0x400 }, { 0x00, 0x7F, 0x00, 0xFF } } },
    { { { -1, 0, -1 }, 0, { 0x400, 0x400 }, { 0x00, 0x7F, 0x00, 0xFF } } },
    { { { -1, 0, 1 }, 0, { 0x400, 0 }, { 0x00, 0x7F, 0x00, 0xFF } } },
} };
/* A footprint's opacity on the surfaces that take a full one, and the grey
 * it is drawn in there: this object's last .data (notes/matching/shadow.md). */
u8 gFootprintAlpha = 0x78;
u8 gFootprintGrey = 0x50;

f32 sqrtf(f32 x);
void quatFromUp(Quat *q, Vec3f *dir);
void quatToMtx(Quat *q, MtxF *m);
void guTranslateF(f32 mf[4][4], f32 x, f32 y, f32 z);
void guScaleF(f32 mf[4][4], f32 x, f32 y, f32 z);
void guMtxCatF(f32 m[4][4], f32 n[4][4], f32 res[4][4]);
void guMtxF2L(f32 mf[4][4], Mtx *m);

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

/* Empty the footprint list. (The chained assignment is the ROM's:
 * notes/matching/shadow.md.) */
void footprintListInit(void) {
    gFootprints.sentinel.prev = gFootprints.sentinel.next = &gFootprints.sentinel;
    gFootprints.count = 0;
}

/* run 44 opens with this pair; this object owns the run, so its float
 * constants are plain literals (notes/matching/shadow.md) */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* Fills a footprint in: at `pos` lying on `normal` (straight up when NULL),
 * of size `size`, living `life` frames, drawn with `tex` (FOOTPRINT_* flags).
 * One riding a platform keeps its position relative to it, and needs a
 * normal. `inline`: its makers carry the body (notes/matching/shadow.md). */
inline s32 footprintInit(Footprint *fp, Vec3f *pos, Vec3f *normal, f32 size, f32 life, Texture *tex, s32 flags, s32 texExtent) {
    Quat q;

    if (fp->plat != NULL && normal == NULL) {
        return 0;
    }
    fp->texExtent = texExtent;
    fp->tex = tex;
    fp->size = size;
    fp->sizeTo = size;
    fp->sizeRate = 0.2f;
    fp->pos = *pos;
    if (normal != NULL) {
        fp->normal = *normal;
    } else {
        fp->normal.x = 0;
        fp->normal.y = 1.0f;
        fp->normal.z = 0;
    }
    fp->flags = flags;
    fp->life = life;
    fp->age = 0;
    fp->alphaStep = 5;
    if (fp->flags & FOOTPRINT_FAINT) {
        fp->alphaTo = 80;
    } else {
        fp->alphaTo = 250;
    }
    if (fp->flags & FOOTPRINT_FADE_IN) {
        fp->alpha = 0;
    } else {
        fp->alpha = fp->alphaTo;
    }
    fp->r = 255;
    fp->g = 255;
    fp->b = 255;
    if (fp->plat != NULL) {
        fp->pos.x -= fp->plat->act.pos.x;
        fp->pos.y -= fp->plat->act.pos.y;
        fp->pos.z -= fp->plat->act.pos.z;
        fp->normalRef = normal;
        q.w = fp->plat->act.orient.w;
        q.xyz.x = -fp->plat->act.orient.xyz.x;
        q.xyz.y = -fp->plat->act.orient.xyz.y;
        q.xyz.z = -fp->plat->act.orient.xyz.z;
        vec3RotateQuat(&fp->pos, &fp->pos, &q);
    }
    return 1;
}

static void footprintRetire(Footprint *fp);

/* Links a footprint in behind the last one that draws the same picture (so
 * footprintsDraw loads each picture once), and retires the oldest
 * FOOTPRINT_RECYCLE one when there are more than FOOTPRINT_MAX. */
inline void footprintLink(Footprint *fp) {
    Footprint *it;
    s32 oldest;

    oldest = 0;
    for (it = gFootprints.sentinel.prev; it != &gFootprints.sentinel; it = it->prev) {
        if (it->tex == fp->tex) {
            break;
        }
    }
    if (it == &gFootprints.sentinel) {
        it = gFootprints.sentinel.prev;
    }
    if (fp->prev == NULL) {
        gFootprints.count++;
        fp->prev = it;
        fp->next = it->next;
        it->next->prev = fp;
        it->next = fp;
        if (gFootprints.count > FOOTPRINT_MAX) {
            for (it = gFootprints.sentinel.prev; it != &gFootprints.sentinel; it = it->prev) {
                if ((it->flags & FOOTPRINT_RECYCLE) && oldest < it->age) {
                    oldest = it->age;
                    fp = it;
                }
            }
            footprintRetire(fp);
        }
    }
}

/* Unlinks a footprint and frees it. */
inline void footprintFree(Footprint *fp) {
    if (fp->prev != NULL) {
        fp->next->prev = fp->prev;
        fp->prev->next = fp->next;
        gFootprints.count--;
        fp->prev = NULL;
    }
    if (fp == gPlayer.footprint) {
        gPlayer.footprint = NULL;
    }
    jfree(&fp);
}

/* Counts down every retired footprint's freeDelay and frees the ones that
 * reach zero. */
void footprintReap(void) {
    Footprint *fp;
    Footprint *next;

    for (fp = gFootprints.sentinel.prev; fp != &gFootprints.sentinel; fp = next) {
        next = fp->prev;
        if (fp->freeDelay != 0) {
            if (--fp->freeDelay == 0) {
                footprintFree(fp);
            }
        }
    }
}

static void footprintDraw(Footprint *fp);
static void platShadowSize(Footprint *fp);

/* The footprints' frame: draws them, then ages them. Drawing sets the
 * render state once and loads a picture (texLoad) only when it differs from
 * the one before. Ageing: a faded-out one is retired; at the end of its
 * life one fades (FOOTPRINT_FADE_OUT) or is retired; the alpha steps towards
 * alphaTo; the size follows the platform's height (platShadowSize) or grows
 * towards sizeTo; a flat blast ring that is not the player's pushes enemies
 * (nmeRingPush). `last` is set where it is declared: notes/matching/shadow.md. */
void footprintsDraw(void) {
    Footprint *fp;
    Footprint *next;
    void *last = NULL;

    gSPClearGeometryMode(gDisplayListHead++, G_LIGHTING);
    gDPPipeSync(gDisplayListHead++);
    if (gFog.enable) {
        gDPSetRenderMode(gDisplayListHead++, G_RM_FOG_SHADE_A, G_RM_ZB_CLD_SURF2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_PASS2);
    } else {
        gDPSetRenderMode(gDisplayListHead++, G_RM_ZB_CLD_SURF, G_RM_ZB_CLD_SURF2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
    }
    for (fp = gFootprints.sentinel.prev; fp != &gFootprints.sentinel; fp = fp->prev) {
        if (fp->tex != NULL && fp->freeDelay == 0 && fp->alpha != 0) {
            if (fp->tex != last) {
                texLoad(fp->tex);
            }
            last = fp->tex;
            footprintDraw(fp);
        }
    }
    for (fp = gFootprints.sentinel.prev; fp != &gFootprints.sentinel; fp = next) {
        next = fp->prev;
        fp->age++;
        if (fp->alphaTo == 0 && fp->alpha == 0 && fp->freeDelay == 0) {
            footprintRetire(fp);
        }
        if (fp->life > 0) {
            fp->life--;
            if (fp->life == 0) {
                if (fp->flags & FOOTPRINT_FADE_OUT) {
                    fp->alphaTo = 0;
                } else {
                    footprintRetire(fp);
                }
            }
        }
        if (fp->alpha < fp->alphaTo) {
            fp->alpha += fp->alphaStep;
        } else if (fp->alpha > fp->alphaTo) {
            fp->alpha -= fp->alphaStep;
        }
        if (fp->plat != NULL && fp->plat->rest != NULL) {
            platShadowSize(fp);
        } else if (fp->sizeRate > 0.0f) {
            fp->size += (fp->sizeTo - fp->size) * fp->sizeRate;
        } else {
            fp->size -= MIN(MAX(-fp->sizeRate, (fp->sizeTo - fp->size) / 2.0f), fp->sizeRate);
        }
        if (gGameState[0].level != LEVEL_SPACE_BOSS_2 && fp->tex == gTexBlastRing && fp != gPlayer.footprint && fp->normal.y == 1.0f) {
            nmeRingPush(fp);
        }
    }
}

/* Fades a footprint out now and frees it five frames later (footprintReap). */
static void footprintRetire(Footprint *fp) {
    fp->alpha = 0;
    fp->freeDelay = 5;
}

/* Draws a footprint: a textured quad of half-size 10 lying in the plane of
 * its normal, scaled by its size, tinted by its colour and alpha. One riding
 * a platform without a rest block is carried by it (the platform's planes
 * are rebuilt first if stale). The vertex stores are in the order written,
 * which the ROM scatters (notes/matching/shadow.md). The second triangle is
 * drawn only for FOOTPRINT_QUAD. */
static void footprintDraw(Footprint *fp) {
    Quat q;
    MtxF rot;
    MtxF scale;
    MtxF trans;
    MtxF mtx;
    Vec3f pos;
    Vec3f *dir;

    D_801F0232 = fp->tex->fmt;
    gDPSetPrimColor(gDisplayListHead++, 0, 0, fp->r, fp->g, fp->b, fp->alpha);
    dir = &fp->normal;
    if (fp->plat != NULL && fp->plat->rest == NULL) {
        vec3RotateQuat(&pos, &fp->pos, &fp->plat->act.orient);
        pos.x += fp->plat->act.pos.x;
        pos.y += fp->plat->act.pos.y;
        pos.z += fp->plat->act.pos.z;
        if (fp->plat->planesFrame < gModeFrames) {
            platUpdatePlanes(fp->plat);
        }
        dir = fp->normalRef;
    } else {
        pos = fp->pos;
    }
    quatFromUp(&q, dir);
    quatToMtx(&q, &rot);
    guTranslateF(trans.m, pos.x, pos.y, pos.z);
    guScaleF(scale.m, fp->size, 1.0f, fp->size);
    guMtxCatF(rot.m, trans.m, mtx.m);
    guMtxCatF(scale.m, mtx.m, mtx.m);
    guMtxF2L(mtx.m, (Mtx *)(gGfxFrame + 0x80) + gFrameMtxCount);
    gSPMatrix(gDisplayListHead++, OS_K0_TO_PHYSICAL((Mtx *)(gGfxFrame + 0x80) + gFrameMtxCount++),
              G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
    fp->vtx[0].ob[0] = 10;
    fp->vtx[0].ob[1] = 0;
    fp->vtx[0].ob[2] = 10;
    fp->vtx[0].flag = 0;
    fp->vtx[0].tc[0] = 0;
    fp->vtx[0].tc[1] = 0;
    fp->vtx[0].cn[0] = 0xFF;
    fp->vtx[0].cn[1] = 0xFF;
    fp->vtx[0].cn[2] = 0xFF;
    fp->vtx[0].cn[3] = fp->alpha;
    fp->vtx[1].ob[0] = 10;
    fp->vtx[1].ob[1] = 0;
    fp->vtx[1].ob[2] = -10;
    fp->vtx[1].flag = 0;
    fp->vtx[1].tc[0] = 0;
    fp->vtx[1].tc[1] = fp->texExtent;
    fp->vtx[1].cn[0] = 0xFF;
    fp->vtx[1].cn[1] = 0xFF;
    fp->vtx[1].cn[2] = 0xFF;
    fp->vtx[1].cn[3] = fp->alpha;
    fp->vtx[2].ob[0] = -10;
    fp->vtx[2].ob[1] = 0;
    fp->vtx[2].ob[2] = -10;
    fp->vtx[2].flag = 0;
    fp->vtx[2].tc[0] = fp->texExtent;
    fp->vtx[2].tc[1] = fp->texExtent;
    fp->vtx[2].cn[0] = 0xFF;
    fp->vtx[2].cn[1] = 0xFF;
    fp->vtx[2].cn[2] = 0xFF;
    fp->vtx[2].cn[3] = fp->alpha;
    fp->vtx[3].ob[0] = -10;
    fp->vtx[3].ob[1] = 0;
    fp->vtx[3].ob[2] = 10;
    fp->vtx[3].flag = 0;
    fp->vtx[3].tc[0] = fp->texExtent;
    fp->vtx[3].tc[1] = 0;
    fp->vtx[3].cn[0] = 0xFF;
    fp->vtx[3].cn[1] = 0xFF;
    fp->vtx[3].cn[2] = 0xFF;
    fp->vtx[3].cn[3] = fp->alpha;
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        static const int orderA[6] = { 2, 0, 1, 3, 0, 2 };
        static const int orderB[6] = { 0, 2, 1, 2, 0, 3 };
        PortGfxDynVertex world[4];
        PortGfxDynVertex tris[12];
        s32 vi, c, total = 6;

        for (vi = 0; vi < 4; vi++) {
            f32 lx = (f32)fp->vtx[vi].ob[0];
            f32 ly = (f32)fp->vtx[vi].ob[1];
            f32 lz = (f32)fp->vtx[vi].ob[2];
            world[vi].x = mtx.m[0][0] * lx + mtx.m[1][0] * ly + mtx.m[2][0] * lz + mtx.m[3][0];
            world[vi].y = mtx.m[0][1] * lx + mtx.m[1][1] * ly + mtx.m[2][1] * lz + mtx.m[3][1];
            world[vi].z = mtx.m[0][2] * lx + mtx.m[1][2] * ly + mtx.m[2][2] * lz + mtx.m[3][2];
            world[vi].u = (f32)fp->vtx[vi].tc[0] / 32.0f;
            world[vi].v = (f32)fp->vtx[vi].tc[1] / 32.0f;
            world[vi].r = fp->r;
            world[vi].g = fp->g;
            world[vi].b = fp->b;
            world[vi].a = fp->alpha;
        }
        for (c = 0; c < 6; c++) tris[c] = world[orderA[c]];
        if (fp->flags & FOOTPRINT_QUAD) {
            for (c = 0; c < 6; c++) tris[6 + c] = world[orderB[c]];
            total = 12;
        }
        portGfxMotionKey(fp, fp->tex);
        portGfxDrawWorldTriangles(tris, total, fp->tex, 1.0f, 1,
                                  gFog.enable != 0, 2);
        portGfxMotionKey(NULL, NULL);
        return;
    }
#endif
    gSPVertex(gDisplayListHead++, fp->vtx, 4, 0);
    gSP2Triangles(gDisplayListHead++, 2, 0, 1, 0, 3, 0, 2, 0);
    if (fp->flags & FOOTPRINT_QUAD) {
        gSP2Triangles(gDisplayListHead++, 0, 2, 1, 0, 2, 0, 3, 0);
    }
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
}

/* Gives every platform that has a rest block a shadow: a black footprint on
 * the ground below it, riding the platform. */
void platShadowsCreate(void) {
    Vec3f pos;
    struct ObjPlane *poly;
    void *floorPlat;
    Plat *platform;
    Footprint *shadow;

    for (platform = gPlatList.sentinel.next; platform != &gPlatList.sentinel; platform = platform->next) {
        if (platform->rest != NULL) {
            pos = platform->act.pos;
            pos.y -= findFloor(&pos, &poly, &floorPlat, NULL) - 1.5;
            shadow = jalloc(sizeof(Footprint), 1, "Footprint");
            footprintInit(shadow, &pos, &poly->n, 20.0f, -1.0f, gTexShadow, 5, 0x400);
            shadow->plat = platform;
            shadow->alpha = shadow->alphaTo = 200;
            shadow->r = shadow->g = shadow->b = 0;
            footprintLink(shadow);
        }
    }
}

/* Sizes the shadow of a platform: 3 * (150 - h) / 150 of the platform's
 * scale, at least half, where h is its height above the ground -- probed now
 * (moving the shadow onto the ground) when the rest block says so, the rest
 * block's stored one otherwise. The clamp is MAX() over the expression:
 * notes/matching/shadow.md. */
static void platShadowSize(Footprint *fp) {
    struct ObjPlane *poly;
    void *floorPlat;
    f32 height;
    f32 scale;

    if (fp->plat->rest->unk17) {
        height = findFloor(&fp->plat->act.pos, &poly, &floorPlat, NULL);
        fp->pos = fp->plat->act.pos;
        fp->pos.y -= height - 1.5;
        fp->normal = poly->n;
    } else {
        height = fp->plat->rest->unk10;
    }
    scale = MAX(0.5, (150.0f - height) * 3.0f / 150.0f);
    fp->size = fp->plat->act.scale.x * scale;
}

/* Draws one shadow quad (`vtx`) lying on `dir` at `dist` below `pos` along
 * `off`, shrunk with the distance, black at `alpha`. */
static void shadowDraw(Vec3f *pos, Vec3f *dir, f32 size, f32 dist, u16 alpha, Vtx *vtx, Vec3f *off) {
    Quat q;
    MtxF rot;
    MtxF scale;
    MtxF trans;
    MtxF mtx;
    Vec3f at;
    f32 width;
    s32 i;

    if (dir == NULL || dist <= 0.0f) {
        return;
    }
    width = (MIN(size * sqrtf(size / dist), size) * 7.0f + size) / 8.0f;
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 0, 0, 0, alpha);
    if (vtx != (Vtx *)&gShadQuad) {
        for (i = 0; i < 4; i++) {
            vtx[i].v.cn[3] = alpha;
        }
    }
    quatFromUp(&q, dir);
    quatToMtx(&q, &rot);
    vec3AddScaled(&at, pos, off, 1.5 - dist);
    guTranslateF(trans.m, at.x, at.y, at.z);
    guScaleF(scale.m, width, 1.0f, width);
    guMtxCatF(rot.m, trans.m, mtx.m);
    guMtxCatF(scale.m, mtx.m, mtx.m);
    guMtxF2L(mtx.m, (Mtx *)(gGfxFrame + 0x80) + gFrameMtxCount);
    gSPMatrix(gDisplayListHead++, OS_K0_TO_PHYSICAL((Mtx *)(gGfxFrame + 0x80) + gFrameMtxCount++),
              G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        static const int order[6] = { 2, 0, 1, 3, 0, 2 };
        PortGfxDynVertex world[4];
        PortGfxDynVertex tris[6];
        s32 vi, c;

        for (vi = 0; vi < 4; vi++) {
            f32 lx = (f32)vtx[vi].v.ob[0];
            f32 ly = (f32)vtx[vi].v.ob[1];
            f32 lz = (f32)vtx[vi].v.ob[2];
            world[vi].x = mtx.m[0][0] * lx + mtx.m[1][0] * ly + mtx.m[2][0] * lz + mtx.m[3][0];
            world[vi].y = mtx.m[0][1] * lx + mtx.m[1][1] * ly + mtx.m[2][1] * lz + mtx.m[3][1];
            world[vi].z = mtx.m[0][2] * lx + mtx.m[1][2] * ly + mtx.m[2][2] * lz + mtx.m[3][2];
            world[vi].u = (f32)vtx[vi].v.tc[0] / 32.0f;
            world[vi].v = (f32)vtx[vi].v.tc[1] / 32.0f;
            world[vi].r = 0;
            world[vi].g = 0;
            world[vi].b = 0;
            world[vi].a = (u8)(alpha > 255 ? 255 : alpha);
        }
        for (c = 0; c < 6; c++) tris[c] = world[order[c]];
        portGfxMotionKey(pos, gTexShadow);
        portGfxDrawWorldTriangles(tris, 6, gTexShadow, 1.0f, 1,
                                  gFog.enable != 0, 2);
        portGfxMotionKey(NULL, NULL);
        return;
    }
#endif
    gSPVertex(gDisplayListHead++, vtx, 4, 0);
    gSP2Triangles(gDisplayListHead++, 2, 0, 1, 0, 3, 0, 2, 0);
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
}

/* The render state for a translucent textured surface, the texture times
 * white at `alpha` (drawScene's third pass). */
void drawSetTranslucent(u8 alpha) {
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        portGfxSetRenderState(1, 1, (float)alpha / 255.0f);
    }
#endif
    gDPPipeSync(gDisplayListHead++);
    if (gFog.enable) {
        gDPSetRenderMode(gDisplayListHead++, G_RM_FOG_SHADE_A, G_RM_ZB_CLD_SURF2);
        gDPSetCombineLERP(gDisplayListHead++, TEXEL0, 0, 1, SHADE, TEXEL0, 0, PRIMITIVE, 0,
                          0, 0, 0, COMBINED, 0, 0, 0, COMBINED);
    } else {
        gDPSetRenderMode(gDisplayListHead++, G_RM_ZB_CLD_SURF, G_RM_ZB_CLD_SURF2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
    }
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 0xFF, 0xFF, 0xFF, alpha);
}

/* A body of water as this file reads it (water.c's Water). */
typedef struct Pool {
    /* 0x00 */ struct Pool *prev;
    /* 0x04 */ struct Pool *next;
    /* 0x08 */ Actor *actor;
} Pool;
Pool *waterFind(s32 id);

/* The shadow pass: binds the shadow picture (gTexShadow, an IA16 block
 * load) and draws a shadow quad (shadowDraw) under every bullet, every
 * actor, the player again over the water and the platforms above it in
 * level 0x18, every garib, the actor at gPlayer.ballCopy and every tip. A
 * shadow's alpha moves towards alphaTo by alphaStep a frame (the garibs' by
 * 10); actors of kinds 3..0x3A and the garibs lose their shadow beyond 570
 * units, and nothing further than 600 is drawn but the player and the ball.
 * The forms of the fades, `up`, and `pl` are the ROM's; `pl` landed on the
 * blanket instruction and is still open (notes/matching/shadow.md). */
void shadowsDraw(void) {
    Vec3f up;
    Bullet *b;
    Actor *a;
    Pool *water;
    Plat *plat;
    GaribGp *group;
    Garib *garib;
    Tip *tip;
    Actor *pl;

    if (gFog.enable) {
        gDPSetRenderMode(gDisplayListHead++, G_RM_FOG_SHADE_A, G_RM_ZB_CLD_SURF2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_PASS2);
    } else {
        gDPSetRenderMode(gDisplayListHead++, G_RM_ZB_CLD_SURF, G_RM_ZB_CLD_SURF2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
    }
    gDPSetTextureLUT(gDisplayListHead++, G_TT_NONE);
    gDPLoadTextureBlock(gDisplayListHead++, gTexShadow->pixels, G_IM_FMT_IA, G_IM_SIZ_16b,
                        gTexShadow->width, gTexShadow->height, 0, G_TX_CLAMP, G_TX_CLAMP,
                        gTexShadow->masks, gTexShadow->maskt, G_TX_NOLOD, G_TX_NOLOD);
    for (b = gBullets.sentinel.prev; b != &gBullets.sentinel; b = b->prev) {
        pl = &gPlayerActor;
        if ((b->act.flags & 0x100) && b->act.eyeDistSq < 360000.0f) {
            if (b->act.shadow->alpha > b->act.shadow->alphaTo) {
                b->act.shadow->alpha = MAX(b->act.shadow->alphaTo, b->act.shadow->alpha - b->act.shadow->alphaStep);
            } else if (b->act.shadow->alpha < b->act.shadow->alphaTo) {
                b->act.shadow->alpha = (b->act.shadow->alpha + b->act.shadow->alphaStep < b->act.shadow->alphaTo) ? (u8)(b->act.shadow->alpha + b->act.shadow->alphaStep) : b->act.shadow->alphaTo;
            }
            if (b->act.shadow->groundDist != -1.0f) {
                shadowDraw(&b->act.pos, &b->act.shadow->ground->n, b->act.shadow->size, b->act.shadow->groundDist,
                              b->act.shadow->alpha, (Vtx *)&b->act.shadow->quad, &gUpAxisAngle.xyz);
            }
        }
    }
    for (a = gActors.sentinel.next; a != &gActors.sentinel; a = a->next) {
        pl = &gPlayerActor;
        if ((a->flags & 0x100) && (a->eyeDistSq < 360000.0f || (a == pl || a == &gBall))) {
            if (a->kind >= 3 && a->kind <= 0x3A) {
                if (a->eyeDistSq > 324900.0f) {
                    a->shadow->alphaTo = 0;
                } else {
                    a->shadow->alphaTo = 0xFF;
                }
            }
            if (a->shadow->alpha > a->shadow->alphaTo) {
                a->shadow->alpha = MAX(a->shadow->alphaTo, a->shadow->alpha - a->shadow->alphaStep);
            } else if (a->shadow->alpha < a->shadow->alphaTo) {
                a->shadow->alpha = (a->shadow->alpha + a->shadow->alphaStep < a->shadow->alphaTo) ? (u8)(a->shadow->alpha + a->shadow->alphaStep) : a->shadow->alphaTo;
            }
            if (a->shadow->groundDist != -1.0f && a->shadow->alpha != 0) {
                if (a == pl && gPlayer.unk4E4 != NULL) {
                    shadowDraw(&a->pos, &gPlayer.unk4E4->n, gPlayerActor.shadow->size, a->radius,
                                  gPlayerActor.shadow->alpha, (Vtx *)&a->shadow->quad, &gPlayer.unk4E4->n);
                } else if (a->shadow->sphere == 0) {
                    shadowDraw(&a->pos, &a->shadow->ground->n, a->shadow->size, a->shadow->groundDist, a->shadow->alpha,
                                  (Vtx *)&a->shadow->quad, &gUpAxisAngle.xyz);
                } else {
                    shadowDraw(&a->col->spheres[a->shadow->sphere - 1].prevPos, &a->shadow->ground->n,
                                  a->shadow->size, a->shadow->groundDist, a->shadow->alpha, (Vtx *)&a->shadow->quad,
                                  &gUpAxisAngle.xyz);
                }
            }
        }
    }
    if (gGameState[0].level == LEVEL_PIRATES_BONUS) {
        water = waterFind(0x9F);
        shadowDraw(&gPlayerActor.pos, &gPlayerActor.shadow->ground->n, gPlayerActor.shadow->size,
                      gPlayerActor.pos.y - water->actor->pos.y, gPlayerActor.shadow->alpha,
                      (Vtx *)&gPlayerActor.shadow->quad, &gUpAxisAngle.xyz);
        if (gModeFrames > 0) {
            up.x = up.z = 0.0f;
            up.y = 1.0f;
            for (plat = gPlatList.sentinel.next; plat != &gPlatList.sentinel; plat = plat->next) {
                if (plat->act.pos.y > water->actor->pos.y) {
                    shadowDraw(&plat->act.pos, &plat->act.shadow->ground->n, 30.0f, plat->act.pos.y - water->actor->pos.y, 200,
                                  (Vtx *)&plat->act.shadow->quad, &gUpAxisAngle.xyz);
                }
            }
        }
    }
    for (group = gGaribGpList.sentinel.next; group != &gGaribGpList.sentinel; group = group->next) {
        for (garib = group->list.sentinel.next; garib != &group->list.sentinel; garib = garib->next) {
            if (!(garib->camDistSq > 360000.0f)) {
                if (garib->unk5C > garib->unk5D) {
                    garib->unk5C = MAX(garib->unk5D, garib->unk5C - 10);
                } else if (garib->unk5C < garib->unk5D) {
                    garib->unk5C = (garib->unk5C + 10 < garib->unk5D) ? (u8)(garib->unk5C + 10) : garib->unk5D;
                }
                if (garib->state != GARIB_HIDDEN && garib->height != -1.0f) {
                    if (garib->camDistSq > 324900.0f) {
                        garib->unk5D = 0;
                    } else {
                        garib->unk5D = 0xFF;
                    }
                    shadowDraw(&garib->spr.pos, &garib->plane->n, garib->size * garib->spr.pic->width * 0.25, garib->height, garib->unk5C,
                                  (Vtx *)&gShadQuad, &gUpAxisAngle.xyz);
                }
            }
        }
    }
    if (gPlayer.ballCopy != NULL) {
        if (gPlayer.ballCopy->act.shadow->groundDist != -1.0f) {
            shadowDraw(&gPlayer.ballCopy->act.pos, &gPlayer.ballCopy->act.shadow->ground->n, gBall.radius * 0.85,
                          gPlayer.ballCopy->act.shadow->groundDist, 0xFF, (Vtx *)&gShadQuad, &gUpAxisAngle.xyz);
        }
    }
    for (tip = gTipList.sentinel.prev; tip != &gTipList.sentinel; tip = tip->prev) {
        shadowDraw(&tip->pos, &tip->plane->n, 10.0f, tip->height, tip->shadowAlpha, (Vtx *)&gShadQuad, &gUpAxisAngle.xyz);
    }
}


/* Re-probes the ground under everything near enough to matter (360000 is
 * 600 squared): bullets, actors (the two players always), the blob nodes, and
 * the actor at gPlayer.ballCopy. Skipped from level 0x2E on. */
void shadowsProbe(void) {
    Bullet *b;
    Actor *a;
    GaribGp *g;
    Garib *n;
    void *plat;

    if (gGameState[0].level >= LEVEL_INTRO) {
        return;
    }
    for (b = gBullets.sentinel.prev; b != &gBullets.sentinel; b = b->prev) {
        if ((b->act.flags & 0x100) && b->act.eyeDistSq < 360000.0f) {
            b->act.shadow->groundDist = findFloor(&b->act.pos, &b->act.shadow->ground, &plat, NULL);
        }
    }
    for (a = gActors.sentinel.next; a != &gActors.sentinel; a = a->next) {
        if (a->kind != ACTOR_KIND_COLLECT && (a->flags & 0x100) &&
            (a->eyeDistSq < 360000.0f || a == &gPlayerActor || a == &gBall)) {
            if (a->shadow->sphere == 0) {
                a->shadow->groundDist = findFloor(&a->pos, &a->shadow->ground, &plat, a->col);
            } else {
                a->shadow->groundDist = findFloor(&a->col->spheres[a->shadow->sphere - 1].pos,
                                                &a->shadow->ground, &plat, a->col);
            }
        }
    }
    for (g = gGaribGpList.sentinel.next; g != &gGaribGpList.sentinel; g = g->next) {
        for (n = g->list.sentinel.next; n != &g->list.sentinel; n = n->next) {
            if (!(n->camDistSq > 360000.0f) && n->state != GARIB_HIDDEN && n->unk0F == 1) {
                n->height = findFloor(&n->spr.pos, &n->plane, &plat, NULL);
            }
        }
    }
    if (gPlayer.ballCopy != NULL) {
        gPlayer.ballCopy->act.shadow->groundDist =
            findFloor(&gPlayer.ballCopy->act.pos, &gPlayer.ballCopy->act.shadow->ground, &plat, NULL);
    }
}

/* Resets the graphics state, the view and the model matrix (drawScene,
 * ahead of its third pass). */
void drawResetState(void) {
    gfxInitState();
    gfxSetRenderMode();
    gfxSetupView();
    gfxLoadModelIdentity();
}

/* The player's step, `side` units to the side. In water (1 and 2: WATER_ABOVE and
 * WATER_AFLOAT, include/water.h) it throws a half-size PCL_AI_SPL particle up and along the
 * player's velocity. Out of it, it leaves a footprint: as dark as
 * gPlayer.unk572 says, up to 40, or gFootprintAlpha on surface kinds 10 and
 * 11 and none elsewhere; never on kind 5. */
void footprintStep(s16 side) {
    Vec3f at;
    Vec3f vel;
    Pcl *pcl;
    Footprint *fp;
    s16 alpha;
    f32 size;

    if (gPlayerActor.stats->waterState == 1 || gPlayerActor.stats->waterState == 2) {
        at.x = side;
        at.y = 0.0f;
        at.z = 0.0f;
        vec3RotateY(&at, &at, gPlayerActor.rot.y);
        at.x += gPlayerActor.pos.x;
        at.y += gPlayerActor.pos.y;
        at.z += gPlayerActor.pos.z;
        at.y += 3.0f;
        vel.x = gPlayerActor.vel.x / 1.5;
        vel.y = MIN(gPlayerActor.speed * 2, 6.0f);
        vel.z = gPlayerActor.vel.z / 1.5;
        pcl = pclSpawn(PCL_AI_SPL, &at, &vel, 0, 0);
        if (pcl != NULL) {
            pcl->spr.anim.desc.scaleStart *= 0.5;
            pcl->spr.anim.desc.scaleEnd *= 0.5;
            if (randInt(10) < 5) {
                pcl->spr.flags |= SPR_FLAG_FLIP_X;
            }
        }
    } else if (gPlayerActor.stats->waterState == 0) {
        if (gPlayer.unk572 == 0) {
            if (gPlayerActor.col->planes[0] == NULL) {
                return;
            }
            if (gPlayerActor.col->planes[0]->surf != SURF_SNOW && gPlayerActor.col->planes[0]->surf != SURF_SNOW_SLIPPERY) {
                return;
            }
            alpha = gFootprintAlpha;
        } else {
            alpha = MIN(gPlayer.unk572, 40);
        }
        if (gPlayerActor.col->planes[0] != NULL && gPlayerActor.col->planes[0]->surf == SURF_WATER) {
            return;
        }
        fp = jalloc(sizeof(Footprint), 1, "Footprint");
        fp->plat = gPlayerActor.col->plats[0];
        at.x = side;
        at.y = -(gPlayerActor.radius - 2.0f);
        at.z = 0.0f;
        vec3RotateY(&at, &at, gPlayerActor.rot.y);
        at.x = gPlayerActor.pos.x + at.x;
        at.y = gPlayerActor.pos.y + at.y;
        at.z = gPlayerActor.pos.z + at.z;
        size = 0.3f;
        if (side == 0) {
            size = 0.6f;
        }
        if (footprintInit(fp, &at, &gPlayerActor.col->planes[0]->n, size, 60.0f, gTexGlovePrint, FOOTPRINT_RECYCLE | FOOTPRINT_FAINT | FOOTPRINT_FADE_OUT, 0x200)) {
            fp->alpha = fp->alphaTo = alpha;
            /* the colour before alphaStep: notes/matching/shadow.md */
            if (alpha == gFootprintAlpha) {
                fp->r = fp->g = fp->b = gFootprintGrey;
                fp->alphaStep = 2;
            } else {
                fp->alphaStep = 1;
            }
            footprintLink(fp);
        }
    }
}

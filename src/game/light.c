/*
 * Lights and ribbons. gLights is the level's lighting set: an ambient light
 * and a registry of up to LIGHT_MAX directional lights ("Light", LightNode,
 * created from the level file by lightAdd), each fading its colour towards a
 * target and turning its direction towards a target pair of angles every
 * frame (lightsUpdate). lightsEmit writes them into the display list for an
 * actor. A second registry, gLightsB, is kept the same way and read by
 * nothing. Ribbons are queued jittered strips (ribbonQueue, from bullet.c
 * and worldobj.c) drawn once by ribbonsDraw.
 *
 * Entry points: lightsInit, lightsBInit, lightAdd, lightSet, lightFree,
 * lightsSetAmbient, lightsEmit, lightsUpdate, lightTurnBy, ribbonsDraw,
 * ribbonQueue.
 *
 * Measurements: notes/matching/light.md.
 */
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "actor.h"
#include "anim.h"
#include "camera.h"
#include "draw.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "objbank.h"
#include "platform.h"
#include "screen.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"
#ifdef GLOVER_PORT
#include "port_gfx.h"
#endif

/* This object's .bss, in definition order (notes/matching/light.md). */
s32 D_80297C30;
Light gLightBuf[LIGHT_BUF_SLOTS][2];
u8 gAmbientR;
u8 gAmbientG;
u8 gAmbientB;
Texture *gRibbonTex;
Lights gLightsB;
Vec3f gRibbonPoints[RIBBON_POINTS];
Ribbon gRibbons[RIBBON_MAX];
Lights gLights;

/* This object's .data: the next free slot of gLightBuf (lightsEmit). */
s32 gLightBufCount = 0;

extern Vtx *gVtxHead;


extern Gfx *gDisplayListHead;


extern s32 sprintf(void *buf, void *fmt, ...);
static void ribbonDraw(Vec3f *pos, Vec3f *dir, u8 r, u8 g, u8 b, s16 n, s16 flags, f32 scale, f32 width);

f32 sqrtf(f32 x);

static void lightTurn(LightNode *n);
static void lightFadeStep(LightNode *n);

/* run 36 opens with this pair */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* Empty the level's light registry. */
void lightsInit(void) {
    LightNode *sentinel = &gLights.list.sentinel;

    gLights.list.sentinel.prev = sentinel;
    sentinel->next = sentinel;
    gLights.list.count = 0;
}

/* Empty the second registry. */
void lightsBInit(void) {
    LightNode *sentinel = &gLightsB.list.sentinel;

    gLightsB.list.sentinel.prev = sentinel;
    sentinel->next = sentinel;
    gLightsB.list.count = 0;
}

/* Link a light in, unless there are LIGHT_MAX already; its id is its index. */
void lightAdd(LightNode *n) {
    LightNode *head = gLights.list.sentinel.next;

    if (gLights.list.count < LIGHT_MAX && n->next == NULL) {
        n->next = head;
        n->prev = head->prev;
        head->prev->next = n;
        head->prev = n;
        n->id = gLights.list.count;
        gLights.list.count = gLights.list.count + 1;
    }
}

/* Unlink a light and free it. `__inline`: lightsUpdate has it open-coded
 * and the out-of-line copy is the other files' (notes/matching/light.md). */
__inline void lightFree(LightNode *n) {
    if (n->next != NULL) {
        n->prev->next = n->next;
        n->next->prev = n->prev;
        gLights.list.count = gLights.list.count - 1;
        n->next = NULL;
    }
    jfree(&n);
}

/* Link a light into the second registry (no cap). */
static void lightBAdd(LightNode *n) {
    LightNode *head = gLightsB.list.sentinel.next;

    if (n->next == NULL) {
        n->next = head;
        n->prev = head->prev;
        head->prev->next = n;
        head->prev = n;
        n->id = gLightsB.list.count;
        gLightsB.list.count = gLightsB.list.count + 1;
    }
}

/* Initialise a light: its colour, the colour it fades to at `rate`, and its
 * direction as a pair of angles (current, target and rest alike). */
void lightSet(LightNode *n, u8 r, u8 g, u8 b, u8 r2, u8 g2, u8 b2, f32 u, f32 v, f32 rate) {
    n->cur.x = r;
    n->cur.y = g;
    n->cur.z = b;
    n->tgt.x = r2;
    n->tgt.y = g2;
    n->tgt.z = b2;
    n->rate = rate;
    n->angle[0] = u;
    n->angleTo[0] = u;
    n->angle[1] = v;
    n->angleTo[1] = v;
    n->angleRest[0] = u;
    n->angleRest[1] = v;
    lightTurn(n);
    n->unk09 = 0;
}

/* Fill an SDK light: colour (twice) and direction. */
static void lightFill(Light *t, u8 r, u8 g, u8 b, u8 r2, u8 g2, u8 b2) {
    t->l.col[0] = r;
    t->l.col[1] = g;
    t->l.col[2] = b;
    t->l.pad1 = 0;
    t->l.colc[0] = r;
    t->l.colc[1] = g;
    t->l.colc[2] = b;
    t->l.pad2 = 0;
    t->l.pad3 = 0;
    t->l.dir[0] = r2;
    t->l.dir[1] = g2;
    t->l.dir[2] = b2;
}

/* Set a lighting set's ambient colour, and remember it in gAmbientR/G/B. */
void lightsSetAmbient(Lights *t, u8 r, u8 g, u8 b) {
    t->a.l.col[0] = r;
    t->a.l.col[1] = g;
    t->a.l.col[2] = b;
    t->a.l.pad1 = 0;
    t->a.l.colc[0] = r;
    t->a.l.colc[1] = g;
    t->a.l.colc[2] = b;
    t->a.l.pad2 = 0;
    gAmbientR = r;
    gAmbientG = g;
    gAmbientB = b;
}

/* Emits the lights for an actor: each light of the registry becomes an SDK
 * Light in this frame's slot of gLightBuf and a G_MOVEMEM for it, then the
 * ambient closes the list. An actor with flag 0x10000 skips the lights with
 * unk09 == 2. At most LIGHT_BUF_SLOTS a frame. The spellings are the ROM's:
 * notes/matching/light.md. */
void lightsEmit(Actor *a) {
    LightNode *n;
    s32 num;
    Light *l;
    s32 idx;
    s32 sub;
    u8 r;
    u8 g;
    u8 b;
    u8 dx;
    u8 dy;
    u8 dz;

    num = 1;
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        PortGfxLight lights[8];
        int count = 0;

        if (gLightBufCount >= LIGHT_BUF_SLOTS) {
            return;
        }
        for (n = gLights.list.sentinel.next; n != &gLights.list.sentinel; n = n->next) {
            if ((a->flags & 0x10000) && n->unk09 == 2) {
                continue;
            }
            if (count < 8) {
                lights[count].r = (u8)n->cur.x;
                lights[count].g = (u8)n->cur.y;
                lights[count].b = (u8)n->cur.z;
                lights[count].dx = (s8)n->dir.x;
                lights[count].dy = (s8)n->dir.y;
                lights[count].dz = (s8)n->dir.z;
                count++;
            }
            gLightBufCount++;
            if (gLightBufCount >= LIGHT_BUF_SLOTS) {
                break;
            }
        }
        portGfxSetLights(lights, count, gLights.a.l.col[0],
                         gLights.a.l.col[1], gLights.a.l.col[2]);
        D_80297C30 = a->flags;
        return;
    }
#endif
    if (gLightBufCount >= LIGHT_BUF_SLOTS) {
        return;
    }
    if (a->flags & 0x10000) {
        gSPNumLights(gDisplayListHead++, gLights.list.count - gLights.list.unk5A);
        for (n = gLights.list.sentinel.next; n != &gLights.list.sentinel; n = n->next) {
            if (n->unk09 != 2) {
                idx = gLightBufCount;
                sub = gFrameIndex;
                r = n->cur.x;
                g = n->cur.y;
                b = n->cur.z;
                dx = n->dir.x;
                dy = n->dir.y;
                dz = n->dir.z;
                l = (Light *)((u8 *)gLightBuf + (idx * 32 + sub * 16));

                l->l.col[0] = r;
                l->l.col[1] = g;
                l->l.col[2] = b;
                l->l.pad1 = 0;
                l->l.colc[0] = r;
                l->l.colc[1] = g;
                l->l.colc[2] = b;
                l->l.pad2 = 0;
                l->l.pad3 = 0;
                l->l.dir[0] = dx;
                l->l.dir[1] = dy;
                l->l.dir[2] = dz;
                gSPLight(gDisplayListHead++, &gLightBuf[gLightBufCount][gFrameIndex], num);
                num++;
                gLightBufCount = gLightBufCount + 1;
                if (gLightBufCount >= LIGHT_BUF_SLOTS) {
                    return;
                }
            }
        }
    } else {
        gSPNumLights(gDisplayListHead++, gLights.list.count);
        for (n = gLights.list.sentinel.next; n != &gLights.list.sentinel; n = n->next) {
            idx = gLightBufCount;
            sub = gFrameIndex;
            r = n->cur.x;
            g = n->cur.y;
            b = n->cur.z;
            dx = n->dir.x;
            dy = n->dir.y;
            dz = n->dir.z;
            l = (Light *)((u8 *)gLightBuf + (idx * 32 + sub * 16));

            l->l.col[0] = r;
            l->l.col[1] = g;
            l->l.col[2] = b;
            l->l.pad1 = 0;
            l->l.colc[0] = r;
            l->l.colc[1] = g;
            l->l.colc[2] = b;
            l->l.pad2 = 0;
            l->l.pad3 = 0;
            l->l.dir[0] = dx;
            l->l.dir[1] = dy;
            l->l.dir[2] = dz;
            gSPLight(gDisplayListHead++, &gLightBuf[gLightBufCount][gFrameIndex], num);
            num++;
            gLightBufCount = gLightBufCount + 1;
            if (gLightBufCount >= LIGHT_BUF_SLOTS) {
                return;
            }
        }
    }
    gSPLight(gDisplayListHead++, &gLights, num);
    D_80297C30 = a->flags;
}

/* Every frame: age each light (at the end of its life it fades to black),
 * free the ones that have faded out, and turn and fade the rest. unk5A
 * counts the lights with unk09 == 2. */
void lightsUpdate(void) {
    LightNode *n;
    LightNode *next;

    gLights.list.unk5A = 0;
    for (n = gLights.list.sentinel.next; n != &gLights.list.sentinel; n = next) {
        next = n->next;
        if (n->life > 0) {
            n->life = n->life - 1;
            if (n->life == 0) {
                n->tgt.x = n->tgt.y = n->tgt.z = 0.0f;
            }
        } else if (n->life == 0) {
            if (sqrtf(n->cur.x * n->cur.x + n->cur.y * n->cur.y + n->cur.z * n->cur.z) < 1.0f) {
                lightFree(n);
                continue;
            }
        }
        if (n->unk09 == 2) {
            gLights.list.unk5A = gLights.list.unk5A + 1;
        }
        lightTurn(n);
        lightFadeStep(n);
    }
}

/* Turn one light: add the spin rates to its angles, step each towards its
 * target by at most turnStep, and rebuild its direction from them. (The
 * clamp's form is the ROM's: notes/matching/light.md.) */
static void lightTurn(LightNode *n) {
    Vec3f dir;
    f32 diff;
    s32 i;

    n->angle[0] += n->spinX;
    n->angle[1] += n->spinY;
    for (i = 0; i < 2; i++) {
        diff = angleDiff(n->angleTo[i], n->angle[i]);
        if (0.0f < diff) {
            n->angle[i] += (diff < n->turnStep) ? diff : n->turnStep;
        } else {
            n->angle[i] += (diff < -n->turnStep) ? -n->turnStep : diff;
        }
        n->angle[i] = angleWrap(n->angle[i]);
    }
    dir.x = dir.y = 0.0f;
    dir.z = 127.0f;
    vec3RotateAxis(&dir, &dir, n->angle[0], AXIS_X);
    vec3RotateY(&dir, &dir, n->angle[1]);
    n->dir.x = dir.x;
    n->dir.y = dir.y;
    n->dir.z = dir.z;
}

/* Step the colour toward its target by `rate`, clamping each component at
 * zero. */
static void lightFadeStep(LightNode *n) {
    Vec3f step;

    step.x = n->tgt.x - n->cur.x;
    step.y = n->tgt.y - n->cur.y;
    step.z = n->tgt.z - n->cur.z;
    vec3Normalize(&step);
    step.x = step.x * n->rate;
    step.y = step.y * n->rate;
    step.z = step.z * n->rate;
    n->cur.x = n->cur.x + step.x;
    n->cur.y = n->cur.y + step.y;
    n->cur.z = n->cur.z + step.z;
    if (n->cur.x < 0.0f) {
        n->cur.x = 0.0f;
    }
    if (n->cur.y < 0.0f) {
        n->cur.y = 0.0f;
    }
    if (n->cur.z < 0.0f) {
        n->cur.z = 0.0f;
    }
}

/* Give light `id` a new target direction and turn rate. */
static void lightSetDir(Lights *set, s32 id, f32 u, f32 v, f32 step) {
    LightNode *n;

    for (n = set->list.sentinel.next; n != &set->list.sentinel; n = n->next) {
        if (n->id == id) {
            n->angleTo[0] = u;
            n->angleTo[1] = v;
            n->turnStep = step;
            debugPrint(sprintf(gDebugBuf, "new light direction %f %f\n", u, v));
            return;
        }
    }
}

/* Turn light `id` (and its target) by (du, dv) at once. */
void lightTurnBy(Lights *set, s32 id, f32 du, f32 dv) {
    LightNode *n;

    for (n = set->list.sentinel.next; n != &set->list.sentinel; n = n->next) {
        if (n->id == id) {
            n->angleTo[0] += du;
            n->angle[0] += du;
            n->angleTo[1] += dv;
            n->angle[1] += dv;
            n->angleTo[0] = angleWrap(n->angleTo[0]);
            n->angle[0] = angleWrap(n->angle[0]);
            n->angleTo[1] = angleWrap(n->angleTo[1]);
            n->angle[1] = angleWrap(n->angle[1]);
            return;
        }
    }
}

/* Draw the queued ribbons: the render state and texture once, on the first
 * live slot; each live slot then ages by one frame. */
void ribbonsDraw(void) {
    s32 i;
    s32 started;

    started = 0;
    for (i = 0; i < RIBBON_MAX; i++) {
        if (gRibbons[i].life != 0) {
            if (started == 0) {
                gSPClearGeometryMode(gDisplayListHead++, G_LIGHTING);
                if (gFog.enable != 0) {
                    gDPSetRenderMode(gDisplayListHead++, G_RM_FOG_SHADE_A, G_RM_ZB_CLD_SURF2);
                    gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_PASS2);
                } else {
                    gDPSetRenderMode(gDisplayListHead++, G_RM_ZB_CLD_SURF, G_RM_ZB_CLD_SURF2);
                    gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
                }
                texLoad(gRibbonTex);
                started = 1;
            }
            ribbonDraw(&gRibbons[i].pos, &gRibbons[i].dir,
                          gRibbons[i].r, gRibbons[i].g,
                          gRibbons[i].b, gRibbons[i].segs,
                          gRibbons[i].flags, gRibbons[i].jitter,
                          gRibbons[i].width);
            gRibbons[i].life--;
        }
    }
}

/* Queue a ribbon from pos to dir in the first free slot of gRibbons, for
 * `life` frames, unless its midpoint is out of view range. `tbl` and the
 * order of the stores are the ROM's: notes/matching/light.md. */
void ribbonQueue(Vec3f *pos, Vec3f *dir, u8 r, u8 g, u8 b, u8 segs, u16 life, s16 flags, f32 jitter, f32 width) {
    Vec3f mid;
    Ribbon *tbl;
    s32 i;

    vec3Combine(&mid, pos, 0.5f, dir, 0.5f);
    if (vec3DistSq(&mid, &gCamEye.pos) > (f32)(gViewFar * gViewFar)) {
        return;
    }
    for (i = 0; i < RIBBON_MAX; i++) {
        if (gRibbons[i].life == 0) {
            break;
        }
    }
    if (i == RIBBON_MAX) {
        return;
    }
    tbl = gRibbons;
    tbl[i].pos = *pos;
    gRibbons[i].dir = *dir;
    gRibbons[i].r = r;
    gRibbons[i].g = g;
    gRibbons[i].b = b;
    gRibbons[i].segs = segs;
    gRibbons[i].flags = flags;
    gRibbons[i].jitter = jitter;
    gRibbons[i].width = width;
    gRibbons[i].life = life; /* last: non-zero marks the slot live */
}

/* Draw one ribbon: a chain of n + 1 points from pos to dir, the inner ones
 * jittered (flags 4: either way, 8: down, else up), each widened sideways
 * into a pair of vertices (flags 1: widening, 2: widest in the middle, else
 * even), and n quads between them. The casts, the element pointers and the
 * one `step` local are the ROM's: notes/matching/light.md. */
static void ribbonDraw(Vec3f *pos, Vec3f *dir, u8 r, u8 g, u8 b, s16 n, s16 flags, f32 scale, f32 width) {
    Vec3f off;
    s32 i;
    f32 step;
    Vec3f *p;
    Vec3f *q;
    Vec3f *dst;

    gDPSetPrimColor(gDisplayListHead++, 0, 0, r, g, b, 0xFF);
    step = 1.0f / n;
    gRibbonPoints[0] = *pos;
    gRibbonPoints[n] = *dir;
    off.x = dir->x - pos->x;
    off.y = dir->y - pos->y;
    off.z = dir->z - pos->z;
    off.x = off.x * step;
    off.y = off.y * step;
    off.z = off.z * step;
    for (i = 1; i < n + 1; i++) {
        dst = &gRibbonPoints[i];
        q = &gRibbonPoints[i - 1];
        dst->x = q->x + off.x;
        dst->y = q->y + off.y;
        dst->z = q->z + off.z;
    }
    step = sqrtf(off.x * off.x + off.y * off.y + off.z * off.z) * 1.4 * scale;
    for (i = 1; i < n; i++) {
        if (flags & 4) {
            off.x = randInt((u32)step) - step / 2.0f;
            off.y = randInt((u32)step) - step / 2.0f;
            off.z = randInt((u32)step) - step / 2.0f;
        } else if (flags & 8) {
            off.x = -randInt((u32)step);
            off.y = -randInt((u32)step);
            off.z = -randInt((u32)step);
        } else {
            off.x = randInt((u32)step);
            off.y = randInt((u32)step);
            off.z = randInt((u32)step);
        }
        if (i == 1 || i == n - 1) {
            off.x = off.x * 0.5;
            off.y = off.y * 0.5;
            off.z = off.z * 0.5;
        }
        p = &gRibbonPoints[i];
        p->x = p->x + off.x;
        p->y = p->y + off.y;
        p->z = p->z + off.z;
    }
    for (i = 0; i < n + 1; i++) {
        gVtxHead[i * 2].v.ob[0] = (s32)gRibbonPoints[i].x;
        gVtxHead[i * 2].v.ob[1] = (s32)gRibbonPoints[i].y;
        gVtxHead[i * 2].v.ob[2] = (s32)gRibbonPoints[i].z;
        gVtxHead[i * 2].v.flag = 0;
        gVtxHead[i * 2].v.tc[0] = 0;
        gVtxHead[i * 2].v.tc[1] = (i & 1) ? 0x200 : 0;
        gVtxHead[i * 2].v.cn[0] = 0xFF;
        gVtxHead[i * 2].v.cn[1] = 0xFF;
        gVtxHead[i * 2].v.cn[2] = 0xFF;
        gVtxHead[i * 2].v.cn[3] = 0xFF;
        if (flags & 1) {
            off.x = (f32)i * (5.0 / n) + 3.0;
        } else if (flags & 2) {
            if (i < n / 2) {
                off.x = (f32)i * (10.0 / n) + 3.0;
            } else {
                off.x = (f32)(n - i) * (10.0 / n) + 3.0;
            }
        } else {
            off.x = 8.0f;
        }
        off.x = off.x * width;
        off.y = 0.0f;
        off.z = 0.0f;
        vec3RotateY(&off, &off, gCamEye.rot.y);
        p = &gRibbonPoints[i];
        off.x = off.x + p->x;
        off.y = off.y + p->y;
        off.z = off.z + p->z;
        gVtxHead[i * 2 + 1].v.ob[0] = (s32)off.x;
        gVtxHead[i * 2 + 1].v.ob[1] = (s32)off.y;
        gVtxHead[i * 2 + 1].v.ob[2] = (s32)off.z;
        gVtxHead[i * 2 + 1].v.flag = 0;
        gVtxHead[i * 2 + 1].v.tc[0] = 0x200;
        gVtxHead[i * 2 + 1].v.tc[1] = (i & 1) ? 0x200 : 0;
        gVtxHead[i * 2 + 1].v.cn[0] = 0xFF;
        gVtxHead[i * 2 + 1].v.cn[1] = 0xFF;
        gVtxHead[i * 2 + 1].v.cn[2] = 0xFF;
        gVtxHead[i * 2 + 1].v.cn[3] = 0xFF;
    }
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        s32 pointCount = n + 1;
        s32 vcount = pointCount * 2;
        s32 k2;

        gVtxHead += vcount;
        portGfxMotionKey(pos, dir);
        for (k2 = 0; k2 < n; k2++) {
            static const int order[6] = { 0, 2, 1, 2, 3, 1 };
            PortGfxDynVertex tris[6];
            s32 c;
            for (c = 0; c < 6; c++) {
                s32 vi = k2 * 2 + order[c];
                Vtx_t *src = &gVtxHead[-vcount + vi].v;
                tris[c].x = (f32)src->ob[0];
                tris[c].y = (f32)src->ob[1];
                tris[c].z = (f32)src->ob[2];
                tris[c].u = (f32)src->tc[0] / 32.0f;
                tris[c].v = (f32)src->tc[1] / 32.0f;
                tris[c].r = r;
                tris[c].g = g;
                tris[c].b = b;
                tris[c].a = 0xFF;
            }
            portGfxDrawWorldTriangles(tris, 6, gRibbonTex, 1.0f, 1,
                                      gFog.enable != 0, 2);
        }
        portGfxMotionKey(NULL, NULL);
        return;
    }
#endif
    gSPVertex(gDisplayListHead++, gVtxHead, i * 2, 0);
    gVtxHead += i * 2;
    for (i = 0; i < n; i++) {
        gSP2Triangles(gDisplayListHead++, i * 2, i * 2 + 2, i * 2 + 1, 0,
                      i * 2 + 2, i * 2 + 3, i * 2 + 1, 0);
        gSP2Triangles(gDisplayListHead++, i * 2, i * 2 + 1, i * 2 + 2, 0,
                      i * 2 + 2, i * 2 + 1, i * 2 + 3, 0);
    }
}

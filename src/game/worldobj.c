/*
 * worldobj.c: the smaller world objects. Hint-givers (Tip, "tip") open a
 * text panel when Glover asks; buzzers (BuzzerNode, "Buzzer") are beams
 * between two points that hurt, on a duty cycle; vents (VentNode, "Vent")
 * fire bullets or particles on a duty cycle; the quake shakes the camera and
 * the actors; blastAt pushes and hurts everything near an explosion; blur
 * trails (BlurTrail, "Blur") draw motion ribbons; the weather emits drops
 * and lightning.
 *
 * Records: Tip, TipLine, TipList, BuzzerNode, BuzzerList, VentNode,
 * VentList, Quake, BlurTrail, BlurList, Weather (include/worldobj.h).
 * Entry points: the *ListInit and *Add functions (flow, the loader), the
 * *Update functions (each frame), blursDraw (the draw pass), quakeStart,
 * quakeStartAt, blastAt, weatherSet, colourPuffSpawn.
 */

#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "landload.h"
#include "light.h"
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
#include "PR/gbi.h"

extern Gfx *gDisplayListHead;

/* This object's .data, in the ROM's order. Set while a hint is being read;
 * game.c and input.c hold Glover still on it. */
u8 gTipOpen = 0;
/* The weather drops' five colours, one RGB triple each (colourPuffSpawn
 * copies one into a drop's unkE8.unk1D..1F). */
static u8 gPuffColours[5][3] = {
    { 0xFD, 0xAD, 0x29 }, { 0xFF, 0xD2, 0x05 }, { 0xFE, 0x8D, 0x1E },
    { 0xFB, 0xE3, 0x15 }, { 0xFF, 0x6A, 0x11 },
};
/* The hint panel: the cue it has reached, its text scale and its alpha. */
static s32 gTipLine = 0;
static f32 gTipTextScale = 0.0f;
static u8 gTipAlpha = 0;
/* The screen shake's tuning (quakeUpdate). */
static f32 sQuakeShakeDiv = 10.0f;
static f32 sQuakeAmpDiv = 60.0f;
static f32 sQuakeTiltPeriod = 0.1f;
static f32 sQuakeTiltScale = 0.05f;
/* The vertex every trail vertex starts as (blurClear): at the origin,
 * grey 0xC8 and transparent. */
static Vtx gBlurVtxTemplate = { { { 0, 0, 0 }, 0, { 0, 0 }, { 0xC8, 0xC8, 0xC8, 0x00 } } };
/* The trails' render state, which blursDraw calls ahead of drawing the
 * trails. */
static Gfx gBlurRenderDl[10] = {
    gsDPPipeSync(),
    gsSPClearGeometryMode(G_SHADE | G_SHADING_SMOOTH | G_CULL_BOTH | G_FOG | G_LIGHTING |
                          G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR | G_LOD),
    gsSPTexture(0, 0, 0, 0, G_OFF),
    gsDPSetCombineMode(G_CC_SHADE, G_CC_SHADE),
    gsDPSetRenderMode(G_RM_AA_ZB_XLU_SURF, G_RM_AA_ZB_XLU_SURF2),
    gsSPSetGeometryMode(G_SHADE | G_SHADING_SMOOTH | G_ZBUFFER),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPPipelineMode(G_PM_NPRIMITIVE),
    gsDPPipeSync(),
    gsSPEndDisplayList(),
};
/* Which of the three drop sizes comes next: this object's last .data, a
 * byte off a word boundary (notes/matching/worldobj.md). */
u8 gWeatherDropSize = 0;

/* This object's .bss, in the order include/worldobj.h declares it. */
s16 gTipHint;
Quake gQuake;
ScreenSpr gTipPicSpr;
s32 gBuzzerPhase;
Texture *gTipSprites[2];
BuzzerList gBuzzerList;
ScreenSpr gTipPaneSpr;
ScreenSpr gTipPromptSpr;
TipList gTipList;
/* Four bytes nothing references, between the TipList and gTipLines
 * (notes/matching/worldobj.md). */
u8 D_802AA9D4[4];
TipLine *gTipLines;
BlurList gBlurList;
VentList gVentList;
Weather gWeather;

/* MIN is PR/gbi.h's; MAX is not: the ROM's tests are the other way round
 * (buzzerUpdate, quakeStartAt). */
#undef MAX
#define MAX(a, b) ((a) < (b) ? (b) : (a))
#define LEN(v) sqrtf((v).x * (v).x + (v).y * (v).y + (v).z * (v).z)

f32 sqrtf(f32);
static void tipPanelUpdate(Tip *p);

static void buzzerUpdate(BuzzerNode *n);
static s32 actorTouchesSegment(Actor *a, Vec3f *p0, Vec3f *p1);
void ventUpdate(VentNode *n);
static void blurFade(BlurTrail *n);
static void blurDraw(BlurTrail *n);

/* Empties the registry and picks the cue table for the current language.
 * Chained, with `next` inner, as buzzerListInit below. */
void tipListInit(void) {
    gTipList.sentinel.prev = gTipList.sentinel.next = &gTipList.sentinel;
    gTipList.count = 0;
    switch (gGameState[0].language) {
    case LANG_ENGLISH:
        gTipLines = gTipsEnglish;
        break;
    case LANG_FRENCH:
        gTipLines = gTipsFrench;
        break;
    case LANG_GERMAN:
        gTipLines = gTipsGerman;
        break;
    }
}

/* Appends at the tail. `h` and the count as a member of the list are both
 * the ROM's (notes/matching/worldobj.md). */
void tipAdd(Tip *n) {
    Tip *h = gTipList.sentinel.prev;

    n->next = h;
    n->prev = h->prev;
    h->prev->next = n;
    h->prev = n;
    gTipList.count++;
}

/* The "$Revision:" pair every game object puts at the head of its .rodata
 * run (rcsid run 49); it has to stay ahead of anything here that emits
 * rodata. The functions stay in address order. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* The hint-givers' frame. One that is idle bobs (its two sprite sizes breathe
 * against each other round 48), sheds a spark every other frame and blinks
 * one frame in twenty; one already heard only pulses. Either opens when the
 * player is within 20 units with the button down, or on its own at two fixed
 * moments of two particular levels. An open one is handed to tipPanelUpdate.
 * Matching notes: notes/matching/worldobj.md. */
void tipsUpdate(void) {
    Tip *p;
    Vec3f dir;
    Vec3f pos;
    f32 bob;

    gTipOpen = 0;
    for (p = gTipList.sentinel.prev; p != &gTipList.sentinel; p = p->prev) {
        p->unkB0++;
        if (gWorldFrozen == 0 && p->state == 0) {
            if (p->heard == 0) {
                bob = sineWave(5.0f, gModeFrames, 0) * 10.0f;
                p->spr.scaleX = bob + 48.0f;
                p->spr.scaleY = 48.0f - bob;
                bob = sineWave(2.0f, p->unkB0 / 3.0f, 0);
                dir.x = 1.0f;
                dir.y = -0.5f;
                dir.z = 0.0f;
                vec3RotateY(&dir, &dir, gModeFrames);
                pos = p->pos;
                p->spr.pos.y = p->pos.y + bob * 4.0f + 10.0f;
                pos.y += bob;
                if (gModeFrames & 1) {
                    pos = p->spr.pos;
                    pos.x += randInt(7) - 3;
                    pos.y -= 5.0f;
                    pos.z += randInt(7) - 3;
                    pclSpawn(PCL_NEWISP, &pos, &dir, 0, 0);
                }
                if (randInt(0x14) == 1) {
                    p->spr.pic = gTipSprites[1];
                } else {
                    p->spr.pic = gTipSprites[0];
                }
                p->spr.a = 0xF0;
            } else {
                bob = sineWave(10.0f, gModeFrames, 0) * 10.0f;
                p->spr.scaleX = bob + 48.0f;
                p->spr.scaleY = 48.0f - bob;
                p->spr.a = (sineWave(5.0f, p->unkB0 / 3.0f, 0) + 1.0f) * 30.0f + 60.0f;
                p->spr.pic = gTipSprites[1];
                p->shadowAlpha = 0x8C;
                p->unk2D = 0x8C;
            }
            if ((vec3Dist(&gPlayerActor.pos, &p->pos) < 20.0f && gPads[gPadPort].pressed[PAD_B] != 0)
                || (gGameState[0].level == LEVEL_HUB_1 && p->hint == 0 && gModeFrames == 0x14A && gGameState[0].cameoActive != 0)
                || (gGameState[0].level == LEVEL_ASSAULT_COURSE && p->hint == 0 && gModeFrames == 0x43)) {
                sfxPlayAt(0x3B, &p->pos, 0x64, 0xBE);
                p->state = 1;
                p->heard = 1;
                p->timer = 0;
                gTipHint = p->hint;
            }
        }
        if (p->state == 1) {
            gTipOpen = 1;
            tipPanelUpdate(p);
        }
        if (p->state == 2) {
            p->state = 0;
        }
    }
}

/* An open hint: the panel slides in over six frames and fades up over six
 * more, the text is drawn a page at a time (a cue of type 0 continues the
 * page, 1 ends it, 2 ends the hint), the button turns the page or, on the
 * last one, starts the fade and slide back out; at 1012 the hint-giver is
 * released. The pound sign at the foot blinks while there is more to read.
 * Matching notes: notes/matching/worldobj.md. */
static void tipPanelUpdate(Tip *p) {
    s32 i = 0;
    s32 line;

    textSetFont(TEXT_FONT_HELP);
    if (p->timer == 0) {
        gWorldFrozen = 1;
        gTipPicSpr.x = 80.0f;
        gTipPicSpr.y = 60.0f;
        gTipPaneSpr.x = gTipPaneSpr.y = 0.0f;
        gTipPromptSpr.x = 180.0f;
        gTipPromptSpr.y = 160.0f;
        screenSprLink(&gTipPaneSpr);
        screenSprLink(&gTipPicSpr);
        gTipPicSpr.scaleX = 0x40;
        gTipPicSpr.scaleY = 0x40;
        gTipPicSpr.scaleX = 0x400;
        gTipPicSpr.scaleY = 0x400;
        gTipPicSpr.a = 0;
        gTipPaneSpr.scaleX = 0;
        gTipPaneSpr.scaleY = 0;
        gTipPromptSpr.scaleY = 0;
        gTipPromptSpr.scaleX = 0;
        gTipPaneSpr.a = 0xC8;
        gTipPaneSpr.r = 0xFF;
        gTipPaneSpr.g = 0xC8;
        gTipPaneSpr.b = 0xFF;
        gTipAlpha = 0;
        gTipLine = 0;
        gTipTextScale = 1.0f;
        for (; i < p->hint; i++) {
            while (gTipLines[gTipLine].end != 2) {
                gTipLine++;
            }
            gTipLine++;
        }
    }
    if (p->timer < 6) {
        gTipPaneSpr.x += 26.0f;
        gTipPaneSpr.y += 20.0f;
        gTipPaneSpr.scaleX += 0x42A;
        gTipPaneSpr.scaleY += 0x341;
    } else if (p->timer < 12) {
        gTipPaneSpr.scaleX = 0x1900;
        gTipPaneSpr.scaleY = 0x1388;
        gTipAlpha += 0x2A;
        gTipPicSpr.a += 0x2A;
        gTipPaneSpr.x = 160.0f;
        gTipPaneSpr.y = 120.0f;
    }
    if (gPads[gPadPort].pressed[PAD_A] != 0 && p->timer >= 13 && p->timer < 1000) {
        sfxPlayAt(0xB4, &p->pos, 0x78, 0x78);
        i = gTipLine;
        while (gTipLines[i++].end == 0) {
        }
        i--;
        if (gTipLines[i].end == 2) {
            p->timer = 1000;
        } else {
            while (gTipLines[gTipLine++].end == 0) {
            }
        }
    }
    if (p->timer == 100) {
        gTipPromptSpr.scaleY = 0x400;
        gTipPromptSpr.scaleX = 0x400;
        if (gModeFrames & 4) {
            gTipPromptSpr.r = gTipPromptSpr.g = gTipPromptSpr.b = 0xFF;
        } else {
            gTipPromptSpr.r = gTipPromptSpr.g = gTipPromptSpr.b = 0xC8;
        }
    } else {
        gTipPromptSpr.scaleY = 0;
        gTipPromptSpr.scaleX = 0;
    }
    if (!(p->timer >= 100 && p->timer < 1000)) {
        p->timer++;
    }
    if (p->timer >= 1000 && p->timer < 1007) {
        gTipAlpha -= 0x2A;
        gTipPicSpr.a -= 0x2A;
    }
    if (p->timer >= 1007) {
        gTipPaneSpr.x += 26.0f;
        gTipPaneSpr.y += 20.0f;
        gTipAlpha = 0;
        gTipPaneSpr.scaleX -= 0x42A;
        gTipPaneSpr.scaleY -= 0x341;
    }
    if (p->timer == 1012) {
        p->state = 2;
        gWorldFrozen = 0;
        gPads[gPadPort].ignore[PAD_A] = 1;
        screenSprUnlink(&gTipPicSpr);
        screenSprUnlink(&gTipPaneSpr);
    }
    i = gTipLine;
    line = 1;
    textPrint(0xA0, 0x41, 0xAA, 0xAA, 0xFF, gTipAlpha, gTipTextScale, gTipTextScale, TEXT_STATE_NEW, gMsgTipSays[gGameState[0].language], TEXT_ALIGN_CENTER);
    while (gTipLines[i].end == 0) {
        textPrint(0xA0, line++ * 0xF + 0x46, 0xFF, 0xFF, 0xFF, gTipAlpha, gTipTextScale, gTipTextScale, TEXT_STATE_NEW, gTipLines[i].text, TEXT_ALIGN_CENTER);
        i++;
    }
    textPrint(0xA0, line * 0xF + 0x46, 0xFF, 0xFF, 0xFF, gTipAlpha, gTipTextScale, gTipTextScale, TEXT_STATE_NEW, gTipLines[i].text, TEXT_ALIGN_CENTER);
    if (gModeFrames & 8) {
        textPrint(0xF5, 0xBE, 0xFF, 0xFF, 0xFF, gTipAlpha, gTipTextScale, gTipTextScale, TEXT_STATE_NEW, "\xA3", TEXT_ALIGN_CENTER);
    }
    textSetFont(TEXT_FONT_BIG);
}

/* The chained assignment is the ROM's store order (notes/matching/worldobj.md). */
void buzzerListInit(void) {
    gBuzzerList.sentinel.prev = gBuzzerList.sentinel.next = &gBuzzerList.sentinel;
    gBuzzerList.count = 0;
}

void buzzerAdd(BuzzerNode *n) {
    BuzzerNode *h = gBuzzerList.sentinel.prev;

    n->next = h;
    n->prev = h->prev;
    h->prev->next = n;
    h->prev = n;
    gBuzzerList.count++;
}

/* Runs every enabled node, with gBuzzerPhase handing each one a phase 60 further
 * on than the last. */
void buzzersUpdate(void) {
    BuzzerNode *p;

    gBuzzerPhase = 0;
    for (p = gBuzzerList.sentinel.prev; p != &gBuzzerList.sentinel; p = p->prev) {
        if (p->on != 0) {
            buzzerUpdate(p);
        }
        gBuzzerPhase += 0x3C;
    }
}

/* A colour channel held to 0..255, the floor on the s16 and the ceiling on
 * an int copy, as the ROM has it (notes/matching/worldobj.md). */
static __inline s32 clamp(s16 x) {
    s32 y;

    if (x < 0) {
        x = 0;
    }
    y = x;
    if (y > 0xFF) {
        y = 0xFF;
    }
    return y;
}

/* One beam's frame: run its on/off cycle (starting and stopping its sound),
 * and while it is on find its two ends -- each either fixed or riding a
 * platform -- draw it twice in a colour that is the node's own, jittered, or
 * now and then a white flash, test both actors against the segment, and put
 * the sound at its midpoint.
 * Matching notes: notes/matching/worldobj.md. */
static void buzzerUpdate(BuzzerNode *n) {
    Vec3f a;
    Vec3f b;
    Vec3f d;
    s32 count;
    s16 i;
    s16 red;
    s16 green;
    s16 blue;

    if (n->timer > 0) {
        n->timer--;
        if (n->timer == 0) {
            if (n->lit != 0) {
                sfxSlotStop(&n->sfx);
                n->lit = 0;
                n->timer = n->offTimes[n->span];
            } else {
                sfxSlotStart(&n->sfx, 0x3C, 0x3C, &n->mid, 0x80);
                n->lit = 1;
                n->timer = n->onTimes[n->span];
                n->span = (n->span + 1) % n->numSpans;
            }
        }
    }
    if (n->lit != 0 && gModeFrames != 0) {
        if (n->plat0 != NULL) {
            vec3RotateQuat(&a, &n->p0, &n->plat0->act.orient);
            a.x += n->plat0->act.pos.x;
            a.y += n->plat0->act.pos.y;
            a.z += n->plat0->act.pos.z;
        } else {
            a = n->p0;
        }
        if (n->plat1 != NULL) {
            vec3RotateQuat(&b, &n->p1, &n->plat1->act.orient);
            b.x += n->plat1->act.pos.x;
            b.y += n->plat1->act.pos.y;
            b.z += n->plat1->act.pos.z;
        } else {
            b = n->p1;
        }
        d.x = a.x - b.x;
        d.y = a.y - b.y;
        d.z = a.z - b.z;
        count = MIN(MAX(LEN(d) / 10.0, 5.0), 13.0);
        for (i = 0; i < 2; i++) {
            if ((n->flags & 0x10) && randInt(10) < 3) {
                red = green = blue = 0xFF;
            } else if (n->jitter != 0) {
                red = n->r + randInt(n->jitter * 2 + 1) - n->jitter;
                green = n->g + randInt(n->jitter * 2 + 1) - n->jitter;
                blue = n->b + randInt(n->jitter * 2 + 1) - n->jitter;
                red = clamp(red);
                green = clamp(green);
                blue = clamp(blue);
            } else {
                red = n->r;
                green = n->g;
                blue = n->b;
            }
            ribbonQueue(&a, &b, red, green, blue, count, 1, n->flags, n->unk50, n->unk54);
        }
        if ((gModeFrames & 1) && (n->flags & 0x40)) {
            gGameState[0].fade = 0xEB;
            if (red == 0xFF && green == 0xFF && blue == 0xFF) {
                fadeSetRgb(0, 0, 0);
            } else {
                fadeSetRgb(0xD7, 0xD7, 0xFF);
            }
        }
        if (actorTouchesSegment(&gPlayerActor, &a, &b)) {
            playerDamage(0, 0);
        }
        if (actorTouchesSegment(&gBall, &a, &b)) {
            ballDestroy();
        }
        n->mid.x = a.x + b.x;
        n->mid.y = a.y + b.y;
        n->mid.z = a.z + b.z;
        n->mid.x *= 0.5;
        n->mid.y *= 0.5;
        n->mid.z *= 0.5;
        sfxSlotUpdate(&n->sfx);
        n->sfx.pitch = sineWave(30.0f, gModeFrames, gBuzzerPhase) * 10.0f + 128.0f;
    }
}

/* Whether the actor's sphere touches the segment p0..p1: project its centre
 * onto the segment, reject a foot that falls off either end, and compare the
 * squared distance to the foot with the squared radius.
 * Matching notes: notes/matching/worldobj.md. */
static s32 actorTouchesSegment(Actor *a, Vec3f *p0, Vec3f *p1) {
    Vec3f d;
    Vec3f q;
    f32 len;
    f32 inv;
    f32 t;

    d.x = p1->x - p0->x;
    d.y = p1->y - p0->y;
    d.z = p1->z - p0->z;
    len = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    if (len == 0.0f) {
        return 0;
    }
    inv = 1.0f / len;
    d.x *= inv;
    d.y *= inv;
    d.z *= inv;
    t = (d.x * a->pos.x + d.y * a->pos.y + d.z * a->pos.z) - (p0->x * d.x + p0->y * d.y + p0->z * d.z);
    if (t < 0.0f || len < t) {
        return 0;
    }
    vec3AddScaled(&q, p0, &d, t);
    d.x = a->pos.x - q.x;
    d.y = a->pos.y - q.y;
    d.z = a->pos.z - q.z;
    return d.x * d.x + d.y * d.y + d.z * d.z < a->radius * a->radius;
}

void ventListInit(void) {
    gVentList.sentinel.prev = gVentList.sentinel.next = &gVentList.sentinel;
    gVentList.count = 0;
}

void ventAdd(VentNode *n) {
    VentNode *h = gVentList.sentinel.prev;

    n->next = h;
    n->prev = h->prev;
    h->prev->next = n;
    h->prev = n;
    gVentList.count++;
}

static void ventRemove(VentNode *n) {
    n->next->prev = n->prev;
    n->prev->next = n->next;
    gVentList.count--;
}

void ventsUpdate(void) {
    VentNode *p;

    for (p = gVentList.sentinel.prev; p != &gVentList.sentinel; p = p->prev) {
        if (p->on != 0) {
            ventUpdate(p);
        }
    }
}

/* One launcher's frame: run the duty cycle, and while it is on (and the game
 * clock is running) fire. BulletKind 8 only sheds particles; the rest take a
 * projectile from bulletNew, aim it -- through the platform's rotation if
 * the launcher rides one -- jitter it, and finish it by type. A launcher that
 * is off lets its sound decay.
 * Matching notes: notes/matching/worldobj.md. */
void ventUpdate(VentNode *n) {
    Vec3f dir;
    Vec3f pos;
    Bullet *b;
    Pcl *p;
    s32 i;

    if (n->timer > 0) {
        n->timer--;
        if (n->timer == 0) {
            if (n->firing != 0) {
                n->firing = 0;
                n->timer = n->offTimes[n->span];
            } else {
                if (n->sfx.handle == 0 && n->sfx.sound != 0) {
                    sfxSlotStart(&n->sfx, n->sfx.sound, 0x46, &n->sfxPos, n->sfx.pitch);
                }
                n->firing = 1;
                n->timer = n->onTimes[n->span];
                n->span = (n->span + 1) % n->numSpans;
                if (n->timer == 0) {
                    n->firing = 0;
                    n->timer = 1;
                    ventUpdate(n);
                    return;
                }
            }
        }
    }
    if (n->firing != 0 && gModeFrames != 0) {
        if (n->type == 8) {
            if (randInt(10) < 5) {
                dir = n->dir;
                dir.y += 1.0f;
                pos = n->pos;
                pos.x += randInt(10) - 5;
                pos.y += randInt(10) - 5;
                pos.z += randInt(10) - 5;
                pclSpawn(PCL_BUBBLE, &pos, &dir, 0, 0);
            }
        } else {
            b = bulletNew(n->bulletKind);
            if (n->plat != NULL) {
                vec3RotateQuat(&b->act.vel, &n->dir, &n->plat->act.orient);
                vec3RotateQuat(&b->act.pos, &n->pos, &n->plat->act.orient);
                b->act.vel.x += n->plat->act.vel.x;
                b->act.vel.y += n->plat->act.vel.y;
                b->act.vel.z += n->plat->act.vel.z;
                b->act.pos.x += n->plat->act.pos.x;
                b->act.pos.y += n->plat->act.pos.y;
                b->act.pos.z += n->plat->act.pos.z;
            } else {
                b->act.pos = n->pos;
                b->act.vel = n->dir;
            }
            if (n->bulletKind != 0x12) {
                b->act.vel.x += (randInt(11) - 5) / 20.0f;
                b->act.vel.y += (randInt(11) - 5) / 20.0f;
                b->act.vel.z += (randInt(11) - 5) / 20.0f;
            }
            bulletSetup(b, 0, 0);
            if (n->bulletKind == 4 && gGameState[0].level == LEVEL_CARNIVAL_1) {
                for (i = 0; i < 2; i++) {
                    b->sub[i].scaleX *= 2;
                    b->sub[i].scaleY *= 2;
                    b->sub[i].anim.desc.scaleStart *= 2;
                    b->sub[i].anim.desc.scaleEnd *= 2;
                }
            } else if (n->bulletKind == 0x18) {
                sfxPlayAt(0x1B, &b->act.pos, 0x64, 0x64);
                pclSpawn(PCL_POPB, &b->act.pos, &gVec3Zero, 0, 0);
                for (i = 0; i < 5; i++) {
                    dir.x = b->act.vel.x / 2.0f + randInt(7) - 3.0f;
                    dir.y = b->act.vel.y / 2.0f + randInt(7) - 3.0f;
                    dir.z = b->act.vel.z / 2.0f + randInt(7) - 3.0f;
                    p = pclSpawn(PCL_P, &b->act.pos, &dir, 0, 0);
                    if (p != NULL) {
                        p->act.timer = 5;
                        p->act.beh->damping = 0.6f;
                        p->act.damping = 0.6f;
                    }
                }
            }
            bulletLink(b);
            n->sfxPos = b->act.pos;
            b->castKind = 0xF;
            b->effect = 0xF;
        }
    } else if (n->sfx.handle != 0 && gGameState[0].level != LEVEL_CARNIVAL_1) {
        n->sfx.level -= 5;
        if (n->sfx.level <= 0) {
            sfxSlotStop(&n->sfx);
        }
    }
    sfxSlotUpdate(&n->sfx);
}

/* The searches take an s32 key though the field is s16: an s16 parameter
 * changes the loop's branch (notes/matching/worldobj.md). */
VentNode *ventFindNext(VentNode *n, s32 id) {
    VentNode *p;

    for (p = n->prev; p != &gVentList.sentinel; p = p->prev) {
        if (p->id == id) {
            return p;
        }
    }
    return NULL;
}

AmbSnd *ambSndFindNext(AmbSnd *n, s32 id) {
    AmbSnd *p;

    for (p = n->prev; p != &gAmbSnds.sentinel; p = p->prev) {
        if (p->unk4A == id) {
            return p;
        }
    }
    return NULL;
}

BuzzerNode *buzzerFindNext(BuzzerNode *n, s32 id) {
    BuzzerNode *p;

    for (p = n->prev; p != &gBuzzerList.sentinel; p = p->prev) {
        if (p->id == id) {
            return p;
        }
    }
    return NULL;
}

/* Arms the timed effect at 0x802AA708: a duration (halved, plus one, under
 * flag 4), the rate that carries a phase through cycles turns in that time, and
 * a start time back-dated so the phase begins at 3*pi/2. Does nothing while
 * gDemoMode is set.
 * Non-static __inline: quakeStartAt has the body in line
 * (notes/matching/worldobj.md). */
__inline void quakeStart(s16 frames, s16 ampEnd, s16 ampStart, s16 cycles, s32 flags) {
    if (gDemoMode == 0) {
        if (flags & 4) {
            gQuake.timer = frames / 2 + 1;
        } else {
            gQuake.timer = frames;
        }
        gQuake.rate = gQuake.timer / (f32)(cycles * 6.283185308);
        gQuake.phase = gQuake.rate * 9.424777962 / 2.0 - gModeFrames;
        gQuake.ampStart = ampStart;
        gQuake.ampEnd = ampEnd;
        gQuake.flags = flags;
    }
}

/* Arms the shake from a distance: nothing beyond `near` of *D_8028FAC8
 * (except on level 0x26, which always shakes), a length and a strength that
 * fall off with distance at a fifth per unit and are capped at 1000, and on
 * level 0x26 five times that, held to 50..800 and 25..400. A shake already
 * running is only replaced from inside its own radius.
 * Matching notes: notes/matching/worldobj.md. */
void quakeStartAt(Vec3f *pos, s16 frames, f32 near, f32 far, s16 cycles, s32 flags) {
    f32 d;
    f32 lo;
    f32 hi;

    if (gDemoMode == 2) {
        return;
    }
    d = vec3Dist(gCamera.follow, pos);
    if (!(d < near) && gGameState[0].level != LEVEL_SPACE_BOSS_1) {
        return;
    }
    lo = near - d;
    lo *= 0.2;
    lo = MIN(lo, 1000.0f);
    hi = far - d;
    hi *= 0.2;
    hi = MIN(hi, 1000.0f);
    if (gGameState[0].level == LEVEL_SPACE_BOSS_1) {
        lo *= 5.0f;
        hi *= 5.0f;
        lo = MIN(MAX(lo, 50.0f), 800.0f);
        hi = MIN(MAX(hi, 25.0f), 400.0f);
    }
    if (gQuake.timer != 0 && !(gQuake.ampEnd < d)) {
        return;
    }
    quakeStart(frames, lo, hi, cycles, flags);
}

/* Runs the shake: a countdown whose strength eases from unk06 to unk04 along
 * a cosine, spent on whichever of three things the flags ask for -- rolling
 * and jolting the camera (2; 8 makes the jolt a vertical judder that
 * alternates by frame), and kicking the two actors sideways (1).
 * Matching notes: notes/matching/worldobj.md. */
void quakeUpdate(void) {
    Vec3f v;
    f32 amp;
    f32 t;
    s32 axis;

    if (gQuake.timer > 0) {
        gQuake.timer--;
        t = (sineWave(gQuake.rate, gQuake.phase, gModeFrames) + 1.0) / 2.0;
        amp = t * gQuake.ampEnd + (1.0f - t) * gQuake.ampStart;
        if (gQuake.flags & 2) {
            vec3RotateAxis(&gViewUp, &gViewUpRest, sineWave(sQuakeTiltPeriod, gModeFrames, 0) * (sQuakeTiltScale * MIN(amp, 500.0f)) / 200.0f, AXIS_Z);
            if (gQuake.flags & 8) {
                if (gQuake.timer & 1) {
                    gCamEye.pos.y += amp / (sQuakeShakeDiv * 2.0f);
                    gCamera.lookAt.pos.y += amp / (sQuakeShakeDiv * 2.0f);
                } else {
                    gCamEye.pos.y -= amp / (sQuakeShakeDiv * 2.0f);
                    gCamera.lookAt.pos.y -= amp / (sQuakeShakeDiv * 2.0f);
                }
            } else {
                if (randInt(10) < 5) {
                    (&gCamEye.vel.x)[randInt(3)] += amp / (sQuakeShakeDiv * 2.0f);
                } else {
                    (&gCamEye.vel.x)[randInt(3)] -= amp / (sQuakeShakeDiv * 2.0f);
                }
                if (randInt(10) < 5) {
                    (&gCamera.lookAt.pos.x)[randInt(3)] += amp / (sQuakeShakeDiv * 4.0f);
                } else {
                    (&gCamera.lookAt.pos.x)[randInt(3)] -= amp / (sQuakeShakeDiv * 4.0f);
                }
            }
        }
        amp = (randInt(amp) - amp / 2.0f) / sQuakeAmpDiv;
        axis = randInt(2);
        if (axis == 1) {
            axis = 2;
        }
        if (gQuake.flags & 1) {
            if (gPlayerActor.col->onGround != 0) {
                (&gPlayerActor.vel.x)[axis] += amp * 10.0f / gPlayerActor.beh->mass;
            }
            if (gBall.col->onGround != 0) {
                (&gBall.vel.x)[axis] += amp * 10.0f / gBall.beh->mass;
            }
        }
    }
}

/* Offset and distance from `pos` to the actor; true when within `range`.
 * Non-static __inline: blastAt has it in line three times
 * (notes/matching/worldobj.md). */
__inline s32 actorWithin(Actor *a, Vec3f *pos, f32 range, Vec3f *d, f32 *dist) {
    d->x = a->pos.x - pos->x;
    d->y = a->pos.y - pos->y;
    d->z = a->pos.z - pos->z;
    *dist = sqrtf(d->x * d->x + d->y * d->y + d->z * d->z);
    if (*dist <= range) {
        return 1;
    }
    return 0;
}

/* A blast at `pos`. Every live enemy within pushRange except `skip` is told
 * (nmeKill); each of the two actors within pushRange is thrown away from
 * the centre in proportion to how far inside it is, with at least 8 of lift
 * up to 12, and each within hitRange takes the hit.
 * Matching notes: notes/matching/worldobj.md. */
void blastAt(Vec3f *pos, f32 hitRange, f32 pushRange, Nme *skip, f32 maxSpeed, f32 force) {
    Vec3f d;
    f32 dist;
    s32 i;
    s32 hit;
    Vec3f *v;

    for (i = 0; i < gNmeCount; i++) {
        if (gNmes[i].actor.liveState != 0 && &gNmes[i] != skip) {
            if (actorWithin(&gNmes[i].actor, pos, pushRange, &d, &dist)) {
                nmeKill(&gNmes[i]);
            }
        }
    }
    hit = actorWithin(&gPlayerActor, pos, hitRange, &d, &dist);
    if (dist < pushRange) {
        if ((gPlayerActor.stats->state == PLAYER_STATE_CROUCH || gPlayerActor.stats->state == PLAYER_STATE_CRAWL) == 0 && gPlayer.deathTimer == 0) {
            playerSetState(PLAYER_STATE_AIR);
        }
        v = &gPlayerActor.vel;
        v->x = v->y = v->z = 0.0f;
        vec3AccScaled(v, &d, (pushRange - dist) * force);
        actorCapSpeed(&gPlayerActor, maxSpeed);
        if (gPlayerActor.vel.y < 12.0f) {
            gPlayerActor.vel.y = MIN(gPlayerActor.vel.y + 8.0f, 12.0f);
            actorCapSpeed(&gPlayerActor, maxSpeed);
        }
        if (gBall.owner == &gPlayerActor) {
            ballLetGo();
        }
        if ((gPlayerActor.stats->state == PLAYER_STATE_CROUCH || gPlayerActor.stats->state == PLAYER_STATE_CRAWL) == 0) {
            gPlayerActor.flags |= 0x1002000;
            gPlayerActor.targetRot.x = 1.5707964f;
            gPlayerActor.targetRot.y = angleWrap(atan2Table(gPlayerActor.vel.x, gPlayerActor.vel.z));
            gPlayerActor.col->onGround = 0;
        }
    }
    if (hit) {
        if (gPlayerActor.stats->state == PLAYER_STATE_CROUCH || gPlayerActor.stats->state == PLAYER_STATE_CRAWL) {
            playerDamage(0, 1);
        } else {
            playerDie(0);
        }
    }
    hit = actorWithin(&gBall, pos, hitRange, &d, &dist);
    if (dist < pushRange) {
        vec3AccScaled(&gBall.vel, &d, (pushRange - dist) * force);
        actorCapSpeed(&gBall, maxSpeed);
        if (gBall.vel.y < 12.0f) {
            gBall.vel.y = MIN(gBall.vel.y + 8.0f, 12.0f);
            actorCapSpeed(&gBall, maxSpeed);
        }
        gBall.col->onGround = 0;
    }
    if (hit) {
        ballDestroy();
    }
}

/* Clears a trail: no segment visible, every vertex the template.
 * Non-static __inline: blurAdd has the body in line. */
__inline void blurClear(BlurTrail *n) {
    s32 i;

    for (i = 0; i < 15; i++) {
        n->segs[i].alphaA = 0;
        n->segs[i].alphaB = 0;
    }
    for (i = 0; i < 30; i++) {
        n->vtx[0][i] = gBlurVtxTemplate;
        n->vtx[1][i] = gBlurVtxTemplate;
    }
}

/* Starts a trail at its first cross-section. */
void blurStart(BlurTrail *n, Vec3f *a, Vec3f *b, u8 alphaA, u8 alphaB, u8 fadeA, u8 fadeB) {
    n->head = 0;
    n->tail = 0;
    n->alphaA = alphaA;
    n->alphaB = alphaB;
    n->fadeA = fadeA;
    n->fadeB = fadeB;
    n->segs[n->head].endA = *a;
    n->segs[n->head].endB = *b;
    n->segs[n->head].alphaA = alphaA;
    n->segs[n->head].alphaB = alphaB;
    n->head++;
}

/* Appends a cross-section at the ring's write index. */
void blurAddSeg(BlurTrail *n, Vec3f *a, Vec3f *b) {
    n->segs[n->head].endA = *a;
    n->segs[n->head].endB = *b;
    n->segs[n->head].alphaA = n->alphaA;
    n->segs[n->head].alphaB = n->alphaB;
    n->head++;
    if (n->head == 15) {
        n->head = 0;
    }
}

/* Fades every cross-section by the trail's two rates. An alpha of 1 is the
 * floor for a live segment; from there the next step takes it to 0. */
static void blurFade(BlurTrail *n) {
    s32 i;

    for (i = 0; i < 15; i++) {
        if (n->segs[i].alphaA < 2) {
            n->segs[i].alphaA = 0;
        } else if (n->fadeA < n->segs[i].alphaA) {
            n->segs[i].alphaA -= n->fadeA;
        } else {
            n->segs[i].alphaA = 1;
        }
        if (n->segs[i].alphaB < 2) {
            n->segs[i].alphaB = 0;
        } else if (n->fadeB < n->segs[i].alphaB) {
            n->segs[i].alphaB -= n->fadeB;
        } else {
            n->segs[i].alphaB = 1;
        }
    }
}

/* One cross-section into the vertex buffer: nothing for a dead one (which
 * also advances the ring's tail), two vertices otherwise. The three
 * collection loops below are this one body written three times. */
#define SEG() \
    if (n->segs[i].alphaA == 0 && n->segs[i].alphaB == 0) { \
        n->tail++; \
        if (n->tail == 15) { \
            n->tail = 0; \
        } \
    } else { \
        n->vtx[n->vtxBuf][nv].v.ob[0] = n->segs[i].endA.x; \
        n->vtx[n->vtxBuf][nv].v.ob[1] = n->segs[i].endA.y; \
        n->vtx[n->vtxBuf][nv].v.ob[2] = n->segs[i].endA.z; \
        n->vtx[n->vtxBuf][nv].v.cn[3] = n->segs[i].alphaA; \
        nv++; \
        n->vtx[n->vtxBuf][nv].v.ob[0] = n->segs[i].endB.x; \
        n->vtx[n->vtxBuf][nv].v.ob[1] = n->segs[i].endB.y; \
        n->vtx[n->vtxBuf][nv].v.ob[2] = n->segs[i].endB.z; \
        n->vtx[n->vtxBuf][nv].v.cn[3] = n->segs[i].alphaB; \
        nv++; \
    }

/* Draws one trail: collects the live cross-sections of the ring, tail to
 * head, into this frame's vertex buffer, then emits them as a triangle strip
 * in batches of thirty vertices that overlap by two. The first arm of the
 * batch loop cannot be reached (at most 28 vertices are collected) and is in
 * the ROM all the same.
 *
 * `i += nv;` in the remainder arm is a store nothing reads, landed by the
 * owner's ruling of 2026-11-26 (HANDOFF.md): the ROM shows that `i` was
 * assigned again in the loop, not which statement did it.
 * notes/matching/worldobj.md has the measurements. */
static void blurDraw(BlurTrail *n) {
    s32 i;
    s32 nv = 0;
    s32 k;
    s32 count;

    if (n->head < n->tail) {
        for (i = n->tail; i < 15; i++) {
            SEG();
        }
        for (i = 0; i < n->head; i++) {
            SEG();
        }
    } else {
        for (i = n->tail; i < n->head; i++) {
            SEG();
        }
    }
    i = 0;
    if (nv < 4) {
        if (n->idleFrames != 0xFF) {
            n->idleFrames++;
        }
        return;
    }
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        PortGfxDynVertex tris[96];
        s32 out = 0;
        s32 kk;

        {
            static const int order[6] = { 0, 2, 1, 1, 2, 3 };
            for (kk = 0; kk + 3 < nv && out + 6 <= 96; kk += 2) {
                s32 c;
                for (c = 0; c < 6; c++) {
                    s32 vi = i + kk + order[c];
                    tris[out].x = (f32)n->vtx[n->vtxBuf][vi].v.ob[0];
                    tris[out].y = (f32)n->vtx[n->vtxBuf][vi].v.ob[1];
                    tris[out].z = (f32)n->vtx[n->vtxBuf][vi].v.ob[2];
                    tris[out].u = 0.0f;
                    tris[out].v = 0.0f;
                    tris[out].r = n->vtx[n->vtxBuf][vi].v.cn[0];
                    tris[out].g = n->vtx[n->vtxBuf][vi].v.cn[1];
                    tris[out].b = n->vtx[n->vtxBuf][vi].v.cn[2];
                    tris[out].a = n->vtx[n->vtxBuf][vi].v.cn[3];
                    out++;
                }
            }
            if (out > 0) {
                /* Blur trails clear G_FOG and both cull modes (gBlurRenderDl). */
                portGfxMotionKey(n, NULL);
                portGfxDrawWorldTriangles(tris, out, NULL, 1.0f, 1, 0, 0);
                portGfxMotionKey(NULL, NULL);
            }
        }
        n->vtxBuf = 1 - n->vtxBuf;
        return;
    }
#endif
    for (;;) {
        if (nv > 30) {
            gSPVertex(gDisplayListHead++, &n->vtx[n->vtxBuf][i], 30, 0);
            for (k = 0; k < 27; k += 2) {
                gSP2Triangles(gDisplayListHead++, k, k + 2, k + 1, 0, k + 1, k + 2, k + 3, 0);
            }
            i += 28;
            nv -= 28;
        } else {
            if (nv != 0) {
                gSPVertex(gDisplayListHead++, &n->vtx[n->vtxBuf][i], nv, 0);
                i += nv;
                count = ((nv - 4) / 2 + 1) * 2;
                for (k = 0; k < count; k += 2) {
                    gSP2Triangles(gDisplayListHead++, k, k + 2, k + 1, 0, k + 1, k + 2, k + 3, 0);
                }
            }
            break;
        }
    }
    n->vtxBuf = 1 - n->vtxBuf;
}

void blurListInit(void) {
    gBlurList.count = 0;
    gBlurList.sentinel.next = &gBlurList.sentinel;
    gBlurList.sentinel.prev = &gBlurList.sentinel;
}

/* Clears a trail and links it in. The head is read at the declaration: the
 * ROM loads it ahead of the open-coded blurClear. */
void blurAdd(BlurTrail *n) {
    BlurTrail *h = gBlurList.sentinel.prev;

    blurClear(n);
    n->idleFrames = 0;
    n->next = h;
    n->prev = h->prev;
    h->prev->next = n;
    h->prev = n;
    gBlurList.count++;
}

/* Non-static __inline: blursUpdate has the body in line. */
__inline void blurRemove(BlurTrail *n) {
    if (n->prev != NULL) {
        n->next->prev = n->prev;
        n->prev->next = n->next;
        n->prev = NULL;
        gBlurList.count--;
    }
}

/* Draws every trail, behind one G_DL to the shared render state. */
void blursDraw(void) {
    BlurTrail *p;

    if (gBlurList.count != 0) {
        gSPDisplayList(gDisplayListHead++, gBlurRenderDl);
        for (p = gBlurList.sentinel.prev; p != &gBlurList.sentinel; p = p->prev) {
            blurDraw(p);
        }
    }
}

/* Fades every trail, and unlinks one whose idleFrames has run past 10 (0xFF
 * marks one still being fed); the unlink is blurRemove in line
 * (notes/matching/worldobj.md). */
void blursUpdate(void) {
    BlurTrail *p;
    BlurTrail *next;

    for (p = gBlurList.sentinel.prev; p != &gBlurList.sentinel; p = next) {
        next = p->prev;
        blurFade(p);
        if (p->idleFrames != 0xFF && p->idleFrames > 10) {
            blurRemove(p);
        }
    }
}

/* The emitter's frame: flash the screen while a lightning strike is still
 * counting down, then (while the emitter is on) roll for a new strike if it
 * is the stormy kind, and turn the accumulated rate into drops, unk02 of them
 * per 0x40 of unk08. Drops cycle through three sizes, gWeatherDropSize keeping the
 * place.
 * Matching notes: notes/matching/worldobj.md. */
void weatherUpdate(void) {
    ScreenDebris *s;
    s16 i;

    if ((gModeFrames & 1) && gWeather.flash != 0) {
        gWeather.flash--;
        if (randInt(10) & 1) {
            screenFadeSet(0xDC, 0xDC, 0xFF, 0xE6, -0x1E);
        } else {
            screenFadeSet(0, 0, 0, 0xE6, -0x1E);
        }
    }
    if (gWeather.timer == 0) {
        return;
    }
    if (gWeather.timer > 0) {
        gWeather.timer--;
    }
    if (gWeather.kind == 2 && gWeather.flash == 0) {
        if (randInt(2000) < 5) {
            gWeather.flash = randInt(5) + 5;
            sfxPlay(0xF8, randInt(0x28) + 0x50, 0x80, randInt(0x38) + 0x64);
        }
    }
    gWeather.accum += gWeather.rate;
    while (gWeather.accum > 0x40) {
        for (i = 0; i < gWeather.perBatch; i++) {
            s = debrisSpawn(randInt(0x15E), 0, gWeather.velX, gWeather.velY, gWeather.kind, 0);
            if (s == NULL) {
                gWeather.accum %= 0x40;
                return;
            }
            if (gWeatherDropSize == 0) {
                s->scale = s->scaleTarget = 0x400;
                s->alpha = s->alphaTarget = gWeather.alphaLarge;
            }
            if (gWeatherDropSize == 1) {
                s->scale = s->scaleTarget = 0x300;
                s->alpha = s->alphaTarget = gWeather.alphaMedium;
                s->velX *= 0.75;
                s->velY *= 0.75;
            }
            if (gWeatherDropSize == 2) {
                s->scale = s->scaleTarget = 0x200;
                s->alpha = s->alphaTarget = gWeather.alphaSmall;
                s->velX *= 0.5;
                s->velY *= 0.5;
            }
            s->life = (s8)gWeather.life + randInt(2);
            gWeatherDropSize++;
            if (gWeatherDropSize == 3) {
                gWeatherDropSize = 0;
            }
        }
        gWeather.accum -= 0x40;
    }
}

/* Configures the emitter. The members are written in parameter order, which is
 * not address order. */
void weatherSet(s16 kind, s16 rate, s16 perBatch, u8 alphaLarge, u8 alphaMedium, u8 alphaSmall, s8 velX, s8 velY, u8 life, s16 timer) {
    gWeather.kind = kind;
    gWeather.rate = rate;
    gWeather.perBatch = perBatch;
    gWeather.alphaLarge = alphaLarge;
    gWeather.alphaMedium = alphaMedium;
    gWeather.alphaSmall = alphaSmall;
    gWeather.velX = velX;
    gWeather.velY = velY;
    gWeather.life = life;
    gWeather.timer = timer;
}

/* Spawns a type-0x15 particle in one of five colours and scales its two
 * sizes. The pair of 2147483648.0f the pool ends on are cc1's own, one per
 * float-to-u16 conversion. */
void colourPuffSpawn(Vec3f *pos, Vec3f *vel, f32 scale) {
    Pcl *p = pclSpawn(PCL_PUFF, pos, vel, 0, 0);

    if (p != NULL) {
        u8 i = randInt(5);

        p->spr.r = gPuffColours[i][0];
        p->spr.g = gPuffColours[i][1];
        p->spr.b = gPuffColours[i][2];
        p->spr.scaleY = 0;
        p->spr.scaleX = 0;
        p->spr.anim.desc.scaleStart = p->spr.anim.desc.scaleStart * scale;
        p->spr.anim.desc.scaleEnd = p->spr.anim.desc.scaleEnd * scale;
    }
}

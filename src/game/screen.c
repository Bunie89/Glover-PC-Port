/*
 * What is drawn in 2D, and the world's billboards.
 *
 * Records: ScreenSpr (a picture drawn through an SDK Sprite, tiled into
 * "bit-%d" Bitmaps, in gScreenSprs), Spr (a world-space billboard with an
 * animation from a WidgetDesc, in gSprs), Backdrop (scrolling or parented
 * background layers), Meter (the HUD's eased readouts) and ScreenDebris (40
 * sparkles, lives, rain, snow, yes/no).
 *
 * Entry points: screenSprBuild/Link/Unlink and screenSprDrawOver; hudDraw
 * (graphicsThread, ahead of the text); sprLink/Unlink, sprAnimStart and
 * sprDrawList/sprDrawListFrom (draw.c); backdropLink, backdropPlaceAll and
 * backdropDrawAll; the screen fade (screenFadeOut/In/IsOut/Set/Draw); the
 * debris (debrisInit, debrisSpawn, debrisBurst, debrisUpdateAll, debrisFree).
 * Matching notes and the carve's history: notes/matching/screen.md and
 * notes/TU_MAP.md (the split that was reverted).
 */
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "PR/os.h"
#include "PR/sp.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "collect.h"
#include "crc.h"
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
#include "records.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "string.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"
#include "worldobj.h"
#ifdef GLOVER_PORT
#include "port_gfx.h"
#endif
#include "PR/gbi.h"

typedef f32 Mtx4[4][4];

/* Only the two boss fields the HUD reads: the number of full health-bar
 * segments (lb, so signed) and the partial segment's fill, 0..20. */
typedef struct Boss {
    /* 0x00 */ s8  segments;
    /* 0x01 */ u8  pad01[0x2F];
    /* 0x30 */ s16 segmentFill;
} Boss;

extern ScreenDebris  gDebris[];
extern Gfx  *gDisplayListHead;

extern f32 gSprFogScale;
extern u8 *gVtxHead;
/* The viewport: vscale x/y/z at 0x70/0x72/0x74, vtrans x/y/z at 0x78/0x7A/0x7C. */
#ifdef GLOVER_PORT
extern s16 gViewport[8];
#define SCREEN_VIEWPORT_X gViewport[0]
#else
extern s16 gViewport;
#define SCREEN_VIEWPORT_X gViewport
#endif
#ifdef GLOVER_PORT
/* The viewport is one s16[8]; splat named four of its interior halfwords. */
#define D_80202272 gViewport[1]
#define D_80202274 gViewport[2]
#define D_80202278 gViewport[4]
#define D_8020227A gViewport[5]
#define D_8020227C gViewport[6]
#else
extern s16 D_80202272;
extern s16 D_80202274;
extern s16 D_80202278;
extern s16 D_8020227A;
extern s16 D_8020227C;
#endif

extern Mtx4 gSprViewProj;

/* The six texture-bank handles. They are Texture * variables, not byte arrays:
 * debrisSpawn assigns one of them straight into a slot's unk08 (an lw of the
 * variable's value) and debrisUpdate compares against two of them, while
 * debrisInit hands their ADDRESSES to texFind, which is the loader
 * that fills them in. */
extern Texture *gDebrisSparkPic;
extern Texture *gDebrisLivesPic;
extern Texture *gDebrisRainPic;
extern Texture *gDebrisSnowPic;
extern Texture *gDebrisYesPic;
extern Texture *gDebrisNoPic;
/* D_8028DCF8 is gDebris + 0x28; kept under its own name because that is the
 * relocation the ROM uses here. */
#ifdef GLOVER_PORT
#define D_8028DCF8 ((u8 *)gDebris + 0x28)
#else
extern u8 D_8028DCF8[];
#endif

extern s32  sprintf(void *buf, void *fmt, ...);
#ifdef GLOVER_PORT
extern void guSprite2DInit(void *dst, const void *pixels, const void *palette,
                           u16 width, u16 stride, u16 height, s16 fmt, s16 siz,
                           s32 offsetS, s32 offsetT);
#else
extern void guSprite2DInit(Prim *dst, s32 arg1, s32 arg2, u16 arg3, u16 arg4, u16 arg5, s16 arg6, s16 arg7, s32 arg8, s32 arg9);
#endif
#ifdef GLOVER_PORT
/* Splat's D_801ED403 is gFog.enable (hardcoded_syms.txt). */
#define D_801ED403 gFog.enable
#else
extern u8 D_801ED403;
#endif
extern void guMtxCatL(u8 *arg0, u8 *arg1, f32 *arg2);
/* Rotates src about Y by -angle into dst; the two may be the same vector. The
 * angle is the third argument, so o32 hands it over in $a2 as a GPR. */
extern void guMtxL2F(Mtx4 arg0, f32 *arg1);
extern f32  sqrtf(f32 arg0);

/* The object's .data, 0x801ED400..0x801ED66C (notes/data/screen.md),
 * between the debris "DD@Z..?do" and "@?$c". */
/* The fog colour, enable and range; nine files use it. */
Fog gFog = { 0x00, 0x51, 0xB3, 0xFF, 995, 1000 };
u8 gShowPadSprites = 0;
/* An RGBA per gGameState[0].level: landload.c takes the colour,
 * water.c the alpha of [6]. */
u8 gHubBackdropTint[8][4] = {
    { 0xFF, 0xFF, 0xFF, 0xFF },
    { 0xFF, 0xFF, 0xFF, 0xFF },
    { 0xFF, 0x3C, 0x00, 0xFF },
    { 0xFF, 0x80, 0x00, 0xFF },
    { 0xC8, 0xC8, 0xFF, 0xFF },
    { 0xE6, 0xFF, 0xFF, 0xFF },
    { 0xFF, 0xFF, 0xFF, 0x64 },
    { 0xFF, 0xFF, 0xFF, 0xFF },
};
/* UNKNOWN: a zero word. */
static s32 D_801ED42C = 0;
/* Render-state display lists. sDlSpr1Cycle, the 1-cycle twin of
 * sDlSpr2Cycle, is referenced by nothing. */
static Gfx sDlScreenSprMode[15] = {
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPPipelineMode(G_PM_NPRIMITIVE),
    gsDPSetTextureLOD(G_TL_TILE),
    gsDPSetTextureLUT(G_TT_NONE),
    gsDPSetTextureDetail(G_TD_CLAMP),
    gsDPSetTexturePersp(G_TP_NONE),
    gsDPSetTextureFilter(G_TF_BILERP),
    gsDPSetTextureConvert(G_TC_FILT),
    gsDPSetCombineMode(G_CC_MODULATERGB, G_CC_MODULATERGB),
    gsDPSetCombineKey(G_CK_NONE),
    gsDPSetAlphaCompare(G_AC_NONE),
    gsDPSetRenderMode(G_RM_AA_XLU_SURF, G_RM_AA_XLU_SURF2),
    gsDPSetColorDither(G_CD_BAYER),
    gsDPPipeSync(),
    gsSPEndDisplayList(),
};
static Gfx sDlScreenSprGeom[3] = {
    gsSPClearGeometryMode(G_CULL_FRONT | G_CULL_BACK | G_FOG | G_LIGHTING | G_TEXTURE_GEN |
                          G_TEXTURE_GEN_LINEAR | G_LOD),
    gsSPTexture(0, 0, 0, G_TX_RENDERTILE, G_OFF),
    gsSPEndDisplayList(),
};
static Gfx sDlBackdropMode[15] = {
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPPipelineMode(G_PM_NPRIMITIVE),
    gsDPSetTextureLOD(G_TL_TILE),
    gsDPSetTextureLUT(G_TT_RGBA16),
    gsDPSetTextureDetail(G_TD_CLAMP),
    gsDPSetTexturePersp(G_TP_NONE),
    gsDPSetTextureFilter(G_TF_BILERP),
    gsDPSetTextureConvert(G_TC_FILT),
    gsDPSetCombineMode(G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM),
    gsDPSetCombineKey(G_CK_NONE),
    gsDPSetAlphaCompare(G_AC_NONE),
    gsDPSetRenderMode(G_RM_AA_XLU_SURF, G_RM_AA_XLU_SURF2),
    gsDPSetColorDither(G_CD_BAYER),
    gsDPPipeSync(),
    gsSPEndDisplayList(),
};
static Gfx sDlBackdropGeom[4] = {
    gsSPClearGeometryMode(G_SHADE | G_SHADING_SMOOTH | G_CULL_FRONT | G_CULL_BACK | G_FOG | G_LIGHTING |
                          G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR | G_LOD),
    gsSPTexture(0, 0, 0, G_TX_RENDERTILE, G_OFF),
    gsSPSetGeometryMode(G_SHADE | G_SHADING_SMOOTH),
    gsSPEndDisplayList(),
};
static Gfx sDlSprGeom[4] = {
    gsSPClearGeometryMode(G_SHADE | G_SHADING_SMOOTH | G_CULL_FRONT | G_CULL_BACK | G_FOG | G_LIGHTING |
                          G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR | G_LOD),
    gsSPTexture(0, 0, 0, G_TX_RENDERTILE, G_OFF),
    gsSPSetGeometryMode(G_SHADE | G_SHADING_SMOOTH),
    gsSPEndDisplayList(),
};
static Gfx sDlSprMode[14] = {
    gsDPPipeSync(),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPPipelineMode(G_PM_NPRIMITIVE),
    gsDPSetScissor(G_SC_NON_INTERLACE, 0, 0, 320, 240),
    gsDPSetTextureLOD(G_TL_TILE),
    gsDPSetTextureDetail(G_TD_CLAMP),
    gsDPSetTexturePersp(G_TP_NONE),
    gsDPSetTextureFilter(G_TF_BILERP),
    gsDPSetTextureConvert(G_TC_FILT),
    gsDPSetCombineKey(G_CK_NONE),
    gsDPSetAlphaCompare(G_AC_NONE),
    gsDPSetColorDither(G_CD_DISABLE),
    gsDPSetDepthSource(G_ZS_PRIM),
    gsSPEndDisplayList(),
};
static Gfx sDlSpr2Cycle[4] = {
    gsDPPipeSync(),
    gsDPSetCycleType(G_CYC_2CYCLE),
    gsDPPipeSync(),
    gsSPEndDisplayList(),
};
static Gfx sDlSpr1Cycle[4] = {
    gsDPPipeSync(),
    gsDPSetCycleType(G_CYC_1CYCLE),
    gsDPPipeSync(),
    gsSPEndDisplayList(),
};

static s32 sScreenSprBitCount = 0;
TextEntry *gFlythruLine0 = NULL;
TextEntry *gFlythruLine1 = NULL;
TextEntry *gFlythruLine2 = NULL;
static s32 D_801ED638 = 0;
/* UNKNOWN: a word nothing references. */
static s32 D_801ED63C = 0x00FA0000;
/* hudDrawStatus's settings. None of these is referenced anywhere else in
 * this file. */
static s32 sHudBarStepY = 80;
static s32 sHudBarTop = 108;
static s32 sHudBarLeft = 29;
static s32 sHudBarSparks = 8;
static s16 sPadButtonLitFrames = 4;
static f32 sPadStickDiv = 20.0f;
static s16 sPadStickX = 24;
static s16 sPadStickY = 2;
/* debrisUpdate's. */
static f32 sDebrisDriftMove = 2000000.0f;
static f32 sDebrisDriftTurn = -3000.0f;
static f32 sSnowScaleRate = -3.0f;
static f32 sSnowScaleMax = 1200.0f;
extern ScreenSpr  gHudGaribSpr;
extern ScreenSpr  gHudBossBars[];
extern ScreenSpr  gHudTubeSprs[];
extern ScreenSpr  gHudHealthFull;
extern ScreenSpr  gHudHealthEmpty;
extern ScreenSpr  gHudLivesSpr;
#ifdef GLOVER_PORT
/* Splat's D_802997BC[0] is gNmes[0].actor.stats seen through the HUD's Boss view. */
#define D_802997BC ((Boss **)&gNmes[0].actor.stats)
#else
extern Boss *D_802997BC[];
#endif
/* strlen is <string.h>'s standard prototype on purpose -- the opposite of
 * text.c. This must be the compiler's BUILTIN strlen (sizetype return, const char *
 * argument, so duplicate_decls keeps DECL_BUILT_IN): preexpand_calls skips
 * builtin callees, and hudDrawStatus's `text[strlen(text)] = c` stores need
 * the base pointer loaded before the call, which only the non-pre-expanded
 * order gives. It still compiles to `jal strlen` (no strlensi on MIPS); the
 * symbol is strlen = 0x801D20F8 in linker_scripts/symbol_addrs.txt. */

/* screenSprDraw's globals. gFrameIndex selects which of the two frame buffers'
 * display-list ends (gScreenSprDl1Limit / gScreenSprDl0Limit, compared only by address) bounds
 * the gScreenSprs.dlNext cursor. */
extern u8 gScreenSprDl1Limit[];
extern u8 gScreenSprDl0Limit[];

/* Plain textbook min/max, used by sprDrawRect. gcc 2.7 turns MAX(v, 0) on
 * an int into the nor/sra 31/and mask and MIN(v, 0) into slti/negu/and -- the
 * exact sequences the ROM has -- so no hand-written mask is needed. */
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

static void screenSprTile(ScreenSpr *obj);
static void screenSprDraw(ScreenSpr *obj);
static void backdropDraw(Backdrop *n);
static void sprAnimStep(Spr *self);
static void sprDraw(Spr *spr);
static void hudDrawStatus(void);
static void sprDrawRect(Gfx **dlp, Spr *w, f32 x, f32 y, s32 depth, s32 scaleS, s32 scaleT);

static __inline s32 ceildiv(s32 n, s32 d) {
    return n / d + (n % d != 0);
}

/* The "$Revision" pair every source file emits; it must precede all rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

void screenSprBuild(ScreenSpr *spr) {
    char name[16];
    Texture *p = spr->pic;
    s32 dw;
    s32 dh;
    s32 n;

    dw = 0x20;
    dh = 0x20;
    if (p->width >= 0x41) {
        dw = 0x10;
    }
    if (p->width >= 0x81) {
        dw = 8;
    }
    n = ceildiv(p->width, dh) * ceildiv(p->height, dw);

    sprintf(name, "bit-%d", sScreenSprBitCount++);
#ifdef GLOVER_PORT
    spr->tiles = jalloc(n * sizeof(Bitmap), 1, name);
#else
    spr->tiles = jalloc(n << 4, 1, name);
#endif
    spr->b = 0xFF;
    spr->g = 0xFF;
    spr->r = 0xFF;
    spr->a = 0x7F;
    spr->sprite = gTextSprite;
    spr->sprite.bmfmt = p->fmt;
    spr->sprite.bmsiz = p->siz;
    spr->sprite.width = p->width;
    spr->sprite.height = p->height;
    spr->belowText = 1;
    screenSprTile(spr);
}

static void screenSprTile(ScreenSpr *obj) {
    Texture *img;
    Bitmap *p;
    s32 w;
    s32 h;
    s32 tw;
    s32 th;
    s32 nx;
    s32 ny;
    s32 i;
    s32 j;
    s32 total;
    s32 rem;
    s32 rem2;
    s32 t;

    img = obj->pic;
    th = 0x20;
    w = img->width;
    h = img->height;
    tw = 0x20;
    if (w >= 0x41) {
        th = 0x10;
    }
    if (w >= 0x81) {
        th = 8;
    }
    nx = w / tw;
    ny = h / th;
    nx += (w % tw != 0);
    ny += (h % th != 0);
    p = obj->tiles;
    total = nx * ny;
    for (j = 0; j < ny; j++) {
        for (i = 0; i < nx; i++) {
            p->s = i * tw;
            p->t = 0;
            if (w < 0x20) {
                p->width = w;
            } else if (i == nx - 1 && i > 0) {
                rem = w % tw;
                p->width = rem;
                if (rem == 0) {
                    p->width = tw;
                }
            } else {
                p->width = tw;
            }
            p->width_img = w;
            p->buf = (void *)(img->pixels + j * th * w * 2);
            if (h < th) {
                p->actualHeight = h;
            } else if (j == ny - 1 && j > 0) {
                rem2 = h % th;
                p->actualHeight = rem2;
                if (rem2 == 0) {
                    p->actualHeight = th;
                }
            } else {
                p->actualHeight = th;
            }
            p->LUToffset = 0;
            p++;
        }
    }
    t = img->height;
    if (th < t) {
        t = th;
    }
    obj->sprite.bmheight = t;
    t = img->height;
    if (th < t) {
        t = th;
    }
    obj->sprite.bmHreal = t;
    obj->sprite.nbitmaps = total;
    obj->sprite.ndisplist = total * 12 + 0x18;
    obj->sprite.bitmap = obj->tiles;
}

void screenSprListInit(void) {
    gScreenSprs.sentinel.next = gScreenSprs.sentinel.prev = &gScreenSprs.sentinel;
    gScreenSprs.count = 0;
}

void backdropListInit(void) {
    gBackdrops.sentinel.next = gBackdrops.sentinel.prev = &gBackdrops.sentinel;
    gBackdrops.count = 0;
}

void backdropLink(Backdrop *node) {
    Backdrop *p;

    if (node->next == NULL) {
        for (p = gBackdrops.sentinel.next; p != &gBackdrops.sentinel; p = p->next) {
            if (p->depth < node->depth) {
                break;
            }
            if (p->tex == node->tex && p->depth == node->depth) {
                break;
            }
        }
        node->next = p;
        node->prev = p->prev;
        p->prev->next = node;
        p->prev = node;
        gBackdrops.count++;
        node->visible = 1;
    }
}

/* __inline, and not static: the ROM has it out of line here and open-coded
 * in debrisSpawn and debrisUpdate (notes/matching/screen.md). */
__inline void screenSprUnlink(ScreenSpr *node) {
    if (node->next != NULL) {
        jfree(&node->tiles);
        node->prev->next = node->next;
        node->next->prev = node->prev;
        node->next = NULL;
        gScreenSprs.count--;
    }
}

/* See the note on screenSprUnlink. */
__inline void screenSprLink(ScreenSpr *node) {
    ScreenSpr *p;

    if (node->next != NULL) {
        return;
    }
    p = gScreenSprs.sentinel.next;
    while (p != &gScreenSprs.sentinel) {
        if (p == NULL) {
            debugPrint(sprintf(gDebugBuf, "oo la la\n"));
        }
        if (p->depth < node->depth) {
            break;
        }
        p = p->next;
    }
    node->next = p;
    node->prev = p->prev;
    p->prev->next = node;
    p->prev = node;
    gScreenSprs.count++;
}

void sprListInit(void) {
    gSprs.sentinel.next = gSprs.sentinel.prev = &gSprs.sentinel;
    gSprs.count = 0;
    gSprs.sentinel.flags = SPR_FLAG_LATE;
}

void sprLink(Spr *node, Spr *after) {
    if (node->next != NULL) {
        return;
    }
    if (after == NULL) {
        after = &gSprs.sentinel;
        while (after != gSprs.sentinel.prev) {
            if (!(node->flags & SPR_FLAG_LATE) && (after->next->flags & SPR_FLAG_LATE)) {
                break;
            }
            after = after->next;
        }
    }
    node->prev = after;
    node->next = after->next;
    after->next->prev = node;
    after->next = node;
    gSprs.count++;
    node->unk1C = 0;
}

void sprUnlink(Spr *node) {
    if (node->next != NULL) {
        node->anim.desc.mode = SPR_ANIM_OFF;
        node->prev->next = node->next;
        node->next->prev = node->prev;
        if (node->unk1C == 0) {
            node->next->unk1C = 0;
        }
        node->next = NULL;
        gSprs.count--;
    }
}

/* The HUD pass graphicsThread runs ahead of the text: the screen sprites
 * drawn below the text, the mode's HUD, and the alpha pulse of the three
 * queued text entries. */
void hudDraw(void) {
    ScreenSpr *p;

    gDPPipeSync(gDisplayListHead++);
    gSPDisplayList(gDisplayListHead++, sDlScreenSprGeom);
    gSPDisplayList(gDisplayListHead++, sDlScreenSprMode);

    if (gScreenSprs.count != 0 && gDrawScreenSprs != 0) {
        p = gScreenSprs.sentinel.next;
        while (p != &gScreenSprs.sentinel) {
            if (p->belowText != 0) {
                screenSprDraw(p);
            }
            p = p->next;
        }
    }

    /* The four-way test has to nest under the `== 4` rather than join it as a
     * fifth && term: left-associated && would fold the first two into the
     * bitwise form and lose the ROM's separate bne. */
    if (gGameState[0].mode == GAME_MODE_LEVEL) {
        if (gGameState[0].level != LEVEL_PRESENT && gGameState[0].level != LEVEL_SPBTWEEN &&
            gGameState[0].level != LEVEL_FLYTHRU && gGameState[0].level != LEVEL_FLYTHRU2) {
            hudDrawStatus();
        }
    }

    if (gGameState[0].mode == GAME_MODE_LEVEL && gGameState[0].level == LEVEL_FLYTHRU) {
        if (gFlythruLine0 != NULL) {
            gFlythruLine0->a = (sineWave(2.0f, gModeFrames / 3.0f, 0) + 1.0f) * 60.0f + 45.0f;
        }
        if (gFlythruLine1 != NULL) {
            gFlythruLine1->a = (sineWave(2.0f, (gModeFrames + 5) / 3.0f, 0) + 1.0f) * 60.0f + 45.0f;
        }
        if (gFlythruLine2 != NULL) {
            gFlythruLine2->a = (sineWave(2.0f, (gModeFrames + 10) / 3.0f, 0) + 1.0f) * 60.0f + 45.0f;
        }
    }
}

void screenSprDrawOver(void) {
    ScreenSpr *p;

    gDPPipeSync(gDisplayListHead++);
    gSPDisplayList(gDisplayListHead++, sDlScreenSprGeom);
    gSPDisplayList(gDisplayListHead++, sDlScreenSprMode);

    if (gScreenSprs.count != 0 && gDrawScreenSprs != 0) {
        p = gScreenSprs.sentinel.next;
        while (p != &gScreenSprs.sentinel) {
            if (p->belowText == 0) {
                screenSprDraw(p);
            }
            p = p->next;
        }
    }
}

/* Draws one screen sprite through the SDK sprite library, into the display
 * list at gScreenSprs.dlNext (screenSprDrawOver and hudDraw walk the list):
 * nothing once the cursor has passed this frame's buffer or a scale is zero;
 * otherwise it steps the frame list, then spInit, spMove/spColor/spScale,
 * a branch to spDraw's list, spFinish. Matching: notes/matching/screen.md. */
#ifdef GLOVER_PORT
static void screenSprDrawKeyed(ScreenSpr *obj, const void *motionKey, f32 offset);

static void screenSprDraw(ScreenSpr *obj) {
    screenSprDrawKeyed(obj, obj, 0);
}

static void screenSprDrawKeyed(ScreenSpr *obj, const void *motionKey, f32 offset) {
#else
static void screenSprDraw(ScreenSpr *obj) {
#endif
    Sprite *sp = &obj->sprite;
    Gfx *gfx;
    Texture *img;
    f32 hw;
    f32 hh;
    f32 px;
    f32 py;

#ifdef GLOVER_PORT
    Gfx *base = gFrameIndex ? gScreenSprDl1 : gScreenSprDl0;
    if (gScreenSprs.dlNext > base + PORT_SPR_DL_LIMIT) {
        return;
    }
#else
    if (gFrameIndex) {
        if ((u32)gScreenSprDl1Limit < (u32)gScreenSprs.dlNext) {
            return;
        }
    } else {
        if ((u32)gScreenSprDl0Limit < (u32)gScreenSprs.dlNext) {
            return;
        }
    }
#endif
    if (obj->scaleX == 0) {
        return;
    }
    if (obj->scaleY == 0) {
        return;
    }
    if (obj->frames != 0) {
        /* A multi-tile sprite (nbitmaps >= 2) is rebuilt from the new frame by
         * screenSprTile; a single-tile one just repoints its one tile. */
        if (obj->sprite.nbitmaps >= 2) {
            obj->pic = obj->frames->frames[obj->frame];
            screenSprTile(obj);
        } else {
            obj->sprite.bitmap->buf = (void *)obj->frames->frames[obj->frame]->pixels;
        }
        obj->frame++;
        if (obj->frame >= obj->frames->count) {
            obj->frame = 0;
        }
    }

#ifdef GLOVER_PORT
    if (portGfxReady()) {
        Texture *img2 = obj->pic;
        /* The frame animation above stores a new frame in obj->pic only for
         * multi-tile sprites; single-tile sprites just repoint bitmap->buf.
         * The drawn frame is the one selected before obj->frame advanced. */
        if (obj->frames != NULL && obj->frames->count > 0) {
            s32 frameIdx = obj->frame - 1;
            if (frameIdx < 0) {
                frameIdx = obj->frames->count - 1;
            }
            img2 = obj->frames->frames[frameIdx];
        }
        if (img2 != NULL) {
            f32 sx = (f32)obj->scaleX / 1024.0f;
            f32 sy = (f32)obj->scaleY / 1024.0f;
            f32 w = (f32)img2->width * sx;
            f32 h = (f32)img2->height * sy;

            portGfxMotionKey(motionKey, NULL);
            portGfxDrawTextureRect(img2, obj->x + offset - w * 0.5f,
                                   obj->y - h * 0.5f, w, h,
                                   0.0f, 0.0f, 1.0f, 1.0f,
                                   obj->r, obj->g, obj->b, obj->a, 1);
            portGfxMotionKey(NULL, NULL);
        }
        return;
    }
#endif
    gfx = gDisplayListHead;
    spInit(&gfx);
    sp->rsp_dl_next = gScreenSprs.dlNext;
    img = obj->pic;
    hw = img->width / 2.0f;
    hh = img->height / 2.0f;
    px = hw * (obj->scaleX / 1024.0f);
    px = obj->x - px;
    py = hh * (obj->scaleY / 1024.0f);
    py = obj->y - py;
    spMove(sp, (s32)px, (s32)py);
    spColor(sp, obj->r, obj->g, obj->b, obj->a);
    spScale(sp, obj->scaleX / 1024.0f, obj->scaleY / 1024.0f);
    gSPDisplayList(gfx++, spDraw(sp));
    gScreenSprs.dlNext = sp->rsp_dl_next;
    spFinish(&gfx);
    gDisplayListHead = gfx - 1;
}

void backdropDrawAll(void) {
    Backdrop *n;

    if (gBackdrops.count != 0) {
        gDPPipeSync(gDisplayListHead++);
        gSPDisplayList(gDisplayListHead++, sDlBackdropMode);
        gSPDisplayList(gDisplayListHead++, sDlBackdropGeom);

        for (n = gBackdrops.sentinel.next; n != &gBackdrops.sentinel; n = n->next) {
            if (n->visible != 0 && n->tex != 0) {
                gDPSetPrimColor(gDisplayListHead++, 0, 0, n->r, n->g, n->b, n->alpha);
                backdropDraw(n);
            }
        }
    }

    gDPPipeSync(gDisplayListHead++);
}

/* Emits the node's primitive record plus its colour and position commands,
 * then a second copy at +0x30 when scroll is set -- the wrapped-around half of
 * a scrolling element, kept on screen by the x sign test. */
static void backdropDraw(Backdrop *n) {
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        f32 w = (f32)n->tex->width * (f32)n->scaleX / 1024.0f;
        f32 h = (f32)n->tex->height * (f32)n->scaleY / 1024.0f;
        f32 u0 = n->flipX != 0 ? 1.0f : 0.0f;
        f32 u1 = n->flipX != 0 ? 0.0f : 1.0f;
        f32 v0 = n->flipY != 0 ? 1.0f : 0.0f;
        f32 v1 = n->flipY != 0 ? 0.0f : 1.0f;
        f32 x = (f32)n->x / 4.0f;
        f32 y = (f32)n->y / 4.0f;

        if (gGameState[0].mode == GAME_MODE_MENU && n == gMenuBackdrop &&
            n->tex->id == crcString("backgr.bmp")) {
            x += portGfxEdgeOffset();
        }
        portGfxMotionKey(n, n->tex);
        portGfxDrawTextureRect(n->tex, x, y, w, h, u0, v0, u1, v1,
                               n->r, n->g, n->b, n->alpha, 1);
        if (n->scroll != 0) {
            if (n->x < 0) {
                if (n->x + (n->tex->width * n->scaleX >> 8) < 0x500) {
                    portGfxDrawTextureRect(
                        n->tex, x + (f32)(n->tex->width * n->scaleX >> 8) / 4.0f,
                        y, w, h, u0, v0, u1, v1,
                        n->r, n->g, n->b, n->alpha, 1);
                }
            } else if (n->x > 0) {
                portGfxDrawTextureRect(
                    n->tex, x - (f32)(n->tex->width * n->scaleX >> 8) / 4.0f,
                    y, w, h, u0, v0, u1, v1,
                    n->r, n->g, n->b, n->alpha, 1);
            }
        }
        portGfxMotionKey(NULL, NULL);
        return;
    }
#endif
    guSprite2DInit(&n->sprite, n->tex->pixels, n->tex->palette, n->tex->width,
                  n->tex->width, n->tex->height, n->tex->fmt,
                  n->tex->siz, 0, 0);
    gSPSprite2DBase(gDisplayListHead++, OS_K0_TO_PHYSICAL(&n->sprite));
    gSPSprite2DScaleFlip(gDisplayListHead++, 0x100000 / n->scaleX, 0x100000 / n->scaleY, n->flipX, n->flipY);
    gSPSprite2DDraw(gDisplayListHead++, n->x, n->y);

    if (n->scroll != 0) {
        guSprite2DInit(&n->spriteWrap, n->tex->pixels, n->tex->palette, n->tex->width,
                      n->tex->width, n->tex->height, n->tex->fmt,
                      n->tex->siz, 0, 0);
        gSPSprite2DBase(gDisplayListHead++, OS_K0_TO_PHYSICAL(&n->spriteWrap));
        gSPSprite2DScaleFlip(gDisplayListHead++, 0x100000 / n->scaleX, 0x100000 / n->scaleY, n->flipX, n->flipY);
        if (n->x < 0) {
            if (n->x + (n->tex->width * n->scaleX >> 8) < 0x500) {
                gSPSprite2DDraw(gDisplayListHead++, n->x + (n->tex->width * n->scaleX >> 8), n->y);
            }
        } else if (n->x > 0) {
            gSPSprite2DDraw(gDisplayListHead++, n->x - (n->tex->width * n->scaleX >> 8), n->y);
        }
    }
}

void sprAnimStart(Spr *self, WidgetDesc *desc, u16 life) {
    self->anim.desc = *desc;
    self->flags = self->anim.desc.flags;
    self->anim.delay = 0;
    self->a = self->anim.desc.alphaStart;
    if (self->anim.desc.mode == SPR_ANIM_REVERSE_ONCE) {
        self->anim.frame = self->anim.desc.frames->count - 1;
        self->scaleX = self->scaleY = self->anim.desc.scaleEnd;
        self->flags |= SPR_FLAG_REVERSE;
    } else {
        self->anim.frame = 0;
        self->scaleX = self->scaleY = self->anim.desc.scaleStart;
        self->flags &= ~SPR_FLAG_REVERSE;
    }
    self->anim.life = self->anim.desc.life = life;
    if (self->anim.desc.mode == SPR_ANIM_RANDOM_LOOP) {
        self->anim.frame = randInt(self->anim.desc.frames->count);
        self->anim.desc.mode = SPR_ANIM_LOOP;
    }
    self->pic = desc->frames->frames[self->anim.frame];
}

/* step8/step16 interpolate a sprite's alpha / scale between the WidgetDesc's
 * end and start values over its life or its frames, storing only on a change.
 * sprAnimStep is byte-exact in the linked ROM only with fixup_asm.py's rule
 * 10 (notes/matching/screen.md). */
static __inline void step8(Spr *self, WidgetAnim *a, u8 from, s32 to) {
    if (from != to) {
        if (a->desc.life != 0) {
            self->a = from + (to - from) * a->life / a->desc.life;
        } else {
            self->a = from + (to - from) * (a->desc.frames->count - a->frame - 1) / (a->desc.frames->count - 1);
        }
    }
}

static __inline void step16(Spr *self, WidgetAnim *a, u16 from, s32 to) {
    if (from != to) {
        if (a->desc.life != 0) {
            self->scaleX = self->scaleY = from + (to - from) * a->life / a->desc.life;
        } else {
            self->scaleX = self->scaleY = from + (to - from) * (a->desc.frames->count - a->frame - 1) / (a->desc.frames->count - 1);
        }
    }
}

static void sprAnimStep(Spr *self) {
    WidgetAnim *a = &self->anim;

    if (self->anim.desc.life != 0) {
        self->anim.life--;
        if (self->anim.life == 0) {
            self->pic = 0;
            self->anim.desc.mode = SPR_ANIM_OFF;
            return;
        }
    }
    if (a->desc.mode == SPR_ANIM_FROZEN) {
        return;
    }
    step8(self, a, a->desc.alphaEnd, a->desc.alphaStart);
    step16(self, a, a->desc.scaleEnd, a->desc.scaleStart);
    if (a->desc.mode == SPR_ANIM_STILL) {
        return;
    }
    if (a->frame >= a->desc.frames->count) {
        if (a->desc.mode == SPR_ANIM_LOOP) {
            a->frame = 0;
        } else if (a->desc.mode == SPR_ANIM_ONCE) {
            self->pic = 0;
            return;
        }
    } else if (a->desc.mode == SPR_ANIM_REVERSE_ONCE) {
        if (a->frame == 0) {
            self->pic = 0;
            return;
        }
    }
    self->pic = a->desc.frames->frames[a->frame];
    if (a->delay > 0) {
        a->delay -= 0x20;
        return;
    }
    if (self->flags & SPR_FLAG_REVERSE) {
        a->frame--;
    } else {
        a->frame++;
    }
    a->delay += a->desc.frameDelay;
    if (a->desc.mode == SPR_ANIM_PINGPONG) {
        if (a->frame >= a->desc.frames->count) {
            self->flags |= SPR_FLAG_REVERSE;
            a->frame--;
        } else if (a->frame == 0) {
            self->flags &= ~SPR_FLAG_REVERSE;
        }
    }
}

/* Draws the SprList chain from the head until it reaches a node flagged
 * unk21 & 1, and hands that node back; sprDrawListFrom is the same walk resumed
 * from a given node. The `addu $v0,$s0,$zero` in every branch delay slot is
 * that live return value -- src/game/draw.c stores the result and passes
 * it on. */
Spr *sprDrawList(void) {
    f32 mtxF[16];
    Spr *p;

    gSprs.lastPic = 0;
    gSPDisplayList(gDisplayListHead++, sDlSprGeom);
    gSPDisplayList(gDisplayListHead++, sDlSprMode);
    gSprFogScale = 0x1F400 / (gFog.max - gFog.min);
    if (D_801ED403 != 0) {
        gSPDisplayList(gDisplayListHead++, sDlSpr2Cycle);
    }
    guMtxCatL(gGfxFrame + 0x4080, gGfxFrame, mtxF);
    guMtxL2F(gSprViewProj, mtxF);
    gSprs.lateModeSet = 0;
    if (D_801ED403 != 0) {
        gDPSetRenderMode(gDisplayListHead++, G_RM_FOG_PRIM_A, G_RM_AA_ZB_TEX_EDGE2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_PASS2);
    } else {
        gDPSetRenderMode(gDisplayListHead++, G_RM_AA_ZB_TEX_EDGE, G_RM_AA_ZB_TEX_EDGE2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
    }
    if (gWorldFrozen != 0) {
        p = gSprs.sentinel.next;
        while (p != &gSprs.sentinel && (p->flags & SPR_FLAG_LATE) == 0) {
            sprDraw(p);
            p = p->next;
        }
    } else {
        p = gSprs.sentinel.next;
        while (p != &gSprs.sentinel && (p->flags & SPR_FLAG_LATE) == 0) {
            sprDraw(p);
            if (p->anim.desc.mode != SPR_ANIM_OFF) {
                sprAnimStep(p);
            }
            p = p->next;
        }
    }
    return p;
}

void sprDrawListFrom(Spr *first) {
    f32 mtxF[16];
    Spr *p;

    gSprs.lastPic = 0;
    gSPDisplayList(gDisplayListHead++, sDlSprGeom);
    gSPDisplayList(gDisplayListHead++, sDlSprMode);
    gSprFogScale = 0x1F400 / (gFog.max - gFog.min);
    if (D_801ED403 != 0) {
        gSPDisplayList(gDisplayListHead++, sDlSpr2Cycle);
    }
    guMtxCatL(gGfxFrame + 0x4080, gGfxFrame, mtxF);
    guMtxL2F(gSprViewProj, mtxF);
    if (D_801ED403 != 0) {
        gDPSetRenderMode(gDisplayListHead++, G_RM_FOG_PRIM_A, G_RM_AA_ZB_TEX_EDGE2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_PASS2);
    } else {
        gDPSetRenderMode(gDisplayListHead++, G_RM_AA_ZB_TEX_EDGE, G_RM_AA_ZB_TEX_EDGE2);
        gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGBA_PRIM, G_CC_MODULATERGBA_PRIM);
    }
    p = first;
    if (gWorldFrozen != 0) {
        while (p != &gSprs.sentinel) {
            sprDraw(p);
            p = p->next;
        }
    } else {
        while (p != &gSprs.sentinel) {
            sprDraw(p);
            if (p->anim.desc.mode != SPR_ANIM_OFF) {
                sprAnimStep(p);
            }
            p = p->next;
        }
    }
}

/* Projects one billboard, culls it against the near/far radii, the frustum and
 * the screen rectangle, then emits its prim/fog colour and hands the rest to
 * sprDrawRect. Matching: notes/matching/screen.md. */
static void sprDraw(Spr *spr) {
    f32 d;
    f32 pw;
    f32 sx;
    f32 sy;
    f32 sz;
    f32 a;
    f32 t;
    s32 w;
    s32 h;
    s32 sscale;
    s32 tscale;

    if (spr->pic == NULL) {
        return;
    }
    if (spr->scaleX == 0) {
        return;
    }
    if (spr->scaleY == 0) {
        return;
    }

    d = vec3DistSq(&gCamEye.pos, &spr->pos);
    if (d > (f32)(gViewFar * gViewFar)) {
        return;
    }
    if (d < (f32)(gViewNear * gViewNear)) {
        return;
    }

    pw = gSprViewProj[0][3] * spr->pos.x + gSprViewProj[1][3] * spr->pos.y + gSprViewProj[2][3] * spr->pos.z + gSprViewProj[3][3];
    if (pw <= 0.0f) {
        return;
    }
    sz = gSprViewProj[0][2] * spr->pos.x + gSprViewProj[1][2] * spr->pos.y + gSprViewProj[2][2] * spr->pos.z + gSprViewProj[3][2];
    if (sz < 0.0f) {
        return;
    }
    sx = gSprViewProj[0][0] * spr->pos.x + gSprViewProj[1][0] * spr->pos.y + gSprViewProj[2][0] * spr->pos.z + gSprViewProj[3][0];
    sx = sx * SCREEN_VIEWPORT_X / pw + D_80202278;
    sz = (sz * D_80202274 / pw + D_8020227C) * 32.0f;
    sy = gSprViewProj[0][1] * spr->pos.x + gSprViewProj[1][1] * spr->pos.y + gSprViewProj[2][1] * spr->pos.z + gSprViewProj[3][1];
    sy = sy * D_80202272 / pw + D_8020227A;

    t = (sz - 16360.0f) / 16360.0f * gSprFogScale + 255.0f - gSprFogScale;
    a = (t < 0.0f) ? 0.0f : t;
    if (a >= 255.0f) {
        return;
    }

    sy = 960.0f - sy;
    d = sqrtf(d);

    w = spr->scaleX * 33;
    sx = sx + (f32)((spr->offsetX * w) << 4) / (d * gViewFov);
    if (sx > 1280.0f) {
        return;
    }
    if (sx + (f32)((spr->pic->width * w) << 4) / (d * gViewFov) <= 0.0f) {
        return;
    }
    h = spr->scaleY * 33;
    sy = sy + (f32)((spr->offsetY * h) << 4) / (d * gViewFov);
    if (sy > 960.0f) {
        return;
    }
    if (sy + (f32)((spr->pic->height * h) << 4) / (d * gViewFov) <= 0.0f) {
        return;
    }

    if (gSprs.lateModeSet == 0 && (spr->flags & SPR_FLAG_LATE)) {
        gSprs.lateModeSet = 1;
        if (D_801ED403 != 0) {
            gDPSetRenderMode(gDisplayListHead++, G_RM_FOG_PRIM_A, G_RM_ZB_CLD_SURF2);
        } else {
            gDPSetRenderMode(gDisplayListHead++, G_RM_ZB_CLD_SURF, G_RM_ZB_CLD_SURF2);
        }
    }
    if (D_801ED403 != 0) {
        gDPSetFogColor(gDisplayListHead++, gFog.r, gFog.g, gFog.b, (u32)a);
    }
    gDPSetPrimColor(gDisplayListHead++, 0, 0, spr->r, spr->g, spr->b, spr->a);
    sscale = (s32)(d * gViewFov);
    tscale = sscale;
    sscale = (sscale << 8) / (spr->scaleX * 33);
    tscale = (tscale << 8) / (spr->scaleY * 33);
    sprDrawRect(&gDisplayListHead, spr, sx, sy, (s32)sz, sscale, tscale);
    gDPPipeSync(gDisplayListHead++);
    gSprs.lastPic = spr->pic;
}

/* Emits one sprite's textured rectangle (sprDraw is the only caller):
 * G_SETPRIMDEPTH from depth, the TLUT/tile load when the picture differs
 * from gSprs.lastPic (by Texture.unk1A: CI4, CI8, 16b, 32b), then G_TEXRECT.
 * scaleS/scaleT are the s/t steps (1 << 10 = 1:1); SPR_FLAG_FLIP_X/Y mirror
 * the rectangle. Matching: notes/matching/screen.md. */
static void sprDrawRect(Gfx **dlp, Spr *w, f32 x, f32 y, s32 depth, s32 scaleS, s32 scaleT) {
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        f32 w1280, h1280;
        f32 depthNdc;
        f32 u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;

        if (w->pic == NULL || scaleS == 0 || scaleT == 0) {
            return;
        }
        /* The RDP texture rectangle covers inclusive pixel endpoints, so the
         * screen extent is one pixel wider/taller than the distance between
         * its first and last pixel centres. */
        w1280 = ((f32)w->pic->width - 1.0f) * 4096.0f / (f32)scaleS + 4.0f;
        h1280 = ((f32)w->pic->height - 1.0f) * 4096.0f / (f32)scaleT + 4.0f;
        if (w->flags & SPR_FLAG_FLIP_X) {
            u0 = 1.0f;
            u1 = 0.0f;
        }
        if (w->flags & SPR_FLAG_FLIP_Y) {
            v0 = 1.0f;
            v1 = 0.0f;
        }
        /* depth is (ndc * 511 + 511) * 32 from the viewport z scale/trans. */
        depthNdc = (f32)depth / 16352.0f - 1.0f;
        {
            /* The per-sprite fog factor sprDraw computes from the screen
             * depth (applied on hardware through G_RM_FOG_PRIM_A). */
            f32 fogFactor = -1.0f;
            if (D_801ED403 != 0 && gFog.max != gFog.min) {
                f32 t = ((f32)depth - 16360.0f) / 16360.0f * gSprFogScale +
                        255.0f - gSprFogScale;
                fogFactor = t / 255.0f;
                if (fogFactor < 0.0f) fogFactor = 0.0f;
                if (fogFactor > 1.0f) fogFactor = 1.0f;
            }
            portGfxMotionKey(w, NULL);
            portGfxDrawTextureRectDepthFog(w->pic, x / 4.0f, y / 4.0f,
                                        w1280 / 4.0f, h1280 / 4.0f,
                                        u0, v0, u1, v1,
                                        w->r, w->g, w->b, w->a, depthNdc, 1,
                                        fogFactor);
            portGfxMotionKey(NULL, NULL);
        }
        return;
    }
#endif
    Gfx *dl = *dlp;
    s32 dtdy;
    s32 dsdx;
    s32 xoff;
    s32 yoff;
    s32 uls;
    s32 ult;
    f32 lrx;
    f32 lry;

    gDPSetPrimDepth(dl++, depth, 0);

    dsdx = scaleS;
    if (w->flags & SPR_FLAG_FLIP_X) {
        dsdx = -dsdx;
    }
    dtdy = scaleT;
    if (w->flags & SPR_FLAG_FLIP_Y) {
        dtdy = -dtdy;
    }

    /* -16 is -0.5 texel in the S10.5 s/t format; for scaleS >= 0x200 the t
     * origin is pulled back a further 8 per unit of ((s32)y & 3). */
    yoff = -16;
    if (scaleS >= 0x200) {
        yoff -= ((s32) y & 3) * 8;
    }
    xoff = -16;

    if (w->pic != gSprs.lastPic) {
        switch (w->pic->siz) {
        case G_IM_SIZ_4b:
            gDPSetTextureLUT(dl++, G_TT_RGBA16);
            gDPLoadTLUT_pal16(dl++, 0, w->pic->palette);
            gDPLoadTextureTile_4b(dl++, w->pic->pixels, w->pic->fmt,
                                  w->pic->width, w->pic->height, 0, 0, w->pic->width - 1, w->pic->height - 1, 0,
                                  G_TX_CLAMP, G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            break;
        case G_IM_SIZ_8b:
            gDPSetTextureLUT(dl++, G_TT_RGBA16);
            gDPLoadTLUT_pal256(dl++, w->pic->palette);
            gDPLoadTextureTile(dl++, w->pic->pixels, w->pic->fmt, G_IM_SIZ_8b,
                               w->pic->width, w->pic->height, 0, 0, w->pic->width - 1, w->pic->height - 1, 0,
                               G_TX_CLAMP, G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            break;
        case G_IM_SIZ_16b:
            gDPSetTextureLUT(dl++, G_TT_NONE);
            gDPLoadTextureTile(dl++, w->pic->pixels, w->pic->fmt, G_IM_SIZ_16b,
                               w->pic->width, w->pic->height, 0, 0, w->pic->width - 1, w->pic->height - 1, 0,
                               G_TX_CLAMP, G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            break;
        case G_IM_SIZ_32b:
            gDPLoadTextureTile(dl++, w->pic->pixels, w->pic->fmt, G_IM_SIZ_32b,
                               w->pic->width, w->pic->height, 0, 0, w->pic->width - 1, w->pic->height - 1, 0,
                               G_TX_CLAMP, G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
            break;
        }
    }

    lrx = w->pic->width - 1;
    lrx *= 4096.0f;
    lrx /= scaleS;
    lrx += x;
    lry = w->pic->height - 1;
    lry *= 4096.0f;
    lry /= scaleT;
    lry += y;

    if (w->flags & SPR_FLAG_FLIP_X) {
        uls = w->pic->width * 32 - xoff - 32;
    } else {
        uls = xoff;
    }
    if (w->flags & SPR_FLAG_FLIP_Y) {
        ult = w->pic->height * 32 - yoff - 32;
    } else {
        ult = yoff;
    }

    gSPScisTextureRectangle(dl++, x, y, lrx, lry, G_TX_RENDERTILE, uls, ult, dsdx, dtdy);
    *dlp = dl;
}

/* Places every backdrop for the frame. A node with scroll set is a
 * cylindrical scroller: x from the bearing of the camera-to-target vector,
 * wrapped into one strip width, y from the camera pitch, clamped. A node with
 * a parent is placed relative to the parent and culled against the
 * 1280x960 screen box. visible is the flag backdropDrawAll tests. Matching:
 * notes/matching/screen.md. */
void backdropPlaceAll(void) {
    u8 mtx[0x40];
    f32 mtxF[16];
    Vec3f look;
    Vec3f ahead;
    Backdrop *n;
    Backdrop *par;
    s32 hw;
    s32 hh;
    f32 x;
    f32 y;
    f32 t;

    guMtxCatL(gGfxFrame + 0x4080, gGfxFrame, mtxF);
    guMtxL2F(mtx, mtxF);

    for (n = gBackdrops.sentinel.next; n != &gBackdrops.sentinel; n = n->next) {
        if (n->scroll != 0) {
            /* VSUB (include/game.h): every operand an address. All three
             * loads of the actor's position are absolute (lui/lwc1 %lo) in
             * the ROM, inside this loop, which has a call in it; the direct
             * members `gCamEye.pos.x/.y/.z` give 0/4/8 off one register
             * and a function a word longer. */
            VSUB(&look, &gCamera.lookAt.pos, &gCamEye.pos);
            vec3Normalize(&look);
            hw = (n->tex->width * n->scaleX) >> 9;
            hh = (n->tex->height * n->scaleY) >> 9;
            x = -(atan2Table(look.z, look.x) * n->scroll * hw) / 3.141592654;
            n->anchorX = x + hw * n->scroll;
            while (x < -(hw << 1)) {
                x = x + (hw << 1);
            }
            while (x > (hw << 1)) {
                x = x - (hw << 1);
            }
            ahead.x = 0.0f;
            ahead.z = 500.0f;
            vec3RotateY(&ahead, &ahead, gCamEye.rot.x);
            t = (ahead.x + n->unk66) / 2.0f + 136.0f;
            y = (t < (f32)(hh + D_801ED638)) ? t : (f32)(hh + D_801ED638);
        } else if (n->parent == NULL) {
            hw = (n->tex->width * n->scaleX) >> 9;
            hh = (n->tex->height * n->scaleY) >> 9;
            x = hw;
            y = hh;
        } else {
            par = n->parent;
            hw = (par->tex->width * par->scaleX) >> 9;
            hw = hw * par->scroll;
            x = par->anchorX + n->offsetX * 4.0f;
            if (x > hw) {
                x = x - hw * 2;
            }
            hw = (n->tex->width * n->scaleX) >> 9;
            if (x - hw > 1280.0f) {
                n->visible = 0;
                continue;
            }
            if (x + hw < 0.0f) {
                n->visible = 0;
                continue;
            }
            hh = (n->tex->height * n->scaleY) >> 9;
            y = par->y + n->offsetY * 4.0f;
            if (y - hh > 960.0f) {
                n->visible = 0;
                continue;
            }
            if (y + hh < 0.0f) {
                n->visible = 0;
                continue;
            }
        }
        n->visible = 1;
        n->x = (s32)x - hw;
        n->y = (s32)y - hh;
    }
}

/* Draws the fade actor over the frame with the fog switched off for the
 * duration. Matching (the flag through a pointer, the store in both arms):
 * notes/matching/screen.md. */
void screenFadeDraw(void) {
    u8 *flag;
    u8 saved;
    f32 t;

    flag = &D_801ED403;
    saved = *flag;
    *flag = 0;
    gfxInitState();
    D_801EC818 = 1;
    gfxSetupView();
    gfxLoadModelIdentity();
    gfxSetupViewOrigin();
    if (gVtxHead != NULL) {
        actorDraw(&gFadePlane);
        if (gViewFov >= 0x47) {
            t = 150.0f;
            if (gGameState[0].starFade < 0x97) {
                t = gGameState[0].starFade;
            }
            gFadeStar.pos.z = t;
        } else {
            gFadeStar.pos.z = gGameState[0].starFade;
        }
        actorDraw(&gFadeStar);
        gFadeStar.rot.z = gFadeStar.rot.z + 0.12;
        eulerToQuat(&gFadeStar.orient, &gFadeStar.rot.x);
    }
    D_801ED403 = saved;
}

void screenFadeOut(void) {
    fadeSetRgb(0, 0, 0);
    gGameState[0].fade = 0;
    gGameState[0].fadeTarget = 300;
    gGameState[0].starFade = 0;
    if (gGameState[0].mode == GAME_MODE_LEVEL || gGameState[0].mode == GAME_MODE_MENU) {
        gGameState[0].starFadeTarget = 600;
    } else {
        gGameState[0].starFadeTarget = 0;
    }
}

void screenFadeIn(void) {
    fadeSetRgb(0, 0, 0);
    gGameState[0].fade = 300;
    gGameState[0].fadeTarget = 0;
    gGameState[0].starFadeTarget = 0;
    if (gGameState[0].mode == GAME_MODE_LEVEL || gGameState[0].mode == GAME_MODE_MENU || gGameState[0].mode == GAME_MODE_END_OF_WORLD || gGameState[0].mode == GAME_MODE_END_OF_LEVEL) {
        gGameState[0].starFade = 600;
    } else {
        gGameState[0].starFade = 0;
    }
}

s32 screenFadeIsOut(void) {
    if (gGameState[0].fade >= 0x114 && gGameState[0].fadeTarget >= 0x114) {
        return 1;
    }
    return 0;
}

static s32 screenFadeIsIn(void) {
    return *(s32 *)&gGameState[0].fade == 0;
}

/* Sets the fade colour and level and GameState.unk10. The parameters are
 * s16 by their callers' evidence (notes/matching/screen.md). */
void screenFadeSet(s16 r, s16 g, s16 b, s16 fade, s16 arg4) {
    fadeSetRgb(r, g, b);
    gGameState[0].fade = fade;
    gGameState[0].unk10 = arg4;
}

/* The HUD: the pause/inventory screen when gShowPadSprites is set, otherwise
 * the eased counters and their text, the lives row, the boss health bar on
 * boss levels, and the gauge the other modes draw with fill rectangles.
 * Matching: notes/matching/screen.md. */
static void hudDrawStatus(void) {
#ifdef GLOVER_PORT
    const f32 edge = portGfxEdgeOffset();
#endif
    s16 jitter[4];
    Gfx *gfx;
    ScreenSpr *o;
    Meter *m;
    s32 i;
    s32 j;
    s32 k;
    s32 t;
    s32 x;
    s32 y;
    s32 h;
    s32 xx;
    s32 d;
    s32 yy;     /* y - d of the current tip pixel, one per draw site */
    u32 xs;     /* the bar's left-edge field, (x & 0x3FF) << 14 */
    u8 r;
    u8 g;
    u8 b;

    if (gModeFrames <= 0) {
        return;
    }
    textSetFont(TEXT_FONT_BIG);

    if (gShowPadSprites != 0) {
        /* Inventory screen: ease the cursor toward the selected cell, snapping
         * when it is within a pixel, then draw the eleven panels and grey out
         * the entries whose pickup has not been found yet. */
        screenSprDraw(&gPadSprites[0]);
        if (gPads[gPadPort].stickX == 0 &&
            abs((s32)(gPadSprites[9].x - gPadSprites[0].x - (f32)sPadStickX)) < 2) {
            gPadSprites[9].x = gPadSprites[0].x + (f32)sPadStickX;
        } else {
            gPadSprites[9].x = gPadSprites[9].x +
                (gPadSprites[0].x + (f32)sPadStickX +
                 (f32)gPads[gPadPort].stickX / sPadStickDiv - gPadSprites[9].x) / 2.0;
        }
        if (gPads[gPadPort].stickY == 0 &&
            abs((s32)(gPadSprites[9].y - gPadSprites[0].y - (f32)sPadStickY)) < 2) {
            gPadSprites[9].y = gPadSprites[0].y + (f32)sPadStickY;
        } else {
            gPadSprites[9].y = gPadSprites[9].y +
                (gPadSprites[0].y + (f32)sPadStickY -
                 (f32)gPads[gPadPort].stickY / sPadStickDiv - gPadSprites[9].y) / 2.0;
        }
        for (i = 0; i < 11; i++) {
            screenSprDraw(&gPadSprites[i]);
        }

        /* Each tint is written out rather than shared through a helper: with a
         * single `u8 c` holding the result, jump.c collapses the inner test
         * into a branchless xori/negu/ori the ROM does not have. */
        if (gPads[gPadPort].down[PAD_A] == 0 && sPadButtonLitFrames < gPads[gPadPort].sincePressed[PAD_A]) {
            gPadSprites[2].r = gPadSprites[2].g = gPadSprites[2].b = 0x64;
        } else {
            gPadSprites[2].r = gPadSprites[2].g = gPadSprites[2].b = 0xFF;
        }
        if (gPads[gPadPort].down[PAD_B] == 0 && sPadButtonLitFrames < gPads[gPadPort].sincePressed[PAD_B]) {
            gPadSprites[3].r = gPadSprites[3].g = gPadSprites[3].b = 0x64;
        } else {
            gPadSprites[3].r = gPadSprites[3].g = gPadSprites[3].b = 0xFF;
        }
        if (gPads[gPadPort].down[PAD_Z] == 0 && sPadButtonLitFrames < gPads[gPadPort].sincePressed[PAD_Z]) {
            gPadSprites[4].r = gPadSprites[4].g = gPadSprites[4].b = 0x64;
        } else {
            gPadSprites[4].r = gPadSprites[4].g = gPadSprites[4].b = 0xFF;
        }
        if (gPads[gPadPort].down[PAD_CUP] == 0 && sPadButtonLitFrames < gPads[gPadPort].sincePressed[PAD_CUP]) {
            gPadSprites[5].r = gPadSprites[5].g = gPadSprites[5].b = 0x64;
        } else {
            gPadSprites[5].r = gPadSprites[5].g = gPadSprites[5].b = 0xFF;
        }
        if (gPads[gPadPort].down[PAD_CDOWN] == 0 && sPadButtonLitFrames < gPads[gPadPort].sincePressed[PAD_CDOWN]) {
            gPadSprites[6].r = gPadSprites[6].g = gPadSprites[6].b = 0x64;
        } else {
            gPadSprites[6].r = gPadSprites[6].g = gPadSprites[6].b = 0xFF;
        }
        if (gPads[gPadPort].down[PAD_CLEFT] == 0 && sPadButtonLitFrames < gPads[gPadPort].sincePressed[PAD_CLEFT]) {
            gPadSprites[7].r = gPadSprites[7].g = gPadSprites[7].b = 0x64;
        } else {
            gPadSprites[7].r = gPadSprites[7].g = gPadSprites[7].b = 0xFF;
        }
        if (gPads[gPadPort].down[PAD_CRIGHT] == 0 && sPadButtonLitFrames < gPads[gPadPort].sincePressed[PAD_CRIGHT]) {
            gPadSprites[8].r = gPadSprites[8].g = gPadSprites[8].b = 0x64;
        } else {
            gPadSprites[8].r = gPadSprites[8].g = gPadSprites[8].b = 0xFF;
        }
        if (gPads[gPadPort].down[PAD_R] == 0 && sPadButtonLitFrames < gPads[gPadPort].sincePressed[PAD_R]) {
            gPadSprites[10].r = gPadSprites[10].g = gPadSprites[10].b = 0x64;
        } else {
            gPadSprites[10].r = gPadSprites[10].g = gPadSprites[10].b = 0xFF;
        }
        return;
    }

    /* Every readout halves the distance to its target, and the second pair
     * doubles as the alpha of the entry's queued text. */
    for (i = 0; i < 9; i++) {
        m = &gHudMeters[i];
        if (m->target != m->value) {
            m->value = m->value + (m->target - m->value) / 2;
        }
        if (m->alphaTarget != m->alpha) {
            m->alpha = m->alpha + (m->alphaTarget - m->alpha) / 2;
        }
        if (m->text != NULL) {
            m->text->a = m->alpha;
        }
    }

    sprintf(gHudMeters[1].text->text, "%8d", gPlayerStats[PSTAT_SCORE]);

    /* Three lives pips, filled or empty, drawn from the same two templates. */
    for (i = 0; i < 3; i++) {
        o = (i < gPlayerStats[PSTAT_HEALTH]) ? &gHudHealthFull : &gHudHealthEmpty;
        o->scaleX = o->scaleY = gHudMeters[2].value;
        o->a = gHudMeters[2].alpha;
        o->x = (f32)(i * 0x10 + 0x20);
#ifdef GLOVER_PORT
        /* The slot persists across health changes; the shared sprite does not
         * identify which of the three hearts we are interpolating. */
        static const u8 heartSlots[3] = {0};
        screenSprDrawKeyed(o, &heartSlots[i], -edge);
#else
        screenSprDraw(o);
#endif
    }

    gHudLivesSpr.y = 210.0f;
    gHudLivesSpr.scaleX = gHudLivesSpr.scaleY = gHudMeters[3].value;
    gHudLivesSpr.a = gHudMeters[3].alpha;
    gHudLivesSpr.x = 280.0f;
#ifdef GLOVER_PORT
    screenSprDrawKeyed(&gHudLivesSpr, &gHudLivesSpr, edge);
#else
    screenSprDraw(&gHudLivesSpr);
#endif

    for (i = 0; i < 4; i++) {
        gHudMeters[3].text->text[i] = 0;
    }
    /* The lives count, clamped at zero, then a '*' appended by hand.
     *
     * The clamp is a plain conditional. The ROM's branchless nor/sra/and is
     * what cc1 itself makes of `x < 0 ? 0 : x`; writing the mask out by hand
     * (`x & (~x >> 31)`) yields the same three ALU ops but in a different RTL
     * order, and sched1 then emits the fmt ($a1) setup after the text-pointer
     * load instead of first: 1080/1085 against 1085/1085 for this spelling.
     * `x > 0 ? x : 0` and `x >= 0 ? x : 0` also match; `x <= 0 ? 0 : x`
     * does not (1079).
     *
     * strlen must be the compiler BUILTIN (see its prototype above the
     * function). The ROM loads each store's base pointer (lui/lw 0x4E1C into
     * $s0) BEFORE the jal and carries it across the call in a callee-saved
     * register, while the call's own argument is re-read through the hoisted
     * slot address in $s1. That order exists only if the call is not
     * pre-expanded: expand_expr's MODIFY_EXPR case runs preexpand_calls() over
     * the statement, which hoists an ordinary CALL_EXPR in front of the
     * lvalue's base, but explicitly skips DECL_BUILT_IN callees. With the
     * builtin, expand_assignment expands the ARRAY_REF base first and the
     * strlen second (still an out-of-line library call -- MIPS has no
     * strlensi pattern, and the argument is not a constant string). With
     * text.c's builtin-conflicting `s32 strlen(u8 *)`, or with a
     * plain func_801D20F8 extern, the base is fetched after the jal into $v1
     * and the function drops to 1072/1068. */
    sprintf(gHudMeters[3].text->text, "%2d", gPlayerStats[PSTAT_LIVES] < 0 ? 0 : gPlayerStats[PSTAT_LIVES]);
    gHudMeters[3].text->text[strlen(gHudMeters[3].text->text)] = '*';
    gHudMeters[3].text->text[strlen(gHudMeters[3].text->text) + 1] = 0;

    if (gGameState[0].level == LEVEL_ATLANTIS_BOSS || gGameState[0].level == LEVEL_CARNIVAL_BOSS || gGameState[0].level == LEVEL_PIRATES_BOSS ||
        gGameState[0].level == LEVEL_SPACE_BOSS_2 || gGameState[0].level == LEVEL_PREHIST_BOSS) {
        /* Boss levels: one panel per full boss-bar segment, then the partly
         * drained segment, forced white while the boss flashes.
         *
         * Two measured choices (ablations against the 1085/1085 text):
         * D_802997BC is declared and read as element [0] of an array of Boss
         * pointers -- as a scalar `Boss *` the function drops to 1064 -- and
         * the alpha (unk23) is stored before the x position (unk0C), which is
         * the ROM's store order; swapping the two statements gives 1073. */
        for (i = 0; i < D_802997BC[0]->segments; i++) {
            gHudBossBars[i].x = (f32)(i * 0x20 + 0x2C);
#ifdef GLOVER_PORT
            screenSprDrawKeyed(&gHudBossBars[i], &gHudBossBars[i], -edge);
#else
            screenSprDraw(&gHudBossBars[i]);
#endif
        }
        if (D_802997BC[0]->segmentFill == 0) {
            return;
        }
        gHudBossBars[i].scaleY = gHudBossBars[i].scaleX = ((0x14 - D_802997BC[0]->segmentFill) << 7) + 0x400;
        gHudBossBars[i].a = D_802997BC[0]->segmentFill * 255 / 20;
        gHudBossBars[i].x = (f32)(i * 0x20 + 0x40);
        if (D_802997BC[0]->segmentFill >= 0x14) {
            r = gHudBossBars[i].r;
            g = gHudBossBars[i].g;
            b = gHudBossBars[i].b;
            gHudBossBars[i].r = 0xFF;
            gHudBossBars[i].g = 0xFF;
            gHudBossBars[i].b = 0xFF;
        }
#ifdef GLOVER_PORT
        screenSprDrawKeyed(&gHudBossBars[i], &gHudBossBars[i], -edge);
#else
        screenSprDraw(&gHudBossBars[i]);
#endif
        if (D_802997BC[0]->segmentFill < 0x14) {
            return;
        }
        gHudBossBars[i].r = r;
        gHudBossBars[i].g = g;
        gHudBossBars[i].b = b;
        return;
    }

    if (gGaribTotal != 0) {
        gHudGaribSpr.a = gHudMeters[0].alpha;
        gHudGaribSpr.scaleX = gHudGaribSpr.scaleY = gHudMeters[0].value;
#ifdef GLOVER_PORT
        screenSprDrawKeyed(&gHudGaribSpr, &gHudGaribSpr, -edge);
#else
        screenSprDraw(&gHudGaribSpr);
#endif
        if (gPlayerStats[PSTAT_GARIBS] >= gGaribTotal && gGaribTotal > 0) {
            /* All collected: pulse the label. The 2147483648.0f in the pool is
             * gcc's float-to-unsigned bias for the u8 store, not a constant the
             * author wrote. */
            gHudMeters[0].text->b = 0x80;
            /* Both colour chains are written r = g = value: the ROM stores g
             * first, then r. The reversed chain costs a row at each of the
             * two sites (1083 / 1084). */
            gHudMeters[0].text->r = gHudMeters[0].text->g =
                sineWave(3.0f, (f32)gModeFrames, 0) * 64.0f + 127.0f + 64.0f;
        } else {
            gHudMeters[0].text->b = 0;
            gHudMeters[0].text->r = gHudMeters[0].text->g = 0xFF;
        }
        sprintf(gHudMeters[0].text->text, "%d/%d", gPlayerStats[PSTAT_GARIBS], gGaribTotal);
    }

    gDPPipeSync(gDisplayListHead++);
    gDPSetRenderMode(gDisplayListHead++, G_RM_OPA_SURF, G_RM_OPA_SURF2);
    gDPPipeSync(gDisplayListHead++);
    gDPSetCycleType(gDisplayListHead++, G_CYC_FILL);

    /* Up to five bars in a two-column grid, each with a wobbling tip made of
     * one-pixel rectangles. The skip test is spelled positively -- three ors
     * around the body rather than a negated `continue` guard -- because fold
     * merges the first two terms into the ROM's single bitwise test. */
    for (i = 0, j = 0; i < 15; i++) {
        if (gPlayerStats[PSTAT_POWERUP(i)] < 3) {
            continue;
        }
        if (gBallState.unk160 == 0 || i < POWERUP_BOWLING || i >= POWERUP_BOOMER) {
            gDPSetFillColor(gDisplayListHead++,
                            (GPACK_RGBA5551(gBulletPalette[i + 1].r, gBulletPalette[i + 1].g,
                                            gBulletPalette[i + 1].b, 1) << 16) |
                            GPACK_RGBA5551(gBulletPalette[i + 1].r, gBulletPalette[i + 1].g,
                                           gBulletPalette[i + 1].b, 1));
#ifdef GLOVER_PORT
            /* The fill colour is packed RGBA5551 and expanded back to 8 bits
             * by the video interface on hardware. */
            r = gBulletPalette[i + 1].r;
            g = gBulletPalette[i + 1].g;
            b = gBulletPalette[i + 1].b;
            r = (u8)((r & 0xF8) | (r >> 5));
            g = (u8)((g & 0xF8) | (g >> 5));
            b = (u8)((b & 0xF8) | (b >> 5));
#endif
            if (gPlayerStats[PSTAT_POWERUP(i)] < 10) {
                t = (gPlayerStats[PSTAT_POWERUP(i)] - 10) * 3;
                jitter[j] = ((j & 1) != 0) ? -t : t;
            } else {
                jitter[j] = 0;
            }
            x = (j % 2) * 260 + sHudBarLeft + jitter[j];
#ifdef GLOVER_PORT
            const f32 barOffset = (j & 1) ? edge : -edge;
#endif
            y = (j / 2) * sHudBarStepY + sHudBarTop;
            /* The bar's rectangle is emitted by hand rather than through
             * gDPFillRectangle because its height depends on the clamp:
             * w0 is stored first, then h is computed and clamped, then w1.
             * xs (the left-edge field) must be its own statement above the
             * clamp -- folding it into the w1 expression gives 1074. */
            gfx = gDisplayListHead++;
            gfx->w0 = (G_FILLRECT << 24) | (((x + 8) & 0x3FF) << 14) | ((y & 0x3FF) << 2);
            h = gPlayerStats[PSTAT_POWERUP(i)] / 18;
            xs = (x & 0x3FF) << 14;
            if (h > 0x38) {
                h = 0x38;
            }
            gfx->w1 = xs | (((y - h) & 0x3FF) << 2);
#ifdef GLOVER_PORT
            if (portGfxReady()) {
                /* RDP fill rectangles include both endpoints: x..x+8,
                 * y-h..y. */
                portGfxFillRect(x + barOffset, (f32)(y - h), 9.0f, (f32)(h + 1),
                                r, g, b, 255, 0);
            }
#endif
            if (gPlayerStats[PSTAT_POWERUP(i)] >= 10) {
                for (k = 0; k < sHudBarSparks; k++) {
                    if (k < sHudBarSparks / 2) {
                        xx = x + randInt(8) + jitter[j];
                        h = gPlayerStats[PSTAT_POWERUP(i)] / 18;
                        if (h > 0x38) {
                            h = 0x38;
                        }
                        d = h + 1;
                        /* Every tip site takes y - d once into yy and uses
                         * it for both corners; spelling y - d inline at each
                         * operand gives 1059. */
                        yy = y - d;
                        gDPFillRectangle(gDisplayListHead++, xx, yy, xx + 1, yy + 1);
#ifdef GLOVER_PORT
                        if (portGfxReady()) {
                            portGfxFillRect(xx + barOffset, (f32)yy, 2.0f, 2.0f,
                                            r, g, b, 255, 0);
                        }
#endif
                    } else {
                        xx = x + randInt(8) + jitter[j];
                        if (randInt(2) == 1) {
                            h = gPlayerStats[PSTAT_POWERUP(i)] / 18;
                            if (h > 0x38) {
                                h = 0x38;
                            }
                            d = h + 3;
                            yy = y - d;
                            gDPFillRectangle(gDisplayListHead++, xx, yy, xx, yy);
#ifdef GLOVER_PORT
                            if (portGfxReady()) {
                                portGfxFillRect(xx + barOffset, (f32)yy, 1.0f, 1.0f,
                                                r, g, b, 255, 0);
                            }
#endif
                        } else {
                            h = gPlayerStats[PSTAT_POWERUP(i)] / 18;
                            if (h > 0x38) {
                                h = 0x38;
                            }
                            d = h + 2;
                            yy = y - d;
                            gDPFillRectangle(gDisplayListHead++, xx, yy, xx + 1, yy + 1);
#ifdef GLOVER_PORT
                            if (portGfxReady()) {
                                portGfxFillRect(xx + barOffset, (f32)yy, 2.0f, 2.0f,
                                                r, g, b, 255, 0);
                            }
#endif
                        }
                    }
                }
            }
            gDPPipeSync(gDisplayListHead++);
            j++;
            if (j == 5) {
                break;
            }
        }
    }

    gDPPipeSync(gDisplayListHead++);
    gSPDisplayList(gDisplayListHead++, sDlScreenSprGeom);
    gSPDisplayList(gDisplayListHead++, sDlScreenSprMode);

    /* Second pass over the same bars, placing the sprite that caps each one. */
    for (i = 0, j = 0; i < 15; i++) {
        if (gPlayerStats[PSTAT_POWERUP(i)] < 3) {
            continue;
        }
        if (gBallState.unk160 == 0 || i < POWERUP_BOWLING || i >= POWERUP_BOOMER) {
            /* Same left-to-right shape as the first pass's
             * `(j % 2) * 260 + sHudBarLeft + jitter[j]`, with the constant in
             * the middle. The ROM adds 0x22 to the lh'd jitter[j] ($a1) and then
             * adds the column product to that; the grouping
             * `(j % 2) * 260 + (jitter[j] + 0x22)` lets fold reassociate 0x22
             * onto the product (addiu on $v0, 1079), and a separate temporary
             * for jitter[j] + 0x22 perturbs allocation across the loop (1074). */
            gHudTubeSprs[j].x = (f32)((j % 2) * 260 + 0x22 + jitter[j]);
#ifdef GLOVER_PORT
            screenSprDrawKeyed(&gHudTubeSprs[j], &gHudTubeSprs[j], (j & 1) ? edge : -edge);
#else
            screenSprDraw(&gHudTubeSprs[j]);
#endif
            j++;
            if (j == 5) {
                break;
            }
        }
    }
}

/* Loads the six texture banks. The six filenames are this function's own
 * literals, in the run between hudDrawStatus's and debrisBurst's. */
void debrisInit(void) {
    ScreenDebris *p;
    s32 i;

    for (i = 0; i < 0x28; i++) {
        p = &gDebris[i];
        gDebris[i].inUse = 0;
        gDebris[i].life = 0;
        p->scaleX = p->scaleY = 0x400;
        p->x = 0;
        p->y = 0;
        p->depth = 1;
        p->a = 0xFF;
        p->next = 0;
    }

    texFind(&gDebrisSparkPic, crcString("sspark1.bmp"), 0);
    texFind(&gDebrisLivesPic, crcString("numlives01.bmp"), 0);
    texFind(&gDebrisRainPic, crcString("raindrop.bmp"), 0);
    texFind(&gDebrisSnowPic, crcString("ai_snow.bmp"), 0);
    texFind(&gDebrisYesPic, crcString("yes.bmp"), 0);
    texFind(&gDebrisNoPic, crcString("no.bmp"), 0);
}

/* Spreads `count` debris sprites evenly around a circle, one debrisSpawn
 * each; only v.x and v.z are read. Matching: notes/matching/screen.md. */
void debrisBurst(s32 x, s32 y, s32 count, s32 kind) {
    Vec3f v;
    s32 i;
    f32 step;
    f32 ang;

    step = 6.28 / count;
    ang = randInt(6);
    ang = ang / 3.0f;
    for (i = 0; i < count; i++) {
        v.z = 3.0f;
        v.x = 0.0f;
        vec3RotateY(&v, &v, ang);
        if (kind == DEBRIS_SPARK) {
            v.z = v.z + 1.2;
        }
        debrisSpawn(x, y, v.x, v.z, kind, 0);
        ang = ang + step;
    }
}

/* Takes a free debris slot (with `force`, slot `kind` when all are busy),
 * sets it up for its kind and links it into the screen sprites. Matching
 * (the flag OR): notes/matching/screen.md. */
ScreenDebris *debrisSpawn(s32 x, s32 y, f32 velX, f32 velY, s32 kind, s32 force) {
    ScreenDebris *p;
    s32 i;

    for (i = 0; i < 40; i++) {
        if (gDebris[i].inUse == 0) {
            break;
        }
    }
    if (i == 39) {
        if (force == 0) {
            return NULL;
        }
        i = kind;
    }
    p = &gDebris[i];
    p->scaleX = p->scaleY = 0x400;
    if (kind == DEBRIS_SPARK || kind == DEBRIS_SPARK_DRIFT) {
        p->scale = 0x400;
        p->scaleTarget = 0x2000;
        p->alpha = 0xFF;
        p->fadeDelay = 0xF;
        p->life = 0x14;
        p->alphaTarget = 0;
        p->flags = DEBRIS_DRAG | DEBRIS_PULSE;
        if (kind == DEBRIS_SPARK) { p->flags |= DEBRIS_GRAVITY; } else { p->flags |= DEBRIS_DRAG_Y; }
        p->pic = gDebrisSparkPic;
    } else if (kind == DEBRIS_LIVES) {
        p->fadeDelay = 0xF;
        p->flags = DEBRIS_DRAG | DEBRIS_GRAVITY | DEBRIS_PULSE;
        p->scale = 0x400;
        p->scaleTarget = 0xBB8;
        p->alpha = 0xFF;
        p->alphaTarget = 0;
        p->life = 0x3C;
        p->pic = gDebrisLivesPic;
    } else if (kind == DEBRIS_RAIN) {
        p->fadeDelay = 0xF;
        p->flags = 0;
        p->scale = 0x400;
        p->scaleTarget = 0x400;
        p->alpha = 0x64;
        p->alphaTarget = 0x64;
        p->life = 0x3C;
        p->pic = gDebrisRainPic;
    } else if (kind == DEBRIS_SNOW) {
        p->fadeDelay = 0xF;
        p->flags = 0;
        p->scale = 0x400;
        p->scaleTarget = 0x400;
        p->alpha = 0x64;
        p->alphaTarget = 0x64;
        p->life = 0x3C;
        p->pic = gDebrisSnowPic;
    } else if (kind == DEBRIS_YES || kind == DEBRIS_NO) {
        p->fadeDelay = 0;
        p->flags = DEBRIS_KEEP;
        p->scale = 0x400;
        p->scaleTarget = 0x400;
        p->alpha = 0xFF;
        p->alphaTarget = 0xFF;
        p->life = 2;
        p->pic = gDebrisYesPic;
        if (kind == DEBRIS_NO) {
            p->pic = gDebrisNoPic;
        }
    } else {
        debugCrash("SCREEN DEBRIS");
    }
    screenSprBuild((ScreenSpr *)p);
    p->inUse = 1;
    p->x = x;
    p->y = y;
    p->depth = 0;
    p->velX = velX;
    p->velY = velY;
    p->age = 0;
    p->phase = randInt(50);
    screenSprLink((ScreenSpr *)p);
#ifdef GLOVER_PORT
    ((ScreenSpr *)p)->belowText = 0;
#else
    p->unk6C = 0;
#endif
    return p;
}

void debrisUpdateAll(void) {
    s32 i;

    for (i = 0; i < 40; i++) {
        if (gDebris[i].inUse != 0) {
            debrisUpdate(&gDebris[i]);
        }
    }
}

extern f32  sinf(f32 a);

void debrisUpdate(ScreenDebris *p) {
    Vec3f v;
    f32 ang;
    f32 base;
    s32 m;
    f32 t;
    s32 n;

    if (p->pic == gDebrisSnowPic || p->pic == gDebrisRainPic) {
        v.x = 1.0f;
        v.z = 0.0f;
        vec3RotateY(&v, &v, gCamEye.rot.y);
        p->x = p->x - (v.x * gCamEye.vel.x + v.z * gCamEye.vel.z) * (f32)p->scale * (f32)p->scale / sDebrisDriftMove;
        p->x = p->x + angleDiff(gCamera.prevYaw, gCamEye.rot.y) * (f32)p->scale * (f32)p->scale / sDebrisDriftTurn;
        if (p->x > 360.0f) {
            p->x = p->x - 400.0f;
        } else if (p->x < -40.0f) {
            p->x = p->x + 400.0f;
        }
        if (p->pic == gDebrisSnowPic) {
            p->velX = sineWave(10.0f, (f32)p->life, 0) * (f32)p->scale / 256.0;
            vec3RotateY(&v, &v, 1.5707964f);
            t = v.x * gCamEye.vel.x + v.z * gCamEye.vel.z;
            p->scale = p->scaleTarget = (f32)p->scaleTarget + t * sSnowScaleRate;
            if ((f32)p->scaleTarget > sSnowScaleMax || p->scaleTarget < 100) {
                p->scale = p->scaleTarget = sSnowScaleMax;
            }
            n = gWeather.alphaSmall >> 1;
            p->alpha = p->alphaTarget = (f32)n + (f32)((255 - n) * p->scale) / sSnowScaleMax;
            p->velY = gWeather.velY * 0.25 + (f32)(gWeather.velY * p->scale) / sSnowScaleMax;
        }
    }

    if (p->scale < p->scaleTarget) {
        s32 d = (p->scaleTarget - p->scale) / 2;
        if (d > 100) {
            d = 100;
        }
        p->scale = p->scale + d;
    } else {
        s32 d = (p->scale - p->scaleTarget) / 2;
        s32 v;
        if (d < -100) {
            v = p->scale + 100;
        } else {
            v = p->scale - d;
        }
        p->scale = v;
    }

    if (p->fadeDelay != 0) {
        p->fadeDelay = p->fadeDelay - 1;
    } else if (p->life & 1) {
        if (p->alpha < p->alphaTarget) {
            s32 d = (p->alphaTarget - p->alpha) / 2;
            if (d > 1) {
                d = 1;
            }
            p->alpha = p->alpha + d;
        } else {
            s32 d = (p->alpha - p->alphaTarget) / 2;
            s32 v;
            if (d < -1) {
                v = p->alpha + 1;
            } else {
                v = p->alpha - d;
            }
            p->alpha = v;
        }
    }

    p->a = p->alpha;
    p->scaleX = p->scaleY = p->scale;
    if (!(p->flags & DEBRIS_KEEP)) {
        p->life = p->life - 1;
    }

    if (p->life == 0 ||
        ((p->pic == gDebrisRainPic || p->pic == gDebrisSnowPic) && p->y > 240.0f)) {
        p->inUse = 0;
        p->age = 0;
        screenSprUnlink((ScreenSpr *)p);
    }

    p->x = p->x + p->velX;
    p->y = p->y - p->velY;
    if (p->flags & DEBRIS_DRAG) {
        p->velX = p->velX * 0.9;
        if (p->velY > 0.0f || (p->flags & DEBRIS_DRAG_Y)) {
            p->velY = p->velY * 0.9;
        }
    }
    if (p->flags & DEBRIS_GRAVITY) {
        p->velY = p->velY - 0.5;
    }
    if (p->flags & DEBRIS_PULSE) {
        t = (f32)p->phase;
        ang = t / 2.0f;
        base = (f32)p->scaleX;
        if (sinf(ang) > 0.0f) {
            m = (s32)(base * sinf(ang));
        } else {
            m = (s32)(base * -sinf(ang));
        }
        p->scaleX = m + 1;
    }
    p->age = p->age + 1;
    p->phase = p->phase + 1;
}

void debrisFree(void) {
#ifdef GLOVER_PORT
    s32 i;

    for (i = 0; i < 40; i++) {
        ScreenSpr *s = (ScreenSpr *)&gDebris[i];
        jfree(&s->sprite.bitmap);
        jfree(&s->tiles);
    }
#else
    s32 i;
    u8 *base;
    u8 *p;
    u8 *q;

    i = 0;
    base = D_8028DCF8;
    q = base - 4;
    p = base;
    while (i < 40) {
        jfree(p + 0x34);
        jfree(q);
        q += 0x90;
        p += 0x90;
        i++;
    }
#endif
}

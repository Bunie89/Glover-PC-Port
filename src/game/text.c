/*
 * The text printer. Two fonts (TEXT_FONT_BIG "bigfinal.bmp", capitals, and
 * TEXT_FONT_HELP "helpfnt3.bmp"), each a character map in glyph order and a
 * Bitmap per glyph. textPrint queues a TextEntry in gTextQueue;
 * graphicsThread's textQueueDraw lays each new entry out into the SDK sprite
 * gTextSprite and draws it once, and gameLoop's textQueueReap frees the drawn
 * ones.
 *
 * Entry points: textLoadFonts, textSetFont, textPrint, textWidth,
 * textQueueInit/Draw/Reap/Clear/Remove, textEncodeLarge.
 * Compiled -O0. Matching notes: notes/matching/text.md.
 */
/* The "$Revision" pair every source file emits; it must precede all rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "PR/sp.h"
#include "actor.h"
#include "anim.h"
#include "crc.h"
#include "draw.h"
#include "game.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "nmetype.h"
#include "objbank.h"
#include "platform.h"
#include "records.h"
#include "screen.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"
#include "PR/gbi.h"
#ifdef GLOVER_PORT
#include "port_gfx.h"
#include "collect.h"
#endif

/* A font: its character map, the SDK Bitmap of each glyph (width at +0,
 * texels at buf), the texture's base (unk08) and record (unkC), and the
 * letter spacing. */
typedef struct FontInfo {
    u8 *chars;            /* 0x00 */
    Bitmap *glyphs;       /* 0x04 */
#ifdef GLOVER_PORT
    u8 *unk08;            /* 0x08: native pointer to the texture's base */
#else
    s32 unk08;            /* 0x08: the texture's unk1C, its base */
#endif
    Texture *unkC;            /* 0x0C: the texture record */
    union {                              /* 0x10 */
        s32 spacing;                     /*   read as a whole word */
        struct { u16 hi; u16 unk12; } h; /*   big-endian: unk12 at 0x12 */
    } u10;
} FontInfo;
/* The text is drawn as one sprite of the N64 SDK's sprite library
 * (<PR/sp.h>, through include/screen.h), gTextSprite, whose bitmap array
 * textLayout fills with the font's glyphs.
 *
 * The glyph tables are that library's Bitmap arrays too: each font's glyph
 * pointer is one (sFontBigGlyphs, sFontHelpGlyphs), whose buf textLoadFonts relocates
 * glyph by glyph. They were GlyphEntry views based at +8 (D_801ECAAC,
 * D_801ECE0C) until the data was defined; the code is byte-identical as
 * Bitmap members. */
extern FontInfo *gTextFont;

extern Gfx *gDisplayListHead;

extern Texture *gFontHelpPic;

#ifdef GLOVER_PORT
/* Splat labels at gScreenSprDl1/0 + 0xC0 bytes; the port keeps the same
 * command offset with 16-byte Gfx records and the same command-count budget
 * in textEmit's byte-based bound below. */
#define D_80284F58 ((u8 *)gScreenSprDl1 + (0xC0 / 8) * sizeof(Gfx))
#define D_80289458 ((u8 *)gScreenSprDl0 + (0xC0 / 8) * sizeof(Gfx))
#define TEXT_EMIT_BOUND_BYTES(v) ((v) * (s32)(sizeof(Gfx) / 8))
#else
extern u8  D_80284F58[];
extern u8  D_80289458[];
#define TEXT_EMIT_BOUND_BYTES(v) (v)
#endif
static void textLayout(Sprite *ctx, u8 *text, FontInfo *info, s32 a, s32 b);
extern TextEntry *gTextLastEntry;
static void textEmit(Gfx **gfxp, u8 *text, FontInfo *info);

/* Forward declarations for functions defined later in this file. Without these,
 * a call creates an implicit int-returning declaration that then conflicts with
 * the real definition -- and cc1 2.7.2.3 segfaults on that rather than
 * reporting it cleanly.
 */
static void textReset(Gfx **dlp);
static void textSetGrid(s32 cols, s32 rows);
static void textSetPos(s32 x, s32 y);
static void textFinish(Gfx **dlp);
static void textSetColor(u8 r, u8 g, u8 b, u8 a);
static void textSetScale(f64 sx, f64 sy);
static void textSetTransparent(s32 on);
static u8 *textFindChar(u8 *str, u8 c);

/* Declared here rather than from <string.h>, and deliberately without
 * const/size_t: at -O2 this cc1 expands a standard-prototype memcpy()/
 * strlen() inline (lwl/lwr + swl/swr for a constant size), and the ROM
 * calls libc/string.c's out-of-line copy at 0x801D211C instead. A
 * prototype that conflicts with the builtin is what keeps the call. */
extern s32 strlen(u8 *arg0);
extern void *gTextQueue;
extern void *gTextQueueTail;
extern s32 gTextQueueCount;

static Texture *sFontBigPic = NULL;
static s16 sTextQueueBusy = 0;
/* The two fonts' character maps, in glyph order. */
static u8 sFontBigChars[] = " /!*-,.0123456789:'?ABCDEFGHIJKLMNOPQRSTUVWXYZ\x80\x81\x82\xe9\xea\xc4\xd6\xdc";
static u8 sFontHelpChars[] = " !'*+,-.0123456789:;ABCDEFGHIJKLMNOPQRSTUVWXYZ\xc4\xb5\xb5\xdc\xd6%\xe9\xb5\xb5\xb5\xb5\xb5\xb5\xb5\xb5\xea\xb5\xb5\xb5\xb5\xa3\xa4\xa5\xa6\xb5\xb5\xb5\xb5\xa8\xa9?/\xaa\xab\xac\xad";
/* Each glyph's texel offset within its font's texture. */
static u16 sFontBigTexOffsets[54] = {
    0x0000, 0x0000, 0x0000, 0x0000, 0x0A80, 0x0A80, 0x0A80, 0x1500,
    0x1500, 0x1500, 0x1F80, 0x1F80, 0x1F80, 0x2A00, 0x2A00, 0x2A00,
    0x3480, 0x3480, 0x3480, 0x3480, 0x3F00, 0x3F00, 0x3F00, 0x4980,
    0x4980, 0x4980, 0x5400, 0x5400, 0x5400, 0x5E80, 0x5E80, 0x5E80,
    0x6900, 0x6900, 0x6900, 0x7380, 0x7380, 0x7380, 0x7E00, 0x7E00,
    0x7E00, 0x8880, 0x8880, 0x8880, 0x9300, 0x9300, 0x9300, 0x9D80,
    0x9D80, 0xA800, 0xA800, 0xB380, 0xB380, 0xB380,
};
static u16 sFontHelpTexOffsets[82] = {
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0800, 0x0800,
    0x0800, 0x0800, 0x0800, 0x1000, 0x1000, 0x1000, 0x1000, 0x1000,
    0x1800, 0x1800, 0x1800, 0x1800, 0x1800, 0x2000, 0x2000, 0x2000,
    0x2000, 0x2000, 0x2800, 0x2800, 0x2800, 0x2800, 0x2800, 0x3100,
    0x3100, 0x3100, 0x3100, 0x3100, 0x3980, 0x3980, 0x3980, 0x3980,
    0x3980, 0x4200, 0x4200, 0x4200, 0x4200, 0x4A00, 0x4A00, 0x4A00,
    0x4A00, 0x4A00, 0x5200, 0x5200, 0x5200, 0x5200, 0x5200, 0x5A00,
    0x5A00, 0x5A00, 0x5A00, 0x5A00, 0x6200, 0x6200, 0x6200, 0x6200,
    0x6200, 0x6A00, 0x6A00, 0x6A00, 0x6A00, 0x7200, 0x7200, 0x7200,
    0x7200, 0x7200, 0x7A00, 0x7A00, 0x7A00, 0x7A00, 0x8200, 0x8200,
    0x8200, 0x8200,
};
static Bitmap sFontBigGlyphs[54] = {
    { 17, 64, 0, 0, NULL, 1, 0 },
    { 12, 64, 6, 0, NULL, 21, 0 },
    { 11, 64, 27, 0, NULL, 21, 0 },
    { 14, 64, 47, 0, NULL, 21, 0 },
    { 16, 64, 3, 0, NULL, 21, 0 },
    { 10, 64, 27, 0, NULL, 21, 0 },
    { 8, 64, 49, 0, NULL, 21, 0 },
    { 21, 64, 0, 0, NULL, 21, 0 },
    { 14, 64, 26, 0, NULL, 21, 0 },
    { 19, 64, 43, 0, NULL, 21, 0 },
    { 18, 64, 2, 0, NULL, 21, 0 },
    { 20, 64, 22, 0, NULL, 21, 0 },
    { 19, 64, 44, 0, NULL, 21, 0 },
    { 19, 64, 2, 0, NULL, 21, 0 },
    { 18, 64, 23, 0, NULL, 21, 0 },
    { 19, 64, 44, 0, NULL, 21, 0 },
    { 19, 64, 2, 0, NULL, 21, 0 },
    { 9, 64, 23, 0, NULL, 21, 0 },
    { 9, 64, 33, 0, NULL, 21, 0 },
    { 16, 64, 45, 0, NULL, 21, 0 },
    { 18, 64, 2, 0, NULL, 21, 0 },
    { 17, 64, 24, 0, NULL, 21, 0 },
    { 19, 64, 44, 0, NULL, 21, 0 },
    { 19, 64, 2, 0, NULL, 21, 0 },
    { 16, 64, 24, 0, NULL, 21, 0 },
    { 15, 64, 46, 0, NULL, 21, 0 },
    { 21, 64, 1, 0, NULL, 21, 0 },
    { 18, 64, 23, 0, NULL, 21, 0 },
    { 17, 64, 45, 0, NULL, 21, 0 },
    { 20, 64, 1, 0, NULL, 21, 0 },
    { 19, 64, 23, 0, NULL, 21, 0 },
    { 17, 64, 45, 0, NULL, 21, 0 },
    { 20, 64, 1, 0, NULL, 21, 0 },
    { 19, 64, 23, 0, NULL, 21, 0 },
    { 20, 64, 43, 0, NULL, 21, 0 },
    { 17, 64, 2, 0, NULL, 21, 0 },
    { 20, 64, 22, 0, NULL, 21, 0 },
    { 18, 64, 44, 0, NULL, 21, 0 },
    { 17, 64, 2, 0, NULL, 21, 0 },
    { 18, 64, 23, 0, NULL, 21, 0 },
    { 17, 64, 44, 0, NULL, 21, 0 },
    { 18, 64, 2, 0, NULL, 21, 0 },
    { 20, 64, 21, 0, NULL, 21, 0 },
    { 21, 64, 42, 0, NULL, 21, 0 },
    { 18, 64, 1, 0, NULL, 21, 0 },
    { 20, 64, 19, 0, NULL, 21, 0 },
    { 22, 64, 41, 0, NULL, 16, 0 },
    { 31, 64, 1, 0, NULL, 16, 0 },
    { 29, 64, 34, 0, NULL, 16, 0 },
    { 16, 64, 25, 0, NULL, 21, 0 },
    { 16, 64, 44, 0, NULL, 21, 0 },
    { 18, 64, 1, 0, NULL, 21, 0 },
    { 20, 64, 22, 0, NULL, 21, 0 },
    { 17, 64, 44, 0, NULL, 21, 0 },
};
static Bitmap sFontHelpGlyphs[82] = {
    { 10, 64, 0, 0, NULL, 1, 0 },
    { 6, 64, 2, 0, NULL, 16, 0 },
    { 6, 64, 11, 0, NULL, 16, 0 },
    { 10, 64, 23, 0, NULL, 16, 0 },
    { 11, 64, 36, 0, NULL, 16, 0 },
    { 6, 64, 53, 0, NULL, 16, 0 },
    { 11, 64, 2, 0, NULL, 16, 0 },
    { 5, 64, 16, 0, NULL, 16, 0 },
    { 11, 64, 24, 0, NULL, 16, 0 },
    { 7, 64, 40, 0, NULL, 16, 0 },
    { 10, 64, 50, 0, NULL, 16, 0 },
    { 10, 64, 2, 0, NULL, 16, 0 },
    { 10, 64, 15, 0, NULL, 16, 0 },
    { 10, 64, 28, 0, NULL, 16, 0 },
    { 10, 64, 41, 0, NULL, 16, 0 },
    { 10, 64, 53, 0, NULL, 16, 0 },
    { 10, 64, 2, 0, NULL, 16, 0 },
    { 10, 64, 15, 0, NULL, 16, 0 },
    { 5, 64, 28, 0, NULL, 16, 0 },
    { 6, 64, 36, 0, NULL, 16, 0 },
    { 10, 64, 44, 0, NULL, 16, 0 },
    { 10, 64, 2, 0, NULL, 16, 0 },
    { 11, 64, 15, 0, NULL, 16, 0 },
    { 10, 64, 28, 0, NULL, 16, 0 },
    { 9, 64, 41, 0, NULL, 16, 0 },
    { 9, 64, 53, 0, NULL, 16, 0 },
    { 11, 64, 0, 0, NULL, 18, 0 },
    { 10, 64, 13, 0, NULL, 16, 0 },
    { 9, 64, 26, 0, NULL, 16, 0 },
    { 9, 64, 36, 0, NULL, 16, 0 },
    { 10, 64, 46, 0, NULL, 16, 0 },
    { 9, 64, 1, 0, NULL, 16, 0 },
    { 10, 64, 11, 0, NULL, 16, 0 },
    { 10, 64, 23, 0, NULL, 16, 0 },
    { 11, 64, 36, 0, NULL, 16, 0 },
    { 10, 64, 50, 0, NULL, 17, 0 },
    { 11, 64, 1, 0, NULL, 16, 0 },
    { 10, 64, 15, 0, NULL, 16, 0 },
    { 10, 64, 28, 0, NULL, 16, 0 },
    { 10, 64, 42, 0, NULL, 16, 0 },
    { 9, 64, 53, 0, NULL, 16, 0 },
    { 12, 64, 1, 0, NULL, 16, 0 },
    { 10, 64, 15, 0, NULL, 16, 0 },
    { 12, 64, 28, 0, NULL, 16, 0 },
    { 11, 64, 43, 0, NULL, 16, 0 },
    { 11, 64, 1, 0, NULL, 16, 0 },
    { 10, 64, 15, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 9, 64, 52, 0, NULL, 16, 0 },
    { 12, 64, 1, 0, NULL, 16, 0 },
    { 10, 64, 17, 0, NULL, 16, 0 },
    { 9, 64, 29, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 9, 64, 15, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 8, 64, 0, 0, NULL, 16, 0 },
    { 13, 64, 14, 0, NULL, 16, 0 },
    { 13, 64, 29, 0, NULL, 16, 0 },
    { 14, 64, 46, 0, NULL, 18, 0 },
    { 16, 64, 0, 0, NULL, 18, 0 },
    { 13, 64, 16, 0, NULL, 16, 0 },
    { 13, 64, 28, 0, NULL, 16, 0 },
    { 13, 64, 40, 0, NULL, 16, 0 },
    { 13, 64, 52, 0, NULL, 16, 0 },
    { 16, 64, 1, 0, NULL, 16, 0 },
    { 16, 64, 19, 0, NULL, 16, 0 },
    { 11, 64, 36, 0, NULL, 16, 0 },
    { 9, 64, 49, 0, NULL, 16, 0 },
    { 13, 64, 1, 0, NULL, 16, 0 },
    { 13, 64, 14, 0, NULL, 16, 0 },
    { 13, 64, 27, 0, NULL, 16, 0 },
    { 13, 64, 40, 0, NULL, 16, 0 },
};
static FontInfo sFontBig = { sFontBigChars, sFontBigGlyphs, 0, NULL, { -3 } };
static FontInfo sFontHelp = { sFontHelpChars, sFontHelpGlyphs, 0, NULL, { -1 } };

/* The sprite every string is laid out into (textLayout) and drawn as.
 * Its bitmap array and display-list buffer are .bss arrays sized by
 * nbitmaps and ndisplist. */
extern Bitmap gTextBitmaps[960];
extern Gfx gTextDl[11544];
Sprite gTextSprite = {
    0, 0,                   /* x, y */
    0, 0,                   /* width, height: textLayout sets them */
    1.0f, 1.0f,             /* scalex, scaley */
    0, 0,                   /* expx, expy */
    SP_TRANSPARENT, 0,      /* attr, zdepth */
    255, 255, 255, 255,     /* red, green, blue, alpha */
    0, 1,                   /* startTLUT, nTLUT */
    NULL,                   /* LUT */
    0, 1,                   /* istart, istep */
    960, 11544,             /* nbitmaps, ndisplist */
    128, 208,               /* bmheight, bmHreal */
    G_IM_FMT_RGBA, G_IM_SIZ_16b, /* bmfmt, bmsiz */
    0,                      /* pad32 */
    gTextBitmaps,             /* bitmap */
    gTextDl,             /* rsp_dl */
    NULL,                   /* rsp_dl_next */
    0, 0,                   /* frac_s, frac_t */
};
static u8 sTextR = 0xFF;
static u8 sTextG = 0xFF;
static u8 sTextB = 0xFF;
static u8 sTextA = 0xFF;
#ifdef GLOVER_PORT
static f32 sTextX = 0; /* fractional HUD anchors at non-integral aspects */
#else
static s32 sTextX = 0;
#endif
static s32 sTextY = 0;
static s32 sTextCols = 0x28;
static s32 sTextRows = 1;
static f64 sTextScaleX = 1.0;
static f64 sTextScaleY = 1.0;
static s32 sTextLen = 10;
f32 gTextScale = 1.0f;

/* Select which of two tables the global pointer refers to. */
void textSetFont(u8 font) {
    if (font == TEXT_FONT_BIG) {
        gTextFont = &sFontBig;
    } else {
        gTextFont = &sFontHelp;
    }
}

/* Load the two fonts, then build each one's glyph offset table by biasing the
 * per-glyph offsets by the loaded asset's base. Ends by selecting the first
 * font as current.
 */
void textLoadFonts(void) {
    s32 n;
    s32 i;

    gModeTicks = 0;
    gModeFrames = 0;
    texBankLoad(TEX_BANK_FONT);
    texFind(&sFontBigPic, crcString("bigfinal.bmp"), 0);
    texFind(&gFontHelpPic, crcString("helpfnt3.bmp"), 0);
    sFontBig.unkC = sFontBigPic;
    sFontHelp.unkC = gFontHelpPic;

    n = strlen(sFontBigChars);
    for (i = 0; i < n; i++) {
        sFontBigGlyphs[i].buf = (void *)(sFontBigTexOffsets[i] + sFontBigPic->pixels);
    }
    sFontBig.unk08 = sFontBigPic->pixels;

    n = strlen(sFontHelpChars);
    for (i = 0; i < n; i++) {
        sFontHelpGlyphs[i].buf = (void *)(sFontHelpTexOffsets[i] + gFontHelpPic->pixels);
    }
    sFontHelp.unk08 = gFontHelpPic->pixels;

    gTextFont = &sFontBig;
}

/* Initialise a circular list head: both links point back at the head, and the
 * counter is cleared.
 *
 * Matching note: the two link stores must be one chained assignment. Written as
 * two statements, -O0 recomputes &gTextQueue for the second store; the ROM
 * computes it once and reuses $v0. The order (0x4804 assigned first) fixes
 * which way round the chain is written.
 */
void textQueueInit(void) {
    gTextQueue = gTextQueueTail = &gTextQueue;
    gTextQueueCount = 0;
}

/* Total rendered width of a string, scaled, including letter spacing.
 *
 * Matching note: this function only reproduces under SN Systems 2.7.2 build
 * 0001. Stock GCC 2.7.2 (and the KMC build, which is byte-identical to stock)
 * allocate the multiply result to $a3 where the ROM reuses $v0 -- 92/94, and no
 * amount of rewriting the C moves it.
 */
s16 textWidth(u8 *str, f32 scale, f32 scaleY) {
    s16 len;
    s16 i;
    f32 total;
    u8 *glyph;

    total = 0.0f;
    len = strlen(str);
    for (i = 0; i < len; i++) {
        glyph = textFindChar(gTextFont->chars, str[i]);
        if (glyph == NULL) {
            glyph = gTextFont->chars;
        }
        total += (f32)gTextFont->glyphs[glyph - gTextFont->chars].width;
    }
    total = total * scale;
    if (len >= 2) {
        total += (f32)(len * gTextFont->u10.spacing);
    }
    return (s16)total;
}

/* Width of a single character of the string, scaled.
 *
 * Matching note: the int-to-float convert and the scale multiply must be
 * separate statements -- the ROM stores the intermediate back to the local
 * between them.
 */
static s16 textCharWidth(u8 *str, s16 index, f32 scale, s32 arg3) {
    f32 t;
    u8 *g;

    g = textFindChar(gTextFont->chars, str[index]);
    if (g == NULL) {
        g = gTextFont->chars;
    }
    t = (f32)gTextFont->glyphs[g - gTextFont->chars].width;
    t = t * scale;
    return (s16)t;
}

/* Queue an entry for drawing: record the current font, optionally re-centre it
 * on its own measured width, then link it in at the head of the list.
 *
 * sTextQueueBusy is raised around the list surgery and lowered afterwards, so it
 * reads as a "list is being modified" guard.
 */
static void textQueueAdd(TextEntry *entry, s32 centered) {
    TextEntry *head;
    f32 w;

    w = 0.0f;
    entry->font = gTextFont;
    if (centered != 0) {
        w = (f32)textWidth(entry->text, entry->scaleX, entry->scaleY);
        entry->x = (s32)((f32)entry->x - w / 2.0f);
        entry->y = (s32)((f32)entry->y - entry->scaleY * 12.0f);
    }
    sTextQueueBusy = 1;
    head = (TextEntry *)gTextQueue;
    entry->prev = head;
    entry->next = head->next;
    head->next->prev = entry;
    head->next = entry;
    sTextQueueBusy = 0;
    gTextQueueCount++;
}

/* Unlink a node from the circular list, drop the count, and hand it back.
 *
 * Matching note: the count update must be "gTextQueueCount--", not
 * "gTextQueueCount = gTextQueueCount - 1". At -O0 the post-decrement form materialises the
 * result and then moves it into place, which is the extra addu the ROM has.
 */
void textQueueRemove(TextEntry *node) {
    if (node != NULL && node->next != NULL) {
        node->prev->next = node->next;
        node->next->prev = node->prev;
        gTextQueueCount--;
        node->next = NULL;
        jfree(&node);
    }
}

/* Reap entries that have already been drawn. Skipped entirely while the list
 * is being modified.
 *
 * Matching notes:
 *   - The guard is an early return, not an if wrapping the whole body.
 *   - next must be latched before the unlink, since textQueueRemove hands the
 *     entry back to the allocator.
 */
void textQueueReap(void) {
    TextEntry *p;
    TextEntry *next;

    if (sTextQueueBusy != 0) {
        return;
    }
    for (p = (TextEntry *)gTextQueue; p != (TextEntry *)&gTextQueue; p = next) {
        next = p->next;
        if (p->state == TEXT_STATE_DRAWN) {
            textQueueRemove(p);
        }
    }
}

/* Walk the list and unlink every node.
 *
 * Matching note: this must be a for loop. The equivalent while loop with the
 * init hoisted above it compiles one instruction shorter -- the ROM has a nop
 * after the prologue that only the for-loop form produces.
 */
void textQueueClear(void) {
    TextEntry *p;
    TextEntry *next;

    for (p = (TextEntry *)gTextQueue; p != (TextEntry *)&gTextQueue; p = next) {
        next = p->next;
        textQueueRemove(p);
    }
}

/* Draw every queued entry, then flush. Entries in state 2 are already drawn
 * and skipped; an entry in state 1 is promoted to 2 after being drawn once.
 */
void textQueueDraw(void) {
    TextEntry *p;

    textReset(&gDisplayListHead);
    for (p = (TextEntry *)gTextQueue; p != (TextEntry *)&gTextQueue; p = p->next) {
        if (p->state != TEXT_STATE_DRAWN) {
            textSetPos(p->x - 1, p->y - 1);
#ifdef GLOVER_PORT
            if (gGameState[0].mode == GAME_MODE_LEVEL) {
                if (p == gHudMeters[0].text) sTextX -= portGfxEdgeOffset();
                if (p == gHudMeters[1].text || p == gHudMeters[3].text)
                    sTextX += portGfxEdgeOffset();
            }
#endif
            textSetColor(p->r, p->g, p->b, p->a);
            textSetScale(p->scaleX, p->scaleY);
            textEmit(&gDisplayListHead, p->text, p->font);
            if (p->state == TEXT_STATE_NEW) {
                p->state = TEXT_STATE_DRAWN;
            }
        }
    }
    textFinish(&gDisplayListHead);
}



/* Lay out a string into the glyph buffer, cols x rows.
 *
 * Matching notes:
 *   - The two size fields use "* 16", not "<< 4"; see textEmit.
 *   - The three counters are advanced in the for clause as a comma expression.
 *     Written as statements at the end of the body they come out in source
 *     order (outIdx, srcIdx, col); the ROM advances col first, which is what
 *     the for-increment produces.
 */
static void textLayout(Sprite *ctx, u8 *text, FontInfo *font, s32 cols, s32 rows) {
    s32 outIdx;
    s32 srcIdx;
    s32 col;
    s32 row;
    u8 *g;
    Bitmap *buf;

    ctx->width = cols * 16;
    ctx->height = rows * 16;
    buf = ctx->bitmap;
    outIdx = 0;
    srcIdx = 0;
    for (row = 0; row < rows; row++) {
        for (col = 0; col < cols; col++, outIdx++, srcIdx++) {
            if (text[srcIdx] == '\0') {
                buf[outIdx] = font->glyphs[0];
                buf[outIdx].width = -1;
                ctx->nbitmaps = outIdx;
                return;
            }
            if (text[srcIdx] == '\n') {
                buf[outIdx] = font->glyphs[0];
                buf[outIdx].buf = NULL;
                srcIdx--;
            } else {
                g = textFindChar(font->chars, text[srcIdx]);
                if (g != NULL) {
                    buf[outIdx] = font->glyphs[g - font->chars];
                }
            }
        }
        if (text[srcIdx] == '\n') {
            srcIdx++;
        }
    }
    ctx->nbitmaps = outIdx;
}

/* Scan a byte string for the first occurrence of c.
 *
 * Returns a pointer to the match, or NULL if the terminator was reached first.
 * Note it returns NULL rather than a pointer to the terminator when c is 0,
 * so it is not quite strchr.
 *
 * Matching notes (GCC 2.7.2.3 -O0):
 *   - The loop must be "while (A && B)". Written as a for(;;) with an inner
 *     "if (...) break", gcc inverts the first test (bnez + j) where the ROM has
 *     a direct beqz; written with "||" it gets the first test right but emits a
 *     direct beq for the second where the ROM has an inverted bne.
 *   - The tail must not use an explicit else. With one, both arms jump to a
 *     shared epilogue and the instruction order changes.
 */
static u8 *textFindChar(u8 *str, u8 c) {
    while (*str != 0 && *str != c) {
        str++;
    }
    if (*str != 0) return str;
    return NULL;
}

/* Reset the text renderer to its default state: white, no offset, size 0x28,
 * and the two default f64 pairs from the constant pool.
 */
static void textReset(Gfx **dlp) {
    Gfx *dl;

    dl = *dlp;
#ifndef GLOVER_PORT
    spInit(&dl);
#endif
    gTextSprite.rsp_dl_next = gTextSprite.rsp_dl;
    *dlp = dl;
    sTextR = 0xFF;
    sTextG = 0xFF;
    sTextB = 0xFF;
    sTextA = 0xFF;
    sTextX = 0;
    sTextY = 0;
    sTextCols = 0x28;
    sTextRows = 1;
    sTextScaleX = 1.0;
    sTextScaleY = 1.0;
}

/* Hand a copy of the pointer to the callee, then store it back one command
 * (8 bytes) back, as screenSprDraw does with the same cursor. */
static void textFinish(Gfx **dlp) {
    Gfx *p = *dlp;
#ifndef GLOVER_PORT
    spFinish(&p);
    *dlp = p - 1;
#endif
}

static void textSetGrid(s32 cols, s32 rows) {
    sTextCols = cols;
    sTextRows = rows;
}

static void textSetPos(s32 x, s32 y) {
    sTextX = x;
    sTextY = y;
}

/* Store two doubles into adjacent globals.
 *
 * Matching note: cc1 emits the assembler macros s.d/l.d. Assembling for vr4300
 * turns those into single sdc1/ldc1 instructions, but the ROM has the MIPS I
 * expansion into swc1/lwc1 word pairs, so tools/fixup_asm.py expands them.
 */
static void textSetScale(f64 sx, f64 sy) {
    sTextScaleX = sx;
    sTextScaleY = sy;
}

/* Set four adjacent byte globals (looks like an RGBA quad). */
static void textSetColor(u8 r, u8 g, u8 b, u8 a) {
    sTextR = r;
    sTextG = g;
    sTextB = b;
    sTextA = a;
}

/* Enable or disable the same resource depending on the flag. */
static void textSetTransparent(s32 on) {
    if (on != 0) {
        spSetAttribute(&gTextSprite, 3);
    } else {
        spClearAttribute(&gTextSprite, 3);
    }
}

/* Emit the display list for one string, if there is room left in the buffer.
 *
 * Matching note: the two size fields must be written with "* 8" / "* 16", not
 * "<< 3" / "<< 4". The destination is an s16, and for the shift form gcc narrows
 * the global load to a halfword (lhu sym+2); for the multiply form it keeps the
 * full lw the ROM has. Same arithmetic, different codegen.
 */
static void textEmit(Gfx **gfxp, u8 *text, FontInfo *info) {
    Sprite *ctx;
    Gfx *gfx;

    sTextLen = strlen(text);
    if (gFrameIndex != 0) {
        if (D_80284F58 + TEXT_EMIT_BOUND_BYTES((0xB4 - sTextLen) * 0x60) < (u8 *)gScreenSprs.dlNext) return;
    } else {
        if (D_80289458 + TEXT_EMIT_BOUND_BYTES((0xB4 - sTextLen) * 0x60) < (u8 *)gScreenSprs.dlNext) return;
    }

    gfx = *gfxp;
    ctx = &gTextSprite;
    ctx->LUT = (void *)info->unkC->palette;
    ctx->width = sTextCols * 8 + 8;
    ctx->height = sTextRows * 16 + 8;
    textLayout(ctx, text, info, sTextCols, sTextRows);
    ctx->expx = info->u10.h.unk12;
    ctx->rsp_dl_next = gScreenSprs.dlNext;
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        Texture *fontTex = info->unkC;
        f32 sx = (f32)sTextScaleX;
        f32 sy = (f32)sTextScaleY;
        s32 gx = 0;
        s32 gy = 0;
        s32 ex = 0;
        s32 ey = 0;
        s32 i;

        for (i = 0; i < ctx->nbitmaps; i++) {
            Bitmap *b = &ctx->bitmap[i];
            s32 actualH;

            if (b->width <= 0) {
                break;
            }
            if (gx + b->width > ctx->width) {
                gx = 0;
                ex = 0;
                ey += ctx->expy;
                gy += ctx->bmheight;
            }
            actualH = b->actualHeight != 0 ? b->actualHeight : ctx->bmheight;
            if (b->buf != NULL && fontTex != NULL && fontTex->pixels != NULL) {
                s32 texelOffset = (s32)((u8 *)b->buf - fontTex->pixels) / 2;
                s32 texRow = texelOffset / (b->width_img != 0 ? b->width_img : 64);
                f32 u0 = (f32)(b->s) / (f32)fontTex->width;
                f32 v0 = (f32)(texRow + b->t) / (f32)fontTex->height;
                f32 u1 = (f32)(b->s + b->width) / (f32)fontTex->width;
                f32 v1 = (f32)(texRow + b->t + actualH) / (f32)fontTex->height;

                /* Half-texel inset: the sub-rect edges lie exactly on
                 * atlas cell borders, where bilinear filtering would
                 * blend in the neighbouring glyph row/column (visible
                 * as a faint bleed line above the glyph tops).  Insetting
                 * by half a texel samples the edge texels' centres. */
                u0 += 0.5f / (f32)fontTex->width;
                u1 -= 0.5f / (f32)fontTex->width;
                v0 += 0.5f / (f32)fontTex->height;
                v1 -= 0.5f / (f32)fontTex->height;

                portGfxDrawTextureRect(fontTex,
                                       (f32)sTextX + (f32)gx * sx + (f32)ex,
                                       (f32)sTextY + (f32)gy * sy + (f32)ey,
                                       (f32)b->width * sx,
                                       (f32)actualH * sy,
                                       u0, v0, u1, v1,
                                       sTextR, sTextG, sTextB, sTextA, 1);
            }
            gx += b->width;
            ex += ctx->expx;
        }
        ctx->expx = 0;
        return;
    }
#endif
    spMove(ctx, sTextX, sTextY);
    spColor(ctx, sTextR, sTextG, sTextB, sTextA);
    spScale(ctx, (f32)sTextScaleX, (f32)sTextScaleY);
    gSPDisplayList(gfx++, spDraw(ctx));
    gScreenSprs.dlNext = ctx->rsp_dl_next;
    *gfxp = gfx;
    ctx->expx = 0;
}

/* Copy a string, folding lower case to upper case, and terminate it. */
static void textCopyUpper(u8 *dst, u8 *src) {
    s32 i = 0;

    while (src[i] != 0) {
        if (src[i] >= 'a' && src[i] <= 'z') {
            dst[i] = src[i] - 0x20;
        } else {
            dst[i] = src[i];
        }
        i++;
    }
    dst[i] = 0;
}

/* Allocate a text entry, populate it from the caller's parameters, copy the
 * string into it, and queue it for drawing. Returns the new entry.
 */
TextEntry *textPrint(s16 x, s16 y, u8 r, u8 g, u8 b, u8 a, f32 sx, f32 sy,
                     u8 state, u8 *text, u8 centered) {
    gTextLastEntry = jalloc(sizeof(TextEntry), 0, "Text");
    gTextLastEntry->x = x;
    gTextLastEntry->y = y;
    gTextLastEntry->r = r;
    gTextLastEntry->g = g;
    gTextLastEntry->b = b;
    gTextLastEntry->a = a;
    gTextLastEntry->scaleX = sx * gTextScale;
    gTextLastEntry->scaleY = sy * gTextScale;
    gTextLastEntry->state = state & 0xFF;
    textCopyUpper(gTextLastEntry->text, text);
    textQueueAdd(gTextLastEntry, centered);
    return gTextLastEntry;
}

/* Remap a string in place into the font's character encoding: digits 1-9 are
 * shifted into their glyph range, space and '0' get dedicated glyph codes.
 *
 * Matching notes:
 *   - i must be declared before len. -O0 assigns stack slots in declaration
 *     order, and the ROM has i at 0x10 with len at 0x11.
 *   - The digit shift is written "+ 0x90", not "- 0x70". They are the same
 *     value for a u8, but the ROM encodes the positive immediate.
 */
static void textEncodeSmall(u8 *str) {
    u8 i;
    u8 len;

    len = strlen(str);
    for (i = 0; i < len; i++) {
        if (str[i] > 0x30 && str[i] < 0x3A) {
            str[i] = str[i] + 0x90;
        }
        if (str[i] == ' ') {
            str[i] = 0xE4;
        }
        if (str[i] == '0') {
            str[i] = 0xCA;
        }
    }
}

/* Remap a string in place into the large font's glyph encoding. Letters and
 * digits shift into their glyph ranges; the punctuation the font supports is
 * mapped individually. Anything else is left alone.
 *
 * Matching note: the range tests must be written positively
 * ("str[i] >= 0x41 && str[i] <= 0x5A"). The negated form a decompiler produces
 * ("< 0x41 || > 0x5A") inverts the branch sense and shortens the first jump.
 */
void textEncodeLarge(u8 *str) {
    u8 i;
    u8 len;

    len = strlen(str);
    for (i = 0; i < len; i++) {
        if (str[i] >= 0x41 && str[i] <= 0x5A) {
            str[i] = str[i] + 0x60;
        } else if (str[i] >= 0x31 && str[i] <= 0x39) {
            str[i] = str[i] + 0x90;
        } else if (str[i] == ' ') {
            str[i] = 0xE4;
        } else if (str[i] == '0') {
            str[i] = 0xCA;
        } else if (str[i] == '/') {
            str[i] = 0xC0;
        } else if (str[i] == ':') {
            str[i] = 0xD2;
        } else if (str[i] == '-') {
            str[i] = 0xBE;
        } else if (str[i] == '[') {
            str[i] = 0xCF;
        } else if (str[i] == ']') {
            str[i] = 0xD0;
        } else if (str[i] == '!') {
            str[i] = 0xBB;
        } else if (str[i] == '.') {
            str[i] = 0xCD;
        }
    }
}


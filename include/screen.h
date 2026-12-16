#ifndef SCREEN_H
#define SCREEN_H

/*
 * src/game/screen.c (frontend): screenSpr*, screenFade*, backdrop*,
 * hudDraw, debris* ("SCREEN DEBRIS")
 */

#include "types.h"
#include "PR/gbi.h"
#include "PR/sp.h"
#include "maths.h"

/* WidgetDesc.mode: how sprAnimStep runs a Spr's frames. */
enum SprAnimMode {
    SPR_ANIM_OFF,            /* not animated; sprUnlink and a run-out life set it */
    SPR_ANIM_LOOP,
    SPR_ANIM_ONCE,           /* the picture goes when the frames run out */
    SPR_ANIM_PINGPONG,       /* forwards, then backwards (SPR_FLAG_REVERSE) */
    SPR_ANIM_RANDOM_LOOP,    /* sprAnimStart picks the first frame and makes it LOOP */
    SPR_ANIM_STILL,          /* alpha and scale move, the frame does not */
    SPR_ANIM_REVERSE_ONCE,   /* from the last frame down; the picture goes at frame 0 */
    SPR_ANIM_FROZEN          /* nothing moves */
};

/* Spr.flags (sprAnimStart copies WidgetDesc.flags in). */
#define SPR_FLAG_LATE     0x01  /* sprLink puts it behind every unflagged sprite;
                                 * sprDrawList stops at it, sprDrawListFrom draws it,
                                 * and the first one drawn changes the render mode */
#define SPR_FLAG_FLIP_X   0x02  /* sprDrawRect: texture s runs backwards */
#define SPR_FLAG_FLIP_Y   0x04  /* sprDrawRect: texture t runs backwards */
#define SPR_FLAG_REVERSE  0x10  /* sprAnimStep steps the frame down */

/* debrisSpawn's kinds. */
enum DebrisKind {
    DEBRIS_SPARK,        /* "sparkle", falling */
    DEBRIS_LIVES,
    DEBRIS_RAIN,
    DEBRIS_SNOW,
    DEBRIS_YES,
    DEBRIS_NO,
    DEBRIS_SPARK_DRIFT   /* "sparkle", slowing in y instead of falling */
};

/* ScreenDebris.flags, as debrisUpdate reads them. */
#define DEBRIS_DRAG      0x01  /* x speed * 0.9 a tick, y too while rising */
#define DEBRIS_GRAVITY   0x02  /* y speed - 0.5 a tick */
#define DEBRIS_PULSE     0x04  /* scaleX swings with |sin(phase / 2)| */
#define DEBRIS_KEEP      0x08  /* life is not counted down */
#define DEBRIS_DRAG_Y    0x10  /* y speed * 0.9 falling too */

/* A list of frames: unk00[0 .. unk04-1] are pictures. Pointers to Texture because
 * screenSprDraw stores a frame straight into a sprite's unk08 and reads
 * ->unk1C through it. */
struct WidgetSub {
    /* 0x00 */ Texture **frames;          /* lw at 0x8014AD5C */
    /* 0x04 */ s16   count;          /* lh at 0x8014B1FC, 0x8014B8AC */
    /* 0x06 */ u8    pad06[2];
}; /* 0x08 */

/* What a sprite animates from, 0x10 bytes: the elements of gGaribSprites[] (the
 * stride is `sll 4` in landload.c's indexed arm), and what
 * sprAnimStart copies WHOLE into a sprite at +0x24 (`self->unk24 = *desc`).
 * unk08 and unk0A are unsigned: worldobj.c and game.c convert
 * them to float (`lhu`, then cvt.s.w). player.c had them s16; its
 * one read of them is a 16-bit sum stored back, `lhu` either way
 * (0x80170430). */
struct WidgetDesc {
    /* 0x00 */ WidgetSub *frames;     /* lw at 0x8014ADC4 */
    /* 0x04 */ u8  frameDelay;            /* sb at 0x8019C7D4, 0x801B4F3C (a Pcl's sprite) */
    /* 0x05 */ u8  mode;            /* lbu at 0x8014B854; sb at 0x8014ACC4 */
    /* 0x06 */ u8  alphaStart;            /* lbu at 0x8019C7B0 */
    /* 0x07 */ u8  alphaEnd;            /* sb at 0x8019C7D0, 0x801299D0 */
    /* 0x08 */ u16 scaleStart;            /* lhu at 0x8019C7A4, 0x801962A4 */
    /* 0x0A */ u16 scaleEnd;            /* lhu at 0x8019C7AC, 0x801962E0 */
    /* 0x0C */ u16 flags;            /* 8014A5C0 (sprAnimStart); named by it, the search found
                                      * no instruction of its own */
    /* 0x0E */ u16 life;            /* unsigned: lhu at 0x8014B8FC and 0x8014B954 (sprAnimStep
                                      * tests it and divides by it). sh at 0x8019C808, 0x801962CC */
}; /* 0x10 */

/* A sprite's animation state, the last 0x14 bytes of a Spr: the WidgetDesc it
 * was started from, copied whole, and three counters behind it. One object
 * and not four members of Spr, because sprAnimStep addresses the counters
 * off the SAME base register as the copy (`lhu $v1,0x10($a1)`,
 * `lbu 0x12($a1)`, `lb 0x13($a1)` with $a1 = sprite + 0x24). */
struct WidgetAnim {
    /* 0x00 */ WidgetDesc desc;      /* a whole struct: sprAnimStart assigns it from *desc */
    /* 0x10 */ u16   life;          /* Spr+0x34. unsigned: sprAnimStep counts it down and
                                      * tests the stored value with `andi 0xFFFF` (0x8014B918),
                                      * and multiplies by it off `lhu` (0x8014B960). sh at
                                      * 0x8014B8A4, 0x8019C804 */
    /* 0x12 */ u8    frame;          /* Spr+0x36. the frame index. sb at 0x8014B874 */
    /* 0x13 */ s8    delay;          /* Spr+0x37. a timer, signed: sprAnimStep reads it with
                                      * `lb` and tests it > 0. sb at 0x8014B838 */
}; /* 0x14 */

/* A sprite: 0x38 bytes, and the size is the ROM's. It is allocated as
 * jalloc(0x38, 1, "Spr") (playerThoughtBubble) and (0x38, 1, "Obj_Sprite")
 * (actor.c), and the name here is the first of those. A node of the
 * list at 0x802892D8 (SprList below; sprLink links one in,
 * sprUnlink takes it out), a picture, a world position, on-screen
 * half-extents, four colour bytes, a signed pixel offset, and a copy of the
 * WidgetDesc it animates from.
 * Eight definitions in six files under four names (ObjA, Widget, Spr, Prop);
 * screen.c, which owns the list, had two, one for each half. It is
 * also the last 0x38 bytes of a Pcl, and four more files reached into it
 * there by flattened offsets. */
struct Spr {
    /* 0x00 */ struct Spr *next;     /* three files; `prev` in 8012C5E0. sw at 0x8014A9E8, lw at
                                      * 0x8014AA20, 0x8011C828 */
    /* 0x04 */ struct Spr *prev;     /* lw at 0x8014AA80 */
    /* 0x08 */ Texture  *pic;          /* the current frame. lw at 0x8014A5D8; sprAnimStart sets it */
    /* 0x0C */ Vec3f pos;          /* world position: copied whole (lw/sw from 0x8014A6EC;
                                      * 0x80131BF4; sw at 0x8015C600) */
    /* 0x18 */ s16   scaleX;          /* sprDraw sizes the picture by unk18 * 33 / distance. lh at
                                       * 0x80170418; sh at 0x8014B860 */
    /* 0x1A */ s16   scaleY;          /* sh at 0x8014B85C, 0x80170448 */
    /* 0x1C */ u8    unk1C;          /* lbu at 0x8014ACD8; sb at 0x8014ACA8 */
    /* 0x1D */ u8    r;          /* this and the next three are the prim colour. lbu at
                                      * 0x8014C560; sb at 0x801774A8, 0x8015C680 */
    /* 0x1E */ u8    g;          /* lbu at 0x8014C564 */
    /* 0x1F */ u8    b;          /* lbu at 0x8014C57C */
    /* 0x20 */ u8    a;          /* lbu at 0x8014B2B8; sb at 0x8014A6D4 */
    /* 0x21 */ u8    flags;          /* lbu at 0x8014AC48 */
    /* 0x22 */ s8    offsetX;          /* signed: lb at 0x8014C330. playerThoughtBubble stores -width/2 */
    /* 0x23 */ s8    offsetY;          /* lb at 0x8014C3C0 */
    /* 0x24 */ WidgetAnim anim;     /* the WidgetDesc copy and its counters (above) */
}; /* 0x38 */

/* The list of sprites at 0x802892D8. That the count sits in the same object
 * as the head is the ROM's (screen.c: its three lists each have their
 * counter at head + sizeof(element), and screenSprDrawOver computes
 * `addiu $a0,$a1,-0x74` back from one of them; as a plain scalar the counter
 * is a non-struct reference, which lets it float above the neighbouring link
 * stores, and the ROM does not have that). As with the other lists, only the
 * sentinel's links are touched.
 * Three files had it as ListA with the member `head`; a fourth declared the
 * sentinel alone. */
struct SprList {
    /* 0x00 */ Spr  sentinel;
    /* 0x38 */ s32  count;
    /* 0x3C */ s32  lateModeSet;     /* sprDraw switched the render mode for the first SPR_FLAG_LATE sprite */
    /* 0x40 */ Texture *lastPic;           /* named by 8014A5C0, NO INSTRUCTION FOUND by the search */
}; /* 0x44 */

/* A screen sprite, 0x74 bytes: two links, the picture, a screen position,
 * a depth, the two draw scales, four colour bytes, the bitmap array and the
 * SDK Sprite (PR/sp.h) it is drawn through, and an optional frame list.
 * screen.c owns its lists (gScreenSprs and the two beside it hold the
 * count at head + 0x74; screenSprDrawOver computes `addiu $a0,$a1,-0x74` back
 * from one) and draws it (screenSprDraw); screenObjInit / screenObjAdd
 * (maths.c) make one. worldobj.c's hint panel is three of them.
 * Ten files had their own copy, all of screen.c's layout; the text is
 * that file's. */
struct ScreenSpr {
    /* 0x00 */ struct ScreenSpr *next;
    /* 0x04 */ struct ScreenSpr *prev;
    /* 0x08 */ Texture *pic;           /* the picture: texFind binds it (screenObjInit);
                                      * screenSprDraw stores a frame of unk70 here */
    /* 0x0C */ f32 x;            /* screen x / y (hudDrawStatus writes both) */
    /* 0x10 */ f32 y;
    /* 0x14 */ s16 depth;            /* the depth the lists are sorted by (sh at 0x8014A4D8) */
    /* 0x16 */ s16 frame;            /* current frame of unk70 (lh/lhu+sh in screenSprDraw,
                                      * wrapped at unk70->unk04) */
    /* 0x18 */ s32 scaleX;            /* the two draw scales, 0x400 = 1.0 */
    /* 0x1C */ s32 scaleY;
    /* 0x20 */ u8  r;            /* the colour spColor is given (screenSprDraw) */
    /* 0x21 */ u8  g;
    /* 0x22 */ u8  b;
    /* 0x23 */ u8  a;
    /* 0x24 */ Bitmap *tiles;        /* the tiles screenSprTile lays out; unk28.bitmap is
                                      * pointed at them */
    /* 0x28 */ Sprite sprite;         /* struct-assigned from the template gTextSprite
                                      * (screenSprBuild); its attr is screenObjInit's last
                                      * argument (sh at 0x8014A4E4) */
    /* 0x6C */ s32 belowText;
    /* 0x70 */ WidgetSub *frames;     /* frame list, or NULL for a still sprite: the same
                                      * {Texture **, s16 count} record a Spr animates from
                                      * (sw $zero at 0x8014A4C4) */
}; /* 0x74 */

/* The list of screen sprites at 0x8028D9C0 (screen.c), with its count
 * at head + 0x74 (a member, not a scalar: see that file's header comment) and
 * the display-list cursor behind it.
 * dlNext is the cursor the sprite draws advance (splat's D_8028DA38). It is a
 * member, not a scalar: screenSprDraw reaches it both as bare %hi/%lo (one
 * use per block) and as an `la` held in $s1 across three calls (two uses in
 * one block), which is exactly what one member reference compiles to; the
 * object also provably extends past it (gHudBossBars = head + 0x80 is
 * referenced). See notes/nearmiss/README_func_8014B110.md. game.c, main.c
 * and text.c, which each declared the cursor as a scalar of its own (s32 *,
 * s32 *, u32), reach it as this member too, byte-identically.
 * Four files had a ListB; collect.c's was another list (CollectList).
 * CHOICE: `sentinel`, as the other lists here (three files said `head`). */
struct ListB {
    /* 0x00 */ ScreenSpr sentinel;
    /* 0x74 */ s32  count;
    /* 0x78 */ Gfx *dlNext;
}; /* 0x7C */

/* The 40-entry sprite/HUD slot table of screen.c, gDebris (the
 * debris sprites debrisSpawn hands out). Three files; screen.c's
 * text, named ScreenDebris because two other records are called Slot.
 * D_8028DD58 and D_8028DD5A are not separate arrays -- they are unk88/unk8A
 * of this struct, which splat named after the nearest label.
 *
 * The first 0x74 bytes are an ScreenSpr: debrisSpawn hands a ScreenDebris * to
 * screenSprBuild and to the inlined screenSprLink through an (ScreenSpr *) cast, so
 * a slot is simultaneously a draw-list node and the 0x1C bytes of debris state
 * at unk74..unk8F. */
#ifdef GLOVER_PORT
/* On LP64 ScreenSpr's pointer members are wider, so the debris record embeds
 * the same native prefix through an anonymous union: casts between
 * ScreenDebris * and ScreenSpr * (screenSprBuild/Link/Unlink/Draw) then see
 * identical offsets for every shared field. */
struct ScreenDebris {
    union {
        ScreenSpr spr;
        struct {
            struct ScreenDebris *next;
            struct ScreenDebris *prev;
            Texture *pic;
            f32 x;      /* screen x / y */
            f32 y;
            s16 depth;
            s16 unk16;
            s32 scaleX;
            s32 scaleY;
            u8  unk20[3];
            u8  a;
        };
    };
    f32 velX;      /* per-frame x / y velocity */
    f32 velY;
    u8  pad7C[4];
    s16 alpha;
    s16 alphaTarget;
    s16 scale;
    s16 scaleTarget;
    s16 inUse;      /* in use */
    s16 life;      /* frames to live */
    u8  age;
    u8  flags;      /* behaviour flags */
    u8  fadeDelay;
    u8  phase;
};
#else
struct ScreenDebris {
    /* 0x00 */ struct ScreenDebris *next;
    /* 0x04 */ struct ScreenDebris *prev;
    /* 0x08 */ Texture *pic;
    /* 0x0C */ f32 x;      /* screen x / y */
    /* 0x10 */ f32 y;
    /* 0x14 */ s16 depth;
    /* 0x16 */ s16 unk16;
    /* 0x18 */ s32 scaleX;
    /* 0x1C */ s32 scaleY;
    /* 0x20 */ u8  unk20[3];
    /* 0x23 */ u8  a;
    /* 0x24 */ u8  unk24[0x48];
    /* 0x6C */ s32 unk6C;
    /* 0x70 */ u8  pad70[4];
    /* 0x74 */ f32 velX;      /* per-frame x / y velocity */
    /* 0x78 */ f32 velY;
    /* 0x7C */ u8  pad7C[4];
    /* 0x80 */ s16 alpha;
    /* 0x82 */ s16 alphaTarget;
    /* 0x84 */ s16 scale;
    /* 0x86 */ s16 scaleTarget;
    /* 0x88 */ s16 inUse;      /* in use */
    /* 0x8A */ s16 life;      /* frames to live */
    /* 0x8C */ u8  age;
    /* 0x8D */ u8  flags;      /* behaviour flags */
    /* 0x8E */ u8  fadeDelay;
    /* 0x8F */ u8  phase;
}; /* 0x90 */
#endif

/* One animated HUD readout (hudDrawStatus, screen.c): a displayed
 * value (unk00) that eases halfway toward its target (unk04) every frame, a
 * second such pair (unk08/unk0C) that doubles as the alpha of the queued
 * text entry it drives (unk14). gHudMeters is nine of them; [3].unk14 is the
 * lives text, which is why 0x80284DC0 + 3*0x18 + 0x14 = 0x80284E1C shows up
 * as the hoisted slot address in that function. Four files, identical. */
struct Meter {
    /* 0x00 */ s32 value;
    /* 0x04 */ s32 target;
    /* 0x08 */ s32 alpha;
    /* 0x0C */ s32 alphaTarget;
    /* 0x10 */ s32 unk10;
    /* 0x14 */ TextEntry *text;
}; /* 0x18 */

/* One line of the end-of-level summary (game.c's gEolSlides, seven of
 * them): it waits `delay` ticks, then slides towards targetX (the first
 * six start 200 off it, from the right when fromRight), carrying the ScreenSpr
 * drawn on it (spr; NULL for a text-only line). A 2D screen element eased
 * into place, as Meter is the HUD's, so it stands here with the screen's
 * records. */
struct Slide {
    /* 0x00 */ f32   x;
    /* 0x04 */ f32   y;
    /* 0x08 */ f32   speed;
    /* 0x0C */ s32   unk0C;
    /* 0x10 */ f32   targetX;
    /* 0x14 */ ScreenSpr *spr;
    /* 0x18 */ s16   delay;
    /* 0x1A */ s16   moving;
    /* 0x1C */ s32   fromRight;
}; /* 0x20 */

/* The 0x18-byte record guSprite2DInit (gu/usprite.c) fills in, two of
 * which an Backdrop holds at +0x18 and +0x30. Its 0x14-byte payload is written
 * by that callee (sw 0x0, sw 0x4, sh 0x8/0xA/0xC, sb 0xE/0xF, sh
 * 0x10/0x12); screen.c only passes its address. Not a model node's
 * sprite entry (MdlSpr), which nme.c had called Prim: the byte
 * stores at +0x0E/+0x0F are not that record's s16. */
#ifdef GLOVER_PORT
struct Prim {
    /* Native SDK sprite record: pointer-sized SourceImagePointer and
     * TlutPointer members. */
    uSprite s;
};
#else
struct Prim {
    /* 0x00 */ u8    pad00[0x18];
}; /* 0x18 */
#endif

/* A screen primitive, 0x70 bytes: two links, a parent it may be placed
 * relative to, a position, two Prim records and a picture (a backdrop
 * layer, to menu.c and landload.c).
 * screen.c owns its list (ListC, 0x8028F350) and draws it; six files
 * had a copy of that file's layout, which is the text. game.c and
 * puzzle.c had +0x48 as their `Asset`, which agrees with Texture on
 * everything they reach through it (+0x0E, u16; the picture texFind
 * binds). The loader (landload.c) had s16 at +0x5C and +0x5E: it only
 * hands their addresses to landRead, a two-byte reader; screen.c
 * reads +0x5D and +0x5F as bytes. */
struct Backdrop {
    /* 0x00 */ struct Backdrop *next;
    /* 0x04 */ struct Backdrop *prev;
    /* 0x08 */ struct Backdrop *parent; /* parent, when this node is placed relative
                                    * to another */
    /* 0x0C */ f32 offsetX;
    /* 0x10 */ f32 offsetY;
    /* 0x14 */ u8  pad14[4];
    /* 0x18 */ Prim sprite;
    /* 0x30 */ Prim spriteWrap;
    /* 0x48 */ Texture *tex;
    /* 0x4C */ s32 x;
    /* 0x50 */ s32 y; /* a whole word: backdropPlaceAll reads it with lwc1 for
                           * cvt.s.w and writes it with sw. backdropDraw wants
                           * only its low halfword and spells that (u16)y,
                           * which gcc narrows to the big-endian lhu at +2 --
                           * the same idiom it already uses for (u16)x. */
    /* 0x54 */ s32 depth;
    /* 0x58 */ s16 scaleX;
    /* 0x5A */ s16 scaleY;
    /* 0x5C */ u8  unk5C;
    /* 0x5D */ u8  flipX;
    /* 0x5E */ u8  unk5E;
    /* 0x5F */ u8  flipY;
    /* 0x60 */ s16 visible;
    /* 0x62 */ s16 scroll;
    /* 0x64 */ s16 unk64;
    /* 0x66 */ s16 unk66;
    /* 0x68 */ s32 anchorX;
    /* 0x6C */ u8  r;
    /* 0x6D */ u8  g;
    /* 0x6E */ u8  b;
    /* 0x6F */ u8  alpha;
}; /* 0x70 */

/* The list of Backdrop at 0x8028F350, its count at head + 0x70 (a member: see
 * screen.c's header comment). Five files had it; collect.c's
 * ListC was another list (NodeCList there).
 * CHOICE: `sentinel`, as the other lists (the files said `head`). */
struct ListC {
    /* 0x00 */ Backdrop sentinel;
    /* 0x70 */ s32  count;
}; /* 0x74 */

void screenSprBuild(ScreenSpr *spr);
void screenSprListInit(void);
void backdropListInit(void);
void backdropLink(Backdrop *node);
void screenSprUnlink(ScreenSpr *node);
void screenSprLink(ScreenSpr *node);
void sprListInit(void);
void sprLink(Spr *node, Spr *after);
void sprUnlink(Spr *node);
void hudDraw(void);
void screenSprDrawOver(void);
void backdropDrawAll(void);
/* The third argument is UNSIGNED, on two callers' evidence: pclSpawn
 * loads it from an s16 member with `lhu $a2,0xE6($s0)` (0x801B6948) and
 * bulletSetup with `lhu` at 0x801AA464; for an s16 parameter both loads
 * are `lh`. Every other caller passes a literal 0. The definition only
 * stores it (sh), so its own code is the same either way. */
void sprAnimStart(Spr *self, WidgetDesc *desc, u16 life);
Spr *sprDrawList(void);
void sprDrawListFrom(Spr *first);
void backdropPlaceAll(void);
void screenFadeDraw(void);
void screenFadeOut(void);
void screenFadeIn(void);
s32 screenFadeIsOut(void);
void screenFadeSet(s16 r, s16 g, s16 b, s16 fade, s16 arg4);
void debrisInit(void);
void debrisBurst(s32 x, s32 y, s32 count, s32 kind);
/* Returns the slot it claimed, or NULL when all 40 are busy. (screen.c) */
ScreenDebris *debrisSpawn(s32 x, s32 y, f32 velX, f32 velY, s32 kind, s32 force);
void debrisUpdateAll(void);
void debrisUpdate(ScreenDebris *p);
void debrisFree(void);

extern ListB gScreenSprs;
extern Fog gFog;
extern u8 gShowPadSprites;
extern u8 gHubBackdropTint[8][4];
/* The three lines setFlythru prints (cameo.c); screen.c pulses their alpha. */
extern TextEntry *gFlythruLine0;
extern TextEntry *gFlythruLine1;
extern TextEntry *gFlythruLine2;

/* The list of sprites (SprList, include/screen.h). Four files. */
extern SprList gSprs;

#endif /* SCREEN_H */

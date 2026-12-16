#ifndef _SP_H_
#define _SP_H_

/* PR/sp.h -- the public header of the N64 SDK's sprite library.
 *
 * The SDK's own sources spell the include as <sp.h>; this repository keeps
 * SDK headers under lib/libultra/include/PR/, as lib/libultra/src/io/*.c already do with
 * <PR/os_internal.h>, so it is reached as <PR/sp.h> here.
 *
 * WHAT IS RECOVERED AND WHAT IS NAMED. Every offset, width and size below is
 * read out of this ROM -- lib/libultra/src/sp/sprite.c touches all of them, and
 * src/game/screen.c embeds a Sprite at +0x28 of its own object, which pins
 * the total size at 0x44. The NAMES are the sprite library's documented
 * public interface (spDraw, spInit, SP_HIDDEN, ...), which a linked ROM
 * cannot carry; they are taken from the SDK's published API and every one of
 * them is checked against what the ROM's code does with the field or flag.
 * Where a name could not be checked that way it is called out below.
 *
 * Pointer TARGET types are not recoverable at all -- the ROM only shows a
 * 4-byte load -- so Bitmap.buf and Sprite.LUT are spelled as the generic
 * pointers the library treats them as.
 */

#include "common.h"
#include <PR/gbi.h>

/* --- Sprite.attr ---------------------------------------------------------
 * Ten of these eleven bits are confirmed by what lib/libultra/src/sp/sprite.c does when
 * the bit is set; the confirming behaviour is named after each. SP_OVERLAP is
 * the exception: bit 0x40 is never tested anywhere in this object, so its
 * value here rests on the published flag order alone. */
#define SP_TRANSPARENT  0x0001  /* spDraw selects the XLU render mode        */
#define SP_CUTOUT       0x0002  /* spDraw enables the alpha compare          */
#define SP_HIDDEN       0x0004  /* spDraw returns NULL without emitting      */
#define SP_Z            0x0008  /* spDraw emits a primitive-depth command    */
#define SP_SCALE        0x0010  /* spDraw honours scalex/scaley, else 1.0    */
#define SP_FASTCOPY     0x0020  /* spDraw switches the RDP into copy mode    */
#define SP_OVERLAP      0x0040  /* never tested in this object -- see above  */
#define SP_TEXSHIFT     0x0080  /* spDraw biases s/t by half a texel         */
#define SP_FRACPOS      0x0100  /* spDraw adds Sprite.frac_s / frac_t        */
#define SP_TEXSHUF      0x0200  /* drawbitmap takes the whole-image load path*/
#define SP_EXTERN       0x0400  /* spDraw's caller owns the RDP attr state   */

/* One tile of a sprite's image. Size 0x10; sprites hold an array of
 * Sprite.nbitmaps of them, walked with ++ by spDraw. */
typedef struct Bitmap {
    /* 0x00 */ s16 width;         /* tile width in texels, <= 0 ends the walk */
    /* 0x02 */ s16 width_img;     /* stride of the source image               */
    /* 0x04 */ s16 s;             /* tile origin within the source image      */
    /* 0x06 */ s16 t;
    /* 0x08 */ void *buf;         /* texel data; NULL skips the tile          */
    /* 0x0C */ s16 actualHeight;  /* 0 means "use Sprite.bmheight"            */
    /* 0x0E */ s16 LUToffset;
} Bitmap; /* 0x10 */

typedef struct Sprite {
    /* 0x00 */ s16 x;             /* screen position of the top-left corner   */
    /* 0x02 */ s16 y;
    /* 0x04 */ s16 width;         /* extent in texels, before scaling         */
    /* 0x06 */ s16 height;
    /* 0x08 */ f32 scalex;        /* applied only under SP_SCALE              */
    /* 0x0C */ f32 scaley;
    /* 0x10 */ s16 expx;          /* per-tile screen-space expansion          */
    /* 0x12 */ s16 expy;
    /* 0x14 */ u16 attr;          /* the SP_* bits above                      */
    /* 0x16 */ s16 zdepth;        /* emitted under SP_Z                       */
    /* 0x18 */ u8  red;
    /* 0x19 */ u8  green;
    /* 0x1A */ u8  blue;
    /* 0x1B */ u8  alpha;
    /* 0x1C */ s16 startTLUT;     /* first palette entry, in TMEM             */
    /* 0x1E */ s16 nTLUT;         /* palette entry count                      */
    /* 0x20 */ void *LUT;
    /* 0x24 */ s16 istart;        /* not touched by this object               */
    /* 0x26 */ s16 istep;         /* not touched by this object               */
    /* 0x28 */ s16 nbitmaps;      /* length of the bitmap array               */
    /* 0x2A */ s16 ndisplist;     /* capacity of rsp_dl, the assert's bound   */
    /* 0x2C */ s16 bmheight;      /* tile height in texels                    */
    /* 0x2E */ s16 bmHreal;       /* source-image height, used by drawbitmap  */
    /* 0x30 */ u8  bmfmt;         /* G_IM_FMT_*                               */
    /* 0x31 */ u8  bmsiz;         /* G_IM_SIZ_*, the switch in drawbitmap     */
    /* 0x32 */ s16 pad32;         /* alignment before the pointer at 0x34     */
    /* 0x34 */ Bitmap *bitmap;
    /* 0x38 */ Gfx *rsp_dl;       /* the sprite's own display-list buffer     */
    /* 0x3C */ Gfx *rsp_dl_next;  /* where spDraw resumes, NULL for the start */
    /* 0x40 */ s16 frac_s;        /* sub-texel offsets, added under SP_FRACPOS*/
    /* 0x42 */ s16 frac_t;
} Sprite; /* 0x44 */

/* Defined in lib/libultra/src/sp/sprite.c, in this order. */
void spSetAttribute(Sprite *sp, s32 attr);
void spSetZ(Sprite *sp, s32 z);
void spMove(Sprite *sp, s32 x, s32 y);
void spScissor(s32 xmin, s32 xmax, s32 ymin, s32 ymax);
void spInit(Gfx **glistp);
Gfx *spDraw(Sprite *sp);
void spFinish(Gfx **glistp);

/* The rest of the library's public interface: sp/clearattribute.c at
 * 0x801CC030, sp/spscale.c at 0x801CC050 and sp/color.c at 0x801CC010. */
void spClearAttribute(Sprite *sp, s32 attr);
void spScale(Sprite *sp, f32 sx, f32 sy);
void spColor(Sprite *sp, u8 red, u8 green, u8 blue, u8 alpha);

#endif /* _SP_H_ */

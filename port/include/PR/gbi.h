#ifndef _GBI_H_
#define _GBI_H_

/* PR/gbi.h (PC port) -- the tracked F3DEX command surface with native
 * 16-byte Gfx commands whose address operands are host pointers.
 *
 * PR/gbi.h -- the graphics binary interface: the RSP/RDP command bytes, the
 * records the RSP reads, and the macros that pack display-list commands.
 *
 * The game was written against the SDK's gbi.h (F3DEX 1.x era), so its
 * display-list code is spelled with the SDK's macro names and argument
 * shapes (owner ruling of 2026-12-11). The macros cannot be recovered from a
 * linked ROM -- only the words they produced survive -- so the ones here are
 * written from the documented command layouts (F3DEX's word formats as the
 * n64brew wiki and the open re-implementations describe them), not copied
 * from the SDK header, and only the commands this ROM builds are present:
 * notes/port/gfx.md lists them. Each dynamic form g*(pkt, ...) writes one
 * command at pkt (evaluated once per command it writes, so a pkt of `p++`
 * steps once per command, as in the SDK); each static form gs*(...) is the
 * same command as an initializer.
 *
 * Gfx is the bare two-word shape (the SDK's `words` member of its union),
 * which is all any display-list producer in this ROM writes through.
 */

#include "common.h"

/* Port GBI: the command stream keeps its two words, but each word is native
 * pointer-sized (16 bytes per command, matching libultraship's F3DGfx).
 * Immediate fields stay in the low 32 bits; pointer operands (matrices,
 * vertices, texture images, display lists) are stored whole. */
typedef struct Gfx {
    /* 0x00 */ uintptr_t w0;
    /* 0x08 */ uintptr_t w1;
} Gfx;

_Static_assert(sizeof(Gfx) == 2 * sizeof(uintptr_t), "port Gfx must be two native words");

/* Pack a 32-bit command word into a native word without sign extension, and
 * widen a host pointer for an address operand. */
#define GP_W32(v) ((uintptr_t)(u32)(v))
#define GP_PTR(p) ((uintptr_t)(p))

/* The command byte of each command (w0 bits 24..31), as the F3DEX
 * microcode (gspF3DEX_fifo, lib/ucode/src/) and the RDP read them, in the
 * SDK's names. The three Sprite2D commands are gspSprite2D's (backdropDraw);
 * two of them share a byte with an F3DEX command. */
#define G_SPNOOP            0x00
#define G_MTX               0x01
#define G_MOVEMEM           0x03
#define G_VTX               0x04
#define G_DL                0x06
#define G_SPRITE2D_BASE     0x09
#define G_TRI2              0xb1
#define G_MODIFYVTX         0xb2
#define G_RDPHALF_2         0xb3
#define G_RDPHALF_1         0xb4
#define G_QUAD              0xb5
#define G_CLEARGEOMETRYMODE 0xb6
#define G_SETGEOMETRYMODE   0xb7
#define G_ENDDL             0xb8
#define G_SETOTHERMODE_L    0xb9
#define G_SETOTHERMODE_H    0xba
#define G_TEXTURE           0xbb
#define G_MOVEWORD          0xbc
#define G_POPMTX            0xbd
#define G_CULLDL            0xbe
#define G_TRI1              0xbf
#define G_NOOP              0xc0

#define G_SPRITE2D_DRAW      0xbd
#define G_SPRITE2D_SCALEFLIP 0xbe
#define G_TEXRECT           0xe4
#define G_TEXRECTFLIP       0xe5
#define G_RDPLOADSYNC       0xe6
#define G_RDPPIPESYNC       0xe7
#define G_RDPTILESYNC       0xe8
#define G_RDPFULLSYNC       0xe9
#define G_SETKEYGB          0xea
#define G_SETKEYR           0xeb
#define G_SETCONVERT        0xec
#define G_SETSCISSOR        0xed
#define G_SETPRIMDEPTH      0xee
#define G_RDPSETOTHERMODE   0xef
#define G_LOADTLUT          0xf0
#define G_SETTILESIZE       0xf2
#define G_LOADBLOCK         0xf3
#define G_LOADTILE          0xf4
#define G_SETTILE           0xf5
#define G_FILLRECT          0xf6
#define G_SETFILLCOLOR      0xf7
#define G_SETFOGCOLOR       0xf8
#define G_SETBLENDCOLOR     0xf9
#define G_SETPRIMCOLOR      0xfa
#define G_SETENVCOLOR       0xfb
#define G_SETCOMBINE        0xfc
#define G_SETTIMG           0xfd
#define G_SETZIMG           0xfe
#define G_SETCIMG           0xff

/* G_SETGEOMETRYMODE / G_CLEARGEOMETRYMODE's word (F3DEX). */
#define G_ZBUFFER            0x00000001
#define G_SHADE              0x00000004
#define G_SHADING_SMOOTH     0x00000200
#define G_CULL_FRONT         0x00001000
#define G_CULL_BACK          0x00002000
#define G_CULL_BOTH          0x00003000
#define G_FOG                0x00010000
#define G_LIGHTING           0x00020000
#define G_TEXTURE_GEN        0x00040000
#define G_TEXTURE_GEN_LINEAR 0x00080000
#define G_LOD                0x00100000
#define G_CLIPPING           0x00800000

/* A texture image's format and texel size (G_SETTIMG, G_SETTILE): the SDK's
 * values. texLoad and sprDrawRect switch on Texture.siz; the sprite
 * library's own copies in lib/libultra/src/sp/sprite.c are identical redefinitions. */
#define G_IM_FMT_RGBA 0
#define G_IM_FMT_YUV  1
#define G_IM_FMT_CI   2
#define G_IM_FMT_IA   3
#define G_IM_FMT_I    4

#define G_IM_SIZ_4b   0
#define G_IM_SIZ_8b   1
#define G_IM_SIZ_16b  2
#define G_IM_SIZ_32b  3

/* Per-size helpers the texture-load macros paste onto a G_IM_SIZ_ name:
 * the size a block load moves texels as, the rounding and shift that turn
 * a texel count into a load count, bytes per texel, and bytes per texel in
 * a TMEM line and in a tile load. */
#define G_IM_SIZ_4b_BYTES        0
#define G_IM_SIZ_4b_TILE_BYTES   G_IM_SIZ_4b_BYTES
#define G_IM_SIZ_4b_LINE_BYTES   G_IM_SIZ_4b_BYTES
#define G_IM_SIZ_8b_BYTES        1
#define G_IM_SIZ_8b_TILE_BYTES   G_IM_SIZ_8b_BYTES
#define G_IM_SIZ_8b_LINE_BYTES   G_IM_SIZ_8b_BYTES
#define G_IM_SIZ_16b_BYTES       2
#define G_IM_SIZ_16b_TILE_BYTES  G_IM_SIZ_16b_BYTES
#define G_IM_SIZ_16b_LINE_BYTES  G_IM_SIZ_16b_BYTES
#define G_IM_SIZ_32b_BYTES       4
#define G_IM_SIZ_32b_TILE_BYTES  2
#define G_IM_SIZ_32b_LINE_BYTES  2

#define G_IM_SIZ_4b_LOAD_BLOCK   G_IM_SIZ_16b
#define G_IM_SIZ_8b_LOAD_BLOCK   G_IM_SIZ_16b
#define G_IM_SIZ_16b_LOAD_BLOCK  G_IM_SIZ_16b
#define G_IM_SIZ_32b_LOAD_BLOCK  G_IM_SIZ_32b

#define G_IM_SIZ_4b_SHIFT        2
#define G_IM_SIZ_8b_SHIFT        1
#define G_IM_SIZ_16b_SHIFT       0
#define G_IM_SIZ_32b_SHIFT       0

#define G_IM_SIZ_4b_INCR         3
#define G_IM_SIZ_8b_INCR         1
#define G_IM_SIZ_16b_INCR        0
#define G_IM_SIZ_32b_INCR        0

/* Tile descriptors and their wrap modes (G_SETTILE w1). */
#define G_TX_LOADTILE   7
#define G_TX_RENDERTILE 0

#define G_TX_NOMIRROR   0
#define G_TX_WRAP       0
#define G_TX_MIRROR     0x1
#define G_TX_CLAMP      0x2
#define G_TX_NOMASK     0
#define G_TX_NOLOD      0

/* Fixed-point formats: tile coordinates are 10.2, a block load's dxt is
 * 1.11, and one block load moves at most 2048 texels (RCP 2.0). */
#define G_TEXTURE_IMAGE_FRAC 2
#define G_TX_DXT_FRAC        11
#define G_TX_LDBLK_MAX_TXL   2047

#define G_ON  1
#define G_OFF 0

/* G_MTX's parameter byte. */
#define G_MTX_MODELVIEW  0x00
#define G_MTX_PROJECTION 0x01
#define G_MTX_MUL        0x00
#define G_MTX_LOAD       0x02
#define G_MTX_NOPUSH     0x00
#define G_MTX_PUSH       0x04

/* G_DL's parameter byte: call (push the return address) or branch. */
#define G_DL_PUSH   0x00
#define G_DL_NOPUSH 0x01

/* G_MOVEMEM's destination byte (F3DEX): the viewport, then the lights,
 * each two units on from the last. */
#define G_MV_VIEWPORT 0x80
#define G_MV_LOOKATY  0x82
#define G_MV_LOOKATX  0x84
#define G_MV_L0       0x86

/* G_MOVEWORD's index (w0 bits 0..7) and offset (bits 8..23). */
#define G_MW_MATRIX     0x00
#define G_MW_NUMLIGHT   0x02
#define G_MW_CLIP       0x04
#define G_MW_SEGMENT    0x06
#define G_MW_FOG        0x08
#define G_MW_LIGHTCOL   0x0a
#define G_MW_POINTS     0x0c
#define G_MW_PERSPNORM  0x0e

#define G_MWO_NUMLIGHT  0x00
#define G_MWO_CLIP_RNX  0x04
#define G_MWO_CLIP_RNY  0x0c
#define G_MWO_CLIP_RPX  0x14
#define G_MWO_CLIP_RPY  0x1c
#define G_MWO_FOG       0x00

/* The word F3DEX takes for its light count: 32 bytes per light, the
 * ambient one included, with the top bit set. */
#define NUML(n) (((n) + 1) * 32 + 0x80000000)

/* The clip ratios gSPClipRatio sets: the negative and positive frustum
 * bounds for each ratio. */
#define FRUSTRATIO_1 1
#define FRUSTRATIO_2 2
#define FRUSTRATIO_3 3
#define FRUSTRATIO_4 4
#define FRUSTRATIO_5 5
#define FRUSTRATIO_6 6

#define FR_NEG_FRUSTRATIO_1 0x00000001
#define FR_POS_FRUSTRATIO_1 0x0000ffff
#define FR_NEG_FRUSTRATIO_2 0x00000002
#define FR_POS_FRUSTRATIO_2 0x0000fffe
#define FR_NEG_FRUSTRATIO_3 0x00000003
#define FR_POS_FRUSTRATIO_3 0x0000fffd
#define FR_NEG_FRUSTRATIO_4 0x00000004
#define FR_POS_FRUSTRATIO_4 0x0000fffc
#define FR_NEG_FRUSTRATIO_5 0x00000005
#define FR_POS_FRUSTRATIO_5 0x0000fffb
#define FR_NEG_FRUSTRATIO_6 0x00000006
#define FR_POS_FRUSTRATIO_6 0x0000fffa

/* The other-mode fields: each field's shift in its word (G_SETOTHERMODE_L
 * or _H), then its values, already shifted. */
#define G_MDSFT_ALPHACOMPARE 0
#define G_MDSFT_ZSRCSEL      2
#define G_MDSFT_RENDERMODE   3

#define G_MDSFT_ALPHADITHER  4
#define G_MDSFT_RGBDITHER    6
#define G_MDSFT_COMBKEY      8
#define G_MDSFT_TEXTCONV     9
#define G_MDSFT_TEXTFILT     12
#define G_MDSFT_TEXTLUT      14
#define G_MDSFT_TEXTLOD      16
#define G_MDSFT_TEXTDETAIL   17
#define G_MDSFT_TEXTPERSP    19
#define G_MDSFT_CYCLETYPE    20
#define G_MDSFT_PIPELINE     23

#define G_PM_1PRIMITIVE (1 << G_MDSFT_PIPELINE)
#define G_PM_NPRIMITIVE (0 << G_MDSFT_PIPELINE)

#define G_CYC_1CYCLE (0 << G_MDSFT_CYCLETYPE)
#define G_CYC_2CYCLE (1 << G_MDSFT_CYCLETYPE)
#define G_CYC_COPY   (2 << G_MDSFT_CYCLETYPE)
#define G_CYC_FILL   (3 << G_MDSFT_CYCLETYPE)

#define G_TP_NONE  (0 << G_MDSFT_TEXTPERSP)
#define G_TP_PERSP (1 << G_MDSFT_TEXTPERSP)

#define G_TD_CLAMP   (0 << G_MDSFT_TEXTDETAIL)
#define G_TD_SHARPEN (1 << G_MDSFT_TEXTDETAIL)
#define G_TD_DETAIL  (2 << G_MDSFT_TEXTDETAIL)

#define G_TL_TILE (0 << G_MDSFT_TEXTLOD)
#define G_TL_LOD  (1 << G_MDSFT_TEXTLOD)

#define G_TT_NONE   (0 << G_MDSFT_TEXTLUT)
#define G_TT_RGBA16 (2 << G_MDSFT_TEXTLUT)
#define G_TT_IA16   (3 << G_MDSFT_TEXTLUT)

#define G_TF_POINT   (0 << G_MDSFT_TEXTFILT)
#define G_TF_AVERAGE (3 << G_MDSFT_TEXTFILT)
#define G_TF_BILERP  (2 << G_MDSFT_TEXTFILT)

#define G_TC_CONV     (0 << G_MDSFT_TEXTCONV)
#define G_TC_FILTCONV (5 << G_MDSFT_TEXTCONV)
#define G_TC_FILT     (6 << G_MDSFT_TEXTCONV)

#define G_CK_NONE (0 << G_MDSFT_COMBKEY)
#define G_CK_KEY  (1 << G_MDSFT_COMBKEY)

#define G_CD_MAGICSQ (0 << G_MDSFT_RGBDITHER)
#define G_CD_BAYER   (1 << G_MDSFT_RGBDITHER)
#define G_CD_NOISE   (2 << G_MDSFT_RGBDITHER)
#define G_CD_DISABLE (3 << G_MDSFT_RGBDITHER)

#define G_AC_NONE      (0 << G_MDSFT_ALPHACOMPARE)
#define G_AC_THRESHOLD (1 << G_MDSFT_ALPHACOMPARE)
#define G_AC_DITHER    (3 << G_MDSFT_ALPHACOMPARE)

#define G_ZS_PIXEL (0 << G_MDSFT_ZSRCSEL)
#define G_ZS_PRIM  (1 << G_MDSFT_ZSRCSEL)

/* The render mode (G_SETOTHERMODE_L bits 3..31): the coverage and depth
 * flags in the low 16 bits, and each cycle's blender inputs above them --
 * p*a + m*b, four 2-bit selectors per cycle, the first cycle's at bits
 * 30/26/22/18 and the second's two below each. */
#define AA_EN         0x8
#define Z_CMP         0x10
#define Z_UPD         0x20
#define IM_RD         0x40
#define CLR_ON_CVG    0x80
#define CVG_DST_CLAMP 0
#define CVG_DST_WRAP  0x100
#define CVG_DST_FULL  0x200
#define CVG_DST_SAVE  0x300
#define ZMODE_OPA     0
#define ZMODE_INTER   0x400
#define ZMODE_XLU     0x800
#define ZMODE_DEC     0xc00
#define CVG_X_ALPHA   0x1000
#define ALPHA_CVG_SEL 0x2000
#define FORCE_BL      0x4000
#define TEX_EDGE      0x0000

#define G_BL_CLR_IN  0
#define G_BL_CLR_MEM 1
#define G_BL_CLR_BL  2
#define G_BL_CLR_FOG 3
#define G_BL_1MA     0
#define G_BL_A_MEM   1
#define G_BL_A_IN    0
#define G_BL_A_FOG   1
#define G_BL_A_SHADE 2
#define G_BL_1       2
#define G_BL_0       3

#define GBL_c1(m1a, m1b, m2a, m2b) \
    ((m1a) << 30 | (m1b) << 26 | (m2a) << 22 | (m2b) << 18)
#define GBL_c2(m1a, m1b, m2a, m2b) \
    ((m1a) << 28 | (m1b) << 24 | (m2a) << 20 | (m2b) << 16)

/* The render modes the game sets, each for either cycle (clk 1 or 2). */
#define RM_AA_ZB_OPA_SURF(clk) \
    AA_EN | Z_CMP | Z_UPD | IM_RD | CVG_DST_CLAMP | ZMODE_OPA | ALPHA_CVG_SEL | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_RA_ZB_OPA_SURF(clk) \
    AA_EN | Z_CMP | Z_UPD | CVG_DST_CLAMP | ZMODE_OPA | ALPHA_CVG_SEL | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_AA_ZB_XLU_SURF(clk) \
    AA_EN | Z_CMP | IM_RD | CVG_DST_WRAP | CLR_ON_CVG | FORCE_BL | ZMODE_XLU | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA)
#define RM_AA_ZB_TEX_EDGE(clk) \
    AA_EN | Z_CMP | Z_UPD | IM_RD | CVG_DST_CLAMP | CVG_X_ALPHA | ALPHA_CVG_SEL | \
    ZMODE_OPA | TEX_EDGE | GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_AA_OPA_SURF(clk) \
    AA_EN | IM_RD | CVG_DST_CLAMP | ZMODE_OPA | ALPHA_CVG_SEL | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_RA_OPA_SURF(clk) \
    AA_EN | CVG_DST_CLAMP | ZMODE_OPA | ALPHA_CVG_SEL | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_AA_XLU_SURF(clk) \
    AA_EN | IM_RD | CVG_DST_WRAP | CLR_ON_CVG | FORCE_BL | ZMODE_OPA | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA)
#define RM_AA_TEX_EDGE(clk) \
    AA_EN | IM_RD | CVG_DST_CLAMP | CVG_X_ALPHA | ALPHA_CVG_SEL | ZMODE_OPA | \
    TEX_EDGE | GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_ZB_OPA_SURF(clk) \
    Z_CMP | Z_UPD | CVG_DST_FULL | ALPHA_CVG_SEL | ZMODE_OPA | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_A_MEM)
#define RM_ZB_XLU_SURF(clk) \
    Z_CMP | IM_RD | CVG_DST_FULL | FORCE_BL | ZMODE_XLU | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA)
#define RM_ZB_CLD_SURF(clk) \
    Z_CMP | IM_RD | CVG_DST_SAVE | FORCE_BL | ZMODE_XLU | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA)
#define RM_OPA_SURF(clk) \
    CVG_DST_CLAMP | FORCE_BL | ZMODE_OPA | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1)
#define RM_XLU_SURF(clk) \
    IM_RD | CVG_DST_FULL | FORCE_BL | ZMODE_OPA | \
    GBL_c##clk(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA)
#define RM_TEX_EDGE(clk) \
    CVG_DST_CLAMP | CVG_X_ALPHA | ALPHA_CVG_SEL | FORCE_BL | ZMODE_OPA | TEX_EDGE | \
    AA_EN | GBL_c##clk(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1)

#define G_RM_AA_ZB_OPA_SURF  RM_AA_ZB_OPA_SURF(1)
#define G_RM_AA_ZB_OPA_SURF2 RM_AA_ZB_OPA_SURF(2)
#define G_RM_RA_ZB_OPA_SURF  RM_RA_ZB_OPA_SURF(1)
#define G_RM_RA_ZB_OPA_SURF2 RM_RA_ZB_OPA_SURF(2)
#define G_RM_AA_ZB_XLU_SURF  RM_AA_ZB_XLU_SURF(1)
#define G_RM_AA_ZB_XLU_SURF2 RM_AA_ZB_XLU_SURF(2)
#define G_RM_AA_ZB_TEX_EDGE  RM_AA_ZB_TEX_EDGE(1)
#define G_RM_AA_ZB_TEX_EDGE2 RM_AA_ZB_TEX_EDGE(2)
#define G_RM_AA_OPA_SURF     RM_AA_OPA_SURF(1)
#define G_RM_AA_OPA_SURF2    RM_AA_OPA_SURF(2)
#define G_RM_RA_OPA_SURF     RM_RA_OPA_SURF(1)
#define G_RM_RA_OPA_SURF2    RM_RA_OPA_SURF(2)
#define G_RM_AA_XLU_SURF     RM_AA_XLU_SURF(1)
#define G_RM_AA_XLU_SURF2    RM_AA_XLU_SURF(2)
#define G_RM_AA_TEX_EDGE     RM_AA_TEX_EDGE(1)
#define G_RM_AA_TEX_EDGE2    RM_AA_TEX_EDGE(2)
#define G_RM_ZB_OPA_SURF     RM_ZB_OPA_SURF(1)
#define G_RM_ZB_OPA_SURF2    RM_ZB_OPA_SURF(2)
#define G_RM_ZB_XLU_SURF     RM_ZB_XLU_SURF(1)
#define G_RM_ZB_XLU_SURF2    RM_ZB_XLU_SURF(2)
#define G_RM_ZB_CLD_SURF     RM_ZB_CLD_SURF(1)
#define G_RM_ZB_CLD_SURF2    RM_ZB_CLD_SURF(2)
#define G_RM_OPA_SURF        RM_OPA_SURF(1)
#define G_RM_OPA_SURF2       RM_OPA_SURF(2)
#define G_RM_XLU_SURF        RM_XLU_SURF(1)
#define G_RM_XLU_SURF2       RM_XLU_SURF(2)
#define G_RM_TEX_EDGE        RM_TEX_EDGE(1)
#define G_RM_TEX_EDGE2       RM_TEX_EDGE(2)

/* First-cycle modes that only blend in the fog colour, ahead of a
 * second-cycle mode; and the pass-through. */
#define G_RM_FOG_SHADE_A GBL_c1(G_BL_CLR_FOG, G_BL_A_SHADE, G_BL_CLR_IN, G_BL_1MA)
#define G_RM_FOG_PRIM_A  GBL_c1(G_BL_CLR_FOG, G_BL_A_FOG, G_BL_CLR_IN, G_BL_1MA)
#define G_RM_PASS        GBL_c1(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1)

/* The colour combiner (G_SETCOMBINE): (a - b) * c + d per cycle, for colour
 * and for alpha, each input a selector. */
#define G_CCMUX_COMBINED        0
#define G_CCMUX_TEXEL0          1
#define G_CCMUX_TEXEL1          2
#define G_CCMUX_PRIMITIVE       3
#define G_CCMUX_SHADE           4
#define G_CCMUX_ENVIRONMENT     5
#define G_CCMUX_CENTER          6
#define G_CCMUX_SCALE           6
#define G_CCMUX_COMBINED_ALPHA  7
#define G_CCMUX_TEXEL0_ALPHA    8
#define G_CCMUX_TEXEL1_ALPHA    9
#define G_CCMUX_PRIMITIVE_ALPHA 10
#define G_CCMUX_SHADE_ALPHA     11
#define G_CCMUX_ENV_ALPHA       12
#define G_CCMUX_LOD_FRACTION    13
#define G_CCMUX_PRIM_LOD_FRAC   14
#define G_CCMUX_NOISE           7
#define G_CCMUX_K4              7
#define G_CCMUX_K5              15
#define G_CCMUX_1               6
#define G_CCMUX_0               31

#define G_ACMUX_COMBINED      0
#define G_ACMUX_TEXEL0        1
#define G_ACMUX_TEXEL1        2
#define G_ACMUX_PRIMITIVE     3
#define G_ACMUX_SHADE         4
#define G_ACMUX_ENVIRONMENT   5
#define G_ACMUX_LOD_FRACTION  0
#define G_ACMUX_PRIM_LOD_FRAC 6
#define G_ACMUX_1             6
#define G_ACMUX_0             7

/* The combine modes the game sets, as the four colour then the four alpha
 * inputs of one cycle; gDPSetCombineMode takes one for each cycle. */
#define G_CC_PRIMITIVE        0, 0, 0, PRIMITIVE, 0, 0, 0, PRIMITIVE
#define G_CC_SHADE            0, 0, 0, SHADE, 0, 0, 0, SHADE
#define G_CC_MODULATEI        TEXEL0, 0, SHADE, 0, 0, 0, 0, SHADE
#define G_CC_MODULATEIA       TEXEL0, 0, SHADE, 0, TEXEL0, 0, SHADE, 0
#define G_CC_MODULATEIDECALA  TEXEL0, 0, SHADE, 0, 0, 0, 0, TEXEL0
#define G_CC_MODULATERGB      G_CC_MODULATEI
#define G_CC_MODULATERGBA     G_CC_MODULATEIA
#define G_CC_MODULATERGBDECALA G_CC_MODULATEIDECALA
#define G_CC_MODULATEIA_PRIM  TEXEL0, 0, PRIMITIVE, 0, TEXEL0, 0, PRIMITIVE, 0
#define G_CC_MODULATERGBA_PRIM G_CC_MODULATEIA_PRIM
#define G_CC_DECALRGB         0, 0, 0, TEXEL0, 0, 0, 0, SHADE
#define G_CC_TRILERP          TEXEL1, TEXEL0, LOD_FRACTION, TEXEL0, TEXEL1, TEXEL0, LOD_FRACTION, TEXEL0
#define G_CC_PASS2            0, 0, 0, COMBINED, 0, 0, 0, COMBINED
#define G_CC_MODULATEI2       COMBINED, 0, SHADE, 0, 0, 0, 0, SHADE
#define G_CC_MODULATERGB2     G_CC_MODULATEI2
#define G_CC_DECALRGB2        0, 0, 0, COMBINED, 0, 0, 0, SHADE

/* G_SETSCISSOR's interlace mode. */
#define G_SC_NON_INTERLACE  0
#define G_SC_ODD_INTERLACE  3
#define G_SC_EVEN_INTERLACE 2

/* One RSP vertex: position, flag, texture coordinates, colour (G_VTX loads
 * them, 0x10 bytes each). texbank.c, objbank.c and
 * light.c fill them member by member; a Footprint carries four.
 *
 * The union's alignment member is the SDK's and is not decoration:
 * worldobj.c copies vertices whole, and each copy is four word moves,
 * which move_by_pieces only emits for an object aligned to 4 or more -- the
 * members alone are 2-aligned and would be copied as eight halfwords. */
typedef struct Vtx_t {
    /* 0x00 */ s16 ob[3];
    /* 0x06 */ u16 flag;
    /* 0x08 */ s16 tc[2];
    /* 0x0C */ u8  cn[4];
} Vtx_t; /* 0x10 */

typedef union Vtx {
    Vtx_t v;
    long long int force_structure_alignment;
} Vtx;

/* The lighting records the RSP reads (G_MOVEMEM): a directional light and
 * the ambient one, each a colour and its copy, the light with a direction.
 * light.c builds the frame's lights in them.
 * The SDK's long long alignment: light.c had spelled the unions with
 * s32 fillers (4-aligned), and every object is byte-identical either way
 * (measured, all 182); the objects of these types the ROM has are 8-aligned
 * anyway (0x80297C38, 0x802991A0, 0x802988C0). */
typedef struct {
    /* 0x00 */ u8 col[3];
    /* 0x03 */ s8 pad1;
    /* 0x04 */ u8 colc[3];
    /* 0x07 */ s8 pad2;
    /* 0x08 */ s8 dir[3];
    /* 0x0B */ s8 pad3;
} Light_t;

typedef union {
    Light_t l;
    long long int force_structure_alignment[2];
} Light;

typedef struct {
    /* 0x00 */ u8 col[3];
    /* 0x03 */ s8 pad1;
    /* 0x04 */ u8 colc[3];
    /* 0x07 */ s8 pad2;
} Ambient_t;

typedef union {
    Ambient_t l;
    long long int force_structure_alignment[1];
} Ambient;

/* Mtx is the RSP's fixed-point matrix -- 16 s15.16 values split into an
 * all-integer half and an all-fraction half, which is exactly what guMtxF2L
 * (0x801C5300) builds with its 0xFFFF0000 mask and its two walking pointers
 * 0x20 apart. */
typedef s32 Mtx_t[4][4];

typedef union {
    Mtx_t m;
    long long int force_structure_alignment;
} Mtx;



/* gu/lookathil.c writes these byte by byte: dir[0..2] at +0x8/+0x9/+0xA
 * (the six sb+c.lt.s sites 0x801C4F18-0x801C4FE4) and the second light's
 * dir at +0x18/+0x19/+0x1A, so each Light is 0x10, the union's alignment
 * padding the twelve bytes of members; the literal 0x80 lands on the two
 * col/colc second bytes (one addiu $v0,$zero,0x80 feeds four sb's through
 * cse). LookAt is the pair. Hilite's four ints are the sw/swc1 pair every
 * half-angle branch writes (+0x0/+0x4 first light, +0x8/+0xC second). */
typedef struct {
    Light l[2];
} LookAt;

typedef struct {
    int x1, y1, x2, y2;
} Hilite_t;

typedef union {
    Hilite_t h;
    s32 force_structure_alignment[4];
} Hilite;

/* The viewport G_MOVEMEM loads: scale and translation, x/y/z and a pad,
 * in 14.2 fixed point. */
typedef struct {
    /* 0x00 */ s16 vscale[4];
    /* 0x08 */ s16 vtrans[4];
} Vp_t;

typedef union {
    Vp_t vp;
    long long int force_structure_alignment;
} Vp;

/* The sprite record gspSprite2D reads at G_SPRITE2D_BASE (0x18 bytes):
 * the image and palette, the stride and the sub-image's size, its format
 * and texel size, and its offset into the image. */
typedef struct {
    /* 0x00 */ void *SourceImagePointer;
    /* 0x04 */ void *TlutPointer;
    /* 0x08 */ s16 Stride;
    /* 0x0A */ s16 SubImageWidth;
    /* 0x0C */ s16 SubImageHeight;
    /* 0x0E */ s8 SourceImageType;
    /* 0x0F */ s8 SourceImageBitSize;
    /* 0x10 */ s16 SourceImageOffsetS;
    /* 0x12 */ s16 SourceImageOffsetT;
} uSprite_t;

typedef union {
    uSprite_t s;
    long long int force_structure_alignment[3];
} uSprite;

/* ---- Packing ---------------------------------------------------------- */

/* A field of w bits placed at bit s (_SHIFTL), or read from bit s
 * (_SHIFTR). The value is masked to its width first. */
#define _SHIFTL(v, s, w) \
    ((unsigned int) (((unsigned int)(v) & ((0x01 << (w)) - 1)) << (s)))
#define _SHIFTR(v, s, w) \
    ((unsigned int) (((unsigned int)(v) >> (s)) & ((0x01 << (w)) - 1)))

#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

/* A 16-bit RGBA5551 pixel (fill colours are two of them). */
#define GPACK_RGBA5551(r, g, b, a) \
    ((((r) << 8) & 0xf800) | (((g) << 3) & 0x7c0) | (((b) >> 2) & 0x3e) | ((a) & 0x1))

/* ---- Building blocks ---------------------------------------------------
 * The command shapes the named macros below are made of. */

/* A command with an address in w1: a parameter byte and a 16-bit length
 * below the command byte. */
#define gDma1p(pkt, c, s, l, p)                                             \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = GP_W32(_SHIFTL((c), 24, 8) | _SHIFTL((p), 16, 8) | _SHIFTL((l), 0, 16)); \
    _g->w1 = GP_PTR(s);                                                     \
}
#define gsDma1p(c, s, l, p) \
    { GP_W32(_SHIFTL((c), 24, 8) | _SHIFTL((p), 16, 8) | _SHIFTL((l), 0, 16)), GP_PTR(s) }

/* A command byte and nothing else in w0; w1 is the operand. */
#define gImmp1(pkt, c, p0)                                                  \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = GP_W32(_SHIFTL((c), 24, 8));                                   \
    _g->w1 = GP_W32(p0);                                                    \
}
#define gsImmp1(c, p0) { GP_W32(_SHIFTL((c), 24, 8)), GP_W32(p0) }

/* w0 carries a 16-bit and an 8-bit parameter below the command byte. */
#define gImmp21(pkt, c, p0, p1, dat)                                        \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = GP_W32(_SHIFTL((c), 24, 8) | _SHIFTL((p0), 8, 16) | _SHIFTL((p1), 0, 8)); \
    _g->w1 = GP_W32(dat);                                                   \
}
#define gsImmp21(c, p0, p1, dat) \
    { GP_W32(_SHIFTL((c), 24, 8) | _SHIFTL((p0), 8, 16) | _SHIFTL((p1), 0, 8)), GP_W32(dat) }

/* G_MOVEWORD: one word into the RSP's state, at index and offset. */
#define gMoveWd(pkt, index, offset, data) \
    gImmp21((pkt), G_MOVEWORD, (offset), (index), (data))
#define gsMoveWd(index, offset, data) \
    gsImmp21(G_MOVEWORD, (offset), (index), (data))

/* An RDP command with no operands. */
#define gDPNoParam(pkt, cmd)                                                \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL((cmd), 24, 8);                                         \
    _g->w1 = 0;                                                             \
}
#define gsDPNoParam(cmd) { _SHIFTL((cmd), 24, 8), 0 }

/* An image address (colour, depth or texture): format, texel size and
 * width in texels below the command byte. */
#define gSetImage(pkt, cmd, fmt, siz, width, i)                             \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = GP_W32(_SHIFTL((cmd), 24, 8) | _SHIFTL((fmt), 21, 3) |         \
             _SHIFTL((siz), 19, 2) | _SHIFTL((width) - 1, 0, 12));          \
    _g->w1 = GP_PTR(i);                                                     \
}
#define gsSetImage(cmd, fmt, siz, width, i)                                 \
    { GP_W32(_SHIFTL((cmd), 24, 8) | _SHIFTL((fmt), 21, 3) |                \
      _SHIFTL((siz), 19, 2) | _SHIFTL((width) - 1, 0, 12)),                 \
      GP_PTR(i) }

/* An RDP colour register: the colour is the whole of w1. */
#define gDPSetColor(pkt, c, d)                                              \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = GP_W32(_SHIFTL((c), 24, 8));                                   \
    _g->w1 = GP_W32(d);                                                     \
}
#define gsDPSetColor(c, d) { GP_W32(_SHIFTL((c), 24, 8)), GP_W32(d) }

#define DPRGBColor(pkt, cmd, r, g, b, a)                                    \
    gDPSetColor((pkt), (cmd), _SHIFTL((r), 24, 8) | _SHIFTL((g), 16, 8) |   \
                              _SHIFTL((b), 8, 8) | _SHIFTL((a), 0, 8))
#define sDPRGBColor(cmd, r, g, b, a)                                        \
    gsDPSetColor((cmd), _SHIFTL((r), 24, 8) | _SHIFTL((g), 16, 8) |         \
                        _SHIFTL((b), 8, 8) | _SHIFTL((a), 0, 8))

/* A tile command with two corners: (uls, ult) in w0, the tile and (lrs,
 * lrt) in w1, 12 bits each. */
#define gDPLoadTileGeneric(pkt, c, tile, uls, ult, lrs, lrt)                \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL((c), 24, 8) | _SHIFTL((uls), 12, 12) |                 \
             _SHIFTL((ult), 0, 12);                                         \
    _g->w1 = _SHIFTL((tile), 24, 3) | _SHIFTL((lrs), 12, 12) |              \
             _SHIFTL((lrt), 0, 12);                                         \
}
#define gsDPLoadTileGeneric(c, tile, uls, ult, lrs, lrt)                    \
    { _SHIFTL((c), 24, 8) | _SHIFTL((uls), 12, 12) | _SHIFTL((ult), 0, 12), \
      _SHIFTL((tile), 24, 3) | _SHIFTL((lrs), 12, 12) | _SHIFTL((lrt), 0, 12) }

/* ---- RSP: geometry and state ------------------------------------------ */

#define gSPMatrix(pkt, m, p)    gDma1p((pkt), G_MTX, (m), sizeof(Mtx), (p))
#define gsSPMatrix(m, p)        gsDma1p(G_MTX, (m), sizeof(Mtx), (p))

#define gSPPopMatrix(pkt, n)    gImmp1((pkt), G_POPMTX, (n))
#define gsSPPopMatrix(n)        gsImmp1(G_POPMTX, (n))

/* F3DEX: the count above bit 10 and the byte length below it, the first
 * buffer slot (doubled) as the parameter byte. */
#define gSPVertex(pkt, v, n, v0) \
    gDma1p((pkt), G_VTX, (v), ((n) << 10) | (sizeof(Vtx) * (n) - 1), (v0) * 2)
#define gsSPVertex(v, n, v0) \
    gsDma1p(G_VTX, (v), ((n) << 10) | (sizeof(Vtx) * (n) - 1), (v0) * 2)

#define gSPDisplayList(pkt, dl) gDma1p((pkt), G_DL, (dl), 0, G_DL_PUSH)
#define gsSPDisplayList(dl)     gsDma1p(G_DL, (dl), 0, G_DL_PUSH)

#define gSPBranchList(pkt, dl)  gDma1p((pkt), G_DL, (dl), 0, G_DL_NOPUSH)
#define gsSPBranchList(dl)      gsDma1p(G_DL, (dl), 0, G_DL_NOPUSH)

#define gSPEndDisplayList(pkt)  gImmp1((pkt), G_ENDDL, 0)
#define gsSPEndDisplayList()    gsImmp1(G_ENDDL, 0)

#define gSPViewport(pkt, v) \
    gDma1p((pkt), G_MOVEMEM, (v), sizeof(Vp), G_MV_VIEWPORT)
#define gsSPViewport(v) \
    gsDma1p(G_MOVEMEM, (v), sizeof(Vp), G_MV_VIEWPORT)

/* Light n (1-based) of the current set; the ambient light is the one after
 * the last directional light. */
#define gSPLight(pkt, l, n) \
    gDma1p((pkt), G_MOVEMEM, (l), sizeof(Light), ((n) - 1) * 2 + G_MV_L0)
#define gsSPLight(l, n) \
    gsDma1p(G_MOVEMEM, (l), sizeof(Light), ((n) - 1) * 2 + G_MV_L0)

#define gSPNumLights(pkt, n) \
    gMoveWd((pkt), G_MW_NUMLIGHT, G_MWO_NUMLIGHT, NUML(n))
#define gsSPNumLights(n) \
    gsMoveWd(G_MW_NUMLIGHT, G_MWO_NUMLIGHT, NUML(n))

#define gSPPerspNormalize(pkt, s) gMoveWd((pkt), G_MW_PERSPNORM, 0, (s))
#define gsSPPerspNormalize(s)     gsMoveWd(G_MW_PERSPNORM, 0, (s))

/* Four G_MOVEWORDs, one per clip bound. */
#define gSPClipRatio(pkt, r)                                                \
{                                                                           \
    gMoveWd((pkt), G_MW_CLIP, G_MWO_CLIP_RNX, FR_NEG_##r);                  \
    gMoveWd((pkt), G_MW_CLIP, G_MWO_CLIP_RNY, FR_NEG_##r);                  \
    gMoveWd((pkt), G_MW_CLIP, G_MWO_CLIP_RPX, FR_POS_##r);                  \
    gMoveWd((pkt), G_MW_CLIP, G_MWO_CLIP_RPY, FR_POS_##r);                  \
}
#define gsSPClipRatio(r)                                                    \
    gsMoveWd(G_MW_CLIP, G_MWO_CLIP_RNX, FR_NEG_##r),                        \
    gsMoveWd(G_MW_CLIP, G_MWO_CLIP_RNY, FR_NEG_##r),                        \
    gsMoveWd(G_MW_CLIP, G_MWO_CLIP_RPX, FR_POS_##r),                        \
    gsMoveWd(G_MW_CLIP, G_MWO_CLIP_RPY, FR_POS_##r)

/* The fog multiplier and offset for a fog range of min..max (0..1000). */
#define gSPFogPosition(pkt, min, max)                                       \
    gMoveWd((pkt), G_MW_FOG, G_MWO_FOG,                                     \
            _SHIFTL(128000 / ((max) - (min)), 16, 16) |                     \
            _SHIFTL((500 - (min)) * 256 / ((max) - (min)), 0, 16))
#define gsSPFogPosition(min, max)                                           \
    gsMoveWd(G_MW_FOG, G_MWO_FOG,                                           \
             _SHIFTL(128000 / ((max) - (min)), 16, 16) |                    \
             _SHIFTL((500 - (min)) * 256 / ((max) - (min)), 0, 16))

/* F3DEX's G_TEXTURE: mipmap levels, tile and on/off in w0, the s and t
 * scales in w1. */
#define gSPTexture(pkt, s, t, level, tile, on)                              \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_TEXTURE, 24, 8) | _SHIFTL((level), 11, 3) |          \
             _SHIFTL((tile), 8, 3) | _SHIFTL((on), 0, 8);                   \
    _g->w1 = _SHIFTL((s), 16, 16) | _SHIFTL((t), 0, 16);                    \
}
#define gsSPTexture(s, t, level, tile, on)                                  \
    { _SHIFTL(G_TEXTURE, 24, 8) | _SHIFTL((level), 11, 3) |                 \
      _SHIFTL((tile), 8, 3) | _SHIFTL((on), 0, 8),                          \
      _SHIFTL((s), 16, 16) | _SHIFTL((t), 0, 16) }

#define gSPSetGeometryMode(pkt, word)   gImmp1((pkt), G_SETGEOMETRYMODE, (word))
#define gsSPSetGeometryMode(word)       gsImmp1(G_SETGEOMETRYMODE, (word))
#define gSPClearGeometryMode(pkt, word) gImmp1((pkt), G_CLEARGEOMETRYMODE, (word))
#define gsSPClearGeometryMode(word)     gsImmp1(G_CLEARGEOMETRYMODE, (word))

/* One triangle's three buffer slots, doubled, one byte each; flag picks
 * which vertex comes first (it is the flat-shading vertex). */
#define __gsSP1Triangle_w1(v0, v1, v2) \
    (_SHIFTL((v0) * 2, 16, 8) | _SHIFTL((v1) * 2, 8, 8) | _SHIFTL((v2) * 2, 0, 8))
#define __gsSP1Triangle_w1f(v0, v1, v2, flag)                               \
    (((flag) == 0) ? __gsSP1Triangle_w1((v0), (v1), (v2)) :                 \
     ((flag) == 1) ? __gsSP1Triangle_w1((v1), (v2), (v0)) :                 \
                     __gsSP1Triangle_w1((v2), (v0), (v1)))

#define gSP1Triangle(pkt, v0, v1, v2, flag)                                 \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_TRI1, 24, 8);                                        \
    _g->w1 = __gsSP1Triangle_w1f((v0), (v1), (v2), (flag));                 \
}
#define gsSP1Triangle(v0, v1, v2, flag) \
    { _SHIFTL(G_TRI1, 24, 8), __gsSP1Triangle_w1f((v0), (v1), (v2), (flag)) }

/* F3DEX's G_TRI2: the first triangle in w0 beside the command byte, the
 * second in w1. */
#define gSP2Triangles(pkt, v00, v01, v02, flag0, v10, v11, v12, flag1)      \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_TRI2, 24, 8) |                                       \
             __gsSP1Triangle_w1f((v00), (v01), (v02), (flag0));             \
    _g->w1 = __gsSP1Triangle_w1f((v10), (v11), (v12), (flag1));             \
}
#define gsSP2Triangles(v00, v01, v02, flag0, v10, v11, v12, flag1)          \
    { _SHIFTL(G_TRI2, 24, 8) | __gsSP1Triangle_w1f((v00), (v01), (v02), (flag0)), \
      __gsSP1Triangle_w1f((v10), (v11), (v12), (flag1)) }

/* ---- RSP: other modes --------------------------------------------------
 * G_SETOTHERMODE_L/_H: a field's shift and length in w0, its value in w1. */

#define gSPSetOtherMode(pkt, cmd, sft, len, data)                           \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = GP_W32(_SHIFTL((cmd), 24, 8) | _SHIFTL((sft), 8, 8) | _SHIFTL((len), 0, 8)); \
    _g->w1 = GP_W32(data);                                                  \
}
#define gsSPSetOtherMode(cmd, sft, len, data) \
    { GP_W32(_SHIFTL((cmd), 24, 8) | _SHIFTL((sft), 8, 8) | _SHIFTL((len), 0, 8)), GP_W32(data) }

#define gDPPipelineMode(pkt, mode) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_PIPELINE, 1, (mode))
#define gsDPPipelineMode(mode) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_PIPELINE, 1, (mode))
#define gDPSetCycleType(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_CYCLETYPE, 2, (type))
#define gsDPSetCycleType(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_CYCLETYPE, 2, (type))
#define gDPSetTexturePersp(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_TEXTPERSP, 1, (type))
#define gsDPSetTexturePersp(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_TEXTPERSP, 1, (type))
#define gDPSetTextureDetail(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_TEXTDETAIL, 2, (type))
#define gsDPSetTextureDetail(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_TEXTDETAIL, 2, (type))
#define gDPSetTextureLOD(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_TEXTLOD, 1, (type))
#define gsDPSetTextureLOD(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_TEXTLOD, 1, (type))
#define gDPSetTextureLUT(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_TEXTLUT, 2, (type))
#define gsDPSetTextureLUT(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_TEXTLUT, 2, (type))
#define gDPSetTextureFilter(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_TEXTFILT, 2, (type))
#define gsDPSetTextureFilter(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_TEXTFILT, 2, (type))
#define gDPSetTextureConvert(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_TEXTCONV, 3, (type))
#define gsDPSetTextureConvert(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_TEXTCONV, 3, (type))
#define gDPSetCombineKey(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_COMBKEY, 1, (type))
#define gsDPSetCombineKey(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_COMBKEY, 1, (type))
#define gDPSetColorDither(pkt, mode) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_H, G_MDSFT_RGBDITHER, 2, (mode))
#define gsDPSetColorDither(mode) \
    gsSPSetOtherMode(G_SETOTHERMODE_H, G_MDSFT_RGBDITHER, 2, (mode))

#define gDPSetAlphaCompare(pkt, type) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_L, G_MDSFT_ALPHACOMPARE, 2, (type))
#define gsDPSetAlphaCompare(type) \
    gsSPSetOtherMode(G_SETOTHERMODE_L, G_MDSFT_ALPHACOMPARE, 2, (type))
#define gDPSetDepthSource(pkt, src) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_L, G_MDSFT_ZSRCSEL, 1, (src))
#define gsDPSetDepthSource(src) \
    gsSPSetOtherMode(G_SETOTHERMODE_L, G_MDSFT_ZSRCSEL, 1, (src))
/* The blender's 29 bits: the first and second cycle's halves, or'd. */
#define gDPSetRenderMode(pkt, c0, c1) \
    gSPSetOtherMode((pkt), G_SETOTHERMODE_L, G_MDSFT_RENDERMODE, 29, (c0) | (c1))
#define gsDPSetRenderMode(c0, c1) \
    gsSPSetOtherMode(G_SETOTHERMODE_L, G_MDSFT_RENDERMODE, 29, (c0) | (c1))

/* ---- RDP --------------------------------------------------------------- */

#define gDPPipeSync(pkt)    gDPNoParam((pkt), G_RDPPIPESYNC)
#define gsDPPipeSync()      gsDPNoParam(G_RDPPIPESYNC)
#define gDPLoadSync(pkt)    gDPNoParam((pkt), G_RDPLOADSYNC)
#define gsDPLoadSync()      gsDPNoParam(G_RDPLOADSYNC)
#define gDPTileSync(pkt)    gDPNoParam((pkt), G_RDPTILESYNC)
#define gsDPTileSync()      gsDPNoParam(G_RDPTILESYNC)
#define gDPFullSync(pkt)    gDPNoParam((pkt), G_RDPFULLSYNC)
#define gsDPFullSync()      gsDPNoParam(G_RDPFULLSYNC)

/* The scissor box in 10.2, the interlace mode at the top of w1. */
#define gDPSetScissor(pkt, mode, ulx, uly, lrx, lry)                        \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_SETSCISSOR, 24, 8) |                                 \
             _SHIFTL((int)((float)(ulx) * 4.0F), 12, 12) |                  \
             _SHIFTL((int)((float)(uly) * 4.0F), 0, 12);                    \
    _g->w1 = _SHIFTL((mode), 24, 2) |                                       \
             _SHIFTL((int)((float)(lrx) * 4.0F), 12, 12) |                  \
             _SHIFTL((int)((float)(lry) * 4.0F), 0, 12);                    \
}
#define gsDPSetScissor(mode, ulx, uly, lrx, lry)                            \
    { _SHIFTL(G_SETSCISSOR, 24, 8) |                                        \
      _SHIFTL((int)((float)(ulx) * 4.0F), 12, 12) |                         \
      _SHIFTL((int)((float)(uly) * 4.0F), 0, 12),                           \
      _SHIFTL((mode), 24, 2) |                                              \
      _SHIFTL((int)((float)(lrx) * 4.0F), 12, 12) |                         \
      _SHIFTL((int)((float)(lry) * 4.0F), 0, 12) }

#define gDPSetColorImage(pkt, f, s, w, i) gSetImage((pkt), G_SETCIMG, (f), (s), (w), (i))
#define gsDPSetColorImage(f, s, w, i)     gsSetImage(G_SETCIMG, (f), (s), (w), (i))
#define gDPSetDepthImage(pkt, i)          gSetImage((pkt), G_SETZIMG, 0, 0, 1, (i))
#define gsDPSetDepthImage(i)              gsSetImage(G_SETZIMG, 0, 0, 1, (i))
#define gDPSetTextureImage(pkt, f, s, w, i) gSetImage((pkt), G_SETTIMG, (f), (s), (w), (i))
#define gsDPSetTextureImage(f, s, w, i)   gsSetImage(G_SETTIMG, (f), (s), (w), (i))

/* The combiner's two cycles, packed into 24 + 32 bits. */
#define gDPSetCombine(pkt, muxs0, muxs1)                                    \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = GP_W32(_SHIFTL(G_SETCOMBINE, 24, 8) | _SHIFTL((muxs0), 0, 24)); \
    _g->w1 = GP_W32(muxs1);                                                 \
}
#define gsDPSetCombine(muxs0, muxs1) \
    { GP_W32(_SHIFTL(G_SETCOMBINE, 24, 8) | _SHIFTL((muxs0), 0, 24)), GP_W32(muxs1) }

/* The combiner inputs' places in the two words: cycle 0's a, c (colour)
 * and a, c (alpha) and cycle 1's colour a, c in w0's low 24 bits; the
 * b and d inputs, and cycle 1's alpha, in w1. */
#define GCCc0w0(saRGB0, mRGB0, saA0, mA0) \
    (_SHIFTL((saRGB0), 20, 4) | _SHIFTL((mRGB0), 15, 5) | \
     _SHIFTL((saA0), 12, 3) | _SHIFTL((mA0), 9, 3))
#define GCCc1w0(saRGB1, mRGB1) \
    (_SHIFTL((saRGB1), 5, 4) | _SHIFTL((mRGB1), 0, 5))
#define GCCc0w1(sbRGB0, aRGB0, sbA0, aA0) \
    (_SHIFTL((sbRGB0), 28, 4) | _SHIFTL((aRGB0), 15, 3) | \
     _SHIFTL((sbA0), 12, 3) | _SHIFTL((aA0), 9, 3))
#define GCCc1w1(sbRGB1, saA1, mA1, aRGB1, sbA1, aA1) \
    (_SHIFTL((sbRGB1), 24, 4) | _SHIFTL((saA1), 21, 3) | \
     _SHIFTL((mA1), 18, 3) | _SHIFTL((aRGB1), 6, 3) | \
     _SHIFTL((sbA1), 3, 3) | _SHIFTL((aA1), 0, 3))

/* (a - b) * c + d for colour and alpha, both cycles, by input name. */
#define gDPSetCombineLERP(pkt, a0, b0, c0, d0, Aa0, Ab0, Ac0, Ad0,          \
                          a1, b1, c1, d1, Aa1, Ab1, Ac1, Ad1)               \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_SETCOMBINE, 24, 8) |                                 \
             _SHIFTL(GCCc0w0(G_CCMUX_##a0, G_CCMUX_##c0,                    \
                             G_ACMUX_##Aa0, G_ACMUX_##Ac0) |                \
                     GCCc1w0(G_CCMUX_##a1, G_CCMUX_##c1), 0, 24);           \
    _g->w1 = GCCc0w1(G_CCMUX_##b0, G_CCMUX_##d0, G_ACMUX_##Ab0, G_ACMUX_##Ad0) | \
             GCCc1w1(G_CCMUX_##b1, G_ACMUX_##Aa1, G_ACMUX_##Ac1,            \
                     G_CCMUX_##d1, G_ACMUX_##Ab1, G_ACMUX_##Ad1);           \
}
#define gsDPSetCombineLERP(a0, b0, c0, d0, Aa0, Ab0, Ac0, Ad0,              \
                           a1, b1, c1, d1, Aa1, Ab1, Ac1, Ad1)              \
    { _SHIFTL(G_SETCOMBINE, 24, 8) |                                        \
      _SHIFTL(GCCc0w0(G_CCMUX_##a0, G_CCMUX_##c0,                           \
                      G_ACMUX_##Aa0, G_ACMUX_##Ac0) |                       \
              GCCc1w0(G_CCMUX_##a1, G_CCMUX_##c1), 0, 24),                  \
      GCCc0w1(G_CCMUX_##b0, G_CCMUX_##d0, G_ACMUX_##Ab0, G_ACMUX_##Ad0) |   \
      GCCc1w1(G_CCMUX_##b1, G_ACMUX_##Aa1, G_ACMUX_##Ac1,                   \
              G_CCMUX_##d1, G_ACMUX_##Ab1, G_ACMUX_##Ad1) }

/* By mode name, one G_CC_ mode per cycle. */
#define gDPSetCombineMode(pkt, a, b) gDPSetCombineLERP(pkt, a, b)
#define gsDPSetCombineMode(a, b)     gsDPSetCombineLERP(a, b)

#define gDPSetBlendColor(pkt, r, g, b, a) DPRGBColor((pkt), G_SETBLENDCOLOR, (r), (g), (b), (a))
#define gsDPSetBlendColor(r, g, b, a)     sDPRGBColor(G_SETBLENDCOLOR, (r), (g), (b), (a))
#define gDPSetFogColor(pkt, r, g, b, a)   DPRGBColor((pkt), G_SETFOGCOLOR, (r), (g), (b), (a))
#define gsDPSetFogColor(r, g, b, a)       sDPRGBColor(G_SETFOGCOLOR, (r), (g), (b), (a))
/* Two packed 16-bit pixels (or one 32-bit) the fill mode writes. */
#define gDPSetFillColor(pkt, d)           gDPSetColor((pkt), G_SETFILLCOLOR, (d))
#define gsDPSetFillColor(d)               gsDPSetColor(G_SETFILLCOLOR, (d))

/* The primitive colour, with the minimum LOD level and LOD fraction in w0. */
#define gDPSetPrimColor(pkt, m, l, r, g, b, a)                              \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_SETPRIMCOLOR, 24, 8) | _SHIFTL((m), 8, 8) |          \
             _SHIFTL((l), 0, 8);                                            \
    _g->w1 = _SHIFTL((r), 24, 8) | _SHIFTL((g), 16, 8) |                    \
             _SHIFTL((b), 8, 8) | _SHIFTL((a), 0, 8);                       \
}
#define gsDPSetPrimColor(m, l, r, g, b, a)                                  \
    { _SHIFTL(G_SETPRIMCOLOR, 24, 8) | _SHIFTL((m), 8, 8) | _SHIFTL((l), 0, 8), \
      _SHIFTL((r), 24, 8) | _SHIFTL((g), 16, 8) |                           \
      _SHIFTL((b), 8, 8) | _SHIFTL((a), 0, 8) }

/* The depth the primitive depth source uses, and its delta. */
#define gDPSetPrimDepth(pkt, z, dz) \
    gDPSetColor((pkt), G_SETPRIMDEPTH, _SHIFTL((z), 16, 16) | _SHIFTL((dz), 0, 16))
#define gsDPSetPrimDepth(z, dz) \
    gsDPSetColor(G_SETPRIMDEPTH, _SHIFTL((z), 16, 16) | _SHIFTL((dz), 0, 16))

/* A filled rectangle, corners in whole pixels (10 bits each, placed as
 * 10.2): lower right in w0, upper left in w1. */
#define gDPFillRectangle(pkt, ulx, uly, lrx, lry)                           \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_FILLRECT, 24, 8) | _SHIFTL((lrx), 14, 10) |          \
             _SHIFTL((lry), 2, 10);                                         \
    _g->w1 = _SHIFTL((ulx), 14, 10) | _SHIFTL((uly), 2, 10);                \
}
#define gsDPFillRectangle(ulx, uly, lrx, lry)                               \
    { _SHIFTL(G_FILLRECT, 24, 8) | _SHIFTL((lrx), 14, 10) | _SHIFTL((lry), 2, 10), \
      _SHIFTL((ulx), 14, 10) | _SHIFTL((uly), 2, 10) }

/* ---- RDP: tiles and texture loads -------------------------------------- */

/* A tile descriptor: format, size, line length in 64-bit words and TMEM
 * address in w0; tile, palette and each axis's clamp/mirror, mask and
 * shift in w1. */
#define gDPSetTile(pkt, fmt, siz, line, tmem, tile, palette, cmt,           \
                   maskt, shiftt, cms, masks, shifts)                       \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_SETTILE, 24, 8) | _SHIFTL((fmt), 21, 3) |            \
             _SHIFTL((siz), 19, 2) | _SHIFTL((line), 9, 9) |                \
             _SHIFTL((tmem), 0, 9);                                         \
    _g->w1 = _SHIFTL((tile), 24, 3) | _SHIFTL((palette), 20, 4) |           \
             _SHIFTL((cmt), 18, 2) | _SHIFTL((maskt), 14, 4) |              \
             _SHIFTL((shiftt), 10, 4) | _SHIFTL((cms), 8, 2) |              \
             _SHIFTL((masks), 4, 4) | _SHIFTL((shifts), 0, 4);              \
}
#define gsDPSetTile(fmt, siz, line, tmem, tile, palette, cmt,               \
                    maskt, shiftt, cms, masks, shifts)                      \
    { _SHIFTL(G_SETTILE, 24, 8) | _SHIFTL((fmt), 21, 3) |                   \
      _SHIFTL((siz), 19, 2) | _SHIFTL((line), 9, 9) | _SHIFTL((tmem), 0, 9), \
      _SHIFTL((tile), 24, 3) | _SHIFTL((palette), 20, 4) |                  \
      _SHIFTL((cmt), 18, 2) | _SHIFTL((maskt), 14, 4) |                     \
      _SHIFTL((shiftt), 10, 4) | _SHIFTL((cms), 8, 2) |                     \
      _SHIFTL((masks), 4, 4) | _SHIFTL((shifts), 0, 4) }

#define gDPSetTileSize(pkt, t, uls, ult, lrs, lrt) \
    gDPLoadTileGeneric((pkt), G_SETTILESIZE, (t), (uls), (ult), (lrs), (lrt))
#define gsDPSetTileSize(t, uls, ult, lrs, lrt) \
    gsDPLoadTileGeneric(G_SETTILESIZE, (t), (uls), (ult), (lrs), (lrt))
#define gDPLoadTile(pkt, t, uls, ult, lrs, lrt) \
    gDPLoadTileGeneric((pkt), G_LOADTILE, (t), (uls), (ult), (lrs), (lrt))
#define gsDPLoadTile(t, uls, ult, lrs, lrt) \
    gsDPLoadTileGeneric(G_LOADTILE, (t), (uls), (ult), (lrs), (lrt))

/* A block load: lrs is the last texel (capped at the hardware's limit),
 * dxt the 1.11 line step. */
#define gDPLoadBlock(pkt, tile, uls, ult, lrs, dxt)                         \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_LOADBLOCK, 24, 8) | _SHIFTL((uls), 12, 12) |         \
             _SHIFTL((ult), 0, 12);                                         \
    _g->w1 = _SHIFTL((tile), 24, 3) |                                       \
             _SHIFTL((MIN((lrs), G_TX_LDBLK_MAX_TXL)), 12, 12) |            \
             _SHIFTL((dxt), 0, 12);                                         \
}
#define gsDPLoadBlock(tile, uls, ult, lrs, dxt)                             \
    { _SHIFTL(G_LOADBLOCK, 24, 8) | _SHIFTL((uls), 12, 12) | _SHIFTL((ult), 0, 12), \
      _SHIFTL((tile), 24, 3) |                                              \
      _SHIFTL((MIN((lrs), G_TX_LDBLK_MAX_TXL)), 12, 12) |                   \
      _SHIFTL((dxt), 0, 12) }

/* A palette load: count entries into the tile's TMEM address. */
#define gDPLoadTLUTCmd(pkt, tile, count)                                    \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_LOADTLUT, 24, 8);                                    \
    _g->w1 = _SHIFTL((tile), 24, 3) | _SHIFTL((count), 14, 10);             \
}
#define gsDPLoadTLUTCmd(tile, count) \
    { _SHIFTL(G_LOADTLUT, 24, 8), _SHIFTL((tile), 24, 3) | _SHIFTL((count), 14, 10) }

/* A block load's dxt: the reciprocal of a texture line's length in 64-bit
 * words, rounded up so the last texel of a line is reached. */
#define TXL2WORDS(txls, b_txl)  MAX(1, ((txls) * (b_txl) / 8))
#define CALC_DXT(width, b_txl) \
    (((1 << G_TX_DXT_FRAC) + TXL2WORDS(width, b_txl) - 1) / TXL2WORDS(width, b_txl))
#define TXL2WORDS_4b(txls)      MAX(1, ((txls) / 16))
#define CALC_DXT_4b(width) \
    (((1 << G_TX_DXT_FRAC) + TXL2WORDS_4b(width) - 1) / TXL2WORDS_4b(width))

/* A whole texture into TMEM in one block load (as 16-bit texels, or 32),
 * then the render tile set up over it. */
#define gDPLoadTextureBlock(pkt, timg, fmt, siz, width, height,             \
                            pal, cms, cmt, masks, maskt, shifts, shiftt)    \
{                                                                           \
    gDPSetTextureImage((pkt), (fmt), siz##_LOAD_BLOCK, 1, (timg));          \
    gDPSetTile((pkt), (fmt), siz##_LOAD_BLOCK, 0, 0, G_TX_LOADTILE, 0,      \
               (cmt), (maskt), (shiftt), (cms), (masks), (shifts));         \
    gDPLoadSync(pkt);                                                       \
    gDPLoadBlock((pkt), G_TX_LOADTILE, 0, 0,                                \
                 (((width) * (height) + siz##_INCR) >> siz##_SHIFT) - 1,    \
                 CALC_DXT((width), siz##_BYTES));                           \
    gDPPipeSync(pkt);                                                       \
    gDPSetTile((pkt), (fmt), (siz), (((width) * siz##_LINE_BYTES) + 7) >> 3, 0, \
               G_TX_RENDERTILE, (pal), (cmt), (maskt), (shiftt), (cms),     \
               (masks), (shifts));                                          \
    gDPSetTileSize((pkt), G_TX_RENDERTILE, 0, 0,                            \
                   ((width) - 1) << G_TEXTURE_IMAGE_FRAC,                   \
                   ((height) - 1) << G_TEXTURE_IMAGE_FRAC);                 \
}

/* The same for a 4-bit texture. */
#define gDPLoadTextureBlock_4b(pkt, timg, fmt, width, height,               \
                               pal, cms, cmt, masks, maskt, shifts, shiftt) \
{                                                                           \
    gDPSetTextureImage((pkt), (fmt), G_IM_SIZ_16b, 1, (timg));              \
    gDPSetTile((pkt), (fmt), G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0,          \
               (cmt), (maskt), (shiftt), (cms), (masks), (shifts));         \
    gDPLoadSync(pkt);                                                       \
    gDPLoadBlock((pkt), G_TX_LOADTILE, 0, 0,                                \
                 (((width) * (height) + 3) >> 2) - 1, CALC_DXT_4b(width));  \
    gDPPipeSync(pkt);                                                       \
    gDPSetTile((pkt), (fmt), G_IM_SIZ_4b, ((((width) >> 1) + 7) >> 3), 0,   \
               G_TX_RENDERTILE, (pal), (cmt), (maskt), (shiftt), (cms),     \
               (masks), (shifts));                                          \
    gDPSetTileSize((pkt), G_TX_RENDERTILE, 0, 0,                            \
                   ((width) - 1) << G_TEXTURE_IMAGE_FRAC,                   \
                   ((height) - 1) << G_TEXTURE_IMAGE_FRAC);                 \
}

/* A rectangle (uls,ult)-(lrs,lrt) of a texture into TMEM by a tile load,
 * then the render tile set up over it. */
#define gDPLoadTextureTile(pkt, timg, fmt, siz, width, height,              \
                           uls, ult, lrs, lrt, pal,                         \
                           cms, cmt, masks, maskt, shifts, shiftt)          \
{                                                                           \
    gDPSetTextureImage((pkt), (fmt), (siz), (width), (timg));               \
    gDPSetTile((pkt), (fmt), (siz),                                         \
               ((((lrs) - (uls) + 1) * siz##_TILE_BYTES) + 7) >> 3, 0,      \
               G_TX_LOADTILE, 0, (cmt), (maskt), (shiftt), (cms), (masks),  \
               (shifts));                                                   \
    gDPLoadSync(pkt);                                                       \
    gDPLoadTile((pkt), G_TX_LOADTILE,                                       \
                (uls) << G_TEXTURE_IMAGE_FRAC, (ult) << G_TEXTURE_IMAGE_FRAC, \
                (lrs) << G_TEXTURE_IMAGE_FRAC, (lrt) << G_TEXTURE_IMAGE_FRAC); \
    gDPPipeSync(pkt);                                                       \
    gDPSetTile((pkt), (fmt), (siz),                                         \
               ((((lrs) - (uls) + 1) * siz##_LINE_BYTES) + 7) >> 3, 0,      \
               G_TX_RENDERTILE, (pal), (cmt), (maskt), (shiftt), (cms),     \
               (masks), (shifts));                                          \
    gDPSetTileSize((pkt), G_TX_RENDERTILE,                                  \
                   (uls) << G_TEXTURE_IMAGE_FRAC, (ult) << G_TEXTURE_IMAGE_FRAC, \
                   (lrs) << G_TEXTURE_IMAGE_FRAC, (lrt) << G_TEXTURE_IMAGE_FRAC); \
}

/* The same for a 4-bit texture, loaded as 8-bit texels of half the width. */
#define gDPLoadTextureTile_4b(pkt, timg, fmt, width, height,                \
                              uls, ult, lrs, lrt, pal,                      \
                              cms, cmt, masks, maskt, shifts, shiftt)       \
{                                                                           \
    gDPSetTextureImage((pkt), (fmt), G_IM_SIZ_8b, ((width) >> 1), (timg));  \
    gDPSetTile((pkt), (fmt), G_IM_SIZ_8b,                                   \
               (((((lrs) - (uls) + 1) >> 1) + 7) >> 3), 0,                  \
               G_TX_LOADTILE, 0, (cmt), (maskt), (shiftt), (cms), (masks),  \
               (shifts));                                                   \
    gDPLoadSync(pkt);                                                       \
    gDPLoadTile((pkt), G_TX_LOADTILE,                                       \
                (uls) << (G_TEXTURE_IMAGE_FRAC - 1), (ult) << G_TEXTURE_IMAGE_FRAC, \
                (lrs) << (G_TEXTURE_IMAGE_FRAC - 1), (lrt) << G_TEXTURE_IMAGE_FRAC); \
    gDPPipeSync(pkt);                                                       \
    gDPSetTile((pkt), (fmt), G_IM_SIZ_4b,                                   \
               (((((lrs) - (uls) + 1) >> 1) + 7) >> 3), 0,                  \
               G_TX_RENDERTILE, (pal), (cmt), (maskt), (shiftt), (cms),     \
               (masks), (shifts));                                          \
    gDPSetTileSize((pkt), G_TX_RENDERTILE,                                  \
                   (uls) << G_TEXTURE_IMAGE_FRAC, (ult) << G_TEXTURE_IMAGE_FRAC, \
                   (lrs) << G_TEXTURE_IMAGE_FRAC, (lrt) << G_TEXTURE_IMAGE_FRAC); \
}

/* A 16- or 256-entry palette into the upper half of TMEM (16-entry
 * palette pal of the 16 there). */
#define gDPLoadTLUT_pal16(pkt, pal, dram)                                   \
{                                                                           \
    gDPSetTextureImage((pkt), G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, (dram));      \
    gDPTileSync(pkt);                                                       \
    gDPSetTile((pkt), 0, 0, 0, (256 + (((pal) & 0xf) * 16)),                \
               G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);                         \
    gDPLoadSync(pkt);                                                       \
    gDPLoadTLUTCmd((pkt), G_TX_LOADTILE, 15);                               \
    gDPPipeSync(pkt);                                                       \
}
#define gDPLoadTLUT_pal256(pkt, dram)                                       \
{                                                                           \
    gDPSetTextureImage((pkt), G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, (dram));      \
    gDPTileSync(pkt);                                                       \
    gDPSetTile((pkt), 0, 0, 0, 256, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);    \
    gDPLoadSync(pkt);                                                       \
    gDPLoadTLUTCmd((pkt), G_TX_LOADTILE, 255);                              \
    gDPPipeSync(pkt);                                                       \
}

/* A textured rectangle clipped at the screen's top and left edges: the
 * corners clamp to 0 and the texture origin moves by the part cut off.
 * Corners are 10.2, s/t 10.5, the steps 5.10. */
#define gSPScisTextureRectangle(pkt, xl, yl, xh, yh, tile, s, t, dsdx, dtdy) \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_TEXRECT, 24, 8) | _SHIFTL(MAX((s16)(xh), 0), 12, 12) | \
             _SHIFTL(MAX((s16)(yh), 0), 0, 12);                             \
    _g->w1 = _SHIFTL((tile), 24, 3) | _SHIFTL(MAX((s16)(xl), 0), 12, 12) |  \
             _SHIFTL(MAX((s16)(yl), 0), 0, 12);                             \
    gImmp1((pkt), G_RDPHALF_1,                                              \
           _SHIFTL((s) - (((s16)(xl) < 0) ?                                 \
                          (((s16)(dsdx) < 0) ?                              \
                           MAX((((s16)(xl) * (s16)(dsdx)) >> 7), 0) :       \
                           MIN((((s16)(xl) * (s16)(dsdx)) >> 7), 0)) : 0),  \
                   16, 16) |                                                \
           _SHIFTL((t) - (((yl) < 0) ?                                      \
                          (((s16)(dtdy) < 0) ?                              \
                           MAX((((s16)(yl) * (s16)(dtdy)) >> 7), 0) :       \
                           MIN((((s16)(yl) * (s16)(dtdy)) >> 7), 0)) : 0),  \
                   0, 16));                                                 \
    gImmp1((pkt), G_RDPHALF_2, _SHIFTL((dsdx), 16, 16) | _SHIFTL((dtdy), 0, 16)); \
}

/* ---- gspSprite2D ------------------------------------------------------- */

/* The command length field stays 0x18 (the N64 uSprite record size); the
 * native uSprite itself has pointer-sized members. */
#define gSPSprite2DBase(pkt, s) gDma1p((pkt), G_SPRITE2D_BASE, (s), 0x18, 0)
#define gsSPSprite2DBase(s)     gsDma1p(G_SPRITE2D_BASE, (s), 0x18, 0)

/* The scale (5.10 reciprocals of the size factor) and the flips. */
#define gSPSprite2DScaleFlip(pkt, sx, sy, fx, fy)                           \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_SPRITE2D_SCALEFLIP, 24, 8) | _SHIFTL((fx), 8, 8) |   \
             _SHIFTL((fy), 0, 8);                                           \
    _g->w1 = _SHIFTL((sx), 16, 16) | _SHIFTL((sy), 0, 16);                  \
}
#define gsSPSprite2DScaleFlip(sx, sy, fx, fy)                               \
    { _SHIFTL(G_SPRITE2D_SCALEFLIP, 24, 8) | _SHIFTL((fx), 8, 8) | _SHIFTL((fy), 0, 8), \
      _SHIFTL((sx), 16, 16) | _SHIFTL((sy), 0, 16) }

/* Draws the sprite with its upper left at (px, py). */
#define gSPSprite2DDraw(pkt, px, py)                                        \
{                                                                           \
    Gfx *_g = (Gfx *)(pkt);                                                 \
    _g->w0 = _SHIFTL(G_SPRITE2D_DRAW, 24, 8);                               \
    _g->w1 = _SHIFTL((px), 16, 16) | _SHIFTL((py), 0, 16);                  \
}
#define gsSPSprite2DDraw(px, py) \
    { _SHIFTL(G_SPRITE2D_DRAW, 24, 8), _SHIFTL((px), 16, 16) | _SHIFTL((py), 0, 16) }

_Static_assert(sizeof(Vtx) == 0x10, "Vtx must stay 16 bytes");
_Static_assert(sizeof(Light) == 0x10, "Light must stay 16 bytes");
_Static_assert(sizeof(Ambient) == 0x08, "Ambient must stay 8 bytes");
_Static_assert(sizeof(Mtx) == 0x40, "Mtx must stay 64 bytes");
_Static_assert(sizeof(LookAt) == 0x20, "LookAt must stay 32 bytes");
_Static_assert(sizeof(Hilite) == 0x10, "Hilite must stay 16 bytes");
_Static_assert(sizeof(Vp) == 0x10, "Vp must stay 16 bytes");

#endif /* _GBI_H_ */

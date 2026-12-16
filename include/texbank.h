#ifndef TEXBANK_H
#define TEXBANK_H

/*
 * src/game/texbank.c (render): texture banks ("TexBank"), texFind and the
 * animated palettes. Where each member was found: notes/matching/texbank.md.
 */

#include "types.h"

#define TEX_BANK_SLOTS   5    /* banks loaded at once (gTexBanks) */
#define PAL_ANIM_MAX     20   /* textures with an animated palette (gPalAnimTex) */
#define PAL_PHASE_STEP   0x40 /* palette phase per one-entry rotation */
#define TEX_FLAG_PAL_ANIM 4   /* TexPalAnim.flags: the palette is rotated */

/* texBankLoad's bank numbers: the names it prints. */
enum TexBankId {
    TEX_BANK_TITLE,       /* 0 */
    TEX_BANK_LEVELEND,    /* 1 */
    TEX_BANK_GENERIC,     /* 2 */
    TEX_BANK_ATLANTIS,    /* 3 */
    TEX_BANK_CARNIVAL,    /* 4 */
    TEX_BANK_OOTW,        /* 5 */
    TEX_BANK_PIRATES,     /* 6 */
    TEX_BANK_PREHISTORIC, /* 7 */
    TEX_BANK_FORTRESS,    /* 8 */
    TEX_BANK_HUB,         /* 9 */
    TEX_BANK_FONT,        /* 10: into gFontTexBank, always slot 0 */
    TEX_BANK_CAMEO,       /* 11 */
    TEX_BANK_PRESENT,     /* 12 */
    TEX_BANK_FLYTHRU,     /* 13 */
    TEX_BANK_LEVELEND2,   /* 14: also prints "LEVELEND_TEX_BANK" */
    TEX_BANK_CKBONUS,     /* 15 */
    TEX_BANK_CKCHEAT1,    /* 16 */
    TEX_BANK_CKCHEAT2,    /* 17 */
    TEX_BANK_RCDEMO       /* 18 */
};

/* ---- sprites ---------------------------------------------------------------- */

/* A texture of a texture bank: what crcString(name) finds and texFind
 * binds; texLoad (src/game/objbank.c) loads one into TMEM. The extent is
 * the last member shown. */
#ifdef GLOVER_PORT
/* Native texture record: pixel and palette are real host pointers into the
 * unpacked N64-order bank data.  The format/size values keep the G_IM_FMT_*/
/* G_IM_SIZ_* spelling game drawing code switches on. */
struct Texture {
    /* 0x00 */ s32 id;          /* its key in the bank (crcString of the file name) */
    /* 0x04 */ u8  cycleFirst;  /* first palette entry rotated by palette animation */
    /* 0x05 */ u8  cycleLast;   /* last palette entry rotated by palette animation */
    /* 0x06 */ u16 flags;
    /* 0x08 */ s16 palSpeed;
    /* 0x0A */ s16 palPhase;
    /* 0x0C */ u16 width;
    /* 0x0E */ u16 height;
    /* 0x10 */ u16 masks;
    /* 0x12 */ u16 maskt;
    /* 0x14 */ s32 size;        /* original entry stride (diagnostics) */
    /* 0x18 */ s16 fmt;         /* G_IM_FMT_* */
    /* 0x1A */ s16 siz;         /* G_IM_SIZ_* */
    /* 0x1C */ u8 *pixels;      /* native pointer */
    /* 0x20 */ u8 *palette;     /* native pointer, NULL when not CI */
};
#else
struct Texture {
    /* 0x00 */ s32 id;          /* its key in the bank (crcString of the file name) */
    /* 0x04 */ u8  pad04[8];
    /* 0x0C */ u16 width;
    /* 0x0E */ u16 height;
    /* 0x10 */ u16 masks;
    /* 0x12 */ u16 maskt;
    /* 0x14 */ s32 size;        /* its size in the bank: the stride to the next record */
    /* 0x18 */ s16 fmt;         /* G_IM_FMT_* */
    /* 0x1A */ s16 siz;         /* G_IM_SIZ_* */
    /* 0x1C */ s32 pixels;
    /* 0x20 */ s32 palette;
}; /* 0x24 shown */
#endif

/* A Texture as texAnimatePalettes sees it (texbank.c, objbank.c). */
#ifdef GLOVER_PORT
/* Port palette-animation record: a native Texture plus the independent
 * mutable speed/phase state nmetype.c adjusts through gPalAnimTex[]. */
typedef struct {
    /* 0x00 */ s32  id;
    /* 0x04 */ u8   palFirst;
    /* 0x05 */ u8   palLast;
    /* 0x06 */ u8   unk6[2];
    /* 0x08 */ s16  palSpeed;
    /* 0x0A */ s16  palPhase;
    /* 0x0C */ Texture *texture;  /* the native texture this animates */
    /* 0x10 */ u16 *palette;      /* native palette pointer (N64 byte order) */
} TexPalAnim;
#else
/* A Texture as texAnimatePalettes sees it (texbank.c, objbank.c). */
typedef struct {
    /* 0x00 */ s32  id;
    /* 0x04 */ u8   palFirst;
    /* 0x05 */ u8   palLast;
    /* 0x06 */ u8   unk6[2];
    /* 0x08 */ s16  palSpeed;
    /* 0x0A */ s16  palPhase;
    /* 0x0C */ u8   unkC[0x14];
    /* 0x20 */ u16 *palette;
} TexPalAnim;
#endif

/* A bank slot: the allocation (0 = free), the record count, the first record. */
typedef struct {
    /* 0x0 */ u8 *first;
    /* 0x4 */ void *data;
    /* 0x8 */ s32 count;
} TexBank;

void texBankLoad(s32 bank);
void texFind(Texture **out, s32 key, s32 verbose);
void texAnimatePalettes(void);

/* texbank.c's .bss, with an unreferenced word between the two tables. */
extern TexPalAnim *gPalAnimTex[PAL_ANIM_MAX];
extern u8 D_8028F7D0[4];
extern TexBank gTexBanks[TEX_BANK_SLOTS];
extern s32 gPalAnimTexCount;

#endif /* TEXBANK_H */

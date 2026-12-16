/*
 * Texture banks. A bank is one ROM range of textures (Texture records,
 * include/texbank.h), DMA'd whole into a "TexBank" allocation; up to five
 * are loaded at a time (gTexBanks), searched newest first by texFind. The
 * font bank is the exception: it loads into a fixed buffer, gFontTexBank.
 * Textures flagged TEX_FLAG_PAL_ANIM have their palette rotated every frame
 * by texAnimatePalettes.
 *
 * Entry points: texBankLoad (the scene loaders), texFind, texAnimatePalettes
 * (levelUpdate). Object boundaries and measurements:
 * notes/matching/texbank.md.
 */
/* run 24's $Revision pair: it stays ahead of everything that emits rodata */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "draw.h"
#include "jalloc.h"
#include "landload.h"
#include "main.h"
#include "maths.h"
#include "objbank.h"
#include "platform.h"
#include "screen.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"

/* This object's .bss, in definition order. D_8028F7D0 is four bytes nothing
 * references (notes/matching/texbank.md). */
TexPalAnim *gPalAnimTex[PAL_ANIM_MAX];
u8 D_8028F7D0[4];
TexBank gTexBanks[TEX_BANK_SLOTS];
s32 gPalAnimTexCount;

/* texBankLoad's view of a Texture record. */
typedef struct {
    /* 0x00 */ s32   id;
    /* 0x04 */ s16   unk04;
    /* 0x06 */ s16   flags;
    /* 0x08 */ s32   unk08;
    /* 0x0C */ s32   unk0C;
    /* 0x10 */ s32   unk10;
    /* 0x14 */ s32   size;
    /* 0x18 */ s32   unk18;
    /* 0x1C */ void *pixels;
    /* 0x20 */ u8   *palette;
    /* 0x24 */ u8    data[4];
} TexRecord;

extern s32 gFontTexBank[];
#ifndef GLOVER_PORT
extern u8 D_B00F6780[];
extern u8 D_B0115240[];
extern u8 D_B01266C0[];
extern u8 D_B01373C0[];
extern u8 D_B0143B00[];
extern u8 D_B0157A80[];
extern u8 D_B016BEC0[];
extern u8 D_B0180F00[];
extern u8 D_B018F800[];
extern u8 D_B01B0AC0[];
extern u8 D_B01E5F40[];
extern u8 D_B01EA940[];
extern u8 D_B0206500[];
extern u8 D_B023AB40[];
extern u8 D_B024DEC0[];
extern u8 D_B0250880[];
extern u8 D_B0251FC0[];
extern u8 D_B0253C00[];
extern u8 D_B0255740[];
extern u8 D_B025EFC0[];
#endif

extern u8 D_802846F8[];

extern s32 sprintf(void *buf, void *fmt, ...);

#ifdef GLOVER_PORT
/* The bridge lives in port/game; texFind's old in-place records are not
 * native LP64 records. */
int portGameTexBankLoad(s32 bank);
void portGameTexFind(Texture **out, s32 key, s32 verbose);
#endif

/* Empty every bank slot and the animated-palette list. Nothing calls it. */
static void texBanksInit(void) {
    s32 i;

    for (i = 0; i < TEX_BANK_SLOTS; i++) {
        gTexBanks[i].data = 0;
        gTexBanks[i].first = 0;
        gTexBanks[i].count = 0;
    }
    gPalAnimTexCount = 0;
    for (i = 0; i < PAL_ANIM_MAX; i++) {
        gPalAnimTex[i] = 0;
    }
}

#ifdef GLOVER_PORT
int portGameTexBankLoad(s32 bank);
void portGameTexFind(Texture **out, s32 key, s32 verbose);

void texBankLoad(s32 bank) {
    (void)portGameTexBankLoad(bank);
}

void texFind(Texture **out, s32 key, s32 verbose) {
    portGameTexFind(out, key, verbose);
}
#else

/* DMA texture bank `bank` (TEX_BANK_*) into a free slot and fix up its
 * records' pixel and palette pointers. */
void texBankLoad(s32 bank) {
    s32 *data;
    u8 *romStart;
    u8 *romEnd;
    s32 romSize;
    s16 slot;
    s16 i;
    TexRecord *tex;
    u8 *p;

    slot = -1;
    i = 0;
    switch (bank) {
    case TEX_BANK_RCDEMO:
        romStart = D_B025EFC0;
        romEnd = D_B02607C0;
        sprintf(D_802846F8, "RCDEMO_TEX_BANK");
        break;
    case TEX_BANK_CKBONUS:
        romStart = D_B0250880;
        romEnd = D_B0251FC0;
        sprintf(D_802846F8, "CKBONUS_TEX_BANK");
        break;
    case TEX_BANK_CKCHEAT1:
        romStart = D_B0251FC0;
        romEnd = D_B0253C00;
        sprintf(D_802846F8, "CKCHEAT1_TEX_BANK");
        break;
    case TEX_BANK_CKCHEAT2:
        romStart = D_B0253C00;
        romEnd = D_B0255740;
        sprintf(D_802846F8, "CKCHEAT2_TEX_BANK");
        break;
    case TEX_BANK_FONT:
        romStart = D_B01E5F40;
        romEnd = D_B01EA940;
        sprintf(D_802846F8, "FONT_TEX_BANK");
        slot = 0;
        break;
    case TEX_BANK_HUB:
        romStart = D_B018F800;
        romEnd = D_B01B0AC0;
        sprintf(D_802846F8, "HUB_TEX_BANK");
        break;
    case TEX_BANK_CAMEO:
        romStart = D_B01EA940;
        romEnd = D_B0206500;
        sprintf(D_802846F8, "CAMEO_TEX_BANK");
        break;
    case TEX_BANK_TITLE:
        romStart = D_B00F6780;
        romEnd = D_B0115240;
        sprintf(D_802846F8, "TITLE_TEX_BANK");
        break;
    case TEX_BANK_LEVELEND:
        romStart = D_B01B0AC0;
        romEnd = D_B01E5F40;
        sprintf(D_802846F8, "LEVELEND_TEX_BANK");
        break;
    case TEX_BANK_LEVELEND2:
        romStart = D_B0206500;
        romEnd = D_B023AB40;
        sprintf(D_802846F8, "LEVELEND_TEX_BANK");
        break;
    case TEX_BANK_GENERIC:
        romStart = D_B0115240;
        romEnd = D_B01266C0;
        sprintf(D_802846F8, "GENERIC_TEX_BANK");
        break;
    case TEX_BANK_ATLANTIS:
        romStart = D_B01266C0;
        romEnd = D_B01373C0;
        sprintf(D_802846F8, "ATLANTIS_TEX_BANK");
        break;
    case TEX_BANK_CARNIVAL:
        romStart = D_B01373C0;
        romEnd = D_B0143B00;
        sprintf(D_802846F8, "CARNIVAL_TEX_BANK");
        break;
    case TEX_BANK_PIRATES:
        romStart = D_B0143B00;
        romEnd = D_B0157A80;
        sprintf(D_802846F8, "PIRATES_TEX_BANK");
        break;
    case TEX_BANK_PREHISTORIC:
        romStart = D_B0157A80;
        romEnd = D_B016BEC0;
        sprintf(D_802846F8, "PREHISTORIC_TEX_BANK");
        break;
    case TEX_BANK_FORTRESS:
        romStart = D_B016BEC0;
        romEnd = D_B0180F00;
        sprintf(D_802846F8, "FORTRESS_TEX_BANK");
        break;
    case TEX_BANK_OOTW:
        romStart = D_B0180F00;
        romEnd = D_B018F800;
        sprintf(D_802846F8, "OOTW_TEX_BANK");
        break;
    case TEX_BANK_PRESENT:
        romStart = D_B023AB40;
        romEnd = D_B024DEC0;
        sprintf(D_802846F8, "PRESENT_TEX_BANK");
        break;
    case TEX_BANK_FLYTHRU:
        romStart = D_B024DEC0;
        romEnd = D_B0250880;
        sprintf(D_802846F8, "FLYTHRU_TEX_BANK");
        break;
    default:
        debugPrint(sprintf(gDebugBuf, "Invalid texture bank!\n"));
        debugCrash("LOAD TEXTURE BANK");
        break;
    }
    romSize = romEnd - romStart;
    if (bank != TEX_BANK_FONT) {
        data = (s32 *)jalloc(DMAGetSize(romStart, romEnd), 0, "TexBank");
    } else {
        data = gFontTexBank;
    }
    DMAMemory(data, romStart, romEnd);
    if (data != 0) {
        debugPrint(sprintf(gDebugBuf, "Loaded texture bank %s [%d]\n", D_802846F8, romSize));
    } else {
        debugPrint(sprintf(gDebugBuf, "Unable to load texture bank %s\n", D_802846F8));
        return;
    }
    if (bank != TEX_BANK_FONT) {
        while (gTexBanks[++slot].data != 0) {
        }
        if (slot >= TEX_BANK_SLOTS) {
            debugPrint(sprintf(gDebugBuf, "ERROR:too many texture banks downloaded\n"));
            return;
        }
    }
    gTexBanks[slot].data = data;
    gTexBanks[slot].count = *data;
    data = data + 1;
    gTexBanks[slot].first = (u8 *)data;
    p = gTexBanks[slot].first;
    i = 0;
    while (i < gTexBanks[slot].count) {
        tex = (TexRecord *)p;
        tex->pixels = (u8 *)tex + 0x24;
        if (tex->palette != 0) {
            tex->palette = tex->palette + (s32)tex;
        }
        p = p + tex->size;
        if (tex->flags & TEX_FLAG_PAL_ANIM) {
            gPalAnimTex[gPalAnimTexCount++] = (TexPalAnim *)tex;
        }
        i++;
    }
}

/* Find the texture whose id is `key` in the loaded banks, newest slot first;
 * NULL if none (and a message when `verbose`). */
void texFind(Texture **out, s32 key, s32 verbose) {
    s32 i;
    s32 j;
    Texture *tex;
    u8 *p;

    for (i = TEX_BANK_SLOTS - 1; i >= 0; i--) {
        if (gTexBanks[i].data != 0) {
            p = gTexBanks[i].first;
            for (j = 0; j < gTexBanks[i].count; j++) {
                tex = (Texture *)p;
                if (tex->id == key) {
                    *out = tex;
                    return;
                }
                p = p + tex->size;
            }
        }
    }
    *out = NULL;
    if (verbose != 0) {
        debugPrint(sprintf(
            gDebugBuf,
            /* this object's rodata tail rides behind the NUL:
             * notes/matching/texbank.md */
            (void *)"Whoops, texture '%X' not found!\n"
                    "\000\020\013\000\003\000\156\020\000\000\000",
            key));
    }
    return;
}

#endif /* !GLOVER_PORT */

/* Rotate the palette range [palFirst, palLast] of every animated texture by
 * one entry per PAL_PHASE_STEP of accumulated phase, in palSpeed's direction. */
void texAnimatePalettes(void) {
    s32 i;
    s32 j;
    TexPalAnim *tex;
    u16 *pal;
    u16 saved;

    for (i = 0; i < gPalAnimTexCount; i++) {
        tex = gPalAnimTex[i];
        pal = tex->palette;
        tex->palPhase = tex->palPhase + abs(tex->palSpeed);
        while (tex->palPhase >= PAL_PHASE_STEP) {
            if (tex->palSpeed > 0) {
                saved = pal[tex->palFirst];
                for (j = tex->palFirst; j < tex->palLast; j++) {
                    pal[j] = pal[j + 1];
                }
                pal[tex->palLast] = saved;
                tex->palPhase = tex->palPhase - PAL_PHASE_STEP;
            } else {
                saved = pal[tex->palLast];
                for (j = tex->palLast; tex->palFirst < j; j--) {
                    pal[j] = pal[j - 1];
                }
                pal[tex->palFirst] = saved;
                tex->palPhase = tex->palPhase - PAL_PHASE_STEP;
            }
        }
    }
}

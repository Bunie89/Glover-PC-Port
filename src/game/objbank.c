/*
 * Object banks, models and their drawing. An object bank is one ROM range
 * of models ("ObjBank"), DMA'd whole and relocated in place: every node of
 * every model (mdlRelocate), its display list (dlRelocate) and its textures
 * (texFind). Up to OBJ_BANK_SLOTS are loaded at a time (gObjBanks); objFind
 * looks a model up by the crcString of its name. Also here: the level file
 * and record loaders (loadLandscape "LandData", loadRecord "RecKey"), the
 * mesh drawers (meshDraw, meshDrawColour2), the texture loader texLoad, and
 * stopDrawing / startDrawing, the handshake with the graphics thread.
 *
 * Object boundaries and measurements: notes/matching/objbank.md.
 */
/* run 25 opens with this pair: it stays ahead of everything that emits rodata */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "PR/os_message.h"
#include "actor.h"
#include "anim.h"
#include "assets.h"
#include "ball.h"
#include "bullet.h"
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

/* This object's .data: the counter mdlRelocate numbers its "OFTC%d" copies
 * with (game.c resets it). */
s32 gOftcCount = 0;

/* This object's .bss (the part shown): the bank slots. */
ObjBank gObjBanks[OBJ_BANK_SLOTS];

/* A model node as the relocation code sees it (all words). */
typedef struct Obj {
    s32 unk00;
    u8  name[0x10];
    S1 *mesh;
    s32 dl;
    s32 scale;
    s32 pos;
    s32 rot;
    s32 nSub;
    MdlSpr *sub;
    s32 unk30;
    struct Obj *child;
    struct Obj *next;
} Obj;

extern u8 D_802846F8[];

#define EMIT_80153588(vi, fld)                              \
    vert = verts + t->fld;                       \
    col = cols + t->fld;                       \
    gVtxHead[vi].v.ob[0] = vert->x;              \
    gVtxHead[vi].v.ob[1] = vert->y;              \
    gVtxHead[vi].v.ob[2] = vert->z;              \
    gVtxHead[vi].v.flag = 0;                     \
    gVtxHead[vi].v.tc[0] = uv->u;              \
    gVtxHead[vi].v.tc[1] = (uv++)->v;          \
    gVtxHead[vi].v.cn[0] = col->r;              \
    gVtxHead[vi].v.cn[1] = col->g;              \
    gVtxHead[vi].v.cn[2] = col->b;              \
    gVtxHead[vi].v.cn[3] = gDrawAlpha;

#define GVTXW0(n) ((((((n) * 3) << 10) | ((((n) * 3) << 4) - 1)) & 0xFFFF) | (G_VTX << 24))
#define TRI1(v0, v1, v2) (((((v0) * 2) & 0xFF) << 16) | ((((v1) * 2) & 0xFF) << 8) | (((v2) * 2) & 0xFF))
#define EMIT(vi, fld)                              \
    vert = verts + t->fld;                       \
    gVtxHead[vi].v.ob[0] = vert->x;              \
    gVtxHead[vi].v.ob[1] = vert->y;              \
    gVtxHead[vi].v.ob[2] = vert->z;              \
    gVtxHead[vi].v.flag = 0;                     \
    gVtxHead[vi].v.tc[0] = uv->u;              \
    gVtxHead[vi].v.tc[1] = (uv++)->v;          \
    gVtxHead[vi].v.cn[0] = col->r;              \
    gVtxHead[vi].v.cn[1] = col->g;              \
    gVtxHead[vi].v.cn[2] = col->b;              \
    gVtxHead[vi].v.cn[3] = gDrawAlpha;

extern Vtx *gVtxHead;

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

extern Gfx *gDisplayListHead;

extern void osInvalDCache(void *addr, s32 len);
extern void osWritebackDCache(void *addr, s32 len);
extern void osPiStartDma(void *mb, s32 pri, s32 dir, void *devAddr, void *dramAddr, u32 size, void *mq);


/* Not <string.h>'s prototype, which this cc1 would expand inline
 * (notes/matching/objbank.md). */
extern void memcpy(void *dst, void *src, s32 len);

extern s32 sprintf(void *buf, void *fmt, ...);
extern f32 sqrtf(f32 arg0);

#ifdef GLOVER_PORT
/* Native Gfx address words are uintptr_t; the matching tree's 32-bit word
 * took the original address expression directly. */
#define OBJ_W1_PTR(p) ((uintptr_t)(p))
#define OBJ_VTX_PTR(p) ((uintptr_t)(p))
#else
#define OBJ_W1_PTR(p) (p)
#define OBJ_VTX_PTR(p) ((u32)(p))
#endif

#ifndef GLOVER_PORT
static void dlRelocate(u8 *dl, s32 base, Obj *node);
static void mdlRelocate(Obj *node, s32 base);
static f32 meshRadius(Unk80151EC0 *mesh);

/* A bank offset (the low 24 bits) made a pointer into the bank at `base`. */
static s32 objReloc(s32 offset, s32 base) {
    s32 v;

    v = offset & 0xFFFFFF;
    v = v + base;
    return v;
}


/* Relocates a model's display list in place: each G_VTX address, and each
 * G_SETTIMG operand, a texture key, replaced by the texture's pixels (ahead
 * of a G_SETTILE) or its palette (ahead of a G_RDPTILESYNC, the TLUT load).
 * For the models "gball", "cball", "GShinL", "GShinR" and the first
 * "gbl_bt" the operand's address is kept in a global as well. */
static void dlRelocate(u8 *dl, s32 base, Obj *node) {
    u8 *p;
    s32 t;
    s32 *pp;
    Texture *q;

    p = dl;
    for (;;) {
        if (p[0] == 0xB8) {
            return;
        }
        switch (p[0]) {
        case 0x04:
            pp = (s32 *) (p + 4);
            t = *pp;
            t = objReloc(t, base);
            *pp = t;
            p = p + 8;
            break;
        case 0xFD:
            if (p[8] == 0xF5) {
                pp = (s32 *) (p + 4);
                t = *pp;
                texFind(&q, t, 1);
                if (q != 0) {
                    *pp = q->pixels;
                }
                p = p + 0x38;
                if (node->name[0] == 'g' && node->name[1] == 'b' && node->name[2] == 'a' && node->name[3] == 'l' && node->name[4] == 'l' && node->name[5] == 0) {
                    gGballTexWord = pp;
                } else if (node->name[0] == 'c' && node->name[1] == 'b' && node->name[2] == 'a' && node->name[3] == 'l' && node->name[4] == 'l' && node->name[5] == 0) {
                    gCballTexWord = pp;
                } else if (node->name[0] == 'G' && node->name[1] == 'S' && node->name[2] == 'h' && node->name[3] == 'i' && node->name[4] == 'n' && node->name[5] == 'L' && node->name[6] == 0) {
                    gShinTexWords[0] = pp;
                } else if (node->name[0] == 'G' && node->name[1] == 'S' && node->name[2] == 'h' && node->name[3] == 'i' && node->name[4] == 'n' && node->name[5] == 'R' && node->name[6] == 0) {
                    gShinTexWords[1] = pp;
                } else if (gGblBtTexWord == 0 && node->name[0] == 'g' && node->name[1] == 'b' && node->name[2] == 'l' && node->name[3] == '_' && node->name[4] == 'b' && node->name[5] == 't' && node->name[6] == 0) {
                    gGblBtTexWord = pp;
                }
            } else if (p[8] == 0xE8) {
                pp = (s32 *) (p + 4);
                t = *pp;
                texFind(&q, t, 1);
                if (q != 0) {
                    *pp = q->palette;
                }
                p = p + 0x30;
                if (node->name[0] == 'g' && node->name[1] == 'b' && node->name[2] == 'a' && node->name[3] == 'l' && node->name[4] == 'l' && node->name[5] == 0) {
                    gGballPalWord = pp;
                } else if (node->name[0] == 'c' && node->name[1] == 'b' && node->name[2] == 'a' && node->name[3] == 'l' && node->name[4] == 'l' && node->name[5] == 0) {
                    gCballPalWord = pp;
                } else if (node->name[0] == 'G' && node->name[1] == 'S' && node->name[2] == 'h' && node->name[3] == 'i' && node->name[4] == 'n' && node->name[5] == 'L' && node->name[6] == 0) {
                    gShinPalWords[0] = pp;
                } else if (node->name[0] == 'G' && node->name[1] == 'S' && node->name[2] == 'h' && node->name[3] == 'i' && node->name[4] == 'n' && node->name[5] == 'R' && node->name[6] == 0) {
                    gShinPalWords[1] = pp;
                } else if (gGblBtPalWord == 0 && node->name[0] == 'g' && node->name[1] == 'b' && node->name[2] == 'l' && node->name[3] == '_' && node->name[4] == 'b' && node->name[5] == 't' && node->name[6] == 0) {
                    gGblBtPalWord = pp;
                }
            } else {
                p = p + 0x10;
            }
            break;
        default:
            p = p + 8;
            break;
        }
    }
}

/* Relocate one model node and, recursively, its children and siblings. */
static void mdlRelocate(Obj *node, s32 base) {
    s32 sp;
    s32 i;
    u8 buf[16];

    sp = (s32) node->mesh;
    if (sp != 0) {
        node->mesh = (S1 *) objReloc((s32) node->mesh, base);
        node->mesh->verts = objReloc(node->mesh->verts, base);
        if (node->mesh->count != 0) {
            node->mesh->tris = objReloc(node->mesh->tris, base);
            if (node->mesh->colours != 0) {
                node->mesh->colours = objReloc(node->mesh->colours, base);
            }
            if (node->mesh->uvs != 0) {
                node->mesh->uvs = objReloc(node->mesh->uvs, base);
                sprintf(buf, "OFTC%d", gOftcCount++);
                node->mesh->uvsSaved = jalloc(node->mesh->count * 12, 1, buf);
                memcpy((void *) node->mesh->uvsSaved, (void *) node->mesh->uvs, node->mesh->count * 12);
            }
            if (node->mesh->unk1C != 0) {
                node->mesh->unk1C = objReloc(node->mesh->unk1C, base);
            }
            if (node->mesh->textures != 0) {
                node->mesh->textures = (Texture **) objReloc((s32) node->mesh->textures, base);
                for (i = 0; i < node->mesh->count; i++) {
                    texFind(&node->mesh->textures[i], (s32) node->mesh->textures[i], 1);
                }
            }
        }
        if (node->mesh->colours2 != 0) {
            node->mesh->colours2 = objReloc(node->mesh->colours2, base);
        }
    }
    sp = (s32) node->sub;
    if (sp != 0) {
        node->sub = (MdlSpr *) objReloc((s32) node->sub, base);
        for (i = 0; i < node->nSub; i++) {
            texFind(&node->sub[i].pic, (s32) node->sub[i].pic, 1);
        }
    }
    sp = node->dl;
    if (sp != 0) {
        node->dl = objReloc(node->dl, base);
    }
    sp = node->scale;
    if (sp != 0) {
        node->scale = objReloc(node->scale, base);
    }
    sp = node->pos;
    if (sp != 0) {
        node->pos = objReloc(node->pos, base);
    }
    sp = node->rot;
    if (sp != 0) {
        node->rot = objReloc(node->rot, base);
    }
    sp = (s32) node->child;
    if (sp != 0) {
        node->child = (Obj *) objReloc((s32) node->child, base);
    }
    sp = (s32) node->next;
    if (sp != 0) {
        node->next = (Obj *) objReloc((s32) node->next, base);
    }
    if (node->dl != 0) {
        dlRelocate(node->dl, base, node);
    }
    if (node->child != 0) {
        mdlRelocate(node->child, base);
    }
    if (node->next != 0) {
        mdlRelocate(node->next, base);
    }
}
#endif /* !GLOVER_PORT */

/* DMA object bank `bank` into a free slot and relocate its models. */
#ifndef GLOVER_PORT
void objBankLoad(s32 bank) {
    s32 data;
    u8 *romStart;
    u8 *romEnd;
    s32 size;
    s16 i;
    s16 j;
    s32 obj;
    Unk80150EA4Obj *entry;

    i = -1;
    j = 0;
    switch (bank) {
    case OBJ_BANK_TWEEN:
        romStart = D_B03CB680;
        romEnd = D_B03CFB40;
        sprintf(D_802846F8, "TWEEN");
        break;
    case OBJ_BANK_SYSTEM:
        romStart = D_B047D680;
        romEnd = D_B047DA80;
        sprintf(D_802846F8, "SYSTEM");
        break;
    case OBJ_BANK_WAYROOM:
        romStart = D_B0402540;
        romEnd = D_B040A540;
        sprintf(D_802846F8, "WAYROOM");
        break;
    case OBJ_BANK_OUTRO:
        romStart = D_B046B180;
        romEnd = D_B047D680;
        sprintf(D_802846F8, "OUTRO");
        break;
    case OBJ_BANK_PRESENTATION:
        romStart = D_B047DA80;
        romEnd = D_B0485880;
        sprintf(D_802846F8, "PRESENTATION");
        break;
    case OBJ_BANK_FLYTHRU:
        romStart = D_B0485880;
        romEnd = D_B0492500;
        sprintf(D_802846F8, "FLYTHRU");
        break;
    case OBJ_BANK_INTRO:
        romStart = D_B03E15C0;
        romEnd = D_B0402540;
        sprintf(D_802846F8, "INTRO");
        break;
    case OBJ_BANK_HUB_SHARED:
        romStart = D_B037A100;
        romEnd = D_B037EF00;
        sprintf(D_802846F8, "HUB_SHARED");
        break;
    case OBJ_BANK_HUB_PART1:
        romStart = D_B037EF00;
        romEnd = D_B038BC40;
        sprintf(D_802846F8, "HUB_PART1");
        break;
    case OBJ_BANK_HUB_PART2:
        romStart = D_B040A540;
        romEnd = D_B0417340;
        sprintf(D_802846F8, "HUB_PART2");
        break;
    case OBJ_BANK_HUB_PART3:
        romStart = D_B0417340;
        romEnd = D_B04239C0;
        sprintf(D_802846F8, "HUB_PART3");
        break;
    case OBJ_BANK_HUB_PART4:
        romStart = D_B04239C0;
        romEnd = D_B0430040;
        sprintf(D_802846F8, "HUB_PART4");
        break;
    case OBJ_BANK_HUB_PART5:
        romStart = D_B0430040;
        romEnd = D_B043C6C0;
        sprintf(D_802846F8, "HUB_PART5");
        break;
    case OBJ_BANK_HUB_PART6:
        romStart = D_B043C6C0;
        romEnd = D_B0448D00;
        sprintf(D_802846F8, "HUB_PART6");
        break;
    case OBJ_BANK_HUB_PART7:
        romStart = D_B0448D00;
        romEnd = D_B0455640;
        sprintf(D_802846F8, "HUB_PART7");
        break;
    case OBJ_BANK_HUB_PART8:
        romStart = D_B0455640;
        romEnd = D_B0462040;
        sprintf(D_802846F8, "HUB_PART8");
        break;
    case OBJ_BANK_CAVE:
        romStart = D_B03DB380;
        romEnd = D_B03E15C0;
        sprintf(D_802846F8, "CAVE");
        break;
    case OBJ_BANK_ASSAULT_COURSE:
        romStart = D_B0462040;
        romEnd = D_B0465DC0;
        sprintf(D_802846F8, "ASSAULT COURSE");
        break;
    case OBJ_BANK_GENERIC:
        romStart = D_B02607C0;
        romEnd = D_B0282600;
        sprintf(D_802846F8, "GENERIC");
        break;
    case OBJ_BANK_ATLANTIS_SHARED:
        romStart = D_B0282600;
        romEnd = D_B0287700;
        sprintf(D_802846F8, "ATLANTIS_SHARED");
        break;
    case OBJ_BANK_ATLANTIS_L1:
        romStart = D_B0287700;
        romEnd = D_B028C700;
        sprintf(D_802846F8, "ATLANTIS_L1");
        break;
    case OBJ_BANK_ATLANTIS_L2:
        romStart = D_B028C700;
        romEnd = D_B0293680;
        sprintf(D_802846F8, "ATLANTIS_L2");
        break;
    case OBJ_BANK_ATLANTIS_L3A:
        romStart = D_B0293680;
        romEnd = D_B02A0200;
        sprintf(D_802846F8, "ATLANTIS_L3A");
        break;
    case OBJ_BANK_ATLANTIS_BOSS:
        romStart = D_B02A0200;
        romEnd = D_B02B0440;
        sprintf(D_802846F8, "ATLANTIS_BOSS");
        break;
    case OBJ_BANK_ATLANTIS_BONUS:
        romStart = D_B02B0440;
        romEnd = D_B02B1B40;
        sprintf(D_802846F8, "ATLANTIS_BONUS");
        break;
    case OBJ_BANK_CARNIVAL_SHARED:
        romStart = D_B02B1B40;
        romEnd = D_B02B92C0;
        sprintf(D_802846F8, "CARNIVAL_SHARED");
        break;
    case OBJ_BANK_CARNIVAL_L1:
        romStart = D_B02B92C0;
        romEnd = D_B02C5980;
        sprintf(D_802846F8, "CARNIVAL_L1");
        break;
    case OBJ_BANK_CARNIVAL_L2A:
        romStart = D_B02C5980;
        romEnd = D_B02CCA00;
        sprintf(D_802846F8, "CARNIVAL_L2A");
        break;
    case OBJ_BANK_CARNIVAL_L3A:
        romStart = D_B02CCA00;
        romEnd = D_B02D6980;
        sprintf(D_802846F8, "CARNIVAL_L3A");
        break;
    case OBJ_BANK_CARNIVAL_BOSS:
        romStart = D_B02D6980;
        romEnd = D_B02E6540;
        sprintf(D_802846F8, "CARNIVAL_BOSS");
        break;
    case OBJ_BANK_CARNIVAL_BONUS:
        romStart = D_B02E6540;
        romEnd = D_B02E8BC0;
        sprintf(D_802846F8, "CARNIVAL_BONUS");
        break;
    case OBJ_BANK_PIRATES_SHARED:
        romStart = D_B02E8BC0;
        romEnd = D_B02EE880;
        sprintf(D_802846F8, "PIRATES_SHARED");
        break;
    case OBJ_BANK_PIRATES_L1:
        romStart = D_B02EE880;
        romEnd = D_B02F8580;
        sprintf(D_802846F8, "PIRATES_L1");
        break;
    case OBJ_BANK_PIRATES_L2A:
        romStart = D_B02F8580;
        romEnd = D_B0304800;
        sprintf(D_802846F8, "PIRATES_L2A");
        break;
    case OBJ_BANK_PIRATES_L3B:
        romStart = D_B038BC40;
        romEnd = D_B0396D80;
        sprintf(D_802846F8, "PIRATES_L3B");
        break;
    case OBJ_BANK_PIRATES_BOSS:
        romStart = D_B0304800;
        romEnd = D_B0314A40;
        sprintf(D_802846F8, "PIRATES_BOSS");
        break;
    case OBJ_BANK_PIRATES_BONUS:
        romStart = D_B0314A40;
        romEnd = D_B0316400;
        sprintf(D_802846F8, "PIRATES_BONUS");
        break;
    case OBJ_BANK_PREHISTORIC_SHARED:
        romStart = D_B0316400;
        romEnd = D_B0320C80;
        sprintf(D_802846F8, "PREHISTORIC_SHARED");
        break;
    case OBJ_BANK_PREHISTORIC_L1A:
        romStart = D_B0320C80;
        romEnd = D_B0327DC0;
        sprintf(D_802846F8, "PREHISTORIC_L1A");
        break;
    case OBJ_BANK_PREHISTORIC_L2A:
        romStart = D_B0327DC0;
        romEnd = D_B0330840;
        sprintf(D_802846F8, "PREHISTORIC_L2A");
        break;
    case OBJ_BANK_PREHISTORIC_L3B:
        romStart = D_B0396D80;
        romEnd = D_B039E280;
        sprintf(D_802846F8, "PREHISTORIC_L3B");
        break;
    case OBJ_BANK_PREHISTORIC_BOSS:
        romStart = D_B0330840;
        romEnd = D_B0337D80;
        sprintf(D_802846F8, "PREHISTORIC_BOSS");
        break;
    case OBJ_BANK_PREHISTORIC_BONUS:
        romStart = D_B0337D80;
        romEnd = D_B033C5C0;
        sprintf(D_802846F8, "PREHISTORIC_BONUS");
        break;
    case OBJ_BANK_FORTRESS_SHARED:
        romStart = D_B033C5C0;
        romEnd = D_B03458C0;
        sprintf(D_802846F8, "FORTRESS_SHARED");
        break;
    case OBJ_BANK_FORTRESS_L1A:
        romStart = D_B03458C0;
        romEnd = D_B0351400;
        sprintf(D_802846F8, "FORTRESS_L1A");
        break;
    case OBJ_BANK_FORTRESS_L2A:
        romStart = D_B0351400;
        romEnd = D_B035DDC0;
        sprintf(D_802846F8, "FORTRESS_L2A");
        break;
    case OBJ_BANK_FORTRESS_L3B:
        romStart = D_B035DDC0;
        romEnd = D_B0369000;
        sprintf(D_802846F8, "FORTRESS_L3B");
        break;
    case OBJ_BANK_FORTRESS_BONUS:
        romStart = D_B0369000;
        romEnd = D_B036CBC0;
        sprintf(D_802846F8, "FORTRESS_BONUS");
        break;
    case OBJ_BANK_FORTRESS_BOSS:
        romStart = D_B036CBC0;
        romEnd = D_B037A100;
        sprintf(D_802846F8, "FORTRESS_BOSS");
        break;
    case OBJ_BANK_OOTW_SHARED:
        romStart = D_B03D3D80;
        romEnd = D_B03DB380;
        sprintf(D_802846F8, "OOTW_SHARED");
        break;
    case OBJ_BANK_OOTW_L2A:
        romStart = D_B039E280;
        romEnd = D_B03AB800;
        sprintf(D_802846F8, "OOTW_L2A");
        break;
    case OBJ_BANK_OOTW_L2B:
        romStart = D_B03AB800;
        romEnd = D_B03B4540;
        sprintf(D_802846F8, "OOTW_L2B");
        break;
    case OBJ_BANK_OOTW_L3:
        romStart = D_B03B4540;
        romEnd = D_B03BF440;
        sprintf(D_802846F8, "OOTW_L3");
        break;
    case OBJ_BANK_OOTW_BOSS1:
        romStart = D_B03BF440;
        romEnd = D_B03CB680;
        sprintf(D_802846F8, "OOTW_BOSS1");
        break;
    case OBJ_BANK_OOTW_BONUS:
        romStart = D_B03CFB40;
        romEnd = D_B03D3D80;
        sprintf(D_802846F8, "OOTW_BONUS");
        break;
    case OBJ_BANK_TITLE:
        romStart = D_B0465DC0;
        romEnd = D_B046B180;
        sprintf(D_802846F8, "TITLE_BANK");
        break;
    default:
        debugPrint(sprintf(gDebugBuf, "ERROR: no object bank specified....\n"));
        for (;;) {
        }
        break;
    }
    size = romEnd - romStart;
    data = jalloc(DMAGetSize(romStart, romEnd), 0, "ObjBank");
    DMAMemory(data, romStart, romEnd);
    if (data != 0) {
        debugPrint(sprintf(gDebugBuf, "Loaded object bank %s (size %d)\n", D_802846F8, size));
    } else {
        debugPrint(sprintf(gDebugBuf, "Unable to load object bank %s\n", D_802846F8));
        return;
    }
    for (;;) {
        if (gObjBanks[++i].data == 0) {
            break;
        }
    }
    if (i >= OBJ_BANK_SLOTS) {
        debugPrint(sprintf(gDebugBuf, "ERROR:too many object banks\n"));
        return;
    }
    gObjBanks[i].data = (void *)data;
    gObjBanks[i].entries = (ObjBankEntry *) data;
    j = 0;
    for (;;) {
        if (gObjBanks[i].entries[j].obj == 0) {
            break;
        }
        obj = (s32) gObjBanks[i].entries[j].obj;
        gObjBanks[i].entries[j].obj = (ActSkel *) objReloc(obj, data);
        entry = (Unk80150EA4Obj *) gObjBanks[i].entries[j].obj;
        entry->root = objReloc(entry->root, data);
        if (entry->anim != 0) {
            entry->anim = objReloc(entry->anim, data);
            if (((Unk80150EA4Obj *) entry->anim)->segs != 0) {
                ((Unk80150EA4Obj *) entry->anim)->segs = objReloc(((Unk80150EA4Obj *) entry->anim)->segs, data);
            }
        }
        mdlRelocate(entry->root, data);
        j++;
    }
    gObjBanks[i].count = j;
    if (bank == OBJ_BANK_SYSTEM) {
        fadeCreate();
    }
}
#else
/* Native object-bank loading is bridged from the port asset layer
 * (port/game/game_assets.c). */
extern int portObjBankLoad(s32 bank);
void objBankLoad(s32 bank) {
    portObjBankLoad(bank);
}
#endif

/* The distance of a mesh's furthest vertex from its origin. */
static f32 meshRadius(Unk80151EC0 *mesh) {
    s32 i;
    f32 max;
    f32 len;
    Vec3f *v;

    max = 0.0f;
    for (i = 0; i < mesh->nVerts; i++) {
        v = mesh->verts + i;
        len = sqrtf((v->x * v->x) + (v->y * v->y) + (v->z * v->z));
        if (len > max) {
            max = len;
        }
    }
    return max;
}

/* Find the model whose key is `key` in the loaded banks (a message naming
 * `name` when `verbose` and there is none). */
void objFind(ActSkel **out, s32 key, u8 *name, s32 verbose) {
    s32 i;
    s32 j;
    s32 x;

    for (i = 0; i < OBJ_BANK_SLOTS; i++) {
        if (gObjBanks[i].data != 0) {
            x = gObjBanks[i].unk00;
            for (j = 0; j < gObjBanks[i].count; j++) {
                if (gObjBanks[i].entries[j].id == key) {
                    *out = gObjBanks[i].entries[j].obj;
                    return;
                }
            }
        }
    }
    *out = NULL;
    if (name != 0) {
        if (verbose != 0) {
            debugPrint(sprintf(gDebugBuf, "Object '%s' not found\n", name));
            sprintf(gGameState[0].errorText, "LEVEL UNPLAYABLE - %s MISSING", name);
        }
    } else {
        debugPrint(sprintf(gDebugBuf, "Whoops, object '%X' not found!\n", key));
        if (verbose != 0) {
            sprintf(gGameState[0].errorText, "LEVEL UNPLAYABLE - OBJECT MISSING");
        }
    }
    if (verbose != 0) {
        stopDrawing("fondobj");
        gGameState[0].mode = GAME_MODE_ERROR;
    }
    return;
}

/* The node of a model tree whose first word is `key`, or NULL. */
#ifdef GLOVER_PORT
MdlNode *mdlFindNode(MdlNode *tree, s32 key) {
    MdlNode *node = NULL;

    if (tree == NULL) {
        return NULL;
    }
    node = tree;
    if (node->unk00 == key) {
        return node;
    }
    if (tree->child != NULL) {
        node = mdlFindNode(tree->child, key);
        if ((node != NULL) && (node->unk00 == key)) {
            return node;
        }
    }
    if (tree->next != NULL) {
        node = mdlFindNode(tree->next, key);
        if ((node != NULL) && (node->unk00 == key)) {
            return node;
        }
    }
    return NULL;
}
#else
Unk80152220 *mdlFindNode(Unk80152220 *tree, s32 key) {
    Unk80152220 *node = NULL;

    node = tree;
    if (node->key == key) {
        return node;
    }
    if (tree->child != NULL) {
        node = mdlFindNode(tree->child, key);
        if ((node != NULL) && (node->key == key)) {
            return node;
        }
    }
    if (tree->next != NULL) {
        node = mdlFindNode(tree->next, key);
        if ((node != NULL) && (node->key == key)) {
            return node;
        }
    }
    return NULL;
}
#endif


static void objFindNode(void **out, s32 key) {
    s32 i;
    s32 j;
    void *x;
    void *r;

    for (i = 0; i < OBJ_BANK_SLOTS; i++) {
        if (gObjBanks[i].data != 0) {
            for (j = 0; j < gObjBanks[i].count; j++) {
                x = gObjBanks[i].entries[j].obj->root;
                r = mdlFindNode(x, key);
                if (r != 0) {
                    *out = r;
                    return;
                }
            }
        }
    }
    *out = NULL;
    debugPrint(sprintf(gDebugBuf, "Whoops, object '%X' not found!\n", key));
}


#ifdef GLOVER_PORT
u8 *loadLandscape(s32 count) {
    extern u8 *portGameLoadLandscape(s32 count);
    return portGameLoadLandscape(count);
}
#else
u8 *loadLandscape(s32 count) {
    u8 *p;
    u8 *ret;
    s32 i;
    DmaWord size;

    p = D_B0492500;
    for (i = 0; i < count; i++) {
        osInvalDCache(&size, 4);
        osWritebackDCache(&size, 4);
        osPiStartDma(gDmaIoMesg, 0, 0, p, &size, 4, &gDmaMesgQ);
        osRecvMesg(&gDmaMesgQ, 0, OS_MESG_BLOCK);
        p = p + size.v;
        if (p >= D_B04D5890) {
            stopDrawing("loadlandscape");
            gGameState[0].mode = GAME_MODE_ERROR;
            sprintf(gGameState[0].errorText, "LEVEL UNPLAYABLE - NO LEV FILE");
            return 0;
        }
    }
    osInvalDCache(&size, 4);
    osWritebackDCache(&size, 4);
    osPiStartDma(gDmaIoMesg, 0, 0, p, &size, 4, &gDmaMesgQ);
    osRecvMesg(&gDmaMesgQ, 0, OS_MESG_BLOCK);
    ret = jalloc(DMAGetSize(p, p + size.v), 1, "LandData");
    DMAMemory(ret, p, p + size.v);
    return ret;
}
#endif /* GLOVER_PORT */

#ifdef GLOVER_PORT
u8 *loadRecord(s32 count) {
    extern u8 *portGameLoadRecord(s32 count);
    return portGameLoadRecord(count);
}
#else
u8 *loadRecord(s32 count) {
    u8 *p;
    u8 *ret;
    s32 i;
    DmaWord size;

    p = D_B077BBE0;
    for (i = 0; i < count; i++) {
        osInvalDCache(&size, 4);
        osWritebackDCache(&size, 4);
        osPiStartDma(gDmaIoMesg, 0, 0, p, &size, 4, &gDmaMesgQ);
        osRecvMesg(&gDmaMesgQ, 0, OS_MESG_BLOCK);
        p = p + size.v;
        if (p >= D_B077DE20) {
            stopDrawing("loadrecord");
            gGameState[0].mode = GAME_MODE_ERROR;
            sprintf(gGameState[0].errorText, "LEVEL UNPLAYABLE - NO MOO FILE");
            return 0;
        }
    }
    osInvalDCache(&size, 4);
    osWritebackDCache(&size, 4);
    osPiStartDma(gDmaIoMesg, 0, 0, p, &size, 4, &gDmaMesgQ);
    osRecvMesg(&gDmaMesgQ, 0, OS_MESG_BLOCK);
    p = p + 4;
    ret = jalloc(size.v, 1, "RecKey");
    DMAMemory(ret, p, p + size.v);
    return ret;
}
#endif /* GLOVER_PORT */

/* Draw a node's mesh: its vertices in batches, a texture per triangle. */
void meshDraw(MdlNode *node) {
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        int cutout = (node->flags.h.h32 & MDL_FLAG_TOGGLE4) != 0;
        int alphaMode = gRenderXlu != 0
                            ? (cutout ? (PORT_GFX_ALPHA_TEX | PORT_GFX_ALPHA_CUTOUT) : 0)
                            : (cutout ? PORT_GFX_ALPHA_CUTOUT : 0);
        portGfxDrawMeshNode(node, (const f32 (*)[4])gMtxStack.cur.m, 0,
                            (f32)(gDrawAlpha & 0xFF) / 255.0f,
                            gRenderXlu != 0, alphaMode);
        return;
    }
#endif
    s32 batch;
    s32 j;
    s32 tri;
    s32 k;
    MdlMesh *mesh;
    Uv *uv;
    Vec3f *verts;
    Vec3f *vert;
    Tri *tris;
    Tri *t;
    Vtx *vtx;
    s32 batches;
    s32 rest;
    s32 idx;
    Texture *tex;
    RGBA *col;
    RGBA *cols;
    Gfx *gfx;

    tri = 0;
    mesh = node->mesh;
    uv = mesh->uvs;
    verts = mesh->verts;
    tris = mesh->tris;
    batches = mesh->count / 10;
    rest = mesh->count % 10;
    tex = 0;
    cols = mesh->colours;
    gfx = gDisplayListHead++;
    gfx->w0 = G_RDPPIPESYNC << 24;
    gfx->w1 = 0;

    batch = 0;
    for (;;) {
        if (batch >= batches) {
            break;
        }
        vtx = gVtxHead;
        j = 0;
        for (;;) {
            if (j >= 10) {
                break;
            }
            t = tris + tri;
            col = cols + tri;
            EMIT(0, v[0])
            EMIT(1, v[1])
            EMIT(2, v[2])
            tri++;
            gVtxHead = gVtxHead + 3;
            j++;
        }
        gfx = gDisplayListHead++;
        gfx->w0 = GVTXW0(10);
        gfx->w1 = OBJ_VTX_PTR(vtx);
        k = 0;
        for (;;) {
            if (k >= 10) {
                break;
            }
            if (tex != *(node->mesh->textures + (k + tri) - 10)) {
                tex = *(node->mesh->textures + (k + tri) - 10);
                gfx = gDisplayListHead++;
                gfx->w0 = G_RDPPIPESYNC << 24;
                gfx->w1 = 0;
                texLoad(tex);
            }
            gfx = gDisplayListHead++;
            gfx->w0 = G_TRI1 << 24;
            gfx->w1 = TRI1(k * 3 + 2, k * 3, k * 3 + 1);
            k++;
        }
        batch++;
    }

    vtx = gVtxHead;
    j = 0;
    for (;;) {
        if (j >= rest) {
            break;
        }
        t = tris + tri;
        col = cols + tri;
        EMIT(0, v[0])
        EMIT(1, v[1])
        EMIT(2, v[2])
        tri++;
        gVtxHead = gVtxHead + 3;
        j++;
    }

    if (rest != 0) {
        tri = tri - rest;
        gfx = gDisplayListHead++;
        gfx->w0 = GVTXW0(rest);
        gfx->w1 = OBJ_VTX_PTR(vtx);
        idx = 0;
        batch = 0;
        for (;;) {
            if (batch >= rest) {
                break;
            }
            if (tex != node->mesh->textures[tri]) {
                tex = node->mesh->textures[tri];
                gfx = gDisplayListHead++;
                gfx->w0 = G_RDPPIPESYNC << 24;
                gfx->w1 = 0;
                texLoad(tex);
            }
            gfx = gDisplayListHead++;
            gfx->w0 = G_TRI1 << 24;
            gfx->w1 = TRI1(idx++, idx++, idx++);
            tri++;
            batch++;
        }
    }
}

/* meshDraw with the mesh's second colour set (+0x18) and a pipe sync after
 * each vertex load and at the end; mdlDrawNode uses it for MDL_FLAG_COLOUR2
 * nodes. What the second set is (colours or normals) the code does not show. */
void meshDrawColour2(MdlNode *node) {
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        int cutout = (node->flags.h.h32 & MDL_FLAG_TOGGLE4) != 0;
        int alphaMode = gRenderXlu != 0
                            ? (cutout ? (PORT_GFX_ALPHA_TEX | PORT_GFX_ALPHA_CUTOUT) : 0)
                            : (cutout ? PORT_GFX_ALPHA_CUTOUT : 0);
        portGfxDrawMeshNode(node, (const f32 (*)[4])gMtxStack.cur.m, 1,
                            (f32)(gDrawAlpha & 0xFF) / 255.0f,
                            gRenderXlu != 0, alphaMode);
        return;
    }
#endif
    s32 batch;
    s32 j;
    s32 tri;
    s32 k;
    MdlMesh *mesh;
    Uv *uv;
    Vec3f *verts;
    Vec3f *vert;
    Tri *tris;
    Tri *t;
    Vtx *vtx;
    s32 batches;
    s32 rest;
    s32 idx;
    Texture *tex;
    RGBA *col;
    RGBA *cols;
    Gfx *gfx;

    tri = 0;
    mesh = node->mesh;
    uv = mesh->uvs;
    verts = mesh->verts;
    tris = mesh->tris;
    batches = mesh->count / 10;
    rest = mesh->count % 10;
    tex = 0;
    cols = mesh->colours2;
    gfx = gDisplayListHead++;
    gfx->w0 = G_RDPPIPESYNC << 24;
    gfx->w1 = 0;

    batch = 0;
    for (;;) {
        if (batch >= batches) {
            break;
        }
        vtx = gVtxHead;
        j = 0;
        for (;;) {
            if (j >= 10) {
                break;
            }
            t = tris + tri;
            EMIT_80153588(0, v[0])
            EMIT_80153588(1, v[1])
            EMIT_80153588(2, v[2])
            tri++;
            gVtxHead = gVtxHead + 3;
            j++;
        }
        gfx = gDisplayListHead++;
        gfx->w0 = GVTXW0(10);
        gfx->w1 = OBJ_VTX_PTR(vtx);
        gfx = gDisplayListHead++;
        gfx->w0 = G_RDPPIPESYNC << 24;
        gfx->w1 = 0;
        k = 0;
        for (;;) {
            if (k >= 10) {
                break;
            }
            if (tex != *(node->mesh->textures + (k + tri) - 10)) {
                tex = *(node->mesh->textures + (k + tri) - 10);
                gfx = gDisplayListHead++;
                gfx->w0 = G_RDPPIPESYNC << 24;
                gfx->w1 = 0;
                texLoad(tex);
            }
            gfx = gDisplayListHead++;
            gfx->w0 = G_TRI1 << 24;
            gfx->w1 = TRI1(k * 3 + 2, k * 3, k * 3 + 1);
            k++;
        }
        batch++;
    }

    vtx = gVtxHead;
    j = 0;
    for (;;) {
        if (j >= rest) {
            break;
        }
        t = tris + tri;
        EMIT_80153588(0, v[0])
        EMIT_80153588(1, v[1])
        EMIT_80153588(2, v[2])
        tri++;
        gVtxHead = gVtxHead + 3;
        j++;
    }

    if (rest != 0) {
        tri = tri - rest;
        gfx = gDisplayListHead++;
        gfx->w0 = GVTXW0(rest);
        gfx->w1 = OBJ_VTX_PTR(vtx);
        idx = 0;
        batch = 0;
        for (;;) {
            if (batch >= rest) {
                break;
            }
            if (tex != node->mesh->textures[tri]) {
                tex = node->mesh->textures[tri];
                gfx = gDisplayListHead++;
                gfx->w0 = G_RDPPIPESYNC << 24;
                gfx->w1 = 0;
                texLoad(tex);
            }
            gfx = gDisplayListHead++;
            gfx->w0 = G_TRI1 << 24;
            gfx->w1 = TRI1(idx++, idx++, idx++);
            tri++;
            batch++;
        }
    }
    gfx = gDisplayListHead++;
    gfx->w0 = G_RDPPIPESYNC << 24;
    gfx->w1 = 0;
}

/* gDPLoadTextureBlock by the texture's pixel size, a 16-bit block load or an
 * 8- or 4-bit one behind a gDPLoadTLUT of its palette; the tile mirrors in s
 * and t while gTexMirror is set. */
void texLoad(Texture *tex) {
    Gfx *gfx;
#ifdef GLOVER_PORT
    (void)tex;
    (void)gfx;
    return; /* textures upload lazily in the GL renderer */
#endif
    if (tex == 0) {
        return;
    }
    switch (tex->siz) {

    case G_IM_SIZ_16b:
        gfx = gDisplayListHead++;
        gfx->w0 = (G_SETOTHERMODE_H << 24) | 0x000E02;
        gfx->w1 = 0;
        if (gTexMirror != 0) {
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTIMG << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = OBJ_W1_PTR(tex->pixels);
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = 0x07000000 | 0 | (1 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (1 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPLOADSYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_LOADBLOCK << 24;
            gfx->w1 = 0x07000000 | ((MIN(tex->width * tex->height - 1, 0x7FF)) & 0xFFF) << 12 | (((0x800 + MAX(1, tex->width * 2 / 8) - 1) / MAX(1, tex->width * 2 / 8)) & 0xFFF);
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPPIPESYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19) | (((tex->width * 2 + 7) >> 3) & 0x1FF) << 9 | 0;
            gfx->w1 = 0 | 0 | (1 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (1 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_SETTILESIZE << 24;
            gfx->w1 = 0 | (((tex->width - 1) << 2) & 0xFFF) << 12 | (((tex->height - 1) << 2) & 0xFFF);
        } else {
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTIMG << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = OBJ_W1_PTR(tex->pixels);
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = 0x07000000 | 0 | (0 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (0 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPLOADSYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_LOADBLOCK << 24;
            gfx->w1 = 0x07000000 | ((MIN(tex->width * tex->height - 1, 0x7FF)) & 0xFFF) << 12 | (((0x800 + MAX(1, tex->width * 2 / 8) - 1) / MAX(1, tex->width * 2 / 8)) & 0xFFF);
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPPIPESYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19) | (((tex->width * 2 + 7) >> 3) & 0x1FF) << 9 | 0;
            gfx->w1 = 0 | 0 | (0 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (0 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_SETTILESIZE << 24;
            gfx->w1 = 0 | (((tex->width - 1) << 2) & 0xFFF) << 12 | (((tex->height - 1) << 2) & 0xFFF);
        }
        break;
    case G_IM_SIZ_8b:
        gfx = gDisplayListHead++;
        gfx->w0 = (G_SETOTHERMODE_H << 24) | 0x000E02;
        gfx->w1 = 0x8000;
        gfx = gDisplayListHead++;
        gfx->w0 = (G_SETTIMG << 24) | (G_IM_SIZ_16b << 19);
        gfx->w1 = OBJ_W1_PTR(tex->palette);
        gfx = gDisplayListHead++;
        gfx->w0 = G_RDPTILESYNC << 24;
        gfx->w1 = 0;
        gfx = gDisplayListHead++;
        gfx->w0 = (G_SETTILE << 24) | 0x000100;
        gfx->w1 = 0x07000000;
        gfx = gDisplayListHead++;
        gfx->w0 = G_RDPLOADSYNC << 24;
        gfx->w1 = 0;
        gfx = gDisplayListHead++;
        gfx->w0 = G_LOADTLUT << 24;
        gfx->w1 = 0x073FC000;
        gfx = gDisplayListHead++;
        gfx->w0 = G_RDPPIPESYNC << 24;
        gfx->w1 = 0;
        if (gTexMirror != 0) {
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTIMG << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = OBJ_W1_PTR(tex->pixels);
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = 0x07000000 | 0 | (1 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (1 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPLOADSYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_LOADBLOCK << 24;
            gfx->w1 = 0x07000000 | ((MIN(((tex->width * tex->height + 1) >> 1) - 1, 0x7FF)) & 0xFFF) << 12 | (((0x800 + MAX(1, tex->width / 8) - 1) / MAX(1, tex->width / 8)) & 0xFFF);
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPPIPESYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_8b << 19) | (((tex->width + 7) >> 3) & 0x1FF) << 9 | 0;
            gfx->w1 = 0 | 0 | (1 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (1 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_SETTILESIZE << 24;
            gfx->w1 = 0 | (((tex->width - 1) << 2) & 0xFFF) << 12 | (((tex->height - 1) << 2) & 0xFFF);
        } else {
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTIMG << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = OBJ_W1_PTR(tex->pixels);
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = 0x07000000 | 0 | (0 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (0 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPLOADSYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_LOADBLOCK << 24;
            gfx->w1 = 0x07000000 | ((MIN(((tex->width * tex->height + 1) >> 1) - 1, 0x7FF)) & 0xFFF) << 12 | (((0x800 + MAX(1, tex->width / 8) - 1) / MAX(1, tex->width / 8)) & 0xFFF);
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPPIPESYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_8b << 19) | (((tex->width + 7) >> 3) & 0x1FF) << 9 | 0;
            gfx->w1 = 0 | 0 | (0 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (0 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_SETTILESIZE << 24;
            gfx->w1 = 0 | (((tex->width - 1) << 2) & 0xFFF) << 12 | (((tex->height - 1) << 2) & 0xFFF);
        }
        break;
    case G_IM_SIZ_4b:
        gfx = gDisplayListHead++;
        gfx->w0 = (G_SETOTHERMODE_H << 24) | 0x000E02;
        gfx->w1 = 0x8000;
        gfx = gDisplayListHead++;
        gfx->w0 = (G_SETTIMG << 24) | (G_IM_SIZ_16b << 19);
        gfx->w1 = OBJ_W1_PTR(tex->palette);
        gfx = gDisplayListHead++;
        gfx->w0 = G_RDPTILESYNC << 24;
        gfx->w1 = 0;
        gfx = gDisplayListHead++;
        gfx->w0 = (G_SETTILE << 24) | 0x000100;
        gfx->w1 = 0x07000000;
        gfx = gDisplayListHead++;
        gfx->w0 = G_RDPLOADSYNC << 24;
        gfx->w1 = 0;
        gfx = gDisplayListHead++;
        gfx->w0 = G_LOADTLUT << 24;
        gfx->w1 = 0x0703C000;
        gfx = gDisplayListHead++;
        gfx->w0 = G_RDPPIPESYNC << 24;
        gfx->w1 = 0;
        if (gTexMirror != 0) {
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTIMG << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = OBJ_W1_PTR(tex->pixels);
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = 0x07000000 | 0 | (1 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (1 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPLOADSYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_LOADBLOCK << 24;
            gfx->w1 = 0x07000000 | ((MIN(((tex->width * tex->height + 3) >> 2) - 1, 0x7FF)) & 0xFFF) << 12 | (((0x800 + MAX(1, tex->width / 16) - 1) / MAX(1, tex->width / 16)) & 0xFFF);
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPPIPESYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_4b << 19) | (((tex->width / 2 + 7) >> 3) & 0x1FF) << 9 | 0;
            gfx->w1 = 0 | 0 | (1 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (1 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_SETTILESIZE << 24;
            gfx->w1 = 0 | (((tex->width - 1) << 2) & 0xFFF) << 12 | (((tex->height - 1) << 2) & 0xFFF);
        } else {
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTIMG << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = OBJ_W1_PTR(tex->pixels);
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_16b << 19);
            gfx->w1 = 0x07000000 | 0 | (0 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (0 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPLOADSYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_LOADBLOCK << 24;
            gfx->w1 = 0x07000000 | ((MIN(((tex->width * tex->height + 3) >> 2) - 1, 0x7FF)) & 0xFFF) << 12 | (((0x800 + MAX(1, tex->width / 16) - 1) / MAX(1, tex->width / 16)) & 0xFFF);
            gfx = gDisplayListHead++;
            gfx->w0 = G_RDPPIPESYNC << 24;
            gfx->w1 = 0;
            gfx = gDisplayListHead++;
            gfx->w0 = (G_SETTILE << 24) | ((tex->fmt & 7) << 21) | (G_IM_SIZ_4b << 19) | (((tex->width / 2 + 7) >> 3) & 0x1FF) << 9 | 0;
            gfx->w1 = 0 | 0 | (0 << 18) | ((tex->maskt & 0xF) << 14) | 0 | (0 << 8) | ((tex->masks & 0xF) << 4) | 0;
            gfx = gDisplayListHead++;
            gfx->w0 = G_SETTILESIZE << 24;
            gfx->w1 = 0 | (((tex->width - 1) << 2) & 0xFFF) << 12 | (((tex->height - 1) << 2) & 0xFFF);
        }
        break;
    }
}

#ifdef GLOVER_PORT
/* The port host loop is the graphics thread; the cross-thread handshake
 * becomes two flag stores. */
void stopDrawing(char *requester) {
    (void)requester;
    gDrawRequest = 0;
    gDrawActive = 0;
    gDrawStopped = 1;
}

void startDrawing(char *requester) {
    (void)requester;
    gDrawRequest = 1;
    gDrawActive = 1;
    gDrawStopped = 0;
    gDrawBackdropsOnly = 0;
}
#else
/* Ask the graphics thread to stop drawing and wait until it has; `requester`
 * names the caller in the message. */
void stopDrawing(char *requester) {
    if (gDrawRequest == 1) {
        debugPrint(sprintf(gDebugBuf, "Stop Drawing Requested from '%s'\n", requester));
    }
    gDrawRequest = 0;
    for (;;) {
        if (gDrawActive != 1) {
            break;
        }
    }
    gDrawStopped = 1;
}

/* Ask the graphics thread to draw again and wait until it does. */
void startDrawing(char *requester) {
    if (gDrawRequest == 0) {
        debugPrint(sprintf(gDebugBuf, "Start Drawing Requested from '%s'\n", requester));
    }
    gDrawRequest = 1;
    for (;;) {
        if (gDrawActive != 0) {
            break;
        }
    }
    gDrawStopped = 0;
    gDrawBackdropsOnly = 0;
}
#endif /* !GLOVER_PORT */


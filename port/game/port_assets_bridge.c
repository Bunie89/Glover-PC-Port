/*
 * Native asset service and game-record bridges.
 *
 * The ROM is parsed once by port/assets; this file owns the process-wide
 * gp_rom/gp_texture_set and turns gp_texture records into the game's native
 * Texture/TexPalAnim records.  Object, landscape and audio bridges follow.
 */
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "assets.h"
#include "anim.h"
#include "ball.h"
#include "game.h"
#include "jalloc.h"
#include "draw.h"
#include "landload.h"
#include "main.h"
#include "objbank.h"
#include "player.h"
#include "texbank.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port_assets.h"
#include "port_gfx.h"

typedef struct port_game_texbank {
    gp_texture_bank  native;       /* owned by this record */
    Texture         *records;
    size_t           count;
    int              slot;
    void            *marker;       /* gTexBanks[slot].data while this bank is live */
    int              active;
    TexPalAnim      *pal_anims[PAL_ANIM_MAX];
    size_t           pal_anim_count;
} port_game_texbank;

typedef struct port_dead_texbank {
    port_game_texbank bank;
    struct port_dead_texbank *next;
} port_dead_texbank;

static gp_rom        sRom;
static gp_error      sAssetError;
static int           sAssetsReady;
static port_game_texbank sGameTexBanks[64];
static size_t        sGameTexBankCount;
static port_dead_texbank *sRetiredTexBanks;
static gp_landscape_record *sLandscapes;
static size_t        sLandscapeCount;
static int           sLandscapesReady;
static gp_demo_record *sDemoRecords;
static size_t        sDemoRecordCount;
static int           sDemoRecordsReady;

static void portGameObjBankCleanup(int releaseGameHeap);
static void portGameObjBankReap(void);
static void portGameTexBankReap(void);

/* Native GL texture lookup for asset-mesh conversion: a display-list
 * G_SETTIMG word holds a gp_texture pixels/palette pointer; find the game
 * Texture record built from it. */
static Texture *portGameTextureByPointer(const void *ptr) {
    size_t i;
    if (ptr == NULL) return NULL;
    for (i = 0; i < sGameTexBankCount; i++) {
        port_game_texbank *bank = &sGameTexBanks[i];
        size_t j;
        if (!bank->active) continue;
        for (j = 0; j < bank->count; j++) {
            if ((const void *)bank->records[j].pixels == ptr ||
                (bank->records[j].palette != NULL &&
                 (const void *)bank->records[j].palette == ptr)) {
                return &bank->records[j];
            }
        }
    }
    return NULL;
}

static Texture *portGameAssetTextureLookup(void *ctx, const void *ptr) {
    (void)ctx;
    return portGameTextureByPointer(ptr);
}

/* Resolve a dynamic (ball/glove) texture word pair at draw time: the live
 * word values are the current Texture's pixels/palette pointers. */
static Texture *portGameSpecialResolve(void *ctx, const uintptr_t *texWord,
                                       const uintptr_t *palWord) {
    Texture *t;
    (void)ctx;
    if (texWord != NULL) {
        t = portGameTextureByPointer((const void *)(uintptr_t)*texWord);
        if (t != NULL) return t;
    }
    if (palWord != NULL) {
        t = portGameTextureByPointer((const void *)(uintptr_t)*palWord);
        if (t != NULL) return t;
    }
    return NULL;
}

int portAssetsInit(const char *romPath) {
    if (sAssetsReady) return 1;
    memset(&sAssetError, 0, sizeof(sAssetError));
    if (!gp_rom_load_file(romPath, &sRom, &sAssetError)) {
        fprintf(stderr, "glover_port: error: %s\n", sAssetError.message);
        return 0;
    }
    if (!gp_rom_verify(&sRom, &sAssetError)) {
        fprintf(stderr, "glover_port: error: %s\n", sAssetError.message);
        gp_rom_close(&sRom);
        return 0;
    }
    gPortRom = sRom.data;
    sAssetsReady = 1;
    portGfxSetSpecialResolver(portGameSpecialResolve, NULL);
    return 1;
}

static void portGameTexBankFreeRecords(port_game_texbank *bank) {
    size_t i;
    for (i = 0; i < bank->pal_anim_count; i++) {
        free(bank->pal_anims[i]);
        bank->pal_anims[i] = NULL;
    }
    bank->pal_anim_count = 0;
    free(bank->records);
    bank->records = NULL;
    bank->count = 0;
    gp_texture_bank_free(&bank->native);
    portGfxInvalidateTextures();
}

static int portGamePalAnimLive(const TexPalAnim *anim) {
    size_t i;
    size_t count = (size_t)gPalAnimTexCount;
    if (count > PAL_ANIM_MAX) count = PAL_ANIM_MAX;
    for (i = 0; i < count; i++) {
        if (gPalAnimTex[i] == anim) return 1;
    }
    return 0;
}

static int portGameTexBankHasLivePalAnim(const port_game_texbank *bank) {
    size_t i;
    for (i = 0; i < bank->pal_anim_count; i++) {
        if (portGamePalAnimLive(bank->pal_anims[i])) return 1;
    }
    return 0;
}

/* Free retired banks once the game no longer references any of their
 * palette-animation records from gPalAnimTex. */
static void portGameRetiredTexBanksReap(void) {
    port_dead_texbank **pp = &sRetiredTexBanks;
    while (*pp != NULL) {
        port_dead_texbank *node = *pp;
        if (!portGameTexBankHasLivePalAnim(&node->bank)) {
            *pp = node->next;
            portGameTexBankFreeRecords(&node->bank);
            free(node);
        } else {
            pp = &node->next;
        }
    }
}

void portAssetsShutdown(void) {
    size_t i;
    if (!sAssetsReady) return;
    portGameObjBankCleanup(1);
    for (i = 0; i < sGameTexBankCount; i++) {
        portGameTexBankFreeRecords(&sGameTexBanks[i]);
        memset(&sGameTexBanks[i], 0, sizeof(sGameTexBanks[i]));
    }
    sGameTexBankCount = 0;
    while (sRetiredTexBanks != NULL) {
        port_dead_texbank *node = sRetiredTexBanks;
        sRetiredTexBanks = node->next;
        portGameTexBankFreeRecords(&node->bank);
        free(node);
    }
    for (i = 0; i < PAL_ANIM_MAX; i++) {
        gPalAnimTex[i] = NULL;
    }
    gPalAnimTexCount = 0;
    if (sLandscapesReady) {
        gp_landscape_table_free(sLandscapes);
        sLandscapes = NULL;
        sLandscapeCount = 0;
        sLandscapesReady = 0;
    }
    if (sDemoRecordsReady) {
        gp_demo_table_free(sDemoRecords, sDemoRecordCount);
        sDemoRecords = NULL;
        sDemoRecordCount = 0;
        sDemoRecordsReady = 0;
    }
    portGfxSetSpecialResolver(NULL, NULL);
    gp_rom_close(&sRom);
    gPortRom = NULL;
    sAssetsReady = 0;
}

int portAssetsReady(void) { return sAssetsReady; }

const gp_rom *portAssetsRom(void) { return sAssetsReady ? &sRom : NULL; }

static const Texture *port_game_find_texture(const gp_texture *native, size_t count,
                                             const Texture *records, uint32_t id,
                                             size_t *index_out) {
    size_t i;
    (void)native; (void)count;
    for (i = 0; i < count; i++) {
        if ((uint32_t)records[i].id == id) {
            if (index_out != NULL) *index_out = i;
            return &records[i];
        }
    }
    return NULL;
}

static void portGameTexBankReap(void) {
    size_t i;
    size_t w = 0;

    portGameRetiredTexBanksReap();
    for (i = 0; i < sGameTexBankCount; i++) {
        port_game_texbank *bank = &sGameTexBanks[i];
        if (!bank->active) continue;
        if (bank->slot < 0 || bank->slot >= TEX_BANK_SLOTS ||
            gTexBanks[bank->slot].data != bank->marker) {
            if (portGameTexBankHasLivePalAnim(bank)) {
                port_dead_texbank *node = (port_dead_texbank *)calloc(1, sizeof(*node));
                if (node != NULL) {
                    node->bank = *bank;
                    node->next = sRetiredTexBanks;
                    sRetiredTexBanks = node;
                    memset(bank, 0, sizeof(*bank));
                    continue;
                }
            }
            portGameTexBankFreeRecords(bank);
            memset(bank, 0, sizeof(*bank));
            continue;
        }
        if (w != i) {
            sGameTexBanks[w] = *bank;
            memset(bank, 0, sizeof(*bank));
        }
        w++;
    }
    sGameTexBankCount = w;
}

int portGameTexBankLoad(s32 bank) {
    const gp_asset_entry *entry;
    gp_texture_bank parsed;
    Texture *records;
    size_t i;
    int slot;
    void *marker;
    size_t native_count;
    port_game_texbank *game;

    if (!sAssetsReady) {
        fprintf(stderr, "glover_port: texture bank %d requested before ROM load\n", bank);
        return 0;
    }
    portGameTexBankReap();
    entry = gp_asset_find_bank(GP_ASSET_TEXBANK, bank);
    if (entry == NULL) {
        fprintf(stderr, "glover_port: no texture bank id %d in catalog\n", bank);
        return 0;
    }
    if (!gp_texture_bank_load(&sRom, entry, &parsed, &sAssetError)) {
        fprintf(stderr, "glover_port: error: %s\n", sAssetError.message);
        return 0;
    }
    native_count = parsed.count;
    records = (Texture *)calloc(native_count != 0 ? native_count : 1,
                                sizeof(Texture));
    if (records == NULL) {
        gp_texture_bank_free(&parsed);
        return 0;
    }
    for (i = 0; i < native_count; i++) {
        const gp_texture *g = &parsed.textures[i];
        Texture *t = &records[i];
        t->id = (s32)g->id;
        t->cycleFirst = g->cycle_first;
        t->cycleLast = g->cycle_last;
        t->flags = g->flags;
        t->palSpeed = g->cycle_speed;
        t->palPhase = g->cycle_phase;
        t->width = g->width;
        t->height = g->height;
        t->masks = g->mask_s;
        t->maskt = g->mask_t;
        t->size = (s32)g->entry_size;
        switch (gp_texture_kind_of(g)) {
        case GP_TEX_KIND_CI4:
            t->fmt = G_IM_FMT_CI; t->siz = G_IM_SIZ_4b; break;
        case GP_TEX_KIND_CI8:
            t->fmt = G_IM_FMT_CI; t->siz = G_IM_SIZ_8b; break;
        case GP_TEX_KIND_IA16:
            t->fmt = G_IM_FMT_IA; t->siz = G_IM_SIZ_16b; break;
        default:
            t->fmt = G_IM_FMT_RGBA; t->siz = G_IM_SIZ_16b; break;
        }
        t->pixels = g->pixels;
        t->palette = g->palette;
    }

    if (bank == TEX_BANK_FONT) {
        slot = 0;
        if (gTexBanks[0].data != NULL) {
            jfree(&gTexBanks[0].data);
            gTexBanks[0].data = NULL;
        }
    } else {
        slot = 0;
        while (slot < TEX_BANK_SLOTS && gTexBanks[slot].data != NULL) slot++;
        if (slot >= TEX_BANK_SLOTS) {
            fprintf(stderr, "glover_port: too many texture banks loaded\n");
            free(records);
            gp_texture_bank_free(&parsed);
            return 0;
        }
    }
    marker = jalloc(1, 0, "TexBank");
    if (marker == NULL) {
        free(records);
        gp_texture_bank_free(&parsed);
        return 0;
    }
    if (sGameTexBankCount >= sizeof(sGameTexBanks) / sizeof(sGameTexBanks[0])) {
        jfree(&marker);
        free(records);
        gp_texture_bank_free(&parsed);
        return 0;
    }
    game = &sGameTexBanks[sGameTexBankCount++];
    memset(game, 0, sizeof(*game));
    game->native = parsed;
    game->records = records;
    game->count = native_count;
    game->slot = slot;
    game->marker = marker;
    game->active = 1;

    gTexBanks[slot].data = marker;
    gTexBanks[slot].first = (u8 *)records;
    gTexBanks[slot].count = (s32)native_count;

    for (i = 0; i < native_count; i++) {
        if (game->native.textures[i].flags & TEX_FLAG_PAL_ANIM) {
            TexPalAnim *p;
            if (gPalAnimTexCount >= PAL_ANIM_MAX ||
                game->pal_anim_count >= PAL_ANIM_MAX) {
                break;
            }
            p = (TexPalAnim *)calloc(1, sizeof(*p));
            if (p == NULL) break;
            p->id = records[i].id;
            p->palFirst = records[i].cycleFirst;
            p->palLast = records[i].cycleLast;
            p->palSpeed = records[i].palSpeed;
            p->palPhase = records[i].palPhase;
            p->texture = &records[i];
            p->palette = (u16 *)records[i].palette;
            game->pal_anims[game->pal_anim_count++] = p;
            gPalAnimTex[gPalAnimTexCount++] = p;
        }
    }
    (void)port_game_find_texture;
    return 1;
}

void portGameTexFind(Texture **out, s32 key, s32 verbose) {
    int slot;
    if (out == NULL) return;
    portGameTexBankReap();
    /* Match texFind exactly: loaded slots are searched newest (highest
     * slot index) first, not in load-call order. */
    for (slot = TEX_BANK_SLOTS - 1; slot >= 0; slot--) {
        size_t i, j;
        if (gTexBanks[slot].data == NULL) continue;
        for (i = 0; i < sGameTexBankCount; i++) {
            port_game_texbank *bank = &sGameTexBanks[i];
            if (!bank->active || bank->slot != slot) continue;
            for (j = 0; j < bank->count; j++) {
                if ((s32)bank->records[j].id == key) {
                    *out = &bank->records[j];
                    return;
                }
            }
            break;
        }
    }
    *out = NULL;
    if (verbose != 0) {
        debugPrint(sprintf(gDebugBuf, "Whoops, texture '%X' not found!\n", key));
    }
}

/* ---- landscapes and demo records --------------------------------------- */

static int portEnsureLandscapeTable(void) {
    if (sLandscapesReady) return 1;
    if (!sAssetsReady) return 0;
    if (!gp_landscape_table_load(&sRom, &sLandscapes, &sLandscapeCount,
                                 &sAssetError)) {
        fprintf(stderr, "glover_port: error: %s\n", sAssetError.message);
        return 0;
    }
    sLandscapesReady = 1;
    return 1;
}

static int portEnsureDemoTable(void) {
    if (sDemoRecordsReady) return 1;
    if (!sAssetsReady) return 0;
    if (!gp_demo_table_load(&sRom, &sDemoRecords, &sDemoRecordCount,
                            &sAssetError)) {
        fprintf(stderr, "glover_port: error: %s\n", sAssetError.message);
        return 0;
    }
    sDemoRecordsReady = 1;
    return 1;
}

u8 *portGameLoadLandscape(s32 count) {
    const gp_landscape_record *rec;
    gp_span raw;
    uint8_t *unpacked = NULL;
    size_t unpacked_size = 0;
    int was_fla2 = 0;
    u8 *ret;

    if (!portEnsureLandscapeTable() || count < 0 ||
        (size_t)count >= sLandscapeCount) {
        stopDrawing("loadlandscape");
        gGameState[0].mode = GAME_MODE_ERROR;
        sprintf(gGameState[0].errorText, "LEVEL UNPLAYABLE - NO LEV FILE");
        return NULL;
    }
    rec = &sLandscapes[count];
    if (!gp_rom_span_range(&sRom, rec->rom_offset,
                           rec->rom_offset + rec->size_word, &raw) ||
        !gp_unpack_maybe_fla2(raw, &unpacked, &unpacked_size, &was_fla2,
                              &sAssetError)) {
        fprintf(stderr, "glover_port: error: %s\n", sAssetError.message);
        stopDrawing("loadlandscape");
        gGameState[0].mode = GAME_MODE_ERROR;
        sprintf(gGameState[0].errorText, "LEVEL UNPLAYABLE - NO LEV FILE");
        return NULL;
    }
    (void)was_fla2;
    ret = (u8 *)jalloc((s32)unpacked_size, 1, "LandData");
    if (ret != NULL) {
        memcpy(ret, unpacked, unpacked_size);
    }
    free(unpacked);
    return ret;
}

u8 *portGameLoadRecord(s32 count) {
    const gp_demo_record *rec;
    size_t bytes;
    u8 *ret;

    if (!portEnsureDemoTable() || count < 0 ||
        (size_t)count >= sDemoRecordCount) {
        stopDrawing("loadrecord");
        gGameState[0].mode = GAME_MODE_ERROR;
        sprintf(gGameState[0].errorText, "LEVEL UNPLAYABLE - NO MOO FILE");
        return NULL;
    }
    rec = &sDemoRecords[count];
    bytes = rec->word_count * sizeof(s16);
    ret = (u8 *)jalloc((s32)bytes, 1, "RecKey");
    if (ret != NULL) {
        memcpy(ret, rec->words, bytes);
    }
    return ret;
}

/* ---- object banks ------------------------------------------------------ */

typedef struct port_game_objbank {
    gp_obj_bank native;
    MdlNode   **node_map;
    int          slot;
    void        *marker;
    int          active;
    u8          *bump;
    size_t       bump_left;
} port_game_objbank;

static port_game_objbank sGameObjBanks[32];
static size_t sGameObjBankCount;

static void portGameObjBankReap(void) {
    size_t i;
    size_t w = 0;

    for (i = 0; i < sGameObjBankCount; i++) {
        port_game_objbank *bank = &sGameObjBanks[i];
        if (!bank->active) continue;
        if (bank->slot < 0 || bank->slot >= OBJ_BANK_SLOTS ||
            gObjBanks[bank->slot].data != bank->marker) {
            size_t ni;
            if (bank->node_map != NULL) {
                for (ni = 0; ni < bank->native.node_count; ni++) {
                    if (bank->node_map[ni] != NULL) {
                        portGfxForgetAssetNode(bank->node_map[ni]);
                    }
                }
            }
            free(bank->node_map);
            bank->node_map = NULL;
            gp_obj_bank_free(&bank->native);
            memset(bank, 0, sizeof(*bank));
            continue;
        }
        if (w != i) {
            sGameObjBanks[w] = *bank;
        }
        w++;
    }
    sGameObjBankCount = w;
}

static void portGameObjBankCleanup(int releaseGameHeap) {
    size_t i;

    for (i = 0; i < sGameObjBankCount; i++) {
        port_game_objbank *bank = &sGameObjBanks[i];
        if (!bank->active) continue;
        if (releaseGameHeap && bank->slot >= 0 && bank->slot < OBJ_BANK_SLOTS &&
            gObjBanks[bank->slot].data == bank->marker) {
            jfree(&gObjBanks[bank->slot].data);
            gObjBanks[bank->slot].entries = NULL;
            gObjBanks[bank->slot].count = 0;
        }
        {
            size_t ni;
            if (bank->node_map != NULL) {
                for (ni = 0; ni < bank->native.node_count; ni++) {
                    if (bank->node_map[ni] != NULL) {
                        portGfxForgetAssetNode(bank->node_map[ni]);
                    }
                }
            }
        }
        free(bank->node_map);
        bank->node_map = NULL;
        gp_obj_bank_free(&bank->native);
        memset(bank, 0, sizeof(*bank));
    }
    sGameObjBankCount = 0;
}

static size_t portGameAlign16(size_t n) {
    return (n + 15u) & ~(size_t)15u;
}

static void *portGameObjBankAlloc(port_game_objbank *bank, size_t size) {
    size_t aligned = portGameAlign16(size);
    void *out;
    if (bank->bump == NULL || bank->bump_left < aligned) {
        return NULL;
    }
    out = bank->bump;
    bank->bump += aligned;
    bank->bump_left -= aligned;
    memset(out, 0, aligned);
    return out;
}

static Texture *portGameTextureFromNative(const gp_texture *g) {
    size_t i;
    if (g == NULL) return NULL;
    for (i = 0; i < sGameTexBankCount; i++) {
        port_game_texbank *bank = &sGameTexBanks[i];
        size_t j;
        if (!bank->active) continue;
        for (j = 0; j < bank->count && j < bank->native.count; j++) {
            if (&bank->native.textures[j] == g) {
                return &bank->records[j];
            }
        }
    }
    return NULL;
}

static MdlNode *portGameNodeConvert(port_game_objbank *bank, gp_node *g) {
    size_t i;
    size_t slot = (size_t)-1;
    MdlNode *n;
    Texture **textures;

    if (g == NULL) return NULL;
    for (i = 0; i < bank->native.node_count; i++) {
        if (bank->native.nodes[i] == g) {
            slot = i;
            if (bank->node_map[i] != NULL) return bank->node_map[i];
            break;
        }
    }

    n = (MdlNode *)portGameObjBankAlloc(bank, sizeof(MdlNode));
    if (n == NULL) return NULL;
    n->unk00 = (s32)g->id;
    if (slot != (size_t)-1) {
        bank->node_map[slot] = n;
    }
    memcpy(n->name, g->name, 9);
    n->alpha = g->alpha;
    n->nScale = g->n_scale;
    n->nPos = g->n_pos;
    n->nRot = g->n_rot;
    n->flags.w = g->flags;
    n->scale = (MdlKey *)g->scale;
    n->pos = (MdlKey *)g->pos;
    n->rot = (MdlKey *)g->rot;

    if (g->mesh != NULL) {
        MdlMesh *m = (MdlMesh *)portGameObjBankAlloc(bank, sizeof(MdlMesh));
        if (m != NULL) {
            m->count = g->mesh->face_count;
            m->numVerts = g->mesh->vertex_count;
            m->verts = (Vec3f *)g->mesh->verts;
            m->tris = (Tri *)g->mesh->tris;
            m->colours = (RGBA *)g->mesh->colours;
            m->uvs = (Uv *)g->mesh->uvs;
            m->colours2 = (RGBA *)g->mesh->colours2;
            if (g->mesh->textures != NULL && g->mesh->face_count > 0) {
                textures = (Texture **)portGameObjBankAlloc(
                    bank, (size_t)g->mesh->face_count * sizeof(Texture *));
                if (textures != NULL) {
                    s32 f;
                    for (f = 0; f < g->mesh->face_count; f++) {
                        textures[f] = portGameTextureFromNative(g->mesh->textures[f]);
                    }
                    m->textures = textures;
                }
            }
            if (g->mesh->uvs != NULL && g->mesh->face_count > 0) {
                char tag[12];
                size_t bytes = (size_t)g->mesh->face_count * 3u * sizeof(Uv);
                m->uvsSaved = (Uv *)jalloc((s32)bytes, 1,
                                           (sprintf(tag, "OFTC%d", gOftcCount++), tag));
                if (m->uvsSaved != NULL) {
                    memcpy(m->uvsSaved, g->mesh->uvs, bytes);
                }
            }
            n->mesh = m;
        }
    }

    if (g->dl != NULL) {
        n->dl = (Gfx *)g->dl;
        {
            PortGfxAsset *asset = portGfxAssetBuild(
                g, &bank->native.special, portGameAssetTextureLookup, NULL);
            if (asset != NULL) {
                portGfxRegisterAssetNode(n, asset);
            }
        }
    }
    if (g->n_sub > 0 && g->sub != NULL) {
        MdlSpr *subs = (MdlSpr *)portGameObjBankAlloc(
            bank, (size_t)g->n_sub * sizeof(MdlSpr));
        if (subs != NULL) {
            s32 s;
            for (s = 0; s < g->n_sub; s++) {
                subs[s].pic = portGameTextureFromNative(g->sub[s].pic);
                subs[s].x = g->sub[s].x;
                subs[s].y = g->sub[s].y;
                subs[s].z = g->sub[s].z;
                subs[s].width = g->sub[s].width;
                subs[s].height = g->sub[s].height;
                subs[s].flags = g->sub[s].flags;
            }
            n->sub = subs;
            n->nSub = g->n_sub;
        }
    }
    if (g->hit != NULL) {
        Hit *h = (Hit *)portGameObjBankAlloc(bank, sizeof(Hit));
        if (h != NULL) {
            memcpy(h, g->hit, sizeof(Hit));
            n->hit = h;
        }
    }
    if (g->child != NULL) n->child = portGameNodeConvert(bank, g->child);
    if (g->next != NULL) n->next = portGameNodeConvert(bank, g->next);
    return n;
}

static ActAnim *portGameAnimConvert(port_game_objbank *bank, gp_anim *g) {
    ActAnim *a;
    AnimSeg *segs;
    s32 i;

    if (g == NULL) return NULL;
    a = (ActAnim *)portGameObjBankAlloc(bank, sizeof(ActAnim));
    if (a == NULL) return NULL;
    a->lastSeg = g->last_seg;
    a->seg = g->seg;
    a->ended = g->ended;
    a->loop = g->loop;
    a->speed = g->speed;
    for (i = 0; i < 5; i++) {
        a->qSeg[i] = g->q_seg[i];
        a->qLoop[i] = g->q_loop[i];
        a->qSpeed[i] = g->q_speed[i];
    }
    a->qLen = g->q_len;
    a->frame = g->frame;
    if (g->segs != NULL && g->seg_count != 0) {
        segs = (AnimSeg *)portGameObjBankAlloc(
            bank, g->seg_count * sizeof(AnimSeg));
        if (segs != NULL) {
            size_t s;
            for (s = 0; s < g->seg_count; s++) {
                segs[s].first = g->segs[s].first;
                segs[s].last = g->segs[s].last;
                segs[s].speed = g->segs[s].speed;
            }
            a->segs = segs;
        }
    }
    return a;
}

static size_t portGameObjBankNativeSize(const gp_obj_bank *parsed) {
    size_t total = portGameAlign16((parsed->count + 1u) * sizeof(ObjBankEntry));
    size_t i;

    for (i = 0; i < parsed->count; i++) {
        gp_anim *anim = parsed->objects[i].anim;
        total += portGameAlign16(sizeof(ActSkel));
        total += portGameAlign16(sizeof(ActAnim));
        if (anim != NULL && anim->seg_count != 0) {
            total += portGameAlign16(anim->seg_count * sizeof(AnimSeg));
        }
    }
    for (i = 0; i < parsed->node_count; i++) {
        gp_node *node = parsed->nodes[i];
        total += portGameAlign16(sizeof(MdlNode));
        if (node->mesh != NULL) {
            total += portGameAlign16(sizeof(MdlMesh));
            if (node->mesh->textures != NULL && node->mesh->face_count > 0) {
                total += portGameAlign16((size_t)node->mesh->face_count *
                                         sizeof(Texture *));
            }
        }
        if (node->n_sub > 0 && node->sub != NULL) {
            total += portGameAlign16((size_t)node->n_sub * sizeof(MdlSpr));
        }
        if (node->hit != NULL) {
            total += portGameAlign16(sizeof(Hit));
        }
    }
    return total;
}

/* Resolve an object bank's texture key against the currently resident
 * texture banks, newest slot first (the real texFind order). */
static const gp_texture *portGameResolveNativeTexture(void *ctx, uint32_t texture_id) {
    int slot;
    (void)ctx;
    portGameTexBankReap();
    for (slot = TEX_BANK_SLOTS - 1; slot >= 0; slot--) {
        size_t i, j;
        if (gTexBanks[slot].data == NULL) continue;
        for (i = 0; i < sGameTexBankCount; i++) {
            port_game_texbank *bank = &sGameTexBanks[i];
            if (!bank->active || bank->slot != slot) continue;
            for (j = 0; j < bank->count && j < bank->native.count; j++) {
                if (bank->native.textures[j].id == texture_id) {
                    return &bank->native.textures[j];
                }
            }
            break;
        }
    }
    return NULL;
}

int portObjBankLoad(s32 bank) {
    const gp_asset_entry *entry;
    port_game_objbank *game;
    gp_obj_bank parsed;
    ObjBankEntry *entries;
    size_t i;
    int slot;

    if (!sAssetsReady) return 0;
    portGameObjBankReap();
    portGameTexBankReap();
    entry = gp_asset_find_bank(GP_ASSET_OBJBANK, bank);
    if (entry == NULL) return 0;
    if (!gp_obj_bank_load(&sRom, entry, portGameResolveNativeTexture, NULL,
                          &parsed, &sAssetError)) {
        fprintf(stderr, "glover_port: error: %s\n", sAssetError.message);
        return 0;
    }
    if (sGameObjBankCount >= sizeof(sGameObjBanks) / sizeof(sGameObjBanks[0])) {
        gp_obj_bank_free(&parsed);
        return 0;
    }
    game = &sGameObjBanks[sGameObjBankCount];
    memset(game, 0, sizeof(*game));
    game->native = parsed;
    game->node_map = (MdlNode **)calloc(parsed.node_count != 0 ? parsed.node_count : 1,
                                        sizeof(MdlNode *));
    if (game->node_map == NULL) {
        gp_obj_bank_free(&parsed);
        return 0;
    }

    {
        size_t total = portGameObjBankNativeSize(&parsed);
        entries = (ObjBankEntry *)jalloc((s32)total, 1, "ObjBank");
        if (entries == NULL) {
            free(game->node_map);
            gp_obj_bank_free(&parsed);
            return 0;
        }
        game->bump = (u8 *)entries +
            portGameAlign16((parsed.count + 1u) * sizeof(ObjBankEntry));
        game->bump_left = total -
            portGameAlign16((parsed.count + 1u) * sizeof(ObjBankEntry));
    }
    for (i = 0; i < parsed.count; i++) {
        ActSkel *skel = (ActSkel *)portGameObjBankAlloc(game, sizeof(ActSkel));
        if (skel == NULL) break;
        skel->root = portGameNodeConvert(game, parsed.objects[i].root);
        skel->anim = portGameAnimConvert(game, parsed.objects[i].anim);
        entries[i].id = (s32)parsed.objects[i].id;
        entries[i].obj = skel;
    }
    entries[i].id = 0;
    entries[i].obj = NULL;

    slot = 0;
    while (slot < OBJ_BANK_SLOTS && gObjBanks[slot].data != NULL) slot++;
    if (slot >= OBJ_BANK_SLOTS) {
        free(game->node_map);
        gp_obj_bank_free(&parsed);
        return 0;
    }
    gObjBanks[slot].data = entries;
    gObjBanks[slot].entries = entries;
    gObjBanks[slot].count = (s32)parsed.count;
    game->slot = slot;
    game->marker = entries;
    game->active = 1;
    sGameObjBankCount++;

    if (parsed.special.gball_tex) gGballTexWord = (TexWord *)parsed.special.gball_tex;
    if (parsed.special.gball_pal) gGballPalWord = (TexWord *)parsed.special.gball_pal;
    if (parsed.special.cball_tex) gCballTexWord = (TexWord *)parsed.special.cball_tex;
    if (parsed.special.cball_pal) gCballPalWord = (TexWord *)parsed.special.cball_pal;
    if (parsed.special.shin_tex[0]) gShinTexWords[0] = (TexWord *)parsed.special.shin_tex[0];
    if (parsed.special.shin_tex[1]) gShinTexWords[1] = (TexWord *)parsed.special.shin_tex[1];
    if (parsed.special.shin_pal[0]) gShinPalWords[0] = (TexWord *)parsed.special.shin_pal[0];
    if (parsed.special.shin_pal[1]) gShinPalWords[1] = (TexWord *)parsed.special.shin_pal[1];
    if (parsed.special.gbl_bt_tex) gGblBtTexWord = (TexWord *)parsed.special.gbl_bt_tex;
    if (parsed.special.gbl_bt_pal) gGblBtPalWord = (TexWord *)parsed.special.gbl_bt_pal;

    if (bank == OBJ_BANK_SYSTEM) {
        fadeCreate();
    }
    return 1;
}

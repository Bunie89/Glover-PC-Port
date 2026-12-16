/*
 * Native asset mesh conversion.
 *
 * The object-bank parser leaves each node's display list in a native decoded
 * command array (gp_gfx/gp_vtx), because that is the format the matching
 * asset parser validates.  At bank load this file walks that list once and
 * bakes it into native triangle batches (positions, normals/colours, UVs,
 * texture record), which is what the OpenGL renderer consumes.  No display
 * list is interpreted at frame time.
 */
#include "port_gfx_internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct SpecialWord {
    const uintptr_t *word;
    int is_palette;
} SpecialWord;

typedef struct BuildState {
    PortGfxAsset *asset;
    SpecialWord specials[12];
    int special_count;
    PortGfxTextureLookupFn lookup;
    void *lookup_ctx;
    gp_vtx vbuf[64];
    int lit;
    int cull;
    int wrapS;
    int wrapT;
    Texture *texture;
    const uintptr_t *tex_word;
    const uintptr_t *pal_word;
} BuildState;

static void collect_specials(BuildState *s, const gp_obj_special_words *sp) {
    if (sp == NULL) return;
    if (sp->gball_tex != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->gball_tex, 0 };
    if (sp->gball_pal != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->gball_pal, 1 };
    if (sp->cball_tex != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->cball_tex, 0 };
    if (sp->cball_pal != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->cball_pal, 1 };
    if (sp->shin_tex[0] != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->shin_tex[0], 0 };
    if (sp->shin_tex[1] != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->shin_tex[1], 0 };
    if (sp->shin_pal[0] != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->shin_pal[0], 1 };
    if (sp->shin_pal[1] != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->shin_pal[1], 1 };
    if (sp->gbl_bt_tex != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->gbl_bt_tex, 0 };
    if (sp->gbl_bt_pal != NULL) s->specials[s->special_count++] = (SpecialWord){ sp->gbl_bt_pal, 1 };
}

static const SpecialWord *find_special(const BuildState *s, const uintptr_t *word) {
    int i;
    for (i = 0; i < s->special_count; i++) {
        if (s->specials[i].word == word) return &s->specials[i];
    }
    return NULL;
}

static int map_wrap(uint32_t cm) {
    switch (cm) {
    case 1: return PORT_GFX_WRAP_MIRROR;
    case 2: return PORT_GFX_WRAP_CLAMP;
    default: return PORT_GFX_WRAP_REPEAT;
    }
}

static PortGfxBatch *current_batch(BuildState *s) {
    PortGfxAsset *a = s->asset;
    PortGfxBatch *b;
    if (a->batch_count > 0) {
        b = &a->batches[a->batch_count - 1];
        if (b->texture == s->texture && b->lit == s->lit && b->cull == s->cull &&
            b->wrapS == s->wrapS && b->wrapT == s->wrapT &&
            b->tex_word == s->tex_word && b->pal_word == s->pal_word) {
            return b;
        }
    }
    {
        PortGfxBatch *grown = (PortGfxBatch *)realloc(
            a->batches, (a->batch_count + 1) * sizeof(PortGfxBatch));
        if (grown == NULL) return NULL;
        a->batches = grown;
        b = &a->batches[a->batch_count++];
        memset(b, 0, sizeof(*b));
        b->texture = s->texture;
        b->tex_word = s->tex_word;
        b->pal_word = s->pal_word;
        b->lit = s->lit;
        b->cull = s->cull;
        b->wrapS = s->wrapS;
        b->wrapT = s->wrapT;
        return b;
    }
}

static int push_vertex(BuildState *s, const gp_vtx *v, Texture *texture,
                       const uintptr_t *tex_word, const uintptr_t *pal_word,
                       int lit, int cull) {
    PortGfxBatch *b = current_batch(s);
    PortGfxVertex *gv;
    if (b == NULL) return 0;
    if (b->vertex_count == b->vertex_capacity) {
        size_t cap = b->vertex_capacity ? b->vertex_capacity * 2 : 64;
        PortGfxVertex *grown = (PortGfxVertex *)realloc(
            b->verts, cap * sizeof(PortGfxVertex));
        if (grown == NULL) return 0;
        b->verts = grown;
        b->vertex_capacity = cap;
    }
    gv = &b->verts[b->vertex_count++];
    gv->x = v->ob[0];
    gv->y = v->ob[1];
    gv->z = v->ob[2];
    if (lit) {
        gv->nx = (float)(signed char)v->cn[0] / 127.0f;
        gv->ny = (float)(signed char)v->cn[1] / 127.0f;
        gv->nz = (float)(signed char)v->cn[2] / 127.0f;
        gv->r = 1.0f; gv->g = 1.0f; gv->b = 1.0f;
    } else {
        gv->nx = 0.0f; gv->ny = 0.0f; gv->nz = 1.0f;
        gv->r = (float)v->cn[0] / 255.0f;
        gv->g = (float)v->cn[1] / 255.0f;
        gv->b = (float)v->cn[2] / 255.0f;
    }
    gv->a = (float)v->cn[3] / 255.0f;
    gv->u = (float)v->tc[0] / 32.0f;
    gv->v = (float)v->tc[1] / 32.0f;
    (void)texture; (void)tex_word; (void)pal_word; (void)cull;
    return 1;
}

static int emit_triangle(BuildState *s, int i0, int i1, int i2) {
    if (i0 < 0 || i1 < 0 || i2 < 0 || i0 >= 64 || i1 >= 64 || i2 >= 64) return 1;
    if (!push_vertex(s, &s->vbuf[i0], s->texture, s->tex_word, s->pal_word, s->lit, s->cull)) return 0;
    if (!push_vertex(s, &s->vbuf[i1], s->texture, s->tex_word, s->pal_word, s->lit, s->cull)) return 0;
    if (!push_vertex(s, &s->vbuf[i2], s->texture, s->tex_word, s->pal_word, s->lit, s->cull)) return 0;
    return 1;
}

PortGfxAsset *portGfxAssetBuild(const gp_node *node,
                                const gp_obj_special_words *special,
                                PortGfxTextureLookupFn lookup, void *ctx) {
    BuildState s;
    PortGfxAsset *asset;
    const gp_gfx *gfx;
    size_t i;

    if (node == NULL || node->dl == NULL || node->dl_count == 0) return NULL;
    memset(&s, 0, sizeof(s));
    s.cull = 2; /* matches the engine's G_CULL_BACK default */
    asset = (PortGfxAsset *)calloc(1, sizeof(*asset));
    if (asset == NULL) return NULL;
    s.asset = asset;
    s.lookup = lookup;
    s.lookup_ctx = ctx;
    collect_specials(&s, special);
    gfx = node->dl;
    for (i = 0; i < node->dl_count; i++) {
        uint32_t w0 = (uint32_t)gfx[i].w0;
        uint32_t w1 = (uint32_t)gfx[i].w1;
        uint8_t op = (uint8_t)(w0 >> 24);
        switch (op) {
        case GP_GFX_SETTIMG: {
            int palette = (i + 1 < node->dl_count) &&
                          (((uint8_t)(gfx[i + 1].w0 >> 24)) == GP_GFX_RDPTILESYNC);
            const void *ptr = (const void *)gfx[i].w1;
            Texture *t = s.lookup != NULL ? s.lookup(s.lookup_ctx, ptr) : NULL;
            const SpecialWord *sp = find_special(&s, &gfx[i].w1);
            if (palette) {
                if (t != NULL) {
                    if (s.texture != NULL && t != s.texture) {
                        s.tex_word = NULL;
                        s.pal_word = NULL;
                    }
                    s.texture = t;
                }
                if (sp != NULL && sp->is_palette) s.pal_word = sp->word;
            } else {
                if (t != NULL) {
                    if (t != s.texture) {
                        s.tex_word = NULL;
                        s.pal_word = NULL;
                    }
                    s.texture = t;
                }
                if (sp != NULL && !sp->is_palette) s.tex_word = sp->word;
            }
            break;
        }
        case GP_GFX_VTX: {
            uint32_t n = (w0 >> 10) & 0x3Fu;
            uint32_t v0 = ((w0 >> 16) & 0xFFu) >> 1;
            const gp_vtx *src = (const gp_vtx *)(uintptr_t)gfx[i].w1;
            uint32_t k;
            if (src != NULL) {
                for (k = 0; k < n && v0 + k < 64; k++) {
                    s.vbuf[v0 + k] = src[k];
                }
            }
            break;
        }
        case GP_GFX_SETTILE: {
            /* Render-tile wrap modes (cms/cmt in w1): 0 wrap, 1 mirror,
             * 2 clamp.  Load tiles (tile 7) do not affect sampling. */
            if (((w1 >> 24) & 7u) == 0) {
                s.wrapS = map_wrap((w1 >> 8) & 3u);
                s.wrapT = map_wrap((w1 >> 18) & 3u);
            }
            break;
        }
        case GP_GFX_MODIFYVTX: {
            uint32_t where = (w0 >> 16) & 0xFFu;
            uint32_t vi = (w0 & 0xFFFFu) >> 1;
            if (vi < 64) {
                if (where == 0x14u) {
                    s.vbuf[vi].tc[0] = (int16_t)(w1 >> 16);
                    s.vbuf[vi].tc[1] = (int16_t)(w1 & 0xFFFFu);
                } else if (where == 0x10u) {
                    s.vbuf[vi].cn[0] = (uint8_t)(w1 >> 24);
                    s.vbuf[vi].cn[1] = (uint8_t)(w1 >> 16);
                    s.vbuf[vi].cn[2] = (uint8_t)(w1 >> 8);
                    s.vbuf[vi].cn[3] = (uint8_t)(w1 & 0xFFu);
                }
            }
            break;
        }
        case GP_GFX_SETGEOMETRYMODE:
            if (w1 & 0x00020000u) s.lit = 1;
            s.cull |= (int)((w1 >> 12) & 3u);
            break;
        case GP_GFX_CLEARGEOMETRYMODE:
            if (w1 & 0x00020000u) s.lit = 0;
            s.cull &= ~(int)((w1 >> 12) & 3u);
            break;
        case GP_GFX_TRI1: {
            uint32_t i0 = ((w1 >> 16) & 0xFFu) >> 1;
            uint32_t i1 = ((w1 >> 8) & 0xFFu) >> 1;
            uint32_t i2 = (w1 & 0xFFu) >> 1;
            if (!emit_triangle(&s, (int)i0, (int)i1, (int)i2)) goto fail;
            break;
        }
        case GP_GFX_TRI2: {
            uint32_t i0 = ((w0 >> 16) & 0xFFu) >> 1;
            uint32_t i1 = ((w0 >> 8) & 0xFFu) >> 1;
            uint32_t i2 = (w0 & 0xFFu) >> 1;
            uint32_t j0 = ((w1 >> 16) & 0xFFu) >> 1;
            uint32_t j1 = ((w1 >> 8) & 0xFFu) >> 1;
            uint32_t j2 = (w1 & 0xFFu) >> 1;
            if (!emit_triangle(&s, (int)i0, (int)i1, (int)i2)) goto fail;
            if (!emit_triangle(&s, (int)j0, (int)j1, (int)j2)) goto fail;
            break;
        }
        case GP_GFX_ENDDL:
            i = node->dl_count;
            break;
        default:
            break;
        }
    }
    return asset;
fail:
    portGfxAssetFree(asset);
    return NULL;
}

void portGfxAssetFree(PortGfxAsset *asset) {
    size_t i;
    if (asset == NULL) return;
    for (i = 0; i < asset->batch_count; i++) {
        free(asset->batches[i].verts);
    }
    free(asset->batches);
    free(asset);
}

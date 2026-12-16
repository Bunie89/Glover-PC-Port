#include "port_objbank.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "port_assets.h"

#define GP_OBJ_MAX_OBJECTS 4096u
#define GP_OBJ_MAX_NODES 16384u
#define GP_OBJ_MAX_ANIMS 16384u
#define GP_OBJ_MAX_TREE_DEPTH 512u
#define GP_OBJ_MAX_KEYS 4096
#define GP_OBJ_MAX_FACES 32767
#define GP_OBJ_MAX_DL_COMMANDS (1024u * 1024u)

typedef struct node_map_entry {
    uint32_t offset;
    gp_node *node;
    int active;
} node_map_entry;

typedef struct anim_map_entry {
    uint32_t offset;
    gp_anim *anim;
} anim_map_entry;

typedef struct vtx_cache_entry {
    uint32_t offset;
    uint32_t count;
    gp_vtx *verts;
} vtx_cache_entry;

typedef struct obj_parser {
    gp_obj_bank *bank;
    gp_span data;
    gp_texture_resolve_fn resolve;
    void *resolve_ctx;
    gp_error *err;
    node_map_entry *nodes;
    size_t node_count;
    size_t node_capacity;
    anim_map_entry *anims;
    size_t anim_count;
    size_t anim_capacity;
    vtx_cache_entry *vtx_cache;
    size_t vtx_count;
    size_t vtx_capacity;
} obj_parser;

static int obj_fail(obj_parser *p, const char *fmt, ...) {
    char detail[384];
    va_list args;

    va_start(args, fmt);
    vsnprintf(detail, sizeof(detail), fmt, args);
    va_end(args);
    detail[sizeof(detail) - 1] = '\0';
    gp_error_set(p->err, "%s: %s", p->bank->name != NULL ? p->bank->name : "objbank", detail);
    return 0;
}

static void note_unresolved(obj_parser *p, uint32_t id) {
    if (p->bank->unresolved_textures == 0) {
        p->bank->first_unresolved_texture = id;
    }
    p->bank->unresolved_textures++;
}

static const gp_texture *obj_resolve_texture(obj_parser *p, uint32_t id) {
    const gp_texture *tex = NULL;
    p->bank->texture_references++;
    if (p->resolve != NULL) {
        tex = p->resolve(p->resolve_ctx, id);
    }
    if (tex == NULL) {
        note_unresolved(p, id);
    }
    return tex;
}

static int is_opcode_known(uint8_t op) {
    switch (op) {
        case GP_GFX_VTX:
        case GP_GFX_TRI2:
        case GP_GFX_MODIFYVTX:
        case GP_GFX_CLEARGEOMETRYMODE:
        case GP_GFX_SETGEOMETRYMODE:
        case GP_GFX_ENDDL:
        case GP_GFX_SETOTHERMODE_H:
        case GP_GFX_CULLDL:
        case GP_GFX_TRI1:
        case GP_GFX_RDPLOADSYNC:
        case GP_GFX_RDPPIPESYNC:
        case GP_GFX_RDPTILESYNC:
        case GP_GFX_LOADTLUT:
        case GP_GFX_SETTILESIZE:
        case GP_GFX_LOADBLOCK:
        case GP_GFX_SETTILE:
        case GP_GFX_SETTIMG:
            return 1;
        default:
            return 0;
    }
}

static void set_special_word(obj_parser *p, const char *name, int palette,
                             uintptr_t *word) {
    gp_obj_special_words *s = &p->bank->special;

    if (strcmp(name, "gball") == 0) {
        if (palette) s->gball_pal = word; else s->gball_tex = word;
    } else if (strcmp(name, "cball") == 0) {
        if (palette) s->cball_pal = word; else s->cball_tex = word;
    } else if (strcmp(name, "GShinL") == 0) {
        if (palette) s->shin_pal[0] = word; else s->shin_tex[0] = word;
    } else if (strcmp(name, "GShinR") == 0) {
        if (palette) s->shin_pal[1] = word; else s->shin_tex[1] = word;
    } else if (strcmp(name, "gbl_bt") == 0) {
        if (palette) {
            if (s->gbl_bt_pal == NULL) s->gbl_bt_pal = word;
        } else {
            if (s->gbl_bt_tex == NULL) s->gbl_bt_tex = word;
        }
    }
}

static int dl_pass_validate(obj_parser *p, uint32_t dl_off, uint32_t *out_count) {
    size_t pos = dl_off;
    size_t count = 0;
    int terminated = 0;

    if (dl_off == 0 || pos >= p->data.size) {
        return obj_fail(p, "display list offset 0x%X is outside the bank", dl_off);
    }
    while (pos < p->data.size) {
        uint32_t w0, w1;
        uint8_t op;
        size_t group = 1;
        size_t i;

        if (p->data.size - pos < 8) {
            return obj_fail(p, "display list at 0x%X ends mid-command", dl_off);
        }
        w0 = gp_be32(p->data.data + pos);
        w1 = gp_be32(p->data.data + pos + 4);
        op = (uint8_t)(w0 >> 24);
        if (!is_opcode_known(op)) {
            return obj_fail(p, "display list at 0x%X has unknown opcode 0x%02X (at +0x%lX)",
                            dl_off, op, (unsigned long)(pos - dl_off));
        }
        if (op == GP_GFX_SETTIMG) {
            uint8_t next;
            if (p->data.size - pos < 16) {
                return obj_fail(p, "truncated G_SETTIMG at +0x%lX",
                                (unsigned long)(pos - dl_off));
            }
            next = p->data.data[pos + 8];
            if (next == GP_GFX_SETTILE) {
                group = 7;
            } else if (next == GP_GFX_RDPTILESYNC) {
                group = 6;
            } else {
                return obj_fail(p,
                                "G_SETTIMG at +0x%lX is followed by opcode 0x%02X, expected G_SETTILE or G_RDPTILESYNC",
                                (unsigned long)(pos - dl_off), next);
            }
            if (group * 8 > p->data.size - pos) {
                return obj_fail(p, "texture-load sequence at +0x%lX is truncated",
                                (unsigned long)(pos - dl_off));
            }
            for (i = 1; i < group; i++) {
                uint8_t inner = p->data.data[pos + i * 8];
                if (!is_opcode_known(inner) || inner == GP_GFX_ENDDL || inner == GP_GFX_SETTIMG) {
                    return obj_fail(p, "bad command 0x%02X inside texture-load sequence at +0x%lX",
                                    inner, (unsigned long)(pos - dl_off));
                }
            }
        }
        (void)w1;
        count += group;
        if (count > GP_OBJ_MAX_DL_COMMANDS) {
            return obj_fail(p, "display list at 0x%X exceeds %u commands", dl_off,
                            GP_OBJ_MAX_DL_COMMANDS);
        }
        pos += group * 8;
        if (op == GP_GFX_ENDDL) {
            terminated = 1;
            break;
        }
    }
    if (!terminated) {
        return obj_fail(p, "display list at 0x%X has no G_ENDDL", dl_off);
    }
    *out_count = (uint32_t)count;
    return 1;
}

static gp_vtx *vtx_cache_get(obj_parser *p, uint32_t offset, uint32_t count) {
    size_t i;
    vtx_cache_entry *entry;
    gp_vtx *verts;
    gp_reader r;
    uint32_t k;
    size_t bytes;

    for (i = 0; i < p->vtx_count; i++) {
        if (p->vtx_cache[i].offset == offset && p->vtx_cache[i].count == count) {
            return p->vtx_cache[i].verts;
        }
    }
    if (count == 0) {
        return NULL;
    }
    if (offset > p->data.size || (size_t)count * 16 > p->data.size - offset) {
        obj_fail(p, "G_VTX vertex array at 0x%X (%u vertices) is outside the bank",
                 offset, count);
        return NULL;
    }
    bytes = (size_t)count * 16;
    verts = (gp_vtx *)gp_arena_alloc(p->bank->arena, (size_t)count * sizeof(gp_vtx), 16);
    if (verts == NULL) {
        obj_fail(p, "out of memory for %u vertices", count);
        return NULL;
    }
    if (!gp_reader_at(p->data, offset, bytes, &r)) {
        obj_fail(p, "cannot read vertex array at 0x%X", offset);
        return NULL;
    }
    for (k = 0; k < count; k++) {
        verts[k].ob[0] = gp_reader_s16(&r);
        verts[k].ob[1] = gp_reader_s16(&r);
        verts[k].ob[2] = gp_reader_s16(&r);
        verts[k].flag = gp_reader_u16(&r);
        verts[k].tc[0] = gp_reader_s16(&r);
        verts[k].tc[1] = gp_reader_s16(&r);
        if (!gp_reader_bytes(&r, verts[k].cn, 4)) {
            obj_fail(p, "cannot read vertex array at 0x%X", offset);
            return NULL;
        }
    }
    if (p->vtx_count == p->vtx_capacity) {
        size_t new_capacity = p->vtx_capacity == 0 ? 32 : p->vtx_capacity * 2;
        vtx_cache_entry *grown = (vtx_cache_entry *)gp_arena_alloc(
            p->bank->arena, new_capacity * sizeof(vtx_cache_entry), 16);
        if (grown == NULL) {
            obj_fail(p, "out of memory growing vertex cache");
            return NULL;
        }
        if (p->vtx_cache != NULL) {
            memcpy(grown, p->vtx_cache, p->vtx_count * sizeof(vtx_cache_entry));
        }
        p->vtx_cache = grown;
        p->vtx_capacity = new_capacity;
    }
    entry = &p->vtx_cache[p->vtx_count++];
    entry->offset = offset;
    entry->count = count;
    entry->verts = verts;
    return verts;
}

static int parse_display_list(obj_parser *p, gp_node *node, uint32_t dl_off) {
    uint32_t count = 0;
    gp_gfx *gfx;
    size_t pos;
    size_t out = 0;

    if (!dl_pass_validate(p, dl_off, &count)) {
        return 0;
    }
    gfx = (gp_gfx *)gp_arena_alloc(p->bank->arena, (size_t)count * sizeof(gp_gfx), 16);
    if (gfx == NULL) {
        return obj_fail(p, "out of memory for display list (%u commands)", count);
    }

    pos = dl_off;
    while (out < count) {
        uint32_t w0 = gp_be32(p->data.data + pos);
        uint32_t w1 = gp_be32(p->data.data + pos + 4);
        uint8_t op = (uint8_t)(w0 >> 24);

        if (op == GP_GFX_SETTIMG) {
            uint8_t next = p->data.data[pos + 8];
            int palette = (next == GP_GFX_RDPTILESYNC);
            size_t group = palette ? 6 : 7;
            const gp_texture *tex = obj_resolve_texture(p, w1);
            uintptr_t pointer = 0;
            size_t i;

            if (tex != NULL) {
                /* As dlRelocate: q != NULL means *pp = q->pixels/q->palette,
                 * even if that member is NULL.  Only a missing texture is an
                 * unresolved reference. */
                pointer = palette ? (uintptr_t)tex->palette : (uintptr_t)tex->pixels;
            }
            for (i = 0; i < group; i++) {
                uint32_t cw0 = gp_be32(p->data.data + pos + i * 8);
                uint32_t cw1 = gp_be32(p->data.data + pos + i * 8 + 4);
                gfx[out + i].w0 = (uintptr_t)cw0;
                gfx[out + i].w1 = (uintptr_t)(i == 0 ? pointer : cw1);
            }
            set_special_word(p, node->name, palette, &gfx[out].w1);
            out += group;
            pos += group * 8;
            continue;
        }

        if (op == GP_GFX_VTX) {
            uint32_t n = (w0 >> 10) & 0x3Fu;
            uint32_t offset = w1 & 0x00FFFFFFu;
            gp_vtx *verts = vtx_cache_get(p, offset, n);
            if (verts == NULL && n != 0) {
                return 0;
            }
            gfx[out].w0 = (uintptr_t)w0;
            gfx[out].w1 = (uintptr_t)verts;
            out++;
            pos += 8;
            if (op == GP_GFX_ENDDL) {
                break;
            }
            continue;
        }

        gfx[out].w0 = (uintptr_t)w0;
        gfx[out].w1 = (uintptr_t)w1;
        out++;
        pos += 8;
        if (op == GP_GFX_ENDDL) {
            break;
        }
    }
    if (out != count) {
        return obj_fail(p, "display list at 0x%X command count changed between passes", dl_off);
    }
    node->dl = gfx;
    node->dl_count = count;
    return 1;
}

static gp_key *parse_keys(obj_parser *p, uint32_t offset, int32_t count,
                          const char *what, const char *node_name) {
    gp_key *keys;
    gp_reader r;
    int32_t i;

    if (count == 0) {
        return NULL;
    }
    if (count < 0 || count > GP_OBJ_MAX_KEYS) {
        obj_fail(p, "node '%s' has bad %s key count %d", node_name, what, count);
        return NULL;
    }
    if (offset == 0 || offset > p->data.size ||
        (size_t)count * 20 > p->data.size - offset) {
        obj_fail(p, "node '%s' %s key track at 0x%X (%d keys) is outside the bank",
                 node_name, what, offset, count);
        return NULL;
    }
    keys = (gp_key *)gp_arena_alloc(p->bank->arena, (size_t)count * sizeof(gp_key), 16);
    if (keys == NULL) {
        obj_fail(p, "out of memory for %s keys", what);
        return NULL;
    }
    if (!gp_reader_at(p->data, offset, (size_t)count * 20, &r)) {
        obj_fail(p, "cannot read %s keys at 0x%X", what, offset);
        return NULL;
    }
    for (i = 0; i < count; i++) {
        keys[i].v[0] = gp_reader_f32(&r);
        keys[i].v[1] = gp_reader_f32(&r);
        keys[i].v[2] = gp_reader_f32(&r);
        keys[i].v[3] = gp_reader_f32(&r);
        keys[i].t = gp_reader_s32(&r);
    }
    if (!gp_reader_ok(&r)) {
        obj_fail(p, "short read in %s key track at 0x%X", what, offset);
        return NULL;
    }
    return keys;
}

static gp_rgba *parse_rgba_array(obj_parser *p, uint32_t offset, int32_t count,
                                 const char *what, const char *node_name) {
    gp_rgba *out;
    gp_reader r;
    int32_t i;

    if (offset == 0 || count == 0) {
        return NULL;
    }
    if (offset > p->data.size || (size_t)count * 4 > p->data.size - offset) {
        obj_fail(p, "node '%s' %s array at 0x%X (%d) is outside the bank",
                 node_name, what, offset, count);
        return NULL;
    }
    out = (gp_rgba *)gp_arena_alloc(p->bank->arena, (size_t)count * sizeof(gp_rgba), 16);
    if (out == NULL) {
        obj_fail(p, "out of memory for %s array", what);
        return NULL;
    }
    if (!gp_reader_at(p->data, offset, (size_t)count * 4, &r)) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        out[i].r = gp_reader_u8(&r);
        out[i].g = gp_reader_u8(&r);
        out[i].b = gp_reader_u8(&r);
        out[i].a = gp_reader_u8(&r);
    }
    return out;
}

static gp_uv *parse_uvs(obj_parser *p, uint32_t offset, int32_t faces,
                        const char *what, const char *node_name) {
    gp_uv *out;
    gp_reader r;
    size_t count;
    size_t i;

    if (offset == 0 || faces == 0) {
        return NULL;
    }
    count = (size_t)faces * 3u;
    if (offset > p->data.size || count * 4 > p->data.size - offset) {
        obj_fail(p, "node '%s' %s at 0x%X (%d faces) is outside the bank",
                 node_name, what, offset, faces);
        return NULL;
    }
    out = (gp_uv *)gp_arena_alloc(p->bank->arena, count * sizeof(gp_uv), 16);
    if (out == NULL) {
        obj_fail(p, "out of memory for %s", what);
        return NULL;
    }
    if (!gp_reader_at(p->data, offset, count * 4, &r)) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        out[i].u = gp_reader_u16(&r);
        out[i].v = gp_reader_u16(&r);
    }
    return out;
}

static gp_mesh *parse_mesh(obj_parser *p, uint32_t off, const char *node_name) {
    gp_reader r;
    uint16_t nf_raw, nv_raw;
    uint32_t verts_off, tris_off, colours_off, uvs_off, saved_off;
    uint32_t colours2_off, flags_off, textures_off;
    gp_mesh *mesh;
    int32_t nf, nv;
    int32_t i;

    if (off > p->data.size || p->data.size - off < 0x24) {
        obj_fail(p, "node '%s' mesh offset 0x%X is outside the bank", node_name, off);
        return NULL;
    }
    if (!gp_reader_at(p->data, off, 0x24, &r)) {
        return NULL;
    }
    nf_raw = gp_reader_u16(&r);
    nv_raw = gp_reader_u16(&r);
    verts_off = gp_reader_u32(&r);
    tris_off = gp_reader_u32(&r);
    colours_off = gp_reader_u32(&r);
    uvs_off = gp_reader_u32(&r);
    saved_off = gp_reader_u32(&r);
    colours2_off = gp_reader_u32(&r);
    flags_off = gp_reader_u32(&r);
    textures_off = gp_reader_u32(&r);
    (void)saved_off; /* mdlRelocate always replaces this with a fresh copy */
    if (!gp_reader_ok(&r) || nf_raw > GP_OBJ_MAX_FACES || nv_raw > GP_OBJ_MAX_FACES) {
        obj_fail(p, "node '%s' mesh header at 0x%X is malformed", node_name, off);
        return NULL;
    }
    nf = (int32_t)nf_raw;
    nv = (int32_t)nv_raw;
    mesh = (gp_mesh *)gp_arena_alloc(p->bank->arena, sizeof(gp_mesh), 16);
    if (mesh == NULL) {
        obj_fail(p, "out of memory for mesh");
        return NULL;
    }
    mesh->face_count = (int16_t)nf;
    mesh->vertex_count = (int16_t)nv;

    if (nv > 0) {
        gp_reader vr;
        if (verts_off == 0 || verts_off > p->data.size ||
            (size_t)nv * 12 > p->data.size - verts_off) {
            obj_fail(p, "node '%s' mesh vertices at 0x%X (%d) are outside the bank",
                     node_name, verts_off, nv);
            return NULL;
        }
        mesh->verts = (float *)gp_arena_alloc(p->bank->arena,
                                              (size_t)nv * 3 * sizeof(float), 16);
        if (mesh->verts == NULL) {
            obj_fail(p, "out of memory for mesh vertices");
            return NULL;
        }
        if (!gp_reader_at(p->data, verts_off, (size_t)nv * 12, &vr)) {
            return NULL;
        }
        for (i = 0; i < nv; i++) {
            mesh->verts[i * 3 + 0] = gp_reader_f32(&vr);
            mesh->verts[i * 3 + 1] = gp_reader_f32(&vr);
            mesh->verts[i * 3 + 2] = gp_reader_f32(&vr);
        }
    }
    if (nf > 0) {
        gp_reader tr;
        if (tris_off == 0 || tris_off > p->data.size ||
            (size_t)nf * 6 > p->data.size - tris_off) {
            obj_fail(p, "node '%s' mesh triangles at 0x%X (%d) are outside the bank",
                     node_name, tris_off, nf);
            return NULL;
        }
        mesh->tris = (gp_tri *)gp_arena_alloc(p->bank->arena,
                                              (size_t)nf * sizeof(gp_tri), 16);
        if (mesh->tris == NULL) {
            obj_fail(p, "out of memory for mesh triangles");
            return NULL;
        }
        if (!gp_reader_at(p->data, tris_off, (size_t)nf * 6, &tr)) {
            return NULL;
        }
        for (i = 0; i < nf; i++) {
            mesh->tris[i].v[0] = gp_reader_s16(&tr);
            mesh->tris[i].v[1] = gp_reader_s16(&tr);
            mesh->tris[i].v[2] = gp_reader_s16(&tr);
        }

        if (colours_off != 0) {
            mesh->colours = parse_rgba_array(p, colours_off, nv, "colours", node_name);
            if (mesh->colours == NULL && colours_off != 0) {
                return NULL;
            }
        }
        if (uvs_off != 0) {
            size_t uv_bytes = (size_t)nf * 12;
            mesh->uvs = parse_uvs(p, uvs_off, nf, "uvs", node_name);
            if (mesh->uvs == NULL) {
                return NULL;
            }
            mesh->uvs_saved = (gp_uv *)gp_arena_alloc(p->bank->arena,
                                                      uv_bytes, 16);
            if (mesh->uvs_saved == NULL) {
                obj_fail(p, "out of memory for saved UVs");
                return NULL;
            }
            memcpy(mesh->uvs_saved, mesh->uvs, uv_bytes);
        }
        if (colours2_off != 0) {
            mesh->colours2 = parse_rgba_array(p, colours2_off, nv, "colours2", node_name);
            if (mesh->colours2 == NULL && colours2_off != 0) {
                return NULL;
            }
        }
        if (flags_off != 0) {
            if (flags_off > p->data.size || (size_t)nf > p->data.size - flags_off) {
                obj_fail(p, "node '%s' face flags at 0x%X (%d) are outside the bank",
                         node_name, flags_off, nf);
                return NULL;
            }
            mesh->face_flags = (uint8_t *)gp_arena_alloc(p->bank->arena,
                                                         (size_t)nf, 16);
            if (mesh->face_flags == NULL) {
                obj_fail(p, "out of memory for face flags");
                return NULL;
            }
            memcpy(mesh->face_flags, p->data.data + flags_off, (size_t)nf);
        }
        if (textures_off != 0) {
            gp_reader xr;
            if (textures_off > p->data.size ||
                (size_t)nf * 4 > p->data.size - textures_off) {
                obj_fail(p, "node '%s' mesh texture table at 0x%X (%d) is outside the bank",
                         node_name, textures_off, nf);
                return NULL;
            }
            mesh->textures = (const gp_texture **)gp_arena_alloc(
                p->bank->arena, (size_t)nf * sizeof(gp_texture *), 16);
            mesh->texture_ids = (uint32_t *)gp_arena_alloc(
                p->bank->arena, (size_t)nf * sizeof(uint32_t), 16);
            if (mesh->textures == NULL || mesh->texture_ids == NULL) {
                obj_fail(p, "out of memory for mesh texture table");
                return NULL;
            }
            if (!gp_reader_at(p->data, textures_off, (size_t)nf * 4, &xr)) {
                return NULL;
            }
            for (i = 0; i < nf; i++) {
                uint32_t id = gp_reader_u32(&xr);
                mesh->texture_ids[i] = id;
                mesh->textures[i] = obj_resolve_texture(p, id);
            }
        }
    }
    return mesh;
}

static gp_hit *parse_hit(obj_parser *p, uint32_t off, const char *node_name) {
    gp_reader r;
    gp_hit *hit;
    int i;

    if (off == 0) {
        return NULL;
    }
    if (off > p->data.size || p->data.size - off < 0x24) {
        obj_fail(p, "node '%s' hit record at 0x%X is outside the bank", node_name, off);
        return NULL;
    }
    hit = (gp_hit *)gp_arena_alloc(p->bank->arena, sizeof(gp_hit), 16);
    if (hit == NULL) {
        obj_fail(p, "out of memory for hit record");
        return NULL;
    }
    if (!gp_reader_at(p->data, off, 0x24, &r)) {
        return NULL;
    }
    for (i = 0; i < 3; i++) hit->pos[i] = gp_reader_f32(&r);
    for (i = 0; i < 3; i++) hit->prev_pos[i] = gp_reader_f32(&r);
    hit->radius = gp_reader_f32(&r);
    hit->target_radius = gp_reader_f32(&r);
    hit->pos_plat = gp_reader_u8(&r);
    hit->rot_plat = gp_reader_u8(&r);
    hit->flags = gp_reader_s16(&r);
    return hit;
}

static gp_spr *parse_sprites(obj_parser *p, uint32_t off, int32_t count,
                             const char *node_name) {
    gp_spr *sprs;
    gp_reader r;
    int32_t i;

    if (count == 0) {
        return NULL;
    }
    if (off == 0 || off > p->data.size ||
        (size_t)count * 0x18 > p->data.size - off) {
        obj_fail(p, "node '%s' sprite table at 0x%X (%d) is outside the bank",
                 node_name, off, count);
        return NULL;
    }
    sprs = (gp_spr *)gp_arena_alloc(p->bank->arena,
                                    (size_t)count * sizeof(gp_spr), 16);
    if (sprs == NULL) {
        obj_fail(p, "out of memory for sprite entries");
        return NULL;
    }
    if (!gp_reader_at(p->data, off, (size_t)count * 0x18, &r)) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        gp_spr *s = &sprs[i];
        uint32_t unused_spr;
        s->texture_id = gp_reader_u32(&r);
        unused_spr = gp_reader_u32(&r);
        (void)unused_spr;
        s->pic = obj_resolve_texture(p, s->texture_id);
        s->spr = NULL;
        s->x = gp_reader_s16(&r);
        s->y = gp_reader_s16(&r);
        s->z = gp_reader_s16(&r);
        s->width = gp_reader_s16(&r);
        s->height = gp_reader_s16(&r);
        if (!gp_reader_bytes(&r, s->pad12, 4)) {
            return NULL;
        }
        s->flags = gp_reader_u16(&r);
    }
    return sprs;
}

static node_map_entry *node_map_find_entry(obj_parser *p, uint32_t off) {
    size_t i;
    for (i = 0; i < p->node_count; i++) {
        if (p->nodes[i].offset == off) {
            return &p->nodes[i];
        }
    }
    return NULL;
}

static int node_map_add(obj_parser *p, uint32_t off, gp_node *node) {
    node_map_entry *entry;
    if (p->node_count == GP_OBJ_MAX_NODES) {
        return obj_fail(p, "object bank has too many nodes");
    }
    if (p->node_count == p->node_capacity) {
        size_t new_capacity = p->node_capacity == 0 ? 64 : p->node_capacity * 2;
        node_map_entry *grown = (node_map_entry *)gp_arena_alloc(
            p->bank->arena, new_capacity * sizeof(node_map_entry), 16);
        if (grown == NULL) {
            return obj_fail(p, "out of memory growing node table");
        }
        if (p->nodes != NULL) {
            memcpy(grown, p->nodes, p->node_count * sizeof(node_map_entry));
        }
        p->nodes = grown;
        p->node_capacity = new_capacity;
    }
    entry = &p->nodes[p->node_count++];
    entry->offset = off;
    entry->node = node;
    entry->active = 1;
    return 1;
}

static gp_node *parse_node(obj_parser *p, uint32_t off, unsigned depth) {
    node_map_entry *existing;
    gp_node *node;
    gp_reader r;
    uint32_t mesh_off, dl_off, scale_off, pos_off, rot_off, sub_off;
    uint32_t child_off, next_off, hit_off;
    int16_t n_scale, n_pos, n_rot;
    int32_t n_sub;
    char name_bytes[9];

    if (depth > GP_OBJ_MAX_TREE_DEPTH) {
        obj_fail(p, "node tree too deep at 0x%X", off);
        return NULL;
    }
    existing = node_map_find_entry(p, off);
    if (existing != NULL) {
        if (existing->active) {
            obj_fail(p, "node cycle at 0x%X", off);
            return NULL;
        }
        return existing->node;
    }
    if (off > p->data.size || p->data.size - off < 0x40) {
        obj_fail(p, "node offset 0x%X is outside the bank", off);
        return NULL;
    }
    if (!gp_reader_at(p->data, off, 0x40, &r)) {
        return NULL;
    }
    node = (gp_node *)gp_arena_alloc(p->bank->arena, sizeof(gp_node), 16);
    if (node == NULL) {
        obj_fail(p, "out of memory for node at 0x%X", off);
        return NULL;
    }
    node->id = gp_reader_u32(&r);
    if (!gp_reader_bytes(&r, name_bytes, 9)) {
        return NULL;
    }
    memcpy(node->name, name_bytes, 9);
    node->name[9] = '\0';
    node->alpha = gp_reader_u8(&r);
    n_scale = gp_reader_s16(&r);
    n_pos = gp_reader_s16(&r);
    n_rot = gp_reader_s16(&r);
    mesh_off = gp_reader_u32(&r);
    dl_off = gp_reader_u32(&r);
    scale_off = gp_reader_u32(&r);
    pos_off = gp_reader_u32(&r);
    rot_off = gp_reader_u32(&r);
    n_sub = gp_reader_s32(&r);
    sub_off = gp_reader_u32(&r);
    node->flags = gp_reader_u32(&r);
    child_off = gp_reader_u32(&r);
    next_off = gp_reader_u32(&r);
    hit_off = gp_reader_u32(&r);
    if (!gp_reader_ok(&r)) {
        obj_fail(p, "short read in node at 0x%X", off);
        return NULL;
    }
    if (!node_map_add(p, off, node)) {
        return NULL;
    }
    node->n_scale = n_scale;
    node->n_pos = n_pos;
    node->n_rot = n_rot;
    node->n_sub = n_sub;
    if (n_scale < 0 || n_pos < 0 || n_rot < 0 || n_sub < 0) {
        obj_fail(p, "node '%s' at 0x%X has negative counts", node->name, off);
        return NULL;
    }

    node->scale = parse_keys(p, scale_off, n_scale, "scale", node->name);
    if (n_scale != 0 && node->scale == NULL) return NULL;
    node->pos = parse_keys(p, pos_off, n_pos, "pos", node->name);
    if (n_pos != 0 && node->pos == NULL) return NULL;
    node->rot = parse_keys(p, rot_off, n_rot, "rot", node->name);
    if (n_rot != 0 && node->rot == NULL) return NULL;

    if (mesh_off != 0) {
        node->mesh = parse_mesh(p, mesh_off, node->name);
        if (node->mesh == NULL) return NULL;
    }
    if (n_sub != 0) {
        if (n_sub > 4096) {
            obj_fail(p, "node '%s' has implausible sprite count %d", node->name, n_sub);
            return NULL;
        }
        node->sub = parse_sprites(p, sub_off, n_sub, node->name);
        if (node->sub == NULL) return NULL;
    }
    node->hit = parse_hit(p, hit_off, node->name);
    if (hit_off != 0 && node->hit == NULL) return NULL;
    if (dl_off != 0) {
        if (!parse_display_list(p, node, dl_off)) return NULL;
    }
    if (child_off != 0) {
        node->child = parse_node(p, child_off, depth + 1);
        if (node->child == NULL) return NULL;
    }
    if (next_off != 0) {
        node->next = parse_node(p, next_off, depth + 1);
        if (node->next == NULL) return NULL;
    }
    existing = node_map_find_entry(p, off);
    if (existing != NULL) {
        existing->active = 0;
    }
    return node;
}

static gp_anim *parse_anim(obj_parser *p, uint32_t off) {
    size_t i;
    anim_map_entry *entry;
    gp_anim *anim;
    gp_reader r;
    uint32_t segs_off;
    int32_t j;

    for (i = 0; i < p->anim_count; i++) {
        if (p->anims[i].offset == off) {
            return p->anims[i].anim;
        }
    }
    if (off > p->data.size || p->data.size - off < 0x50) {
        obj_fail(p, "animation record offset 0x%X is outside the bank", off);
        return NULL;
    }
    anim = (gp_anim *)gp_arena_alloc(p->bank->arena, sizeof(gp_anim), 16);
    if (anim == NULL) {
        obj_fail(p, "out of memory for animation at 0x%X", off);
        return NULL;
    }
    if (!gp_reader_at(p->data, off, 0x50, &r)) {
        return NULL;
    }
    anim->last_seg = gp_reader_s16(&r);
    anim->seg = gp_reader_s16(&r);
    anim->ended = gp_reader_s32(&r);
    anim->loop = gp_reader_s32(&r);
    anim->speed = gp_reader_f32(&r);
    for (j = 0; j < 5; j++) anim->q_seg[j] = gp_reader_s16(&r);
    gp_reader_skip(&r, 2);
    for (j = 0; j < 5; j++) anim->q_loop[j] = gp_reader_s32(&r);
    for (j = 0; j < 5; j++) anim->q_speed[j] = gp_reader_f32(&r);
    anim->q_len = gp_reader_s16(&r);
    gp_reader_skip(&r, 2);
    segs_off = gp_reader_u32(&r);
    anim->frame = gp_reader_f32(&r);
    if (!gp_reader_ok(&r)) {
        obj_fail(p, "short read in animation record at 0x%X", off);
        return NULL;
    }
    if (anim->last_seg < 0 || anim->last_seg > 4096) {
        obj_fail(p, "animation at 0x%X has bad lastSeg %d", off, anim->last_seg);
        return NULL;
    }
    if (segs_off != 0) {
        size_t count = (size_t)anim->last_seg + 1;
        gp_reader sr;
        if (segs_off > p->data.size || count * 12 > p->data.size - segs_off) {
            obj_fail(p, "animation segment table at 0x%X is outside the bank", segs_off);
            return NULL;
        }
        anim->segs = (gp_anim_seg *)gp_arena_alloc(
            p->bank->arena, count * sizeof(gp_anim_seg), 16);
        if (anim->segs == NULL) {
            obj_fail(p, "out of memory for animation segments");
            return NULL;
        }
        anim->seg_count = count;
        if (!gp_reader_at(p->data, segs_off, count * 12, &sr)) {
            return NULL;
        }
        for (i = 0; i < count; i++) {
            anim->segs[i].first = gp_reader_s16(&sr);
            anim->segs[i].last = gp_reader_s16(&sr);
            anim->segs[i].speed = gp_reader_f32(&sr);
            gp_reader_skip(&sr, 4);
        }
    }
    if (p->anim_count == GP_OBJ_MAX_ANIMS) {
        obj_fail(p, "object bank has too many animation records");
        return NULL;
    }
    if (p->anim_count == p->anim_capacity) {
        size_t new_capacity = p->anim_capacity == 0 ? 64 : p->anim_capacity * 2;
        anim_map_entry *grown = (anim_map_entry *)gp_arena_alloc(
            p->bank->arena, new_capacity * sizeof(anim_map_entry), 16);
        if (grown == NULL) {
            obj_fail(p, "out of memory growing animation table");
            return NULL;
        }
        if (p->anims != NULL) {
            memcpy(grown, p->anims, p->anim_count * sizeof(anim_map_entry));
        }
        p->anims = grown;
        p->anim_capacity = new_capacity;
    }
    entry = &p->anims[p->anim_count++];
    entry->offset = off;
    entry->anim = anim;
    return anim;
}

gp_obj_entry *gp_obj_bank_find(gp_obj_bank *bank, uint32_t object_id) {
    size_t i;
    if (bank == NULL) {
        return NULL;
    }
    for (i = 0; i < bank->count; i++) {
        if (bank->objects[i].id == object_id) {
            return &bank->objects[i];
        }
    }
    return NULL;
}

gp_node *gp_obj_node_find_by_name(gp_node *root, const char *name) {
    gp_node *found;
    if (root == NULL || name == NULL) {
        return NULL;
    }
    if (strcmp(root->name, name) == 0) {
        return root;
    }
    found = gp_obj_node_find_by_name(root->child, name);
    if (found != NULL) {
        return found;
    }
    return gp_obj_node_find_by_name(root->next, name);
}

const char *gp_obj_opcode_name(uint8_t opcode) {
    switch (opcode) {
        case GP_GFX_VTX: return "G_VTX";
        case GP_GFX_TRI2: return "G_TRI2";
        case GP_GFX_MODIFYVTX: return "G_MODIFYVTX";
        case GP_GFX_CLEARGEOMETRYMODE: return "G_CLEARGEOMETRYMODE";
        case GP_GFX_SETGEOMETRYMODE: return "G_SETGEOMETRYMODE";
        case GP_GFX_ENDDL: return "G_ENDDL";
        case GP_GFX_SETOTHERMODE_H: return "G_SETOTHERMODE_H";
        case GP_GFX_CULLDL: return "G_CULLDL";
        case GP_GFX_TRI1: return "G_TRI1";
        case GP_GFX_RDPLOADSYNC: return "G_RDPLOADSYNC";
        case GP_GFX_RDPPIPESYNC: return "G_RDPPIPESYNC";
        case GP_GFX_RDPTILESYNC: return "G_RDPTILESYNC";
        case GP_GFX_LOADTLUT: return "G_LOADTLUT";
        case GP_GFX_SETTILESIZE: return "G_SETTILESIZE";
        case GP_GFX_LOADBLOCK: return "G_LOADBLOCK";
        case GP_GFX_SETTILE: return "G_SETTILE";
        case GP_GFX_SETTIMG: return "G_SETTIMG";
        default: return "?";
    }
}

static int load_objects(obj_parser *p) {
    size_t pos = 0;
    size_t count = 0;
    size_t capacity = 0;
    uint32_t *ids = NULL;
    uint32_t *offsets = NULL;
    gp_obj_entry *entries;
    gp_node **nodes_out;
    gp_anim **anims_out;
    size_t i;

    (void)capacity;
    for (;;) {
        uint32_t id, off;
        if (pos > p->data.size || p->data.size - pos < 8) {
            return obj_fail(p, "object directory is not terminated (at +0x%lX)",
                            (unsigned long)pos);
        }
        id = gp_be32(p->data.data + pos);
        off = gp_be32(p->data.data + pos + 4);
        if (off == 0) {
            break;
        }
        if (count == GP_OBJ_MAX_OBJECTS) {
            return obj_fail(p, "object bank has too many directory entries");
        }
        if (off > p->data.size || p->data.size - off < 0x1C) {
            return obj_fail(p, "object %u offset 0x%X is outside the bank", (unsigned)count, off);
        }
        if (count == capacity) {
            size_t new_capacity = capacity == 0 ? 32 : capacity * 2;
            uint32_t *new_ids = (uint32_t *)gp_arena_alloc(p->bank->arena,
                                                           new_capacity * sizeof(uint32_t), 16);
            uint32_t *new_offs = (uint32_t *)gp_arena_alloc(p->bank->arena,
                                                            new_capacity * sizeof(uint32_t), 16);
            if (new_ids == NULL || new_offs == NULL) {
                return obj_fail(p, "out of memory for object directory");
            }
            if (ids != NULL) memcpy(new_ids, ids, count * sizeof(uint32_t));
            if (offsets != NULL) memcpy(new_offs, offsets, count * sizeof(uint32_t));
            ids = new_ids;
            offsets = new_offs;
            capacity = new_capacity;
        }
        ids[count] = id;
        offsets[count] = off;
        count++;
        pos += 8;
    }
    if (count == 0) {
        return obj_fail(p, "object directory is empty");
    }

    entries = (gp_obj_entry *)gp_arena_alloc(p->bank->arena,
                                             count * sizeof(gp_obj_entry), 16);
    if (entries == NULL) {
        return obj_fail(p, "out of memory for %lu object entries", (unsigned long)count);
    }
    for (i = 0; i < count; i++) {
        gp_reader r;
        uint32_t header_id;
        uint32_t root_off, anim_off;
        gp_node *root;
        gp_anim *anim;

        if (!gp_reader_at(p->data, offsets[i], 0x1C, &r)) {
            return obj_fail(p, "object %lu header at 0x%X is out of bounds",
                            (unsigned long)i, offsets[i]);
        }
        header_id = gp_reader_u32(&r);
        gp_reader_skip(&r, 8);
        root_off = gp_reader_u32(&r);
        gp_reader_skip(&r, 8);
        anim_off = gp_reader_u32(&r);
        if (!gp_reader_ok(&r)) {
            return obj_fail(p, "object %lu header at 0x%X is malformed",
                            (unsigned long)i, offsets[i]);
        }
        if (header_id != ids[i]) {
            return obj_fail(p, "object %lu id 0x%08X does not match directory 0x%08X",
                            (unsigned long)i, header_id, ids[i]);
        }
        if (root_off == 0 || anim_off == 0) {
            return obj_fail(p, "object 0x%08X has no root or animation record", ids[i]);
        }
        root = parse_node(p, root_off, 0);
        if (root == NULL) {
            return 0;
        }
        anim = parse_anim(p, anim_off);
        if (anim == NULL) {
            return 0;
        }
        entries[i].id = ids[i];
        entries[i].root = root;
        entries[i].anim = anim;
    }

    nodes_out = (gp_node **)gp_arena_alloc(p->bank->arena,
                                           p->node_count * sizeof(gp_node *), 16);
    anims_out = (gp_anim **)gp_arena_alloc(p->bank->arena,
                                           p->anim_count * sizeof(gp_anim *), 16);
    if (nodes_out == NULL || anims_out == NULL) {
        return obj_fail(p, "out of memory for node/animation index");
    }
    for (i = 0; i < p->node_count; i++) {
        nodes_out[i] = p->nodes[i].node;
    }
    for (i = 0; i < p->anim_count; i++) {
        anims_out[i] = p->anims[i].anim;
    }
    p->bank->objects = entries;
    p->bank->count = count;
    p->bank->nodes = nodes_out;
    p->bank->node_count = p->node_count;
    p->bank->anims = anims_out;
    p->bank->anim_count = p->anim_count;
    return 1;
}

int gp_obj_bank_load(const gp_rom *rom, const gp_asset_entry *entry,
                     gp_texture_resolve_fn resolve, void *resolve_ctx,
                     gp_obj_bank *out, gp_error *err) {
    gp_span raw;
    obj_parser parser;
    int ok;

    if (out == NULL) {
        gp_error_set(err, "invalid object bank output");
        return 0;
    }
    memset(out, 0, sizeof(*out));
    if (entry == NULL || entry->kind != GP_ASSET_OBJBANK) {
        gp_error_set(err, "object loader needs an objbank catalog entry");
        return 0;
    }
    if (!gp_asset_entry_span(rom, entry, &raw, err)) {
        return 0;
    }
    out->arena = gp_arena_create();
    if (out->arena == NULL) {
        gp_error_set(err, "%s: out of memory creating object bank arena", entry->name);
        return 0;
    }
    out->kind = GP_ASSET_OBJBANK;
    out->bank_id = entry->id;
    out->name = entry->name;
    if (!gp_unpack_maybe_fla2(raw, &out->data, &out->data_size, NULL, err)) {
        char detail[512];
        snprintf(detail, sizeof(detail), "%s", err != NULL ? err->message : "unpack failed");
        gp_error_set(err, "%s: %s", entry->name, detail);
        gp_obj_bank_free(out);
        return 0;
    }

    memset(&parser, 0, sizeof(parser));
    parser.bank = out;
    parser.data.data = out->data;
    parser.data.size = out->data_size;
    parser.resolve = resolve;
    parser.resolve_ctx = resolve_ctx;
    parser.err = err;
    ok = load_objects(&parser);
    if (!ok) {
        gp_obj_bank_free(out);
        return 0;
    }
    return 1;
}

void gp_obj_bank_free(gp_obj_bank *bank) {
    if (bank == NULL) {
        return;
    }
    if (bank->arena != NULL) {
        gp_arena_destroy(bank->arena);
    }
    free(bank->data);
    memset(bank, 0, sizeof(*bank));
}

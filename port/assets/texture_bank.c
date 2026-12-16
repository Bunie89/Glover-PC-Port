#include "port_texture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port_assets.h"

#define GP_TEX_MAX_DIM 4096u
#define GP_TEX_MAX_COUNT 8192u

gp_texture_kind gp_texture_kind_of(const gp_texture *tex) {
    if (tex->format_raw == 0) {
        return GP_TEX_KIND_CI4;
    }
    if (tex->format_raw == 1) {
        return GP_TEX_KIND_CI8;
    }
    if (tex->format_raw == 2 && tex->mode == 3) {
        return GP_TEX_KIND_IA16;
    }
    return GP_TEX_KIND_RGBA16;
}

const char *gp_texture_kind_name(gp_texture_kind kind) {
    switch (kind) {
        case GP_TEX_KIND_CI4: return "CI4";
        case GP_TEX_KIND_CI8: return "CI8";
        case GP_TEX_KIND_RGBA16: return "RGBA16";
        case GP_TEX_KIND_IA16: return "IA16";
        default: return "unknown";
    }
}

int gp_texture_bank_load(const gp_rom *rom, const gp_asset_entry *entry,
                         gp_texture_bank *out, gp_error *err) {
    gp_span raw;
    uint8_t *data = NULL;
    size_t data_size = 0;
    gp_reader head;
    uint32_t count;
    uint32_t i;
    gp_texture *textures = NULL;
    size_t p;

    if (out == NULL) {
        gp_error_set(err, "invalid texture bank output");
        return 0;
    }
    memset(out, 0, sizeof(*out));
    if (entry == NULL || entry->kind != GP_ASSET_TEXBANK) {
        gp_error_set(err, "texture loader needs a texbank catalog entry");
        return 0;
    }
    if (!gp_asset_entry_span(rom, entry, &raw, err)) {
        return 0;
    }
    if (!gp_unpack_maybe_fla2(raw, &data, &data_size, NULL, err)) {
        char detail[512];
        snprintf(detail, sizeof(detail), "%s", err != NULL ? err->message : "unpack failed");
        gp_error_set(err, "%s: %s", entry->name, detail);
        return 0;
    }
    if (data_size < 4) {
        gp_error_set(err, "%s: texture bank is only 0x%lX bytes",
                     entry->name, (unsigned long)data_size);
        free(data);
        return 0;
    }
    gp_reader_init(&head, (gp_span){data, data_size});
    count = gp_reader_u32(&head);
    if (!gp_reader_ok(&head)) {
        free(data);
        gp_error_set(err, "%s: cannot read texture count", entry->name);
        return 0;
    }
    if (count > GP_TEX_MAX_COUNT) {
        free(data);
        gp_error_set(err, "%s: texture count %u is implausible", entry->name, count);
        return 0;
    }
    textures = (gp_texture *)calloc(count != 0 ? count : 1, sizeof(gp_texture));
    if (textures == NULL) {
        free(data);
        gp_error_set(err, "%s: out of memory for %u textures", entry->name, count);
        return 0;
    }

    p = 4;
    for (i = 0; i < count; i++) {
        gp_texture *t = &textures[i];
        gp_reader r;
        size_t width, height, pixels, palette;
        size_t palette_off;

        if (p > data_size || data_size - p < GP_TEX_HEADER_SIZE) {
            gp_error_set(err, "%s: texture %u header at +0x%lX is out of bounds",
                         entry->name, i, (unsigned long)p);
            goto fail;
        }
        if (!gp_reader_at((gp_span){data, data_size}, p, GP_TEX_HEADER_SIZE, &r)) {
            gp_error_set(err, "%s: texture %u header at +0x%lX is out of bounds",
                         entry->name, i, (unsigned long)p);
            goto fail;
        }
        t->id = gp_reader_u32(&r);
        t->cycle_first = gp_reader_u8(&r);
        t->cycle_last = gp_reader_u8(&r);
        t->flags = gp_reader_u16(&r);
        t->cycle_speed = gp_reader_s16(&r);
        t->cycle_phase = gp_reader_s16(&r);
        t->width = gp_reader_u16(&r);
        t->height = gp_reader_u16(&r);
        t->mask_s = gp_reader_u16(&r);
        t->mask_t = gp_reader_u16(&r);
        t->entry_size = gp_reader_u32(&r);
        t->mode = gp_reader_u16(&r);
        t->format_raw = gp_reader_u16(&r);
        {
            uint32_t pixel_offset = gp_reader_u32(&r);
            uint32_t palette_offset = gp_reader_u32(&r);
            if (!gp_reader_ok(&r)) {
                gp_error_set(err, "%s: texture %u header is malformed", entry->name, i);
                goto fail;
            }
            if (t->entry_size < GP_TEX_HEADER_SIZE ||
                (size_t)t->entry_size > data_size - p) {
                gp_error_set(err, "%s: texture %u bad entry size 0x%X at +0x%X",
                             entry->name, i, t->entry_size, (unsigned)(p));
                goto fail;
            }
            width = t->width;
            height = t->height;
            if (width == 0 || height == 0 ||
                width > GP_TEX_MAX_DIM || height > GP_TEX_MAX_DIM ||
                width > ((size_t)-1) / height) {
                gp_error_set(err, "%s: texture %u bad dimensions %ux%u",
                             entry->name, i, t->width, t->height);
                goto fail;
            }
            switch (t->format_raw) {
                case 0:
                    pixels = (width * height + 1) / 2;
                    palette = 16 * 2;
                    break;
                case 1:
                    pixels = width * height;
                    palette = 256 * 2;
                    break;
                case 2:
                    pixels = width * height * 2;
                    palette = 0;
                    break;
                default:
                    gp_error_set(err, "%s: texture %u unknown format %u",
                                 entry->name, i, t->format_raw);
                    goto fail;
            }
            if ((size_t)pixel_offset < GP_TEX_HEADER_SIZE ||
                (size_t)pixel_offset > t->entry_size ||
                pixels > t->entry_size - pixel_offset) {
                gp_error_set(err,
                             "%s: texture %u pixel offset 0x%X + 0x%lX exceeds entry size 0x%X",
                             entry->name, i, pixel_offset, (unsigned long)pixels,
                             t->entry_size);
                goto fail;
            }
            if ((t->format_raw == 0 || t->format_raw == 1) && palette_offset == 0) {
                gp_error_set(err, "%s: texture %u has no palette for CI format",
                             entry->name, i);
                goto fail;
            }
            palette_off = palette_offset;
            if (palette_offset != 0 &&
                ((size_t)palette_offset < GP_TEX_HEADER_SIZE ||
                 (size_t)palette_offset > t->entry_size ||
                 palette > t->entry_size - palette_offset)) {
                gp_error_set(err,
                             "%s: texture %u palette offset 0x%X + 0x%lX exceeds entry size 0x%X",
                             entry->name, i, palette_offset, (unsigned long)palette,
                             t->entry_size);
                goto fail;
            }
            t->pixel_bytes = pixels;
            t->palette_bytes = palette;
            t->entry_offset = p;
            t->pixels = data + p + pixel_offset;
            t->palette = palette_offset != 0 ? data + p + palette_off : NULL;
        }
        p += t->entry_size;
    }
    if (p != data_size) {
        gp_error_set(err, "%s: texture bank has 0x%lX trailing bytes",
                     entry->name, (unsigned long)(data_size - p));
        goto fail;
    }

    out->kind = GP_ASSET_TEXBANK;
    out->bank_id = entry->id;
    out->name = entry->name;
    out->data = data;
    out->data_size = data_size;
    out->textures = textures;
    out->count = count;
    return 1;

fail:
    free(textures);
    free(data);
    return 0;
}

void gp_texture_bank_free(gp_texture_bank *bank) {
    if (bank == NULL) {
        return;
    }
    free(bank->textures);
    free(bank->data);
    memset(bank, 0, sizeof(*bank));
}

void gp_texture_rotate_palette(gp_texture *tex, int forward) {
    uint8_t *pal;
    unsigned first, last, i;
    uint8_t saved[2];

    if (tex == NULL || tex->palette == NULL) {
        return;
    }
    first = tex->cycle_first;
    last = tex->cycle_last;
    if (first >= last) {
        return;
    }
    if (tex->format_raw == 0 && last >= 16) {
        return;
    }
    if (tex->format_raw == 1 && last >= 256) {
        return;
    }
    pal = tex->palette;
    if (forward) {
        saved[0] = pal[first * 2];
        saved[1] = pal[first * 2 + 1];
        for (i = first; i < last; i++) {
            pal[i * 2] = pal[(i + 1) * 2];
            pal[i * 2 + 1] = pal[(i + 1) * 2 + 1];
        }
        pal[last * 2] = saved[0];
        pal[last * 2 + 1] = saved[1];
    } else {
        saved[0] = pal[last * 2];
        saved[1] = pal[last * 2 + 1];
        for (i = last; i > first; i--) {
            pal[i * 2] = pal[(i - 1) * 2];
            pal[i * 2 + 1] = pal[(i - 1) * 2 + 1];
        }
        pal[first * 2] = saved[0];
        pal[first * 2 + 1] = saved[1];
    }
}

int gp_texture_set_init(gp_texture_set *set, size_t capacity, gp_error *err) {
    if (set == NULL) {
        gp_error_set(err, "invalid texture set");
        return 0;
    }
    memset(set, 0, sizeof(*set));
    if (capacity != 0) {
        set->banks = (gp_texture_bank *)calloc(capacity, sizeof(gp_texture_bank));
        if (set->banks == NULL) {
            gp_error_set(err, "out of memory for %lu texture bank slots",
                         (unsigned long)capacity);
            return 0;
        }
        set->capacity = capacity;
    }
    return 1;
}

int gp_texture_set_add(gp_texture_set *set, gp_texture_bank *bank, gp_error *err) {
    if (set == NULL || bank == NULL) {
        gp_error_set(err, "invalid texture set add arguments");
        return 0;
    }
    if (set->count == set->capacity) {
        size_t new_capacity = set->capacity == 0 ? 8 : set->capacity * 2;
        gp_texture_bank *grown;
        if (new_capacity > ((size_t)-1) / sizeof(gp_texture_bank)) {
            gp_error_set(err, "texture set capacity overflow");
            return 0;
        }
        grown = (gp_texture_bank *)realloc(set->banks,
                                           new_capacity * sizeof(gp_texture_bank));
        if (grown == NULL) {
            gp_error_set(err, "out of memory growing texture set");
            return 0;
        }
        set->banks = grown;
        set->capacity = new_capacity;
    }
    set->banks[set->count++] = *bank;
    memset(bank, 0, sizeof(*bank));
    return 1;
}

const gp_texture *gp_texture_set_find(const gp_texture_set *set, uint32_t id) {
    size_t i;
    if (set == NULL) {
        return NULL;
    }
    /* texFind searches loaded slots newest first. */
    for (i = set->count; i > 0; i--) {
        const gp_texture_bank *bank = &set->banks[i - 1];
        size_t j;
        for (j = 0; j < bank->count; j++) {
            if (bank->textures[j].id == id) {
                return &bank->textures[j];
            }
        }
    }
    return NULL;
}

void gp_texture_set_free(gp_texture_set *set) {
    size_t i;
    if (set == NULL) {
        return;
    }
    for (i = 0; i < set->count; i++) {
        gp_texture_bank_free(&set->banks[i]);
    }
    free(set->banks);
    memset(set, 0, sizeof(*set));
}

const gp_texture *gp_texture_resolver_fn(void *ctx, uint32_t texture_id) {
    const gp_texture_resolver *resolver = (const gp_texture_resolver *)ctx;
    if (resolver == NULL) {
        return NULL;
    }
    return gp_texture_set_find(resolver->set, texture_id);
}

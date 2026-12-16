#include "port_asset_catalog.h"

#include <string.h>

#include "asset_catalog.inc"

const gp_asset_entry *gp_asset_catalog(size_t *count) {
    if (count != NULL) {
        *count = sizeof(gp_generated_asset_catalog) / sizeof(gp_generated_asset_catalog[0]);
    }
    return gp_generated_asset_catalog;
}

const gp_asset_entry *gp_asset_find_bank(gp_asset_kind kind, int32_t id) {
    size_t i;
    size_t count = sizeof(gp_generated_asset_catalog) / sizeof(gp_generated_asset_catalog[0]);
    for (i = 0; i < count; i++) {
        const gp_asset_entry *e = &gp_generated_asset_catalog[i];
        if (e->kind == kind && e->id == id) {
            return e;
        }
    }
    return NULL;
}

const gp_asset_entry *gp_asset_find_song(int32_t id) {
    return gp_asset_find_bank(GP_ASSET_SONG, id);
}

const gp_asset_entry *gp_asset_find_named(gp_asset_kind kind, const char *name) {
    size_t i;
    size_t count = sizeof(gp_generated_asset_catalog) / sizeof(gp_generated_asset_catalog[0]);
    if (name == NULL) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        const gp_asset_entry *e = &gp_generated_asset_catalog[i];
        if (e->kind == kind && strcmp(e->name, name) == 0) {
            return e;
        }
    }
    return NULL;
}

const gp_asset_entry *gp_asset_find_region(gp_asset_kind kind) {
    size_t i;
    size_t count = sizeof(gp_generated_asset_catalog) / sizeof(gp_generated_asset_catalog[0]);
    for (i = 0; i < count; i++) {
        const gp_asset_entry *e = &gp_generated_asset_catalog[i];
        if (e->kind == kind &&
            (kind == GP_ASSET_LANDSCAPE || kind == GP_ASSET_RECKEYS ||
             kind == GP_ASSET_DEBRIS)) {
            return e;
        }
    }
    return NULL;
}

int gp_asset_entry_span(const gp_rom *rom, const gp_asset_entry *entry, gp_span *out,
                        gp_error *err) {
    if (entry == NULL) {
        gp_error_set(err, "missing asset catalog entry");
        return 0;
    }
    if (entry->start > entry->end || !gp_rom_span_range(rom, entry->start, entry->end, out)) {
        gp_error_set(err, "%s: ROM range 0x%06X..0x%06X is outside the ROM",
                     entry->name, entry->start, entry->end);
        return 0;
    }
    return 1;
}

const char *gp_asset_kind_name(gp_asset_kind kind) {
    switch (kind) {
        case GP_ASSET_DEBRIS: return "debris";
        case GP_ASSET_TEXBANK: return "texbank";
        case GP_ASSET_OBJBANK: return "objbank";
        case GP_ASSET_LANDSCAPE: return "landscapes";
        case GP_ASSET_AUDIO_PTR: return "ptr";
        case GP_ASSET_AUDIO_WBK: return "wbk";
        case GP_ASSET_SONG: return "song";
        case GP_ASSET_RECKEYS: return "reckeys";
        default: return "unknown";
    }
}

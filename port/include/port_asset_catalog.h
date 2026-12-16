#ifndef PORT_ASSET_CATALOG_H
#define PORT_ASSET_CATALOG_H

#include "glover_port.h"
#include "port_rom.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Kinds of entry in the ROM asset region.  Values match the catalog table in
 * tools/gloverassets/gloverassets/catalog.py. */
typedef enum gp_asset_kind {
    GP_ASSET_DEBRIS = 0,
    GP_ASSET_TEXBANK,
    GP_ASSET_OBJBANK,
    GP_ASSET_LANDSCAPE,
    GP_ASSET_AUDIO_PTR,
    GP_ASSET_AUDIO_WBK,
    GP_ASSET_SONG,
    GP_ASSET_RECKEYS
} gp_asset_kind;

typedef struct gp_asset_entry {
    uint32_t start;      /* ROM file offset, inclusive */
    uint32_t end;        /* ROM file offset, exclusive (next file start) */
    gp_asset_kind kind;
    int32_t id;          /* loader case label, or -1 where there is none */
    const char *name;    /* loader/package name */
} gp_asset_entry;

/* The whole tracked catalog, in ROM order. */
const gp_asset_entry *gp_asset_catalog(size_t *count);

const gp_asset_entry *gp_asset_find_bank(gp_asset_kind kind, int32_t id);
const gp_asset_entry *gp_asset_find_song(int32_t id);
const gp_asset_entry *gp_asset_find_named(gp_asset_kind kind, const char *name);
const gp_asset_entry *gp_asset_find_region(gp_asset_kind kind); /* landscapes/reckeys */

/* Copy a catalog entry's bytes from the ROM. */
int gp_asset_entry_span(const gp_rom *rom, const gp_asset_entry *entry, gp_span *out,
                        gp_error *err);

const char *gp_asset_kind_name(gp_asset_kind kind);

#ifdef __cplusplus
}
#endif

#endif /* PORT_ASSET_CATALOG_H */

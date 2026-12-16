#ifndef PORT_ASSETS_H
#define PORT_ASSETS_H

/* Umbrella header for the native ROM asset layer. */
#include "glover_port.h"
#include "port_rom.h"
#include "port_asset_catalog.h"
#include "port_texture.h"
#include "port_objbank.h"
#include "port_audio.h"
#include "port_landscape.h"

#ifdef __cplusplus
extern "C" {
#endif

/* FLA2 (LZSS) container used by texture and object banks. */
int gp_fla2_is(gp_span bytes);
int gp_fla2_unpacked_size(gp_span bytes, size_t *out_size);
int gp_fla2_unpack(gp_span src, uint8_t *dst, size_t dst_size,
                   size_t *packed_size, gp_error *err);
int gp_fla2_unpack_alloc(gp_span src, uint8_t **out_data, size_t *out_size,
                         gp_error *err);

/* Return unpacked FLA2 bytes, or a copy of raw bytes when the span is not
 * FLA2.  `out_was_fla2` may be NULL. */
int gp_unpack_maybe_fla2(gp_span src, uint8_t **out_data, size_t *out_size,
                         int *out_was_fla2, gp_error *err);

/* A flat collection of loaded texture banks with newest-bank-first lookup,
 * matching texFind's search order. */
typedef struct gp_texture_set {
    gp_texture_bank *banks;
    size_t count;
    size_t capacity;
} gp_texture_set;

int gp_texture_set_init(gp_texture_set *set, size_t capacity, gp_error *err);
/* Takes ownership of `bank` on success (including on failure? no: caller
 * frees it; on success it is moved into the set). */
int gp_texture_set_add(gp_texture_set *set, gp_texture_bank *bank, gp_error *err);
const gp_texture *gp_texture_set_find(const gp_texture_set *set, uint32_t id);
void gp_texture_set_free(gp_texture_set *set);

/* Convenience resolver state for gp_obj_bank_load. */
typedef struct gp_texture_resolver {
    const gp_texture_set *set;
} gp_texture_resolver;

const gp_texture *gp_texture_resolver_fn(void *ctx, uint32_t texture_id);

#ifdef __cplusplus
}
#endif

#endif /* PORT_ASSETS_H */

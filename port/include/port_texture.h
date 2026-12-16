#ifndef PORT_TEXTURE_H
#define PORT_TEXTURE_H

#include "port_asset_catalog.h"
#include "port_rom.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GP_TEX_FLAG_PAL_ANIM 0x0004u
#define GP_TEX_HEADER_SIZE 0x24u

/* Format pair as stored in a bank: format 0 CI4, 1 CI8, 2 16-bit; a 16-bit
 * texture with mode 3 is IA16 rather than RGBA5551. */
typedef enum gp_texture_kind {
    GP_TEX_KIND_CI4 = 0,
    GP_TEX_KIND_CI8,
    GP_TEX_KIND_RGBA16,
    GP_TEX_KIND_IA16
} gp_texture_kind;

/* One native texture record.  pixels/palette point into the owning bank's
 * unpacked "data" buffer, in the ROM's N64 byte order (big-endian texels and
 * palette entries), which is what the renderer consumes. */
typedef struct gp_texture {
    uint32_t id;
    uint8_t cycle_first;
    uint8_t cycle_last;
    uint16_t flags;
    int16_t cycle_speed;
    int16_t cycle_phase;
    uint16_t width;
    uint16_t height;
    uint16_t mask_s;
    uint16_t mask_t;
    uint32_t entry_size;
    uint16_t mode;
    uint16_t format_raw;
    uint8_t *pixels;
    uint8_t *palette;          /* NULL when the format has no palette */
    size_t pixel_bytes;
    size_t palette_bytes;
    size_t entry_offset;       /* offset of the 0x24-byte header in data */
} gp_texture;

typedef struct gp_texture_bank {
    gp_asset_kind kind;        /* GP_ASSET_TEXBANK */
    int32_t bank_id;           /* catalog id (0..18, -1 for the unused bank) */
    const char *name;          /* catalog name (static string) */
    uint8_t *data;             /* unpacked bank bytes, owned */
    size_t data_size;
    gp_texture *textures;      /* owned array */
    size_t count;
} gp_texture_bank;

gp_texture_kind gp_texture_kind_of(const gp_texture *tex);
const char *gp_texture_kind_name(gp_texture_kind kind);

/* Load and parse one texture bank (FLA2-unpacked into native records). */
int gp_texture_bank_load(const gp_rom *rom, const gp_asset_entry *entry,
                         gp_texture_bank *out, gp_error *err);
void gp_texture_bank_free(gp_texture_bank *bank);

/* Rotate the big-endian palette entries [first..last] one place, matching
 * texAnimatePalettes' direction.  Keeps the raw palette in N64 byte order. */
void gp_texture_rotate_palette(gp_texture *tex, int forward);

#ifdef __cplusplus
}
#endif

#endif /* PORT_TEXTURE_H */

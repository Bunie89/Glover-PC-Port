#ifndef PORT_ROM_H
#define PORT_ROM_H

#include "glover_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The loaded ROM image.  gPortRom is the raw byte pointer used by generated
 * D_B0xxxxxx address expressions, exactly as the N64 build's asset symbols
 * resolved to 0xB0000000 + offset. */
typedef struct gp_rom {
    uint8_t *data;
    size_t size;
    int owns_data;
    char path[512];
} gp_rom;

extern uint8_t *gPortRom;

/* Load and verify a .z64/.v64/.n64 ROM into host memory (normalised to z64
 * byte order).  The port accepts only Glover (USA rev 0), 8 MiB, SHA-1
 * 270be17b3c8da9b88a7b99c2a545b0bce16837f4. */
int gp_rom_load_file(const char *path, gp_rom *rom, gp_error *err);
int gp_rom_load_memory(gp_span bytes, gp_rom *rom, gp_error *err);
void gp_rom_close(gp_rom *rom);
int gp_rom_verify(const gp_rom *rom, gp_error *err);

/* Bounds-checked views into the ROM. */
int gp_rom_span(const gp_rom *rom, uint32_t offset, uint32_t size, gp_span *out);
int gp_rom_span_range(const gp_rom *rom, uint32_t start, uint32_t end, gp_span *out);

/* SHA-1 of a byte range. */
void gp_sha1(const uint8_t *data, size_t len, uint8_t digest[20]);
void gp_sha1_hex(const uint8_t digest[20], char hex[41]);

/* Compile/runtime check that generated D_B0xxxxxx expressions resolve to
 * gPortRom + their catalog offsets (used by the asset smoke test). */
int gp_asset_addrs_selftest(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_ROM_H */

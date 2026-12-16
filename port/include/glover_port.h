#ifndef GLOVER_PORT_H
#define GLOVER_PORT_H

/*
 * Common types and bounds-checked byte readers for the native PC port.
 *
 * The port's own interfaces use fixed-width types and explicit big-endian
 * file decoding.  Game-visible N64 types will be layered separately under
 * port/include/PR when practical headers are added (W2).
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GLOVER_ROM_SIZE 0x800000u
#define GLOVER_ROM_SHA1 "270be17b3c8da9b88a7b99c2a545b0bce16837f4"
#define GLOVER_REGION_START 0x0F6680u
#define GLOVER_REGION_END 0x800000u

/* A human-readable diagnostic.  The message is always NUL terminated. */
typedef struct gp_error {
    char message[512];
} gp_error;

void gp_error_clear(gp_error *err);
void gp_error_set(gp_error *err, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

/* A non-owning view of bytes. */
typedef struct gp_span {
    const uint8_t *data;
    size_t size;
} gp_span;

/* Slice [off, off + len) out of span.  Returns 1 on success. */
int gp_span_slice(gp_span span, size_t off, size_t len, gp_span *out);
int gp_span_prefix(gp_span span, size_t len, gp_span *out);

/* Explicit big-endian scalar decoding (the file byte order of the N64 ROM). */
uint16_t gp_be16(const uint8_t *p);
uint32_t gp_be32(const uint8_t *p);
uint64_t gp_be64(const uint8_t *p);
int16_t gp_be16s(const uint8_t *p);
int32_t gp_be32s(const uint8_t *p);
float gp_be_f32(const uint8_t *p);

/* Sequential bounds-checked reader.  Every getter sets r->failed and returns
 * zero when out of bounds; callers check the flag (or use gp_reader_ok). */
typedef struct gp_reader {
    gp_span span;
    size_t pos;
    int failed;
} gp_reader;

void gp_reader_init(gp_reader *r, gp_span span);
int gp_reader_at(gp_span span, size_t off, size_t len, gp_reader *r);
int gp_reader_ok(const gp_reader *r);
int gp_reader_seek(gp_reader *r, size_t pos);
int gp_reader_skip(gp_reader *r, size_t n);
size_t gp_reader_remaining(const gp_reader *r);
uint8_t gp_reader_u8(gp_reader *r);
uint16_t gp_reader_u16(gp_reader *r);
uint32_t gp_reader_u32(gp_reader *r);
uint64_t gp_reader_u64(gp_reader *r);
int16_t gp_reader_s16(gp_reader *r);
int32_t gp_reader_s32(gp_reader *r);
float gp_reader_f32(gp_reader *r);
int gp_reader_bytes(gp_reader *r, void *dst, size_t n);
int gp_reader_span(gp_reader *r, size_t n, gp_span *out);

#ifdef __cplusplus
}
#endif

#endif /* GLOVER_PORT_H */

/*
 * FLA2: Glover's LZSS container ("FLA2", little-endian unpacked size, stream).
 * The decoder follows src/game/lzss.c / tools/gloverassets/fla2.py: one flag
 * byte per eight items, MSB first, set bit = back-reference
 * (DDDDLLLL DDDDDDDD, length L+2, distance D into a zeroed 4 KiB ring);
 * a reference whose first byte is zero terminates the stream.
 */
#include "port_assets.h"

#include <stdlib.h>
#include <string.h>

#define FLA2_WINDOW 0x1000u
#define FLA2_MAX_OUTPUT (128u * 1024u * 1024u)

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int gp_fla2_is(gp_span bytes) {
    return bytes.size >= 8 && memcmp(bytes.data, "FLA2", 4) == 0;
}

int gp_fla2_unpacked_size(gp_span bytes, size_t *out_size) {
    if (!gp_fla2_is(bytes) || out_size == NULL) {
        return 0;
    }
    *out_size = (size_t)read_le32(bytes.data + 4);
    return 1;
}

int gp_fla2_unpack(gp_span src, uint8_t *dst, size_t dst_size,
                   size_t *packed_size, gp_error *err) {
    uint8_t ring[FLA2_WINDOW];
    size_t expected;
    size_t pos;
    size_t out;
    int done;

    if (!gp_fla2_is(src) || dst == NULL) {
        gp_error_set(err, "not an FLA2 stream");
        return 0;
    }
    expected = (size_t)read_le32(src.data + 4);
    if (expected > FLA2_MAX_OUTPUT) {
        gp_error_set(err, "FLA2 unpacked size 0x%lX is implausibly large",
                     (unsigned long)expected);
        return 0;
    }
    if (dst_size < expected) {
        gp_error_set(err, "FLA2 output buffer is 0x%lX bytes, need 0x%lX",
                     (unsigned long)dst_size, (unsigned long)expected);
        return 0;
    }

    memset(ring, 0, sizeof(ring));
    pos = 8;
    out = 0;
    done = 0;
    while (!done) {
        uint8_t flags;
        int bit;
        if (pos >= src.size) {
            gp_error_set(err, "FLA2 stream ends before terminator at +0x%lX",
                         (unsigned long)pos);
            return 0;
        }
        flags = src.data[pos++];
        for (bit = 0; bit < 8 && !done; bit++) {
            if (flags & 0x80) {
                uint8_t first;
                size_t dist;
                size_t len;
                size_t i;
                if (pos >= src.size) {
                    gp_error_set(err, "FLA2 reference truncated at +0x%lX",
                                 (unsigned long)pos);
                    return 0;
                }
                first = src.data[pos++];
                if (first == 0) {
                    done = 1;
                    break;
                }
                if (pos >= src.size) {
                    gp_error_set(err, "FLA2 reference low byte missing at +0x%lX",
                                 (unsigned long)pos);
                    return 0;
                }
                dist = ((size_t)(first & 0xF0) << 4) | src.data[pos++];
                if (dist == 0) {
                    dist = FLA2_WINDOW;
                }
                len = (size_t)(first & 0x0F) + 2;
                for (i = 0; i < len; i++) {
                    uint8_t value;
                    if (out >= expected) {
                        gp_error_set(err, "FLA2 output overruns declared size 0x%lX",
                                     (unsigned long)expected);
                        return 0;
                    }
                    value = ring[(out - dist) & (FLA2_WINDOW - 1)];
                    ring[out & (FLA2_WINDOW - 1)] = value;
                    dst[out++] = value;
                }
            } else {
                uint8_t value;
                if (pos >= src.size) {
                    gp_error_set(err, "FLA2 literal truncated at +0x%lX",
                                 (unsigned long)pos);
                    return 0;
                }
                value = src.data[pos++];
                if (out >= expected) {
                    gp_error_set(err, "FLA2 output overruns declared size 0x%lX",
                                 (unsigned long)expected);
                    return 0;
                }
                ring[out & (FLA2_WINDOW - 1)] = value;
                dst[out++] = value;
            }
            flags = (uint8_t)(flags << 1);
        }
    }

    if (out != expected) {
        gp_error_set(err, "FLA2 unpacked to 0x%lX bytes; header says 0x%lX",
                     (unsigned long)out, (unsigned long)expected);
        return 0;
    }
    if (packed_size != NULL) {
        *packed_size = pos;
    }
    return 1;
}

int gp_fla2_unpack_alloc(gp_span src, uint8_t **out_data, size_t *out_size,
                         gp_error *err) {
    size_t expected;
    uint8_t *data;

    if (out_data == NULL || out_size == NULL) {
        gp_error_set(err, "invalid FLA2 output arguments");
        return 0;
    }
    *out_data = NULL;
    *out_size = 0;
    if (!gp_fla2_unpacked_size(src, &expected)) {
        gp_error_set(err, "not an FLA2 stream");
        return 0;
    }
    if (expected > FLA2_MAX_OUTPUT) {
        gp_error_set(err, "FLA2 unpacked size 0x%lX is implausibly large",
                     (unsigned long)expected);
        return 0;
    }
    data = (uint8_t *)malloc(expected != 0 ? expected : 1);
    if (data == NULL) {
        gp_error_set(err, "out of memory unpacking FLA2 (0x%lX bytes)",
                     (unsigned long)expected);
        return 0;
    }
    if (!gp_fla2_unpack(src, data, expected, NULL, err)) {
        free(data);
        return 0;
    }
    *out_data = data;
    *out_size = expected;
    return 1;
}

int gp_unpack_maybe_fla2(gp_span src, uint8_t **out_data, size_t *out_size,
                         int *out_was_fla2, gp_error *err) {
    uint8_t *copy;

    if (out_data == NULL || out_size == NULL) {
        gp_error_set(err, "invalid unpack output arguments");
        return 0;
    }
    *out_data = NULL;
    *out_size = 0;
    if (out_was_fla2 != NULL) {
        *out_was_fla2 = 0;
    }
    if (gp_fla2_is(src)) {
        if (!gp_fla2_unpack_alloc(src, out_data, out_size, err)) {
            return 0;
        }
        if (out_was_fla2 != NULL) {
            *out_was_fla2 = 1;
        }
        return 1;
    }
    copy = (uint8_t *)malloc(src.size != 0 ? src.size : 1);
    if (copy == NULL) {
        gp_error_set(err, "out of memory copying 0x%lX raw asset bytes",
                     (unsigned long)src.size);
        return 0;
    }
    if (src.size != 0) {
        memcpy(copy, src.data, src.size);
    }
    *out_data = copy;
    *out_size = src.size;
    return 1;
}

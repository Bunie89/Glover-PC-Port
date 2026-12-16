#include "glover_port.h"

#include <string.h>

int gp_span_slice(gp_span span, size_t off, size_t len, gp_span *out) {
    if (out == NULL || off > span.size || len > span.size - off) {
        return 0;
    }
    out->data = span.data + off;
    out->size = len;
    return 1;
}

int gp_span_prefix(gp_span span, size_t len, gp_span *out) {
    return gp_span_slice(span, 0, len, out);
}

uint16_t gp_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

uint32_t gp_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

uint64_t gp_be64(const uint8_t *p) {
    return ((uint64_t)gp_be32(p) << 32) | (uint64_t)gp_be32(p + 4);
}

int16_t gp_be16s(const uint8_t *p) {
    return (int16_t)gp_be16(p);
}

int32_t gp_be32s(const uint8_t *p) {
    return (int32_t)gp_be32(p);
}

float gp_be_f32(const uint8_t *p) {
    uint32_t bits = gp_be32(p);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

void gp_reader_init(gp_reader *r, gp_span span) {
    r->span = span;
    r->pos = 0;
    r->failed = 0;
}

int gp_reader_at(gp_span span, size_t off, size_t len, gp_reader *r) {
    gp_span sub;
    if (r == NULL || !gp_span_slice(span, off, len, &sub)) {
        if (r != NULL) {
            r->span.data = NULL;
            r->span.size = 0;
            r->pos = 0;
            r->failed = 1;
        }
        return 0;
    }
    gp_reader_init(r, sub);
    return 1;
}

int gp_reader_ok(const gp_reader *r) {
    return r != NULL && !r->failed;
}

static int reader_need(gp_reader *r, size_t n) {
    if (r == NULL || r->failed) {
        return 0;
    }
    if (r->pos > r->span.size || n > r->span.size - r->pos) {
        r->failed = 1;
        return 0;
    }
    return 1;
}

int gp_reader_seek(gp_reader *r, size_t pos) {
    if (r == NULL || r->failed || pos > r->span.size) {
        if (r != NULL) {
            r->failed = 1;
        }
        return 0;
    }
    r->pos = pos;
    return 1;
}

int gp_reader_skip(gp_reader *r, size_t n) {
    if (!reader_need(r, n)) {
        return 0;
    }
    r->pos += n;
    return 1;
}

size_t gp_reader_remaining(const gp_reader *r) {
    if (r == NULL || r->failed || r->pos > r->span.size) {
        return 0;
    }
    return r->span.size - r->pos;
}

uint8_t gp_reader_u8(gp_reader *r) {
    if (!reader_need(r, 1)) {
        return 0;
    }
    return r->span.data[r->pos++];
}

uint16_t gp_reader_u16(gp_reader *r) {
    uint16_t v;
    if (!reader_need(r, 2)) {
        return 0;
    }
    v = gp_be16(r->span.data + r->pos);
    r->pos += 2;
    return v;
}

uint32_t gp_reader_u32(gp_reader *r) {
    uint32_t v;
    if (!reader_need(r, 4)) {
        return 0;
    }
    v = gp_be32(r->span.data + r->pos);
    r->pos += 4;
    return v;
}

uint64_t gp_reader_u64(gp_reader *r) {
    uint64_t v;
    if (!reader_need(r, 8)) {
        return 0;
    }
    v = gp_be64(r->span.data + r->pos);
    r->pos += 8;
    return v;
}

int16_t gp_reader_s16(gp_reader *r) {
    return (int16_t)gp_reader_u16(r);
}

int32_t gp_reader_s32(gp_reader *r) {
    return (int32_t)gp_reader_u32(r);
}

float gp_reader_f32(gp_reader *r) {
    uint32_t bits;
    float value;
    if (!reader_need(r, 4)) {
        return 0.0f;
    }
    bits = gp_be32(r->span.data + r->pos);
    r->pos += 4;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

int gp_reader_bytes(gp_reader *r, void *dst, size_t n) {
    if (!reader_need(r, n)) {
        return 0;
    }
    if (n != 0 && dst != NULL) {
        memcpy(dst, r->span.data + r->pos, n);
    }
    r->pos += n;
    return 1;
}

int gp_reader_span(gp_reader *r, size_t n, gp_span *out) {
    if (!reader_need(r, n) || out == NULL) {
        return 0;
    }
    out->data = r->span.data + r->pos;
    out->size = n;
    r->pos += n;
    return 1;
}

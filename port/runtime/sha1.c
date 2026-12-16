/*
 * Portable SHA-1 (FIPS 180-1), used only to verify the user's ROM image.
 * Straightforward one-shot implementation; no platform crypto dependency.
 */
#include "glover_port.h"

#include <string.h>

typedef struct {
    uint32_t h[5];
    uint64_t total;
    uint8_t block[64];
    size_t used;
} sha1_ctx;

static uint32_t rol32(uint32_t v, unsigned n) {
    return (v << n) | (v >> (32 - n));
}

static void sha1_block(sha1_ctx *ctx, const uint8_t block[64]) {
    uint32_t w[80];
    uint32_t a, b, c, d, e;
    uint32_t f, k, temp;
    int i;

    for (i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               (uint32_t)block[i * 4 + 3];
    }
    for (i = 16; i < 80; i++) {
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    a = ctx->h[0];
    b = ctx->h[1];
    c = ctx->h[2];
    d = ctx->h[3];
    e = ctx->h[4];
    for (i = 0; i < 80; i++) {
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCu;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6u;
        }
        temp = rol32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rol32(b, 30);
        b = a;
        a = temp;
    }
    ctx->h[0] += a;
    ctx->h[1] += b;
    ctx->h[2] += c;
    ctx->h[3] += d;
    ctx->h[4] += e;
}

void gp_sha1(const uint8_t *data, size_t len, uint8_t digest[20]) {
    sha1_ctx ctx;
    uint64_t bits;
    size_t i;

    ctx.h[0] = 0x67452301u;
    ctx.h[1] = 0xEFCDAB89u;
    ctx.h[2] = 0x98BADCFEu;
    ctx.h[3] = 0x10325476u;
    ctx.h[4] = 0xC3D2E1F0u;
    ctx.total = 0;
    ctx.used = 0;

    while (len != 0) {
        size_t take = 64 - ctx.used;
        if (take > len) {
            take = len;
        }
        memcpy(ctx.block + ctx.used, data, take);
        ctx.used += take;
        ctx.total += take;
        data += take;
        len -= take;
        if (ctx.used == 64) {
            sha1_block(&ctx, ctx.block);
            ctx.used = 0;
        }
    }

    bits = ctx.total * 8u;
    ctx.block[ctx.used++] = 0x80;
    if (ctx.used > 56) {
        while (ctx.used < 64) {
            ctx.block[ctx.used++] = 0;
        }
        sha1_block(&ctx, ctx.block);
        ctx.used = 0;
    }
    while (ctx.used < 56) {
        ctx.block[ctx.used++] = 0;
    }
    for (i = 0; i < 8; i++) {
        ctx.block[56 + i] = (uint8_t)(bits >> (56 - i * 8));
    }
    sha1_block(&ctx, ctx.block);

    for (i = 0; i < 5; i++) {
        digest[i * 4] = (uint8_t)(ctx.h[i] >> 24);
        digest[i * 4 + 1] = (uint8_t)(ctx.h[i] >> 16);
        digest[i * 4 + 2] = (uint8_t)(ctx.h[i] >> 8);
        digest[i * 4 + 3] = (uint8_t)ctx.h[i];
    }
}

void gp_sha1_hex(const uint8_t digest[20], char hex[41]) {
    static const char digits[] = "0123456789abcdef";
    int i;

    for (i = 0; i < 20; i++) {
        hex[i * 2] = digits[digest[i] >> 4];
        hex[i * 2 + 1] = digits[digest[i] & 0x0F];
    }
    hex[40] = '\0';
}

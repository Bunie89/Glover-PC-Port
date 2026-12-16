/* ROM-free unit tests for the port's byte, SHA-1, FLA2 and record primitives. */
#include "port_assets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define EXPECT(cond)                                                          \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static void test_big_endian_and_span(void) {
    static const uint8_t bytes[] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0,
                                    0x3F, 0x80, 0x00, 0x00, 0xFF, 0xFE, 0x00, 0x00};
    gp_span span = {bytes, sizeof(bytes)};
    gp_span sub;
    gp_reader r;

    EXPECT(gp_be16(bytes) == 0x1234);
    EXPECT(gp_be32(bytes) == 0x12345678u);
    EXPECT(gp_be64(bytes) == 0x123456789ABCDEF0ull);
    EXPECT(gp_be16s(bytes + 12) == -2);
    EXPECT(gp_be_f32(bytes + 8) == 1.0f);

    EXPECT(gp_span_slice(span, 2, 4, &sub));
    EXPECT(sub.size == 4 && sub.data == bytes + 2);
    EXPECT(!gp_span_slice(span, 10, 10, &sub));
    EXPECT(!gp_span_slice(span, (size_t)-1, 1, &sub));
    EXPECT(gp_span_prefix(span, 3, &sub) && sub.size == 3);

    gp_reader_init(&r, span);
    EXPECT(gp_reader_u16(&r) == 0x1234);
    EXPECT(gp_reader_u32(&r) == 0x56789ABCul);
    EXPECT(gp_reader_s16(&r) == 0xDEF0 - 0x10000);
    EXPECT(gp_reader_remaining(&r) == 8);
    EXPECT(gp_reader_seek(&r, 8));
    EXPECT(gp_reader_f32(&r) == 1.0f);
    EXPECT(gp_reader_ok(&r));
    EXPECT(gp_reader_u32(&r) == 0xFFFE0000u);
    EXPECT(gp_reader_ok(&r));
    EXPECT(gp_reader_u8(&r) == 0); /* latched failure */
    EXPECT(!gp_reader_ok(&r));

    {
        gp_span cut;
        EXPECT(!gp_reader_at(span, 12, 5, &r));
        EXPECT(!gp_reader_ok(&r));
        gp_reader_at(span, 0, 8, &r);
        EXPECT(gp_reader_span(&r, 8, &cut) && cut.size == 8);
        EXPECT(!gp_reader_span(&r, 1, &cut));
    }
}

static void test_sha1(void) {
    uint8_t digest[20];
    char hex[41];

    gp_sha1((const uint8_t *)"abc", 3, digest);
    gp_sha1_hex(digest, hex);
    EXPECT(strcmp(hex, "a9993e364706816aba3e25717850c26c9cd0d89d") == 0);

    gp_sha1((const uint8_t *)"", 0, digest);
    gp_sha1_hex(digest, hex);
    EXPECT(strcmp(hex, "da39a3ee5e6b4b0d3255bfef95601890afd80709") == 0);

    gp_sha1((const uint8_t *)"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, digest);
    gp_sha1_hex(digest, hex);
    EXPECT(strcmp(hex, "84983e441c3bd26ebaae4aa1f95129e5e54670f1") == 0);
}

static void test_fla2(void) {
    /* "hello": one zero-flag group of five literals, terminator bit at 5. */
    static const uint8_t literals[] = {
        'F', 'L', 'A', '2', 5, 0, 0, 0,
        0x04, 'h', 'e', 'l', 'l', 'o', 0x00
    };
    /* "abcdabcd": four literals then an overlapping back-reference (dist 4, len 4). */
    static const uint8_t backref[] = {
        'F', 'L', 'A', '2', 8, 0, 0, 0,
        0x0C, 'a', 'b', 'c', 'd', 0x02, 0x04, 0x00
    };
    static const uint8_t short_header[] = {'F', 'L', 'A', '2', 0, 0, 0, 0, 0xFF};
    uint8_t out[16];
    size_t packed = 0;
    size_t size = 0;
    uint8_t *allocated = NULL;
    gp_error err;

    gp_error_clear(&err);
    EXPECT(gp_fla2_is((gp_span){literals, sizeof(literals)}));
    EXPECT(gp_fla2_unpacked_size((gp_span){literals, sizeof(literals)}, &size) && size == 5);
    EXPECT(gp_fla2_unpack((gp_span){literals, sizeof(literals)}, out, sizeof(out), &packed, &err));
    EXPECT(packed == sizeof(literals));
    EXPECT(memcmp(out, "hello", 5) == 0);

    EXPECT(gp_fla2_unpack((gp_span){backref, sizeof(backref)}, out, sizeof(out), &packed, &err));
    EXPECT(packed == sizeof(backref));
    EXPECT(memcmp(out, "abcdabcd", 8) == 0);

    EXPECT(gp_fla2_unpack_alloc((gp_span){backref, sizeof(backref)}, &allocated, &size, &err));
    EXPECT(allocated != NULL && size == 8 && memcmp(allocated, "abcdabcd", 8) == 0);
    free(allocated);

    /* Output buffer too small, truncated stream, and non-FLA2 input must fail. */
    EXPECT(!gp_fla2_unpack((gp_span){literals, sizeof(literals)}, out, 4, &packed, &err));
    EXPECT(!gp_fla2_unpack((gp_span){short_header, sizeof(short_header)}, out, sizeof(out), &packed, &err));
    EXPECT(!gp_fla2_unpack((gp_span){literals, 6}, out, sizeof(out), &packed, &err));

    {
        const uint8_t raw[] = "raw bytes";
        uint8_t *copy = NULL;
        int was = -1;
        size_t raw_size = 0;
        EXPECT(gp_unpack_maybe_fla2((gp_span){raw, sizeof(raw)}, &copy, &raw_size, &was, &err));
        EXPECT(was == 0 && raw_size == sizeof(raw) && memcmp(copy, raw, sizeof(raw)) == 0);
        free(copy);
    }
}

static void test_records(void) {
    static const uint8_t bytes[] = {
        0, 0, 0, 7, 'a', 'b', 'c',
        0, 0, 0, 4,
        0, 0, 0, 8, 1, 2, 3, 4
    };
    gp_span span = {bytes, sizeof(bytes)};
    gp_record_span *records = NULL;
    size_t count = 0;
    gp_error err;
    static const uint8_t bad[] = {0, 0, 0, 2};

    EXPECT(gp_split_records(span, &records, &count, &err));
    EXPECT(count == 3);
    if (count == 3) {
        EXPECT(records[0].offset == 0 && records[0].payload_offset == 4 &&
               records[0].payload_size == 3);
        EXPECT(records[1].offset == 7 && records[1].payload_offset == 11 &&
               records[1].payload_size == 0);
        EXPECT(records[2].offset == 11 && records[2].payload_offset == 15 &&
               records[2].payload_size == 4);
    }
    free(records);
    EXPECT(!gp_split_records((gp_span){bad, sizeof(bad)}, &records, &count, &err));
    EXPECT(records == NULL && count == 0);
}

static void test_palette_rotation(void) {
    /* Four big-endian RGBA5551 palette entries 0x0001..0x0004. */
    uint8_t palette[12] = {
        0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04, 0x00, 0x05, 0x00, 0x06
    };
    gp_texture tex;
    memset(&tex, 0, sizeof(tex));
    tex.format_raw = 0;
    tex.palette = palette;
    tex.cycle_first = 1;
    tex.cycle_last = 3;

    gp_texture_rotate_palette(&tex, 1);
    EXPECT(gp_be16(palette + 2) == 0x0003);
    EXPECT(gp_be16(palette + 4) == 0x0004);
    EXPECT(gp_be16(palette + 6) == 0x0002);
    gp_texture_rotate_palette(&tex, 0);
    EXPECT(gp_be16(palette + 2) == 0x0002);
    EXPECT(gp_be16(palette + 4) == 0x0003);
    EXPECT(gp_be16(palette + 6) == 0x0004);
}

static void test_catalog(void) {
    size_t count = 0;
    const gp_asset_entry *entries = gp_asset_catalog(&count);
    EXPECT(entries != NULL && count == 143);
    EXPECT(gp_asset_find_bank(GP_ASSET_TEXBANK, 0) != NULL);
    EXPECT(gp_asset_find_bank(GP_ASSET_OBJBANK, 0) != NULL);
    EXPECT(gp_asset_find_bank(GP_ASSET_TEXBANK, 999) == NULL);
    EXPECT(gp_asset_find_song(60) != NULL && gp_asset_find_song(61) == NULL);
    EXPECT(gp_asset_find_region(GP_ASSET_LANDSCAPE) != NULL);
    EXPECT(gp_asset_find_region(GP_ASSET_RECKEYS) != NULL);
    EXPECT(gp_asset_find_named(GP_ASSET_AUDIO_PTR, "music_ptr") != NULL);
    EXPECT(gp_asset_find_named(GP_ASSET_AUDIO_WBK, "sfx_wbk") != NULL);
}

int main(void) {
    test_big_endian_and_span();
    test_sha1();
    test_fla2();
    test_records();
    test_palette_rotation();
    test_catalog();
    if (failures != 0) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("glover_assets unit tests: OK\n");
    return 0;
}

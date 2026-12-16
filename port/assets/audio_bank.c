#include "port_audio.h"

#include <stdlib.h>
#include <string.h>

#include "arena.h"

#define GP_AUDIO_MAX_WAVES 8192u
#define GP_AUDIO_MAX_BOOK_COEFFS 65536u

static const char PTR_MAGIC[16] = "N64 PtrTablesV2";
static const char WBK_MAGIC[16] = "N64 WaveTables ";

static int audio_fail(gp_error *err, const gp_asset_entry *entry, const char *msg) {
    gp_error_set(err, "%s: %s", entry != NULL ? entry->name : "audio", msg);
    return 0;
}

int gp_audio_bank_load(const gp_rom *rom, const gp_asset_entry *ptr_entry,
                       const gp_asset_entry *wbk_entry, gp_audio_bank *out,
                       gp_error *err) {
    gp_span table;
    gp_span wbk;
    struct gp_arena *arena;
    gp_reader r;
    uint32_t count, t1, t2, t3;
    size_t name_i;
    gp_wave *waves;
    uint32_t i;

    if (out == NULL) {
        gp_error_set(err, "invalid audio bank output");
        return 0;
    }
    memset(out, 0, sizeof(*out));
    if (ptr_entry == NULL || ptr_entry->kind != GP_ASSET_AUDIO_PTR ||
        wbk_entry == NULL || wbk_entry->kind != GP_ASSET_AUDIO_WBK) {
        gp_error_set(err, "audio loader needs a ptr table and a wave bank entry");
        return 0;
    }
    if (!gp_asset_entry_span(rom, ptr_entry, &table, err) ||
        !gp_asset_entry_span(rom, wbk_entry, &wbk, err)) {
        return 0;
    }
    if (table.size < 0x30) {
        return audio_fail(err, ptr_entry, "pointer table is shorter than 0x30 bytes");
    }
    if (wbk.size < 16) {
        return audio_fail(err, wbk_entry, "wave bank is shorter than 16 bytes");
    }
    if (memcmp(table.data, PTR_MAGIC, 16) != 0) {
        return audio_fail(err, ptr_entry, "missing N64 PtrTablesV2 magic");
    }
    if (memcmp(wbk.data, WBK_MAGIC, 16) != 0) {
        return audio_fail(err, wbk_entry, "missing N64 WaveTables magic");
    }
    arena = gp_arena_create();
    if (arena == NULL) {
        gp_error_set(err, "out of memory creating audio bank arena");
        return 0;
    }
    out->arena = arena;
    out->ptr_entry = ptr_entry;
    out->wbk_entry = wbk_entry;
    out->table = table;
    out->wave_bank = wbk;

    for (name_i = 0; name_i < 12; name_i++) {
        uint8_t ch = table.data[0x14 + name_i];
        if (ch == 0) {
            break;
        }
        out->wave_bank_name[name_i] = (char)ch;
    }
    out->wave_bank_name[name_i] = '\0';

    if (!gp_reader_at(table, 0x20, 16, &r)) {
        gp_audio_bank_free(out);
        return audio_fail(err, ptr_entry, "cannot read pointer table header");
    }
    count = gp_reader_u32(&r);
    t1 = gp_reader_u32(&r);
    t2 = gp_reader_u32(&r);
    t3 = gp_reader_u32(&r);
    (void)t1;
    (void)t2;
    if (count == 0 || count > GP_AUDIO_MAX_WAVES) {
        gp_audio_bank_free(out);
        gp_error_set(err, "%s: bad wave count %u", ptr_entry->name, count);
        return 0;
    }
    if (t3 > table.size || (size_t)count * 4 > table.size - t3) {
        gp_audio_bank_free(out);
        return audio_fail(err, ptr_entry, "wave offset table is outside the pointer table");
    }
    waves = (gp_wave *)gp_arena_alloc(arena, (size_t)count * sizeof(gp_wave), 16);
    if (waves == NULL) {
        gp_audio_bank_free(out);
        gp_error_set(err, "%s: out of memory for %u waves", ptr_entry->name, count);
        return 0;
    }

    for (i = 0; i < count; i++) {
        gp_wave *w = &waves[i];
        gp_reader wr;
        uint32_t rec_off = gp_be32(table.data + t3 + (size_t)i * 4);
        uint32_t sample_off, sample_len, type, loop_off, book_off, zero;
        int j;

        if (rec_off > table.size || table.size - rec_off < 24 ||
            !gp_reader_at(table, rec_off, 24, &wr)) {
            gp_error_set(err, "%s: wave %u record at 0x%X is outside the pointer table",
                         ptr_entry->name, i, rec_off);
            gp_audio_bank_free(out);
            return 0;
        }
        sample_off = gp_reader_u32(&wr);
        sample_len = gp_reader_u32(&wr);
        type = gp_reader_u32(&wr);
        loop_off = gp_reader_u32(&wr);
        book_off = gp_reader_u32(&wr);
        zero = gp_reader_u32(&wr);
        (void)zero;
        if (sample_off > wbk.size || (size_t)sample_len > wbk.size - sample_off) {
            gp_error_set(err, "%s: wave %u samples 0x%X..0x%X are outside wave bank %s",
                         ptr_entry->name, i, sample_off, sample_off + sample_len,
                         wbk_entry->name);
            gp_audio_bank_free(out);
            return 0;
        }
        w->index = i;
        w->sample = wbk.data + sample_off;
        w->sample_bytes = sample_len;
        w->type = type;

        if (loop_off != 0) {
            gp_reader lr;
            if (loop_off > table.size || table.size - loop_off < 0x2C ||
                !gp_reader_at(table, loop_off, 0x2C, &lr)) {
                gp_error_set(err, "%s: wave %u loop record at 0x%X is outside the pointer table",
                             ptr_entry->name, i, loop_off);
                gp_audio_bank_free(out);
                return 0;
            }
            w->has_loop = 1;
            w->loop.start = gp_reader_u32(&lr);
            w->loop.end = gp_reader_u32(&lr);
            w->loop.count = gp_reader_u32(&lr);
            for (j = 0; j < 16; j++) {
                w->loop.state[j] = gp_reader_s16(&lr);
            }
        }

        if (book_off == 0) {
            gp_error_set(err, "%s: wave %u has no ADPCM book", ptr_entry->name, i);
            gp_audio_bank_free(out);
            return 0;
        }
        {
            gp_reader br;
            uint32_t order, predictors;
            size_t coeffs;
            size_t k;
            if (book_off > table.size || table.size - book_off < 8 ||
                !gp_reader_at(table, book_off, 8, &br)) {
                gp_error_set(err, "%s: wave %u book at 0x%X is outside the pointer table",
                             ptr_entry->name, i, book_off);
                gp_audio_bank_free(out);
                return 0;
            }
            order = gp_reader_u32(&br);
            predictors = gp_reader_u32(&br);
            if (order == 0 || order > 32 || predictors == 0 || predictors > 64 ||
                (size_t)order > GP_AUDIO_MAX_BOOK_COEFFS / predictors) {
                gp_error_set(err, "%s: wave %u has bad book order %u predictors %u",
                             ptr_entry->name, i, order, predictors);
                gp_audio_bank_free(out);
                return 0;
            }
            coeffs = (size_t)order * predictors * 8u;
            if (coeffs > GP_AUDIO_MAX_BOOK_COEFFS ||
                book_off + 8 > table.size ||
                coeffs * 2 > table.size - (book_off + 8)) {
                gp_error_set(err, "%s: wave %u book coefficients at 0x%X are outside the pointer table",
                             ptr_entry->name, i, book_off);
                gp_audio_bank_free(out);
                return 0;
            }
            w->book.order = order;
            w->book.predictors = predictors;
            w->book.coeff_count = coeffs;
            w->book.coeffs = (int16_t *)gp_arena_alloc(
                arena, coeffs * sizeof(int16_t), 16);
            if (w->book.coeffs == NULL) {
                gp_error_set(err, "%s: out of memory for wave %u book coefficients",
                             ptr_entry->name, i);
                gp_audio_bank_free(out);
                return 0;
            }
            if (!gp_reader_at(table, (size_t)book_off + 8, coeffs * 2, &br)) {
                gp_audio_bank_free(out);
                return audio_fail(err, ptr_entry, "cannot read book coefficients");
            }
            for (k = 0; k < coeffs; k++) {
                w->book.coeffs[k] = gp_reader_s16(&br);
            }
        }
    }
    out->waves = waves;
    out->wave_count = count;
    return 1;
}

void gp_audio_bank_free(gp_audio_bank *bank) {
    if (bank == NULL) {
        return;
    }
    if (bank->arena != NULL) {
        gp_arena_destroy(bank->arena);
    }
    memset(bank, 0, sizeof(*bank));
}

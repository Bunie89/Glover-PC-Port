#include "port_landscape.h"

#include <stdlib.h>
#include <string.h>

#define GP_RECORD_MAX_COUNT 65536u

int gp_split_records(gp_span span, gp_record_span **out, size_t *count,
                     gp_error *err) {
    gp_record_span *records = NULL;
    size_t used = 0;
    size_t capacity = 0;
    size_t pos = 0;

    if (out == NULL || count == NULL) {
        gp_error_set(err, "invalid record splitter arguments");
        return 0;
    }
    *out = NULL;
    *count = 0;
    while (pos < span.size) {
        uint32_t size;
        gp_record_span *grown;
        if (span.size - pos < 4) {
            gp_error_set(err, "truncated record size word at +0x%lX", (unsigned long)pos);
            free(records);
            return 0;
        }
        size = gp_be32(span.data + pos);
        if (size < 4 || (size_t)size > span.size - pos) {
            gp_error_set(err, "bad record size 0x%X at +0x%lX (0x%lX bytes remain)",
                         size, (unsigned long)pos,
                         (unsigned long)(span.size - pos));
            free(records);
            return 0;
        }
        if (used == GP_RECORD_MAX_COUNT) {
            gp_error_set(err, "too many size-prefixed records (limit %u)",
                         GP_RECORD_MAX_COUNT);
            free(records);
            return 0;
        }
        if (used == capacity) {
            size_t new_capacity = capacity == 0 ? 16 : capacity * 2;
            grown = (gp_record_span *)realloc(records,
                                              new_capacity * sizeof(gp_record_span));
            if (grown == NULL) {
                gp_error_set(err, "out of memory for records");
                free(records);
                return 0;
            }
            records = grown;
            capacity = new_capacity;
        }
        records[used].offset = pos;
        records[used].payload_offset = pos + 4;
        records[used].payload_size = (size_t)size - 4;
        used++;
        pos += size;
    }
    *out = records;
    *count = used;
    return 1;
}

int gp_landscape_table_load(const gp_rom *rom, gp_landscape_record **out,
                            size_t *count, gp_error *err) {
    const gp_asset_entry *entry;
    gp_span raw;
    gp_record_span *spans = NULL;
    size_t n = 0;
    size_t i;
    gp_landscape_record *records;

    if (out == NULL || count == NULL) {
        gp_error_set(err, "invalid landscape output arguments");
        return 0;
    }
    *out = NULL;
    *count = 0;
    entry = gp_asset_find_region(GP_ASSET_LANDSCAPE);
    if (entry == NULL) {
        gp_error_set(err, "landscape region is missing from the asset catalog");
        return 0;
    }
    if (!gp_asset_entry_span(rom, entry, &raw, err)) {
        return 0;
    }
    if (!gp_split_records(raw, &spans, &n, err)) {
        return 0;
    }
    records = (gp_landscape_record *)calloc(n != 0 ? n : 1, sizeof(gp_landscape_record));
    if (records == NULL) {
        free(spans);
        gp_error_set(err, "out of memory for %lu landscape records", (unsigned long)n);
        return 0;
    }
    for (i = 0; i < n; i++) {
        gp_landscape_record *rec = &records[i];
        gp_span payload;
        size_t j;
        size_t name_len = 0;

        rec->index = (uint32_t)i;
        rec->rom_offset = entry->start + (uint32_t)spans[i].offset;
        rec->size_word = (uint32_t)spans[i].payload_size + 4u;
        payload.data = raw.data + spans[i].payload_offset;
        payload.size = spans[i].payload_size;
        rec->script = payload;
        for (j = 0; j < 8 && j < payload.size && payload.data[j] != 0; j++) {
            rec->name[j] = (char)payload.data[j];
            name_len = j + 1;
        }
        rec->name[name_len] = '\0';
    }
    free(spans);
    *out = records;
    *count = n;
    return 1;
}

void gp_landscape_table_free(gp_landscape_record *records) {
    free(records);
}

int gp_demo_table_load(const gp_rom *rom, gp_demo_record **out, size_t *count,
                       gp_error *err) {
    const gp_asset_entry *entry;
    gp_span raw;
    gp_record_span *spans = NULL;
    size_t n = 0;
    size_t i;
    gp_demo_record *records;

    if (out == NULL || count == NULL) {
        gp_error_set(err, "invalid demo-record output arguments");
        return 0;
    }
    *out = NULL;
    *count = 0;
    entry = gp_asset_find_region(GP_ASSET_RECKEYS);
    if (entry == NULL) {
        gp_error_set(err, "demo-record region is missing from the asset catalog");
        return 0;
    }
    if (!gp_asset_entry_span(rom, entry, &raw, err)) {
        return 0;
    }
    if (!gp_split_records(raw, &spans, &n, err)) {
        return 0;
    }
    records = (gp_demo_record *)calloc(n != 0 ? n : 1, sizeof(gp_demo_record));
    if (records == NULL) {
        free(spans);
        gp_error_set(err, "out of memory for %lu demo records", (unsigned long)n);
        return 0;
    }
    for (i = 0; i < n; i++) {
        gp_demo_record *rec = &records[i];
        size_t payload_size = spans[i].payload_size;
        const uint8_t *payload = raw.data + spans[i].payload_offset;
        size_t w;

        if ((payload_size & 1u) != 0) {
            gp_error_set(err, "demo record %lu payload size %lu is not a multiple of 2",
                         (unsigned long)i, (unsigned long)payload_size);
            gp_demo_table_free(records, n);
            free(spans);
            return 0;
        }
        rec->index = (uint32_t)i;
        rec->rom_offset = entry->start + (uint32_t)spans[i].offset;
        rec->size_word = (uint32_t)payload_size + 4u;
        rec->word_count = payload_size / 2u;
        rec->words = (int16_t *)calloc(rec->word_count != 0 ? rec->word_count : 1,
                                       sizeof(int16_t));
        if (rec->words == NULL) {
            gp_error_set(err, "out of memory for demo record %lu", (unsigned long)i);
            gp_demo_table_free(records, n);
            free(spans);
            return 0;
        }
        for (w = 0; w < rec->word_count; w++) {
            rec->words[w] = gp_be16s(payload + w * 2);
        }
    }
    free(spans);
    *out = records;
    *count = n;
    return 1;
}

void gp_demo_table_free(gp_demo_record *records, size_t count) {
    size_t i;
    if (records == NULL) {
        return;
    }
    for (i = 0; i < count; i++) {
        free(records[i].words);
    }
    free(records);
}

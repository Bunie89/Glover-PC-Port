#ifndef PORT_LANDSCAPE_H
#define PORT_LANDSCAPE_H

#include "port_asset_catalog.h"
#include "port_rom.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One size-prefixed landscape (.lnd) record.  `script` is the payload
 * (without the 4-byte size word), starting with its 8-byte name field and
 * ending with LAND_OP_END. */
typedef struct gp_landscape_record {
    uint32_t index;
    uint32_t rom_offset;           /* offset of the 4-byte size word */
    uint32_t size_word;            /* size including the 4-byte prefix */
    char name[9];                  /* first NUL-terminated 8-byte field */
    gp_span script;                /* payload bytes, len = size_word - 4 */
} gp_landscape_record;

int gp_landscape_table_load(const gp_rom *rom, gp_landscape_record **out,
                            size_t *count, gp_error *err);
void gp_landscape_table_free(gp_landscape_record *records);

/* One recorded-pad record, native s16 pairs as input.c's gDemoCursor reads
 * them: words[2*i] is the frame, words[2*i+1] the button word. */
typedef struct gp_demo_record {
    uint32_t index;
    uint32_t rom_offset;
    uint32_t size_word;
    size_t word_count;             /* s16 words in the payload */
    int16_t *words;                /* native s16 copy of the payload */
} gp_demo_record;

int gp_demo_table_load(const gp_rom *rom, gp_demo_record **out, size_t *count,
                       gp_error *err);
void gp_demo_table_free(gp_demo_record *records, size_t count);

/* Split a sequence of big-endian u32 size-prefixed records from a span.
 * Shared by the landscape and demo-record readers; output offsets are
 * relative to the start of `span`. */
typedef struct gp_record_span {
    size_t offset;                 /* offset of the size word in span */
    size_t payload_offset;
    size_t payload_size;
} gp_record_span;

int gp_split_records(gp_span span, gp_record_span **out, size_t *count,
                     gp_error *err);

#ifdef __cplusplus
}
#endif

#endif /* PORT_LANDSCAPE_H */

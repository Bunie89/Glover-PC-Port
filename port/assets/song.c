#include "port_audio.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define GP_SONG_MAX_TRACKS 256

static int read_pointer_table(gp_span bytes, uint32_t table_offset, int32_t count,
                              const uint8_t ***out_table, gp_error *err) {
    const uint8_t **table;
    gp_reader r;
    int32_t i;

    *out_table = NULL;
    table = (const uint8_t **)calloc((size_t)count, sizeof(uint8_t *));
    if (table == NULL) {
        gp_error_set(err, "out of memory for song pointer table");
        return 0;
    }
    if (!gp_reader_at(bytes, table_offset, (size_t)count * 4, &r)) {
        free(table);
        gp_error_set(err, "song pointer table at 0x%X is outside the song",
                     table_offset);
        return 0;
    }
    for (i = 0; i < count; i++) {
        uint32_t off = gp_reader_u32(&r);
        if (off == 0) {
            table[i] = NULL;
        } else if ((size_t)off >= bytes.size) {
            free(table);
            gp_error_set(err, "song pointer entry %d points to 0x%X beyond size 0x%lX",
                         i, off, (unsigned long)bytes.size);
            return 0;
        } else {
            table[i] = bytes.data + off;
        }
    }
    *out_table = table;
    return 1;
}

int gp_song_parse(const gp_rom *rom, const gp_asset_entry *entry, gp_song *out,
                  gp_error *err) {
    gp_span bytes;
    gp_reader r;
    int32_t num_tracks;
    uint32_t tracks_off, vol_off, bend_off, env_off, drum_off;
    const uint8_t **tracks = NULL;
    const uint8_t **vol = NULL;
    const uint8_t **bend = NULL;
    size_t nonzero = 0;
    int32_t i;

    if (out == NULL) {
        gp_error_set(err, "invalid song output");
        return 0;
    }
    memset(out, 0, sizeof(*out));
    if (entry == NULL || entry->kind != GP_ASSET_SONG) {
        gp_error_set(err, "song parser needs a song catalog entry");
        return 0;
    }
    if (!gp_asset_entry_span(rom, entry, &bytes, err)) {
        return 0;
    }
    if (bytes.size < 24 || !gp_reader_at(bytes, 0, 24, &r)) {
        gp_error_set(err, "%s: song is shorter than its 24-byte header", entry->name);
        return 0;
    }
    num_tracks = gp_reader_s32(&r);
    tracks_off = gp_reader_u32(&r);
    vol_off = gp_reader_u32(&r);
    bend_off = gp_reader_u32(&r);
    env_off = gp_reader_u32(&r);
    drum_off = gp_reader_u32(&r);
    if (num_tracks <= 0 || num_tracks > GP_SONG_MAX_TRACKS) {
        gp_error_set(err, "%s: bad track count %d", entry->name, num_tracks);
        return 0;
    }
    if (tracks_off >= bytes.size || vol_off >= bytes.size ||
        bend_off >= bytes.size || env_off >= bytes.size ||
        (drum_off != 0 && drum_off >= bytes.size)) {
        gp_error_set(err, "%s: song header offset is outside the song (size 0x%lX)",
                     entry->name, (unsigned long)bytes.size);
        return 0;
    }
    if (!read_pointer_table(bytes, tracks_off, num_tracks, &tracks, err) ||
        !read_pointer_table(bytes, vol_off, num_tracks, &vol, err) ||
        !read_pointer_table(bytes, bend_off, num_tracks, &bend, err)) {
        free(tracks);
        free(vol);
        free(bend);
        return 0;
    }
    for (i = 0; i < num_tracks; i++) {
        if (tracks[i] != NULL) {
            nonzero++;
        }
    }
    out->id = entry->id;
    out->name = entry->name;
    out->asset = entry;
    out->bytes = bytes;
    out->num_tracks = num_tracks;
    out->tracks = tracks;
    out->vol_streams = vol;
    out->bend_streams = bend;
    out->envelopes = bytes.data + env_off;
    out->drum_maps = drum_off != 0 ? bytes.data + drum_off : NULL;
    out->nonzero_tracks = nonzero;
    return 1;
}

void gp_song_free(gp_song *song) {
    if (song == NULL) {
        return;
    }
    free(song->tracks);
    free(song->vol_streams);
    free(song->bend_streams);
    memset(song, 0, sizeof(*song));
}

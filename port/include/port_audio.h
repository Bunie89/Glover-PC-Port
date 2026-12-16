#ifndef PORT_AUDIO_H
#define PORT_AUDIO_H

#include "common.h"
#include "port_asset_catalog.h"
#include "port_rom.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- sample tables and wave banks (music_ptr/sfx_ptr + *_wbk) ------------ */

typedef struct gp_adpcm_loop {
    uint32_t start;
    uint32_t end;
    uint32_t count;
    int16_t state[16];
} gp_adpcm_loop;

typedef struct gp_adpcm_book {
    uint32_t order;
    uint32_t predictors;
    int16_t *coeffs;               /* [order * predictors * 8], native s16 */
    size_t coeff_count;
} gp_adpcm_book;

typedef struct gp_wave {
    uint32_t index;
    const uint8_t *sample;         /* points into the mapped wave bank (ROM) */
    uint32_t sample_bytes;         /* length from the wave record */
    uint32_t type;                 /* 0 = ADPCM, 1 = raw16 */
    int has_loop;
    gp_adpcm_loop loop;
    gp_adpcm_book book;
} gp_wave;

struct gp_arena;

typedef struct gp_audio_bank {
    char wave_bank_name[13];       /* from the ptr table's 12-byte name field */
    const gp_asset_entry *ptr_entry;
    const gp_asset_entry *wbk_entry;
    gp_span table;                 /* ROM view of the ptr table */
    gp_span wave_bank;             /* ROM view of the wave bank */
    gp_wave *waves;                /* owned array */
    size_t wave_count;
    struct gp_arena *arena;
} gp_audio_bank;

int gp_audio_bank_load(const gp_rom *rom, const gp_asset_entry *ptr_entry,
                       const gp_asset_entry *wbk_entry, gp_audio_bank *out,
                       gp_error *err);
void gp_audio_bank_free(gp_audio_bank *bank);

/* ---- songs (SeqSong files) ----------------------------------------------- */

typedef struct gp_song {
    int32_t id;                    /* catalog song id / game case label */
    const char *name;              /* catalog name */
    const gp_asset_entry *asset;
    gp_span bytes;                 /* song bytes in the mapped ROM */
    int32_t num_tracks;
    const uint8_t **tracks;        /* [num_tracks], NULL for offset 0 */
    const uint8_t **vol_streams;   /* [num_tracks], NULL for offset 0 */
    const uint8_t **bend_streams;  /* [num_tracks], NULL for offset 0 */
    const uint8_t *envelopes;      /* header +0x10, inside bytes */
    const uint8_t *drum_maps;      /* header +0x14, raw table (same base as
                                    * envelopes in this ROM); W6 converts on use */
    size_t nonzero_tracks;
} gp_song;

int gp_song_parse(const gp_rom *rom, const gp_asset_entry *entry, gp_song *out,
                  gp_error *err);
void gp_song_free(gp_song *song);

/* ---- host audio runtime and game-facing entry points ------------------- */

/* Called by audioInit()'s GLOVER_PORT seam: loads the music/sfx wave banks
 * and songs into native records, starts the host-compiled sequencer and
 * synthesizer, and prepares the C audio command mixer. */
int  portAudioRuntimeInit(void);
void portAudioRuntimeShutdown(void);

/* Opens/closes the SDL3 audio output device (windowed runs only; headless
 * runs still generate PCM and discard it).  Returns 1 on success. */
int  portAudioDeviceOpen(int enable);
void portAudioDeviceClose(void);
/* Live mute (Enhancements menu): pauses playback when muted and resumes
 * (opening the device if needed) when unmuted.  Generation continues. */
void portAudioSetMuted(int muted);
int  portAudioMuted(void);
/* Output volume applied to the samples sent to the playback device
 * (0..100; defaults to 100 and does not alter generated/mixed samples). */
void portAudioSetMasterVolume(int percent);
int  portAudioMasterVolume(void);

/* Advances the virtual field clock and generates one audio command frame
 * per third VI (3 fields = 50 ms at 60 Hz).  Call once per game frame. */
void portAudioAdvanceFields(int fields);
void portAudioTick(void);

/* Native replacement for sound.c's musicPlay() (song 0 stops music). */
void portAudioMusicPlay(u8 song);

int  portAudioReady(void);
unsigned long portAudioFramesGenerated(void);
unsigned long portAudioSamplesGenerated(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_AUDIO_H */

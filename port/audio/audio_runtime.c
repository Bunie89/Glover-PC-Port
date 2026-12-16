/*
 * Native host audio runtime for the Glover port.
 *
 * Replaces the N64 sample audio manager's threads, PI sample DMA and AI
 * hardware with:
 *   - native SeqBank / SeqSong / ALWaveTable records built once from the
 *     parsed ROM catalog (no in-place relocation, no ROM copy into gAudioHeap);
 *   - the host-compiled sequencer/synth/libaudio stack and the C DSP command
 *     mixer (port/audio/mixer.c), run synchronously on the game loop;
 *   - a deterministic 60 Hz field clock (one audio frame generated per three
 *     VIs, as the N64 scheduler's audio message does);
 *   - optional SDL3 playback through a single SDL_AudioStream (windowed runs);
 *     headless/trace runs still generate the same PCM and discard it.
 */
#include "common.h"
#include "types.h"
#include "PR/libaudio.h"
#include "PR/os_system.h"
#include "libaudio/synthInternals.h"
#include "audiomgr.h"
#include "sequencer.h"
#include "synth.h"
#include "port_assets.h"
#include "port_audio.h"
#include "port_game.h"
#include "port_mixer.h"
#include "port_seq_bridge.h"
#include "sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef GLOVER_PORT_HAVE_SDL3
#include <SDL3/SDL.h>
#endif

extern s32 osViClock;
extern u8 gAudioHeap[];
extern u8 *gSfxStreams[420];
extern s32 gSfxPrios[420];
extern s32 D_80000300;

ALGlobals gAudioGlobals;

typedef struct PortAudioBank {
    gp_audio_bank parser;
    ALWaveTable *waves;
    ALWaveTable **wavePtrs;
    ALADPCMloop *loops;
    ALADPCMBook **books;
    u8 *keys;
    f32 *tunes;
    size_t count;
    PortSeqBank seq;
    int loaded;
} PortAudioBank;

typedef struct PortSongEntry {
    int loaded;
    gp_song gp;
    PortSeqSong seq;
    s32 *drumOffsets;
} PortSongEntry;

#define PORT_AUDIO_MAX_SONG_ID 64

static PortAudioBank sMusicBank;
static PortAudioBank sSfxBank;
static PortSongEntry sSongs[PORT_AUDIO_MAX_SONG_ID];

static PortMixer *sMixer;
static Acmd *sCmdList;
static int sCmdCap;
static s16 *sOutBuf;
static s16 *sPlayBuf;
static s32 sOutputRate;
static s32 sFieldRate;
static u32 sAudioFrameSize;
static u32 sAudioMinFrameSize;
static u32 sAudioMaxFrameSize;
static s32 sExtraSamples;
static u64 sTickIndex;
static u64 sGeneratedSamples;
static u64 sFramesGenerated;
static int sFieldAccum;
static int sReady;
static int sMuted;
static int sMasterVolume = 100;

#ifdef GLOVER_PORT_HAVE_SDL3
static SDL_AudioStream *sStream;
static int sSdlAudioInit;
#endif

/* ---- native sample DMA callback --------------------------------------- */

static uintptr_t portAudioDma(uintptr_t addr, s32 len, void *state) {
    (void)len;
    (void)state;
    /* ALWaveTable.base already points at the mapped ROM wave bank (or, for
     * the reverb delay buffers, into a host allocation); the engine can read
     * it directly with no PI DMA copy cache. */
    return addr;
}

static ALDMAproc portAudioDmaNew(void *state) {
    (void)state;
    return portAudioDma;
}

/* ---- audio manager replacement ---------------------------------------- */

static s32 portAiSetFrequency(u32 frequency) {
    f32 f;
    u32 dacRate;
    f = (f32)osViClock / (f32)frequency + 0.5f;
    dacRate = (u32)f;
    if (dacRate < 132) return -1;
    return osViClock / (s32)dacRate;
}

void amCreateAudioMgr(void *sched, ALSynConfig *c, OSPri pri, AMConfig *amc,
                      s32 numBuffers, s32 bufferLength, s32 rate) {
    f32 fsize;
    (void)sched;
    (void)pri;
    (void)numBuffers;
    (void)bufferLength;

    c->dmaproc = portAudioDmaNew;
    c->outputRate = portAiSetFrequency(amc->outputRate);
    sOutputRate = c->outputRate;
    sFieldRate = rate;
    sExtraSamples = (amc->outputRate < 22050) ? 80 : 240;

    fsize = (f32)amc->framesPerField * (f32)c->outputRate / (f32)rate;
    sAudioFrameSize = (u32)(s32)fsize;
    if ((f32)sAudioFrameSize < fsize) sAudioFrameSize++;
    if (sAudioFrameSize & 0xF)
        sAudioFrameSize = (sAudioFrameSize & ~0xFu) + 0x10u;
    sAudioMinFrameSize = sAudioFrameSize - 0x10;
    sAudioMaxFrameSize = (u32)(sExtraSamples + (s32)sAudioFrameSize + 0x10);

    if (sCmdList == NULL) {
        sCmdCap = (int)amc->maxACMDSize;
        if (sCmdCap < 64) sCmdCap = 64;
        sCmdList = (Acmd *)calloc((size_t)sCmdCap, sizeof(Acmd));
    }
    if (sOutBuf == NULL) {
        sOutBuf = (s16 *)calloc((size_t)sAudioMaxFrameSize * 2u, sizeof(s16));
    }
    if (sPlayBuf == NULL) {
        sPlayBuf = (s16 *)calloc((size_t)sAudioMaxFrameSize * 2u, sizeof(s16));
    }
    synInit(&gAudioGlobals, c);
}

/* ---- bank / song bridge ----------------------------------------------- */

static void audioBankFree(PortAudioBank *bank) {
    size_t i;
    if (!bank->loaded) return;
    for (i = 0; i < bank->count; i++) {
        if (bank->books != NULL && bank->books[i] != NULL)
            free(bank->books[i]);
    }
    free(bank->books);
    free(bank->loops);
    free(bank->waves);
    free(bank->wavePtrs);
    free(bank->keys);
    free(bank->tunes);
    gp_audio_bank_free(&bank->parser);
    memset(bank, 0, sizeof(*bank));
}

static int audioBankBuild(const char *ptr_name, const char *wbk_name,
                          PortAudioBank *out) {
    const gp_rom *rom = portAssetsRom();
    const gp_asset_entry *ptr_e;
    const gp_asset_entry *wbk_e;
    gp_error err;
    size_t i;
    uint32_t t1, t2;

    if (rom == NULL) return 0;
    ptr_e = gp_asset_find_named(GP_ASSET_AUDIO_PTR, ptr_name);
    wbk_e = gp_asset_find_named(GP_ASSET_AUDIO_WBK, wbk_name);
    if (ptr_e == NULL || wbk_e == NULL) {
        fprintf(stderr, "glover_port: audio bank pair %s/%s missing\n",
                ptr_name, wbk_name);
        return 0;
    }
    memset(&err, 0, sizeof(err));
    memset(out, 0, sizeof(*out));
    if (!gp_audio_bank_load(rom, ptr_e, wbk_e, &out->parser, &err)) {
        fprintf(stderr, "glover_port: audio bank %s: %s\n", ptr_name,
                err.message);
        return 0;
    }
    out->loaded = 1;
    out->count = out->parser.wave_count;
    out->waves = (ALWaveTable *)calloc(out->count, sizeof(ALWaveTable));
    out->wavePtrs = (ALWaveTable **)calloc(out->count, sizeof(ALWaveTable *));
    out->loops = (ALADPCMloop *)calloc(out->count, sizeof(ALADPCMloop));
    out->books = (ALADPCMBook **)calloc(out->count, sizeof(ALADPCMBook *));
    out->keys = (u8 *)calloc(out->count, 1);
    out->tunes = (f32 *)calloc(out->count, sizeof(f32));
    if (out->waves == NULL || out->wavePtrs == NULL || out->loops == NULL ||
        out->books == NULL || out->keys == NULL || out->tunes == NULL) {
        audioBankFree(out);
        fprintf(stderr, "glover_port: out of memory building %s bank\n",
                ptr_name);
        return 0;
    }
    t1 = gp_be32(out->parser.table.data + 0x24);
    t2 = gp_be32(out->parser.table.data + 0x28);

    for (i = 0; i < out->count; i++) {
        gp_wave *w = &out->parser.waves[i];
        ALWaveTable *wt = &out->waves[i];
        wt->base = (u8 *)w->sample;
        wt->len = (s32)w->sample_bytes;
        wt->type = (u8)w->type;
        wt->flags = 1;
        if (w->has_loop) {
            out->loops[i].start = w->loop.start;
            out->loops[i].end = w->loop.end;
            out->loops[i].count = w->loop.count;
            memcpy(out->loops[i].state, w->loop.state,
                   sizeof(out->loops[i].state));
            if (w->type == AL_ADPCM_WAVE)
                wt->waveInfo.adpcmWave.loop = &out->loops[i];
            else
                wt->waveInfo.rawWave.loop = (ALRawLoop *)&out->loops[i];
        } else {
            if (w->type == AL_ADPCM_WAVE)
                wt->waveInfo.adpcmWave.loop = NULL;
            else
                wt->waveInfo.rawWave.loop = NULL;
        }
        if (w->type == AL_ADPCM_WAVE && w->book.coeffs != NULL) {
            size_t bytes = 8u + w->book.coeff_count * sizeof(s16);
            ALADPCMBook *bk = (ALADPCMBook *)calloc(1, bytes + 16u);
            if (bk != NULL) {
                bk->order = (s32)w->book.order;
                bk->npredictors = (s32)w->book.predictors;
                memcpy(bk->book, w->book.coeffs,
                       w->book.coeff_count * sizeof(s16));
                out->books[i] = bk;
            }
            wt->waveInfo.adpcmWave.book = bk;
        }
        out->wavePtrs[i] = wt;

        {
            u8 kv = 0, tv = 0;
            f32 f;
            if ((size_t)t1 + i < out->parser.table.size)
                kv = out->parser.table.data[t1 + i];
            if ((size_t)t2 + (size_t)i * 4u < out->parser.table.size)
                tv = out->parser.table.data[t2 + (size_t)i * 4u];
            out->keys[i] = kv;
            if (tv & 0x80) f = -(f32)(0x100 - tv);
            else f = (f32)tv;
            out->tunes[i] = f / 100.0f;
            {
                u8 k = (u8)(kv - 0x30);
                if (k & 0x80) f = -(f32)(0x100 - k);
                else f = (f32)k;
                out->tunes[i] += f;
            }
        }
    }

    out->seq.flags = 0x80000000u;
    out->seq.numWaves = (s32)out->count;
    out->seq.keys = out->keys;
    out->seq.tunes = out->tunes;
    out->seq.waves = out->wavePtrs;
    out->loaded = 1;
    return 1;
}

static void songEntryFree(PortSongEntry *e) {
    if (!e->loaded) return;
    gp_song_free(&e->gp);
    free(e->drumOffsets);
    memset(e, 0, sizeof(*e));
}

static PortSongEntry *audioGetSong(int song) {
    const gp_rom *rom = portAssetsRom();
    const gp_asset_entry *entry;
    PortSongEntry *e;
    gp_error err;
    size_t drum_off, avail;

    if (song <= 0 || song >= PORT_AUDIO_MAX_SONG_ID || rom == NULL)
        return NULL;
    e = &sSongs[song];
    if (e->loaded) return e;
    entry = gp_asset_find_song(song);
    if (entry == NULL) return NULL;
    memset(&err, 0, sizeof(err));
    if (!gp_song_parse(rom, entry, &e->gp, &err)) {
        fprintf(stderr, "glover_port: song %d: %s\n", song, err.message);
        return NULL;
    }
    e->drumOffsets = (s32 *)calloc(256, sizeof(s32));
    if (e->drumOffsets == NULL) {
        gp_song_free(&e->gp);
        return NULL;
    }
    if (e->gp.drum_maps != NULL && e->gp.drum_maps >= e->gp.bytes.data) {
        drum_off = (size_t)(e->gp.drum_maps - e->gp.bytes.data);
        avail = (e->gp.bytes.size > drum_off) ?
                    (e->gp.bytes.size - drum_off) / 4u : 0u;
        if (avail > 256u) avail = 256u;
        {
            size_t i;
            for (i = 0; i < avail; i++)
                e->drumOffsets[i] = gp_be32s(e->gp.drum_maps + i * 4u);
        }
    }
    e->seq.numTracks = e->gp.num_tracks;
    e->seq.tracks = (u8 **)e->gp.tracks;
    e->seq.volStreams = (u8 **)e->gp.vol_streams;
    e->seq.bendStreams = (u8 **)e->gp.bend_streams;
    e->seq.envelopes = (u8 *)e->gp.envelopes;
    e->seq.drumMaps = e->drumOffsets;
    e->seq.songBase = e->gp.bytes.data;
    e->loaded = 1;
    return e;
}

/* ---- public runtime --------------------------------------------------- */

int portAudioRuntimeInit(void) {
    typedef struct PortSndConfig {
        s32 flags;
        s32 numTracks;
        void *sched;
        s32 pri;
        u8 *heap;
        s32 heapLen;
        void *bank;
        u8 *bankBase;
        u8 **sounds;
        s32 *soundPrios;
        s32 numMesgs;
        s32 unk2C;
        s32 maxUpdates;
        u32 outputRate;
        u32 maxACMDSize;
        u32 framesPerField;
        s32 numDMABuffers;
        s32 dmaBufferLength;
    } PortSndConfig;
    PortSndConfig cfg;

    if (sReady) return 1;
    if (!portAssetsReady() || portAssetsRom() == NULL) {
        fprintf(stderr, "glover_port: audio: assets are not loaded\n");
        return 0;
    }
    if (!audioBankBuild("music_ptr", "music_wbk", &sMusicBank) ||
        !audioBankBuild("sfx_ptr", "sfx_wbk", &sSfxBank)) {
        audioBankFree(&sMusicBank);
        audioBankFree(&sSfxBank);
        return 0;
    }
    sMixer = portMixerCreate();
    if (sMixer == NULL) {
        audioBankFree(&sMusicBank);
        audioBankFree(&sSfxBank);
        return 0;
    }
    memset(&cfg, 0, sizeof(cfg));
    cfg.flags = 0;
    cfg.numTracks = 24;
    cfg.sched = NULL;
    cfg.pri = 0x8C;
    cfg.heap = gAudioHeap;
    cfg.heapLen = 300000;
    cfg.bank = &sSfxBank.seq;
    cfg.bankBase = NULL;
    cfg.sounds = gSfxStreams;
    cfg.soundPrios = gSfxPrios;
    cfg.numMesgs = 0;
    cfg.unk2C = 0;
    cfg.maxUpdates = 0x400;
    cfg.outputRate = 22050;
    cfg.maxACMDSize = 0x2000;
    cfg.framesPerField = 3;
    cfg.numDMABuffers = 40;
    cfg.dmaBufferLength = 0x600;
    sndInit((struct SndConfig *)&cfg);
    sndLoadBank((struct SeqBank *)&sMusicBank.seq, NULL);
    gMusicBank.bank = &sMusicBank.seq;
    gSfxBank = (u8 *)&sSfxBank.seq;
    sTickIndex = 0;
    sGeneratedSamples = 0;
    sFramesGenerated = 0;
    sFieldAccum = 0;
    sReady = 1;
    return 1;
}

void portAudioRuntimeShutdown(void) {
    int i;
    portAudioDeviceClose();
    if (sMixer != NULL) {
        portMixerDestroy(sMixer);
        sMixer = NULL;
    }
    free(sCmdList);
    sCmdList = NULL;
    sCmdCap = 0;
    free(sOutBuf);
    sOutBuf = NULL;
    free(sPlayBuf);
    sPlayBuf = NULL;
    for (i = 0; i < PORT_AUDIO_MAX_SONG_ID; i++) songEntryFree(&sSongs[i]);
    audioBankFree(&sMusicBank);
    audioBankFree(&sSfxBank);
    sReady = 0;
}

int portAudioDeviceOpen(int enable) {
#ifdef GLOVER_PORT_HAVE_SDL3
    SDL_AudioSpec spec;
    if (!enable) return 0;
    if (!sReady || sOutputRate <= 0) return 0;
    if (sStream != NULL) return 1;
    if (!sSdlAudioInit) {
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            fprintf(stderr, "glover_port: audio: SDL audio init failed: %s\n",
                    SDL_GetError());
            return 0;
        }
        sSdlAudioInit = 1;
    }
    SDL_zero(spec);
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = sOutputRate;
    sStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                        &spec, NULL, NULL);
    if (sStream == NULL) {
        fprintf(stderr, "glover_port: audio: no playback device: %s\n",
                SDL_GetError());
        return 0;
    }
    if (!SDL_ResumeAudioStreamDevice(sStream)) {
        fprintf(stderr, "glover_port: audio: cannot start device: %s\n",
                SDL_GetError());
        SDL_DestroyAudioStream(sStream);
        sStream = NULL;
        return 0;
    }
    return 1;
#else
    (void)enable;
    return 0;
#endif
}

void portAudioSetMuted(int muted) {
    sMuted = muted != 0;
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sStream != NULL) {
        if (sMuted) {
            SDL_PauseAudioStreamDevice(sStream);
        } else {
            SDL_ResumeAudioStreamDevice(sStream);
        }
    } else if (!sMuted && sReady) {
        portAudioDeviceOpen(1);
    }
#endif
}

int portAudioMuted(void) { return sMuted; }

void portAudioSetMasterVolume(int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    sMasterVolume = percent;
}

int portAudioMasterVolume(void) { return sMasterVolume; }

void portAudioDeviceClose(void) {
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sStream != NULL) {
        SDL_DestroyAudioStream(sStream);
        sStream = NULL;
    }
    if (sSdlAudioInit) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        sSdlAudioInit = 0;
    }
#endif
}

void portAudioMusicPlay(u8 song) {
    PortSongEntry *entry;
    s32 id;
    if (!sReady) {
        gMusicSong = (s32)song;
        return;
    }
    sndSetFxMix(gMusic.handle, 0);
    sndSetVolume(gMusic.handle, 0x50);
    if ((u8)gMusicSong == song) return;
    gMusicSong = (s32)song;
    sndStop(gMusic.handle, 1);
    gMusic.handle = 0;
    if (song == 0) return;
    entry = audioGetSong((int)song);
    if (entry == NULL) {
        fprintf(stderr, "glover_port: audio: song %u missing\n",
                (unsigned)song);
        return;
    }
    gMusic.data = (u8 *)&entry->seq;
    id = sndPlaySongBank((struct SeqBank *)&sMusicBank.seq,
                         (struct SeqSong *)&entry->seq);
    gMusic.handle = id;
    sndSetVolume(gMusic.handle, 0x50);
    if (song == 0x1A && D_80000300 == OS_TV_PAL) {
        sndSetTempo(gMusic.handle, 0x6A);
    }
}

void portAudioTick(void) {
    s64 target;
    s64 want;
    int frames;
    int cmdLen;
    if (!sReady || sMixer == NULL || sCmdList == NULL || sOutBuf == NULL)
        return;

    /* Keep the cumulative generated sample count locked to the virtual
     * output rate (22,047 Hz, 60 fields/s, one audio frame per three VIs =
     * 20 audio frames/s), rounded to the 16-sample granularity libaudio's
     * envelope/effect commands expect. */
    sTickIndex++;
    target = (s64)((sTickIndex * (u64)sOutputRate) / 20u);
    want = target - (s64)sGeneratedSamples;
    frames = (int)(((want + 8) / 16) * 16);
    if (frames < 16) frames = 16;
    if ((u32)frames > sAudioMaxFrameSize)
        frames = (int)sAudioMaxFrameSize & ~15;
    if (frames < 16) frames = 16;

    portMixerReset(sMixer);
    cmdLen = 0;
    alAudioFrame(sCmdList, &cmdLen, sOutBuf, frames);
    if (cmdLen > sCmdCap) cmdLen = sCmdCap;
    if (cmdLen > 0) {
        portMixerExecute(sMixer, sCmdList, cmdLen);
    } else {
        memset(sOutBuf, 0, (size_t)frames * 2u * sizeof(s16));
    }
    sGeneratedSamples += (u64)frames;
    sFramesGenerated++;
#ifdef GLOVER_PORT_HAVE_SDL3
    if (sStream != NULL) {
        int queued = SDL_GetAudioStreamQueued(sStream);
        int bytes = frames * 2 * (int)sizeof(s16);
        if (queued < 65536) {
            const s16 *out = sOutBuf;
            if (sMasterVolume != 100 && sPlayBuf != NULL) {
                int n = frames * 2;
                int k;
                for (k = 0; k < n; k++) {
                    sPlayBuf[k] = (s16)(((int)sOutBuf[k] * sMasterVolume) / 100);
                }
                out = sPlayBuf;
            }
            SDL_PutAudioStreamData(sStream, out, bytes);
        }
    }
#endif
}

void portAudioAdvanceFields(int fields) {
    if (!sReady) return;
    if (fields <= 0) return;
    sFieldAccum += fields;
    while (sFieldAccum >= 3) {
        sFieldAccum -= 3;
        portAudioTick();
    }
}

int portAudioReady(void) { return sReady; }
unsigned long portAudioFramesGenerated(void) {
    return (unsigned long)sFramesGenerated;
}
unsigned long portAudioSamplesGenerated(void) {
    return (unsigned long)sGeneratedSamples;
}

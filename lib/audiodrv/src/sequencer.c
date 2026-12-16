/*
 * sequencer.c: the sound player. It plays songs and sound effects from byte
 * streams on its own tracks, one synthesizer voice each, and is the
 * synthesizer's player: sndTick, once per field, runs the request ring and
 * steps every track.
 *
 * Main records: SeqTrack (a playing stream: its clock, note, envelope, side
 * streams for volume and bend, loop stack), SeqSong (a song file, relocated
 * in place the first time it plays), SeqBank (the instruments' wave tables,
 * keys and tunes).
 *
 * Entry points (lib/audiodrv/include/sequencer.h): sndInit; sndPlaySongBank and
 * sndStartSound start a song or a sound and return a handle, which sndStop,
 * sndSetVolume, sndSetPan, sndSetPitch, sndSetTempo and sndSetFxMix take.
 * Requests from other threads (sndPause, sndResume, sndPostFx) go through
 * the ring that sndTick drains. sndPlaySoundBank, sndStartSoundBank,
 * sndGetBank, sndPause and sndSetSongFx are not called by the game.
 *
 * A stream byte below 0x80 is a note (NOTE_REST a rest); 0x80 + n runs
 * gSndOps[n] (notes/subsystems/audio.md, "Event bytes").
 *
 * Built by IDO 7.1 -O2 -mips2 (notes/IDO_AUDIO.md). Matching notes:
 * notes/matching/sequencer.md.
 */
#include "common.h"
#include "libaudio/synthInternals.h"
#include "audiomgr.h"
#include "sequencer.h"
#include "synth.h"
#ifdef GLOVER_PORT
#include "port_audio.h"
#include "port_seq_bridge.h"
#endif

#define PI 3.1415926

#define TRUE 1
#define FALSE 0

/* SeqTrack.flags: held (sndPause; sndResume releases it). sndTick skips a
 * held track and sndStop ends it at once. */
#define TRACK_PAUSED 1
/* SeqTrack.fadeLeft when the track is not fading out. */
#define FADE_NONE (-1)
/* SeqTrack.duration of a note held until the track is stopped: sndTick does
 * not step the track and the envelope never reaches its release. */
#define DURATION_HOLD 0x7FFF
/* The note number of a rest. */
#define NOTE_REST 0x60
/* SeqTrack.envPhase; past ENV_RELEASE the envelope is done. */
#define ENV_ATTACK  1
#define ENV_DECAY   2
#define ENV_SUSTAIN 3
#define ENV_RELEASE 4
/* SeqBank.flags: relocated in place (sndBankInit). */
#define BANK_RELOCATED 0x80000000
/* A stream byte at or above this runs gSndOps[byte & 0x7F]. */
#define SND_OP_FIRST 0x80

/* SndMsg.type: the requests sndTick runs for other threads. */
#define SND_MSG_PAUSE  0
#define SND_MSG_RESUME 1
#define SND_MSG_FX     2

typedef struct SeqTrack {
    /* 0x000 */ u32 flags;
    /* 0x004 */ u8 *pc;
    /* 0x008 */ ALWaveTable *pendingWave;
    /* 0x00C */ u32 time;
    /* 0x010 */ s32 fadeLeft;
    /* 0x014 */ u32 volTime;
    /* 0x018 */ u32 bendTime;
    /* 0x01C */ s32 fadeLen;
    /* 0x020 */ f32 vibDepth;
    /* 0x024 */ f32 bendPitch;
    /* 0x028 */ f32 lastPitch;
    /* 0x02C */ f32 notePitch;
    /* 0x030 */ f32 detune;
    /* 0x034 */ u8 *bendStream;
    /* 0x038 */ u8 *volStream;
    /* 0x03C */ u32 nextTime;
    /* 0x040 */ u32 noteStart;
    /* 0x044 */ s32 handle;
    /* 0x048 */ s32 prio;
    /* 0x04C */ f32 portaFrom;
    /* 0x050 */ f32 portaPitch;
    /* 0x054 */ u32 releaseTime;
    /* 0x058 */ f32 envAttackSlope;
    /* 0x05C */ f32 envDecaySlope;
    /* 0x060 */ f32 envReleaseSlope;
    /* 0x064 */ s32 envRateScale;
    /* 0x068 */ f32 vibValue;
    /* 0x06C */ f32 bendScale;
    /* 0x070 */ f32 bend;
    /* 0x074 */ struct SeqSong *song;
    /* 0x078 */ struct SeqBank *bank;
    /* 0x07C */ u8 *streamStart;
    /* 0x080 */ u8 *drumMap;
    /* 0x084 */ u8 *bendStreamStart;
    /* 0x088 */ u8 *volStreamStart;
    /* 0x08C */ f32 fineTune;
    /* 0x090 */ u32 panSweepTime;
    /* 0x094 */ s16 tempoScale;
    /* 0x096 */ u16 duration;
    /* 0x098 */ u16 tempo;
    /* 0x09A */ s16 volScale;
    /* 0x09C */ u16 lastVol;
    /* 0x09E */ u16 volCount;
    /* 0x0A0 */ u16 bendCount;
    /* 0x0A2 */ u16 sound;
    /* 0x0A4 */ u16 baseTempo;
    /* 0x0A6 */ u16 noteAge;
    /* 0x0A8 */ u16 fixedDuration;
    /* 0x0AA */ u16 instrument;
    /* 0x0AC */ s16 panScale;
    /* 0x0AE */ u16 releaseAt;
    /* 0x0B0 */ u16 releaseBefore;
    /* 0x0B2 */ u8 vibDelay;
    /* 0x0B3 */ u8 explicitDuration;
    /* 0x0B4 */ u8 portaTime;
    /* 0x0B5 */ u8 transpose;
    /* 0x0B6 */ u8 transposeOff;
    /* 0x0B7 */ u8 velocity;
    /* 0x0B8 */ u8 chanVol;
    /* 0x0B9 */ u8 pan;
    /* 0x0BA */ u8 lastPan;
    /* 0x0BB */ u8 envStep;
    /* 0x0BC */ u8 envStartLevel;
    /* 0x0BD */ u8 envPeakLevel;
    /* 0x0BE */ u8 envSustainLevel;
    /* 0x0BF */ u8 envPhase;
    /* 0x0C0 */ u8 envLevel;
    /* 0x0C1 */ u8 envCounter;
    /* 0x0C2 */ u8 envAttackTime;
    /* 0x0C3 */ u8 envDecayTime;
    /* 0x0C4 */ u8 envReleaseTime;
    /* 0x0C5 */ u8 voiceOn;
    /* 0x0C6 */ u8 fxSend;
    /* 0x0C7 */ u8 fxMix;
    /* 0x0C8 */ u8 lastFxSend;
    /* 0x0C9 */ u8 envReleaseLevel;
    /* 0x0CA */ u8 trillOnTime;
    /* 0x0CB */ u8 trillOffTime;
    /* 0x0CC */ u8 trillCounter;
    /* 0x0CD */ s8 trillValue;
    /* 0x0CE */ u8 noteVelocity;
    /* 0x0CF */ u8 defaultVelocity;
    /* 0x0D0 */ u8 panSweep;
    /* 0x0D1 */ u8 vibPeriod;
    /* 0x0D2 */ u8 noEnvRestart;
    /* 0x0D3 */ u8 noVoiceRestart;
    /* 0x0D4 */ s8 trillInterval;
    /* 0x0D5 */ u8 panSweepFrac;
    /* 0x0D6 */ u8 panSweepDown;
    /* 0x0D7 */ u8 depth;
    /* 0x0D8 */ f32 vibRate;
    /* 0x0DC */ u8 *retPtr[4];
    /* 0x0EC */ u8 *retVolStream[4];
    /* 0x0FC */ u8 *retBendStream[4];
    /* 0x10C */ u16 retVolCount[4];
    /* 0x114 */ u16 retBendCount[4];
    /* 0x11C */ u8 retCount[4];
    /* 0x120 */ u8 retChanVol[4];
    /* 0x124 */ u8 retBend[4];
    /* 0x128 */ u8 pad128[0x134 - 0x128];
} SeqTrack;

typedef u8 *(*SeqHandler)(struct SeqTrack *t, u8 *p);

extern SeqHandler gSndOps[];

#ifdef GLOVER_PORT
typedef PortSeqSong SeqSong;
#else
typedef struct SeqSong {
    /* 0x00 */ s32 numTracks;
    /* 0x04 */ u8 **tracks;
    /* 0x08 */ u8 **volStreams;
    /* 0x0C */ u8 **bendStreams;
    /* 0x10 */ u8 *envelopes;
    /* 0x14 */ s32 *drumMaps;
} SeqSong;
#endif

typedef struct {
    /* 0x00 */ u8 type;
    /* 0x04 */ s32 arg;
} SndMsg;

#ifdef GLOVER_PORT
typedef PortSeqBank SeqBank;
#else
typedef struct SeqBank {
    /* 0x00 */ u8 pad00[0x10];
    /* 0x10 */ u32 flags;
    /* 0x14 */ u8 pad14[0x20 - 0x14];
    /* 0x20 */ s32 numWaves;
    /* 0x24 */ u8 *keys;
    /* 0x28 */ f32 *tunes;
    /* 0x2C */ ALWaveTable **waves;
} SeqBank;
#endif

typedef SeqSong SeqSongHdr;

ALPlayer gSndPlayer;
ALHeap gSndHeap;
s32 gSndNumTracks;
ALVoice *gSndVoices;
SeqTrack *gSndTracks;
u8 **gSndSounds;
s32 *gSndSoundPrios;
s32 gSndFieldRate;
s32 gSndFieldUs;
u16 gSndSoundVol;
u16 gSndMusicVol;
s32 gSndNextHandle;
u32 gSndRandState;
SeqBank *gSndBank;
SeqBank *gSndDefaultBank;
s32 gSndSongFx;
s32 gSndFx;
s32 gSndFlags;
s32 gSndMsgRead;
s32 gSndMsgWrite;
s32 gSndMsgCount;
SndMsg *gSndMsgs;

extern f32 sinf(f32);
f32 sndExp2(f32 x);

typedef struct SndConfig {
    /* 0x00 */ s32 flags;
    /* 0x04 */ s32 numTracks;
    /* 0x08 */ void *sched;
    /* 0x0C */ s32 pri;
    /* 0x10 */ u8 *heap;
    /* 0x14 */ s32 heapLen;
    /* 0x18 */ SeqBank *bank;
    /* 0x1C */ u8 *bankBase;
    /* 0x20 */ u8 **sounds;
    /* 0x24 */ s32 *soundPrios;
    /* 0x28 */ s32 numMesgs;
    /* 0x2C */ s32 unk2C;
    /* 0x30 */ s32 maxUpdates;
    /* 0x34 */ u32 outputRate;
    /* 0x38 */ u32 maxACMDSize;
    /* 0x3C */ u32 framesPerField;
    /* 0x40 */ s32 numDMABuffers;
    /* 0x44 */ s32 dmaBufferLength;
} SndConfig;

extern s32 osTvType;
void sndMemSet(u8 *dst, u8 value, s32 n);
void sndMsgInit(s32 n);
s32 sndTick(void *player);
void sndStepTrack(SeqTrack *t, s32 voice);
void sndStartVoice(SeqTrack *t, s32 voice);
void sndUpdateVolPan(SeqTrack *t, s32 voice);
void sndUpdatePitch(SeqTrack *t, s32 voice, f32 offset);
void sndEnvStart(SeqTrack *t);
void sndEnvUpdate(SeqTrack *t);
void sndPanSweepStart(SeqTrack *t);
void sndPanSweepUpdate(SeqTrack *t);
f32 sndTrill(SeqTrack *t);
f32 sndVibrato(SeqTrack *t);
void sndVolStreamStep(SeqTrack *t);
void sndBendStreamStep(SeqTrack *t);
void sndMsgProcess(void);
u8 *sndOpEnd(SeqTrack *t, u8 *p);


s32 sndRand(s32 n);
u8 *sndOpEnvelope(SeqTrack *t, u8 *p);
s32 sndPlaySong(SeqSongHdr *song);
s32 sndPlaySound(s32 id);
s32 sndPostFx(s32 fx);
void sndMsgHandle(SndMsg *msg);
s32 sndMsgPost(SndMsg *msg);
s32 sndTrackStartSound(SeqTrack *t, s32 id, s32 vol, s32 pan, s32 prio);
void sndTrackReset(SeqTrack *t);
void sndBankInit(SeqBank *bank, u8 *base);
void sndRelocate(void *table, u32 base, s32 n);
s32 sndAllocTrack(SeqSongHdr *song, s32 idx);
s32 sndResume(s32 id);
extern void osWritebackDCacheAll(void);
void sndSetFlags(s32 id, u32 clear, u32 set);
void sndMemCopy(void *src, void *dst, s32 n);

u8 *sndOpEnd(SeqTrack *t, u8 *p) {
    t->volStream = NULL;
    t->bendStream = NULL;
    t->song = NULL;
    t->sound = 0;
    t->handle = 0;
    t->pendingWave = 0;
    return NULL;
}

u8 *sndOpInstrument(SeqTrack *t, u8 *p) {
    u16 v = *p++;

    if (v & 0x80) {
        v = (v & 0x7F) << 8;
        v |= *p++;
    }
    t->instrument = v;
    return p;
}

u8 *sndOpPortamento(SeqTrack *t, u8 *p) {
    t->portaTime = *p++;
    if (t->portaTime) {
        t->portaPitch = t->notePitch;
    }
    return p;
}

u8 *sndOpPortamentoOff(SeqTrack *t, u8 *p) {
    t->portaTime = 0;
    return p;
}

u8 *sndOpEnvelope(SeqTrack *t, u8 *p) {
    u8 v;

    v = *p++;
    if (v == 0) {
        v = 1;
    }
    t->envStep = v;
    t->envRateScale = 0x400 / v;
    t->envStartLevel = *p++;
    v = *p++;
    t->envAttackTime = v;
    t->envPeakLevel = *p++;
    t->envAttackSlope = (1.0 / (f32)v) * (f32)(t->envPeakLevel - t->envStartLevel);
    v = *p++;
    t->envDecayTime = v;
    t->envSustainLevel = *p++;
    t->envDecaySlope = (1.0 / (f32)v) * (f32)(t->envSustainLevel - t->envPeakLevel);
    v = *p++;
    t->envReleaseTime = v;
    t->envReleaseSlope = 1.0 / (f32)v;
    return p;
}

u8 *sndOpTempo(SeqTrack *t, u8 *p) {
    s32 i;
    SeqTrack *tr;
    s32 scaled;
    s32 tempo;

    tempo = *p++ * 0x6000 / 120 / gSndFieldRate;
    scaled = (t->tempoScale * tempo) >> 7;
    if (t->sound) {
        t->tempo = tempo;
    } else {
        for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++, tr++) {
            if (tr->song == t->song) {
                tr->baseTempo = tempo;
                tr->tempo = scaled;
            }
        }
    }
    return p;
}

u8 *sndOpReleaseBefore(SeqTrack *t, u8 *p) {
    t->releaseBefore = *p++;
    t->releaseAt = 0;
    return p;
}

u8 *sndOpReleaseAt(SeqTrack *t, u8 *p) {
    s16 v;

    v = *p++ << 8;
    v |= *p++;
    t->releaseAt = v;
    t->releaseBefore = 0;
    return p;
}

u8 *sndOpVibrato(SeqTrack *t, u8 *p) {
    t->vibDelay = *p++;
    t->vibPeriod = *p++;
    t->vibDepth = (f32)*p++ / 50.0;
    t->vibRate = (2 * PI) / (f32)t->vibPeriod;
    return p;
}

u8 *sndOpVibratoNeg(SeqTrack *t, u8 *p) {
    t->vibDelay = *p++;
    t->vibPeriod = *p++;
    t->vibDepth = -(f32)*p++ / 50.0;
    t->vibRate = (2 * PI) / (f32)t->vibPeriod;
    return p;
}

u8 *sndOpVibratoOff(SeqTrack *t, u8 *p) {
    t->vibPeriod = 0;
    t->vibValue = 0.0f;
    return p;
}

u8 *sndOpFixedDuration(SeqTrack *t, u8 *p) {
    u8 v = *p++;

    if (v < 0x80) {
        t->fixedDuration = v;
    } else {
        t->fixedDuration = (v & 0x7F) << 8;
        t->fixedDuration += *p++;
    }
    return p;
}

u8 *sndOpExplicitDuration(SeqTrack *t, u8 *p) {
    t->explicitDuration = 1;
    return p;
}

u8 *sndOpTranspose(SeqTrack *t, u8 *p) {
    t->transpose = *p++;
    return p;
}

u8 *sndOpTransposeOff(SeqTrack *t, u8 *p) {
    t->transposeOff = 1;
    return p;
}

u8 *sndOpFineTune(SeqTrack *t, u8 *p) {
    s32 v = *p++;

    if (v & 0x80) {
        v |= ~0xFF;
    }
    t->detune -= t->fineTune;
    t->fineTune = (f32)v / 100.0;
    t->detune += t->fineTune;
    return p;
}

u8 *sndOpEnvelopeIndex(SeqTrack *t, u8 *p) {
    s32 n = *p++;

    if (n & 0x80) {
        n = (n & 0x7F) << 8;
        n |= *p++;
    }
    sndOpEnvelope(t, t->song->envelopes + n * 7);
    return p;
}

u8 *sndOpEnvRestartOff(SeqTrack *t, u8 *p) {
    t->noEnvRestart = 1;
    return p;
}

u8 *sndOpEnvRestartOn(SeqTrack *t, u8 *p) {
    t->noEnvRestart = 0;
    return p;
}

u8 *sndOpVoiceRestartOff(SeqTrack *t, u8 *p) {
    t->noVoiceRestart = 1;
    return p;
}

u8 *sndOpVoiceRestartOn(SeqTrack *t, u8 *p) {
    t->noVoiceRestart = 0;
    return p;
}

u8 *sndOpLoopStart(SeqTrack *t, u8 *p) {
    u8 d = t->depth;

    t->retCount[d] = *p++;
    t->retPtr[d] = p;
    t->retVolStream[d] = t->volStream;
    t->retBendStream[d] = t->bendStream;
    t->retChanVol[d] = t->chanVol;
    t->retBend[d] = t->bend;
    t->retVolCount[d] = t->volCount;
    t->retBendCount[d] = t->bendCount;
    t->depth++;
    return p;
}

u8 *sndOpLoopEnd(SeqTrack *t, u8 *p) {
    s32 d = t->depth - 1;

    if (t->retCount[d] != 0xFF) {
        if (--t->retCount[d] == 0) {
            t->depth = d;
            d = -1;
        }
    }
    if (d >= 0) {
        p = t->retPtr[d];
        t->volStream = t->retVolStream[d];
        t->bendStream = t->retBendStream[d];
        t->chanVol = t->retChanVol[d];
        t->bend = t->retBend[d];
        t->volCount = t->retVolCount[d];
        t->bendCount = t->retBendCount[d];
        t->bendPitch = t->bend * t->bendScale;
    }
    return p;
}

u8 *sndOpTrill(SeqTrack *t, u8 *p) {
    t->trillInterval = p[0];
    t->trillOnTime = p[1];
    t->trillOffTime = p[2];
    return p + 3;
}

u8 *sndOpTrillOff(SeqTrack *t, u8 *p) {
    t->trillOnTime = 0;
    return p;
}

u8 *sndOpVelocityOn(SeqTrack *t, u8 *p) {
    t->noteVelocity = 1;
    return p;
}

u8 *sndOpVelocityOff(SeqTrack *t, u8 *p) {
    t->noteVelocity = 0;
    return p;
}

u8 *sndOpVelocity(SeqTrack *t, u8 *p) {
    t->defaultVelocity = *p++;
    t->noteVelocity = 0;
    return p;
}

u8 *sndOpPan(SeqTrack *t, u8 *p) {
    t->pan = *p++ / 2;
    return p;
}

u8 *sndOpSkip2(SeqTrack *t, u8 *p) {
    return p + 2;
}

u8 *sndOpDrumMap(SeqTrack *t, u8 *p) {
    u8 *q;

#ifdef GLOVER_PORT
    q = (u8 *)t->song->songBase + t->song->drumMaps[*p++];
#else
    q = (u8 *)t->song + t->song->drumMaps[*p++];
#endif
    t->drumMap = q;
    return p;
}

u8 *sndOpDrumMapOff(SeqTrack *t, u8 *p) {
    t->drumMap = NULL;
    return p;
}

u8 *sndOpSkip1(SeqTrack *t, u8 *p) {
    return p + 1;
}

u8 *sndOpJump(SeqTrack *t, u8 *p) {
    s32 off;
    s32 v;

    off = *p++ << 8;
    off += *p++;
    v = *p++ << 8;
    v += *p++;
    t->volStream = t->volStreamStart + v;
    t->volCount = 1;
    v = *p++ << 8;
    v += *p;
    t->bendStream = t->bendStreamStart + v;
    t->bendCount = 1;
    return t->streamStart + off;
}

u8 *sndOpFxSend(SeqTrack *t, u8 *p) {
    t->fxSend = *p++;
    return p;
}

u8 *sndOpRandTranspose(SeqTrack *t, u8 *p) {
    t->transpose = sndRand(*p++);
    t->transpose += *p++;
    return p;
}

u8 *sndOpRandVolume(SeqTrack *t, u8 *p) {
    t->chanVol = sndRand(*p++);
    t->chanVol += *p++;
    return p;
}

u8 *sndOpRandPan(SeqTrack *t, u8 *p) {
    t->pan = sndRand(*p++);
    t->pan += *p++;
    return p;
}

u8 *sndOpVolume(SeqTrack *t, u8 *p) {
    t->chanVol = *p++;
    return p;
}

u8 *sndOpPlaySound(SeqTrack *t, u8 *p) {
    s32 i;
    SeqTrack *tr;
    s32 id;
    s32 n = *p++;

    if (n >= 0x80) {
        n = ((n & 0x7F) << 8) + *p++;
    }
    id = sndStartSound(n, t->volScale, t->panScale, 0, t->prio++);
    t->prio--;
    if (id == 0) {
        return p;
    }
    for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++, tr++) {
        if (id == tr->handle) {
            tr->handle = t->handle;
            tr->bank = t->bank;
        }
    }
    return p;
}

u8 *sndOpBendRange(SeqTrack *t, u8 *p) {
    t->bendScale = (f32)*p++ / 64.0;
    t->bendPitch = t->bend * t->bend;
    return p;
}

u8 *sndOpPanSweep(SeqTrack *t, u8 *p) {
    t->panSweep = *p++;
    return p;
}

u8 *sndOpFx(SeqTrack *t, u8 *p) {
    s32 n = *p++;

    if (gSndSongFx == 1) {
        fxSelect(n);
    }
    return p;
}

s32 sndInit(SndConfig *c) {
    ALVoiceConfig vc;
    ALSynConfig syn;
    AMConfig amc;
    s32 i;

    gSndFlags = c->flags;
    gSndNumTracks = c->numTracks;
    gSndSounds = c->sounds;
    gSndSoundPrios = c->soundPrios;
    if (osTvType == 0) {
        gSndFieldRate = 50;
    } else {
        gSndFieldRate = 60;
    }
    gSndFieldUs = 1000000 / gSndFieldRate;
    sndMemSet(c->heap, 0, c->heapLen);
    alHeapInit(&gSndHeap, c->heap, c->heapLen);
    gSndVoices = alHeapAlloc(&gSndHeap, 1, gSndNumTracks * sizeof(ALVoice));
    gSndTracks = alHeapAlloc(&gSndHeap, 1, gSndNumTracks * sizeof(SeqTrack));
    sndMsgInit(c->numMesgs);
    sndMemSet((u8 *)gSndVoices, 0, gSndNumTracks * sizeof(ALVoice));
    sndMemSet((u8 *)gSndTracks, 0, gSndNumTracks * sizeof(SeqTrack));
    if (c->bank != NULL) {
        sndBankInit(c->bank, c->bankBase);
        gSndDefaultBank = gSndBank = c->bank;
    } else {
        gSndDefaultBank = NULL;
    }
    syn.maxVVoices = gSndNumTracks;
    syn.maxPVoices = gSndNumTracks;
    syn.maxUpdates = c->maxUpdates;
    syn.dmaproc = NULL;
    syn.fxType = AL_FX_BIGROOM;
    syn.outputRate = 0;
    syn.heap = &gSndHeap;
    gSndFx = FX_BIGROOM;
    amc.outputRate = c->outputRate;
    amc.framesPerField = c->framesPerField;
    amc.maxACMDSize = c->maxACMDSize;
    amCreateAudioMgr(c->sched, &syn, c->pri, &amc, c->numDMABuffers, c->dmaBufferLength, gSndFieldRate);
    sndSetMasterVolume(SND_MASK_SOUNDS | SND_MASK_MUSIC, 0x7FFF);
    gSndNextHandle = 1;
    gSndRandState = 0x12345678;
    gSndPlayer.next = NULL;
    gSndPlayer.handler = (ALVoiceHandler)sndTick;
    gSndPlayer.clientData = &gSndPlayer;
    alSynAddPlayer(&gAudioGlobals.drvr, &gSndPlayer);
    for (i = 0; i < gSndNumTracks; i++) {
        gSndTracks[i].voiceOn = 0;
        sndTrackReset(&gSndTracks[i]);
        vc.unityPitch = 0;
        vc.priority = c->pri;
        vc.fxBus = 0;
        alSynAllocVoice(&gAudioGlobals.drvr, &gSndVoices[i], &vc);
    }
    return gSndHeap.cur - gSndHeap.base;
}

void sndSetMasterVolume(s32 mask, s32 vol) {
    if (mask & SND_MASK_SOUNDS) {
        gSndSoundVol = vol;
    }
    if (mask & SND_MASK_MUSIC) {
        gSndMusicVol = vol;
    }
}

s32 sndPlaySong(SeqSongHdr *song) {
    s32 n = song->numTracks;
    s32 id;
    s32 i;
    SeqTrack *tr;

#ifndef GLOVER_PORT
    if ((u32)song->tracks < 0x400) {
        sndRelocate(&song->tracks, (u32)song, 5);
        sndRelocate(song->tracks, (u32)song, n);
        sndRelocate(song->volStreams, (u32)song, n);
        sndRelocate(song->bendStreams, (u32)song, n);
    }
#endif
    id = gSndNextHandle++;
    for (i = 0; i < n; i++) {
        if (song->tracks[i] == NULL) {
            continue;
        }
        tr = &gSndTracks[sndAllocTrack(song, i)];
        sndTrackReset(tr);
        tr->flags |= TRACK_PAUSED;
        tr->song = song;
        tr->volStream = tr->volStreamStart = song->volStreams[i];
        tr->bendStream = tr->bendStreamStart = song->bendStreams[i];
        tr->pc = tr->streamStart = song->tracks[i];
        tr->handle = id;
    }
    sndResume(id);
    return id;
}

s32 sndPlaySound(s32 id) {
    SeqTrack *tr = gSndTracks;
    SeqTrack *lowest;
    s32 i = 0;
    s32 min;
    s32 prio = gSndSoundPrios[id];

    min = prio + 1;
    while (i < gSndNumTracks) {
        i++;
        if (tr->pc == 0) {
            return sndTrackStartSound(tr, id, 0x80, 0x80, prio);
        }
        if (tr->sound && tr->prio < min) {
            min = tr->prio;
            lowest = tr;
        }
        tr++;
    }
    if (min < prio) {
        return sndTrackStartSound(lowest, id, 0x80, 0x80, prio);
    }
    return 0;
}

s32 sndStartSound(s32 id, s32 vol, s32 pan, s32 any, s32 prio) {
    s32 i;
    SeqTrack *lowest;
    SeqTrack *tr;
    s32 min;

    if (prio == SND_PRIO_DEFAULT) {
        prio = gSndSoundPrios[id];
    }
    if (any) {
        tr = gSndTracks;
        i = 0;
        while (i < gSndNumTracks) {
            i++;
            if (id == tr->sound) {
                return sndTrackStartSound(tr, id, vol, pan, prio);
            }
            tr++;
        }
    }
    min = prio + 1;
    tr = gSndTracks;
    i = 0;
    while (i < gSndNumTracks) {
        i++;
        if (tr->pc == 0) {
            return sndTrackStartSound(tr, id, vol, pan, prio);
        }
        if (tr->sound && tr->prio < min) {
            min = tr->prio;
            lowest = tr;
        }
        tr++;
    }
    if (min < prio) {
        return sndTrackStartSound(lowest, id, vol, pan, prio);
    }
    return 0;
}

void sndStopAll(s32 mask, s32 time) {
    s32 i;
    SeqTrack *tr;
    s32 t = time ? time : 1;

    for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++, tr++) {
        if ((tr->sound && (mask & SND_MASK_SOUNDS)) || (!tr->sound && (mask & SND_MASK_MUSIC))) {
            if (tr->pc && tr->fadeLeft == FADE_NONE) {
                if (tr->flags & TRACK_PAUSED) {
                    tr->fadeLen = 1;
                    tr->fadeLeft = 0;
                    tr->flags &= ~TRACK_PAUSED;
                } else {
                    tr->fadeLen = t;
                    tr->fadeLeft = time;
                }
            }
        }
    }
}

#ifdef GLOVER_PORT
/* The game's blocking waits spin on sndCountPlaying while the N64 audio
 * thread retires the fading tracks.  The port generates audio on the main
 * thread, so run the audio frame(s) here until the tracks clear. */
static s32 sndCountPlayingTracks(s32 mask) {
    s32 i, n;
    SeqTrack *tr;

    i = 0; tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (tr->pc) {
            if ((tr->sound && (mask & SND_MASK_SOUNDS)) || (!tr->sound && (mask & SND_MASK_MUSIC))) {
                n++;
            }
        }
        tr++;
    }
    return n;
}
#endif

/* `i = 0; tr = gSndTracks;` on one line: owner ruling 2026-12-09
 * (notes/matching/sequencer.md). */
s32 sndCountPlaying(s32 mask) {
    s32 i, n;
    SeqTrack *tr;

    i = 0; tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (tr->pc) {
            if ((tr->sound && (mask & SND_MASK_SOUNDS)) || (!tr->sound && (mask & SND_MASK_MUSIC))) {
                n++;
            }
        }
        tr++;
    }
#ifdef GLOVER_PORT
    if (n != 0) {
        int guard;
        if (!portAudioReady()) {
            return 0;
        }
        for (guard = 0; guard < 64 && n != 0; guard++) {
            portAudioTick();
            n = sndCountPlayingTracks(mask);
        }
        /* Never leave a game-thread wait wedged if a track failed to fade. */
        if (n != 0) {
            n = 0;
        }
    }
#endif
    return n;
}

s32 sndStop(s32 id, s32 time) {
    SeqTrack *tr;
    s32 i;
    s32 n;
    s32 t;

    if (!id) {
        return 0;
    }
    t = time ? time : 1;
    i = 0;
    tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (id == tr->handle && tr->fadeLeft == FADE_NONE) {
            if (tr->flags & TRACK_PAUSED) {
                tr->fadeLen = 1;
                tr->fadeLeft = 0;
                tr->flags &= ~TRACK_PAUSED;
            } else {
                tr->fadeLen = t;
                tr->fadeLeft = time;
            }
            n++;
        }
        tr++;
    }
    return n;
}

s32 sndIsPlaying(s32 id) {
    s32 i = 0;
    SeqTrack *tr;
    s32 n;

    if (!id) {
        return 0;
    }
    tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (id == tr->handle) {
            n++;
        }
        tr++;
    }
    return n;
}

/* `i = 0; tr = gSndTracks;` on one line: owner ruling 2026-12-09
 * (notes/matching/sequencer.md). */
s32 sndSetVolume(s32 id, s32 value) {
    s32 i, n;
    SeqTrack *tr;

    if (!id) {
        return 0;
    }
    i = 0; tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (id == tr->handle) {
            tr->volScale = value;
            n++;
        }
        tr++;
    }
    return n;
}

/* `i = 0; tr = gSndTracks;` on one line: owner ruling 2026-12-09
 * (notes/matching/sequencer.md). */
s32 sndSetPan(s32 id, s32 value) {
    s32 i, n;
    SeqTrack *tr;

    if (!id) {
        return 0;
    }
    i = 0; tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (id == tr->handle) {
            tr->panScale = value;
            tr->lastPan = 0xFF;
            n++;
        }
        tr++;
    }
    return n;
}

s32 sndSetPitch(s32 id, f32 value) {
    SeqTrack *tr;
    s32 i = 0;
    s32 n;

    if (!id) {
        return 0;
    }
    tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (id == tr->handle) {
            tr->detune = tr->fineTune + value;
            n++;
        }
        tr++;
    }
    return n;
}

s32 sndSetTempo(s32 id, s32 value) {
    SeqTrack *tr;
    s32 i = 0;
    s32 n;

    if (!id) {
        return 0;
    }
    if (value <= 0) {
        value = 1;
    } else if (value > 0x100) {
        value = 0x100;
    }
    tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (id == tr->handle) {
            tr->tempoScale = value;
            tr->tempo = (tr->baseTempo * value) >> 7;
            n++;
        }
        tr++;
    }
    return n;
}

s32 sndSetFxMix(s32 id, s32 value) {
    SeqTrack *tr;
    s32 i = 0;
    s32 n;

    if (!id) {
        return 0;
    }
    if (value < 0) {
        value = 0;
    } else if (value > 0x7F) {
        value = 0x7F;
    }
    tr = gSndTracks;
    n = 0;
    while (i < gSndNumTracks) {
        i++;
        if (id == tr->handle) {
            tr->fxMix = value;
            tr->lastFxSend = 0xFF;
            n++;
        }
        tr++;
    }
    return n;
}

void sndLoadBank(SeqBank *bank, u8 *table) {
    sndBankInit(bank, table);
}

s32 sndPlaySongBank(SeqBank *bank, SeqSongHdr *song) {
    s32 id;

    if (bank && (bank->flags & BANK_RELOCATED)) {
        gSndBank = bank;
    }
    id = sndPlaySong(song);
    gSndBank = gSndDefaultBank;
    return id;
}

s32 sndPlaySoundBank(SeqBank *bank, s32 sound) {
    s32 id;

    if (bank && (bank->flags & BANK_RELOCATED)) {
        gSndBank = bank;
    }
    id = sndPlaySound(sound);
    gSndBank = gSndDefaultBank;
    return id;
}

s32 sndStartSoundBank(SeqBank *bank, s32 sound, s32 vol, s32 pan, s32 any, s32 prio) {
    s32 id;

    if (bank && (bank->flags & BANK_RELOCATED)) {
        gSndBank = bank;
    }
    id = sndStartSound(sound, vol, pan, any, prio);
    gSndBank = gSndDefaultBank;
    return id;
}

struct SeqBank *sndGetBank(s32 id) {
    SeqTrack *tr;
    s32 i;

    if (!id) {
        return 0;
    }
    tr = gSndTracks;
    i = 0;
    while (i < gSndNumTracks) {
        i++;
        if (id == tr->handle) {
            return tr->bank;
        }
        tr++;
    }
    return 0;
}

s32 sndPause(s32 id) {
    SndMsg msg;

    msg.type = SND_MSG_PAUSE;
    msg.arg = id;
    return sndMsgPost(&msg);
}

s32 sndResume(s32 id) {
    SndMsg msg;

    msg.type = SND_MSG_RESUME;
    msg.arg = id;
    return sndMsgPost(&msg);
}

s32 sndPostFx(s32 fx) {
    SndMsg msg;

    msg.type = SND_MSG_FX;
    msg.arg = fx;
    gSndFx = fx;
    return sndMsgPost(&msg);
}

s32 sndSetSongFx(s32 on) {
    s32 ok = TRUE;

    if (!on) {
        ok = sndPostFx(gSndFx);
    }
    if (ok) {
        gSndSongFx = on;
    }
    return ok;
}

void sndMsgInit(s32 n) {
    if (n < 0x40) {
        n = 0x40;
    } else if (n > 0x400) {
        n = 0x400;
    }
    gSndMsgs = alHeapAlloc(&gSndHeap, 1, n * sizeof(SndMsg));
    gSndMsgCount = n;
    gSndMsgRead = gSndMsgWrite = 0;
}

void sndMsgProcess(void) {
    if (gSndMsgRead != gSndMsgWrite) {
        while (gSndMsgRead != gSndMsgWrite) {
            sndMsgHandle(&gSndMsgs[gSndMsgRead]);
            if (++gSndMsgRead == gSndMsgCount) {
                gSndMsgRead = 0;
            }
        }
    }
}

void sndMsgHandle(SndMsg *msg) {
    switch (msg->type) {
        case SND_MSG_PAUSE:
            sndSetFlags(msg->arg, ~TRACK_PAUSED, TRACK_PAUSED);
            break;
        case SND_MSG_RESUME:
            sndSetFlags(msg->arg, ~TRACK_PAUSED, 0);
            break;
        case SND_MSG_FX:
            fxSelect(msg->arg);
            break;
    }
}

s32 sndMsgPost(SndMsg *msg) {
    s32 next = (gSndMsgWrite + 1) % gSndMsgCount;

    if (next == gSndMsgRead) {
        return FALSE;
    }
    sndMemCopy(msg, &gSndMsgs[gSndMsgWrite], sizeof(SndMsg));
    gSndMsgWrite = next;
    return TRUE;
}

s32 sndTick(void *player) {
    s32 i;
    SeqTrack *tr;
    f32 pitch;

    sndMsgProcess();
    for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++, tr++) {
        if (tr->pc == NULL || (tr->flags & TRACK_PAUSED)) {
            continue;
        }
        if (tr->pendingWave) {
            sndStartVoice(tr, i);
        }
        tr->time += tr->tempo;
        if (tr->duration != DURATION_HOLD) {
            while (tr->nextTime < tr->time && tr->pc) {
                sndStepTrack(tr, i);
            }
            if (!tr->pc) {
                continue;
            }
        }
        if (tr->volStream && tr->volTime < tr->time) {
            sndVolStreamStep(tr);
        }
        if (tr->bendStream && tr->bendTime < tr->time) {
            sndBendStreamStep(tr);
        }
        if (tr->fadeLeft != FADE_NONE && --tr->fadeLeft == FADE_NONE) {
            tr->pc = sndOpEnd(tr, NULL);
            if (tr->voiceOn) {
                tr->voiceOn = 0;
                alSynStopVoice(&gAudioGlobals.drvr, &gSndVoices[i]);
            }
        }
        if (tr->voiceOn) {
            if (tr->envPhase) {
                sndEnvUpdate(tr);
            }
            if (tr->panSweep && tr->panSweepTime < tr->time) {
                sndPanSweepUpdate(tr);
            }
            pitch = tr->detune;
            if (tr->vibPeriod) {
                pitch += sndVibrato(tr);
            }
            if (tr->trillOnTime) {
                pitch += sndTrill(tr);
            }
            if (tr->pendingWave == 0) {
                sndUpdatePitch(tr, i, pitch);
                sndUpdateVolPan(tr, i);
            }
        }
        tr->noteAge = (tr->time - tr->noteStart) >> 8;
    }
    return gSndFieldUs;
}

void sndStepTrack(SeqTrack *t, s32 voice) {
    u8 *p = t->pc;
    u8 cmd;
    s32 note;
    u16 sound;
    SeqBank *bank;
    u32 start;
    ALWaveTable *wave;
    u8 mix;

    if (p != NULL) {
        cmd = *p;
        while (cmd >= SND_OP_FIRST) {
            p = gSndOps[cmd & 0x7F](t, p + 1);
            if (p == NULL) {
                break;
            }
            cmd = *p;
        }
    }
    t->pc = p;
    if (p != NULL) {
        t->portaFrom = t->portaPitch;
        note = *t->pc++;
        if (t->noteVelocity) {
            t->velocity = *t->pc++;
        } else {
            t->velocity = t->defaultVelocity;
        }
        if (t->fixedDuration) {
            if (!t->explicitDuration) {
                t->duration = t->fixedDuration;
            } else {
                t->explicitDuration = 0;
                cmd = *t->pc++;
                if (cmd < 0x80) {
                    t->duration = cmd;
                } else {
                    t->duration = ((cmd & 0x7F) << 8) + *t->pc++;
                }
            }
        } else {
            cmd = *t->pc++;
            if (cmd < 0x80) {
                t->duration = cmd;
            } else {
                t->duration = ((cmd & 0x7F) << 8) + *t->pc++;
            }
        }
        start = t->nextTime;
        t->nextTime += t->duration << 8;
        t->noteAge = 0;
        t->trillValue = 0;
        t->noteStart = start;
        t->trillCounter = t->trillOffTime;
        if (note != NOTE_REST) {
            bank = t->bank;
            if (t->drumMap != NULL) {
                t->instrument = t->drumMap[note * 4];
                t->pan = t->drumMap[note * 4 + 2] / 2;
                sndOpEnvelope(t, t->song->envelopes + t->drumMap[note * 4 + 1] * 7);
                note = t->drumMap[note * 4 + 3];
            }
            if (!t->noEnvRestart) {
                sndEnvStart(t);
            }
            if (t->panSweep) {
                sndPanSweepStart(t);
            }
            sound = t->instrument;
            if (!t->noVoiceRestart) {
                wave = bank->waves[sound];
                t->pendingWave = wave;
                if (t->voiceOn && t->lastVol) {
                    t->lastVol = 0;
                    alSynSetVol(&gAudioGlobals.drvr, &gSndVoices[voice], 0, gSndFieldUs);
                } else {
                    sndStartVoice(t, voice);
                }
            }
            /* The transpose's sign is tested as a float, as the ROM does
             * (owner ruling 2026-12-09; notes/matching/sequencer.md). */
            t->notePitch = bank->tunes[sound] + (f32)note;
            cmd = t->transpose * (1 - t->transposeOff);
            t->notePitch += (cmd & 0x80) != 0.0f ? -(0x100 - cmd) : cmd;
            if (t->fxSend != t->lastFxSend) {
                t->lastFxSend = t->fxSend;
                mix = t->fxMix;
                mix += ((0x80 - mix) * t->fxSend) >> 7;
                alSynSetFXMix(&gAudioGlobals.drvr, &gSndVoices[voice], mix);
            }
        } else if (t->envPhase < ENV_RELEASE) {
            t->envPhase = ENV_RELEASE;
            t->releaseTime = t->time;
            t->envCounter = 1;
            t->envReleaseLevel = t->envLevel;
        }
    } else if (t->voiceOn) {
        t->voiceOn = 0;
        alSynSetVol(&gAudioGlobals.drvr, &gSndVoices[voice], 0, gSndFieldUs);
        alSynStopVoice(&gAudioGlobals.drvr, &gSndVoices[voice]);
    }
}

void sndStartVoice(SeqTrack *t, s32 voice) {
    if (t->voiceOn) {
        alSynStopVoice(&gAudioGlobals.drvr, &gSndVoices[voice]);
    }
    t->voiceOn = 1;
    alSynStartVoice(&gAudioGlobals.drvr, &gSndVoices[voice], t->pendingWave);
    t->pendingWave = 0;
}

void sndUpdateVolPan(SeqTrack *t, s32 voice) {
    u32 v;

    v = t->chanVol * t->envLevel * t->velocity * t->volScale;
    v >>= 13;
    if (v >= 0x8000) {
        v = 0x7FFF;
    }
    if (t->sound == 0) {
        v *= gSndMusicVol;
    } else {
        v *= gSndSoundVol;
    }
    v >>= 15;
    if (t->fadeLeft != FADE_NONE) {
        v = (t->fadeLeft * v) / t->fadeLen;
    }
    if (v != t->lastVol) {
        t->lastVol = v;
        alSynSetVol(&gAudioGlobals.drvr, &gSndVoices[voice], v, gSndFieldUs);
    }
    if (t->pan != t->lastPan) {
        v = ((t->pan * t->panScale) >> 7) & 0x7F;
        t->lastPan = v;
        alSynSetPan(&gAudioGlobals.drvr, &gSndVoices[voice], t->lastPan);
    }
}

void sndUpdatePitch(SeqTrack *t, s32 voice, f32 offset) {
    f32 pitch = t->notePitch;
    f32 delta;

    if (t->portaTime != 0) {
        if (t->portaTime >= t->noteAge) {
            delta = (pitch - t->portaFrom) / t->portaTime;
            delta *= t->noteAge;
            pitch = t->portaFrom + delta;
        }
        t->portaPitch = pitch;
    }
    pitch += offset + t->bendPitch;
    if (pitch != t->lastPitch) {
        t->lastPitch = pitch;
        pitch = sndExp2(pitch * (1.0 / 12));
        if (pitch > 2.0) {
            pitch = 2.0f;
            t->velocity = 0;
        }
        alSynSetPitch(&gAudioGlobals.drvr, &gSndVoices[voice], pitch);
    }
}

void sndEnvStart(SeqTrack *t) {
    if (t->duration != DURATION_HOLD) {
        if (t->releaseAt) {
            t->releaseTime = t->noteStart + (t->releaseAt << 8);
        } else {
            t->releaseTime = t->nextTime - (t->releaseBefore << 8);
        }
    } else {
        t->releaseTime = 0x7FFFFFFF;
    }
    t->envLevel = t->envStartLevel;
    t->envCounter = t->envStep;
    t->envPhase = ENV_ATTACK;
}

void sndEnvUpdate(SeqTrack *t) {
    s32 v;

    if (t->time >= t->releaseTime && t->envPhase < ENV_RELEASE) {
        t->envPhase = ENV_RELEASE;
        t->envCounter = 1;
        t->envReleaseLevel = t->envLevel;
    }
    if (--t->envCounter == 0) {
        t->envCounter = t->envStep;
        switch (t->envPhase) {
            case ENV_ATTACK:
                v = (((t->time - t->noteStart) >> 8) * t->envRateScale) >> 10;
                if (v < t->envAttackTime) {
                    t->envLevel = t->envStartLevel + (s32)(t->envAttackSlope * v);
                    return;
                }
                t->envPhase++;
                t->envLevel = t->envPeakLevel;
                return;
            case ENV_DECAY:
                v = ((((t->time - t->noteStart) >> 8) - t->envAttackTime) * t->envRateScale) >> 10;
                if (v < t->envDecayTime) {
                    t->envLevel = t->envPeakLevel + (s32)(t->envDecaySlope * v);
                    return;
                }
                t->envPhase++;
                t->envLevel = t->envSustainLevel;
                return;
            case ENV_SUSTAIN:
                return;
            case ENV_RELEASE:
                v = (((t->time - t->releaseTime) >> 8) * t->envRateScale) >> 10;
                if (v < t->envReleaseTime) {
                    t->envLevel = t->envReleaseLevel - (s32)(t->envReleaseSlope * v * t->envReleaseLevel);
                    return;
                }
                t->envPhase++;
                t->envLevel = 0;
                return;
        }
    }
}

void sndPanSweepStart(SeqTrack *t) {
    t->panSweepTime = t->noteStart;
    t->panSweepFrac = 0;
    t->panSweepDown = t->pan & 0x40;
}

void sndPanSweepUpdate(SeqTrack *t) {
    u32 v;

    do {
        t->panSweepTime += 0x100;
        v = t->panSweepFrac + t->panSweep;
        if (v < 0x40) {
            t->panSweepFrac = v;
        } else {
            t->panSweepFrac = v & 0x3F;
            v >>= 6;
            if (!t->panSweepDown) {
                t->pan += v;
                if (t->pan >= 0x80) {
                    t->pan = 0x7F;
                    t->panSweepDown = 1;
                }
            } else {
                t->pan -= v;
                if (t->pan >= 0x80 || t->pan == 0) {
                    t->pan = 0;
                    t->panSweepDown = 0;
                }
            }
        }
    } while (t->panSweepTime < t->time);
}

f32 sndTrill(SeqTrack *t) {
    if (--t->trillCounter == 0) {
        if (t->trillValue == 0) {
            t->trillValue = t->trillInterval;
            t->trillCounter = t->trillOnTime;
        } else {
            t->trillValue = 0;
            t->trillCounter = t->trillOffTime;
        }
    }
    return t->trillValue;
}

f32 sndVibrato(SeqTrack *t) {
    s32 n = t->noteAge - t->vibDelay;
    f32 v;

    if (n > 0) {
        v = sinf(n * t->vibRate) * t->vibDepth;
        t->vibValue = v;
    } else {
        t->vibValue = 0.0f;
    }
    return t->vibValue;
}

void sndVolStreamStep(SeqTrack *t) {
    u8 v;

    do {
        t->volTime += 0x100;
        if (--t->volCount == 0) {
            v = *t->volStream++;
            if (v >= 0x80) {
                t->chanVol = v & 0x7F;
                v = *t->volStream++;
                if (v >= 0x80) {
                    t->volCount = (v & 0x7F) << 8;
                    t->volCount += *t->volStream++ + 2;
                } else {
                    t->volCount = v + 2;
                }
            } else {
                t->chanVol = v;
                t->volCount = 1;
            }
        }
    } while (t->volTime < t->time);
}

void sndBendStreamStep(SeqTrack *t) {
    u8 v;

    do {
        t->bendTime += 0x100;
        if (--t->bendCount == 0) {
            v = *t->bendStream++;
            if (v >= 0x80) {
                t->bend = (f32)(v & 0x7F) - 64.0;
                t->bendPitch = t->bend * t->bendScale;
                v = *t->bendStream++;
                if (v >= 0x80) {
                    t->bendCount = (v & 0x7F) << 8;
                    t->bendCount += *t->bendStream++ + 2;
                } else {
                    t->bendCount = v + 2;
                }
            } else {
                t->bend = (f32)v - 64.0;
                t->bendCount = 1;
                t->bendPitch = t->bend * t->bendScale;
            }
        }
    } while (t->bendTime < t->time);
}

f32 sndExp2(f32 x) {
    f32 x2;
    f32 x4;

    if (x == 0.0f) {
        return 1.0f;
    }
    if (x > 0.0f) {
        x2 = x * x;
        x4 = x2 * x2;
        return 1.0 + x * 0.693147180559945 + x2 * 0.240226506959101 + x2 * x * 0.0555041086648216 +
               x4 * 0.00961812910762848 + x4 * x * 0.00133335581464284 + x4 * x2 * 0.000154035303933816;
    }
    x = -x;
    x2 = x * x;
    x4 = x2 * x2;
    return 1.0 / (1.0 + x * 0.693147180559945 + x2 * 0.240226506959101 + x2 * x * 0.0555041086648216 +
                  x4 * 0.00961812910762848 + x4 * x * 0.00133335581464284 + x4 * x2 * 0.000154035303933816);
}

void sndBankInit(SeqBank *bank, u8 *base) {
#ifdef GLOVER_PORT
    /* The port audio bridge builds native wave tables, loops, books, keys
     * and tunes already; nothing in the bank needs in-place relocation. */
    (void)bank;
    (void)base;
    return;
#else
    s32 i;
    u8 v;
    f32 f;
    /* Read only for the loop bound (notes/matching/sequencer.md). */
    SeqBank *b = bank;
    f32 *tune;
    u32 addr;

    if (bank->flags & BANK_RELOCATED) {
        return;
    }
    bank->flags |= BANK_RELOCATED;
    sndRelocate(&bank->keys, (u32)bank, 3);
    sndRelocate(bank->waves, (u32)bank, bank->numWaves);
    for (i = 0; i < b->numWaves; i++) {
        tune = &bank->tunes[i];
        v = *(u8 *)tune;
        /* A signed byte, converted as an int. */
        if (v & 0x80) {
            f = -(0x100 - v);
        } else {
            f = (s32)v;
        }
        *tune = f / 100.0;
        v = bank->keys[i] - 0x30;
        if (v & 0x80) {
            f = -(0x100 - v);
        } else {
            f = (s32)v;
        }
        *tune += f;
        if (!bank->waves[i]->flags) {
            addr = (u32)bank->waves[i]->base;
            if ((addr & 0xFF000000) != 0xFF000000) {
                addr += (u32)base;
                bank->waves[i]->base = (u8 *)addr;
            }
            bank->waves[i]->flags = 1;
            if (bank->waves[i]->waveInfo.adpcmWave.loop) {
                bank->waves[i]->waveInfo.adpcmWave.loop = (ALADPCMloop *)((u32)bank->waves[i]->waveInfo.adpcmWave.loop + (u32)bank);
            }
            if (bank->waves[i]->type == AL_ADPCM_WAVE) {
                bank->waves[i]->waveInfo.adpcmWave.book = (ALADPCMBook *)((u32)bank->waves[i]->waveInfo.adpcmWave.book + (u32)bank);
            }
        }
    }
    osWritebackDCacheAll();
#endif
}

s32 sndRand(s32 n) {
    s32 i;
    u32 bits;
    f32 r;

    for (i = 0; i < 8; i++) {
        bits = gSndRandState & 0x48000000;
        gSndRandState <<= 1;
        if (bits == 0x48000000 || bits == 0x08000000) {
            gSndRandState |= 1;
        }
    }
    r = (s32)gSndRandState / 65536.0f;
    r /= 65536.0f;
    return n * r;
}

void sndTrackReset(SeqTrack *t) {
    s32 i;
    u8 voiceOn;
    u8 *p;
    u16 tempo;

    t->pc = NULL;
    voiceOn = t->voiceOn;
    p = (u8 *)t;
    for (i = 0; i < sizeof(SeqTrack); i++) {
        *p++ = 0;
    }
    t->lastVol = 0xFFFF;
    t->lastFxSend = 0xFF;
    t->lastPan = 0xFF;
    t->lastPitch = 99.9f;
    tempo = 0x6000 / gSndFieldRate;
    t->baseTempo = tempo;
    t->tempo = tempo;
    t->duration = 1;
    t->noteVelocity = 0;
    t->defaultVelocity = 0x7F;
    t->chanVol = 0x7F;
    t->pan = 0x40;
    t->volCount = 1;
    t->bendCount = 1;
    t->fadeLeft = FADE_NONE;
    t->volScale = 0x80;
    t->panScale = 0x80;
    t->tempoScale = 0x80;
    t->envStep = 1;
    t->envAttackTime = 1;
    t->envPeakLevel = 0x7F;
    t->envDecayTime = 0xFF;
    t->bendScale = 1.0f / 32;
    t->envAttackSlope = 1.0f;
    t->envDecaySlope = 1.0f / 255;
    t->envSustainLevel = 0x7F;
    t->envReleaseTime = 15;
    t->envReleaseSlope = 1.0f / 15;
    t->bank = gSndBank;
    t->voiceOn = voiceOn;
    t->vibPeriod = 0;
}

s32 sndAllocTrack(SeqSongHdr *song, s32 idx) {
    s32 i;
    SeqTrack *tr;
    s32 min;
    s32 best;

    for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++, tr++) {
        if (tr->pc == 0) {
            return i;
        }
    }
    min = 0x7FFFFFFF;
    best = -1;
    for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++, tr++) {
        if (tr->sound && tr->prio <= min) {
            min = tr->prio;
            best = i;
        }
    }
    if (best != -1) {
        return best;
    }
    for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++) {
        if (!tr->sound && tr->song != song) {
            return i;
        }
    }
    for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++, tr++) {
        if (tr->song == song && tr->streamStart == song->tracks[idx]) {
            return i;
        }
    }
    return idx % gSndNumTracks;
}

void sndMemSet(u8 *dst, u8 value, s32 n) {
    u8 *p = dst;

    while (n--) {
        *p++ = value;
    }
}

void sndMemCopy(void *src, void *dst, s32 n) {
    u8 *d = dst;
    u8 *s = src;

    while (n--) {
        *d++ = *s++;
    }
}

void sndRelocate(void *table, u32 base, s32 n) {
    s32 i;
    /* The tables are of different pointer types (tracks, waves, the bank's
     * own pointers). */
    u32 *t = table;

    for (i = 0; i < n; i++) {
        if (t[i]) {
            t[i] += base;
        }
    }
}

s32 sndTrackStartSound(SeqTrack *t, s32 id, s32 vol, s32 pan, s32 prio) {
    sndTrackReset(t);
    t->sound = id;
    t->volScale = vol;
    t->panScale = pan;
    t->handle = gSndNextHandle++;
    t->prio = prio;
    t->pc = t->streamStart = gSndSounds[id];
    return t->handle;
}

void sndSetFlags(s32 id, u32 clear, u32 set) {
    s32 i;
    SeqTrack *tr;

    for (i = 0, tr = gSndTracks; i < gSndNumTracks; i++, tr++) {
        if (id == tr->handle) {
            tr->flags &= clear;
            tr->flags |= set;
        }
    }
}

/* The event handlers, by opcode (the stream byte). */
SeqHandler gSndOps[] = {
    /* 0x80 */ sndOpEnd,
    /* 0x81 */ sndOpInstrument,
    /* 0x82 */ sndOpPortamento,
    /* 0x83 */ sndOpPortamentoOff,
    /* 0x84 */ sndOpEnvelope,
    /* 0x85 */ sndOpTempo,
    /* 0x86 */ sndOpReleaseAt,
    /* 0x87 */ sndOpReleaseBefore,
    /* 0x88 */ sndOpVibrato,
    /* 0x89 */ sndOpVibratoNeg,
    /* 0x8A */ sndOpVibratoOff,
    /* 0x8B */ sndOpFixedDuration,
    /* 0x8C */ sndOpExplicitDuration,
    /* 0x8D */ sndOpTranspose,
    /* 0x8E */ sndOpTransposeOff,
    /* 0x8F */ sndOpFineTune,
    /* 0x90 */ sndOpEnvelopeIndex,
    /* 0x91 */ sndOpEnvRestartOff,
    /* 0x92 */ sndOpEnvRestartOn,
    /* 0x93 */ sndOpVoiceRestartOff,
    /* 0x94 */ sndOpVoiceRestartOn,
    /* 0x95 */ sndOpLoopStart,
    /* 0x96 */ sndOpLoopEnd,
    /* 0x97 */ sndOpTrill,
    /* 0x98 */ sndOpTrillOff,
    /* 0x99 */ sndOpVelocityOn,
    /* 0x9A */ sndOpVelocityOff,
    /* 0x9B */ sndOpVelocity,
    /* 0x9C */ sndOpPan,
    /* 0x9D */ sndOpSkip2,
    /* 0x9E */ sndOpDrumMap,
    /* 0x9F */ sndOpDrumMapOff,
    /* 0xA0 */ sndOpSkip1,
    /* 0xA1 */ sndOpJump,
    /* 0xA2 */ sndOpFxSend,
    /* 0xA3 */ sndOpRandTranspose,
    /* 0xA4 */ sndOpRandVolume,
    /* 0xA5 */ sndOpRandPan,
    /* 0xA6 */ sndOpVolume,
    /* 0xA7 */ sndOpPlaySound,
    /* 0xA8 */ sndOpBendRange,
    /* 0xA9 */ sndOpPanSweep,
    /* 0xAA */ sndOpFx,
};

#ifndef _LIBAUDIO_H_
#define _LIBAUDIO_H_

/* PR/libaudio.h -- the public face of the N64 SDK's audio library, cut down to
 * the declarations the four libaudio objects in this ROM (env.c, reverb.c,
 * save.c, synthesizer.c) actually reach.
 *
 * Everything here is justified from the disassembly; the justification is
 * recorded beside each item. Nothing was added because a published header is
 * known to carry it. The library's *internal* surface -- the filter graph, the
 * driver record and the per-filter structs -- lives in synthInternals.h beside
 * the sources, which is where the SDK keeps it.
 */

#include "common.h"
#include <PR/abi.h>

/* The library's intrusive doubly-linked list node, and the two operators over
 * it. Read off alLink at vram 0x801CB1EC and alUnlink at 0x801CB20C:
 * alLink(node, after) writes node->prev = after, node->next = after->next,
 * patches the old successor's prev when there is one, and finally
 * after->next = node; alUnlink splices both neighbours around node. So +0x00
 * is next and +0x04 is prev.
 *
 * synthesizer.c uses both ends: _collectPVoices walks `next` to drain a list,
 * and __allocParam pops a free-list head through it. */
typedef struct ALLink_s {
    /* 0x00 */ struct ALLink_s *next;
    /* 0x04 */ struct ALLink_s *prev;
} ALLink;

extern void alLink(ALLink *node, ALLink *after);
extern void alUnlink(ALLink *node);

/* The library's bump allocator. Read off alHeapInit at 0x801CB240, which
 * rounds the caller's base up to 16 and stores it to +0x00 and +0x04, puts
 * the length at +0x08 and zeroes +0x0C, and off alHeapDBAlloc at 0x801CB280,
 * which multiplies num by size and advances +0x04 within base+len.
 *
 * Only alSynNew touches a heap in these four objects, and it is still assembly,
 * so this exists to give ALSynth's own `heap` field a type. */
typedef struct {
    /* 0x00 */ u8  *base;
    /* 0x04 */ u8  *cur;
    /* 0x08 */ s32  len;
    /* 0x0C */ s32  count;
} ALHeap;

/* The library aligns every allocation to a cache line. The constant is read
 * off both halves of the heap: alHeapInit masks its base with "andi 0xF" and
 * compares the shortfall against an "addiu $v0, $zero, 0x10", and
 * alHeapDBAlloc rounds its byte count with "+0xF" then "and" against an
 * "addiu $a0, $zero, -0x10". */
#define AL_CACHE_ALIGN 15

extern void alHeapInit(ALHeap *hp, u8 *base, s32 len);

/* alHeapDBAlloc carries the caller's file and line so a debug build can report
 * a leak; alSynNew passes 0 for both, i.e. the library was built without
 * _DEBUG even though it *was* built without NDEBUG (the asserts are real).
 * That pair of settings is a fact about Glover's build, not a contradiction --
 * the two are separate switches. */
extern void *alHeapDBAlloc(u8 *file, s32 line, ALHeap *hp, s32 num, s32 size);
#define alHeapAlloc(hp, num, size) alHeapDBAlloc(0, 0, hp, num, size)

/* The DMA callback the client hands the library; alSynNew stores it in the
 * driver and passes it to each voice's decoder. Its shape is not reached from
 * these four objects, so it is carried as an opaque function pointer. */
#ifdef GLOVER_PORT
/* Native sample-fetch callback and its factory.  The factory returns the
 * callback, which turns a host sample pointer into a host pointer (the port
 * reads the mapped ROM directly, with no PI DMA buffer cache). */
typedef uintptr_t (*ALDMAproc)(uintptr_t addr, s32 len, void *state);
typedef ALDMAproc (*ALDMANew)(void *);
#else
typedef void *(*ALDMANew)(void *);
#endif

/* The client's configuration block. alSynNew is the only reader in these four
 * objects and it reads six of these fields; each offset below is one of its
 * loads. maxVVoices at +0x00 and the two fields at +0x0C and +0x20 are not
 * touched here and are carried at the sizes their neighbours force.
 *
 * fxType is a BYTE. alSynNew tests it with "lbu 0x1C", and on a big-endian
 * target that is byte 0 of the word -- gcc picks byte 3 when it narrows a
 * 32-bit field, so this is a real u8 field and not a narrowed load. */
typedef struct {
    /* 0x00 */ s32      maxVVoices;
    /* 0x04 */ s32      maxPVoices;
    /* 0x08 */ s32      maxUpdates;
    /* 0x0C */ s32      maxFXbusses;
    /* 0x10 */ ALDMANew dmaproc;
    /* 0x14 */ ALHeap  *heap;
    /* 0x18 */ s32      outputRate;
    /* 0x1C */ u8       fxType;
    /* 0x20 */ s32     *params;
} ALSynConfig;

/* The effect presets fxType selects. alFxNew's jump table jtbl_8010C448 holds
 * exactly six entries and is indexed by fxType-1, so the live values are 1..6
 * and everything else -- 0 included -- takes the default arm. Which preset a
 * value means is read off the parameter table its arm loads:
 *   1 -> SMALLROOM_PARAMS  (three taps in a 4000-sample line)
 *   2 -> BIGROOM_PARAMS    (four taps in a 4000-sample line)
 *   3 -> CHORUS_PARAMS     (one 800-sample tap modulated at 7.6 Hz)
 *   4 -> FLANGE_PARAMS     (one feedforward-only tap swept at 0.38 Hz)
 *   5 -> ECHO_PARAMS       (one 8000-sample tap, unmodulated)
 *   6 -> the client's own c->params
 *   default -> NULL_PARAMS (ten zero words: no taps, no delay line) */
#define AL_FX_NONE       0
#define AL_FX_SMALLROOM  1
#define AL_FX_BIGROOM    2
#define AL_FX_CHORUS     3
#define AL_FX_FLANGE     4
#define AL_FX_ECHO       5
#define AL_FX_CUSTOM     6

/* Compression types. alLoadParam narrows the wavetable's type field with
 * "lbu 0x8" at 0x801C8EF4 and dispatches on 0 and 1: value 0 installs
 * alAdpcmPull as the filter's handler (the branch at 0x801C8EF8), value 1
 * installs alRaw16Pull (0x801C8F00). */
#define AL_ADPCM_WAVE  0
#define AL_RAW16_WAVE  1

/* The ADPCM codebook. alLoadParam reads both words at 0x801C8F54 and
 * 0x801C8F58, and alAdpcmPull takes the address of the third field with
 * "addiu $v0, $v0, 0x8" at 0x801C875C, so the vectors start at +0x08. */
typedef struct {
    /* 0x00 */ s32 order;
    /* 0x04 */ s32 npredictors;
    /* 0x08 */ s16 book[1];
} ALADPCMBook;

/* The two loop records. Both are three u32 -- alLoadParam copies them field
 * for field into the loader's own copy at 0x801C8F80-0x801C8FA8 (ADPCM) and
 * 0x801C8FE0-0x801C8FF8 (raw16). The ADPCM one carries a saved decoder state
 * after them, whose address alLoadParam takes with "addiu $a0, $a0, 0xC" at
 * 0x801C8FB8.
 *
 * They are u32 and not s32: every comparison against them in both pullers is
 * an sltu -- 0x801C8774, 0x801C88B0, 0x801C8B6C, 0x801C8C68 -- and alAdpcmPull
 * divides loop.start by 16 with a logical "srl $v1, $v1, 4" at 0x801C8830
 * rather than the biased shift a signed divide would need. */
typedef struct {
    /* 0x00 */ u32 start;
    /* 0x04 */ u32 end;
    /* 0x08 */ u32 count;
} ALRawLoop;

typedef struct {
    /* 0x00 */ u32         start;
    /* 0x04 */ u32         end;
    /* 0x08 */ u32         count;
    /* 0x0C */ ADPCM_STATE state;
} ALADPCMloop;

/* The per-type tails of the wavetable's union. alLoadParam reads the loop
 * pointer at +0x0C in both arms (0x801C8F74, 0x801C8FD4) and the book pointer
 * at +0x10 in the ADPCM arm only (0x801C8F50), which is what makes these a
 * union rather than one struct. */
typedef struct {
    /* 0x00 */ ALADPCMloop *loop;
    /* 0x04 */ ALADPCMBook *book;
} ALADPCMWaveInfo;

typedef struct {
    /* 0x00 */ ALRawLoop *loop;
} ALRAWWaveInfo;

/* The wavetable -- the client's description of one sampled sound.
 *   +0x00 base   alAdpcmPull "lw 0x0($a0)" at 0x801C89A0 and alLoadParam
 *                "lw 0x0($a2)" at 0x801C8EE4, both used as a byte address
 *   +0x04 len    alAdpcmPull 0x801C89A4 and alLoadParam 0x801C8F20/0x801C8F48,
 *                which rounds it down to a whole number of ADPCM frames IN
 *                PLACE -- so the field is writable, and s32
 *   +0x08 type   "lbu 0x8" at 0x801C8EF4 and 0x801C9038: a real one-byte
 *                field, by the same big-endian argument that fixed
 *                ALSynConfig::fxType
 *   +0x09 flags  not touched by this ROM; the byte the union's 4-alignment
 *                leaves free
 *   +0x0C waveInfo */
typedef struct ALWaveTable_s {
    /* 0x00 */ u8  *base;
    /* 0x04 */ s32  len;
    /* 0x08 */ u8   type;
    /* 0x09 */ u8   flags;
    /* 0x0C */ union {
                   ALADPCMWaveInfo adpcmWave;
                   ALRAWWaveInfo   rawWave;
               } waveInfo;
} ALWaveTable;

/* Times in this library are microseconds. __nextSampleTime returns one and
 * _timeToSamples converts one, both against ALSynth's outputRate. */
typedef s32 ALMicroTime;

/* A client of the synthesis driver -- a sequence player or a sound player.
 * Read off alAudioFrame and __nextSampleTime, which are the only readers here:
 * +0x00 is the link to the next client (walked by __nextSampleTime's loop),
 * +0x08 is the callback alAudioFrame invokes with the client as its only
 * argument, and +0x10 is the sample count alAudioFrame accumulates into.
 * +0x04 and +0x0C are untouched by these four objects and are left as the
 * public header's own names, which is also what their sizes allow. */
typedef ALMicroTime (*ALVoiceHandler)(void *);

typedef struct ALPlayer_s {
    /* 0x00 */ struct ALPlayer_s *next;
    /* 0x04 */ void              *clientData;
    /* 0x08 */ ALVoiceHandler     handler;
    /* 0x0C */ ALMicroTime        callTime;
    /* 0x10 */ s32                samplesLeft;
} ALPlayer;

/* The one public entry point among these four objects: synthesizer.c's
 * alAudioFrame builds a frame's worth of command list. */
extern Acmd *alAudioFrame(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen);

#endif /* _LIBAUDIO_H_ */

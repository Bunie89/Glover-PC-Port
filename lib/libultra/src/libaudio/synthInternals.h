#ifndef _SYNTHINTERNALS_H_
#define _SYNTHINTERNALS_H_

/* synthInternals.h -- the private header the SDK keeps beside its libaudio
 * sources, cut down to what this ROM's four objects (env.c, reverb.c, save.c,
 * synthesizer.c) actually reach.
 *
 * Every offset below was read off this ROM's disassembly; where a field is
 * named but not touched by these four objects it is marked so. The naming is
 * the SDK's own, cross-checked against decompals/ultralib (SDK 2.0I-2.0L),
 * which carries env.c, reverb.c, save.c and synthesizer.c under these exact
 * names. Differences from that version are recorded at the point they occur.
 */

#include "common.h"
#include <PR/libaudio.h>
#include <PR/abi.h>

/* Every stage of the synthesis graph is reached through two function
 * pointers: one that appends its commands to the audio command list and one
 * that takes a parameter message. Both signatures are fixed by the indirect
 * calls in alSavePull (five arguments, the fifth off the stack) and
 * alEnvmixerParam (three). */
typedef Acmd *(*ALCmdHandler)(void *, s16 *, s32, s32, Acmd *);
typedef s32 (*ALSetParam)(void *, s32, void *);

/* The header every filter in the graph shares. Its size is pinned at 0x14 by
 * three independent objects: ALSave's dramout lands at +0x14 and alSynNew
 * allocates 0x1C bytes for one, ALEnvMixer's state pointer lands at +0x14,
 * and ALFx's base pointer lands at +0x14. +0x0C..+0x13 are not touched by any
 * of the four objects here; they are the SDK's inp/outp/type. */
typedef struct ALFilter_s {
    /* 0x00 */ struct ALFilter_s *source;
    /* 0x04 */ ALCmdHandler       handler;
    /* 0x08 */ ALSetParam         setParam;
    /* 0x0C */ s16                inp;
    /* 0x0E */ s16                outp;
    /* 0x10 */ s32                type;
} ALFilter;

/* Parameter message ids. The numbering is not assumed: alEnvmixerPull's jump
 * table at 0x8010C490 has exactly seventeen live entries, so the ids run 0..16
 * with no gaps, and four independent call sites fix the ones used here --
 * alSynNew passes 1 to alSaveParam/alEnvmixerParam/alResampleParam with an
 * upstream filter and 2 to alAuxBusParam/alMainBusParam with a downstream one,
 * and alSaveParam's case 6 stores the DRAM output address. */
#define AL_FILTER_FREE_VOICE        0
#define AL_FILTER_SET_SOURCE        1
#define AL_FILTER_ADD_SOURCE        2
#define AL_FILTER_ADD_UPDATE        3
#define AL_FILTER_RESET             4
#define AL_FILTER_SET_WAVETABLE     5
#define AL_FILTER_SET_DRAM          6
#define AL_FILTER_SET_PITCH         7
#define AL_FILTER_SET_UNITY_PITCH   8
#define AL_FILTER_START             9
#define AL_FILTER_SET_STATE         10
#define AL_FILTER_SET_VOLUME        11
#define AL_FILTER_SET_PAN           12
#define AL_FILTER_START_VOICE_ALT   13
#define AL_FILTER_START_VOICE       14
#define AL_FILTER_STOP_VOICE        15
#define AL_FILTER_SET_FXAMT         16

/* Filter type ids, the fourth argument every constructor in drvrnew.c hands
 * alFilterNew. EVERY ONE of them is read out of the ROM, not inferred. Six are
 * the immediate in that call's delay slot -- alResampleNew passes 1 at
 * 0x801C8580, alSaveNew 3 at 0x801C86BC, alEnvmixerNew 4, alFxNew 5,
 * alAuxBusNew 6 at 0x801C8614 and alMainBusNew 7 at 0x801C8670.
 *
 * alLoadNew's is 0. It fills the delay slot with a spill and sets $a3 three
 * instructions earlier instead, with "addu $a3, $zero, $zero" at 0x801C84D0.
 * An earlier note here recorded this as 2 "taken from the gap rather than from
 * an immediate"; that was wrong in both halves -- the value is spelled out in
 * the ROM, and it is zero. The id nothing in this ROM ever passes is 2. */
#define AL_ADPCM      0
#define AL_RESAMPLE   1
#define AL_SAVE       3
#define AL_ENVMIX     4
#define AL_FX         5
#define AL_AUX_BUS    6
#define AL_MAIN_BUS   7

/* Voice states, as stored in ALEnvMixer's motion field: alEnvmixerParam's
 * AL_FILTER_RESET arm writes 0 and its AL_FILTER_START arm writes 1, and
 * _pullSubFrame does nothing unless the field reads 1. */
#define AL_STOPPED  0
#define AL_PLAYING  1
#define AL_STOPPING 2

/* The ucode save areas the constructors in drvrnew.c allocate, sized by the
 * alHeapAlloc immediates that build them. ADPCM_STATE is already in <PR/abi.h>;
 * these three belong beside it.
 *   RESAMPLE_STATE  alResampleNew's "addiu $v0, $zero, 0x20" at 0x801C8594 and
 *                   alFxNew's second chorus allocation, 0x20 at 0x801C825C
 *   POLEF_STATE     alFxNew's "addiu $v0, $zero, 0x8" at 0x801C82D0
 *   ENVMIX_STATE    alEnvmixerNew's "addiu $v0, $zero, 0x50" at 0x801C842C */
typedef s16 RESAMPLE_STATE[16];
typedef s16 POLEF_STATE[4];
typedef s16 ENVMIX_STATE[40];

/* The RSP's DMEM map, in bytes. Only the addresses this ROM's objects name are
 * listed, each with the instruction it came from:
 *   AL_MAIN_L_OUT / AL_MAIN_R_OUT   alSavePull's aInterleave, 0x04400580
 *   AL_AUX_L_OUT  / AL_AUX_R_OUT    alFxPull's scratch buffers, 0x06C0/0x0800
 *   AL_TEMP_0 / AL_TEMP_1           alFxPull's 0x0000 / 0x0140 (=320) pair */
#define AL_TEMP_0       0
#define AL_TEMP_1     320
#define AL_TEMP_2     640
#define AL_MAIN_L_OUT 1088
#define AL_MAIN_R_OUT 1408
#define AL_AUX_L_OUT  1728
#define AL_AUX_R_OUT  2048

/* A queued parameter update. alEnvmixerParam only ever touches the list link;
 * __allocParam and __freeParam only ever touch the same. The remaining fields
 * are the SDK's and are not reached from these four objects. */
typedef struct ALParam_s {
    /* 0x00 */ struct ALParam_s *next;
    /* 0x04 */ s32              delta;
    /* 0x08 */ s16              type;
    /* 0x0C */ union { f32 f; s32 i; } data;
    /* 0x10 */ union { f32 f; s32 i; } moredata;
    /* 0x14 */ union { f32 f; s32 i; } stillmoredata;
    /* 0x18 */ union { f32 f; s32 i; } yetstillmoredata;
} ALParam;

struct PVoice_s;
typedef struct PVoice_s PVoice;

/* Three parameter messages that overlay ALParam's payload. Every offset below
 * is one of alEnvmixerPull's own loads, and every one of them is in the arm of
 * the switch that handles the matching message type. */
typedef struct {
    /* 0x00 */ ALParam *next;
    /* 0x04 */ s32      delta;
    /* 0x08 */ s16      type;
    /* 0x0A */ s16      unity;
    /* 0x0C */ void    *wave;
} ALStartParam;

typedef struct {
    /* 0x00 */ ALParam *next;
    /* 0x04 */ s32      delta;
    /* 0x08 */ s16      type;
    /* 0x0A */ s16      unity;
    /* 0x0C */ f32      pitch;
    /* 0x10 */ s16      volume;
    /* 0x12 */ u8       pan;
    /* 0x13 */ u8       fxMix;
    /* 0x14 */ s32      samples;
    /* 0x18 */ void    *wave;
} ALStartParamAlt;

typedef struct {
    /* 0x00 */ ALParam *next;
    /* 0x04 */ s32      delta;
    /* 0x08 */ s16      type;
    /* 0x0C */ PVoice  *pvoice;
} ALFreeParam;

/* The envelope mixer -- one per physical voice. Every offset here is read off
 * env.c: _pullSubFrame hands +0x14 to osVirtualToPhysical, reads the pan/vol
 * pair at +0x18/+0x1A, writes the six rate/target halfwords at +0x24..+0x2F
 * into the ucode's setvolume commands, accumulates nSamples into +0x30, passes
 * +0x34 to _getRate, clears the +0x38 flag and tests +0x48; alEnvmixerParam
 * appends through +0x3C/+0x40. */
typedef struct {
    /* 0x00 */ ALFilter  filter;
    /* 0x14 */ void     *state;
    /* 0x18 */ s16       pan;
    /* 0x1A */ s16       volume;
    /* 0x1C */ s16       cvolL;
    /* 0x1E */ s16       cvolR;
    /* 0x20 */ s16       dryamt;
    /* 0x22 */ s16       wetamt;
    /* 0x24 */ u16       lratl;
    /* 0x26 */ s16       lratm;
    /* 0x28 */ s16       ltgt;
    /* 0x2A */ u16       rratl;
    /* 0x2C */ s16       rratm;
    /* 0x2E */ s16       rtgt;
    /* 0x30 */ s32       delta;
    /* 0x34 */ s32       segEnd;
    /* 0x38 */ s32       first;
    /* 0x3C */ ALParam  *ctrlList;
    /* 0x40 */ ALParam  *ctrlTail;
    /* 0x44 */ ALFilter **sources;
    /* 0x48 */ s32       motion;
} ALEnvMixer;

/* The tail of the graph: hands the interleaved frame back to DRAM. 0x1C bytes,
 * which is what alSynNew allocates for it. */
typedef struct {
    /* 0x00 */ ALFilter filter;
#ifdef GLOVER_PORT
    /* Native host destination pointer (s16 stereo frames). */
    /* 0x14 */ uintptr_t dramout;
#else
    /* 0x14 */ s32      dramout;
#endif
    /* 0x18 */ s32      first;
} ALSave;

/* The decoder and resampler stages of a physical voice. Nothing in these four
 * objects reaches inside either, so only their sizes are recovered: alSynNew
 * builds each voice at +0x10 and +0x58 within a 0xDC-byte PVoice, which fixes
 * them at 0x48 and 0x34 bytes. */
/* Physical address of a KSEG0 pointer. load.c converts inline, with a bare
 * "and 0x1FFFFFFF" -- 0x801C8760 (the codebook), 0x801C9144 (the loop state)
 * and 0x801C91AC (the decoder state) -- where save.c and reverb.c emit a jal
 * to osVirtualToPhysical. A call would leave a jal and a $ra spill and there
 * is neither, so in this object the conversion is a macro. */
#ifdef GLOVER_PORT
/* The port has no KSEG0 physical aperture: host pointers stay host pointers. */
#define K0_TO_PHYS(x) ((uintptr_t)(x))
#else
#define K0_TO_PHYS(x) ((u32)(x) & 0x1FFFFFFF)
#endif

/* The DMEM address the compressed bitstream is loaded to before decoding.
 * alAdpcmPull holds it in $s7, sets it to zero at 0x801C877C and never writes
 * it again, then passes it as _decodeChunk's `inp`. */
#define AL_DECODER_IN 0

/* The client's DMA callback as the decoder actually calls it, fixed by
 * _decodeChunk's indirect call at 0x801C90C4: $a0 is f->memin (a byte
 * address), $a1 the byte count, $a2 f->dmaState, and the return is a DRAM
 * address whose low three bits are then tested. ALDMANew, already in
 * libaudio.h, is the factory that returns one of these -- alLoadNew's
 * "jalr $s3" at 0x801C851C, result stored to +0x30. */
#ifndef GLOVER_PORT
typedef s32 (*ALDMAproc)(s32 addr, s32 len, void *state);
#endif

/* One voice's wave loader. 0x48 bytes, which is what alSynNew's PVoice
 * arithmetic already pinned it at -- the recovered layout below comes out at
 * exactly that with nothing forced.
 *
 *   +0x00 filter    alLoadNew hands its address straight to alFilterNew with
 *                   no offset added (0x801C84D8), and alLoadParam writes the
 *                   handler at +0x04 (0x801C8F1C, 0x801C8FD0)
 *   +0x14 state     the 0x20-byte block aADPCMdec is given; alLoadNew's first
 *                   alHeapDBAlloc result (0x801C850C), read by _decodeChunk at
 *                   0x801C91A0
 *   +0x18 lstate    the second 0x20-byte block (0x801C8520), the one aSetLoop
 *                   is given (0x801C9138) and the one alLoadParam seeds from
 *                   the wavetable's saved loop state (0x801C8FB0)
 *   +0x1C loop      three u32 BY VALUE, not a pointer: alLoadParam writes
 *                   +0x1C, +0x20 and +0x24 individually (0x801C8F88,
 *                   0x801C8F98, 0x801C8FA8) and both pullers read them
 *                   individually. It must be ALRawLoop and not ALADPCMloop --
 *                   an embedded ADPCM loop would put the struct at 0x68, and
 *                   0x48 is pinned. The ADPCM saved state is copied OUT of the
 *                   wavetable's loop into lstate instead (0x801C8FB4)
 *   +0x28 table     alLoadParam stores its `param` here (0x801C8EE0) and every
 *                   later access reloads it from here
 *   +0x2C bookSize  written at 0x801C8F70, read by alAdpcmPull at 0x801C8728
 *                   as aLoadADPCM's count
 *   +0x30 dma       alLoadNew stores dmaNew's return here (0x801C8524); all
 *                   three call sites load it from here
 *   +0x34 dmaState  alLoadNew passes &f->dmaState -- "addiu $a0, $s0, 0x34" at
 *                   0x801C8518 -- to dmaNew, which fills it in
 *   +0x38 sample    the wave-relative sample position; zeroed at 0x801C8EEC
 *                   and 0x801C9028, advanced by outCount in both pullers
 *   +0x3C lastsam   how many samples of the last decoded frame are already in
 *                   DMEM, kept modulo 16 ("andi 0xF" at 0x801C8978). Not
 *                   touched by alRaw16Pull, which has no frames
 *   +0x40 first     the ucode's "reload my state" flag, and the flags byte the
 *                   pullers hand _decodeChunk verbatim -- so its value 1 is
 *                   A_INIT. Cleared after every chunk at 0x801C91B4
 *   +0x44 memin     the DRAM byte address the next DMA reads from; set to the
 *                   wavetable base at 0x801C8EF0/0x801C9034 and advanced by
 *                   both pullers */
typedef struct {
    /* 0x00 */ ALFilter     filter;
    /* 0x14 */ ADPCM_STATE *state;
    /* 0x18 */ ADPCM_STATE *lstate;
    /* 0x1C */ ALRawLoop    loop;
    /* 0x28 */ ALWaveTable *table;
    /* 0x2C */ s32          bookSize;
    /* 0x30 */ ALDMAproc    dma;
    /* 0x34 */ void        *dmaState;
    /* 0x38 */ s32          sample;
    /* 0x3C */ s32          lastsam;
    /* 0x40 */ s32          first;
#ifdef GLOVER_PORT
    /* 0x44 */ uintptr_t    memin;
#else
    /* 0x44 */ s32          memin;
#endif
} ALLoadFilter;

/* The resampler. Three of its fields are reached from reverb.c's
 * _loadOutputBuffer, which drives one of these per delay tap to implement the
 * chorus: it hands +0x14 to osVirtualToPhysical for the ucode's state block,
 * carries the fractional sample remainder in +0x20, and clears +0x24 once the
 * ucode has been told to reload. +0x24 is a 32-bit field -- the ROM reads it as
 * "lbu 0x27" because aResample masks it to 8 bits, and writes all four bytes
 * with "sw $zero, 0x24".
 *
 * resample.c fills in the rest. Each offset below is an instruction inside
 * 0x801CA1D0-0x801CA47C:
 *   +0x00  filter   alResamplePull's "lw $a0, 0x0($s2)" at 0x801CA200 loads
 *                   the upstream filter out of the shared header, and
 *                   alResampleParam's "sw $a2, 0x0($a0)" at 0x801CA3F0 is the
 *                   AL_FILTER_SET_SOURCE arm writing it back
 *   +0x14  state    "lw $a0, 0x14($s2)" at 0x801CA384, straight into
 *                   osVirtualToPhysical for aResample's state block
 *   +0x18  ratio    "lwc1 0x18($s2)" at 0x801CA26C/0x801CA2A0/0x801CA320 and
 *                   "swc1 0x18($s2)" at 0x801CA29C -- an f32
 *   +0x1C  upitch   "lw $v0, 0x1C($s2)" at 0x801CA20C selects the DMEM-move
 *                   path; alResampleParam writes 0 at 0x801CA404 and 1 at
 *                   0x801CA450 -- a full word, not a flag byte
 *   +0x20  delta    "lwc1 0x20($s2)" at 0x801CA2E0 and "swc1 0x20($s2)" at
 *                   0x801CA308 -- an f32; cleared as a word by
 *                   "sw $zero, 0x20($v1)" at 0x801CA3F8
 *   +0x24  first    "lbu $a0, 0x27($s2)" at 0x801CA354 (aResample masks it to
 *                   8 bits), "sw $zero, 0x24($s2)" at 0x801CA394 and
 *                   "sw $v0, 0x24($v1)" at 0x801CA3FC -- 32 bits
 *   +0x30  motion   "sw $zero, 0x30($v1)" at 0x801CA400 in the AL_FILTER_RESET
 *                   arm and "sw $v0, 0x30($v1)" at 0x801CA424 in the
 *                   AL_FILTER_START arm, storing 0 and 1 -- the same
 *                   AL_STOPPED/AL_PLAYING pair ALEnvMixer carries at its own
 *                   +0x48
 *
 * +0x28 and +0x2C are the only words nothing in this ROM touches; they are
 * named for ALEnvMixer's own ctrlList/ctrlTail pair, which sits at the same
 * relative place in that struct. What IS pinned is the size: alSynNew builds
 * the resampler at PVoice+0x58 and the envmixer at +0x8C, i.e. 0x34 bytes,
 * and this layout agrees with it exactly. */
typedef struct {
    /* 0x00 */ ALFilter filter;
    /* 0x14 */ void    *state;
    /* 0x18 */ f32      ratio;
    /* 0x1C */ s32      upitch;
    /* 0x20 */ f32      delta;
    /* 0x24 */ s32      first;
    /* 0x28 */ ALParam *ctrlList;
    /* 0x2C */ ALParam *ctrlTail;
    /* 0x30 */ s32      motion;
} ALResampler;

/* The resampler's fixed-point unity ratio, 1<<15. Read off _loadOutputBuffer's
 * "lui $at, 0x4700", which is 32768.0f. */
#define UNITY_PITCH 32768

/* The reverb's one-pole low-pass state. fcvec is 8-aligned because the SDK
 * unions it with an s64; that alignment is what puts fstate at +0x28 rather
 * than +0x22, and the ROM's "lw 0x28" / "lw 0x2C" confirm it. */
typedef struct {
    /* 0x00 */ s16   fc;
    /* 0x02 */ s16   fgain;
    /* 0x08 */ union { s16 fccoef[16]; s64 force_aligned; } fcvec;
    /* 0x28 */ void *fstate;
    /* 0x2C */ s32   first;
} ALLowPass;

/* One tap of the reverb line. Size 0x28, pinned by alFxPull's index
 * arithmetic: "sll 2; addu; sll 3" is i*40. */
typedef struct {
    /* 0x00 */ u32        input;
    /* 0x04 */ u32        output;
    /* 0x08 */ s16        ffcoef;
    /* 0x0A */ s16        fbcoef;
    /* 0x0C */ s16        gain;
    /* 0x10 */ f32        rsinc;
    /* 0x14 */ f32        rsval;
    /* 0x18 */ s32        rsdelta;
    /* 0x1C */ f32        rsgain;
    /* 0x20 */ ALLowPass *lp;
    /* 0x24 */ ALResampler *rs;
} ALDelay;

/* The effects filter itself: a DRAM ring buffer plus section_count taps. */
typedef struct {
    /* 0x00 */ ALFilter   filter;
    /* 0x14 */ s16       *base;
    /* 0x18 */ s16       *input;
    /* 0x1C */ u32        length;
    /* 0x20 */ ALDelay   *delay;
    /* 0x24 */ u8         section_count;
    /* 0x28 */ ALSetParam paramHdl;
} ALFx;

/* The allocation request alSynAllocVoice takes. Three fields, every one of them
 * a load in alSynAllocVoice's prologue and nowhere else in the ROM: "lhu 0x0"
 * at 0x801CBA14, with the sign-extending "lh 0x0" at 0x801CBA44 handing the
 * same field to the allocator, makes +0x00 an s16; "lhu 0x2" at 0x801CBA30
 * makes +0x02 an s16; "lbu 0x4" at 0x801CBA24 makes +0x04 a u8. Nothing
 * allocates one or steps an array of them, so the total size is not pinned. */
typedef struct {
    /* 0x00 */ s16 priority;
    /* 0x02 */ s16 fxBus;
    /* 0x04 */ u8  unityPitch;
} ALVoiceConfig;

/* A virtual voice -- the client's handle on a note. Every offset below is a
 * load or a store in the 0x801CB9B0-0x801CBF70 block:
 *
 *   +0x00  node        alSynAllocVoice's helper hands &v->node to alLink
 *   +0x08  pvoice      read by all seven parameter entry points, which do
 *                      nothing at all when it is null, and written at the
 *                      bottom of alSynAllocVoice (both directions of the
 *                      pairing: pvoice->vvoice = v and v->pvoice = pvoice)
 *   +0x14  s16         zeroed by alSynAllocVoice
 *   +0x16  priority    alSynAllocVoice stores the request's priority here and
 *                      the helper reads it back with lh/lhu to compare voices
 *   +0x18  s16         alSynAllocVoice takes it from the request's +0x02
 *   +0x1A  unity       alSynAllocVoice takes it from the request's +0x04 with
 *                      an lbu, and alSynStartVoice reads it with lhu into the
 *                      start message's own unity field at +0x0A
 *
 * +0x0C..+0x13 is one pointer this block only ever zeroes (alSynAllocVoice's
 * "sw $zero, 0xC") plus four bytes nothing here touches, so the names are the
 * SDK's rather than the ROM's.
 *
 * THE TOTAL SIZE IS 0x1C, and it is pinned from OUTSIDE this block. Nothing in
 * 0x801CB9B0-0x801CBF70 allocates an ALVoice or indexes an array of them,
 * which is why two sessions left the tail open. The sequence layer settles it:
 * the only caller of alSynAllocVoice in the ROM, at 0x801C0608, allocates
 * voices in a loop whose $s2 is the byte offset into the voice array -- the
 * call's second argument is built as "addu $a1, $s2, $t2" at 0x801C060C over a
 * base reloaded from memory each pass -- and $s2 advances by "addiu $s2, $s2,
 * 0x1C" at 0x801C0624, in the back edge's delay slot. So the stride is 0x1C,
 * which is exactly the layout below with no tail padding: the last member is
 * the s16 at +0x1A.
 *
 * That same caller corroborates ALVoiceConfig from a second site, outside the
 * object that was used to recover it: it builds the request on its own stack
 * at $sp+0x90 and writes "sh 0x90" (priority, 0x801C0604), "sh 0x92"
 * (0x801C05F8) and "sb 0x94" (0x801C05EC) -- the same three offsets and the
 * same three widths. */
typedef struct ALVoice_s {
    /* 0x00 */ ALLink  node;
    /* 0x08 */ PVoice *pvoice;
    /* 0x0C */ void   *table;
    /* 0x10 */ void   *clientPrivate;
    /* 0x14 */ s16     state;
    /* 0x16 */ s16     priority;
    /* 0x18 */ s16     fxMix;
    /* 0x1A */ s16     unity;
} ALVoice;

/* One physical voice. The 0xDC stride is alSynNew's own "addiu $s2, $s2, 0xDC"
 * at the bottom of its voice-construction loop, and every member offset below
 * is an argument that loop passes. */
struct PVoice_s {
    /* 0x00 */ ALLink        node;
    /* 0x08 */ ALVoice      *vvoice;   /* alSynAllocVoice's "lw 0x8" at
                                          0x801CBA68 feeds a "sw $zero, 0x8"
                                          at 0x801CBA74, and the allocator's
                                          "lh 0x16($v0)" at 0x801CBB88 reads
                                          the priority through it */
    /* 0x0C */ ALFilter     *channelKnob;
    /* 0x10 */ ALLoadFilter  decoder;
    /* 0x58 */ ALResampler   resampler;
    /* 0x8C */ ALEnvMixer    envmixer;
    /* 0xD8 */ s32           offset;
};

/* The two mixing busses. Both carry the same three fields after the shared
 * filter header, and all three offsets are read off the ROM: alAuxBusNew at
 * 0x801C85E0 and alMainBusNew at 0x801C863C each zero +0x14, store their
 * `len` argument to +0x18 and their `ptr` argument to +0x1C, and both pull
 * handlers load the source array from +0x1C and re-read the count from +0x14
 * on every iteration of their mixing loop.
 *
 * The sizes are alSynNew's own alHeapAlloc arguments: 0x20 for ALMainBus,
 * which is exactly the header plus these three words, and 0x4C for ALAuxBus,
 * which is that plus one embedded 0x2C-byte ALFx -- so the aux bus really does
 * carry its effects unit by value rather than by pointer. */
typedef struct {
    /* 0x00 */ ALFilter   filter;
    /* 0x14 */ s32        sourceCount;
    /* 0x18 */ s32        maxSources;
    /* 0x1C */ ALFilter **sources;
} ALMainBus;

#define AL_MAX_AUX_BUS_FX 1

typedef struct {
    /* 0x00 */ ALFilter   filter;
    /* 0x14 */ s32        sourceCount;
    /* 0x18 */ s32        maxSources;
    /* 0x1C */ ALFilter **sources;
    /* 0x20 */ ALFx       fx[AL_MAX_AUX_BUS_FX];
} ALAuxBus;

/* The synthesis driver. Read off alSynNew, which writes every field below, and
 * off the five functions in synthesizer.c that are already C. The two marked
 * "inferred" are the ones alSynNew sets to a constant and nothing in these
 * four objects reads back. */
typedef struct {
    /* 0x00 */ ALPlayer   *head;
    /* 0x04 */ ALLink      pFreeList;
    /* 0x0C */ ALLink      pAllocList;
    /* 0x14 */ ALLink      pLameList;
    /* 0x1C */ s32         paramSamples;   /* time of the next param change */
    /* 0x20 */ s32         curSamples;     /* samples since the driver began */
    /* 0x24 */ ALDMANew    dma;            /* alSynNew: c->dmaproc */
    /* 0x28 */ ALHeap     *heap;
    /* 0x2C */ ALParam    *paramList;
    /* 0x30 */ ALMainBus  *mainBus;
    /* 0x34 */ ALAuxBus   *auxBus;
    /* 0x38 */ ALFilter   *outputFilter;
    /* 0x3C */ s32         numPVoices;     /* alSynNew: c->maxPVoices */
    /* 0x40 */ s32         maxAuxBusses;   /* alSynNew stores 1 */
    /* 0x44 */ s32         outputRate;
    /* 0x48 */ s32         maxOutSamples;  /* alSynNew stores 160 */
} ALSynth;

/* The rest of the filter graph, reached from alSynNew as it builds each
 * physical voice. Every one of these is a separate object in this ROM; the
 * addresses are in linker_scripts/symbol_addrs.txt. */
extern void alSaveNew(ALSave *f);
extern void alLoadNew(ALLoadFilter *f, ALDMANew dma, ALHeap *hp);
extern s32  alLoadParam(void *filter, s32 paramID, void *param);
extern void alFxNew(ALFx *r, ALSynConfig *c, ALHeap *hp);
extern void alResampleNew(ALResampler *r, ALHeap *hp);
extern s32  alResampleParam(void *filter, s32 paramID, void *param);
extern void alAuxBusNew(ALAuxBus *m, void *sources, s32 maxSources);
extern Acmd *alAuxBusPull(void *filter, s16 *outp, s32 outCount,
                          s32 sampleOffset, Acmd *p);
extern s32  alAuxBusParam(void *filter, s32 paramID, void *param);
extern void alMainBusNew(ALMainBus *m, void *sources, s32 maxSources);
extern Acmd *alMainBusPull(void *filter, s16 *outp, s32 outCount,
                           s32 sampleOffset, Acmd *p);
extern s32  alMainBusParam(void *filter, s32 paramID, void *param);

/* filter.c -- the header constructor every one of the above calls. */
extern void alFilterNew(ALFilter *f, ALCmdHandler h, ALSetParam s, s32 type);

/* The run of one-function syn* objects at 0x801CB9B0-0x801CBF70. Each queues
 * one parameter message against a virtual voice's channel knob, and each is
 * named by the message-type immediate it stores. */
#ifdef GLOVER_PORT
extern void alSynAddPlayer(ALSynth *drvr, ALPlayer *client);
#endif
extern s32  alSynAllocVoice(ALSynth *drvr, ALVoice *v, ALVoiceConfig *vc);
extern void alSynStartVoice(ALSynth *drvr, ALVoice *v, void *table);
extern void alSynStopVoice(ALSynth *drvr, ALVoice *v);
extern void alSynSetPitch(ALSynth *drvr, ALVoice *v, f32 ratio);
extern void alSynSetVol(ALSynth *drvr, ALVoice *v, s16 vol, ALMicroTime delta);
extern void alSynSetPan(ALSynth *drvr, ALVoice *v, u8 pan);
extern void alSynSetFXMix(ALSynth *drvr, ALVoice *v, u8 fxmix);
extern ALFx *alSynAllocFX(ALSynth *s, s16 bus, ALSynConfig *c, ALHeap *hp);
extern void _init_lpfilter(ALLowPass *lp);

/* The library's single piece of global state, at 0x801F46D0. alInit stores the
 * caller's ALGlobals there and alClose clears it; seven objects read it. Its
 * first member is the driver, which is why every reader in synthesizer.c reads
 * it as a bare ALSynth *. */
typedef struct {
    /* 0x00 */ ALSynth drvr;
} ALGlobals;

extern ALGlobals *alGlobals;

/* sl.c -- the library's open/close pair, at 0x801CB190 and 0x801CB1BC. */
extern void alInit(ALGlobals *g, ALSynConfig *c);
extern void alClose(ALGlobals *glob);

/* env.c */
extern void alEnvmixerNew(ALEnvMixer *e, ALHeap *hp);
extern Acmd *alEnvmixerPull(void *filter, s16 *outp, s32 outCount,
                            s32 sampleOffset, Acmd *p);
extern s32 alEnvmixerParam(void *filter, s32 paramID, void *param);

/* load.c -- the two pullers alLoadParam installs, one per compression type. */
extern Acmd *alAdpcmPull(void *filter, s16 *outp, s32 outCount,
                         s32 sampleOffset, Acmd *p);
extern Acmd *alRaw16Pull(void *filter, s16 *outp, s32 outCount,
                         s32 sampleOffset, Acmd *p);

/* The object carved as lib/libultra/src/libaudio/copy.c is libaudio's alCopy: alLoadParam is its
 * only caller in this library, at 0x801C8FB4, with (src, dst, 0x20) -- which
 * is what confirms lib/libultra/src/libaudio/copy.c's existing argument order, and 0x20 is
 * sizeof(ADPCM_STATE). Left under its splat name because that is the name
 * lib/libultra/src/libaudio/copy.c defines; renaming both is a separate change. */
extern void alCopy(void *src, void *dst, s32 n);

/* resample.c */
extern Acmd *alResamplePull(void *filter, s16 *outp, s32 outCount,
                            s32 sampleOffset, Acmd *p);

/* reverb.c */
extern Acmd *alFxPull(void *filter, s16 *outp, s32 outCount, s32 sampleOffset,
                      Acmd *p);
extern s32 alFxParam(void *filter, s32 paramID, void *param);
extern s32 alFxParamHdl(void *filter, s32 paramID, void *param);
extern Acmd *_loadOutputBuffer(ALFx *r, ALDelay *d, s32 buff, s32 incount,
                               Acmd *p);
extern Acmd *_loadBuffer(ALFx *r, s16 *curr_ptr, s32 buff, s32 count, Acmd *p);
extern Acmd *_saveBuffer(ALFx *r, s16 *curr_ptr, s32 buff, s32 count, Acmd *p);
extern Acmd *_filterBuffer(ALLowPass *lp, s32 buff, s32 count, Acmd *p);
extern f32 _doModFunc(ALDelay *d, s32 count);

/* save.c */
extern Acmd *alSavePull(void *filter, s16 *outp, s32 outCount,
                        s32 sampleOffset, Acmd *p);
extern s32 alSaveParam(void *filter, s32 paramID, void *param);

/* synthesizer.c */
extern void alSynNew(ALSynth *drvr, ALSynConfig *c);
extern void alSynDelete(ALSynth *drvr);
extern ALParam *__allocParam(void);
extern void __freeParam(ALParam *param);
extern void _collectPVoices(ALSynth *drvr);
extern void _freePVoice(ALSynth *drvr, PVoice *pvoice);
extern s32 _timeToSamples(ALSynth *synth, s32 micros);
extern s32 _timeToSamplesNoRound(ALSynth *synth, s32 micros);

/* _getRate is declared here because env.c calls it, but in Glover's SDK it is
 * NOT part of env.c: it lives at 0x801C9D24, in the object above this one,
 * together with the log2 table its rodata needs. In 2.0I it is a static inside
 * env.c. See the note at the head of env.c. */
extern s16 _getRate(f64 vol, f64 tgt, s32 count, u16 *ratel);

/* _getVol is the same story, at 0x801C9FA4 -- also outside env.c here, also a
 * static inside it in 2.0I. alEnvmixerPull converts its first argument with a
 * cvt.s.w at the call, which is what fixes the parameter as f32. */
extern f32 _getVol(f32 ivol, s32 samples, s16 ratem, u16 ratel);

#endif /* _SYNTHINTERNALS_H_ */

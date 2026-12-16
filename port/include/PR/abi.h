#ifndef _ABI_H_
#define _ABI_H_

/* PR/abi.h -- the audio microcode's command interface, as much of it as the
 * four libaudio objects in this ROM actually emit.
 *
 * Nothing here is assumed. Every opcode and every field position was read out
 * of the words these objects store into the command list; the justification
 * for each is recorded beside it, naming the function and the instruction it
 * came from. The SDK keeps this in <PR/abi.h> and <PR/libaudio.h> includes it,
 * which is why it lives here rather than beside the sources.
 */

#include "common.h"

/* One command packet. The SDK spells this as a union of one struct per
 * command; the two-word view is what the ROM's stores show and is all these
 * objects need -- every builder below writes exactly w0 then w1. */
typedef struct {
    /* 0x00 */ u32 w0;
    /* 0x04 */ u32 w1;
#ifdef GLOVER_PORT
    /* Native host pointer payload for the commands whose N64 form puts a
     * physical address in w1.  The C mixer reads this field; w1 is left
     * zero so no host pointer is ever packed into a 32-bit word. */
    uintptr_t ptr;
#endif
} Acmd;

/* Opcodes, each taken from the top byte of a w0 this ROM stores:
 *   A_ENVMIXER   0x03000000  _pullSubFrame,      env.c    0x801C9BC8
 *   A_CLEARBUFF  0x02000000  alFxPull,           reverb.c 0x801CA584
 *   A_LOADBUFF   0x04000000  _loadBuffer,        reverb.c 0x801CACE8
 *   A_RESAMPLE   0x05000000  _loadOutputBuffer,  reverb.c 0x801CABB0
 *   A_SAVEBUFF   0x06000000  alSavePull,         save.c   0x801CB128
 *   A_SEGMENT    0x07000000  alAudioFrame,       synthesizer.c
 *   A_SETBUFF    0x08000000  alSavePull,         save.c   0x801CB0F4
 *   A_SETVOL     0x09000000  _pullSubFrame,      env.c    0x801C9B10
 *   A_DMEMMOVE   0x0A000000  alFxPull,           reverb.c 0x801CA7E4
 *   A_MIXER      0x0C000000  alFxPull,           reverb.c 0x801CA51C
 *   A_LOADADPCM  0x0B000000  _filterBuffer,      reverb.c 0x801CAF6C
 *   A_INTERLEAVE 0x0D000000  alSavePull,         save.c   0x801CB104
 *   A_POLEF      0x0E000000  _filterBuffer,      reverb.c 0x801CAF9C
 */
#define A_ENVMIXER   0x03
#define A_CLEARBUFF  0x02
#define A_LOADBUFF   0x04
#define A_RESAMPLE   0x05
#define A_SAVEBUFF   0x06
#define A_SEGMENT    0x07
#define A_SETBUFF    0x08
#define A_SETVOL     0x09
#define A_DMEMMOVE   0x0A
#define A_LOADADPCM  0x0B
/* Read off the top byte of a w0 load.c's _decodeChunk stores:
 *   A_ADPCM    0x01000000  the "lui $v0, 0x0100" at 0x801C9194
 *   A_SETLOOP  0x0F000000  the "lui $v0, 0x0F00" at 0x801C9130 */
#define A_ADPCM      0x01
#define A_SETLOOP    0x0F
#define A_MIXER      0x0C
#define A_INTERLEAVE 0x0D
#define A_POLEF      0x0E

/* The flag byte the builders below put at bits 16..23. Every value is read off
 * a w0 this ROM stores: _pullSubFrame's two aSetBuffers use 0 and 8, its five
 * aSetVolumes use 6, 4, 2, 0 and 8, and its two aEnvMixers use 9 and 8. Those
 * nine numbers determine the whole set. */
#define A_INIT      0x01
#define A_CONTINUE  0x00
#define A_LEFT      0x02
#define A_RIGHT     0x00
#define A_VOL       0x04
#define A_RATE      0x00
#define A_AUX       0x08
/* The ADPCM decoder's "reload the loop state" flag. _decodeChunk tests
 * bit 1 of its flags argument with "andi $v0, $s7, 0x2" at 0x801C9120,
 * and alAdpcmPull sets it with "ori $v0, $v0, 0x2" at 0x801C8904 on every
 * pass after the first. Same value as A_LEFT -- the flags byte means a
 * different thing per opcode. */
#define A_LOOP      0x02
#define A_MAIN      0x00

#define _SHIFTL(v, s, w) ((u32)(((u32)(v) & ((1 << (w)) - 1)) << (s)))

/* Each builder binds its packet argument to a local before dereferencing it.
 * That is what lets a caller write aSetBuffer(ptr++, ...), which is how every
 * one of these is used here, and it is load-bearing for codegen -- see the
 * note on _filterBuffer in reverb.c. */

/* w0 = op | flags | dmemin, w1 = dmemout | count. Field split read off
 * _loadBuffer: "or $v0, dmem, 0x08000000" then "andi $v0, count<<1, 0xFFFF"
 * into w1, and off alSavePull's second setbuffer, whose w1 is a bare
 * outCount<<2 with no high half. */
#define aSetBuffer(pkt, f, i, o, c)                                          \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_SETBUFF, 24, 8) | _SHIFTL(f, 16, 8) |                 \
             _SHIFTL(i, 0, 16);                                              \
    _a->w1 = _SHIFTL(o, 16, 16) | _SHIFTL(c, 0, 16);                         \
}

/* w1 is a bare physical address -- _loadBuffer stores osVirtualToPhysical()'s
 * return into it unshifted and unmasked. */
#define aLoadBuffer(pkt, s)                                                  \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_LOADBUFF, 24, 8);                                     \
    _a->w1 = 0;                                                              \
    _a->ptr = (uintptr_t)(s);                                                \
}

#define aSaveBuffer(pkt, s)                                                  \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_SAVEBUFF, 24, 8);                                     \
    _a->w1 = 0;                                                              \
    _a->ptr = (uintptr_t)(s);                                                \
}

/* w1 = left | right, both 16-bit DMEM addresses. From alSavePull's
 * "lui $a3, 0x0440; ori $a3, 0x0580", i.e. AL_MAIN_L_OUT and AL_MAIN_R_OUT. */
#define aInterleave(pkt, l, r)                                               \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_INTERLEAVE, 24, 8);                                   \
    _a->w1 = _SHIFTL(l, 16, 16) | _SHIFTL(r, 0, 16);                         \
}

#define aSegment(pkt, s, b)                                                  \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_SEGMENT, 24, 8);                                      \
    _a->w1 = _SHIFTL(s, 24, 8) | _SHIFTL(b, 0, 24);                          \
}

/* w0 = op | flags | pitch ratio, w1 the physical address of the resampler
 * state. The flags byte is _loadOutputBuffer's "lbu 0x27" of the 32-bit first
 * field, narrowed by this macro's 8-bit mask. */
#define aResample(pkt, f, p, s)                                              \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_RESAMPLE, 24, 8) | _SHIFTL(f, 16, 8) |                \
             _SHIFTL(p, 0, 16);                                              \
    _a->w1 = 0;                                                              \
    _a->ptr = (uintptr_t)(s);                                                \
}

/* w0 = op | dmem, w1 = byte count. From alFxPull's "lui $v1, 0x0200; ori
 * $v1, 0x0800", i.e. A_CLEARBUFF with AL_AUX_R_OUT.
 *
 * The DMEM field is 24 bits, by the same evidence as aDMEMMove's source:
 * alAdpcmPull ands a computed address against a lui 0xFF / ori 0xFFFF pair at
 * 0x801C8AE4 before oring in "lui $v0, 0x0200", and alRaw16Pull does the same
 * at 0x801C8E88. alFxPull could not show it -- its dmem argument is a
 * constant, which folds identically at either width. */
#define aClearBuffer(pkt, d, c)                                              \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_CLEARBUFF, 24, 8) | _SHIFTL(d, 0, 24);                \
    _a->w1 = (u32)(c);                                                       \
}

/* The ADPCM frame in ucode terms: 16 samples, and a codebook vector of 8
 * entries. ADPCMFSIZE is alAdpcmPull's "addiu $v0, $zero, 0x10" at 0x801C879C;
 * ADPCMVSIZE is the trailing "sll 3" of alLoadParam's bookSize computation at
 * 0x801C8F40. ADPCM_STATE is 16 halfwords: alLoadNew allocates two 0x20-byte
 * blocks for it ("addiu $s1, $zero, 0x20" at 0x801C84F0) and alLoadParam
 * copies one with a 0x20 byte count at 0x801C8F7C. */
#define ADPCMVSIZE   8
#define ADPCMFSIZE   16
typedef s16 ADPCM_STATE[ADPCMFSIZE];

/* w0 = op | flags, w1 the physical address of the decoder state block. The
 * field split is _decodeChunk's "andi 0xFF" / "sll 16" / or with lui 0x0100 at
 * 0x801C918C-0x801C9198, and w1 is the bare physical address stored at
 * 0x801C91B0. */
#define aADPCMdec(pkt, f, s)                                                 \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_ADPCM, 24, 8) | _SHIFTL(f, 16, 8);                    \
    _a->w1 = 0;                                                              \
    _a->ptr = (uintptr_t)(s);                                                \
}

/* w0 is nothing but the opcode (0x801C9134) and w1 a bare physical address
 * (0x801C9148): the decoder is told where its saved loop state lives. */
#define aSetLoop(pkt, a)                                                     \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_SETLOOP, 24, 8);                                      \
    _a->w1 = 0;                                                              \
    _a->ptr = (uintptr_t)(a);                                                \
}

/* w0 = op | source dmem, w1 = destination dmem | byte count.
 *
 * The SOURCE field is 24 bits wide, not 16. alResamplePull builds the mask
 * 0x00FFFFFF with the "lui $v1, 0xFF" / "ori $v1, $v1, 0xFFFF" pair at
 * 0x801CA22C and 0x801CA234, ands it at 0x801CA240 against a SIGN-extending
 * "lh 0x18($sp)" of its s16 dmem local, ors in "lui $v1, 0x0A00" at 0x801CA248
 * and stores the result as w0 at 0x801CA24C. A 16-bit field cannot produce
 * that constant -- it produces "andi 0xFFFF" in one instruction. The
 * destination and the count stay 16 bits each ("lhu 0x0($s3)" then "sll 16",
 * and "andi 0xFFFF").
 *
 * alFxPull's own aDMEMMove at 0x801CA7D8-0x801CA7EC looks 16-bit-shaped and is
 * NOT a counterexample. It builds the same 0x0A000000 w0 from a register
 * holding 0x800 via "sll 16" / "srl 16" -- a bare zero-extension with no mask
 * at all, which is what a 24-bit mask COLLAPSES TO when gcc already knows the
 * operand has no bits above 15, i.e. when it is unsigned 16-bit. A signed s16
 * under the same 24-bit macro keeps the explicit and, which is exactly what
 * alResamplePull shows. So one 24-bit macro explains both sites and the
 * difference between them is the operand's signedness.
 *
 * That is worth knowing for alFxPull, whose single remaining bad word at
 * 0x801CA7E0 is this very instruction (235/236, see notes/history/LIBAUDIO.md): the
 * diagnosis recorded there assumed a 16-bit field and blamed the s16/u16
 * choice alone. Untested prediction, recorded rather than acted on: the pair
 * (24-bit field, unsigned 16-bit `output`) may be what the ROM wants. The
 * earlier u16 attempt was made against the 16-bit macro, where it constant
 * folded the whole word away. */
#define aDMEMMove(pkt, i, o, c)                                              \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_DMEMMOVE, 24, 8) | _SHIFTL(i, 0, 24);                 \
    _a->w1 = _SHIFTL(o, 16, 16) | _SHIFTL(c, 0, 16);                         \
}

/* w0 = op | flags | gain, w1 = source dmem | destination dmem. The gain is a
 * bare 16-bit fraction: alFxPull's first two mixes are 0x0C00DA83 and
 * 0x0C005A82, the .707 pair. */
#define aMix(pkt, f, g, i, o)                                                \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_MIXER, 24, 8) | _SHIFTL(f, 16, 8) |                   \
             _SHIFTL(g, 0, 16);                                              \
    _a->w1 = _SHIFTL(i, 16, 16) | _SHIFTL(o, 0, 16);                         \
}

/* w0 = op | flags | volume, w1 = target | rate fraction. */
#define aSetVolume(pkt, f, v, t, r)                                          \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_SETVOL, 24, 8) | _SHIFTL(f, 16, 8) |                  \
             _SHIFTL(v, 0, 16);                                              \
    _a->w1 = _SHIFTL(t, 16, 16) | _SHIFTL(r, 0, 16);                         \
}

/* w0 = op | flags, w1 the physical address of the envelope state block. */
#define aEnvMixer(pkt, f, s)                                                 \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_ENVMIXER, 24, 8) | _SHIFTL(f, 16, 8);                 \
    _a->w1 = 0;                                                              \
    _a->ptr = (uintptr_t)(s);                                                \
}

/* w0's low bits are a count of coefficients (32 in _filterBuffer), w1 the
 * physical address of the book.
 *
 * The count is 24 bits, not 16: alAdpcmPull loads f->bookSize at 0x801C8728,
 * ands it against a lui 0xFF / ori 0xFFFF pair at 0x801C8734 and ors in "lui
 * $v1, 0x0B00". _filterBuffer's own use passes a constant and cannot tell the
 * two widths apart. */
#define aLoadADPCM(pkt, c, d)                                                \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_LOADADPCM, 24, 8) | _SHIFTL(c, 0, 24);                \
    _a->w1 = 0;                                                              \
    _a->ptr = (uintptr_t)(d);                                                \
}

/* w0 = op | flags | gain, w1 the physical address of the filter state. */
#define aPoleFilter(pkt, fl, g, s)                                           \
{                                                                            \
    Acmd *_a = (Acmd *)pkt;                                                  \
    _a->w0 = _SHIFTL(A_POLEF, 24, 8) | _SHIFTL(fl, 16, 8) |                  \
             _SHIFTL(g, 0, 16);                                              \
    _a->w1 = 0;                                                              \
    _a->ptr = (uintptr_t)(s);                                                \
}

#endif /* _ABI_H_ */

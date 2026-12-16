/* save.c -- libaudio's output-save filter, the tail of the synthesis graph.
 * vram 0x801CB060-0x801CB188, two functions, both of them C here.
 *
 * Written as the SDK's own source rather than as recovered C. The object names
 * itself: alSavePull hands the pair ("EX", "save.c") and line 34 to the assert
 * handler at 0x801CA030, which is the IRIX assert() macro
 *
 *     #define assert(EX) ((EX) ? (void)0 : __assert("EX", __FILE__, __LINE__))
 *
 * quoting its own parameter name rather than stringifying the argument. The
 * names and signatures are the SDK's, cross-checked against decompals/ultralib
 * (SDK 2.0I-2.0L), whose src/audio/save.c carries this exact filename and the
 * same two functions in the same order. There is no structural difference at
 * all between that version and this one -- the only difference is that Glover
 * linked an assert-ENABLED build, so the assert below is really there where the
 * reference decompiled a build with it compiled out.
 *
 * The #line records two facts read out of the ROM and invents nothing: the file
 * name is the .rodata string at 0x8010C614, and the line number is the
 * immediate of the "addiu $a2, $zero, 0x22" filling the assert call's delay
 * slot. It is needed because the build preprocesses a stripped copy, so
 * __FILE__ would otherwise expand to a build path. Lines 1-33 of the original
 * are the SGI copyright banner and the includes; none of that is recoverable
 * and none of it is invented here.
 *
 * This object owns the .rodata at 0x8010C610-0x8010C61B: the "EX" and "save.c"
 * strings, which now come from the assert below rather than from a data splat.
 */
#include "synthInternals.h"
#include <assert.h>

/* Pull one frame out of the graph and hand it to DRAM. The upstream filter
 * leaves a de-interleaved stereo frame in the main bus's two DMEM buffers;
 * this interleaves them into one 4-bytes-per-frame block and saves it to the
 * address AL_FILTER_SET_DRAM last supplied.
 *
 * Declaration order is load-bearing and is the SDK's own: `ptr` has to be born
 * before `f` and `source` or the three saved-register quantities come out
 * permuted. With `ptr` first it takes $s0 and the parameters fall into
 * $s5/$s3/$s2/$s4 exactly as the ROM has them. */
Acmd *alSavePull(void *filter, s16 *outp, s32 outCount, s32 sampleOffset, Acmd *p)
{
    Acmd     *ptr = p;
    ALSave   *f = (ALSave *)filter;
    ALFilter *source = f->filter.source;

/* The directive must sit INSIDE the body: at file scope cc1 emits a .file for
 * it, which collides with the one asm_processor's stripped copy already
 * occupies ("file table slot 1 is already occupied"). Inside a function it
 * becomes a .loc and the line number still reaches the assert call. */
#line 34 "save.c"
    assert(source);
/* ...and back again. The directive above changes the preprocessor's notion of
 * the current file, and cc1 re-announces that name to the assembler at the
 * next ".ent" -- which here is alSaveParam's, at file scope, where it collides
 * with the slot the stripped copy already holds. Restoring the name the build
 * actually compiles keeps that single slot consistent. Only __FILE__'s value
 * at the assert above matters to the output; the .file directives themselves
 * contribute no bytes. */
#line 42 "build/lib/libultra/src/libaudio/save.stripped.c"

    ptr = (*source->handler)(source, outp, outCount, sampleOffset, ptr);

    aSetBuffer(ptr++, 0, AL_TEMP_0, AL_TEMP_0, outCount << 1);
    aInterleave(ptr++, AL_MAIN_L_OUT, AL_MAIN_R_OUT);
    aSetBuffer(ptr++, 0, AL_TEMP_0, AL_TEMP_0, outCount << 2);
    aSaveBuffer(ptr++, f->dramout);

    return ptr;
}

/* Param handler. Only two of the filter parameters mean anything here: one
 * sets the upstream filter, the other the DRAM address the saved samples go
 * to. Everything else is ignored, and the return is always 0. */
s32 alSaveParam(void *filter, s32 paramID, void *param)
{
    ALSave *f = (ALSave *)filter;

    switch (paramID) {
        case AL_FILTER_SET_SOURCE:
            f->filter.source = (ALFilter *)param;
            break;
        case AL_FILTER_SET_DRAM:
#ifdef GLOVER_PORT
            f->dramout = (uintptr_t)param;
#else
            f->dramout = (s32)param;
#endif
            break;
    }
    return 0;
}

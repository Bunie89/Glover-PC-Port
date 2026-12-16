/* reverb.c -- libaudio's effects filter: a DRAM delay line with per-tap
 * feedback, low-pass and chorus modulation. vram 0x801CA480-0x801CB054, eight
 * functions.
 *
 * Written as the SDK's own source rather than as recovered C. The object names
 * itself: alFxPull hands the pair ("EX", "reverb.c") and line 75 to the assert
 * handler at 0x801CA030, which is the IRIX assert() macro
 *
 *     #define assert(EX) ((EX) ? (void)0 : __assert("EX", __FILE__, __LINE__))
 *
 * quoting its own parameter name rather than stringifying the argument.
 *
 * The names, signatures and struct layouts are the SDK's, cross-checked against
 * decompals/ultralib (SDK 2.0I-2.0L), whose src/audio/reverb.c carries this
 * exact filename. This object holds the same eight functions in the same order
 * as that version, so unlike env.c and synthesizer.c there is no structural
 * difference to record -- only that Glover linked an assert-ENABLED build.
 *
 * .rodata run 0x8010C5B0-0x8010C610: the assert pair, alFxParamHdl's 8-entry
 * jump table at 0x8010C5C0, then one constant pool per function -- 173123.4 and
 * 2^32 for alFxParamHdl, 1.0 for _loadOutputBuffer, and 2.0/4.0/1.0 for
 * _doModFunc. 1.0 appears three times in that one run because cc1 pools
 * constants per function rather than per file. The functions that need it are
 * still assembly, so this file emits no rodata.
 */
#include "synthInternals.h"
#include <PR/os_internal.h>
#include <assert.h>

/* .data, vram 0x801F46B0-0x801F46D0: this table, then the three f32 statics
 * of _loadOutputBuffer, then eight zero bytes up to sl.c's line
 * (--pad-data16). Nothing in the ROM reads any of the six words, so the
 * owner is read off position (between env.c's and sl.c's data, where this
 * object's text is) and off the values: {16, 16, 32} and {0.0, -10.0, 0.0}
 * are exactly the references' reverb.c data, and no other object with text
 * there has initialised data (notes/SDK_DATA.md). */
static s32 L_INC[] = { 16, 16, 32 };

/* The filter's pull entry point. Runs the upstream filter, folds its stereo
 * aux output down to mono in AL_AUX_L_OUT, writes that into the head of the
 * DRAM delay line, then walks the taps: each one reads its delayed samples out
 * of the line, mixes the feed-forward and feedback taps, low-passes, writes
 * back, and adds its share into AL_AUX_R_OUT. Finally the accumulated wet
 * signal is copied back over AL_AUX_L_OUT for whoever pulls this filter.
 *
 * buff1/buff2 are the two DMEM scratch halves. When a tap's read point in DRAM
 * is exactly where the previous tap's was, the samples are already sitting in
 * buff2 and the load is skipped by swapping the two names instead -- which is
 * the only reason the pair exists rather than one fixed buffer each.
 *
 * prev_out_ptr is what makes that test work, and the ROM is explicit about a
 * detail that reads like a slip: it is set to &r->input[+d->output], with the
 * index POSITIVE, while out_ptr two lines up is &r->input[-d->output]. The
 * bottom of the loop is "lw 0x18($s3) / sll 1 / addu $fp" at 0x801CA774 --
 * an addu, against the subu at 0x801CA5E0 that builds out_ptr from the same
 * two values. Both signs are in the ROM in plain sight, so this is the
 * original source's, not a recovery artefact.
 *
 * Two codegen facts this body settles, each by the instruction that would not
 * otherwise be there:
 *
 * The three tap coefficients are handed to aMix through a (u16) cast. Each of
 * the three blocks has a spare register-to-register move between the "lh" that
 * loads the s16 field and the "andi 0xFFFF" that masks it -- 0x801CA648,
 * 0x801CA6A8, 0x801CA744 -- and the branch above it tests the loaded value
 * while the mask reads the copy. That copy is the HImode conversion; passing
 * the field unconverted masks it in place and the function comes out three
 * instructions short.
 *
 * aDMEMMove's source field really is 24 bits, and this is the site that had
 * been read as evidence against it. The last aDMEMMove builds its w0 from a
 * register holding 0x800 through "sll 16 / srl 16" -- a bare zero-extension,
 * no mask -- where a 16-bit field gives "sll 16 / sra 16" and leaves the
 * function one word short of the ROM. The 24-bit mask is what lets combine
 * drop the sign half of the extension instead of the whole thing. Note the
 * same variable, `output`, folds to a plain "ori 0x800" in the gain aMix just
 * above, because that macro's field IS 16 bits: one variable, two widths, two
 * different lowerings, and the ROM has both. */
Acmd *alFxPull(void *filter, s16 *outp, s32 outCount, s32 sampleOffset, Acmd *p)
{
    Acmd     *ptr = p;
    ALFx     *r = (ALFx *)filter;
    ALFilter *source = r->filter.source;
    s16       i, buff1, buff2, input, output;
    s16      *in_ptr, *out_ptr, gain, *prev_out_ptr = 0;
    ALDelay  *d;

/* Line 75 and the file name, both read off the ROM: the assert pair at
 * 0x8010C5B0 is "EX"/"reverb.c" and the immediate at 0x801CA4E0 is 0x4B. The
 * directive has to sit inside the body -- at file scope cc1 turns it into a
 * .file that collides with the slot asm_processor's stripped copy holds. */
#line 75 "reverb.c"
    assert(source);
/* ...and back, so the next .ent re-announces the name the build is really
 * compiling. Only __FILE__ at the assert above reaches the output. */
#line 67 "build/lib/libultra/src/libaudio/reverb.stripped.c"

    ptr = (*source->handler)(source, outp, outCount, sampleOffset, p);

    input  = AL_AUX_L_OUT;
    output = AL_AUX_R_OUT;
    buff1  = AL_TEMP_0;
    buff2  = AL_TEMP_1;

    /* .707 of each aux channel, summed into the left one. 0xda83 and 0x5a82
     * are the ROM's own two gains, at 0x801CA51C and 0x801CA534. */
    aSetBuffer(ptr++, 0, AL_TEMP_0, AL_TEMP_0, outCount << 1);
    aMix(ptr++, 0, 0xda83, AL_AUX_L_OUT, input);
    aMix(ptr++, 0, 0x5a82, AL_AUX_R_OUT, input);

    ptr = _saveBuffer(r, r->input, input, outCount, ptr);
    aClearBuffer(ptr++, output, outCount << 1);

    for (i = 0; i < r->section_count; i++) {
        d = &r->delay[i];
#ifdef GLOVER_PORT
        /* Signed pointer index: N64 wraps modulo 2^32, LP64 would add the
         * zero-extended unsigned negative value (8 GiB off). */
        in_ptr  = &r->input[-(s32)d->input];
        out_ptr = &r->input[-(s32)d->output];
#else
        in_ptr  = &r->input[-d->input];
        out_ptr = &r->input[-d->output];
#endif

        if (in_ptr == prev_out_ptr) {
            gain  = buff2;
            buff2 = buff1;
            buff1 = gain;
        } else {
            ptr = _loadBuffer(r, in_ptr, buff1, outCount, ptr);
        }

        ptr = _loadOutputBuffer(r, d, buff2, outCount, ptr);

        if (d->ffcoef != 0) {
            aMix(ptr++, 0, (u16)d->ffcoef, buff1, buff2);
            /* Nothing downstream will touch buff2, so it can go back to the
             * line now. With a resampler or a low-pass it cannot: the one
             * moved the read point and the other has yet to run. */
            if (d->rs == 0 && d->lp == 0)
                ptr = _saveBuffer(r, out_ptr, buff2, outCount, ptr);
        }

        if (d->fbcoef != 0) {
            aMix(ptr++, 0, (u16)d->fbcoef, buff2, buff1);
            ptr = _saveBuffer(r, in_ptr, buff1, outCount, ptr);
        }

        if (d->lp)
            ptr = _filterBuffer(d->lp, buff2, outCount, ptr);

        if (d->rs == 0)
            ptr = _saveBuffer(r, out_ptr, buff2, outCount, ptr);

        if (d->gain)
            aMix(ptr++, 0, (u16)d->gain, buff2, output);

        prev_out_ptr = &r->input[d->output];
    }

    /* Advance the write head, wrapping when it passes the end of the line. */
    r->input += outCount;
    if (r->input > &r->base[r->length])
        r->input -= r->length;

    aDMEMMove(ptr++, output, AL_AUX_L_OUT, outCount << 1);

    return ptr;
}

/* Param handler. The only parameter this filter takes is its upstream filter;
 * everything else is ignored and the return is always 0. Anything that
 * configures the effect itself goes through alFxParamHdl instead. */
s32 alFxParam(void *filter, s32 paramID, void *param)
{
    ALFilter *f = (ALFilter *)filter;

    switch (paramID) {
        case AL_FILTER_SET_SOURCE:
            f->source = (ALFilter *)param;
            break;
    }
    return 0;
}

/* The effect's own parameter handler, reached through alFxParam's setParam
 * slot rather than through alFxParam itself.
 *
 * Tap parameters are packed into one id space: id 2 is tap 0's input address
 * and every further group of eight walks one tap along, so the id splits into
 * a tap index and a slot within that tap. The ROM's own arithmetic is
 * "(paramID - 2) / 8" and "(paramID - 2) % 8", and the bgez/addiu pair ahead
 * of the shift is just gcc rounding the signed divide toward zero. `param`
 * always points at an s32.
 *
 * The return is unconditionally 0; the eight slots are the jump table at
 * 0x8010C5C0, which is what fixes the numbering below at 0..7 with no gaps. */
#define FX_INPUT        0
#define FX_OUTPUT       1
#define FX_FBCOEF       2
#define FX_FFCOEF       3
#define FX_GAIN         4
#define FX_CHORUSRATE   5
#define FX_CHORUSDEPTH  6
#define FX_LPFILT       7

/* The chorus modulator runs over [-RANGE, RANGE]. */
#define RANGE 2.0

/* Hundredths of a cent to a log ratio: 120000/ln(2), so a depth given in
 * hundredths of a cent becomes a fraction of the tap's own length. */
#define CONVERT 173123.404906676

s32 alFxParamHdl(void *filter, s32 paramID, void *param)
{
    ALFx *f = (ALFx *)filter;
    s32   p = (paramID - 2) % 8;
    s32   s = (paramID - 2) / 8;
    s32   val = *(s32 *)param;

    switch (p) {
        case FX_INPUT:
            /* Both addresses are DMA endpoints, so they are forced to an
             * 8-byte boundary. */
            f->delay[s].input = (u32)val & 0xFFFFFFF8;
            break;
        case FX_OUTPUT:
            f->delay[s].output = (u32)val & 0xFFFFFFF8;
            break;
        case FX_FFCOEF:
            f->delay[s].ffcoef = (s16)val;
            break;
        case FX_FBCOEF:
            f->delay[s].fbcoef = (s16)val;
            break;
        case FX_GAIN:
            f->delay[s].gain = (s16)val;
            break;
        case FX_CHORUSRATE:
            /* val is in millihertz. One increment per output sample carries
             * the modulator across the whole range twice per cycle. */
            f->delay[s].rsinc = ((((f32)val) / 1000) * RANGE) /
                                alGlobals->drvr.outputRate;
            break;
        case FX_CHORUSDEPTH:
            f->delay[s].rsgain = (((f32)val) / CONVERT) *
                                 (f->delay[s].output - f->delay[s].input);
            break;
        case FX_LPFILT:
            if (f->delay[s].lp) {
                f->delay[s].lp->fc = (s16)val;
                _init_lpfilter(f->delay[s].lp);
            }
            break;
    }
    return 0;
}

/* Load one tap's output into `buff`, resampling it if the tap is chorused.
 *
 * Without a resampler this is a straight read of the delay line at
 * -d->output. With one, the read point is modulated: _doModFunc returns a
 * signed offset in samples, which is turned into a pitch ratio against the
 * tap's own length, quantised to the resampler's 1/32768 resolution, and used
 * to decide how many source samples this frame needs. rsdelta tracks how far
 * the read point has drifted from where it started, and the resampler's own
 * delta carries the fractional sample across frames.
 *
 * ramalign is the number of samples the read has to back up by to reach an
 * 8-byte boundary; those extra samples are loaded and then skipped by starting
 * the resampler's input that far in. */
Acmd *_loadOutputBuffer(ALFx *r, ALDelay *d, s32 buff, s32 incount, Acmd *p)
{
    Acmd *ptr = p;
    s32   ratio, count, rbuff = AL_TEMP_2;
    s16  *out_ptr;
    f32   fincount, fratio, delta;
    s32   ramalign = 0, length;
    static f32 val = 0.0, lastval = -10.0;
    static f32 blob = 0;

    if (d->rs) {
        length = d->output - d->input;
        delta = _doModFunc(d, incount);

        /* Turn the sample offset into a pitch ratio and quantise it to what
         * the microcode can actually represent. */
        delta /= length;
        delta = (s32)(delta * UNITY_PITCH);
        delta = delta / UNITY_PITCH;
        fratio = 1.0 - delta;

        fincount = d->rs->delta + (fratio * (f32)incount);
        count = (s32)fincount;
        d->rs->delta = fincount - (f32)count;

#ifdef GLOVER_PORT
        out_ptr = &r->input[-((s32)(d->output - d->rsdelta))];
#else
        out_ptr = &r->input[-(d->output - d->rsdelta)];
#endif
        ramalign = ((s32)out_ptr & 0x7) >> 1;

        ptr = _loadBuffer(r, out_ptr - ramalign, rbuff, count + ramalign, ptr);

        ratio = (s32)(fratio * UNITY_PITCH);
        aSetBuffer(ptr++, 0, rbuff + (ramalign << 1), buff, incount << 1);
        aResample(ptr++, d->rs->first, ratio, osVirtualToPhysical(d->rs->state));

        d->rs->first = 0;
        d->rsdelta += count - incount;
    } else {
#ifdef GLOVER_PORT
        out_ptr = &r->input[-(s32)d->output];
#else
        out_ptr = &r->input[-d->output];
#endif
        ptr = _loadBuffer(r, out_ptr, buff, incount, ptr);
    }

    return ptr;
}

/* Read `count` samples out of the DRAM delay line at `curr_ptr` into the DMEM
 * buffer `buff`. curr_ptr is forced back inside the line if it has run below
 * the base, and a read that would run off the end is split in two and wrapped.
 * The trailing aSetBuffer restores the count for whatever comes next. */
Acmd *_loadBuffer(ALFx *r, s16 *curr_ptr, s32 buff, s32 count, Acmd *p)
{
    Acmd *ptr = p;
    s32   after_end, before_end;
    s16  *updated_ptr, *delay_end;

    delay_end = &r->base[r->length];

    if (curr_ptr < r->base)
        curr_ptr += r->length;
    updated_ptr = curr_ptr + count;

    if (updated_ptr > delay_end) {
        after_end = updated_ptr - delay_end;
        before_end = delay_end - curr_ptr;

        aSetBuffer(ptr++, 0, buff, 0, before_end << 1);
        aLoadBuffer(ptr++, osVirtualToPhysical(curr_ptr));
        aSetBuffer(ptr++, 0, buff + (before_end << 1), 0, after_end << 1);
        aLoadBuffer(ptr++, osVirtualToPhysical(r->base));
    } else {
        aSetBuffer(ptr++, 0, buff, 0, count << 1);
        aLoadBuffer(ptr++, osVirtualToPhysical(curr_ptr));
    }

    aSetBuffer(ptr++, 0, 0, 0, count << 1);

    return ptr;
}

/* The mirror image: write `count` samples from DMEM back into the delay line,
 * wrapping the same way. Note the trailing aSetBuffer is inside the wrapping
 * arm here, not after the if -- that asymmetry with _loadBuffer above is the
 * ROM's, and it is what the two functions' identical 92-instruction lengths
 * come out of. */
Acmd *_saveBuffer(ALFx *r, s16 *curr_ptr, s32 buff, s32 count, Acmd *p)
{
    Acmd *ptr = p;
    s32   after_end, before_end;
    s16  *updated_ptr, *delay_end;

    delay_end = &r->base[r->length];

    if (curr_ptr < r->base)
        curr_ptr += r->length;
    updated_ptr = curr_ptr + count;

    if (updated_ptr > delay_end) {
        after_end = updated_ptr - delay_end;
        before_end = delay_end - curr_ptr;

        aSetBuffer(ptr++, 0, 0, buff, before_end << 1);
        aSaveBuffer(ptr++, osVirtualToPhysical(curr_ptr));
        aSetBuffer(ptr++, 0, 0, buff + (before_end << 1), after_end << 1);
        aSaveBuffer(ptr++, osVirtualToPhysical(r->base));
        aSetBuffer(ptr++, 0, 0, 0, count << 1);
    } else {
        aSetBuffer(ptr++, 0, 0, buff, count << 1);
        aSaveBuffer(ptr++, osVirtualToPhysical(curr_ptr));
    }

    return ptr;
}

/* Emit the three-packet sequence that runs one tap's one-pole low-pass filter
 * in place over `count` samples at DMEM address `buff`, and return the packet
 * pointer past them. `first` is the ucode's "reload the filter state" flag, set
 * by whoever last changed the coefficients and cleared here once the ucode has
 * been told to honour it.
 *
 * Note fgain, not fc: the ROM's "lhu 0x2(lp)" is a real s16 field at +0x02 and
 * not a narrowed load of the 32-bit field at +0x00. tools/MATCHING_GUIDE.md
 * claims the opposite for this site; the two spellings are indistinguishable
 * here because _SHIFTL masks to 16 bits either way, but ALLowPass really does
 * carry fc and fgain as two adjacent halfwords and only fgain is a gain. */
Acmd *_filterBuffer(ALLowPass *lp, s32 buff, s32 count, Acmd *p)
{
    Acmd *ptr = p;

    aSetBuffer(ptr++, 0, buff, buff, count << 1);
    aLoadADPCM(ptr++, 32, osVirtualToPhysical(lp->fcvec.fccoef));
    aPoleFilter(ptr++, lp->first, lp->fgain, osVirtualToPhysical(lp->fstate));
    lp->first = 0;

    return ptr;
}

/* Advance one tap's chorus modulator by `count` samples and return how far
 * back the read pointer should be pulled, in samples.
 *
 * rsval carries a bipolar sawtooth that wraps once it passes +RANGE; folding
 * its sign turns that into a triangle over [0, RANGE], and taking off half the
 * range recentres it on zero. rsgain is the depth, in samples, so the result
 * is already in the units _loadOutputBuffer wants.
 *
 * The two stores to rsval are the two arms of the wrap's conditional
 * expression; cc1 puts one of them in each of the following branches' delay
 * slots, which is why the ROM stores the field twice. */
f32 _doModFunc(ALDelay *d, s32 count)
{
    f32 val;

    d->rsval += d->rsinc * count;
    d->rsval = (d->rsval > RANGE) ? d->rsval - (RANGE * 2) : d->rsval;

    val = d->rsval;
    val = (val < 0) ? -val : val;
    val -= RANGE / 2;

    return d->rsgain * val;
}

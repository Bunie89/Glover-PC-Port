/* load.c -- libaudio's wave loader: the filter stage that fetches sample data
 * out of DRAM and, for ADPCM waves, hands the RSP the commands that decode it.
 * vram 0x801C86E0-0x801C91E4, four functions, all four C here.
 *
 * Boundary evidence. Both seams are real pads, in a region where functions are
 * only 4-aligned:
 *   lower  0x801C86DC is one zero word, and the "jr $ra" above it at
 *          0x801C86D4 has a filled delay slot ("addiu $sp, $sp, 0x18"), so the
 *          zero word is padding and not a function tail. It takes drvrnew.c's
 *          alSaveNew, which ends at 0x801C86DC, up to the 16-byte line.
 *   upper  0x801C91E4, 0x801C91E8 and 0x801C91EC are three zero words, and
 *          again the "jr $ra" at 0x801C91DC has a filled delay slot. 12 bytes
 *          of pad up to auxbus.c at the 16-aligned 0x801C91F0.
 *
 * The object is fixed as one translation unit by alLoadNew, at 0x801C84A4 in
 * drvrnew.c: it hands alFilterNew the pair (0x801C86E0, 0x801C8EC0) as this
 * filter's (handler, setParam), and alLoadParam at 0x801C8EC0 in turn stores
 * 0x801C86E0 and 0x801C8B24 into the filter header depending on the wavetable's
 * compression type. So the four functions are the ADPCM puller, the raw-16
 * puller, their shared parameter handler and the decode helper both pullers
 * call -- one file, and the file's name is the reference decompilations'
 * (decompals/ultralib, ninjagirl/libreultra) audio/load.c, which holds exactly
 * these four in exactly this order.
 *
 * What the ROM proved that was not already in the tree:
 *
 *  * ALLoadFilter's real layout, 0x48 bytes exactly -- the size alSynNew's
 *    PVoice arithmetic already pinned. Every offset is justified beside the
 *    field in synthInternals.h.
 *
 *  * Three abi.h command fields are 24 bits wide, not 16. aLoadADPCM's count
 *    (0x801C8734), aClearBuffer's DMEM address (0x801C8AE4, 0x801C8E88) and
 *    aDMEMMove's source address (0x801C8948, 0x801C8D20) are all masked with
 *    "lui 0xFF / ori 0xFFFF / and", i.e. 0x00FFFFFF. reverb.c could not see
 *    this because every one of its uses passes a constant.
 *
 *  * This object converts KSEG0 addresses to physical ones INLINE, with
 *    "and 0x1FFFFFFF" (0x801C8760, 0x801C9144, 0x801C91AC), where save.c and
 *    reverb.c call osVirtualToPhysical. So load.c spells the conversion as a
 *    macro; K0_TO_PHYS is the SDK's name for it.
 *
 *  * The object at 0x801CB2D0, carved as lib/libultra/src/libaudio/copy.c and still named
 *    func_801CB2D0, is libaudio's alCopy: alLoadParam calls it with
 *    (&loop->state, f->lstate, 0x20) to seed the ucode's loop state block.
 *    That is the only call to it from this library.
 *
 *  * The 0x38E38E39 magic at 0x801C89C4 and 0x801C8F24 is gcc's reciprocal for
 *    a signed divide by 9, the ADPCM frame size in bytes: alLoadParam uses it
 *    to round a wavetable's length down to a whole number of frames, and
 *    alAdpcmPull uses it to turn a byte overrun back into a frame count.
 *
 *  * gcc 2.7 keeps "2 * a * b * 8" as shift/mult/shift rather than folding the
 *    constants into one multiply by 16 -- alLoadParam's bookSize at 0x801C8F5C
 *    is "sll 1", "mult", "sll 3". The shift lands on the SECOND field loaded
 *    (npredictors, +0x04) even though the source multiplies order by 2 first,
 *    which is worth knowing before reading an operand order off a mult.
 *
 * The library was built with asserts on (see save.c), but load.c holds none,
 * so this object contributes no .rodata at all -- no strings, no pools, and no
 * jump tables: both switches are short enough that cc1 emitted compare chains.
 */
#include "synthInternals.h"

#ifndef MIN
#   define MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif

/* The ADPCM frame, as this object counts it: 16 samples packed into 9 bytes.
 * ADPCMFSIZE and ADPCMVSIZE are the ucode's and live in abi.h; the frame's
 * byte size and the log2 of its sample count are load.c's own. 9 is the
 * "sll 3 / addu" pair at 0x801C87C4 and the 0x38E38E39 reciprocal (a signed
 * divide by 9) at 0x801C89C4 and 0x801C8F24; 4 is every ">> 4", "& 0xf" and
 * "addiu 0xF" in alAdpcmPull. */
#define ADPCMFBYTES      9
#define LFSAMPLES        4

#ifdef GLOVER_PORT
/* Host sample addresses are native ptrdiff-sized integers. */
typedef uintptr_t LoadAddr;
#define LOAD_ADDR(x) ((uintptr_t)(x))
#else
typedef s32 LoadAddr;
#define LOAD_ADDR(x) (s32)(x)
#endif

/* One line, and it must stay one line: asm_processor takes the first top-level
 * line that looks like a declarator for the definition and only recognises a
 * prototype by the semicolon ending that same line. */
static Acmd *_decodeChunk(Acmd *ptr, ALLoadFilter *f, s32 tsam, s32 nbytes, s16 outp, s16 inp, u32 flags);

/* Pull one frame of ADPCM. The wave is decoded straight into the caller's DMEM
 * buffer; *outp is advanced past the partial frame at the head so the stage
 * downstream reads from the first whole sample.
 *
 * `looped` is the interesting half: when the frame would run past loop.end and
 * the loop still has repeats left, the function decodes up to the loop point,
 * rewinds memin/sample to loop.start, and then decodes the remainder one loop
 * at a time, splicing each piece into place with an aDMEMMove. Everything
 * after the loop is the unlooped path, which is what runs almost always. */
Acmd *alAdpcmPull(void *filter, s16 *outp, s32 outCount, s32 sampleOffset, Acmd *p)
{
    Acmd *ptr = p;
    s16   inp;
    s32   tsam;
    s32   nframes;
    s32   nbytes;
    s32   overFlow;
    s32   startZero;
    s32   nOver;
    s32   nSam;
    s32   op;
    s32   nLeft;
    s32   bEnd;
    s32   decoded = 0;
    s32   looped = 0;

    ALLoadFilter *f = (ALLoadFilter *)filter;

    if (outCount == 0)
        return ptr;

    inp = AL_DECODER_IN;
    aLoadADPCM(ptr++, f->bookSize,
               K0_TO_PHYS(f->table->waveInfo.adpcmWave.book->book));

    looped = (outCount + f->sample > f->loop.end) && (f->loop.count != 0);
    if (looped)
        nSam = f->loop.end - f->sample;
    else
        nSam = outCount;

    /* Samples already sitting in the last frame the ucode decoded; only the
     * remainder has to be fetched. */
    if (f->lastsam)
        nLeft = ADPCMFSIZE - f->lastsam;
    else
        nLeft = 0;
    tsam = nSam - nLeft;
    if (tsam < 0)
        tsam = 0;

    nframes = (tsam + ADPCMFSIZE - 1) >> LFSAMPLES;
    nbytes = nframes * ADPCMFBYTES;

    if (looped) {
        ptr = _decodeChunk(ptr, f, tsam, nbytes, *outp, inp, f->first);

        /* Hand the next stage a pointer past the partial head frame. */
        if (f->lastsam)
            *outp += (f->lastsam << 1);
        else
            *outp += (ADPCMFSIZE << 1);

        /* Rewind the read state to the loop point. */
        f->lastsam = f->loop.start & 0xf;
        f->memin = LOAD_ADDR(f->table->base) +
                   ADPCMFBYTES * ((s32)(f->loop.start >> LFSAMPLES) + 1);
        f->sample = f->loop.start;

        bEnd = *outp;
        while (outCount > nSam) {
            outCount -= nSam;

            /* Decode the next pass into free DMEM past the end of the last
             * one, rounded up to a 32-byte line. */
            op = (bEnd + ((nframes + 1) << (LFSAMPLES + 1))) & ~0x1f;

            bEnd += (nSam << 1);

            /* -1 means loop forever. */
            if ((f->loop.count != -1) && (f->loop.count != 0))
                f->loop.count--;

            nSam = MIN(outCount, f->loop.end - f->loop.start);
            tsam = nSam - ADPCMFSIZE + f->lastsam;
            if (tsam < 0)
                tsam = 0;
            nframes = (tsam + ADPCMFSIZE - 1) >> LFSAMPLES;
            nbytes = nframes * ADPCMFBYTES;
            ptr = _decodeChunk(ptr, f, tsam, nbytes, op, inp, f->first | A_LOOP);

            /* Butt the new pass against the end of the previous one. */
            aDMEMMove(ptr++, op + (f->lastsam << 1), bEnd, nSam << 1);
        }

        f->lastsam = (outCount + f->lastsam) & 0xf;
        f->sample += outCount;
        f->memin += ADPCMFBYTES * nframes;
        return ptr;
    }

    /* The unlooped path. */
    nSam = nframes << LFSAMPLES;

    /* Bytes this frame would read past the end of the bitstream. */
    overFlow = f->memin + nbytes - (LOAD_ADDR(f->table->base) + f->table->len);
    if (overFlow < 0)
        overFlow = 0;
    nOver = (overFlow / ADPCMFBYTES) << LFSAMPLES;
    if (nOver > nSam + nLeft)
        nOver = nSam + nLeft;

    nbytes -= overFlow;

    if ((nOver - (nOver & 0xf)) < outCount) {
        decoded = 1;
        ptr = _decodeChunk(ptr, f, nSam - nOver, nbytes, *outp, inp, f->first);

        if (f->lastsam)
            *outp += (f->lastsam << 1);
        else
            *outp += (ADPCMFSIZE << 1);

        f->lastsam = (outCount + f->lastsam) & 0xf;
        f->sample += outCount;
        f->memin += ADPCMFBYTES * nframes;
    } else {
        f->lastsam = 0;
        f->memin += ADPCMFBYTES * nframes;
    }

    /* Zero whatever ran off the end of the wave. */
    if (nOver) {
        f->lastsam = 0;
        if (decoded)
            startZero = (nLeft + nSam - nOver) << 1;
        else
            startZero = 0;
        aClearBuffer(ptr++, startZero + *outp, nOver << 1);
    }

    return ptr;
}

/* The same job for an uncompressed 16-bit wave, which needs no decoder: the
 * samples go straight from DRAM into DMEM. The loop handling is the same shape
 * as alAdpcmPull's, minus the frame arithmetic; the only wrinkle is that both
 * ends of a DMA have to be 8-byte aligned, so each pass over-reads by the DRAM
 * misalignment and the pieces are spliced with an aDMEMMove when either end
 * needed padding. */
Acmd *alRaw16Pull(void *filter, s16 *outp, s32 outCount, s32 sampleOffset, Acmd *p)
{
    Acmd *ptr = p;
    s32   nbytes;
    LoadAddr dramLoc;
    s32   dramAlign;
    s32   dmemAlign;
    s32   overFlow;
    s32   startZero;
    s32   nSam;
    s32   op;

    ALLoadFilter *f = (ALLoadFilter *)filter;

    if (outCount == 0)
        return ptr;

    if ((outCount + f->sample > f->loop.end) && (f->loop.count != 0)) {
        nSam = f->loop.end - f->sample;
        nbytes = nSam << 1;
        if (nSam > 0) {
            dramLoc = (*f->dma)(f->memin, nbytes, f->dmaState);

            /* Load enough to cover the 8-byte alignment at both ends. */
            dramAlign = dramLoc & 0x7;
            nbytes += dramAlign;
            aSetBuffer(ptr++, 0, *outp, 0, nbytes + 8 - (nbytes & 0x7));
            aLoadBuffer(ptr++, dramLoc - dramAlign);
        } else {
            dramAlign = 0;
        }

        *outp += dramAlign;

        f->memin = LOAD_ADDR(f->table->base) + (f->loop.start << 1);
        f->sample = f->loop.start;
        op = *outp;

        while (outCount > nSam) {
            op += (nSam << 1);
            outCount -= nSam;

            /* -1 means loop forever. */
            if ((f->loop.count != -1) && (f->loop.count != 0))
                f->loop.count--;

            nSam = MIN(outCount, f->loop.end - f->loop.start);
            nbytes = nSam << 1;

            dramLoc = (*f->dma)(f->memin, nbytes, f->dmaState);

            dramAlign = dramLoc & 0x7;
            nbytes += dramAlign;
            if (op & 0x7)
                dmemAlign = 8 - (op & 0x7);
            else
                dmemAlign = 0;

            aSetBuffer(ptr++, 0, op + dmemAlign, 0, nbytes + 8 - (nbytes & 0x7));
            aLoadBuffer(ptr++, dramLoc - dramAlign);

            /* Only needed when one of the two ends had to be padded. */
            if (dramAlign || dmemAlign)
                aDMEMMove(ptr++, op + dramAlign + dmemAlign, op, nSam << 1);
        }

        f->sample += outCount;
        f->memin += (outCount << 1);

        return ptr;
    }

    /* The unlooped path. overFlow is how far past the end of the wave this
     * frame would read. */
    nbytes = outCount << 1;
    overFlow = f->memin + nbytes - (LOAD_ADDR(f->table->base) + f->table->len);
    if (overFlow < 0)
        overFlow = 0;
    if (overFlow > nbytes)
        overFlow = nbytes;

    if (overFlow < nbytes) {
        if (outCount > 0) {
            nbytes -= overFlow;
            dramLoc = (*f->dma)(f->memin, nbytes, f->dmaState);

            dramAlign = dramLoc & 0x7;
            nbytes += dramAlign;
            aSetBuffer(ptr++, 0, *outp, 0, nbytes + 8 - (nbytes & 0x7));
            aLoadBuffer(ptr++, dramLoc - dramAlign);
        } else {
            dramAlign = 0;
        }
        *outp += dramAlign;

        f->sample += outCount;
        f->memin += outCount << 1;
    } else {
        f->memin += outCount << 1;
    }

    /* Zero whatever ran off the end of the wave. */
    if (overFlow) {
        startZero = (outCount << 1) - overFlow;
        if (startZero < 0)
            startZero = 0;
        aClearBuffer(ptr++, startZero + *outp, overFlow);
    }

    return ptr;
}

/* The parameter handler both pullers share. Only two ids reach it: the one
 * that hands the filter a wavetable -- which is also where the ADPCM/raw16
 * choice is made, by storing the matching puller into the filter header -- and
 * the one that rewinds the filter to the start of the wave. Every other id is
 * ignored, and the function returns nothing: the ROM's epilogue does not touch
 * $v0, so the SDK's s32 return type is declared but never produced. */
s32 alLoadParam(void *filter, s32 paramID, void *param)
{
    ALLoadFilter *a = (ALLoadFilter *)filter;
    ALFilter     *f = (ALFilter *)filter;

    switch (paramID) {
        case AL_FILTER_SET_WAVETABLE:
            a->table = (ALWaveTable *)param;
            a->memin = LOAD_ADDR(a->table->base);
            a->sample = 0;
            switch (a->table->type) {
                case AL_ADPCM_WAVE:
                    f->handler = alAdpcmPull;

                    /* Round the length down to a whole number of frames. */
                    a->table->len =
                        ADPCMFBYTES * ((s32)(a->table->len / ADPCMFBYTES));

                    a->bookSize =
                        2 * a->table->waveInfo.adpcmWave.book->order *
                        a->table->waveInfo.adpcmWave.book->npredictors *
                        ADPCMVSIZE;
                    if (a->table->waveInfo.adpcmWave.loop) {
                        a->loop.start = a->table->waveInfo.adpcmWave.loop->start;
                        a->loop.end = a->table->waveInfo.adpcmWave.loop->end;
                        a->loop.count = a->table->waveInfo.adpcmWave.loop->count;
                        alCopy(a->table->waveInfo.adpcmWave.loop->state,
                                      a->lstate, sizeof(ADPCM_STATE));
                    } else {
                        a->loop.start = a->loop.end = a->loop.count = 0;
                    }
                    break;

                case AL_RAW16_WAVE:
                    f->handler = alRaw16Pull;
                    if (a->table->waveInfo.rawWave.loop) {
                        a->loop.start = a->table->waveInfo.rawWave.loop->start;
                        a->loop.end = a->table->waveInfo.rawWave.loop->end;
                        a->loop.count = a->table->waveInfo.rawWave.loop->count;
                    } else {
                        a->loop.start = a->loop.end = a->loop.count = 0;
                    }
                    break;

                default:
                    break;
            }
            break;

        case AL_FILTER_RESET:
            a->lastsam = 0;
            a->first = 1;
            a->sample = 0;

            /* table starts out null, so it has to be checked before the loop
             * info is read back out of it. */
            if (a->table) {
                a->memin = LOAD_ADDR(a->table->base);
                if (a->table->type == AL_ADPCM_WAVE) {
                    if (a->table->waveInfo.adpcmWave.loop)
                        a->loop.count =
                            a->table->waveInfo.adpcmWave.loop->count;
                } else if (a->table->type == AL_RAW16_WAVE) {
                    if (a->table->waveInfo.rawWave.loop)
                        a->loop.count = a->table->waveInfo.rawWave.loop->count;
                }
            }
            break;

        default:
            break;
    }
}

/* Emit the commands for one contiguous run of ADPCM: the DMA and its buffer
 * setup when there is anything to fetch, the loop-state reload when the caller
 * asked for one, and the decode itself. `inp` is where the compressed
 * bitstream lands in DMEM, `outp` where the decoded samples go. */
static Acmd *_decodeChunk(Acmd *ptr, ALLoadFilter *f, s32 tsam, s32 nbytes,
                          s16 outp, s16 inp, u32 flags)
{
    s32 dramAlign;
    LoadAddr dramLoc;

    if (nbytes > 0) {
        dramLoc = (*f->dma)(f->memin, nbytes, f->dmaState);

        /* Load enough to cover the 8-byte alignment at both ends. */
        dramAlign = dramLoc & 0x7;
        nbytes += dramAlign;
        aSetBuffer(ptr++, 0, inp, 0, nbytes + 8 - (nbytes & 0x7));
        aLoadBuffer(ptr++, dramLoc - dramAlign);
    } else {
        dramAlign = 0;
    }

    if (flags & A_LOOP) {
        aSetLoop(ptr++, K0_TO_PHYS(f->lstate));
    }

    aSetBuffer(ptr++, 0, inp + dramAlign, outp, tsam << 1);
    aADPCMdec(ptr++, flags, K0_TO_PHYS(f->state));
    f->first = 0;

    return ptr;
}

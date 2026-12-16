/* gu/sinf.c -- the single-precision sine of the SDK's gu library, vram
 * 0x801C6000-0x801C61A0. One function, which is the whole object.
 *
 * THE REGION MAP HAD THIS THE WRONG WAY ROUND; see the note in gu/cosf.c.
 * This is the sine: it has the small-argument early exit that only sin has
 * (|x| < 2^-12 returns x unchanged, the "slti 0xE6 / bnez" at 0x801C6018), it
 * has a second early exit for |x| < 1.5 that skips reduction entirely, and it
 * does NOT take the absolute value of its argument, because sin is odd and the
 * polynomial handles the sign itself.
 *
 * Reduction is Cody and Waite as in cosf, with no half-period shift:
 * n = ROUND(x/pi), then x - n*pi against a two-word pi, then the same odd
 * minimax polynomial, negated when n is odd. P[0] is 1.0 and is never loaded.
 *
 * .rodata: this object owns 0x8010C310-0x8010C368, 88 bytes, laid out exactly
 * as cosf's is -- the statics in declaration order, then the assembler's two
 * undeduplicated copies of 0.5 for the ROUND macro's two arms. The eight zero
 * bytes the ROM has at 0x8010C368 are the next object's alignment and are not
 * emitted here. The run's position between gu/perspective.c's below and the
 * next object's above matches this object's position in .text.
 *
 * Boundaries. Below: the 4-byte pad at 0x801C5FFC, a proof. Above: flush on
 * 0x801C61A0, where gu/translate.c begins -- a flush bet, corroborated by the
 * .rodata split.
 *
 * ONE NOP IN THIS FUNCTION IS NOT cc1's. At 0x801C6024 the ROM separates the
 * branch delay slot "cvt.d.s $f6,$f12" from "mul.d $f4,$f6,$f6" with a nop
 * that GNU as does not emit. It is the period assembler's multiply hazard
 * reaching across a filled delay slot -- 3 of 3 such sites above 0x801C4030
 * carry the nop and 0 of 83 below 0x801BB6A0 do. fixup_asm.py reproduces it
 * under --sdk; see the note on pass 1b2 there.
 */
#include "guint.h"

static const du P[] = {
    DU_INIT(0x3ff00000, 0x00000000),
    DU_INIT(0xbfc55554, 0xbc83656d),
    DU_INIT(0x3f8110ed, 0x3804c2a0),
    DU_INIT(0xbf29f6ff, 0xeea56814),
    DU_INIT(0x3ec5dbdf, 0x0e314bfe),
};

static const du rpi = DU_INIT(0x3fd45f30, 0x6dc9c883);
static const du pihi = DU_INIT(0x400921fb, 0x50000000);
static const du pilo = DU_INIT(0x3e6110b4, 0x611a6263);
static const fu zero = { 0x00000000 };

f32 sinf(f32 x) {
    f64 dx, xsq, poly;
    f64 dn;
    s32 n;
    f64 result;
    s32 ix, xpt;

    ix = *(s32 *)&x;
    xpt = (ix >> 22);
    xpt &= 0x1ff;

    /* xpt is the exponent plus the top mantissa bit. */
    if (xpt < 0xff) {
        /* |x| < 1.5, already inside the polynomial's interval. */
        dx = x;

        if (xpt >= 0xe6) {
            /* |x| >= 2^-12, so the polynomial is worth evaluating. */
            xsq = dx * dx;

            poly = ((P[4].d * xsq + P[3].d) * xsq + P[2].d) * xsq + P[1].d;

            result = dx + (dx * xsq) * poly;

            return (f32)result;
        }

        return x;
    }

    if (xpt < 0x136) {
        /* |x| < 2^28, so the reduction below cannot lose every bit. */
        dx = x;

        dn = dx * rpi.d;

        n = ROUND(dn);
        dn = n;

        dx = dx - dn * pihi.d;
        dx = dx - dn * pilo.d;

        xsq = dx * dx;

        poly = ((P[4].d * xsq + P[3].d) * xsq + P[2].d) * xsq + P[1].d;

        result = dx + (dx * xsq) * poly;

        if ((n & 1) == 0) {
            return (f32)result;
        }

        return -(f32)result;
    }

    if (x != x) {
        return __libm_qnan_f;
    }

    return zero.f;
}

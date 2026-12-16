/* gu/cosf.c -- the single-precision cosine of the SDK's gu library, vram
 * 0x801C4040-0x801C4190. One function, which is the whole object.
 *
 * THE REGION MAP HAD THIS THE WRONG WAY ROUND. notes/SDK_REGION_MAP.md lists
 * 0x801C4040 as sinf and 0x801C6000 as cosf; the ROM says the opposite. The
 * function here starts with fabs(x) ("mtc1 $zero,$f0 / c.lt.s 0,x / bc1t /
 * mov.s / neg.s" at 0x801C405C) and adds a half before rounding, then takes it
 * off again -- that is cos's shift of the argument by pi/2, and taking the
 * absolute value is only valid for an even function. It also has no
 * small-argument early exit, where 0x801C6000 does (sin x ~ x near zero; there
 * is no such shortcut for cos). Corrected in the map.
 *
 * Argument reduction is Cody-and-Waite in double: n = ROUND(x/pi + 1/2), then
 * x - (n - 1/2)*pi evaluated as a two-word pi so the subtraction stays exact,
 * then the odd minimax polynomial. P[0] is 1.0 and is never loaded; it is in
 * the ROM because the array is declared with it.
 *
 * .rodata: this object owns 0x8010C210-0x8010C268, 88 bytes, which is the
 * declaration order of the statics below (P[5], rpi, pihi, pilo, zero) and
 * then the assembler's own pool -- the two copies of 0.5, one for the "+ 0.5"
 * and one for the "- 0.5", undeduplicated as that assembler always leaves
 * them. The eight zero bytes the ROM has at 0x8010C268 are the original
 * linker's fill up to gu/libm_vals.s's 16-byte line, emitted as this object's
 * trailing .align (--pad-rodata16), as for every SDK run here. The run's start is
 * 16-aligned, its position is between nothing below and libm_vals above, and
 * its order matches this object's position in .text -- rodata ordering assigns
 * it here.
 *
 * __libm_qnan_f at 0x8010C270 is a different object, gu/libm_vals.s: four
 * bytes on their own 16-byte boundary with twelve of padding after.
 *
 * Boundaries. Below: the 8-byte pad at 0x801C4038 that ends gu/sqrtf.s, a
 * proof. Above: flush on 0x801C4190, where gu/lookat.c begins -- a flush bet,
 * corroborated by the .rodata split (nothing above 0x801C4190 touches this
 * object's run and nothing below touches lookat.c's at 0x8010C280).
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

f32 cosf(f32 x) {
    f32 absx;
    f64 dx, xsq, poly;
    f64 dn;
    s32 n;
    f64 result;
    s32 ix, xpt;

    ix = *(s32 *)&x;
    xpt = (ix >> 22);
    xpt &= 0x1ff;

    /* xpt is the exponent plus the top mantissa bit. */
    if (xpt < 0x136) {
        /* |x| < 2^28, so the reduction below cannot lose every bit. */
        absx = ABS(x);

        dx = absx;

        dn = dx * rpi.d + 0.5;
        n = ROUND(dn);
        dn = n;

        dn -= 0.5;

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

#ifndef _GU_INT_H_
#define _GU_INT_H_

/* Internals shared by the gu library's objects.
 *
 * The two unions are what let the trig objects at 0x801C4040 (cosf) and
 * 0x801C6000 (sinf) spell their coefficients as exact bit patterns: the ROM's
 * pool holds the minimax polynomial to the last mantissa bit, and writing the
 * decimal back would not round-trip. Each one is read only through its .d/.f
 * member, so the union costs no code.
 *
 * ROUND and ABS are read straight off the ROM. ROUND is the sign-dependent
 * "add or subtract a half, then truncate" that cosf emits as
 * "c.le.d 0.0,dn / bc1fl / sub.d / add.d / trunc.w.d" -- the branch-likely and
 * the shared 0.5 in one register are the macro's two uses of the same constant.
 * ABS is the ternary the same object emits as "mtc1 $zero,$f0 / c.lt.s 0,x /
 * bc1t / mov.s / neg.s", a conditional move written out, not a call to fabsf.
 */

#include "common.h"
#include <PR/gu.h>

typedef union {
    struct {
        u32 hi;
        u32 lo;
    } word;
    f64 d;
} du;

/* The trig tables spell doubles as (hi, lo) 32-bit words in N64 byte order.
 * The host is little-endian, so the union's two u32 words meet in the
 * opposite memory order; swap the initializer pair on the port.  Only .d is
 * read, so the member names remain documentation. */
#ifdef GLOVER_PORT
#define DU_INIT(hi, lo) { (lo), (hi) }
#else
#define DU_INIT(hi, lo) { (hi), (lo) }
#endif

typedef union {
    u32 i;
    f32 f;
} fu;

#define ROUND(d) (s32)(((d) >= 0.0) ? ((d) + 0.5) : ((d) - 0.5))
#define ABS(d) ((d) > 0) ? (d) : -(d)

/* The float matrix type, named as the reference's guint.h names it. Same type
 * as MtxF above, same as the f32 mf[4][4] the landed objects spell inline;
 * gu/lookathil.c is the first to want the name. */
typedef f32 Matrix[4][4];

/* The ROM's fixed-point conversions. guMtxF2L scales by 65536 and truncates;
 * guMtxL2F multiplies by the reciprocal, which is why 0x47800000 and
 * 0x37800000 appear as inline lui/mtc1 pairs rather than pooled constants. */
#define FTOFIX32(x) ((s32)((x) * 65536.0f))
#define FIX32TOF(x) ((f32)(x) * (1.0f / 65536.0f))

extern f32 __libm_qnan_f;

#endif /* _GU_INT_H_ */

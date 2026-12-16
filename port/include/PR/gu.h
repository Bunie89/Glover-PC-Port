#ifndef _PR_GU_H_
#define _PR_GU_H_

/* Types and prototypes for the N64 SDK's gu (graphics utility) library, the
 * objects at vram 0x801C4030-0x801C6270.
 *
 * Recovered from the ROM, not transcribed: every signature below is fixed by
 * the calling sequence of the object that implements it plus the argument
 * registers its callers load. The names are the library's published interface.
 * The RSP's types the library fills (Mtx, Light, LookAt, Hilite) are the
 * SDK's in PR/gbi.h.
 */

#include "common.h"
#include "PR/gbi.h"

typedef f32 MtxF[4][4];

/* The clamped byte store, spelled as the reference does. The ROM shows the
 * MIN shape exactly: v = 0x7F executes unconditionally (it rides the branch's
 * delay slot at 0x801C4F48), overwritten by (s32)(x*128.0f) when the c.lt.s
 * against the inline 127.0f (lui 0x42FE) is true. The & 0xff emits no
 * instruction: every consumer is an sb. */
#define FTOFRAC8(x) ((int)MIN(((x) * (128.0f)), 127.0f) & 0xff)

extern f32 sqrtf(f32 x);
extern f32 sinf(f32 x);
extern f32 cosf(f32 x);

extern void guMtxIdent(Mtx *m);
extern void guMtxIdentF(f32 mf[4][4]);
extern void guMtxF2L(f32 mf[4][4], Mtx *m);
extern void guMtxL2F(f32 mf[4][4], Mtx *m);

extern void guMtxCatF(f32 m[4][4], f32 n[4][4], f32 res[4][4]);
extern void guMtxCatL(Mtx *m, Mtx *n, Mtx *res);
extern void guMtxXFMF(f32 m[4][4], f32 x, f32 y, f32 z, f32 *ox, f32 *oy,
                      f32 *oz);
extern void guMtxXFML(Mtx *m, f32 x, f32 y, f32 z, f32 *ox, f32 *oy, f32 *oz);

extern void guNormalize(f32 *x, f32 *y, f32 *z);

extern void guLookAt(Mtx *m, f32 xEye, f32 yEye, f32 zEye, f32 xAt, f32 yAt,
                     f32 zAt, f32 xUp, f32 yUp, f32 zUp);
extern void guLookAtF(f32 mf[4][4], f32 xEye, f32 yEye, f32 zEye, f32 xAt,
                      f32 yAt, f32 zAt, f32 xUp, f32 yUp, f32 zUp);

extern void guLookAtHiliteF(f32 mf[4][4], LookAt *l, Hilite *h,
                            f32 xEye, f32 yEye, f32 zEye,
                            f32 xAt, f32 yAt, f32 zAt,
                            f32 xUp, f32 yUp, f32 zUp,
                            f32 xl1, f32 yl1, f32 zl1,
                            f32 xl2, f32 yl2, f32 zl2,
                            s32 twidth, s32 theight);
extern void guLookAtHilite(Mtx *m, LookAt *l, Hilite *h,
                           f32 xEye, f32 yEye, f32 zEye,
                           f32 xAt, f32 yAt, f32 zAt,
                           f32 xUp, f32 yUp, f32 zUp,
                           f32 xl1, f32 yl1, f32 zl1,
                           f32 xl2, f32 yl2, f32 zl2,
                           s32 twidth, s32 theight);

extern void guScale(Mtx *m, f32 x, f32 y, f32 z);
extern void guScaleF(f32 mf[4][4], f32 x, f32 y, f32 z);

extern void guRotate(Mtx *m, f32 a, f32 x, f32 y, f32 z);
extern void guRotateF(f32 m[4][4], f32 a, f32 x, f32 y, f32 z);

extern void guPerspective(Mtx *m, u16 *perspNorm, f32 fovy, f32 aspect,
                          f32 near, f32 far, f32 scale);
extern void guPerspectiveF(f32 mf[4][4], u16 *perspNorm, f32 fovy, f32 aspect,
                           f32 near, f32 far, f32 scale);

/* Native 2D sprite record initialiser.  The N64 signature carried two 32-bit
 * address arguments; the port passes native pixel/palette pointers. */
extern void guSprite2DInit(void *dst, const void *pixels, const void *palette,
                           u16 width, u16 stride, u16 height, s16 fmt, s16 siz,
                           s32 offsetS, s32 offsetT);

#endif /* _PR_GU_H_ */

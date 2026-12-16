#ifndef COMMON_H
#define COMMON_H

/* Shared scalar types for the native x64 port.
 *
 * The game's records use fixed-width types; `long` is never relied on for a
 * 32-bit quantity (the matching tree's N64 o32 `long` is 32 bits, on LP64 it
 * is 64).  Native game records use the same fixed-width spellings as the
 * decompiled sources, with explicit pointer members where the N64 originally
 * stored 32-bit addresses. */

#include <stddef.h>
#include <stdint.h>

typedef signed char        s8;
typedef unsigned char      u8;
typedef signed short       s16;
typedef unsigned short     u16;
typedef signed int         s32;
typedef unsigned int       u32;
typedef signed long long   s64;
typedef unsigned long long u64;

typedef float  f32;
typedef double f64;

#ifndef NULL
#define NULL ((void *)0)
#endif

/* The matching libultra headers made these available implicitly; modern C
 * requires a declaration before use.  No standard headers are pulled in
 * globally because several game files deliberately spell their own old
 * non-const prototypes (see notes/PC_PORT_PLAN.md). */
extern int abs(int x);

#endif /* COMMON_H */

#ifndef _OS_CONT_H_
#define _OS_CONT_H_

#include "common.h"
#include "PR/os_message.h"

/* The Windows CRT headers pulled in by <stddef.h> define `errno` as a
 * function-like macro; the SDK's records spell their error member `errno`.
 * Game translation units never use the C errno macro. */
#ifdef errno
#undef errno
#endif

typedef struct {
    /* 0x0 */ u16 type;
    /* 0x2 */ u8  status;
    /* 0x3 */ u8  errno;
} OSContStatus;

typedef struct {
    /* 0x0 */ u16 button;
    /* 0x2 */ s8  stick_x;
    /* 0x3 */ s8  stick_y;
    /* 0x4 */ u8  errno;
} OSContPad;

#define A_BUTTON     0x8000
#define B_BUTTON     0x4000
#define Z_TRIG       0x2000
#define START_BUTTON 0x1000
#define U_JPAD       0x0800
#define D_JPAD       0x0400
#define L_JPAD       0x0200
#define R_JPAD       0x0100
#define L_TRIG       0x0020
#define R_TRIG       0x0010
#define U_CBUTTONS   0x0008
#define D_CBUTTONS   0x0004
#define L_CBUTTONS   0x0002
#define R_CBUTTONS   0x0001

#define CONT_NO_RESPONSE_ERROR 0x8

s32 osContInit(OSMesgQueue *mq, u8 *bitpattern, OSContStatus *data);
s32 osEepromProbe(OSMesgQueue *mq);
s32 osEepromLongRead(OSMesgQueue *mq, u8 address, u8 *buffer, s32 length);
s32 osEepromLongWrite(OSMesgQueue *mq, u8 address, u8 *buffer, s32 length);
s32 osContStartReadData(OSMesgQueue *mq);
void osContGetReadData(OSContPad *data);

#endif /* _OS_CONT_H_ */

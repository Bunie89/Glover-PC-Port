#ifndef _OS_VI_H_
#define _OS_VI_H_

#include "common.h"
#include "PR/os_message.h"
#include "PR/os_thread.h"

#define OS_VI_GAMMA_ON          0x0001
#define OS_VI_GAMMA_OFF         0x0002
#define OS_VI_GAMMA_DITHER_ON   0x0004
#define OS_VI_GAMMA_DITHER_OFF  0x0008
#define OS_VI_DIVOT_ON          0x0010
#define OS_VI_DIVOT_OFF         0x0020
#define OS_VI_DITHER_FILTER_ON  0x0040
#define OS_VI_DITHER_FILTER_OFF 0x0080

#define OS_VI_NTSC_LAN1 2
#define OS_VI_MPAL_LAN1 30

void osCreateViManager(OSPri pri);
void osViBlack(u8 active);
void osViSetEvent(OSMesgQueue *mq, OSMesg msg, u32 retraceCount);
void osViSetSpecialFeatures(u32 func);
void osViSetYScale(f32 scale);
void osViSwapBuffer(void *frameBufPtr);
void *osViGetCurrentFramebuffer(void);
void *osViGetNextFramebuffer(void);

#endif /* _OS_VI_H_ */

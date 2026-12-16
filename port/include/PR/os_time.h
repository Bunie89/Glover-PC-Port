#ifndef _OS_TIME_H_
#define _OS_TIME_H_

#include "common.h"
#include "PR/os_message.h"

typedef u64 OSTime;

typedef struct OSTimer_s {
    struct OSTimer_s *next;
    struct OSTimer_s *prev;
    OSTime            interval;
    OSTime            value;
    OSMesgQueue      *mq;
    OSMesg            msg;
} OSTimer;

OSTime osGetTime(void);
s32 osSetTimer(OSTimer *t, OSTime countdown, OSTime interval, OSMesgQueue *mq, OSMesg msg);

#endif /* _OS_TIME_H_ */

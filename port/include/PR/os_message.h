#ifndef _OS_MESSAGE_H_
#define _OS_MESSAGE_H_

#include "common.h"
#include "PR/os_thread.h"

typedef void *OSMesg;

typedef struct {
    struct OSThread_s *mtqueue;
    struct OSThread_s *fullqueue;
    s32       validCount;
    s32       first;
    s32       msgCount;
    OSMesg   *msg;
} OSMesgQueue;

typedef s32 OSEvent;

#define OS_MESG_NOBLOCK 0
#define OS_MESG_BLOCK   1

#define OS_EVENT_SW1          0
#define OS_EVENT_SW2          1
#define OS_EVENT_CART         2
#define OS_EVENT_COUNTER      3
#define OS_EVENT_SP           4
#define OS_EVENT_SI           5
#define OS_EVENT_AI           6
#define OS_EVENT_VI           7
#define OS_EVENT_PI           8
#define OS_EVENT_DP           9
#define OS_EVENT_CPU_BREAK    10
#define OS_EVENT_SP_BREAK     11
#define OS_EVENT_FAULT        12
#define OS_EVENT_THREADSTATUS 13
#define OS_EVENT_PRENMI       14

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 msgCount);
s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag);
s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag);
void osSetEventMesg(OSEvent event, OSMesgQueue *mq, OSMesg msg);

#endif /* _OS_MESSAGE_H_ */

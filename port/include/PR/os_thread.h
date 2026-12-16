#ifndef _OS_THREAD_H_
#define _OS_THREAD_H_

#include "common.h"

typedef s32 OSPri;
typedef s32 OSId;

/* The port runs one deterministic game thread; OSThread remains as the
 * identity object game code hands to the thread API shims. */
typedef struct OSThread_s {
    struct OSThread_s *next;
    OSPri priority;
    OSId id;
    void (*entry)(void *);
    void *arg;
    void *stack;
    void *userdata;
    s32 state;
} OSThread;

void osCreateThread(struct OSThread_s *t, OSId id, void (*entry)(void *), void *arg, void *sp, OSPri p);
void osStartThread(struct OSThread_s *t);
void osStopThread(struct OSThread_s *t);
void osSetThreadPri(struct OSThread_s *t, OSPri pri);
void osInitialize(void);

#endif /* _OS_THREAD_H_ */

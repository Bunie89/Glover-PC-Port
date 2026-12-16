/*
 * Host OS/runtime shims for the game's libultra calls.
 *
 * One deterministic host thread owns the game; thread creation and the
 * hardware managers are no-ops.  Message queues are real bounded FIFOs so
 * initialisation code that posts and receives a message still works.  A
 * blocking receive on an empty queue returns -1 instead of spinning: the port
 * scheduler drives execution explicitly and must never deadlock inside an OS
 * primitive.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "common.h"
#include "PR/os.h"
#include "PR/os_internal.h"
#include "PR/os_thread.h"
#include "PR/os_message.h"
#include "PR/os_time.h"
#include "PR/os_cont.h"
#include "PR/os_vi.h"
#include "port_debug.h"
#include "port_input.h"
#include "port_save.h"

/* ---- interrupt / boot -------------------------------------------------- */

s32 osSetIntMask(s32 mask) { (void)mask; return 0; }
void osInitialize(void) {}

/* ---- virtual clock ----------------------------------------------------- */

static u64 sPortClock;
static s64 sPortTimeBase;

u64 port_os_advance(u64 ticks) {
    sPortClock += ticks;
    return sPortClock;
}

u64 port_os_ticks(void) { return sPortClock; }
void port_os_set_time_base(s64 base) { sPortTimeBase = base; }

s32 osGetCount(void) { return (s32)(u32)sPortClock; }
OSTime osGetTime(void) { return sPortClock + (u64)sPortTimeBase; }
s32 osSetTimer(OSTimer *t, OSTime countdown, OSTime interval, OSMesgQueue *mq, OSMesg msg) {
    (void)t; (void)countdown; (void)interval; (void)mq; (void)msg;
    return 0;
}

/* ---- threads ----------------------------------------------------------- */

void osCreateThread(OSThread *t, OSId id, void (*entry)(void *), void *arg,
                    void *sp, OSPri p) {
    if (t == NULL) return;
    t->next = NULL;
    t->priority = p;
    t->id = id;
    t->entry = entry;
    t->arg = arg;
    t->stack = sp;
    t->userdata = NULL;
    t->state = 0;
}
void osStartThread(OSThread *t) { (void)t; }
void osStopThread(OSThread *t) { (void)t; }
void osSetThreadPri(OSThread *t, OSPri pri) { if (t != NULL) t->priority = pri; }

/* ---- message queues ---------------------------------------------------- */

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 msgCount) {
    if (mq == NULL) return;
    mq->mtqueue = NULL;
    mq->fullqueue = NULL;
    mq->validCount = 0;
    mq->first = 0;
    mq->msgCount = msgCount;
    mq->msg = msg;
}

s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) {
    s32 next;

    (void)flag;
    if (mq == NULL || mq->msg == NULL || mq->msgCount <= 0) return -1;
    if (mq->validCount >= mq->msgCount) return -1;
    next = (mq->first + mq->validCount) % mq->msgCount;
    mq->msg[next] = msg;
    mq->validCount++;
    return 0;
}

s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag) {
    OSMesg value;

    (void)flag;
    if (mq == NULL || mq->msg == NULL || mq->msgCount <= 0) return -1;
    if (mq->validCount == 0) return -1;
    value = mq->msg[mq->first];
    mq->first = (mq->first + 1) % mq->msgCount;
    mq->validCount--;
    if (msg != NULL) *msg = value;
    return 0;
}

void osSetEventMesg(OSEvent event, OSMesgQueue *mq, OSMesg msg) {
    (void)event; (void)mq; (void)msg;
}

/* ---- cache / DMA / PI -------------------------------------------------- */

void osInvalDCache(void *vaddr, s32 nbytes) { (void)vaddr; (void)nbytes; }
void osWritebackDCache(void *vaddr, s32 nbytes) { (void)vaddr; (void)nbytes; }
void osWritebackDCacheAll(void) {}
void osInvalICache(void *vaddr, s32 nbytes) { (void)vaddr; (void)nbytes; }
uintptr_t osVirtualToPhysical(void *addr) { return (uintptr_t)addr; }
s32 osPiRawReadIo(u32 devAddr, u32 *data) { (void)devAddr; if (data) *data = 0; return 0; }
s32 osPiStartDma(void *mb, s32 pri, s32 dir, u32 devAddr, void *vAddr,
                 u32 nbytes, void *mq) {
    (void)mb; (void)pri; (void)dir; (void)devAddr; (void)vAddr; (void)nbytes;
    (void)mq;
    return 0;
}
s32 osCreatePiManager(s32 arg0, void *arg1, void *arg2, s32 arg3) {
    (void)arg0; (void)arg1; (void)arg2; (void)arg3;
    return 0;
}

/* ---- controllers ------------------------------------------------------- */

int port_input_read(OSContPad out[4]) {
    return portInputRead(out);
}

void port_input_write(const OSContPad in[4]) { (void)in; }

s32 osContInit(OSMesgQueue *mq, u8 *bitpattern, OSContStatus *data) {
    s32 i;

    (void)mq;
    if (bitpattern != NULL) *bitpattern = 0x0F; /* four ports present */
    if (data != NULL) {
        for (i = 0; i < 4; i++) {
            data[i].type = 0;
            data[i].status = 0;
            data[i].errno = 0;
        }
    }
    return 0;
}

s32 osContStartReadData(OSMesgQueue *mq) {
    (void)mq;
    return 0;
}

void osContGetReadData(OSContPad *data) {
    OSContPad pads[4];

    if (data == NULL) return;
    if (port_input_read(pads) != 0) {
        s32 i;
        for (i = 0; i < 4; i++) {
            pads[i].button = 0;
            pads[i].stick_x = 0;
            pads[i].stick_y = 0;
            pads[i].errno = 0;
        }
    }
    {
        s32 i;
        for (i = 0; i < 4; i++) data[i] = pads[i];
    }
}

/* ---- EEPROM ------------------------------------------------------------ */

/* 4 KiB image, owned by the host save backend. */
int port_eeprom_read(u32 address, u8 *dst, u32 len) {
    return portSaveRead(address, dst, len);
}

int port_eeprom_write(u32 address, const u8 *src, u32 len) {
    return portSaveWrite(address, src, len);
}

s32 osEepromProbe(OSMesgQueue *mq) {
    (void)mq;
    if (!portSaveInit()) {
        return 0;
    }
    return 1;
}

s32 osEepromLongRead(OSMesgQueue *mq, u8 address, u8 *buffer, s32 length) {
    u32 offset = (u32)address * 8u;
    (void)mq;
    if (buffer == NULL || length < 0 || offset + (u32)length > PORT_SAVE_EEPROM_SIZE) return -1;
    if (port_eeprom_read(offset, buffer, (u32)length) != 0) {
        s32 i;
        for (i = 0; i < length; i++) buffer[i] = 0;
    }
    return 0;
}

s32 osEepromLongWrite(OSMesgQueue *mq, u8 address, u8 *buffer, s32 length) {
    u32 offset = (u32)address * 8u;
    (void)mq;
    if (buffer == NULL || length < 0 || offset + (u32)length > PORT_SAVE_EEPROM_SIZE) return -1;
    return port_eeprom_write(offset, buffer, (u32)length);
}

/* ---- VI ---------------------------------------------------------------- */

void osViSetSpecialFeatures(u32 func) { (void)func; }
void osViSetEvent(OSMesgQueue *mq, OSMesg msg, u32 retraceCount) {
    (void)mq; (void)msg; (void)retraceCount;
}
void osViBlack(u8 active) { (void)active; }
void osViSetYScale(f32 scale) { (void)scale; }
void osViSwapBuffer(void *frameBufPtr) { (void)frameBufPtr; }
void *osViGetCurrentFramebuffer(void) { return NULL; }
void *osViGetNextFramebuffer(void) { return NULL; }

/* ---- debug file server (SN PC* calls -> <user-data>/debug/) ------------ */

s32 PCopen(char *name, s32 mode) {
    return portPcOpen(name, mode);
}

s32 PCwrite(s32 fd, u8 *buf, u32 len) {
    return portPcWrite(fd, buf, len);
}

s32 PCread(s32 fd, u8 *buf, u32 len) {
    return portPcRead(fd, buf, len);
}

s32 PCclose(s32 fd) {
    return portPcClose(fd);
}

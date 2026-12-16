/*
 * Temporary scheduler entry points for the matching main.c's thread setup.
 *
 * The port's host loop owns scheduling; src/game/sched.c is excluded.  These
 * stubs let the shared main.c link while the port bootstrap is still being
 * brought up and are replaced by port/runtime/scheduler.c.
 */
#include "common.h"
#include "types.h"
#include "PR/os_message.h"

void schedCreate(void *sched, u8 viMode, u8 mode) {
    (void)sched; (void)viMode; (void)mode;
}
void schedAddClient(void *sched, void *client, void *mq) {
    (void)sched; (void)client; (void)mq;
}
void *schedGetGfxTaskQ(void *sched) { (void)sched; return NULL; }
void *schedGetAudioTaskQ(void *sched) { (void)sched; return NULL; }

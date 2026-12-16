#ifndef JALLOC_H
#define JALLOC_H

/*
 * src/game/jalloc.c (core): jalloc/jfree/jallocInit; "Jalloc initialised",
 * "Jalloc size: %d"
 */

#include "types.h"
#include "PR/os_message.h"

void memZero(void *ptr, s32 n);
void jallocInit(u8 *base, u32 size);
#ifdef GLOVER_PORT
/* The host heap replaces the N64 [gHeap, 0x80400000) range. */
void portHeapInit(void);
#endif
void *jalloc(s32 size, s32 clear, char *name);
void jfree(void * *p);
void jallocDump(void);
s32 DMAGetSize(u8 *start, u8 *end);
void DMAMemory(void *dst, u8 *start, u8 *end);

/* The queue the game's PI reads wait on: osCreateMesgQueue(&gDmaMesgQ,
 * &gDmaMesgBuf, 1) in src/game/main.c. Five files; four had it as bytes. */
extern OSMesgQueue gDmaMesgQ;
extern u8 gDmaIoMesg[];

#endif /* JALLOC_H */

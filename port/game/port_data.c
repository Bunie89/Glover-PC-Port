/*
 * Port-owned data objects that the matching build gets from .s/.data files
 * or from buffers placed at fixed N64 addresses.
 */
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "PR/os_message.h"
#include "PR/os_system.h"
#include "jalloc.h"

/* The matching tree's platform data symbols.  The two audio banks and the
 * font bank are sized generously; the port loaders validate every span
 * before copying into them. */
/* gu/libm_vals.s's NaN constant, which sinf/cosf return for NaN input. */
f32 __libm_qnan_f = __builtin_nanf("");

s32 D_80000300 = OS_TV_NTSC; /* osTvType under its placeholder name */
s32 osTvType = OS_TV_NTSC;
u64 osClockRate = 93750000;
s32 osViClock = 48681812; /* 0x02E6D354, NTSC pixel clock */
u8  gFrameInterval = 2;

_Alignas(16) u8  gDepthBuffer[320 * 240 * 2];
_Alignas(16) u16 gFramebuffer0[320 * 240];
_Alignas(16) u16 gFramebuffer1[320 * 240];
_Alignas(16) u8  gGfxFifo[0x8000];
_Alignas(16) u8  gHeap[0x2000000]; /* 32 MiB port heap */

void portHeapInit(void) {
    jallocInit(gHeap, (u32)sizeof(gHeap));
}

_Alignas(16) u8 gAudioBankData[0x200000];
_Alignas(16) u8 gAudioHeap[0x80000];
_Alignas(16) s32 gFontTexBank[0x4000];

/* The old main.c's clear loop and colour-image address; not used by the port
 * boot path but kept so the shared function still links. */
_Alignas(16) u8  D_802B0D40[0x100000];
u8 D_430[4];

/* RSP microcode placeholders: the port renderer/audio layer replaces the
 * tasks, but the old task setup still takes these addresses. */
u8 rspbootTextStart[4];
u8 rspbootTextEnd[4];
u8 gspF3DEX_fifoTextStart[4];
u8 gspF3DEX_fifoDataStart[4];
u8 gspSprite2DTextStart[4];
u8 gspSprite2DDataStart[4];

/*
 * main.c: boot, the game's threads and the frame's graphics tasks.
 *
 * boot -> idleproc (PI manager) -> mainproc (scheduler, heap, the 2 x 10
 * graphics task records, every subsystem's init) -> gameLoop, which starts
 * controllerThread and graphicsThread and dispatches each frame message to
 * the game mode's handler; levelUpdate is the in-level frame.
 * graphicsThread builds a frame as up to ten GfxTasks (gfxInitState and the
 * clears, the 3D passes, the 2D passes, the swap) and gfxSendTasks hands the
 * last frame's to the scheduler.
 *
 * Records: GfxTask (the SDK's OSScTask, flattened), GfxFrame (gGfxFrames[2]).
 * Notes: notes/matching/main.md, notes/data/main.md.
 */
/* The rcsid pair stays ahead of everything that emits rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"
#include "common.h"
#include "types.h"
#include "PR/gbi.h"
#include "PR/os.h"
#include "PR/os_message.h"
#include "PR/os_system.h"
#include "PR/os_thread.h"
#include "PR/os_vi.h"
#include "actor.h"
#include "anim.h"
#include "audioinit.h"
#include "ball.h"
#include "bullet.h"
#include "cameo.h"
#include "camera.h"
#include "cheat.h"
#include "collect.h"
#include "crc.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "jalloc.h"
#include "landload.h"
#include "levelcode.h"
#include "light.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "nme.h"
#include "nmeai.h"
#include "nmetype.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "prof.h"
#include "puzzle.h"
#include "records.h"
#include "savegame.h"
#include "sched.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "spike.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#include "wind.h"
#include "worldobj.h"
#include "PR/gbi.h"
#ifdef GLOVER_PORT
#include "port_debug.h"
#include "port_gfx.h"
#endif

#define GFX_TASKS   10     /* graphics tasks per frame */
#ifdef GLOVER_PORT
/* The command stream is pointer-widened to 16-byte Gfx; keep the same
 * command-count budget as the 8-byte N64 list. */
#define GFX_DL_MAX  (0x4E20 * (s32)(sizeof(Gfx) / 8))
#else
#define GFX_DL_MAX  0x4E20 /* "Overran the graphics list" from here */
#endif
#define GFX_DONE_MSG 2     /* a task's done message (gGfxDoneMsg) */
#define MICROCODE_F3DEX_FIFO 4 /* gMicrocode: F3DEX_fifo */

/* sRenderAAMode, read by gfxSetRenderMode. */
#define RENDER_AA         0
#define RENDER_AA_REDUCED 1
#define RENDER_AA_NONE    2

/* .data, in the ROM's order (notes/data/main.md). gViewFarSq is
 * this object's by position only. */
f32 gViewFarSq = 40000.0f;
u8 gStatMtxBuilt = 0;
u8 gDrawRequest = 1;
u8 gDrawActive = 0;
u8 gDrawBackdropsOnly = 0;
u8 gGfxFreeze = 0;
/* UNKNOWN: a byte holding 0x79 that nothing references. */
static u8 D_801EC7A9 = 0x79;
static u8 sIdleThreadPri = 1;
u8 gAudioThreadPri = 0x8C;
static u8 sMainThreadPri = 10;
static u8 sGraphicsThreadPri = 20;
static u8 sControllerThreadPri = 0x73;
Vec3f gViewUpRest = { 0.0f, 1.0f, 0.0f };
Vec3f gViewUp = { 0.0f, 1.0f, 0.0f };
s32 gGfxTasksPending = 0;
s32 gGfxFrameCount = 0;
static u8 sGfxTaskCount = 1;
u8 gMicrocodeDefault = 4;
u8 gWorldFrozen = 0;
u8 gPaused = 0;
static s32 sGfxFifoLen = 0x1000;
u8 gDrawStopped = 0;
u8 gDrawScreenSprs = 1;
s16 gViewFar = 2000;
s16 gViewNear = 6;
s16 gViewFov = 45;
s16 gViewFovTarget = 45;
u8 gRenderTexEdge = 0;
u8 gRenderXlu = 0;
u8 gDrawPass3 = 0;
static u8 sRenderAAMode = 0;
u8 gRenderZBuffer = 1;
static u8 sClipRatio = 4;
static u8 sTextureMode = 1;
static u8 sShadingMode = 2;
u8 D_801EC7EA = 1;
u8 gMicrocode = 4;
u8 gTexMirror = 0;
s32 gDemoMode = 0;
u8 gFrameIndex = 0;
static s16 sControllerBusy = 0;
static float sViewFovStep = 1.0f;

extern s32 sprintf(void *buf, void *fmt, ...);
extern void guTranslate(u8 *arg0, s32 arg1, s32 arg2, s32 arg3);
extern u8 D_802B0D40[];
extern OSThread gIdleThread;
extern s32 osPiRawReadIo(u32 devAddr, u32 *data);
extern u8 gDepthBuffer[];

/* A graphics task: the SDK's OSScTask (next, state, flags, framebuffer, then
 * the OSTask flattened, msgQ, msg). Ten per frame, two frames, built by
 * mainproc. Offsets confirmed against the disassembly. */
typedef struct {
    /* 0x00 */ s32   next;
    /* 0x04 */ s32   state;
    /* 0x08 */ s32   flags;
    /* 0x0C */ u16  *framebuffer;
    /* 0x10 */ s32   type;
    /* 0x14 */ s32   taskFlags;
    /* 0x18 */ void *ucodeBoot;
    /* 0x1C */ s32   ucodeBootSize;
    /* 0x20 */ void *ucode;
    /* 0x24 */ s32   ucodeSize;
    /* 0x28 */ void *ucodeData;
    /* 0x2C */ s32   ucodeDataSize;
    /* 0x30 */ void *dramStack;
    /* 0x34 */ s32   dramStackSize;
    /* 0x38 */ void *outputBuff;
    /* 0x3C */ void *outputBuffSize;
    /* 0x40 */ void *dataPtr;
    /* 0x44 */ u32   dataSize;
    /* 0x48 */ void *yieldDataPtr;
    /* 0x4C */ s32   yieldDataSize;
    /* 0x50 */ void *msgQ;
    /* 0x54 */ void *msg;
} GfxTask; /* 0x58 */

typedef struct {
    s16 code;
} SchedMsg;

extern s32  gRetraceTicks;
extern f32  gCountsPerSecond;

extern OSMesgQueue gGameMesgQ;
extern OSMesg gGameMesgBuf[8];
extern u8 gGameClient[];
extern LevelBest gBestTimes[];
/* Not <string.h>'s: a conflicting prototype keeps the call out of line
 * (notes/matching/main.md). */
extern void memcpy(u8 *dst, u8 *src, s32 len);
extern s32 gFrameStartCount;
extern s32  osGetCount(void);

extern f32  sqrtf(f32);
extern TextEntry *gCheatText;
#ifdef GLOVER_PORT
/* Splat's names for gFadePlane.scale.x/.y/.z. */
#define D_8028D8A4 gFadePlane.scale.x
#define D_8028D8A8 gFadePlane.scale.y
#define D_8028D8AC gFadePlane.scale.z
#else
extern f32 D_8028D8A4;
extern f32 D_8028D8A8;
extern f32 D_8028D8AC;
#endif

extern Vec3f  gViewEye[];
#ifndef GLOVER_PORT
extern f32 gLookUpX;
extern f32 gLookUpY;
extern f32 gLookUpZ;
#endif
extern Vec3f  gViewAt[];
extern void guLookAtHilite(u8 *a, u8 *b, u8 *c, f32 d, f32 e, f32 f, f32 g, f32 h, f32 i, f32 j, f32 k, f32 l, s32 m, s32 n, f32 o, s32 p, s32 q, f32 r, s32 s, s32 t);

extern Gfx *gDisplayListHead;
extern s16 gViewport[8];
extern void guPerspective(void *m, u16 *perspNorm, f32 fovy, f32 aspect, f32 near, f32 far, f32 scale);
extern void guLookAt(void *m, f32 xEye, f32 yEye, f32 zEye, f32 xAt, f32 yAt, f32 zAt, f32 xUp, f32 yUp, f32 zUp);
extern u32 gGfxTaskDlSize[];

typedef struct { u8 pad[0x2B230]; } GfxFrame;

extern GfxTask **gGfxTasks;
extern Gfx  *gDisplayListHead;
extern Gfx   gGfxFifo[];

extern void osCreatePiManager(s32 arg0, void *arg1, void *arg2, s32 arg3);
extern u8 gPiMgrMesgQ;
extern u8 gPiMgrMesgBuf;
extern OSThread gMainThread;
extern OSMesg gDmaMesgBuf;
extern OSMesgQueue D_80201C40;
extern OSMesg D_80258EF8;
extern OSMesgQueue D_80201C28;
extern OSMesg D_802586F0;
extern OSMesgQueue D_801FFE48;
extern OSMesg D_8020226C;
extern void osWritebackDCache(void *arg0, u32 arg1);
extern void *gGfxTaskQ;
extern void schedCreate(void *arg0, u8 arg1, u8 arg2);
extern void schedAddClient(void *arg0, void *arg1, void *arg2);
extern u8    gSched[];
extern OSMesgQueue gGfxMesgQ;
extern OSMesg gGfxMesgBuf[8];
extern u8    gGfxClient;
extern s16   gGfxDoneMsg;
/* Two frames' worth of each, GFX_TASKS per frame (gFrameIndex picks the half). */
extern GfxTask *gGfxTaskPtrs[2 * GFX_TASKS];
extern GfxTask  gGfxTaskRecords[2 * GFX_TASKS];
extern u8    gDramStack;
extern u8    D_801F6030;
extern u8    gGfxYieldBuf;
extern GfxFrame gGfxFrames[];
extern u16 *gFramebuffers[];
extern void *D_8025D0BC;
extern u16   gFramebuffer0[];
extern u16   gFramebuffer1[];
extern u8  rspbootTextStart;
extern u8  rspbootTextEnd;
extern u8  gspF3DEX_fifoDataStart;
extern u8  gspSprite2DDataStart;
extern u8  gspSprite2DTextStart;
extern u8  gspF3DEX_fifoTextStart;
extern u8 D_430;

void boot(void);
static void idleproc(void *arg);
static void createMesgQueues(void);
static void gfxTaskSetMicrocode(s32 task, s32 sprite);
static void gfxSetClipRatio(void);
static void gfxDrawScene(void);
static void gfxRspInit(void);
static void gfxRdpInit(void);
static void gfxClearFramebuffer(void);
static void gfxClearZBuffer(void);
static void gfxSendTasks(void);
static void gameLoop(void *arg);
static void controllerThread(void *arg0);
static void graphicsThread(void *arg0);
static void measureRetrace(void);
static void mainproc(void *arg);
void func_8013F2E4(void);
static void levelUpdate(void);

#ifdef GLOVER_PORT
/* Every debugPrint call formats into gDebugBuf immediately before calling
 * here; the ROM's sprintf return value is the buffer pointer/aliased scalar,
 * so the host logging path reads the buffer directly. */
void debugPrint(s32 arg0) {
    (void)arg0;
    portDebugPrint((const char *)gDebugBuf);
}

void debugCrash(char *label) {
    portDebugCrash(label);
}
#else
/* Stub: takes an argument and does nothing. */
void debugPrint(s32 arg0) {
}

void debugCrash(char *label) {
    debugPrint(sprintf(&gDebugBuf, "\n\nCRASHED %s!!!!!!!!!!!!!!!\n", label));
}
#endif

void boot(void) {
    u32 i;
    s32 *p;
    s32 words[16];

    osInitialize();
    p = (s32 *)0xFFB000;
    for (i = 0; i < 0x10; i++, p++) {
        osPiRawReadIo((u32)p, (u32 *)&words[i]);
    }
    osCreateThread(&gIdleThread, 1, idleproc, 0, &gPiMgrMesgBuf, sIdleThreadPri);
    osStartThread(&gIdleThread);
}

static void idleproc(void *arg) {
    osCreatePiManager(0x96, &gPiMgrMesgQ, &gPiMgrMesgBuf, 0xC);
    osCreateThread(&gMainThread, 3, mainproc, arg, &gMainThread, sMainThreadPri);
    osStartThread(&gMainThread);
    osSetThreadPri(0, 0);
    for (;;) {
    }
}

static void createMesgQueues(void) {
    osCreateMesgQueue(&gDmaMesgQ, &gDmaMesgBuf, 1);
    osCreateMesgQueue(&D_80201C40, &D_80258EF8, 1);
    osCreateMesgQueue(&D_80201C28, &D_802586F0, 1);
    osCreateMesgQueue(&D_801FFE48, &D_8020226C, 1);
}

static void gfxTaskSetMicrocode(s32 task, s32 sprite) {
    gGfxTasks[task]->ucodeBoot = &rspbootTextStart;
    gGfxTasks[task]->ucodeBootSize = (s32)&rspbootTextEnd - (s32)&rspbootTextStart;
    switch (gMicrocode) {
    case MICROCODE_F3DEX_FIFO:
        gGfxTasks[task]->ucode = &gspF3DEX_fifoTextStart;
        gGfxTasks[task]->ucodeData = &gspF3DEX_fifoDataStart;
        gGfxTasks[task]->outputBuffSize = &gGfxFifo[sGfxFifoLen];
        gGfxTasks[task]->taskFlags = 0;
        break;
    }
    if (sprite != 0) {
        gGfxTasks[task]->ucode = &gspSprite2DTextStart;
        gGfxTasks[task]->ucodeData = &gspSprite2DDataStart;
    }
    gGfxTasks[task + 1]->dataPtr = gDisplayListHead;
}

void gfxLoadModelIdentity(void) {
    Gfx *gfx;

    guTranslate(gGfxFrame + 0x40, 0, 0, 0);
    gfx = gDisplayListHead++;
    gfx->w0 = (G_MTX << 24) | 0x020040;
    gfx->w1 = OS_K0_TO_PHYSICAL(gGfxFrame + 0x40);
}

void gfxSetupView(void) {
    u16 perspNorm;

    guPerspective(gGfxFrame, &perspNorm, (f32)gViewFov, 1.3333334f,
                  (f32)gViewNear, (f32)gViewFar, 1.0f);
#ifdef GLOVER_PORT
    /* The ROM's three adjacent labels are one vector, even when an
     * optimizing host compiler would reorder separate global floats. */
    Vec3f up;
    vec3RotateY(&up, &gViewUp, gCamEye.rot.y);
    f32 gLookUpX = up.x, gLookUpY = up.y, gLookUpZ = up.z;
#else
    vec3RotateY(&gLookUpX, &gViewUp, gCamEye.rot.y);
#endif
    if (sShadingMode == 2) {
        guLookAtHilite(gGfxFrame + 0x4080, gGfxFrame + 0x2B200, gGfxFrame + 0x2B220,
                      gViewEye[gFrameIndex].x,
                      gViewEye[gFrameIndex].y,
                      gViewEye[gFrameIndex].z,
                      gViewAt[gFrameIndex].x,
                      gViewAt[gFrameIndex].y,
                      gViewAt[gFrameIndex].z,
                      gLookUpX, gLookUpY, gLookUpZ,
                      0, 0, 127.0f, 0, 0, 127.0f, 0x20, 0x20);
    } else {
        guLookAt(gGfxFrame + 0x4080,
                      gViewEye[gFrameIndex].x,
                      gViewEye[gFrameIndex].y,
                      gViewEye[gFrameIndex].z,
                      gViewAt[gFrameIndex].x,
                      gViewAt[gFrameIndex].y,
                      gViewAt[gFrameIndex].z,
                      gLookUpX, gLookUpY, gLookUpZ);
    }
    gSPMatrix(gDisplayListHead++, OS_K0_TO_PHYSICAL(gGfxFrame), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPMatrix(gDisplayListHead++, OS_K0_TO_PHYSICAL(gGfxFrame + 0x4080), G_MTX_PROJECTION | G_MTX_MUL | G_MTX_NOPUSH);
    gSPPerspNormalize(gDisplayListHead++, perspNorm);
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        extern void guMtxL2F(f32 mf[4][4], Mtx *m);
        f32 perspF[4][4];
        f32 lookF[4][4];

        guMtxL2F(perspF, (Mtx *)gGfxFrame);
        guMtxL2F(lookF, (Mtx *)(gGfxFrame + 0x4080));
        portGfxSetProjectionRows((const f32 (*)[4])perspF,
                                 (const f32 (*)[4])lookF);
        portGfxSetFog(gFog.enable, gFog.r, gFog.g, gFog.b,
                      (f32)gFog.min, (f32)gFog.max);
    }
#endif
}

void gfxSetupViewOrigin(void) {
    u16 perspNorm;
    Gfx *g;

    g = gDisplayListHead++;
    g->w0 = G_RDPPIPESYNC << 24;
    g->w1 = 0;

    guPerspective(gGfxFrame, &perspNorm, (f32)gViewFov, 1.3333334f, (f32)gViewNear, (f32)gViewFar, 1.0f);
    guLookAt((u8 *)gGfxFrame + 0x40C0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f);

    g = gDisplayListHead++;
    g->w0 = (G_MTX << 24) | 0x030040;
    g->w1 = OS_K0_TO_PHYSICAL(gGfxFrame);

    g = gDisplayListHead++;
    g->w0 = (G_MTX << 24) | 0x010040;
    g->w1 = OS_K0_TO_PHYSICAL(gGfxFrame + 0x40C0);

    g = gDisplayListHead++;
    g->w0 = (G_MOVEWORD << 24) | 0x00000E;
    g->w1 = perspNorm;

    gRenderZBuffer = 0;
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        extern void guMtxL2F(f32 mf[4][4], Mtx *m);
        f32 perspF[4][4];
        f32 lookF[4][4];

        guMtxL2F(perspF, (Mtx *)gGfxFrame);
        guMtxL2F(lookF, (Mtx *)((u8 *)gGfxFrame + 0x40C0));
        portGfxSetProjectionRows((const f32 (*)[4])perspF,
                                 (const f32 (*)[4])lookF);
        portGfxSetFog(0, 0, 0, 0, 0.0f, 1.0f);
    }
#endif
}

void gfxSetRenderMode(void) {
    Gfx *g;

#ifdef GLOVER_PORT
    if (portGfxReady()) {
        portGfxSetRenderState(gRenderZBuffer, gRenderXlu,
                              (float)(gDrawAlpha & 0xFF) / 255.0f);
        portGfxSetFog(gFog.enable, gFog.r, gFog.g, gFog.b,
                      (f32)gFog.min, (f32)gFog.max);
    }
#endif
    g = gDisplayListHead++;
    g->w0 = G_RDPPIPESYNC << 24;
    g->w1 = 0;
    g = gDisplayListHead++;
    g->w0 = G_SETGEOMETRYMODE << 24;
    g->w1 = G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH;
    if (gFog.enable == 1) {
        g = gDisplayListHead++;
        g->w0 = G_SETGEOMETRYMODE << 24;
        g->w1 = G_FOG;
        g = gDisplayListHead++;
        g->w0 = (G_SETOTHERMODE_H << 24) | 0x001402;
        g->w1 = G_CYC_2CYCLE;
        if (gRenderXlu != 0) {
            if (gRenderTexEdge != 0) {
                g = gDisplayListHead++;
                g->w0 = (G_SETCOMBINE << 24) | 0xFF97FF;
                g->w1 = 0xFFFCFE38;
            } else {
                g = gDisplayListHead++;
                g->w0 = (G_SETCOMBINE << 24) | 0x127FFF;
                g->w1 = 0xFFFFF638;
            }
            g = gDisplayListHead++;
            g->w0 = G_SETPRIMCOLOR << 24;
            g->w1 = (s16)(gDrawAlpha & 0xFF);
            if (sRenderAAMode == RENDER_AA && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C1849D8 : 0xC81049D8;
            } else if (sRenderAAMode == RENDER_AA_NONE && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C184A50 : 0xC8104A50;
            } else if (sRenderAAMode == RENDER_AA && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C1841C8 : 0xC81041C8;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192038 : 0xC8112038;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192008 : 0xC8112008;
            } else {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C184240 : 0xC8104240;
            }
        } else if (gRenderTexEdge != 0) {
            g = gDisplayListHead++;
            g->w0 = (G_SETCOMBINE << 24) | 0x127FFF;
            g->w1 = 0xFFFFF238;
            if (sRenderAAMode == RENDER_AA && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193078 : 0xC8113078;
            } else if (sRenderAAMode == RENDER_AA_NONE && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193078 : 0xC8113078;
            } else if (sRenderAAMode == RENDER_AA && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193048 : 0xC8113048;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193078 : 0xC8113078;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193048 : 0xC8113048;
            } else {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0F0A7008 : 0xCB027008;
            }
        } else {
            g = gDisplayListHead++;
            g->w0 = (G_SETCOMBINE << 24) | 0x127FFF;
            g->w1 = 0xFFFFF638;
            if (sRenderAAMode == RENDER_AA && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192078 : 0xC8112078;
            } else if (sRenderAAMode == RENDER_AA_NONE && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192230 : 0xC8112230;
            } else if (sRenderAAMode == RENDER_AA && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192048 : 0xC8112048;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192038 : 0xC8112038;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192008 : 0xC8112008;
            } else {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0F0A4000 : 0xCB024000;
            }
        }
    } else {
        if (gRenderTexEdge != 0) {
            g = gDisplayListHead++;
            g->w0 = (G_SETCOMBINE << 24) | 0x127E24;
            g->w1 = 0xFF33F9FF;
        } else {
            g = gDisplayListHead++;
            g->w0 = (G_SETCOMBINE << 24) | 0x127E24;
            g->w1 = 0xFFFFF7FB;
        }
        g = gDisplayListHead++;
        g->w0 = G_SETPRIMCOLOR << 24;
        g->w1 = (s16)(gDrawAlpha & 0xFF);
        if (gRenderXlu != 0) {
            if (sRenderAAMode == RENDER_AA && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C1849D8 : 0x005049D8;
            } else if (sRenderAAMode == RENDER_AA_NONE && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C184A50 : 0x00504A50;
            } else if (sRenderAAMode == RENDER_AA && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C1841C8 : 0x005041C8;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192038 : 0x00552038;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192008 : 0x00552008;
            } else {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C184240 : 0x00504240;
            }
        } else if (gRenderTexEdge != 0) {
            g = gDisplayListHead++;
            g->w0 = (G_SETCOMBINE << 24) | 0x127E24;
            g->w1 = 0xFF33F9FF;
            if (sRenderAAMode == RENDER_AA && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193078 : 0x00553078;
            } else if (sRenderAAMode == RENDER_AA_NONE && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193078 : 0x00553078;
            } else if (sRenderAAMode == RENDER_AA && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193048 : 0x00553048;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193078 : 0x00553078;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C193048 : 0x00553048;
            } else {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = 0x0F0A7008;
            }
        } else {
            if (sRenderAAMode == RENDER_AA && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192078 : 0x00552078;
            } else if (sRenderAAMode == RENDER_AA_NONE && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192230 : 0x00552230;
            } else if (sRenderAAMode == RENDER_AA && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192048 : 0x00552048;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer != 0) {
                g = gDisplayListHead++;
                g->w0 = G_SETGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192038 : 0x00552038;
            } else if (sRenderAAMode == RENDER_AA_REDUCED && gRenderZBuffer == 0) {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = (sTextureMode == 2) ? 0x0C192008 : 0x00552008;
            } else {
                g = gDisplayListHead++;
                g->w0 = G_CLEARGEOMETRYMODE << 24;
                g->w1 = G_ZBUFFER;
                g = gDisplayListHead++;
                g->w0 = (G_SETOTHERMODE_L << 24) | 0x00031D;
                g->w1 = 0x0F0A4000;
            }
        }
    }
}

static void gfxSetClipRatio(void) {
    switch (sClipRatio) {
    case 1:
        gSPClipRatio(gDisplayListHead++, FRUSTRATIO_1);
        break;
    case 2:
        gSPClipRatio(gDisplayListHead++, FRUSTRATIO_2);
        break;
    case 3:
        gSPClipRatio(gDisplayListHead++, FRUSTRATIO_3);
        break;
    case 4:
        gSPClipRatio(gDisplayListHead++, FRUSTRATIO_4);
        break;
    case 5:
        gSPClipRatio(gDisplayListHead++, FRUSTRATIO_5);
        break;
    case 6:
        gSPClipRatio(gDisplayListHead++, FRUSTRATIO_6);
        break;
    }
}

/* The world pass: the light buffer emptied (under the NEAR timer), then
 * drawScene. */
static void gfxDrawScene(void) {
    profStart(PROF_NEAR, "NEAR");
    gLightBufCount = 0;
    profStop(PROF_NEAR);
    drawScene();
    gUpdatedSinceDraw = 0;
}

static void gfxRspInit(void) {
    Gfx *g;

    gViewport[0] = 0x280;
    gViewport[1] = 0x1E0;
    gViewport[2] = 0x1FF;
    gViewport[3] = 0;
    gViewport[4] = 0x280;
    gViewport[5] = 0x1E0;
    gViewport[6] = 0x1FF;
    gViewport[7] = 0;

    g = gDisplayListHead++;
    g->w0 = (G_MOVEMEM << 24) | 0x800010;
#ifdef GLOVER_PORT
    g->w1 = (uintptr_t)gViewport;
#else
    g->w1 = (u32)gViewport;
#endif

    g = gDisplayListHead++;
    g->w0 = G_CLEARGEOMETRYMODE << 24;
    g->w1 = G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH | G_CULL_BOTH | G_FOG | G_LIGHTING |
            G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR | G_LOD;

    g = gDisplayListHead++;
    g->w0 = G_SETGEOMETRYMODE << 24;
    g->w1 = G_CULL_BACK;

    if (sShadingMode == 1) { 
        g = gDisplayListHead++;
        g->w0 = G_SETGEOMETRYMODE << 24;
        g->w1 = G_SHADE | G_SHADING_SMOOTH;
    }
    if (sShadingMode == 2) {
        g = gDisplayListHead++;
        g->w0 = G_SETGEOMETRYMODE << 24;
        g->w1 = G_SHADE | G_SHADING_SMOOTH | G_LIGHTING;
    }
}

static void gfxRdpInit(void) {
    gDPPipelineMode(gDisplayListHead++, G_PM_NPRIMITIVE);
    gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, 0, 320, 240);
    gDPSetTextureLOD(gDisplayListHead++, G_TL_TILE);
    gDPSetTextureLUT(gDisplayListHead++, G_TT_NONE);
    gDPSetTextureDetail(gDisplayListHead++, G_TD_CLAMP);
    gDPSetTexturePersp(gDisplayListHead++, G_TP_PERSP);
    gDPSetTextureFilter(gDisplayListHead++, G_TF_BILERP);
    gDPSetTextureConvert(gDisplayListHead++, G_TC_FILT);
    gDPSetCombineKey(gDisplayListHead++, G_CK_NONE);
    gDPSetAlphaCompare(gDisplayListHead++, G_AC_NONE);
    gDPSetBlendColor(gDisplayListHead++, 0xFF, 0xFF, 0xFF, 0x00);
    gDPSetColorDither(gDisplayListHead++, G_CD_MAGICSQ);
    gDPSetDepthImage(gDisplayListHead++, gDepthBuffer);
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 0x00, 0x00, 0x00, 0xFF);
    gDPSetDepthSource(gDisplayListHead++, G_ZS_PIXEL);
    gDPPipeSync(gDisplayListHead++);
}

void gfxInitState(void) {
    gfxRdpInit();
    gfxRspInit();
    if (sTextureMode != 0) {
        gDPSetTextureFilter(gDisplayListHead++, G_TF_BILERP);
        if (sTextureMode == 2) {
            gSPTexture(gDisplayListHead++, 0xFFFF, 0xFFFF, 5, G_TX_RENDERTILE, G_ON);
            gDPSetTextureDetail(gDisplayListHead++, G_TD_CLAMP);
            gDPSetTextureLOD(gDisplayListHead++, G_TL_LOD);
            gDPPipelineMode(gDisplayListHead++, G_PM_1PRIMITIVE);
            if (sShadingMode == 0) {
                gDPSetCombineMode(gDisplayListHead++, G_CC_TRILERP, G_CC_DECALRGB2);
            } else {
                gDPSetCombineMode(gDisplayListHead++, G_CC_TRILERP, G_CC_MODULATERGB2);
            }
        } else {
            gSPTexture(gDisplayListHead++, 0xFFFF, 0xFFFF, 0, G_TX_RENDERTILE, G_ON);
            if (sShadingMode == 0) {
                gDPSetCombineMode(gDisplayListHead++, G_CC_DECALRGB, G_CC_DECALRGB);
            } else {
                gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGB, G_CC_MODULATERGB);
            }
        }
    } else {
        gSPTexture(gDisplayListHead++, 0, 0, 0, G_TX_RENDERTILE, G_OFF);
        if (sShadingMode == 0) {
            gDPSetCombineMode(gDisplayListHead++, G_CC_PRIMITIVE, G_CC_PRIMITIVE);
        } else {
            gDPSetCombineMode(gDisplayListHead++, G_CC_SHADE, G_CC_SHADE);
        }
    }
}

static void gfxClearFramebuffer(void) {
    Gfx *g;

    g = gDisplayListHead++;
    g->w0 = (G_SETOTHERMODE_H << 24) | 0x001402;
    g->w1 = G_CYC_FILL;

    g = gDisplayListHead++;
    g->w0 = (G_SETCIMG << 24) | 0x10013F;
    g->w1 = OS_K0_TO_PHYSICAL(gFramebuffers[gFrameIndex]);

    if (gDrawActive != 0) {
        g = gDisplayListHead++;
        g->w0 = G_SETFILLCOLOR << 24;
        g->w1 = (GPACK_RGBA5551(gFog.r, gFog.g, gFog.b, 1) << 16) |
                GPACK_RGBA5551(gFog.r, gFog.g, gFog.b, 1);
    } else {
        g = gDisplayListHead++;
        g->w0 = G_SETFILLCOLOR << 24;
        g->w1 = 0x00010001;
    }

    g = gDisplayListHead++;
    g->w0 = (G_FILLRECT << 24) | 0x4FC3BC;
    g->w1 = 0;

    g = gDisplayListHead++;
    g->w0 = G_RDPPIPESYNC << 24;
    g->w1 = 0;

    if (sTextureMode == 2) {
        g = gDisplayListHead++;
        g->w0 = (G_SETOTHERMODE_H << 24) | 0x001402;
        g->w1 = G_CYC_2CYCLE;
    } else {
        g = gDisplayListHead++;
        g->w0 = (G_SETOTHERMODE_H << 24) | 0x001402;
        g->w1 = G_CYC_1CYCLE;
    }
}

static void gfxClearZBuffer(void) {
    Gfx *gfx;

    gfx = gDisplayListHead++;
    gfx->w0 = (G_SETCIMG << 24) | 0x10013F;
#ifdef GLOVER_PORT
    gfx->w1 = (uintptr_t)&D_430;
#else
    gfx->w1 = (u32)&D_430;
#endif
    gfx = gDisplayListHead++;
    gfx->w0 = G_RDPPIPESYNC << 24;
    gfx->w1 = 0;
    gfx = gDisplayListHead++;
    gfx->w0 = (G_SETOTHERMODE_H << 24) | 0x001402;
    gfx->w1 = G_CYC_FILL;
    gfx = gDisplayListHead++;
    gfx->w0 = G_SETFILLCOLOR << 24;
    gfx->w1 = 0xFFFCFFFC;
    gfx = gDisplayListHead++;
    gfx->w0 = (G_FILLRECT << 24) | 0x4FC3BC;
    gfx->w1 = 0;
    gfx = gDisplayListHead++;
    gfx->w0 = G_RDPPIPESYNC << 24;
    gfx->w1 = 0;
}

void gfxCloseTask(s32 sprite, s32 flags) {
    s32 unused;
    Gfx *g;

    g = gDisplayListHead++;
    g->w0 = G_RDPFULLSYNC << 24;
    g->w1 = 0;

    g = gDisplayListHead++;
    g->w0 = G_ENDDL << 24;
    g->w1 = 0;

    gGfxTasks[sGfxTaskCount]->dataSize = (gDisplayListHead - (Gfx *)gGfxTasks[sGfxTaskCount]->dataPtr) * sizeof(Gfx);
    gGfxTaskDlSize[sGfxTaskCount] = gGfxTasks[sGfxTaskCount]->dataSize;

    if (gGfxTasks[sGfxTaskCount]->dataSize >= GFX_DL_MAX) {
        debugPrint(sprintf(gDebugBuf, "Overran the graphics list......."));
        return;
        debugCrash("GFX LIST");
    }

    gfxTaskSetMicrocode(sGfxTaskCount, sprite);
    gGfxTasks[sGfxTaskCount]->flags = flags;
    gGfxTasks[sGfxTaskCount]->framebuffer = gFramebuffers[gFrameIndex];

    if (flags == GFX_SWAPBUFFER) {
        unused = (gDisplayListHead - ((Gfx *)gGfxFrame + 0x820)) * sizeof(Gfx);
        gFrameIndex ^= 1;
    }

    sGfxTaskCount++;
}

static void gfxSendTasks(void) {
    s32 i;

    if (sGfxTaskCount == 1) {
        return;
    }
    osWritebackDCache(gGfxFrame, 0x2B230);
    i = 1;
    while (i < sGfxTaskCount) {
        osSendMesg(gGfxTaskQ, gGfxTasks[i], OS_MESG_BLOCK);
        gGfxTasksPending++;
        i++;
    }
}

static void gameLoop(void *arg) {
    SchedMsg *msg;

    msg = NULL;
    gPadPort = padInit();
    gPadPort = padInit();
    saveQueueClear();
    osCreateThread(&gControllerThread, 6, controllerThread, arg, &gControllerThread, sControllerThreadPri);
    osStartThread(&gControllerThread);
    saveProbe();
    osCreateMesgQueue(&gGameMesgQ, gGameMesgBuf, 8);
    schedAddClient(gSched, gGameClient, &gGameMesgQ);
    osCreateThread(&gGraphicsThread, 4, graphicsThread, arg, &gGraphicsThread, sGraphicsThreadPri);
    osStartThread(&gGraphicsThread);
    gScreenTick = 0;
    gCheatsOn = 0;

    if (gSaveSigned != 0) {
        saveLoadScores();
        saveLoadTimes();
        saveLoadSlots();
        saveLoadChecksums();
        saveRepair();
    } else {
        memcpy((u8 *)gHiScores, (u8 *)gHiScoresDefault, 0x30);
        memcpy((u8 *)gBestTimes, (u8 *)gBestTimesDefault, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 1, (u8 *)gBestTimesDefault + 0x1E * 1, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 2, (u8 *)gBestTimesDefault + 0x1E * 2, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 3, (u8 *)gBestTimesDefault + 0x1E * 3, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 4, (u8 *)gBestTimesDefault + 0x1E * 4, 0x1E);
        memcpy((u8 *)gBestTimes + 0x1E * 5, (u8 *)gBestTimesDefault + 0x1E * 5, 0x1E);
        saveStoreScores();
        saveStoreTimes();
        saveStoreSlots();
        saveStoreSignature();
        saveStoreChecksums();
        gInitials[0] = 0x42;
        gInitials[1] = 0x54;
        gInitials[2] = 0x41;
    }

    gGameState[0].mode = GAME_MODE_MENU;

    while (1) {
        osRecvMesg(&gGameMesgQ, (OSMesg *)&msg, OS_MESG_BLOCK);
        textQueueReap();

        if (msg->code == SCHED_FRAME_MSG) {
            if (gGameState[0].mode == GAME_MODE_LEVEL_SELECT) {
                levelSelect();
            } else if (gGameState[0].mode == GAME_MODE_MENU) {
                doMenu();
            } else if (gGameState[0].mode == GAME_MODE_TIME_TRIAL) {
                timeTrial();
            }
        }

        if (msg->code == SCHED_FRAME_MSG) {
            switch (gGameState[0].mode) {
                case GAME_MODE_LEVEL_SELECT:
                case GAME_MODE_TIME_TRIAL:
                    break;
                case GAME_MODE_MENU:
                    gUpdatedSinceDraw = 1;
                    D_801EC818 = 0;
                    gModeFrames++;
                    gModeTicks++;
                    break;
                case GAME_MODE_CUTSCENE:
                    if (!(gGameState[0].exitFlags & EXIT_FLAG_PENDING) && gGameState[0].level != LEVEL_OUTRO) {
                        if (padABStartHeld(gPadPort) != 0 ||
                            (gActors.sentinel.next->anim != NULL && gActors.sentinel.next->anim->ended != 0)) {
                            levelExitRequest(EXIT_SKIP_INTRO, 1, 1);
                        }
                    }
                    /* fallthrough */
                case GAME_MODE_LEVEL:
                    if (gModeFrames == 1) {
                        startDrawing("doPolu");
                    }
                    levelUpdate();
                    levelLateUpdate();
                    gUpdatedSinceDraw = 1;
                    D_801EC818 = 1;
                    if (gPaused == 0) {
                        gModeFrames++;
                    }
                    gModeTicks++;
                    levelTransition();
                    if (gGameOverTick != 0) {
                        gameOverUpdate();
                    }
                    gMenuStep = 0;
                    break;
                case GAME_MODE_END_OF_LEVEL:
                    eolScn();
                    break;
                case GAME_MODE_NEXT_LEVEL:
                    nextLevelStart();
                    break;
                case GAME_MODE_END_OF_WORLD:
                    eowScn();
                    break;
                case GAME_MODE_TO_WAYROOM:
                    wayroomStart();
                    break;
                case GAME_MODE_ERROR:
                    errorScn();
                    break;
                case GAME_MODE_LANGUAGE:
                    gUpdatedSinceDraw = 1;
                    selLang();
                    break;
            }
        }
    }
}

static void controllerThread(void *arg0) {
    OSMesgQueue mq;
    OSMesg mesgBuf[8];
    u8 client[8];
    s16 *msg = NULL;
    s32 wasBusy;

    osCreateMesgQueue(&mq, mesgBuf, 8);
    schedAddClient(&gSched, client, &mq);

    while (1) {
        if (sControllerBusy == 0) {
            osRecvMesg(&mq, (OSMesg *)&msg, OS_MESG_BLOCK);
            if (*msg == SCHED_FRAME_MSG) {
                gFrameStartCount = osGetCount();
                profNewFrame();
                profStart(PROF_CONTROL, "CONTROL");
                osContStartReadData(&gSiMesgQ);
                osRecvMesg(&gSiMesgQ, NULL, OS_MESG_BLOCK);
                osContGetReadData(gContPads);
                if (gDemoMode == 2) {
                    padReadDemo(gPadPort);
                } else {
                    padRead(gPadPort);
                }
                profStop(PROF_CONTROL);
                if (gSaveQueue[0] != SAVE_CMD_NONE) {
                    wasBusy = sControllerBusy;
                    sControllerBusy = 1;
                    switch (gSaveQueue[0]) {
                        case SAVE_CMD_WRITE_SCORES:
                            eepWriteScores();
                            break;
                        case SAVE_CMD_READ_SCORES:
                            eepReadScores();
                            break;
                        case SAVE_CMD_WRITE_TIMES:
                            eepWriteTimes();
                            break;
                        case SAVE_CMD_READ_TIMES:
                            eepReadTimes();
                            break;
                        case SAVE_CMD_WRITE_SLOTS:
                            eepWriteSlots();
                            break;
                        case SAVE_CMD_READ_SLOTS:
                            eepReadSlots();
                            break;
                        case SAVE_CMD_CHECK_SIGNATURE:
                            eepCheckSignature();
                            break;
                        case SAVE_CMD_WRITE_SIGNATURE:
                            eepWriteSignature();
                            break;
                        case SAVE_CMD_WRITE_CHECKSUMS:
                            eepWriteChecksums();
                            break;
                        case SAVE_CMD_READ_CHECKSUMS:
                            eepReadChecksums();
                            break;
                    }
                    saveQueuePop();
                    sControllerBusy = wasBusy;
                }
            }
        }
    }
}

static void graphicsThread(void *arg0) {
    s32 dlLen = 0;
    s16 *msg = NULL;
    f32 moved;
    f32 jumpDistSq;

    while (1) {
        osRecvMesg(&gGfxMesgQ, (OSMesg *)&msg, OS_MESG_BLOCK);
        switch (*msg) {
        case SCHED_FRAME_MSG:
            if (gGfxTasksPending == 0) {
                if (gDrawRequest == 1) {
                    gDrawActive = 1;
                }
                if (gDrawRequest == 0) {
                    gDrawActive = 0;
                }
            }
            if (gGameState[0].level >= LEVEL_INTRO) {
                if (gActors.sentinel.next->anim == NULL || gActors.sentinel.next->anim->ended == 0) {
                    gCamEye.pos = gCamColSphEye.pos;
                    gCamera.lookAt.pos = gCamColSphLook.pos;
                }
                gPlayerActor.alpha = 0;
                gBall.alpha = 0;
            }
            gViewEye[gFrameIndex] = gCamEye.pos;
            gViewAt[gFrameIndex] = gCamera.lookAt.pos;
            camFaceLookAt();
            if (gGameState[0].mode != GAME_MODE_MENU && gGameState[0].mode != GAME_MODE_LEVEL_SELECT && gModeFrames >= 0xB && gGameState[0].level >= LEVEL_INTRO) {
                if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
                    jumpDistSq = 100000000.0f;
                } else {
                    jumpDistSq = 2500.0f;
                }
                if (angleDist(gCamEye.rot.x, gCamera.prevPitch) > 0.5 ||
                    angleDist(gCamEye.rot.y, gCamera.prevYaw) > 0.5 ||
                    (vec3DistSq(&gCamEye.pos, &gCamEye.prevPos) > jumpDistSq &&
                     (moved = (vec3DistSq(&gCamera.lookAt.pos, &gCamera.lookAt.prevPos) > jumpDistSq) ? 1.0f : 0.0f) != 0.0f)) {
                    gCamEye.prevPos = gCamEye.pos;
                    gCamera.lookAt.prevPos = gCamera.lookAt.pos;
                    gfxSetupView();
                }
            }
            if (gGfxFreeze != 0) {
                break;
            }
            if (gFrameIndex != 0) {
                gScreenSprs.dlNext = gScreenSprDl1;
            } else {
                gScreenSprs.dlNext = gScreenSprDl0;
            }
            gGfxFrameCount++;
            profStart(PROF_GRAPHICS, "GRAPHICS");
            gfxSendTasks();
            gGfxFrame = (u8 *)&gGfxFrames[gFrameIndex];
            gGfxTasks = &gGfxTaskPtrs[gFrameIndex * GFX_TASKS];
            gDisplayListHead = (Gfx *)(gGfxFrame + 0x4100);
            sGfxTaskCount = 1;
            gGfxTasks[sGfxTaskCount]->dataPtr = gDisplayListHead;
            gfxInitState();
            gfxClearZBuffer();
            gfxClearFramebuffer();
            gfxCloseTask(0, 0);
            if (gDrawActive == 0 && gDrawBackdropsOnly == 0) {
                goto swap;
            }
            profStop(PROF_GRAPHICS);
            if (gStatMtxBuilt == 0) {
                gStatMtxBuilt = 1;
                buildStatMtx();
            }
            profStart(PROF_GRAPHICS, "GRAPHICS");
            gfxSetupView();
            if (gGameState[0].mode == GAME_MODE_LEVEL_SELECT || gGameState[0].mode == GAME_MODE_TIME_TRIAL || gameModeHasWorld() != 0) {
                backdropPlaceAll();
            }
            backdropDrawAll();
            gfxCloseTask(1, 0);
            profStop(PROF_GRAPHICS);
            if (gDrawBackdropsOnly != 0) {
                goto swap;
            }
            if (gGameState[0].mode != GAME_MODE_ERROR) {
                if (gWorldFrozen == 0 && gModeFrames >= 3) {
                    meshAnimateAll();
                }
                gfxDrawScene();
            }
            profStart(PROF_GRAPHICS, "GRAPHICS");
            hudDraw();
            textQueueDraw();
            screenSprDrawOver();
            screenFadeDraw();
            gfxCloseTask(0, 0);
        swap:
            profDraw();
            gfxCloseTask(0, GFX_SWAPBUFFER);
            dlLen = gDisplayListHead - ((Gfx *)gGfxFrame + 0x820);
            screenFadeUpdate();
            profStop(PROF_GRAPHICS);
            break;
        case GFX_DONE_MSG:
            gGfxTasksPending--;
            break;
        }
    }
}

static void measureRetrace(void) {
    s32 start;
    s32 end;
    register f64 delta;

    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    start = osGetCount();
    osRecvMesg(&gGfxMesgQ, NULL, OS_MESG_BLOCK);
    end = osGetCount();

    gRetraceTicks = end - start;

    /* (f64)(u32)(end - start), spelled out: the bias by hand gives the
     * ROM's three instructions, with the 2^32 constant pooled in place. */
    {
        register s32 ticks;

        ticks = end;
        ticks -= start;
        delta = (f64)ticks;
        if (ticks < 0) {
            delta = delta + 4294967296.0;
        }
    }

    gCountsPerSecond = (D_80000300 == OS_TV_PAL) ? (delta * 50.0) : (delta * 60.0);
}

static void mainproc(void *arg) {
    s32 i;
    s32 mode;

    mode = 1;
    profInit();
    switch (D_80000300) {
    case OS_TV_PAL:
        while (1) {
        }
        break;
    case OS_TV_NTSC:
        schedCreate(&gSched, OS_VI_NTSC_LAN1, mode);
        break;
    case OS_TV_MPAL:
        schedCreate(&gSched, OS_VI_MPAL_LAN1, mode);
        break;
    }
    gFog.b = 0;
    gFog.g = 0;
    gFog.r = 0;
    osCreateMesgQueue(&gGfxMesgQ, gGfxMesgBuf, 8);
    schedAddClient(&gSched, &gGfxClient, &gGfxMesgQ);
    gGfxTaskQ = schedGetGfxTaskQ(&gSched);
    gGfxDoneMsg = GFX_DONE_MSG;
    osViSetSpecialFeatures(OS_VI_GAMMA_OFF | OS_VI_GAMMA_DITHER_ON | OS_VI_DIVOT_OFF | OS_VI_DITHER_FILTER_ON);
#ifdef GLOVER_PORT
    portHeapInit();
#else
    jallocInit(&gHeap, 0x80400000 - (s32)&gHeap);
#endif

    gGfxTasks = gGfxTaskPtrs;
    i = 0;
    while (i < GFX_TASKS) {
        gGfxTasks[i] = &gGfxTaskRecords[i];
        gGfxTasks[i]->type = 1;
        gGfxTasks[i]->taskFlags = 0;
        gGfxTasks[i]->ucodeSize = 0x1000;
        gGfxTasks[i]->ucodeDataSize = 0x800;
        gGfxTasks[i]->dramStack = (void *)((s32)&gDramStack & ~0xF);
        gGfxTasks[i]->dramStackSize = 0x400;
        gGfxTasks[i]->outputBuff = gGfxFifo;
        gGfxTasks[i]->outputBuffSize = &D_801F6030;
        gGfxTasks[i]->yieldDataPtr = &gGfxYieldBuf;
        gGfxTasks[i]->yieldDataSize = 0xC00;
        gGfxTasks[i]->next = 0;
        gGfxTasks[i]->flags = 0;
        gGfxTasks[i]->msgQ = &gGfxMesgQ;
        gGfxTasks[i]->msg = &gGfxDoneMsg;
        i++;
    }

    gGfxTasks = &gGfxTaskPtrs[GFX_TASKS];
    i = 0;
    while (i < GFX_TASKS) {
        gGfxTasks[i] = &gGfxTaskRecords[GFX_TASKS + i];
        gGfxTasks[i]->type = 1;
        gGfxTasks[i]->taskFlags = 0;
        gGfxTasks[i]->ucodeSize = 0x1000;
        gGfxTasks[i]->ucodeDataSize = 0x800;
        gGfxTasks[i]->dramStack = (void *)((s32)&gDramStack & ~0xF);
        gGfxTasks[i]->dramStackSize = 0x400;
        gGfxTasks[i]->outputBuff = gGfxFifo;
        gGfxTasks[i]->outputBuffSize = &D_801F6030;
        gGfxTasks[i]->yieldDataPtr = &gGfxYieldBuf;
        gGfxTasks[i]->yieldDataSize = 0xC00;
        gGfxTasks[i]->next = 0;
        gGfxTasks[i]->flags = 0;
        gGfxTasks[i]->msgQ = &gGfxMesgQ;
        gGfxTasks[i]->msg = &gGfxDoneMsg;
        i++;
    }

    gGfxFrame = (u8 *)&gGfxFrames[gFrameIndex];
    gGfxTasks = &gGfxTaskPtrs[gFrameIndex * GFX_TASKS];
    gFramebuffers[0] = gFramebuffer0;
    gFramebuffers[1] = gFramebuffer1;
    createMesgQueues();
    measureRetrace();
    crcInit();
    initLevelSystems();
    atanTableInit();
    mtxStackInit();
    camInit();
    textQueueInit();
    textLoadFonts();
    audioInit();
    stopDrawing("main");
    objBankLoad(OBJ_BANK_SYSTEM);
    gameLoop(arg);
}

void func_8013F2E4(void) {
    s32 i;

    for (i = 0; i <= 0xFFFFF; i++) {
        D_802B0D40[i] = 0;
    }
}

static void levelUpdate(void) {
    Vec3f ballVel;
    f32 zoom;

    ambSndUpdate();
    if (gCheatText != NULL) {
        cheatNameScroll();
    }
    profStart(PROF_MAIN, "Main");
    if (gWorldFrozen == 0) {
        gViewFov = (f32)gViewFov +
            (((-sViewFovStep * 3.0f > (f32)((gViewFovTarget - gViewFov) / 4))
                    ? -sViewFovStep * 3.0f
                    : (f32)((gViewFovTarget - gViewFov) / 4)) < sViewFovStep
                ? ((-sViewFovStep * 3.0f > (f32)((gViewFovTarget - gViewFov) / 4))
                        ? -sViewFovStep * 3.0f
                        : (f32)((gViewFovTarget - gViewFov) / 4))
                : sViewFovStep);
        if (gViewFov >= 0x31) {
            D_8028D8A4 = D_8028D8A8 = D_8028D8AC = 4.0f;
        } else {
            D_8028D8A4 = D_8028D8A8 = D_8028D8AC = 1.0f;
        }
        zoom = 301.87 / sqrtf((f32)(gViewFov * gViewFov * gViewFov));
        gCamZoomScale[0] = gCamZoomScaleBase[0] * zoom;
        gCamZoomScale[1] = (gCamZoomScaleBase[1] * zoom < 0.3) ? 0.3f : gCamZoomScaleBase[1] * zoom;
        gCamZoomScale[2] = (gCamZoomScaleBase[2] * zoom < 0.5) ? 0.5f : gCamZoomScaleBase[2] * zoom;
        debrisUpdateAll();
        texAnimatePalettes();
        texBlur((u8 *)gTexRestart->pixels, gTexRestart->width, gTexRestart->height);
        if (gGameState[0].level == LEVEL_ATLANTIS_BOSS) {
            texBlur((u8 *)gTexBubble->pixels, gTexBubble->width, gTexBubble->height);
        }
    }
    if (gameModeHasWorld() != 0) {
        if (gWorldFrozen == 0) {
            platRestSequence();
        }
        gCamera.unk1A0 = 1;
        if (gWorldFrozen == 0) {
            collectiblesUpdate();
            waterUpdate();
            spikesUpdate();
            pclUpdateAll();
            puzzlesUpdate();
            windUpdate();
            platsUpdate();
            buzzersUpdate();
        }
        tipsUpdate();
        profStop(PROF_MAIN);
    }
    if (gWorldFrozen == 0) {
        profStart(PROF_MAIN, "Main");
        if (gCamera.shotTimer == 0 || (gCamera.shotFreeze & 4) == 0) {
            nmeUpdateAll();
        }
        profStop(PROF_MAIN);
        footprintReap();
    }
    if (gameModeHasWorld() != 0 && gWorldFrozen == 0) {
        profStart(PROF_MAIN, "Main");
        gPlayer.unk532 = 0;
        ballVel = gBall.vel;
        gPlayerPrevPos = gPlayerActor.pos;
        gBallState.unk10C &= ~8;
        gBall.flags &= ~ACTOR_FLAG_TOUCHED_PLAYER;
        actorUpdate(&gPlayerActor);
        actorUpdate(&gBall);
        gBall.prevVel = ballVel;
    }
    if (gWorldFrozen == 0) {
        if (gControlMode == CONTROL_MODE_LOOK) {
            gCamera.prevYaw = gCamEye.rot.y;
        }
        actorUpdate(&gCamEye);
        gPlayer.bubbleFlags &= ~1;
        if (gCamera.shotTimer == 0 || (gCamera.shotFreeze & 2) == 0) {
            bulletUpdateAll();
        }
    }
    profStop(PROF_MAIN);
    profStart(PROF_MAIN, "Main");
    if (gWorldFrozen == 0) {
        if (gameModeHasWorld() != 0) {
            if (gGameState[0].mode != GAME_MODE_CUTSCENE) {
                playerControls();
                physicsLateUpdate();
                ballUpdate();
                playerUpdate();
                gPlayerActor.flags &= ~0x1000;
                gPlayer.unk520 = gPlayerActor.rot;
            }
        } else {
            physicsLateUpdate();
        }
    }
    if (gWorldFrozen == 0) {
        camUpdate();
        camSwing();
        shadowsProbe();
        lightsUpdate();
        if (gCamera.shotTimer == 0 || (gCamera.shotFreeze & 2) == 0) {
            ventsUpdate();
        }
        quakeUpdate();
        blursUpdate();
    }
    levelCodeUpdate();
    if (gCameos.count != 0 && gWorldFrozen == 0) {
        cameoUpdateAll();
    }
    profStop(PROF_MAIN);
}

#ifdef GLOVER_PORT
/* Host scheduler entry point for the in-level logic pass (W3). */
void portGameLevelUpdate(void) {
    levelUpdate();
}

/* One-time host setup for main's graphics-thread state that mainproc would
 * otherwise initialize.  The port's frame loop drives execution explicitly. */
void portGameGfxInit(void) {
    s32 i;

    osCreateMesgQueue(&gGfxMesgQ, gGfxMesgBuf, 8);
    gGfxDoneMsg = GFX_DONE_MSG;
    gGfxTasks = gGfxTaskPtrs;
    i = 0;
    while (i < GFX_TASKS) {
        gGfxTasks[i] = &gGfxTaskRecords[i];
        gGfxTasks[i]->type = 1;
        gGfxTasks[i]->taskFlags = 0;
        gGfxTasks[i]->ucodeSize = 0x1000;
        gGfxTasks[i]->ucodeDataSize = 0x800;
        gGfxTasks[i]->dramStack = (void *)((uintptr_t)&gDramStack & ~(uintptr_t)0xF);
        gGfxTasks[i]->dramStackSize = 0x400;
        gGfxTasks[i]->outputBuff = gGfxFifo;
        gGfxTasks[i]->outputBuffSize = &D_801F6030;
        gGfxTasks[i]->yieldDataPtr = &gGfxYieldBuf;
        gGfxTasks[i]->yieldDataSize = 0xC00;
        gGfxTasks[i]->next = 0;
        gGfxTasks[i]->flags = 0;
        gGfxTasks[i]->msgQ = &gGfxMesgQ;
        gGfxTasks[i]->msg = &gGfxDoneMsg;
        i++;
    }
    gGfxTasks = &gGfxTaskPtrs[GFX_TASKS];
    i = 0;
    while (i < GFX_TASKS) {
        gGfxTasks[i] = &gGfxTaskRecords[GFX_TASKS + i];
        gGfxTasks[i]->type = 1;
        gGfxTasks[i]->taskFlags = 0;
        gGfxTasks[i]->ucodeSize = 0x1000;
        gGfxTasks[i]->ucodeDataSize = 0x800;
        gGfxTasks[i]->dramStack = (void *)((uintptr_t)&gDramStack & ~(uintptr_t)0xF);
        gGfxTasks[i]->dramStackSize = 0x400;
        gGfxTasks[i]->outputBuff = gGfxFifo;
        gGfxTasks[i]->outputBuffSize = &D_801F6030;
        gGfxTasks[i]->yieldDataPtr = &gGfxYieldBuf;
        gGfxTasks[i]->yieldDataSize = 0xC00;
        gGfxTasks[i]->next = 0;
        gGfxTasks[i]->flags = 0;
        gGfxTasks[i]->msgQ = &gGfxMesgQ;
        gGfxTasks[i]->msg = &gGfxDoneMsg;
        i++;
    }
    gGfxFrame = (u8 *)&gGfxFrames[gFrameIndex];
    gGfxTasks = &gGfxTaskPtrs[gFrameIndex * GFX_TASKS];
    gFramebuffers[0] = gFramebuffer0;
    gFramebuffers[1] = gFramebuffer1;
}

/* One graphics-thread frame (the SCHED_FRAME_MSG body) without submitting
 * tasks to the scheduler.  Draw/state passes still run so their logic side
 * effects (animation stepping, camera cutscene tracking, mesh deformation,
 * HUD/fade updates) match the N64 frame loop. */
void portGameGraphicsFrame(void) {
    f32 moved;
    f32 jumpDistSq;
    s32 dlLen;

    if (gGfxTasksPending == 0) {
        if (gDrawRequest == 1) {
            gDrawActive = 1;
        }
        if (gDrawRequest == 0) {
            gDrawActive = 0;
        }
    }
    if (gGameState[0].level >= LEVEL_INTRO) {
        if (gActors.sentinel.next->anim == NULL || gActors.sentinel.next->anim->ended == 0) {
            gCamEye.pos = gCamColSphEye.pos;
            gCamera.lookAt.pos = gCamColSphLook.pos;
        }
        gPlayerActor.alpha = 0;
        gBall.alpha = 0;
    }
    gViewEye[gFrameIndex] = gCamEye.pos;
    gViewAt[gFrameIndex] = gCamera.lookAt.pos;
    camFaceLookAt();
    if (gGameState[0].mode != GAME_MODE_MENU && gGameState[0].mode != GAME_MODE_LEVEL_SELECT &&
        gModeFrames >= 0xB && gGameState[0].level >= LEVEL_INTRO) {
        if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
            jumpDistSq = 100000000.0f;
        } else {
            jumpDistSq = 2500.0f;
        }
        if (angleDist(gCamEye.rot.x, gCamera.prevPitch) > 0.5 ||
            angleDist(gCamEye.rot.y, gCamera.prevYaw) > 0.5 ||
            (vec3DistSq(&gCamEye.pos, &gCamEye.prevPos) > jumpDistSq &&
             (moved = (vec3DistSq(&gCamera.lookAt.pos, &gCamera.lookAt.prevPos) > jumpDistSq) ? 1.0f : 0.0f) != 0.0f)) {
            gCamEye.prevPos = gCamEye.pos;
            gCamera.lookAt.prevPos = gCamera.lookAt.pos;
            gfxSetupView();
        }
    }
    if (gGfxFreeze != 0) {
        return;
    }
    if (gFrameIndex != 0) {
        gScreenSprs.dlNext = gScreenSprDl1;
    } else {
        gScreenSprs.dlNext = gScreenSprDl0;
    }
    gGfxFrameCount++;
    gGfxFrame = (u8 *)&gGfxFrames[gFrameIndex];
    gGfxTasks = &gGfxTaskPtrs[gFrameIndex * GFX_TASKS];
    gDisplayListHead = (Gfx *)(gGfxFrame + 0x4100);
    sGfxTaskCount = 1;
    gGfxTasks[sGfxTaskCount]->dataPtr = gDisplayListHead;
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        portGfxBeginFrame();
        if (gDrawActive != 0) {
            portGfxClear(gFog.r, gFog.g, gFog.b);
        } else {
            portGfxClear(0, 0, 0);
        }
    }
#endif
    gfxInitState();
    gfxClearZBuffer();
    gfxClearFramebuffer();
    gfxCloseTask(0, 0);
    if (gDrawActive == 0 && gDrawBackdropsOnly == 0) {
        goto swap;
    }
    if (gStatMtxBuilt == 0) {
        gStatMtxBuilt = 1;
        buildStatMtx();
    }
    gfxSetupView();
    if (gGameState[0].mode == GAME_MODE_LEVEL_SELECT || gGameState[0].mode == GAME_MODE_TIME_TRIAL ||
        gameModeHasWorld() != 0) {
        backdropPlaceAll();
    }
    backdropDrawAll();
    gfxCloseTask(1, 0);
    if (gDrawBackdropsOnly != 0) {
        goto swap;
    }
    if (gGameState[0].mode != GAME_MODE_ERROR) {
        if (gWorldFrozen == 0 && gModeFrames >= 3) {
            meshAnimateAll();
        }
        gfxDrawScene();
    }
    hudDraw();
    textQueueDraw();
    screenSprDrawOver();
    screenFadeDraw();
    gfxCloseTask(0, 0);
swap:
    gfxCloseTask(0, GFX_SWAPBUFFER);
    dlLen = (s32)(gDisplayListHead - ((Gfx *)gGfxFrame + 0x820));
    (void)dlLen;
#ifdef GLOVER_PORT
    if (portGfxReady()) {
        portGfxEndFrame();
    }
#endif
    screenFadeUpdate();
}
#endif

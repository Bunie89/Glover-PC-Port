#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "cheat.h"
#include "collide.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "jalloc.h"
#include "landload.h"
#include "levplat.h"
#include "libsn.h"
#include "light.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "nme.h"
#include "nmeai.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "prof.h"
#include "records.h"
#include "savegame.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"

/* .bss, in the order debug.h declares them. This object's by position
 * between seam records (owner ruling of 2026-12-09, second set):
 * notes/matching/debug.md. */
Cam D_802978E8;
Texture *gTexRestart;
Texture *gTexBubble;
Texture *gTexShadow;
Texture *gTexAiWake;
Texture *gTexBlastRing;
Texture gFadeTex[1];
Texture *gTexGlovePrint;
Actor gBallSphereActors[3];
u32 gCheatsOn;
Texture *gTexAiRipple;


typedef struct Slot {
    /* 0x00 */ s32 flags;
    /* 0x04 */ u8 pad04[0x4C];
} Slot;

extern u16 gFramebuffer0[];

/* --- debugControls (debug/free camera) --- */

/* .data, in the ROM's order. D_801EFCB0 is an unreferenced word the layout
 * requires: notes/matching/debug.md. */
static u8 D_801EFCB0[4] = { 0, 0, 0, 1 };
/* The platform the debug warp is on, the bias texBlur adds to each averaged
 * byte, and the number of the next screenshot ("c:\n64%04d.bmp"). */
static Plat *sDebugWarpPlat = NULL;
static s32 sBlurBias = 2;
static s32 sScreenShotCount = 0;

#ifdef GLOVER_PORT
/* gActBehFlags is gActBeh + 0x44. */
#define gActBehFlags ((Slot *)((u8 *)gActBeh + 0x44))
#else
extern Slot gActBehFlags[];
#endif
extern char D_802846F8[];
extern Level gLevels[];

extern u32 strlen(const char *s);

extern s32 sprintf(void *buf, void *fmt, ...);

static void debugControls(void);
static void takeScreenShot(void);
static void mdlSetTranslucent(MdlNode *node);
static void actorSetTranslucent(Actor *actor);

/* The rcsid pair stays ahead of everything that emits rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* Once a frame, from the in-level modes: the debug keys, the pause menu and
 * the cheat-code display, then (unless frozen) the look-at point 100 units
 * ahead of the eye along its pitch and yaw. */
void levelLateUpdate(void) {
    Vec3f dir;

    debugControls();
    pauseMenuUpdate();
    cheatCodeDraw();
    if (gCheatsOn & CHEAT_BIT(CHEAT_CONTROL_BALL)) {
        ballCamModeEnter();
    }
    if (gCamera.tracking == 0 && gWorldFrozen == 0) {
        dir.x = 0.0f;
        dir.y = 0.0f;
        dir.z = 100.0f;
        vec3RotateAxis(&dir, &dir, -gCamEye.rot.x, AXIS_X);
        vec3RotateY(&dir, &dir, gCamEye.rot.y);
        gCamera.lookAt.pos.x = gCamEye.pos.x + dir.x;
        gCamera.lookAt.pos.y = gCamEye.pos.y + dir.y;
        gCamera.lookAt.pos.z = gCamEye.pos.z + dir.z;
    }
}

/* The debug keys on controller 4 (gPads[4]): C-left/C-right warp the player
 * (and the ball, when it is the player's) to the previous/next platform of
 * gPlatList and move the camera with it; the rest are one-line handlers
 * (camera offsets, music, lights, physics, demo save, ball hit). The odd
 * spellings are the ROM's: notes/matching/debug.md. */
static void debugControls(void) {
    Vec3f oldPos;
    Plat *p;
    Actor *act;
    s32 count;
    s32 found;
    s32 mode;
    s32 i;
    f32 t;

    if (*(u32 *)&gPads[4].pressed[PAD_CLEFT] & 0xFFFF0000) {
        count = 0;
        found = 0;
        for (p = gPlatList.sentinel.next; p != &gPlatList.sentinel; p = p->next) {
            /* A branch, not `count += ...`: notes/matching/debug.md. */
            if (!(p->flags & PLAT_FLAG_NO_MODEL)) {
                count++;
            }
            if (p == sDebugWarpPlat) {
                found = 1;
            }
        }
        if (count == 0) {
            return;
        }
        /* The loop above leaves p at the list head, which is where the walks
         * below start when the current selection is not in the list. */
        oldPos = gPlayerActor.pos;
        if (gPads[4].pressed[PAD_CRIGHT]) {
            if (found) {
                for (p = gPlatList.sentinel.next; p != sDebugWarpPlat; p = p->next) {
                    ;
                }
            }
            while (p == &gPlatList.sentinel || (p->flags & PLAT_FLAG_NO_MODEL) ||
                   (p == sDebugWarpPlat && count >= 2)) {
                p = p->next;
            }
        } else if (gPads[4].pressed[PAD_CLEFT]) {
            if (found) {
                for (p = gPlatList.sentinel.next; p != sDebugWarpPlat; p = p->prev) {
                    ;
                }
            }
            while (p == &gPlatList.sentinel || (p->flags & PLAT_FLAG_NO_MODEL) ||
                   (p == sDebugWarpPlat && count >= 2)) {
                p = p->prev;
            }
        }
        sDebugWarpPlat = p;
        mode = gPlayerActor.stats->state;
        if (mode == PLAYER_STATE_BALL || mode == 14) {
            act = &gBall;
            gBall.pos = sDebugWarpPlat->act.pos;
            if (sDebugWarpPlat->str != NULL) {
                if (1.0f < sDebugWarpPlat->str->a.y) {
                    t = sDebugWarpPlat->str->a.y;
                } else {
                    t = 1.0f;
                }
                act->pos.y += act->radius + sDebugWarpPlat->halfExt.y * sDebugWarpPlat->act.scale.y / t;
            } else {
                gBall.pos.y += gBall.radius + sDebugWarpPlat->halfExt.y;
            }
            act->prevPos = act->pos;
            act->vel = gVec3Zero;
            act->vel.y -= gGravity;
            if (!(sDebugWarpPlat->flags & PLAT_FLAG_INTANGIBLE)) {
                /* Chained, as the ROM requires: notes/matching/debug.md. */
                act->col->plats[0] = act->col->plats[1] = sDebugWarpPlat;
            }
        }
        act = &gPlayerActor;
        gPlayerActor.pos = sDebugWarpPlat->act.pos;
        if (sDebugWarpPlat->str != NULL) {
            if (1.0f < sDebugWarpPlat->str->a.y) {
                t = sDebugWarpPlat->str->a.y;
            } else {
                t = 1.0f;
            }
            act->pos.y += act->radius + sDebugWarpPlat->halfExt.y * sDebugWarpPlat->act.scale.y / t;
        } else {
            gPlayerActor.pos.y += gPlayerActor.radius + sDebugWarpPlat->halfExt.y;
        }
        act->prevPos = act->pos;
        act->vel = gVec3Zero;
        act->vel.y -= gGravity;
        if (!(sDebugWarpPlat->flags & PLAT_FLAG_INTANGIBLE)) {
            act->col->plats[0] = act->col->plats[1] = sDebugWarpPlat;
        }
        /* Save the previous eye/target (the Vec3f behind each), then move both by
         * the player's warp. Spelled as element [1]: notes/matching/debug.md. */
        (&gCamEye.pos)[1] = gCamEye.pos;
        (&gCamera.lookAt.pos)[1] = gCamera.lookAt.pos;
        gCamEye.pos.x -= oldPos.x;
        gCamEye.pos.y -= oldPos.y;
        gCamEye.pos.z -= oldPos.z;
        gCamera.lookAt.pos.x -= oldPos.x;
        gCamera.lookAt.pos.y -= oldPos.y;
        gCamera.lookAt.pos.z -= oldPos.z;
        gCamEye.pos.x += gPlayerActor.pos.x;
        gCamEye.pos.y += gPlayerActor.pos.y;
        gCamEye.pos.z += gPlayerActor.pos.z;
        gCamera.lookAt.pos.x += gPlayerActor.pos.x;
        gCamera.lookAt.pos.y += gPlayerActor.pos.y;
        gCamera.lookAt.pos.z += gPlayerActor.pos.z;
    }
    if (gPads[4].pressed[PAD_L]) {
        gSaveSlots[gSaveSlotIndex].levelsDone = gSaveSlots[gSaveSlotIndex].levelsAllGaribs = -1;
    }
    if (gPads[4].pressed[PAD_Z]) {
        gProfDisplay = (gProfDisplay + 1) % 3;
    }
    if (gPads[4].down[PAD_Z]) {
        if (gPads[4].stickX >= 0x10) {
            D_802978E8.unk0C.x += 10.0;
        }
        if (gPads[4].stickX < -0xF) {
            D_802978E8.unk0C.x -= 10.0;
        }
        if (gPads[4].stickY >= 0x10) {
            D_802978E8.unk0C.z += 10.0;
        }
        if (gPads[4].stickY < -0xF) {
            D_802978E8.unk0C.z -= 10.0;
        }
        if (gPads[4].down[PAD_B]) {
            D_802978E8.unk0C.y += 10.0;
        }
        if (gPads[4].down[PAD_A]) {
            D_802978E8.unk0C.y -= 10.0;
        }
    } else {
        if (gPads[4].stickX > 0) {
            D_802978E8.unk00.x += 10.0;
        }
        if (gPads[4].stickX < 0) {
            D_802978E8.unk00.x -= 10.0;
        }
        if (gPads[4].stickY > 0) {
            D_802978E8.unk00.z -= 10.0;
        }
        if (gPads[4].stickY < 0) {
            D_802978E8.unk00.z += 10.0;
        }
        if (gPads[4].down[PAD_B]) {
            D_802978E8.unk00.y += 10.0;
        }
        if (gPads[4].down[PAD_A]) {
            D_802978E8.unk00.y -= 10.0;
        }
    }
    D_802978E8.unk0C.x = (D_802978E8.unk0C.x < 10.0f) ? 10.0f : D_802978E8.unk0C.x;
    D_802978E8.unk0C.y = (D_802978E8.unk0C.y < 10.0f) ? 10.0f : D_802978E8.unk0C.y;
    D_802978E8.unk0C.z = (D_802978E8.unk0C.z < 10.0f) ? 10.0f : D_802978E8.unk0C.z;
    if (gPads[4].pressed[PAD_DLEFT]) {
        musicPlay((gMusicSong - 1) % 61);
    }
    if (gPads[4].down[PAD_DRIGHT]) {
        lightTurnBy(&gLights, 0, 0.0f, 0.2f);
        lightTurnBy(&gLights, 1, 0.0f, 0.2f);
    }
    if (gPads[4].pressed[PAD_DRIGHT]) {
        musicPlay((gMusicSong + 1) % 61);
    }
    if (gPads[4].down[PAD_DUP]) {
        colourPuffRing(&gPlayerActor.pos);
    }
    if (gPads[4].down[PAD_DDOWN]) {
        lightTurnBy(&gLights, 0, -0.2f, 0.0f);
        lightTurnBy(&gLights, 1, -0.2f, 0.0f);
    }
    if (gCheatsOn & CHEAT_BIT(CHEAT_CALL_BALL)) {
        if (gPads[gPadPort].pressed[PAD_L] != 0) {
            if (playerHoldsBall() == 0) {
                if (gBall.owner != &gPlayerActor) {
                    nmeReleaseBall();
                    /* Through one pointer, as the ROM requires: notes/matching/debug.md. */
                    act = &gBall;
                    act->pos = gPlayerActor.pos;
                    act->pos.y += act->radius + 20.0f;
                    act->vel.x = act->vel.y = act->vel.z = 0.0f;
                    act->prevPos = act->pos;
                    gBallInactive = 0;
                    gBall.flags = gActBehFlags[gBallState.kind].flags;
                }
            }
        }
    }
    if (gPads[4].pressed[PAD_R]) {
        if (gPhysicsOn == 0) {
            gPhysicsOn = 1;
            gPlayerActor.beh->accel /= 3.0f;
        } else {
            gPhysicsOn = 0;
            gPlayerActor.beh->accel *= 3.0f;
        }
    }
    act = (gPlayerActor.stats->state == PLAYER_STATE_BALL) ? &gBall : &gPlayerActor;
    if (gPads[4].down[PAD_A]) {
        if (gPads[4].pressed[PAD_B]) {
            if (gDemoMode == 1) {
                /* Close the record with -1 and write it to the host. */
                *gDemoCursor = -1;
                gDemoCursor++;
                sprintf(D_802846F8, "c:\\n64\\oddballs\\incbins\\records\\%s.moo",
                        gLevels[gGameState[0].level].name);
                for (i = 0; i < strlen(D_802846F8); i++) {
                    if (D_802846F8[i] == ' ') {
                        D_802846F8[i] = '_';
                    }
                }
                gDemoFile = PCopen(D_802846F8, 0);
                /* `i` again, as the ROM requires: notes/matching/debug.md. */
                i = (u8 *)gDemoCursor - (u8 *)gDemoRecord;
                if (i & 0xF) {
                    /* `+=`, as the ROM requires: notes/matching/debug.md. */
                    i += 0x10 - i % 0x10;
                }
                *(s32 *)gDemoRecord = i;
                PCwrite(gDemoFile, gDemoRecord, i);
                PCclose(gDemoFile);
                jfree(&gDemoRecord);
                gDemoMode = 0;
            }
            gGameState[0].mode = GAME_MODE_MENU;
            gPalAnimTexCount = 0;
            levelQuit();
            return;
        }
    }
    if (gPads[4].down[PAD_CUP]) {
        act->vel.y += 2.0f;
        if (act == &gPlayerActor) {
            gPlayerActor.stats->state = PLAYER_STATE_WALK;
        }
    }
    if (gPads[4].down[PAD_CDOWN]) {
        act->vel.y -= 2.0f;
    }
    if (gPads[4].pressed[PAD_START]) {
        ballHit();
    }
}

void texBlur(u8 *buf, u32 count, u32 stride) {
    u32 i;
    u32 j;
    u32 k;
    u32 size;
    u32 last;

    k = 0;
    for (i = 0; i < count; i++) {
        size = count * stride;
        last = size - 1;
        for (j = 0; j < count; j++, k++) {
            buf[k] = ((u32)(buf[(k + 1) % size] + buf[(k + last) % size] +
                            buf[(k + stride) % size] +
                            buf[(k - stride + size) % size]) >> 2) +
                     sBlurBias;
        }
    }
}

/* Screenshot: writes the 320x240 framebuffer to c:\n64NNNN.bmp on the
 * development host as a 24-bit BMP, bottom row first. */
static void takeScreenShot(void) {
    char name[16];
    u8 line[320 * 4];
    u16 *fb = gFramebuffer0;
    u8 hdr[0x36] = {
        'B', 'M',               /* bfType */
        0x36, 0x84, 0x03, 0x00, /* bfSize: 0x38436 = 0x36 + 320 * 240 * 3 */
        0x00, 0x00, 0x00, 0x00, /* bfReserved1, bfReserved2 */
        0x36, 0x00, 0x00, 0x00, /* bfOffBits */
        0x28, 0x00, 0x00, 0x00, /* biSize */
        0x40, 0x01, 0x00, 0x00, /* biWidth: 320 */
        0xF0, 0x00, 0x00, 0x00, /* biHeight: 240 */
        0x01, 0x00,             /* biPlanes */
        0x18, 0x00,             /* biBitCount: 24 */
        0x00, 0x00, 0x00, 0x00, /* biCompression */
        0x00, 0x84, 0x03, 0x00  /* biSizeImage: 0x38400 */
    };
    s32 fd;
    s32 x;
    s32 y;
    s32 i;
    u16 c;
    s32 t;

    stopDrawing("scchot");
    gGfxFreeze = 1;
    debugPrint(sprintf(gDebugBuf, "==================\n"));
    debugPrint(sprintf(gDebugBuf, "Taking screen shot\n"));
    sprintf(name, "c:\\n64%04d.bmp", sScreenShotCount++);
    fd = PCopen(name, 0);
    if (fd == -1) {
        startDrawing("scsho");
        debugPrint(sprintf(gDebugBuf, "FILEERROR:could not open file:\n"));
        return;
    }
    PCwrite(fd, hdr, 0x36);
    y = 239;
    while (y >= 0) {
        for (x = 0, i = 0; x < 320; x++) {
            c = fb[y * 320 + x];
            t = (c >> 1) << 3;
            line[i] = t;
            i++;
            t = (c >> 6) << 3;
            line[i] = t;
            i++;
            t = (c >> 11) << 3;
            line[i] = t;
            i++;
        }
        y--;
        PCwrite(fd, line, 0x3C0);
    }
    PCclose(fd);
    gGfxFreeze = 0;
    startDrawing("bum");
}

/* A colour curve on three u8 channels passed by pointer (landload.c passes
 * the fog colour): the first and third darken, t / (k * (1 - t/255) + 1),
 * the second brightens, t + k * (1 - t/255) * t; each is clamped to 255.
 * The variables are the ROM's: notes/matching/debug.md. */
void colourTintGreen(u8 *red, u8 *green, u8 *blue) {
    u8 r;
    u8 g;
    u8 b;
    f32 t;
    f32 f0;
    f32 f1;
    f32 f2;
    f32 x;

    r = *red;
    g = *green;
    b = *blue;

    /* Channel 1: darken by 0.086. */
    f0 = r;
    x = 1.0f / 255.0f;
    x = f0 * x;
    x = 1.0f - x;
    t = f0 / (x * 0.086 + 1.0);
    if (t > 255.0f) {
        t = 255.0f;
    }
    r = t;

    /* Channel 2: brighten by 0.04. */
    f1 = g;
    x = 1.0f / 255.0f;
    x = f1 * x;
    x = 1.0f - x;
    t = x * 0.04 * f1 + f1;
    if (t > 255.0f) {
        t = 255.0f;
    }
    g = t;

    /* Channel 3: darken by 0.06. */
    f2 = b;
    x = 1.0f / 255.0f;
    x = f2 * x;
    x = 1.0f - x;
    t = f2 / (x * 0.06 + 1.0);
    if (t > 255.0f) {
        t = 255.0f;
    }
    b = t;

    *red = r;
    *green = g;
    *blue = b;
}

/* `inline`, as the ROM shows: notes/matching/debug.md. */
static inline void mdlSetTranslucent(MdlNode *node) {
    node->flags.h.h32 |= 2;
    if (node->child != NULL) {
        mdlSetTranslucent(node->child);
    }
    if (node->next != NULL) {
        mdlSetTranslucent(node->next);
    }
}

static void actorSetTranslucent(Actor *actor) {
    actorUnlink(actor);
    if (actor->model != NULL) {
        mdlSetTranslucent(actor->model->root);
    }
    actorLink(actor);
}

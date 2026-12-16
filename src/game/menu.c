/*
 * The front end's state machine and what every screen shares.
 *
 * doMenu runs in game mode 1, once a tick: on the first tick it sets the
 * scene up, then it turns the pad into a MenuInput code and calls
 * menuRunState, which runs the current State's handler slots in turn
 * (sMenuStates holds one State per MenuScreen: seven slots, a cursor and a
 * list of MenuItems; a slot returning non-zero moves to the next, and past
 * the last gMenuState becomes the queued gMenuNextState). The flow: the
 * boot logos lead to the title; START goes to the save slots, whose
 * CONTINUE enters the saved game and NEW GAME runs name entry and the
 * difficulty screen; PRACTICE and TIME TRIAL start the game directly;
 * OPTIONS leads on to the credits and the records; the hidden first item
 * opens the level select, and 600 idle ticks start the demo. A screen's
 * usual slots are init (menuFadeOpen, fgObjCreate, fgSwingInit), update
 * (draw, menuNavigate, fgSwingArrive) and exit (fgSwingLeave until the fade
 * has closed, then free everything and call the chosen item's onLeave).
 *
 * Also here: the two fade sprites that slide across between screens
 * (menuFade*), the foreground "FGObj" actors that swing in and out (fgObj*,
 * fgSwing*), the boot logo screens, and killTitle, which tears the front
 * end down on every way out of it.
 *
 * Matching notes and the carve's history: notes/matching/menu.md.
 */
#include <stdio.h>
#include "common.h"
#include "types.h"
#include "PR/os_system.h"
#include "actor.h"
#include "anim.h"
#include "cameo.h"
#include "camera.h"
#include "crc.h"
#include "draw.h"
#include "input.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "lzss.h"
#include "main.h"
#include "maths.h"
#include "namescr.h"
#include "nmetype.h"
#include "objbank.h"
#include "options.h"
#include "particle.h"
#include "platform.h"
#include "records.h"
#include "savegame.h"
#include "sched.h"
#include "screen.h"
#include "sequencer.h"
#include "slotsel.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "title.h"
#include "wind.h"

/* The object's .bss, in address order, ahead of game.h and menu.h (the
 * .bss rule; notes/matching/menu.md). gHighlightB and D_801F6408 are global
 * because a static would be aligned lower (notes/BSS_ALIGNMENT.md). */
/* The menu's light. */
static LightNode sMenuLight;
/* The backdrop node the logo screens draw (game.c loads it too). */
Backdrop *gMenuBackdrop;
f32 gFgSwingAmp[4];
/* UNKNOWN: 0x78 bytes nothing references. */
static u8 D_801F60B0[0x78];
s32 gFgSwingStage[5];
static s32 sMenuItemCount;
/* UNKNOWN: 0x1D0 bytes nothing references (four ScreenSpr's size). */
static u8 D_801F6140[0x1D0];
/* Two highlight sprites whose colour (unk20..unk23) highlightPulse pulses.
 * The instruction stream addresses only those bytes; that they are ScreenSpr is
 * read off the spacing (0x78: 0x74 on the global ladder, and the second ends
 * at gMenuCursorX) and the member. */
static ScreenSpr sHighlightA;
ScreenSpr gHighlightB;
s32 gMenuCursorX;
s32 gMenuCursorY;
/* UNKNOWN: 0x28 bytes nothing references; the four in front are the
 * ladder's padding. */
u8 D_801F6408[0x28];
static f32 sFgSwingSpeed[4];
/* The two fade sprites, "fade1.bmp" and "fade2.bmp". */
static ScreenSpr sMenuFadeSprites[2];
s32 gMenuFadeAlpha;

#include "game.h"
#include "menu.h"

/* The fade's direction (-1, 0, +1) and speed, its "busy" flag, and whether
 * the sprites are loaded. */
static f32    sMenuFadeSpeed;
static s32    sMenuFadeLoaded;
static State  sMenuStates[MENU_COUNT];
static u32    sHighlightAlpha;
static u32    sHighlightTarget;
static s32    D_801E58B0;
/* Per-actor rest x, rest y and a rest rotation term, eight slots each (the
 * three arrays are 0x20 apart), and the swing amplitudes and speeds. The
 * rotation term is read from unk78[1] and written back, displaced, to
 * unk78[0]: +0x7C and +0x78 in the ROM. */
static f32    sFgRestX[8];
static f32    sFgRestY[8];
static f32    sFgRestRot[8];
/* Per-slot kind, start tick and bounce factor (initialised data), and the
 * divisor that turns an amplitude into the rotation term. */
static s32    sFgSwingDelay[4];
static f32    sFgSwingBounce[4];
static f32    sFgSwingRotDiv;
static s32    sFgSwingTick;
/* The logo screens' tick counter (unsigned: every test on it is sltiu) and
 * which screen is up. */
static u32    sLogoTick;
static s16    sLogoScreen;
/* The menu cursor sprite. */
extern Unk801F1B24 gPclTex[];
/* The stick's repeat delay. */
static s16    sMenuStickDelay;
/* The cursor sprite's target scale (menuNavigate). */
static f32    sMenuCursorScale;
extern u8     gFramebuffer0[];
extern u8     gFramebuffer1[];

int  abs(int x);
static s32 menuNextStep(s32 *step);

/* The "$Revision" pair every source file emits; it must precede all rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

static void menuItemNop(void) {
}

/* Waits for the fade to close, then black, both fades at 300, both
 * framebuffers cleared, and on to the time trial (game mode 0xF). Matching
 * (the early return): notes/matching/menu.md. */
s32 timeTrialStart(MenuInput *input, State *state) {
    if (gMenuFadeDone == 0) {
        menuFadeWait();
        return 0;
    }
    fadeSetRgb(0, 0, 0);
    gGameState[0].fade = 300;
    gGameState[0].fadeTarget = 300;
    screenFadeUpdate();
    memFill(gFramebuffer0, 0, 0x25800);
    memFill(gFramebuffer1, 0, 0x25800);
    cheatStart(GAME_MODE_TIME_TRIAL);
    return 1;
}

/* As timeTrialStart, into the practice level: slot 6 of the save table is
 * cleared and made current. */
static s32 practiceStart(MenuInput *input, State *state) {
    if (gMenuFadeDone == 0) {
        menuFadeWait();
        return 0;
    }
    gPracticeMode = 1;
    fadeSetRgb(0, 0, 0);
    gGameState[0].fade = 300;
    gGameState[0].fadeTarget = 300;
    screenFadeUpdate();
    stopDrawing("practice");
    memFill(gFramebuffer0, 0, 0x25800);
    memFill(gFramebuffer1, 0, 0x25800);
    killTitle();
    gSaveSlotIndex = 6;
    memZero(&gSaveSlots[gSaveSlotIndex], sizeof(SaveSlot));
    gSaveSlots[gSaveSlotIndex].difficulty = DIFFICULTY_NORMAL;
    gameInitNew();
    stNewLevel(LEVEL_ASSAULT_COURSE);
    gMenuState = MENU_TITLE;
    gMenuNextState = MENU_NONE;
    gMenuStep = 0;
    gScreenTick = 0;
    gBannerSwayOff = 0x1F;
    return 1;
}

/* Drops both fade sprites' tiles. __inline and not static for the same
 * reason as menuFadeLoad below: killTitle contains an open-coded copy. */
__inline void menuFadeFree(void) {
    screenSprFree(&sMenuFadeSprites[0]);
    screenSprFree(&sMenuFadeSprites[1]);
    sMenuFadeLoaded = 0;
}

/* Loads the two fade sprites and parks them off screen, left and right.
 * __inline and not static: the ROM has this body out of line and again
 * open-coded in menuFadeClose and menuFadeOpen. */
__inline void menuFadeLoad(void) {
    screenObjAdd(&sMenuFadeSprites[0], "fade1.bmp", 0xA0, 0x78, 0, 1);
    screenObjAdd(&sMenuFadeSprites[1], "fade2.bmp", 0xA0, 0x78, 0, 1);
    sMenuFadeSprites[0].x = -250.0f;
    sMenuFadeSprites[1].x = 550.0f;
    sMenuFadeSprites[0].scaleY = sMenuFadeSprites[1].scaleY = 0x2454;
    sMenuFadeSprites[0].scaleX = sMenuFadeSprites[1].scaleX = 0x32C8;
    sMenuFadeSprites[0].r = sMenuFadeSprites[0].g = sMenuFadeSprites[0].b =
        sMenuFadeSprites[1].r = sMenuFadeSprites[1].g = sMenuFadeSprites[1].b = 0;
    sMenuFadeSprites[0].belowText = 0;
    sMenuFadeSprites[1].belowText = 0;
    gMenuFadeDir = MENU_FADE_STILL;
    sMenuFadeLoaded = 1;
}

/* Starts the fade sprites closing in: direction +1, speed 1.2, opaque. */
void menuFadeClose(void) {
    if (sMenuFadeLoaded == 0) {
        menuFadeLoad();
    }
    sMenuFadeSprites[0].x = -220.0f;
    sMenuFadeSprites[1].x = 520.0f;
    gMenuFadeDir = MENU_FADE_CLOSE;
    sMenuFadeSpeed = 1.2f;
    gMenuFadeAlpha = 0xFF;
}

void menuFadeWait(void) {
}

/* Starts the fade sprites opening out from the centre: direction -1, speed
 * 1.5. */
void menuFadeOpen(void) {
    if (sMenuFadeLoaded == 0) {
        menuFadeLoad();
    }
    sMenuFadeSprites[0].x = 178.0f;
    sMenuFadeSprites[1].x = 122.0f;
    gMenuFadeDir = MENU_FADE_OPEN;
    sMenuFadeSpeed = 1.5f;
}

/* Moves the fade sprites: both at y 520 (120 once gMenuExitFade is set), x
 * stepping apart or together by a speed that grows 16% a tick; gMenuFadeDone
 * is set once the move has finished. Closing with gMenuExitFade also fades
 * the music down by 1000 a tick, and until x reaches 160 gMenuFadeAlpha by
 * 10. Matching: notes/matching/menu.md. */
void menuFadeUpdate(void) {
    if (sMenuFadeLoaded != 0) {
        if (gMenuExitFade == 0) {
            sMenuFadeSprites[0].y = 520.0f;
            sMenuFadeSprites[1].y = 520.0f;
        } else {
            sMenuFadeSprites[0].y = 120.0f;
            sMenuFadeSprites[1].y = 120.0f;
        }
        gMenuFadeDone = 1;
        if (gMenuFadeDir == MENU_FADE_OPEN) {
            if (sMenuFadeSprites[0].x > -250.0f) {
                gMenuFadeDone = 0;
            }
        } else {
            if (gMenuExitFade != 0) {
                if (gMusicVolumeNow > 0) {
                    gMusicVolumeNow -= 1000;
                }
                if (gMusicVolumeNow < 0) {
                    gMusicVolumeNow = 0;
                }
                sndSetMasterVolume(SND_MASK_MUSIC, gMusicVolumeNow);
            }
            if (sMenuFadeSprites[0].x < 160.0f) {
                if (gMenuFadeAlpha > 0) {
                    gMenuFadeAlpha -= 10;
                }
                if (gMenuFadeAlpha < 0) {
                    gMenuFadeAlpha = 0;
                }
                gMenuFadeDone = 0;
            }
        }
        if (gMenuFadeDone == 0) {
            sMenuFadeSprites[0].x += sMenuFadeSpeed * gMenuFadeDir;
            sMenuFadeSprites[1].x -= sMenuFadeSpeed * gMenuFadeDir;
            sMenuFadeSpeed *= 1.16;
        }
    }
}

/* The boot logo screens, one call a tick, returning 1 when done. Tick 1
 * builds the backdrop -- the N64 logo, or the licence screen straight away
 * when osTvType is non-zero -- which fades in over ticks 2..69. A press after
 * tick 125 swaps in the licence screen, a second after tick 250 leaves.
 * Matching (the goto, the nested tests): notes/matching/menu.md. */
static s32 logoScreens(MenuInput *input, State *state) {
    s32 i;

    if (sLogoTick == 0) {
        texBankLoad(TEX_BANK_TITLE);
        gViewFar = 30000;
    }
    if (sLogoTick == 1) {
        gMenuBackdrop = jalloc(sizeof(Backdrop), 1, "Backdrop");
        gMenuBackdrop->r = gMenuBackdrop->g = gMenuBackdrop->b = 0xFF;
        gMenuBackdrop->alpha = 0;
        gMenuBackdrop->x = 10;
        backdropLink(gMenuBackdrop);
        texFind(&gMenuBackdrop->tex,
                      crcString((D_80000300 == OS_TV_PAL) ? "n64.bmp" : "licence.bmp"), 1);
        gMenuBackdrop->scaleX = 0x400;
        gMenuBackdrop->scaleY = 0x400;
        gFog.r = 0;
        gFog.g = 0;
        gFog.b = 0;
    }
    if (sLogoTick >= 2) {
        if (sLogoTick < 70) {
            if (gMenuBackdrop->alpha < 0xFF) {
                if (gMenuBackdrop->alpha + 10 < 0x100) {
                    gMenuBackdrop->alpha += 10;
                } else {
                    gMenuBackdrop->alpha = 0xFF;
                }
            }
        }
    }
    sLogoTick++;
    if (sLogoTick == 125 || sLogoTick == 250) {
        screenFadeOut();
    }
    if (sLogoTick > 125 && screenFadeIsOut() != 0 && sLogoScreen == 0) {
        if (D_80000300 != OS_TV_PAL) {
            goto done;
        }
        sLogoScreen = 1;
        texFind(&gMenuBackdrop->tex, crcString("licence.bmp"), 1);
        screenFadeIn();
    }
    if (sLogoTick > 250 && screenFadeIsOut() != 0 && sLogoScreen == 1) {
done:
        for (i = 0; i < 5; i++) {
            jfree(&gTexBanks[i].data);
        }
        for (i = 0; i < 38; i++) {
            jfree(&gPclTex[i].frames);
        }
        freeBackdrops();
        return 1;
    }
    return 0;
}

/* Pulses the two highlight colours: sHighlightAlpha is the alpha, chasing the
 * random target sHighlightTarget by -6 / +5 a tick; a new target is drawn once it
 * is within 6. Both are unsigned (sltu), and each test re-reads the alpha the
 * previous one may have stored. */
static s32 highlightPulse(void) {
    sHighlightA.r = 0;
    sHighlightA.g = 0xFF;
    sHighlightA.b = 0;
    sHighlightA.a = sHighlightAlpha;
    gHighlightB.r = 0;
    gHighlightB.g = 0xFF;
    gHighlightB.b = 0xE6;
    gHighlightB.a = ~sHighlightAlpha;
    if (sHighlightTarget < sHighlightAlpha) {
        sHighlightAlpha -= 6;
    }
    if (sHighlightAlpha < sHighlightTarget) {
        sHighlightAlpha += 5;
    }
    if (abs(sHighlightAlpha - sHighlightTarget) < 6) {
        sHighlightTarget = randInt(0xFF);
    }
    return 0;
}

/* Tears the front end down: sprites, backdrop, the foreground actors, every
 * bank's allocations and both sprite lists, then hands the upper region back
 * to the heap. The second half is game.c's freeScn nearly statement for
 * statement; the first three calls after textQueueReap are menuFadeFree
 * open-coded. */
void killTitle(void) {
    s32 i;
    s32 j;
    ScreenSpr *screenSpr;
    ScreenSpr *nextScreenSpr;
    Spr *spr;
    Spr *nextSpr;

    gFrameInterval = 3;
    gTextScale = 1.0f;
    stopDrawing("killtitle");
    textQueueReap();
    menuFadeFree();
    screenSprFree(&gMenuCursor);
    jfree(&gMenuBackdrop);
    fadeSetRgb(0, 0, 0);
    gGameState[0].fade = 300;
    gGameState[0].fadeTarget = 300;
    screenFadeUpdate();
    fgObjsFree();
    gGameState[0].mode = GAME_MODE_LEVEL;
    gMenuState = MENU_TITLE;
    gMenuNextState = MENU_TITLE;
    gMenuStep = MENU_STEPS;
    gScreenTick = 0;
    gBannerSwayOff = 0x1F;
    gCamera.shotTimer = 0;
    gModeFrames = 0;
    jallocDump();
    screenSprListInit();
    sprListInit();
    actorListsInit();
    backdropListInit();
    lightsInit();
    ambSndInit();
    for (i = 0; i < 5; i++) {
        for (j = 0; j < gObjBanks[i].count; j++) {
            modelFreeDeform(gObjBanks[i].entries[j].obj->root);
        }
        jfree(&gObjBanks[i].data);
        gObjBanks[i].count = 0;
    }
    for (i = 0; i < 5; i++) {
        jfree(&gTexBanks[i].data);
    }
    for (i = 0; i < 38; i++) {
        jfree(&gPclTex[i].frames);
    }
    for (screenSpr = gScreenSprs.sentinel.next; screenSpr != &gScreenSprs.sentinel; screenSpr = nextScreenSpr) {
        nextScreenSpr = screenSpr->next;
        screenSprFree(screenSpr);
        screenSpr->next = NULL;
        jfree(&screenSpr);
    }
    screenSprListInit();
    for (spr = gSprs.sentinel.next; spr != &gSprs.sentinel; spr = nextSpr) {
        nextSpr = spr->next;
        jfree(&spr);
    }
    freeBackdrops();
    initLevelSystems();
    jallocDump();
    textLoadFonts();
    actorFree(&gCamEye);
    actorFree(&gCamera.lookAt);
#ifdef GLOVER_PORT
    portHeapInit();
#else
    jallocInit(&gHeap, 0x80400000 - (s32)&gHeap);
#endif
    objBankLoad(OBJ_BANK_SYSTEM);
    camInit();
}

/* Creates one foreground actor from model `name`: position, Euler rotation,
 * scale, and an alpha that also sets flag 2 on the model unless it is 0xFF.
 * Every actor's quaternion is then rebuilt from its rotation. Each access
 * goes back through gFgObjs[gFgObjCount], as the ROM reloads it. */
void fgObjCreate(char *name, f32 x, f32 y, f32 z, f32 rx, f32 ry, f32 rz,
                   f32 sx, f32 sy, f32 sz, s32 alpha) {
    s32 i;

    gFgObjs[gFgObjCount] = jalloc(sizeof(Actor), 1, "FGObj");
    actorLoadModel(gFgObjs[gFgObjCount], name, x, y, z, 0);
    gFgObjs[gFgObjCount]->scale.x = sx;
    gFgObjs[gFgObjCount]->scale.y = sy;
    gFgObjs[gFgObjCount]->scale.z = sz;
    gFgObjs[gFgObjCount]->rot.x = rx;
    gFgObjs[gFgObjCount]->rot.y = ry;
    gFgObjs[gFgObjCount]->rot.z = rz;
    if (alpha != 0xFF) {
        gFgObjs[gFgObjCount]->model->root->flags.h.h32 |= 2;
    }
    gFgObjs[gFgObjCount]->alpha = alpha;
    gFgObjCount++;
    for (i = 0; i < gFgObjCount; i++) {
        eulerToQuat(&gFgObjs[i]->orient, &gFgObjs[i]->rot.x);
    }
}

/* Records the first n foreground actors' rest position (x, y) and rotation
 * term, then resets the four swing slots: amplitude 300, speed 4, stage 1. */
void fgSwingInit(s32 n) {
    s32 i;

    for (i = 0; i < n; i++) {
        sFgRestX[i] = gFgObjs[i]->pos.x;
        sFgRestY[i] = gFgObjs[i]->pos.y;
        sFgRestRot[i] = gFgObjs[i]->rot.y;
    }
    gFgSwingAmp[0] = 300.0f;
    gFgSwingAmp[1] = 300.0f;
    gFgSwingAmp[2] = 300.0f;
    gFgSwingAmp[3] = 300.0f;
    sFgSwingSpeed[0] = 4.0f;
    sFgSwingSpeed[1] = 4.0f;
    sFgSwingSpeed[2] = 4.0f;
    sFgSwingSpeed[3] = 4.0f;
    gFgSwingStage[0] = 1;
    gFgSwingStage[1] = 1;
    gFgSwingStage[2] = 1;
    gFgSwingStage[3] = 1;
    sFgSwingTick = 0;
}

/* As fgSwingInit's loop, with every actor's swing speed reset to 3. */
void fgSwingLeaveInit(s32 n) {
    s32 i;

    for (i = 0; i < n; i++) {
        sFgRestX[i] = gFgObjs[i]->pos.x;
        sFgRestY[i] = gFgObjs[i]->pos.y;
        sFgRestRot[i] = gFgObjs[i]->rot.y;
        sFgSwingSpeed[i] = 3.0f;
    }
}

/* The foreground objects swinging away from rest as a screen is left, once a
 * tick (the exit handlers run it until the fade is done): each takes its
 * alpha from slot 0's amplitude (opaque at 0, clear past 110), is displaced
 * from its rest position along the axis and sign its kind (gFgSwingDir)
 * names -- 0/1 plus/minus in y, 2/3 minus/plus in x at 1.6 times the
 * amplitude -- and has its amplitude grown by a speed that itself grows 0.8
 * a tick, up to 500. Matching: notes/matching/menu.md. */
void fgSwingLeave(s32 n) {
    s32 i;

    gMenuReady = 0;
    for (i = 0; i < n; i++) {
        gFgObjs[i]->alpha = (gFgSwingStage[4] < 2)
            ? (((111.0f - gFgSwingAmp[0]) * 255.0f / 110.0f > 255.0f) ? 0xFF
               : (((110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f < 0.0f) ? 0
                  : (110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f))
            : 0xFF;
        switch (gFgSwingDir[i]) {
        case 0:
            gFgObjs[i]->pos.y = sFgRestY[i] + gFgSwingAmp[i];
            gFgObjs[i]->rot.x = sFgRestRot[i] + gFgSwingAmp[i] / sFgSwingRotDiv;
            break;
        case 1:
            gFgObjs[i]->pos.y = sFgRestY[i] - gFgSwingAmp[i];
            gFgObjs[i]->rot.x = sFgRestRot[i] + gFgSwingAmp[i] / sFgSwingRotDiv;
            break;
        case 2:
            gFgObjs[i]->pos.x = sFgRestX[i] - gFgSwingAmp[i] * 1.6;
            gFgObjs[i]->rot.x = sFgRestRot[i] + gFgSwingAmp[i] / sFgSwingRotDiv;
            break;
        case 3:
            gFgObjs[i]->pos.x = sFgRestX[i] + gFgSwingAmp[i] * 1.6;
            gFgObjs[i]->rot.x = sFgRestRot[i] + gFgSwingAmp[i] / sFgSwingRotDiv;
            break;
        }
        if (gFgSwingAmp[i] < 500.0f) {
            gFgSwingAmp[i] += sFgSwingSpeed[i];
            sFgSwingSpeed[i] += 0.8;
        }
    }
    for (i = 0; i < gFgObjCount; i++) {
        eulerToQuat(&gFgObjs[i]->orient, &gFgObjs[i]->rot.x);
    }
}

/* The same objects swinging in to rest from the amplitude fgSwingInit set
 * (every screen's update runs it): each slot waits for its start tick
 * (sFgSwingDelay), shrinks its amplitude, and on reaching 1 reverses its
 * speed scaled by sFgSwingBounce and moves to the next stage -- a bounce. At
 * stage 3 the actor is put back at rest; gMenuReady reports the last slot
 * done. The inner loop indexes with `i`, as the ROM does. Matching:
 * notes/matching/menu.md. */
void fgSwingArrive(s32 n) {
    s32 i;
    s32 j;

    if (gFgSwingStage[n - 1] >= 3) {
        gMenuReady = 1;
    } else {
        gMenuReady = 0;
    }
    for (i = 0; i < n; i++) {
        if (gFgSwingStage[i] < 4) {
            gFgObjs[i]->alpha = (gFgSwingStage[4] < 2)
                ? (((111.0f - gFgSwingAmp[0]) * 255.0f / 110.0f > 255.0f) ? 0xFF
                   : (((110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f < 0.0f) ? 0
                      : (110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f))
                : 0xFF;
            switch (gFgSwingDir[i]) {
            case 0:
                gFgObjs[i]->pos.y = sFgRestY[i] + gFgSwingAmp[i];
                gFgObjs[i]->rot.x = sFgRestRot[i] + gFgSwingAmp[i] / sFgSwingRotDiv;
                break;
            case 1:
                gFgObjs[i]->pos.y = sFgRestY[i] - gFgSwingAmp[i];
                gFgObjs[i]->rot.x = sFgRestRot[i] + gFgSwingAmp[i] / sFgSwingRotDiv;
                break;
            case 2:
                gFgObjs[i]->pos.x = sFgRestX[i] - gFgSwingAmp[i] * 1.2;
                gFgObjs[i]->rot.x = sFgRestRot[i] + gFgSwingAmp[i] / sFgSwingRotDiv;
                break;
            case 3:
                gFgObjs[i]->pos.x = sFgRestX[i] + gFgSwingAmp[i] * 1.2;
                gFgObjs[i]->rot.x = sFgRestRot[i] + gFgSwingAmp[i] / sFgSwingRotDiv;
                break;
            }
            if (sFgSwingTick > sFgSwingDelay[i]) {
                gFgSwingAmp[i] -= sFgSwingSpeed[i];
                if (gFgSwingAmp[i] < 0.0f) {
                    gFgSwingAmp[i] = 0.0f;
                }
                sFgSwingSpeed[i] += 0.8;
                if (gFgSwingAmp[i] < 1.0f) {
                    sFgSwingSpeed[i] *= -sFgSwingBounce[i];
                    gFgSwingStage[i]++;
                }
                if (gFgSwingStage[i] >= 3) {
                    for (j = 0; j < n; j++) {
                        gFgObjs[i]->pos.x = sFgRestX[i];
                        gFgObjs[i]->pos.y = sFgRestY[i];
                        gFgObjs[i]->rot.x = sFgRestRot[i];
                        gFgSwingAmp[i] = 0.0f;
                    }
                }
            }
        }
    }
    sFgSwingTick++;
    for (i = 0; i < gFgObjCount; i++) {
        eulerToQuat(&gFgObjs[i]->orient, &gFgObjs[i]->rot.x);
    }
}

/* Frees every foreground actor fgObjCreate created. */
void fgObjsFree(void) {
    s32 i;

    for (i = 0; i < gFgObjCount; i++) {
        actorFreeBlocks(gFgObjs[i], -1);
        jfree(&gFgObjs[i]);
    }
    gFgObjCount = 0;
}

/* One tick of the front-end state machine: gMenuState picks the State,
 * gMenuStep the handler within it. Empty slots are stepped over, and a
 * handler returning non-zero advances to the next. Matching (the order of
 * the first two stores): notes/matching/menu.md. */
void menuRunState(MenuInput *input) {
    sMenuItemCount = sMenuStates[gMenuState].count;
    gFgSwingStage[4] = 0;
    if (gMenuStep >= MENU_STEPS) {
        gMenuStep = 0;
    }
    while (sMenuStates[gMenuState].funcs[gMenuStep] == NULL) {
        menuNextStep(&gMenuStep);
    }
    if (sMenuStates[gMenuState].funcs[gMenuStep](input, &sMenuStates[gMenuState]) != 0) {
        menuNextStep(&gMenuStep);
    }
    gMenuTimer += 1.0f;
}

/* Continue-game entry: tears the front end down and starts the saved level. */
void actContGame(void) {
    gDrawBackdropsOnly = 0;
    killTitle();
    stopDrawing("actcontgame");
    gameInitFromSlot();
    stNewLevel(gGameState[0].level);
}

/* Leaves the front end for game mode `mode`. The profiling tag is named twice,
 * around the teardown; one literal, so cse keeps its address in $s0. */
void cheatStart(s32 mode) {
    stopDrawing("cheatstart");
    killTitle();
    stopDrawing("cheatstart");
    gGameState[0].mode = mode;
    loadLevel(LEVEL_HUB_2);
    gMenuState = MENU_TITLE;
    gMenuNextState = MENU_NONE;
    gMenuStep = 0;
    gScreenTick = 0;
    gBannerSwayOff = 0x1F;
}

/* Advances the handler slot; running off the end of the State's slots
 * switches to the queued state and re-arms the queue with MENU_NONE.
 * Matching: notes/matching/menu.md. */
static s32 menuNextStep(s32 *step) {
    s32 v;
    s32 prev;

    v = *step;
    v++;
    if (v >= MENU_STEPS) {
        prev = gMenuNextState;
        gMenuNextState = MENU_NONE;
        gMenuState = prev;
        v = 0;
        if (gModeFrames >= 0xB) {
            if (prev != MENU_DIFFICULTY) {
                if (prev != MENU_CREDITS) {
                    D_801E58B0 = 0x14;
                }
            }
        }
    }
    *step = v;
    return v;
}

/* The front-end menu, once a tick. Tick 0 sets the scene up -- light,
 * ambient, fog and, for every screen but the logos, the "backgr.bmp"
 * backdrop -- and the rest turns the pad into an input code for the state
 * machine (down/up with a six-tick repeat, select, back, none). Matching
 * (the doubled `input` store, the fog stores): notes/matching/menu.md. */
void doMenu(void) {
    MenuInput input = { MENU_INPUT_NONE };

    if (gScreenTick == 0) {
        stopDrawing("domenu");
        D_801E58B0 = 0;
        gFrameInterval = 2;
        initLevelSystems();
        gCamera.follow = &gVec3Zero;
        gFog.enable = 0;
        gFog.r = 0;
        gFog.g = 0;
        gFog.b = 0;
        memFill(gFramebuffer0, 0, 0x25800);
        memFill(gFramebuffer1, 0, 0x25800);
        screenFadeIn();
        lightSet(&sMenuLight, 0xFF, 0xC8, 0xFF, 0xFF, 0xC8, 0xFF, 4.0f, 1.0f, 0.0f);
        sMenuLight.next = NULL;
        lightAdd(&sMenuLight);
        lightsSetAmbient(&gLights, 100, 80, 80);
        fadeSetRgb(0, 0, 0);
        gGameState[0].fade = 0xFF;
        gGameState[0].fadeTarget = 300;
        if (gMenuState != MENU_LOGOS) {
            if (gMenuKeepBanks == 0) {
                texBankLoad(TEX_BANK_TITLE);
                objBankLoad(OBJ_BANK_TITLE);
            }
            gMenuKeepBanks = 0;
            pclInit();
            musicPlay(60);
            freeBackdrops();
            gMenuBackdrop = jalloc(sizeof(Backdrop), 1, "Backdrop");
            gMenuBackdrop->r = gMenuBackdrop->g = gMenuBackdrop->b = gMenuBackdrop->alpha = 0xFF;
            backdropLink(gMenuBackdrop);
            texFind(&gMenuBackdrop->tex, crcString("backgr.bmp"), 1);
            gMenuBackdrop->scaleX = 0x400;
            gMenuBackdrop->scaleY = 0x400;
            gFog.r = 0;
            gFog.g = 0;
            gFog.b = 0;
        } else {
            gFog.r = gFog.g = gFog.b = 0;
        }
        gFog.enable = 1;
        gFog.min = 990;
        gFog.max = 1000;
        gViewFar = 2500;
        gGameState[0].fade = 0;
        gGameState[0].fadeTarget = 0;
        textSetFont(TEXT_FONT_HELP);
        startDrawing("domenu");
    }
    input.code = MENU_INPUT_NONE;
    gScreenTick++;
    if (gMenuReady != 0) {
        if (gPads[gPadPort].pressed[PAD_A] != 0 || gPads[gPadPort].pressed[PAD_START] != 0) {
            input.code = MENU_INPUT_SELECT;
        }
    }
    if (gMenuReady != 0) {
        if (gPads[gPadPort].pressed[PAD_B] != 0) {
            if (gMenuState != MENU_TITLE) {
                input.code = MENU_INPUT_BACK;
            }
        }
    }
    if (sMenuStickDelay == 0) {
        if (gPads[gPadPort].stickY != 0) {
            if (abs(gPads[gPadPort].stickY) > 40) {
                sMenuStickDelay = 6;
            }
            if (gPads[gPadPort].stickY > 40) {
                input.code = MENU_INPUT_UP;
            } else if (gPads[gPadPort].stickY < -40) {
                input.code = MENU_INPUT_DOWN;
            }
        }
    } else {
        sMenuStickDelay--;
    }
    menuCameraUpdate();
    menuRunState(&input);
    menuFadeUpdate();
}

/* The generic menu handler: eases the cursor sprite a third of the way to
 * the current item each tick, steps its scale towards sMenuCursorScale by
 * 120, and then acts on the input code -- down/up over the SKIP items,
 * next/previous if that item can be stepped to, select (queues the item's
 * next state), back (to the title). Matching (the unsigned x and cur, the
 * nested range tests): notes/matching/menu.md. */
s32 menuNavigate(MenuInput *input, State *state) {
    gMenuCursorX = (f32)state->items[state->cur].x + gMenuCursorXOff;
    gMenuCursorY = state->items[state->cur].y;
    gMenuCursor.x -= (gMenuCursor.x - (f32)gMenuCursorX) / 3.0f;
    gMenuCursor.y -= (gMenuCursor.y - (f32)gMenuCursorY) / 3.0f;
    if ((f32)gMenuCursor.scaleX < sMenuCursorScale) {
        gMenuCursor.scaleX += 120;
        gMenuCursor.scaleY += 120;
    }
    if ((f32)gMenuCursor.scaleX > sMenuCursorScale) {
        gMenuCursor.scaleX -= 120;
        gMenuCursor.scaleY -= 120;
    }
    if (gMenuCursor.scaleX < 350) {
        sMenuCursorScale = 1024.0f;
    }
    if (gMenuCursor.scaleX > 909) {
        gMenuCursor.scaleX = 0x400;
        gMenuCursor.scaleY = 0x400;
    }
    switch (input->code) {
    case MENU_INPUT_DOWN:
#ifdef GLOVER_PORT
        /* Port-only skip fix: stay on the last selectable item when the
         * remaining rows are SKIP (the Enhancements camera page greys rows
         * out while the right-stick camera is off) instead of running into
         * the END sentinel and stepping back onto a skipped row. */
        {
            s32 next = state->cur + 1;
            if ((u32)state->cur < sMenuItemCount - 1) {
                sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
            }
            while (next < state->count &&
                   state->items[next].kind == MENU_ITEM_SKIP) {
                next++;
            }
            if (next < state->count) {
                state->cur = next;
            }
            break;
        }
#else
        if ((u32)state->cur < sMenuItemCount - 1) {
            sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        }
        state->cur++;
        while (state->items[state->cur].kind == MENU_ITEM_SKIP) {
            state->cur++;
        }
        if (state->items[state->cur].kind == MENU_ITEM_END) {
            state->cur--;
        }
        break;
#endif
    case MENU_INPUT_UP:
#ifdef GLOVER_PORT
        {
            s32 prev = state->cur - 1;
            if ((u32)state->cur > gFgSwingStage[4]) {
                sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
            }
            while (prev >= 0 && state->items[prev].kind == MENU_ITEM_SKIP) {
                prev--;
            }
            if (prev >= 0) {
                state->cur = prev;
            }
            break;
        }
#else
        if ((u32)state->cur > gFgSwingStage[4]) {
            sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        }
        if (state->cur == 0) {
            state->cur = 1;
        }
        state->cur--;
        while (state->items[state->cur].kind == MENU_ITEM_SKIP) {
            state->cur--;
        }
        break;
#endif
    case MENU_INPUT_NEXT:
        if (state->items[state->cur + 1].kind > MENU_ITEM_PLAIN) {
            if (state->items[state->cur + 1].kind < MENU_ITEM_END) {
                state->cur++;
                if (state->items[state->cur].kind == MENU_ITEM_END) {
                    state->cur = 0;
                }
            }
        }
        return 1;
    case MENU_INPUT_PREV:
        if (state->cur == 0) {
            if (state->items[state->count - 1].kind > MENU_ITEM_PLAIN) {
                if (state->items[state->count - 1].kind < MENU_ITEM_END) {
                    state->cur = state->count;
                }
            }
        } else {
            if (state->items[state->cur - 1].kind > MENU_ITEM_PLAIN) {
                if (state->items[state->cur - 1].kind < MENU_ITEM_END) {
                    state->cur--;
                }
            }
        }
        return 1;
    case MENU_INPUT_SELECT:
        if (state->items[state->cur].next != MENU_NONE) {
            gMenuNextState = state->items[state->cur].next;
            gBannerSwayOff = 0x1F;
        }
        sfxPlay(SFX_MENU_SELECT, 100, 0x80, 0x80);
        gMenuCursor.scaleX = 700;
        gMenuCursor.scaleY = 700;
        sMenuCursorScale = 300.0f;
        return 1;
    case MENU_INPUT_BACK:
        gMenuNextState = MENU_TITLE;
        sfxPlay(SFX_MENU_BACK, 100, 0x80, 0x80);
        return 1;
    case MENU_INPUT_NONE:
        break;
    }
    return 0;
}

/* The object's .data, 0x801E5890..0x801E659C, in the ROM's order
 * (notes/data/frontend.md). Every slot of the state table is a
 * MenuHandler; titleEnter (title, slot 0) takes and returns nothing and is
 * not cast (the ROM cannot show a cast).
 * Pieces nothing references are marked UNKNOWN where they stand. */

static f32 sMenuCursorScale = 1.0f;
s32 gMenuExitFade = 1;
s32 gMenuReady = 0;
s32 gPracticeMode = 0;
f32 gMenuTimer = 0.0f;
s32 gMenuNextState = MENU_NONE;
s32 gMenuStep = 0;
/* UNKNOWN: a word nothing references; its bytes are 0.3f. */
static f32 D_801E58AC = 0.3f;
static s32 D_801E58B0 = 0;
s32 gMenuState = MENU_LOGOS;
s32 gMenuKeepBanks = 1;

/* The front end's thirteen screens (State, include/menu.h): the handlers
 * the dispatcher calls by slot, the cursor, the item count and the items.
 * 36 words of it were raw code addresses in the ROM's data; they are the
 * functions named here. */
static State sMenuStates[MENU_COUNT] = {
    { { logoScreens, setPresent, 0, 0, 0, 0, 0 },
      0, 1,
      {
          { MENU_ITEM_PLAIN, 100, 100, 0, MENU_TITLE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { titleEnter, initTitleWait, titleStartSway, titleUpdate, 0, 0, titleExit },
      0, 5,
      {
          { MENU_ITEM_PLAIN, 50, 230, 0, MENU_LEVELSEL },
          { MENU_ITEM_PLAIN, 145, 48, 0, MENU_SLOTS },
          { MENU_ITEM_PLAIN, 120, 93, 0, MENU_PRACTICE },
          { MENU_ITEM_PLAIN, 122, 135, 0, MENU_OPTIONS },
          { MENU_ITEM_PLAIN, 110, 180, 0, MENU_TIMETRIAL },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { slotSelInit, 0, 0, slotSelUpdate, 0, 0, slotSelDone },
      0, 4,
      {
          { MENU_ITEM_PLAIN, 95, 60, menuItemNop, MENU_NONE },
          { MENU_ITEM_PLAIN, 80, 120, 0, MENU_CONTINUE },
          { MENU_ITEM_PLAIN, 80, 149, 0, MENU_NAME },
          { MENU_ITEM_PLAIN, 78, 184, slotSelCopyToggle, MENU_NONE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, optionsInit, optionsStartSway, optionsUpdate, 0, 0, optionsExit },
      0,
#ifdef GLOVER_PORT
      5,
#else
      4,
#endif
      {
          { MENU_ITEM_PLAIN, 116, 70, menuItemNop, MENU_NONE },
          { MENU_ITEM_PLAIN, 116, 103, menuItemNop, MENU_NONE },
#ifdef GLOVER_PORT
          /* x: just left of the centred "ENHANCEMENTS..." label (58..262
           * at the selected scale 1.0), as the other rows sit left of
           * theirs; was 92, inside the text. */
          { MENU_ITEM_PLAIN, 39, 132, menuItemNop, MENU_ENHANCEMENTS },
#endif
          { MENU_ITEM_PLAIN, 116, 157, menuItemNop, MENU_CREDITS },
          { MENU_ITEM_PLAIN, 107, 185, 0, MENU_RECORDS },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { recordsInit, recordsUpdate, 0, recordsExit, 0, 0, 0 },
      0, 1,
      {
          { MENU_ITEM_PLAIN, 160, 200, 0, MENU_OPTIONS },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { initNameScr, nameScrUpdate, nameScrExit, 0, 0, 0, 0 },
      0, 2,
      {
          { MENU_ITEM_PLAIN, 100, 100, 0, MENU_CONTINUE },
          { MENU_ITEM_PLAIN, 100, 130, 0, MENU_CONTINUE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { creditsInit, creditsUpdate, creditsExit, 0, 0, 0, 0 },
      0, 1,
      {
          { MENU_ITEM_PLAIN, 100, 300, 0, MENU_TITLE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, 0, 0, titleDemoStart, 0, 0, 0 },
      0, 1,
      {
          { MENU_ITEM_PLAIN, 100, 100, 0, MENU_TITLE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, 0, 0, contGameStart, 0, 0, 0 },
      0, 1,
      {
          { MENU_ITEM_PLAIN, 100, 300, 0, MENU_TITLE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, 0, 0, levelSelectStart, 0, 0, 0 },
      0, 1,
      {
          { MENU_ITEM_PLAIN, 100, 300, 0, MENU_TITLE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, 0, difficultyInit, difficultyUpdate, difficultyExit, 0, 0 },
      0, 2,
      {
          { MENU_ITEM_PLAIN, 75, 93, 0, MENU_TITLE },
          { MENU_ITEM_PLAIN, 57, 132, 0, MENU_TITLE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, 0, 0, practiceStart, 0, 0, 0 },
      0, 1,
      {
          { MENU_ITEM_PLAIN, 100, 300, 0, MENU_TITLE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, 0, 0, timeTrialStart, 0, 0, 0 },
      0, 1,
      {
          { MENU_ITEM_PLAIN, 100, 300, 0, MENU_TITLE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
#ifdef GLOVER_PORT
    /* Enhancements (port only): root page and its three sub-pages share
     * the enh handlers, which branch on gMenuState.  Item x/y are where
     * menuNavigate eases the Glover cursor (glob01.bmp): just left of
     * each row's centred label (text left at the selected scale 0.7,
     * minus 18, as the title/slots items sit 12-18px left of theirs)
     * and 8px above its textPrint y (the originals use 4-12).  Values
     * are tuned to each page's default strings; enhRow in options.c
     * recomputes both from the drawn string every tick (slotSelUpdate
     * does the same for its slot item), because settings values change
     * length. */
    { { 0, enhInit, optionsStartSway, enhUpdate, 0, 0, enhExit },
      0, 5,
      {
          { MENU_ITEM_PLAIN, 104, 62, 0, MENU_ENH_DISPLAY },
          { MENU_ITEM_PLAIN, 108, 92, 0, MENU_ENH_CAMERA },
          { MENU_ITEM_PLAIN, 100, 122, 0, MENU_ENH_CONTROLS },
          { MENU_ITEM_PLAIN, 112, 152, 0, MENU_ENH_AUDIO },
          { MENU_ITEM_PLAIN, 107, 182, 0, MENU_ENH_SYSTEM },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, enhInit, optionsStartSway, enhUpdate, 0, 0, enhExit },
      0, 5,
      {
          { MENU_ITEM_PLAIN, 57, 62, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 23, 92, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 46, 122, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 69, 152, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 80, 182, 0, MENU_NONE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, enhInit, optionsStartSway, enhUpdate, 0, 0, enhExit },
      0, 5,
      {
          { MENU_ITEM_PLAIN, 38, 62, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 36, 92, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 52, 122, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 17, 152, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 50, 182, 0, MENU_NONE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, enhInit, optionsStartSway, enhUpdate, 0, 0, enhExit },
      0, 5,
      {
          { MENU_ITEM_PLAIN, 70, 62, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 69, 92, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 21, 122, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 62, 152, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 70, 182, 0, MENU_NONE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, enhInit, optionsStartSway, enhUpdate, 0, 0, enhExit },
      0, 4,
      {
          { MENU_ITEM_PLAIN, 40, 62, 0, MENU_ENH_KEYBOARD },
          { MENU_ITEM_PLAIN, 40, 92, 0, MENU_ENH_GAMEPAD },
          { MENU_ITEM_PLAIN, 40, 122, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 152, 0, MENU_NONE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, enhInit, optionsStartSway, enhUpdate, 0, 0, enhExit },
      0, 5,
      {
          { MENU_ITEM_PLAIN, 40, 62, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 92, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 122, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 152, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 182, 0, MENU_NONE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, enhInit, optionsStartSway, enhUpdate, 0, 0, enhExit },
      0, 5,
      {
          { MENU_ITEM_PLAIN, 40, 62, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 92, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 122, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 152, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 182, 0, MENU_NONE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
    { { 0, enhInit, optionsStartSway, enhUpdate, 0, 0, enhExit },
      0, 2,
      {
          { MENU_ITEM_PLAIN, 40, 62, 0, MENU_NONE },
          { MENU_ITEM_PLAIN, 40, 92, 0, MENU_NONE },
          { MENU_ITEM_END, 0, 0, 0, 0 },
      } },
#endif
};

static u32 sHighlightAlpha = 0;
static u32 sHighlightTarget = 0xFF;
s32 gMenuFadeDir = MENU_FADE_STILL;
static f32 sMenuFadeSpeed = 1.0f;
s32 gMenuFadeDone = 1;
static s32 sMenuFadeLoaded = 0;
/* UNKNOWN: a word nothing references; its bytes are 0.5f. */
static f32 D_801E64D0 = 0.5f;
static u32 sLogoTick = 0;
static s16 sLogoScreen = 0;
/* UNKNOWN: three words nothing references, each 1.0f by its bytes. */
static f32 D_801E64DC[3] = { 1.0f, 1.0f, 1.0f };
static f32 sFgSwingBounce[4] = { 0.35f, 0.3f, 0.25f, 0.2f };
static s32 sFgSwingTick = 0;
static s32 sFgSwingDelay[4] = { 0, 8, 16, 24 };
s32 gFgSwingDir[8] = { 1, 2, 0, 3, 0, 0, 0, 0 };
static f32 sFgRestX[8] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
static f32 sFgRestY[8] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
static f32 sFgRestRot[8] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
static f32 sFgSwingRotDiv = 10.0f;
static s16 sMenuStickDelay = 0;
/* UNKNOWN: a word nothing references, between the s16 above and the float
 * below, which would otherwise sit at 0x801E6594. */
static s32 D_801E6594 = 0;
f32 gMenuCursorXOff = 0.0f;

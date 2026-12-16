/*
 * The title screen (MENU_TITLE): START, PRACTICE, OPTIONS and TIME TRIAL on
 * four swaying "newwave.ndo" banners with the glove beside them, the menu
 * cursor, and the 600-tick idle timeout into the demo (MENU_DEMO,
 * titleDemoStart). Also the front end's two volume settings, gSfxVolume and
 * gMusicVolume, which the options screen changes and game.c applies.
 *
 * Entry points: the handlers titleEnter, initTitleWait ("inittitlewait"),
 * titleStartSway, titleUpdate, titleExit and titleDemoStart ("dkr").
 * Matching notes and the carve's history: notes/matching/title.md.
 */
#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "cameo.h"
#include "camera.h"
#include "cheat.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "lzss.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "messages.h"
#include "objbank.h"
#include "platform.h"
#include "prof.h"
#include "records.h"
#include "savegame.h"
#include "screen.h"
#include "slotsel.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"

/* The object's .bss, 0x801F69D0..0x801F6C8C (notes/data/frontend.md),
 * ahead of include/title.h, which declares the global (the header's .bss
 * rule). */
static ScreenSpr D_801F69D0[6];
/* Written here and by slotsel.c. */
s32 gMenuCallOnLeave;

#include "title.h"

/* The "$Revision" pair every source file emits; it must precede all rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

extern u8       gFramebuffer0[];
extern u8       gFramebuffer1[];
static s32      sTitleBannerXOff;
static u8       sDemoIndex;
#ifdef GLOVER_PORT
/* Splat's D_801F1CD4 is &gPclTex[27]. */
extern Unk801F1B24 gPclTex[];
#define D_801F1CD4 ((u8 *)&gPclTex[27])
#else
extern u8       D_801F1CD4[0x10];
#endif

/* State.cur on the title screen: the rows of sMenuStates[MENU_TITLE]
 * (menu.c), by the screen each leads to and the label titleUpdate prints
 * for it (gMsgMenu's START, PRACTICE, OPTIONS; TIME TRIAL). Row 0 is
 * reachable only with CHEAT_LEVEL_SELECT on. */
enum TitleRow {
    TITLE_ROW_LEVEL_SELECT, /* MENU_LEVELSEL */
    TITLE_ROW_START,        /* MENU_SLOTS */
    TITLE_ROW_PRACTICE,     /* MENU_PRACTICE */
    TITLE_ROW_OPTIONS,      /* MENU_OPTIONS */
    TITLE_ROW_TIME_TRIAL    /* MENU_TIMETRIAL */
};

void titleEnter(void) {
    textSetFont(TEXT_FONT_BIG);
    gDemoMode = 0;
    sprListInit();
    if (gMenuCursor.tiles == NULL) {
        screenObjAdd(&gMenuCursor, "glob01.bmp", 0x69, 0x3C, 0, 1);
        gMenuCursor.frames = D_801F1CD4;
        gMenuCursor.belowText = 0;
    }
    gMenuActive = 1;
    gTextScale = 1.0f;
}

/* Sets up the title screen: four "newwave.ndo" banners built by hand (the
 * calls fgObjCreate makes, with a name of their own for the allocation and
 * no quaternion pass), the glove as the fifth foreground actor, and the four
 * swing slots. The banners are shifted sideways by sTitleBannerXOff. */
s32 initTitleWait(MenuInput *input, State *state) {
    menuFadeOpen();
    gMenuActive = 1;
    state->cur = TITLE_ROW_START;
    gFgSwingStage[4] = 1;
    gFgSwingDir[0] = 1;
    gFgSwingDir[1] = 2;
    gFgSwingDir[2] = 0;
    gFgSwingDir[3] = 3;
    gBannerSpin[0] = 0.0f;
    gBannerSpin[1] = 0.0f;
    gBannerSpin[2] = 0.0f;
    gBannerSpin[3] = 0.0f;
    gFgObjs[0] = jalloc(sizeof(Actor), 1, "TitA1");
    actorLoadModel(gFgObjs[0], "newwave.ndo", -15.0f, -30.0f, 400.0f, 0);
    gFgObjs[0]->rot.z = 3.14f;
    gFgObjs[0]->rot.y = 0.0f;
    gFgObjs[0]->rot.x = -0.2f;
    gFgObjs[0]->alpha = 0xFF;
    gFgObjs[0]->model->root->flags.h.h32 |= 2;
    actorAllocParts(gFgObjs[0], ACTOR_PART_ANIM);
    animPlay(gFgObjs[0], 0, 1, 1, 1.0f);
    gFgObjs[1] = jalloc(sizeof(Actor), 1, "TitA1");
    actorLoadModel(gFgObjs[1], "newwave.ndo", -15.0f, 35.0f, 400.0f, 0);
    gFgObjs[1]->rot.z = 3.14f;
    gFgObjs[1]->rot.y = 0.0f;
    gFgObjs[1]->rot.x = -0.2f;
    gFgObjs[1]->scale.y = 0.6f;
    gFgObjs[1]->alpha = 0xFF;
    gFgObjs[1]->model->root->flags.h.h32 |= 2;
    actorAllocParts(gFgObjs[1], ACTOR_PART_ANIM);
    animPlay(gFgObjs[1], 0, 1, 1, 0.8f);
    gFgObjs[2] = jalloc(sizeof(Actor), 1, "TitA1");
    actorLoadModel(gFgObjs[2], "newwave.ndo", -15.0f, 95.0f, 400.0f, 0);
    gFgObjs[2]->rot.z = 3.14f;
    gFgObjs[2]->rot.y = 0.0f;
    gFgObjs[2]->alpha = 0xFF;
    gFgObjs[2]->model->root->flags.h.h32 |= 2;
    actorAllocParts(gFgObjs[2], ACTOR_PART_ANIM);
    animPlay(gFgObjs[2], 0, 1, 1, 1.1f);
    gFgObjs[3] = jalloc(sizeof(Actor), 1, "TitA1");
    actorLoadModel(gFgObjs[3], "newwave.ndo", -15.0f, -90.0f, 400.0f, 0);
    gFgObjs[3]->rot.z = 3.14f;
    gFgObjs[3]->rot.y = 0.0f;
    gFgObjs[3]->alpha = 0xFF;
    gFgObjs[3]->model->root->flags.h.h32 |= 2;
    actorAllocParts(gFgObjs[3], ACTOR_PART_ANIM);
    animPlay(gFgObjs[3], 0, 1, 1, 1.1f);
    gFgObjCount = 4;
    fgObjCreate("newglove.ndo", 325.0f, 396.0f, 550.0f, 0.0f, 3.5f, 0.0f, 1.0f, 1.0f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[4], ACTOR_PART_ANIM);
    animPlay(gFgObjs[4], 0, 0, 0, 1.0f);
    animPlay(gFgObjs[4], 3, 0, 1, 1.0f);
    animPlay(gFgObjs[4], 2, 1, 1, 1.0f);
    gFgObjs[0]->pos.x += sTitleBannerXOff;
    gFgObjs[1]->pos.x += sTitleBannerXOff;
    gFgObjs[2]->pos.x += sTitleBannerXOff;
    gFgObjs[3]->pos.x += sTitleBannerXOff;
    fgSwingInit(4);
    gMenuCursorXOff = 0.0f;
    titleUpdate(input, state);
    menuFadeOpen();
    startDrawing("inittitlewait");
    return 1;
}

s32 titleExit(MenuInput *input, State *state) {
    if (gMenuFadeDone == 0) {
        fgSwingLeave(4);
        if (gMenuNextState == MENU_LEVELSEL || gMenuNextState == MENU_TIMETRIAL) {
            gMenuExitFade = 1;
        }
        menuFadeWait();
        titleUpdate(input, state);
        return 0;
    }
    /* Nested, not one && chain: fold would merge the 3 and 4 tests into a
     * range check, and the ROM compares 3, 4 and 2 one at a time. */
    if (gMenuNextState != MENU_OPTIONS) {
        if (gMenuNextState != MENU_RECORDS) {
            if (gMenuNextState != MENU_SLOTS) {
                stopDrawing("donttitleweair");
                memFill(gFramebuffer0, 0, 0x25800);
                memFill(gFramebuffer1, 0, 0x25800);
            }
        }
    }
    fgObjsFree();
    gMenuActive = 1;
    if (state->items[state->cur].onLeave != NULL && gMenuCallOnLeave != 0) {
        state->items[state->cur].onLeave();
        return 0;
    }
    return 1;
}

s32 titleStartSway(MenuInput *input, State *state) {
    titleUpdate(input, state);
    gBannerSwayOff = 0;
    return 1;
}

/* THIS OBJECT'S .data, vram 0x801E65C0..0x801E662D (ROM 0xE75C0..0xE762D),
 * in the ROM's order: 16-aligned; it ends with the u8 sDemoIndex, and "amb"
 * debris follows from 0x801E662D. notes/data/frontend.md. gSfxVolume,
 * gMusicVolume, gBannerSwayOff and gBannerSpin are declared in include/title.h (other
 * files use them). */
s32 gSfxVolume = 110;
s32 gMusicVolume = 110;
static s32 sTitleItemBrightTarget[4] = { 255, 127, 127, 127 };
static s32 sTitleItemBright[4] = { 255, 127, 127, 127 };
static f32 D_801E65E8[4] = { 0.2f, 0.01f, 0.01f, 0.01f };
static f32 D_801E65F8[4] = { 0.2f, 0.01f, 0.01f, 0.01f };
s32 gBannerSwayOff = 31;
static s32 sTitleBannerXOff = -40;
/* UNKNOWN: a word holding -110 that no symbol names; it is what
 * gBannerSpin[cur - 1] reads for cur 0 (0x801E6610, which slotSelUpdate and
 * titleUpdate form as gBannerSpin - 4), if that ever happens. s32 by its
 * value; not a recovered type. */
static s32 D_801E6610 = -110;
f32 gBannerSpin[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
static u8 sTitleTextR = 0xFF;
static u8 sTitleTextG = 0xFF;
static u8 sTitleTextB = 0xFF;
static s32 sTitleIdleTimer = 600;
static u8 sDemoIndex = 0;

f32  sinf(f32 x);

#define ABS(x) ((x) > 0 ? (x) : -(x))
#define FADE(x, full) \
    ((gFgSwingStage[4] < 2) \
        ? (((111.0f - (x)) * 255.0f / 110.0f > 255.0f) \
            ? (full) \
            : (((110.0f - (x)) * 255.0f / 110.0f < 0) ? 0 : (110.0f - (x)) * 255.0f / 110.0f)) \
        : (full))
#define PULSE(k) (sinf(gMenuTimer * (k)) * 90.0f + 128.0f + 38.0f)

/* The title menu's per-frame draw and input: the four entries (the current
 * one pulsing), the banners' sway and spin, the glove's idle animation, and
 * the idle timeout into the demo. Byte-exact only with fixup_asm.py's passes
 * 0c and 0d (notes/matching/title.md). */
s32 titleUpdate(MenuInput *input, State *state) {
    s32 i;
    s32 j;

    gPracticeMode = 0;
    pauseMenuUpdate();
    if (input->code != MENU_INPUT_NONE) {
        sTitleIdleTimer = 600;
    }
    for (i = 0; i < 6; i++) {
        if (D_801F69D0[i].x < 44.0f) {
            D_801F69D0[i].x += 2.0f;
        }
    }
    for (i = 0; i < 4; i++) {
        if (state->cur == i + 1) {
            sTitleItemBrightTarget[i] = 0xFF;
            D_801E65E8[i] = 0.25f;
        } else {
            sTitleItemBrightTarget[i] = 0xB4;
            D_801E65E8[i] = 0.1f;
        }
        if (D_801E65E8[i] < D_801E65F8[i]) {
            if (ABS(D_801E65E8[i] - D_801E65F8[i]) > 0.04) {
                D_801E65F8[i] -= 0.01;
            } else {
                D_801E65F8[i] = D_801E65E8[i];
            }
        }
        if (D_801E65E8[i] > D_801E65F8[i]) {
            if (ABS(D_801E65E8[i] - D_801E65F8[i]) > 0.04) {
                D_801E65F8[i] += 0.01;
            } else {
                D_801E65F8[i] = D_801E65E8[i];
            }
        }
        if (sTitleItemBrightTarget[i] < sTitleItemBright[i]) {
            sTitleItemBright[i] -= 2;
        } else {
            sTitleItemBright[i] = sTitleItemBrightTarget[i];
        }
        if (sTitleItemBrightTarget[i] > sTitleItemBright[i]) {
            sTitleItemBright[i] += 2;
        } else {
            sTitleItemBright[i] = sTitleItemBrightTarget[i];
        }
        if (state->cur != i + 1) {
            if (i == 0) {
                textPrint(gFgSwingAmp[1] + 199.0f, i * 35 + 53, sTitleTextR, sTitleTextG, sTitleTextB, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, gMsgMenu[i][gGameState[0].language], TEXT_ALIGN_CENTER);
            }
            if (i == 1) {
                textPrint(199.0f - gFgSwingAmp[0], i * 35 + 63, sTitleTextR, sTitleTextG, sTitleTextB, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, gMsgMenu[i][gGameState[0].language], TEXT_ALIGN_CENTER);
            }
            if (i == 2) {
                textPrint(gFgSwingAmp[2] + 199.0f, i * 35 + 73, sTitleTextR, sTitleTextG, sTitleTextB, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, gMsgMenu[i][gGameState[0].language], TEXT_ALIGN_CENTER);
            }
            if (i == 3) {
                textPrint(gFgSwingAmp[2] + 199.0f, i * 35 + 83, sTitleTextR, sTitleTextG, sTitleTextB, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, gMsgDifficulty[MSG_DIFF_TIME_TRIAL][gGameState[0].language], TEXT_ALIGN_CENTER);
            }
        } else {
            if (i == 0) {
                textPrint(gFgSwingAmp[1] + 199.0f, i * 35 + 53, sTitleTextR, sTitleTextG, sTitleTextB, FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) * (sTitleItemBright[i] / 255) / 255.0f, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgMenu[i][gGameState[0].language], TEXT_ALIGN_CENTER);
            }
            if (i == 1) {
                textPrint(199.0f - gFgSwingAmp[0], i * 35 + 63, sTitleTextR, sTitleTextG, sTitleTextB, FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) * (sTitleItemBright[i] / 255) / 255.0f, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgMenu[i][gGameState[0].language], TEXT_ALIGN_CENTER);
            }
            if (i == 2) {
                textPrint(gFgSwingAmp[2] + 199.0f, i * 35 + 73, sTitleTextR, sTitleTextG, sTitleTextB, FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) * (sTitleItemBright[i] / 255) / 255.0f, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgMenu[i][gGameState[0].language], TEXT_ALIGN_CENTER);
            }
            if (i == 3) {
                textPrint(gFgSwingAmp[2] + 199.0f, i * 35 + 83, sTitleTextR, sTitleTextG, sTitleTextB, FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) * (sTitleItemBright[i] / 255) / 255.0f, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgDifficulty[MSG_DIFF_TIME_TRIAL][gGameState[0].language], TEXT_ALIGN_CENTER);
            }
        }
        if (gBannerSwayOff == 0) {
            gFgObjs[0]->rot.x = gBannerSpin[2];
            gFgObjs[0]->rot.y = sinf(gMenuTimer * 0.2) * 0.1 + 3.14;
            gFgObjs[0]->rot.z = sinf(gMenuTimer * 0.15) * 0.1;
            gFgObjs[1]->rot.x = gBannerSpin[1];
            gFgObjs[1]->rot.y = sinf(gMenuTimer * 0.3) * 0.1 + 3.14;
            gFgObjs[1]->rot.z = sinf(gMenuTimer * 0.15) * 0.1;
            gFgObjs[2]->rot.x = gBannerSpin[0];
            gFgObjs[2]->rot.y = sinf(gMenuTimer * 0.1) * 0.1 + 3.14;
            gFgObjs[2]->rot.z = sinf(gMenuTimer * 0.15) * 0.1;
            gFgObjs[3]->rot.x = gBannerSpin[3];
            gFgObjs[3]->rot.y = sinf(gMenuTimer * 0.18) * 0.1 + 3.14;
            gFgObjs[3]->rot.z = sinf(gMenuTimer * 0.15) * 0.1;
        }
        for (j = 0; j < gFgObjCount; j++) {
            eulerToQuat(&gFgObjs[j]->orient, &gFgObjs[j]->rot.x);
        }
    }
    gMenuCallOnLeave = 1;
    menuCameraOrbitUpdate();
    if (randInt(200) == 15) {
        if (gFgObjs[4]->anim->seg == 2 && gFgObjs[4]->anim->loop != 0) {
            gFgObjs[4]->anim->loop = 0;
            animPlay(gFgObjs[4], 3, 0, 1, 1.0f);
            animPlay(gFgObjs[4], 2, 1, 1, 1.0f);
        }
    }
    sTitleIdleTimer--;
    if (sTitleIdleTimer == 0) {
        gMenuNextState = MENU_DEMO;
        gBannerSwayOff = 31;
        sTitleIdleTimer = 600;
        gSaveSlotIndex = 6;
        gMenuCallOnLeave = 0;
        gMenuExitFade = 1;
        gGameState[0].exitFlags |= EXIT_FLAG_PENDING;
        menuFadeClose();
        return 1;
    }
    if (gPads[4].pressed[PAD_Z] != 0) {
        gDemoMode++;
        if (gDemoMode >= 3) {
            gDemoMode = 0;
        }
    }
    gFgSwingStage[4] = 1;
    if (gMenuFadeDone != 0) {
        menuNavigate(input, state);
    } else {
        gMenuCursorX = (f32)state->items[state->cur].x + gMenuCursorXOff;
        gMenuCursorY = state->items[state->cur].y;
        gMenuCursor.x -= (gMenuCursor.x - (f32)gMenuCursorX) / 3.0f;
        gMenuCursor.y -= (gMenuCursor.y - (f32)gMenuCursorY) / 3.0f;
    }
    if (state->cur == TITLE_ROW_LEVEL_SELECT && !(gCheatsOn & CHEAT_BIT(CHEAT_LEVEL_SELECT))) {
        state->cur = TITLE_ROW_START;
    }
    if (input->code == MENU_INPUT_DOWN || input->code == MENU_INPUT_UP) {
        if (state->cur > 0) {
            gBannerSpin[state->cur - 1] = 6.28f;
        }
    }
    gBannerSpin[0] *= 0.9;
    gBannerSpin[1] *= 0.9;
    gBannerSpin[2] *= 0.9;
    gBannerSpin[3] *= 0.9;
    if (input->code == MENU_INPUT_SELECT || input->code == MENU_INPUT_BACK) {
        if (gMenuFadeDir == MENU_FADE_CLOSE && gMenuFadeDone == 0) {
            return 0;
        }
        if (gMenuNextState == MENU_LEVELSEL || gMenuNextState == MENU_TIMETRIAL) {
            gMenuExitFade = 1;
            gGameState[0].exitFlags |= EXIT_FLAG_PENDING;
        }
        gMenuExitFade = 0;
        if (state->cur == TITLE_ROW_PRACTICE) {
            gMenuExitFade = 1;
        }
        menuFadeClose();
        fgSwingLeaveInit(4);
        gFgObjs[4]->anim->loop = 0;
        animPlay(gFgObjs[4], 1, 0, 0, 0.7f);
        return 1;
    }
    profDraw();
    fgSwingArrive(4);
    return 0;
}

/* Starts the attract demo: slot 6, demo playback, and the next of five
 * levels or the fly-through (sDemoIndex). */
s32 titleDemoStart(MenuInput *input, State *state) {
    stopDrawing("dkr");
    memFill(gFramebuffer0, 0, 0x25800);
    memFill(gFramebuffer1, 0, 0x25800);
    killTitle();
    gTextScale = 1.0f;
    stopDrawing("dkr");
    gMenuExitFade = 1;
    gSaveSlotIndex = 6;
    gSaveSlots[gSaveSlotIndex].difficulty = DIFFICULTY_NORMAL;
    cheatThrow(CHEAT_ALL_CHEATS_OFF, 0);
    gCheatTextTick = 1;
    gameInitNew();
    gDemoMode = 2;
    switch (sDemoIndex) {
    case 0:
        stNewLevel(LEVEL_ATLANTIS_1);
        break;
    case 1:
        stNewLevel(LEVEL_CARNIVAL_2);
        break;
    case 2:
        stNewLevel(LEVEL_PIRATES_1);
        break;
    case 3:
        stNewLevel(LEVEL_PREHIST_1);
        break;
    case 4:
        stNewLevel(LEVEL_FEAR_1);
        break;
    case 5:
        gDemoMode = 0;
        setFlythru();
        break;
    }
    sDemoIndex = (sDemoIndex + 1) % 6;
    return 0;
}

/*
 * The options screen (MENU_OPTIONS): two 16-segment sliders for the music
 * and sound-effect volumes (the note and the horn), CREDITS and HI SCORES.
 *
 * Entry points: the handlers optionsInit, optionsStartSway, optionsUpdate
 * and optionsExit.
 * Matching notes and the carve's history: notes/matching/options.md.
 */
#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "landload.h"
#include "light.h"
#include "maths.h"
#include "menu.h"
#include "messages.h"
#include "objbank.h"
#include "options.h"
#include "platform.h"
#include "records.h"
#include "screen.h"
#include "sequencer.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "title.h"
#include "wind.h"
#ifdef GLOVER_PORT
/* Enhancements pages (below): live port settings, applied and saved by
 * port/runtime/settings.c. */
#include "port_input.h"
#include "port_gfx.h"
#include "port_settings.h"
extern s32 sprintf(void *buf, void *fmt, ...);
#endif

/* The "$Revision" pair every source file emits; it must precede all rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

extern Unk801F1B24 gPclTex[];

/* THIS OBJECT'S DATA, defined here (notes/data/options.md).
 *
 * .data, vram 0x801E66B0..0x801E66BC: three words between two runs of linker
 * debris ("ey_get@G$0A@" below, "f_it" above). Only the middle one is
 * referenced. The other two are UNKNOWN: s32 is the smallest declaration
 * that holds each place, not a recovered type. */
static s32 D_801E66B0 = 0;
static s32 sSfxClickDelay = 5;
static s32 D_801E66B8 = 3;

/* .bss, vram 0x801F6DC0..0x801F7D2C: the screen's sprites, an ScreenSpr, two
 * arrays of sixteen and another ScreenSpr. gMusicSlider is global though
 * only this file uses it: it starts on 8 (0x801F6E38) behind the 0x74-byte
 * sOptionsNote, and a static is aligned at most on 4
 * (notes/BSS_ALIGNMENT.md). No header declares it. */
static ScreenSpr sOptionsNote;
ScreenSpr gMusicSlider[16];
static ScreenSpr sSfxSlider[16];
static ScreenSpr sOptionsHorn;

f32  sinf(f32 x);

/* State.cur on the options screen: the rows of sMenuStates[MENU_OPTIONS]
 * (menu.c), by what optionsUpdate does on each (the stick moves
 * gMusicVolume on row 0, gSfxVolume on row 1) and the labels it prints. */
enum OptionsRow {
    OPTIONS_ROW_MUSIC,      /* gMusicVolume, sOptionsNote pulses */
    OPTIONS_ROW_SFX,        /* gSfxVolume, sOptionsHorn pulses */
#ifdef GLOVER_PORT
    OPTIONS_ROW_ENHANCEMENTS, /* port-only; MENU_ENHANCEMENTS */
#endif
    OPTIONS_ROW_CREDITS,    /* gMsgCredits; MENU_CREDITS */
    OPTIONS_ROW_HI_SCORES   /* MSG_MENU_HI_SCORES; MENU_RECORDS */
};

#ifdef GLOVER_PORT
static void enhBannerSwingLeave(void);
#endif

s32 optionsExit(MenuInput *input, State *state) {
    s32 i;

    if (gMenuFadeDone == 0) {
        optionsUpdate(input, state);
#ifdef GLOVER_PORT
        enhBannerSwingLeave();
#endif
        fgSwingLeave(4);
        menuFadeWait();
        return 0;
    }
    fgObjsFree();
    for (i = 0; i < 16; i++) {
        screenSprFree(&gMusicSlider[i]);
        screenSprFree(&sSfxSlider[i]);
    }
    screenSprFree(&sOptionsNote);
    screenSprFree(&sOptionsHorn);
    return 1;
}

/* FADE is the FGObj swing's alpha (menu.c's fgSwingLeave), written out at
 * each use as the ROM has it; PULSE the selected item's throb. */
#define FADE(x, full) \
    ((gFgSwingStage[4] < 2) \
        ? (((111.0f - (x)) * 255.0f / 110.0f > 255.0f) \
            ? (full) \
            : (((110.0f - (x)) * 255.0f / 110.0f < 0) ? 0 : (110.0f - (x)) * 255.0f / 110.0f)) \
        : (full))
#define FADE_HALF(x) \
    ((gFgSwingStage[4] < 2) \
        ? (((111.0f - (x)) * 255.0f / 110.0f > 255.0f) \
            ? 0x7F \
            : (((110.0f - (x)) * 255.0f / 110.0f < 0) ? 0 : (110.0f - (x)) * 255.0f / 110.0f / 2.0f)) \
        : 0x7F)
#define PULSE(k) (sinf(gMenuTimer * (k)) * 90.0f + 128.0f + 38.0f)

#ifdef GLOVER_PORT
/*
 * Fifth capsule for the port-only ENHANCEMENTS row.
 *
 * The original screen has four banners (gFgObjs[0..3], the glove is
 * gFgObjs[4]), animated by menu.c's four-slot swing rig (fgSwingInit,
 * fgSwingArrive, fgSwingLeave; its speed/delay/bounce arrays hold four
 * slots and gFgSwingStage[4] is the shared fade word).  This extra
 * capsule at gFgObjs[5] runs the same arrival/leave curves from its own
 * slot state in the same functions, so it bounces, swings and fades
 * with the other four.  Its rest position is the gap between the SFX
 * and CREDITS capsules, behind the ENHANCEMENTS label (row y 136).
 */
#define ENH_BANNER_X (-25.0f)
#define ENH_BANNER_Y (-27.0f)
#define ENH_BANNER_DELAY 12
#define ENH_BANNER_BOUNCE 0.28f
#define ENH_BANNER_DIR 2 /* -x, like the CREDITS banner */

static f32 sEnhBannerSpin;
static f32 sEnhBannerAmp;
static f32 sEnhBannerSpeed;
static s32 sEnhBannerStage;
static s32 sEnhBannerTick;
static f32 sEnhBannerRestX;
static f32 sEnhBannerRestY;
static f32 sEnhBannerRestRot;

/* The banners' opacity: FADE(gFgSwingAmp[0], 0xFF) while not leaving. */
#define ENH_FADE_ALPHA() \
    ((gFgSwingStage[4] < 2) \
        ? (((111.0f - gFgSwingAmp[0]) * 255.0f / 110.0f > 255.0f) \
            ? 0xFF \
            : (((110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f < 0.0f) ? 0 \
                : (110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f)) \
        : 0xFF)

/* fgSwingInit for the fifth slot. */
static void enhBannerSwingInit(void) {
    sEnhBannerRestX = gFgObjs[5]->pos.x;
    sEnhBannerRestY = gFgObjs[5]->pos.y;
    sEnhBannerRestRot = gFgObjs[5]->rot.y;
    sEnhBannerAmp = 300.0f;
    sEnhBannerSpeed = 4.0f;
    sEnhBannerStage = 1;
    sEnhBannerTick = 0;
    sEnhBannerSpin = 0.0f;
}

/* fgSwingArrive for the fifth slot (one banner apportioned out of the
 * shared curve; same stages, bounce and rest snap as menu.c). */
static void enhBannerSwingArrive(void) {
    if (sEnhBannerStage < 4) {
        gFgObjs[5]->alpha = (u8)ENH_FADE_ALPHA();
        switch (ENH_BANNER_DIR) {
        case 0:
            gFgObjs[5]->pos.y = sEnhBannerRestY + sEnhBannerAmp;
            gFgObjs[5]->rot.x = sEnhBannerRestRot + sEnhBannerAmp / 10.0f;
            break;
        case 1:
            gFgObjs[5]->pos.y = sEnhBannerRestY - sEnhBannerAmp;
            gFgObjs[5]->rot.x = sEnhBannerRestRot + sEnhBannerAmp / 10.0f;
            break;
        case 2:
            gFgObjs[5]->pos.x = sEnhBannerRestX - sEnhBannerAmp * 1.2f;
            gFgObjs[5]->rot.x = sEnhBannerRestRot + sEnhBannerAmp / 10.0f;
            break;
        default:
            gFgObjs[5]->pos.x = sEnhBannerRestX + sEnhBannerAmp * 1.2f;
            gFgObjs[5]->rot.x = sEnhBannerRestRot + sEnhBannerAmp / 10.0f;
            break;
        }
        if (sEnhBannerTick > ENH_BANNER_DELAY) {
            sEnhBannerAmp -= sEnhBannerSpeed;
            if (sEnhBannerAmp < 0.0f) {
                sEnhBannerAmp = 0.0f;
            }
            sEnhBannerSpeed += 0.8f;
            if (sEnhBannerAmp < 1.0f) {
                sEnhBannerSpeed *= -ENH_BANNER_BOUNCE;
                sEnhBannerStage++;
            }
            if (sEnhBannerStage >= 3) {
                gFgObjs[5]->pos.x = sEnhBannerRestX;
                gFgObjs[5]->pos.y = sEnhBannerRestY;
                gFgObjs[5]->rot.x = sEnhBannerRestRot;
                sEnhBannerAmp = 0.0f;
            }
        }
    }
    sEnhBannerTick++;
}

/* fgSwingLeaveInit for the fifth slot. */
static void enhBannerSwingLeaveInit(void) {
    sEnhBannerRestX = gFgObjs[5]->pos.x;
    sEnhBannerRestY = gFgObjs[5]->pos.y;
    sEnhBannerRestRot = gFgObjs[5]->rot.y;
    sEnhBannerSpeed = 3.0f;
}

/* fgSwingLeave for the fifth slot. */
static void enhBannerSwingLeave(void) {
    gFgObjs[5]->alpha = (u8)ENH_FADE_ALPHA();
    switch (ENH_BANNER_DIR) {
    case 0:
        gFgObjs[5]->pos.y = sEnhBannerRestY + sEnhBannerAmp;
        break;
    case 1:
        gFgObjs[5]->pos.y = sEnhBannerRestY - sEnhBannerAmp;
        break;
    case 2:
        gFgObjs[5]->pos.x = sEnhBannerRestX - sEnhBannerAmp * 1.6f;
        break;
    default:
        gFgObjs[5]->pos.x = sEnhBannerRestX + sEnhBannerAmp * 1.6f;
        break;
    }
    gFgObjs[5]->rot.x = sEnhBannerRestRot + sEnhBannerAmp / 10.0f;
    if (sEnhBannerAmp < 500.0f) {
        sEnhBannerAmp += sEnhBannerSpeed;
        sEnhBannerSpeed += 0.8f;
    }
}
#endif /* GLOVER_PORT */

/* The options screen's per-frame draw and input: the sliders follow the
 * stick on the selected row (the sound row clicks every five ticks), the
 * selected item pulses. Byte-exact only with fixup_asm.py's pass 0c (the
 * measurement in notes/matching/options.md). */
s32 optionsUpdate(MenuInput *input, State *state) {
    s32 i;
    s32 j;

    textSetFont(TEXT_FONT_HELP);
    textPrint(260, gFgSwingAmp[0] / 4.0f + 227.0f, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgSlot[MSG_SLOT_BACK][gGameState[0].language], TEXT_ALIGN_CENTER);
    textSetFont(TEXT_FONT_BIG);
    if (gBannerSwayOff == 0) {
        gFgObjs[0]->rot.x = gBannerSpin[1];
        gFgObjs[0]->rot.y = sinf(gMenuTimer * 0.2) * 0.1 + 3.14;
        gFgObjs[0]->rot.z = sinf(gMenuTimer * 0.15) * 0.1;
        gFgObjs[1]->rot.x = gBannerSpin[0];
        gFgObjs[1]->rot.y = sinf(gMenuTimer * 0.3) * 0.1 + 3.14;
        gFgObjs[1]->rot.z = sinf(gMenuTimer * 0.15) * 0.1;
        gFgObjs[2]->rot.x = gBannerSpin[3];
        gFgObjs[2]->rot.y = sinf(gMenuTimer * 0.15) * 0.1 + 3.14;
        gFgObjs[2]->rot.z = sinf(gMenuTimer * 0.2) * 0.1;
        gFgObjs[3]->rot.x = gBannerSpin[2];
        gFgObjs[3]->rot.y = sinf(gMenuTimer * 0.19) * 0.1 + 3.14;
        gFgObjs[3]->rot.z = sinf(gMenuTimer * 0.2) * 0.1;
#ifdef GLOVER_PORT
        gFgObjs[5]->rot.x = sEnhBannerSpin;
        gFgObjs[5]->rot.y = sinf(gMenuTimer * 0.18) * 0.1 + 3.14;
        gFgObjs[5]->rot.z = sinf(gMenuTimer * 0.17) * 0.1;
#endif
    }
    switch (state->cur) {
    case OPTIONS_ROW_MUSIC:
        gMusicVolume += (s16)(gPads[gPadPort].stickX / 30);
        break;
    case OPTIONS_ROW_SFX:
        gSfxVolume += (s16)(gPads[gPadPort].stickX / 30);
        if (gPads[gPadPort].stickX != 0) {
            if (sSfxClickDelay == 0) {
                sndStartSound(SFX_BOUNCE, 100, 0x80, 0, SND_PRIO_DEFAULT);
                sSfxClickDelay = 5;
            } else {
                sSfxClickDelay--;
            }
        }
        break;
    }
    sOptionsNote.x = 2.0f * gFgSwingAmp[2] + 260.0f;
    sOptionsHorn.x = 270.0f - gFgSwingAmp[1];
    if (gSfxVolume < 0) {
        gSfxVolume = 0;
    }
    if (gSfxVolume > 160) {
        gSfxVolume = 160;
    }
    if (gMusicVolume < 0) {
        gMusicVolume = 0;
    }
    if (gMusicVolume > 160) {
        gMusicVolume = 160;
    }
    for (j = 0; j < 16; j++) {
        gMusicSlider[j].x = (j * 6 + 135) + gFgSwingAmp[2];
        gMusicSlider[j].a = FADE(gFgSwingAmp[0], 0xFF);
        sSfxSlider[j].x = (j * 6 + 135) - 2.0f * gFgSwingAmp[1];
        sSfxSlider[j].a = FADE(gFgSwingAmp[0], 0xFF);
        if ((f32)(gMusicVolume - 5) / 10.0 < j) {
            gMusicSlider[j].a = FADE_HALF(gFgSwingAmp[0]);
        }
        if ((f32)(gSfxVolume - 5) / 10.0 < j) {
            sSfxSlider[j].a = FADE_HALF(gFgSwingAmp[0]);
        }
    }
    pauseMenuUpdate();
    for (i = 0; i < gFgObjCount; i++) {
        eulerToQuat(&gFgObjs[i]->orient, &gFgObjs[i]->rot.x);
    }
    if (state->cur == OPTIONS_ROW_SFX) {
        sOptionsHorn.a = FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) / 255.0f;
    } else {
        sOptionsHorn.a = FADE(gFgSwingAmp[0], 0xFF);
    }
    if (state->cur == OPTIONS_ROW_MUSIC) {
        sOptionsNote.a = FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) / 255.0f;
    } else {
        sOptionsNote.a = FADE(gFgSwingAmp[0], 0xFF);
    }
#ifdef GLOVER_PORT
    if (state->cur == OPTIONS_ROW_ENHANCEMENTS) {
        textPrint(gFgSwingAmp[0] + 160.0f, 136, 0xFF, 0xFF, 0xFF, FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) / 255.0f, 1.0f, 1.0f, TEXT_STATE_NEW, (u8 *)"ENHANCEMENTS...", TEXT_ALIGN_CENTER);
    } else {
        textPrint(gFgSwingAmp[0] + 160.0f, 136, 0xFF, 0xFF, 0xFF, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, (u8 *)"ENHANCEMENTS...", TEXT_ALIGN_CENTER);
    }
#endif
    if (state->cur == OPTIONS_ROW_CREDITS) {
        textPrint(gFgSwingAmp[0] + 173.0f, 161, 0xFF, 0xFF, 0xFF, FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) / 255.0f, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgCredits[gGameState[0].language], TEXT_ALIGN_CENTER);
    } else {
        textPrint(gFgSwingAmp[0] + 173.0f, 161, 0xFF, 0xFF, 0xFF, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, gMsgCredits[gGameState[0].language], TEXT_ALIGN_CENTER);
    }
    if (state->cur == OPTIONS_ROW_HI_SCORES) {
        textPrint(175, gFgSwingAmp[1] + 193.0f, 0xFF, 0xFF, 0xFF, FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) / 255.0f, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgMenu[MSG_MENU_HI_SCORES][gGameState[0].language], TEXT_ALIGN_CENTER);
    } else {
        textPrint(175, gFgSwingAmp[1] + 193.0f, 0xFF, 0xFF, 0xFF, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, gMsgMenu[MSG_MENU_HI_SCORES][gGameState[0].language], TEXT_ALIGN_CENTER);
    }
    textPrint(160, 30, 0xFF, 0xFF, 0xFF, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, gMsgMenu[MSG_MENU_OPTIONS][gGameState[0].language], TEXT_ALIGN_CENTER);
    menuCameraOrbitUpdate();
    menuNavigate(input, state);
    if (input->code == MENU_INPUT_DOWN || input->code == MENU_INPUT_UP) {
#ifdef GLOVER_PORT
        /* Spin the capsule behind the row just left (the inserted
         * ENHANCEMENTS row shifts the CREDITS/HI SCORES slots and owns
         * the fifth capsule's own spin value). */
        if (state->cur == OPTIONS_ROW_ENHANCEMENTS) {
            sEnhBannerSpin = 6.28f;
        } else if (state->cur == OPTIONS_ROW_CREDITS) {
            gBannerSpin[2] = 6.28f;
        } else if (state->cur == OPTIONS_ROW_HI_SCORES) {
            gBannerSpin[3] = 6.28f;
        } else if (state->cur >= 0 && state->cur < 2) {
            gBannerSpin[state->cur] = 6.28f;
        }
#else
        gBannerSpin[state->cur] = 6.28f;
#endif
    }
    gBannerSpin[0] *= 0.9;
    gBannerSpin[1] *= 0.9;
    gBannerSpin[2] *= 0.9;
    gBannerSpin[3] *= 0.9;
#ifdef GLOVER_PORT
    sEnhBannerSpin *= 0.9f;
#endif
    if (input->code == MENU_INPUT_SELECT || input->code == MENU_INPUT_BACK) {
#ifdef GLOVER_PORT
        if (state->cur == OPTIONS_ROW_ENHANCEMENTS && input->code == MENU_INPUT_SELECT) {
            /* menuNavigate already queued MENU_ENHANCEMENTS from the item. */
            if (gMenuFadeDir == MENU_FADE_CLOSE && gMenuFadeDone == 0) {
                return 0;
            }
            menuFadeClose();
            fgSwingLeaveInit(4);
#ifdef GLOVER_PORT
            enhBannerSwingLeaveInit();
#endif
            gFgObjs[4]->anim->loop = 0;
            animPlay(gFgObjs[4], 1, 0, 0, 0.7f);
            return 1;
        }
#endif
        if (state->cur >= OPTIONS_ROW_CREDITS || input->code == MENU_INPUT_BACK) {
            if (gMenuFadeDir == MENU_FADE_CLOSE && gMenuFadeDone == 0) {
                return 0;
            }
            menuFadeClose();
            fgSwingLeaveInit(4);
#ifdef GLOVER_PORT
            enhBannerSwingLeaveInit();
#endif
            gFgObjs[4]->anim->loop = 0;
            animPlay(gFgObjs[4], 1, 0, 0, 0.7f);
            return 1;
        }
    }
#ifdef GLOVER_PORT
    enhBannerSwingArrive();
#endif
    fgSwingArrive(4);
    return 0;
}

s32 optionsStartSway(MenuInput *input, State *state) {
    gBannerSwayOff = 0;
    return 1;
}

/* Sets up the sound options screen: two 16-segment sliders, one for each of
 * the two volume levels (gMusicVolume on the upper row, gSfxVolume on the
 * lower; a segment past (level - 5) / 10 is dimmed to 0x5A), four banners,
 * the glove, and the horn and note sprites with their animation records. */
s32 optionsInit(MenuInput *input, State *state) {
    s32 i;

    menuFadeOpen();
    gBannerSpin[0] = 0.0f;
    gBannerSpin[1] = 0.0f;
    gBannerSpin[2] = 0.0f;
    gBannerSpin[3] = 0.0f;
    textSetFont(TEXT_FONT_BIG);
    for (i = 0; i < 16; i++) {
        screenObjAdd(&gMusicSlider[i], "sliderbit.bmp", i * 6 + 155, 80, 0, 1);
        gMusicSlider[i].a = 0xFF;
        gMusicSlider[i].r = 0xFF;
        gMusicSlider[i].g = 0x50;
        gMusicSlider[i].b = 0xFF;
        gMusicSlider[i].scaleX = 990;
        gMusicSlider[i].scaleY = 1450 - (16 - i) * 60;
        if ((f32)(gMusicVolume - 5) / 10.0 < i) {
            gMusicSlider[i].a = 0x5A;
        }
        screenObjAdd(&sSfxSlider[i], "sliderbit.bmp", i * 6 + 155, 110, 0, 1);
        sSfxSlider[i].a = 0xFF;
        sSfxSlider[i].r = 0x50;
        sSfxSlider[i].g = 0xFF;
        sSfxSlider[i].b = 0x50;
        sSfxSlider[i].scaleX = 990;
        sSfxSlider[i].scaleY = 1450 - (16 - i) * 60;
        if ((f32)(gSfxVolume - 5) / 10.0 < i) {
            sSfxSlider[i].a = 0x5A;
        }
    }
    fgObjCreate("newwave.ndo", -25.0f, 18.0f, 500.0f, 0.1f, 0.0f, 3.14f, 1.2f, 0.7f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[0], ACTOR_PART_ANIM);
    animPlay(gFgObjs[0], 0, 1, 1, 1.0f);
    gFgObjs[0]->scale.x = 1.3f;
    fgObjCreate("newwave.ndo", -25.0f, 70.0f, 500.0f, 0.1f, 0.0f, 3.14f, 1.0f, 0.7f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[1], ACTOR_PART_ANIM);
    animPlay(gFgObjs[1], 0, 1, 1, 1.1f);
    gFgObjs[1]->scale.x = 1.3f;
    fgObjCreate("newwave.ndo", -25.0f, -125.0f, 500.0f, 0.1f, 0.0f, 3.14f, 0.9f, 0.9f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[2], ACTOR_PART_ANIM);
    animPlay(gFgObjs[2], 0, 1, 1, 0.9f);
    gFgObjs[2]->scale.x = 1.3f;
    fgObjCreate("newwave.ndo", -25.0f, -70.0f, 500.0f, 0.1f, 0.0f, 3.14f, 0.9f, 0.9f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[3], ACTOR_PART_ANIM);
    animPlay(gFgObjs[3], 0, 1, 1, 0.9f);
    gFgObjs[3]->scale.x = 1.3f;
    fgObjCreate("newglove.ndo", 360.0f, 396.0f, 550.0f, 0.0f, 3.5f, 0.0f, 1.0f, 1.0f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[4], ACTOR_PART_ANIM);
    animPlay(gFgObjs[4], 0, 0, 0, 1.0f);
    animPlay(gFgObjs[4], 2, 1, 1, 1.0f);
#ifdef GLOVER_PORT
    /* Fifth capsule for the port-only ENHANCEMENTS row (gFgObjs[5];
     * the glove stays at [4]).  Same model/scale family as the four
     * originals; see enhBannerSwing* above. */
    fgObjCreate("newwave.ndo", ENH_BANNER_X, ENH_BANNER_Y, 500.0f, 0.1f, 0.0f, 3.14f, 0.9f, 0.9f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[5], ACTOR_PART_ANIM);
    animPlay(gFgObjs[5], 0, 1, 1, 0.95f);
    gFgObjs[5]->scale.x = 1.3f;
#endif
    screenObjAdd(&sOptionsHorn, "horn0001.bmp", 270, 112, 0, 1);
    sOptionsHorn.frames = &gPclTex[33];
    sOptionsHorn.belowText = 0;
    screenObjAdd(&sOptionsNote, "note0001.bmp", 260, 70, 0, 1);
    sOptionsNote.frames = &gPclTex[34];
    sOptionsNote.belowText = 0;
    fgSwingInit(4);
#ifdef GLOVER_PORT
    enhBannerSwingInit();
#endif
    gFgSwingDir[0] = 3;
    gFgSwingDir[1] = 0;
    gFgSwingDir[2] = 1;
    gFgSwingDir[3] = 2;
    optionsUpdate(input, state);
    return 1;
}
#ifdef GLOVER_PORT
/*
 * Enhancements (port only): Options > ENHANCEMENTS and its sub-pages.
 * One handler set for the screens in menu.c's table, branching on
 * gMenuState; the scene (five banners and the glove) is the options
 * screen's, minus the volume sliders.  Every setting applies live through
 * port_settings.c and persists to config.ini at once.  Left/right (stick
 * or d-pad) steps a value down/up, A cycles it forward or starts a binding
 * capture, B goes back a page.  Lists longer than five rows scroll.
 */
#define ENH_VISIBLE_ROWS 5

static s32 sEnhAdjustDelay;
static s32 sEnhScroll;
static s32 sEnhCaptureRow = -1;
static s32 sEnhCaptureKind;

static const char *const sEnhActionLabels[PORT_INPUT_ACTION_COUNT] = {
    "A", "B", "Z", "START", "L", "R",
    "D-UP", "D-DOWN", "D-LEFT", "D-RIGHT",
    "C-UP", "C-DOWN", "C-LEFT", "C-RIGHT",
    "STICK UP", "STICK DOWN", "STICK LEFT", "STICK RIGHT"
};

static s32 enhCycle(s32 value, s32 lo, s32 hi, s32 step) {
    value += step;
    if (value > hi) value = lo;
    if (value < lo) value = hi;
    return value;
}

/* -1/0/+1 for this tick from the stick (with the menus' six-tick
 * repeat).  padRead synthesises stickX from the d-pad when the stick is
 * neutral, so the d-pad steps through this path too (checking its edges
 * separately would step twice per press). */
static s32 enhAdjustStep(void) {
    if (gPads[gPadPort].stickX < -40) {
        if (sEnhAdjustDelay == 0) {
            sEnhAdjustDelay = 6;
            return -1;
        }
        sEnhAdjustDelay--;
    } else if (gPads[gPadPort].stickX > 40) {
        if (sEnhAdjustDelay == 0) {
            sEnhAdjustDelay = 6;
            return 1;
        }
        sEnhAdjustDelay--;
    } else {
        sEnhAdjustDelay = 0;
    }
    return 0;
}

static s32 enhPageRowCount(s32 menuState) {
    switch (menuState) {
    case MENU_ENH_DISPLAY:
        return 6;
    case MENU_ENH_CAMERA:
        return 6;
    case MENU_ENH_SYSTEM:
        return 6;
    case MENU_ENH_CONTROLS:
        return 4;
    case MENU_ENH_KEYBOARD:
        return PORT_INPUT_ACTION_COUNT;
    case MENU_ENH_GAMEPAD:
        return PORT_INPUT_PAD_BINDINGS;
    case MENU_ENH_AUDIO:
        return 2;
    default:
        return 5;
    }
}

static s32 enhVisibleRows(s32 menuState) {
    s32 rows = enhPageRowCount(menuState);
    return rows > ENH_VISIBLE_ROWS ? ENH_VISIBLE_ROWS : rows;
}

static s32 enhGlobalRow(const State *state) {
    return sEnhScroll + state->cur;
}

/* Camera rows: right-stick camera (0) and field of view (1) are always
 * usable; auto-turn, invert X/Y, sensitivity (2..5) need the right-stick
 * camera and are skipped/greyed while it is off. */
static s32 enhCameraRowEnabled(s32 row, s32 rsOn) {
    if (row <= 1) {
        return 1;
    }
    return rsOn;
}

static void enhSyncCameraKinds(State *state) {
    s32 enabled = portInputRightStickCameraEnabled();
    s32 total = enhPageRowCount(MENU_ENH_CAMERA);
    s32 visible = enhVisibleRows(MENU_ENH_CAMERA);
    s32 i;

    if (!enabled && state->cur > 1) {
        state->cur = 0;
    }
    for (i = 0; i < visible; i++) {
        s32 row = sEnhScroll + i;
        state->items[i].kind =
            (row < total && !enhCameraRowEnabled(row, enabled))
                ? MENU_ITEM_SKIP
                : MENU_ITEM_PLAIN;
    }
}

static void enhRow(State *state, s32 row, f32 y, const char *label,
                   const char *value, int enabled) {
    u8 alpha;
    f32 scale;
    char buf[64];

    /* Rows keep one base scale whichever is selected; long strings are
     * shrunk to fit the 320px safe area instead of running off-screen. */
    scale = 0.7f;
    if (!enabled) {
        alpha = (u8)FADE_HALF(gFgSwingAmp[0]);
    } else if (state->cur == row) {
        alpha = (u8)(FADE(gFgSwingAmp[0], 255.0f) * PULSE(0.65) / 255.0f);
    } else {
        alpha = (u8)FADE(gFgSwingAmp[0], 0xFF);
        scale = 0.8f;
    }
    /* One centred "LABEL: VALUE" string, like the options screen's own
     * centred rows, so long labels cannot collide with the value. */
    if (value[0] != '\0') {
        sprintf(buf, "%s: %s", label, value);
    } else {
        sprintf(buf, "%s", label);
    }
    {
        s32 measured = textWidth((u8 *)buf, scale, scale);
        if (measured > 280) {
            scale *= 280.0f / (f32)measured;
            if (scale < 0.45f) {
                scale = 0.45f;
            }
        }
    }
    /* The Glover cursor: menuNavigate eases gMenuCursor to items[cur].x/y,
     * which the original screens author just left of the selected label
     * and a few pixels above its textPrint y.  Settings values change the
     * string's length, so recompute the item from the drawn string's
     * measured width each tick.  The font is BIG here (enhUpdate sets it
     * before the rows). */
    {
        s32 cursorX = 160 - textWidth((u8 *)buf, scale, scale) / 2 - 18;

        state->items[row].x = (u32)(cursorX < 8 ? 8 : cursorX);
        state->items[row].y = (s32)y - 8;
    }
    textPrint(160, y, 0xFF, 0xFF, 0xFF, alpha, scale, scale, TEXT_STATE_NEW,
              (u8 *)buf, TEXT_ALIGN_CENTER);
}

/* Interpolation cycles through Off / Display / 120 / 144 / 240 Hz. */
static s32 enhInterpIndex(const PortInputConfig *cfg) {
    if (cfg->interpolation == PORT_INTERP_DISPLAY) {
        return 1;
    }
    if (cfg->interpolation == PORT_INTERP_FIXED) {
        if (cfg->interpolation_hz == 120) return 2;
        if (cfg->interpolation_hz == 240) return 4;
        return 3;
    }
    return 0;
}

static s32 enhFovIndex(s32 degrees) {
    switch (degrees) {
    case 55:
        return 1;
    case 65:
        return 2;
    case 75:
        return 3;
    case 85:
        return 4;
    default:
        return 0;
    }
}

/* Config binding names use underscores; the big menu font has no '_' glyph
 * (it would silently drop it), so show spaces instead. */
static void enhDisplayValue(char *out, size_t cap, const char *in) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (in != NULL && in[i] != '\0' && i + 1u < cap) {
        out[i] = in[i] == '_' ? ' ' : in[i];
        i++;
    }
    out[i] = '\0';
}

static s32 enhDisplayModeIndex(const PortInputConfig *cfg) {
    int count = portGfxDisplayModeCount();
    int i;
    int w = 0;
    int h = 0;

    if (cfg->display_width <= 0 || cfg->display_height <= 0) {
        return 0;
    }
    for (i = 1; i < count; i++) {
        if (portGfxDisplayModeInfo(i, &w, &h) &&
            w == cfg->display_width && h == cfg->display_height) {
            return i;
        }
    }
    return 0;
}

static s32 enhFovValue(s32 index) {
    switch (index) {
    case 1:
        return 55;
    case 2:
        return 65;
    case 3:
        return 75;
    case 4:
        return 85;
    default:
        return 0;
    }
}

static void enhScrollInput(MenuInput *input, State *state) {
    s32 total = enhPageRowCount(gMenuState);

    if (total <= ENH_VISIBLE_ROWS) {
        return;
    }
    if (input->code == MENU_INPUT_DOWN &&
        state->cur == ENH_VISIBLE_ROWS - 1 &&
        sEnhScroll + ENH_VISIBLE_ROWS < total) {
        sEnhScroll++;
        input->code = MENU_INPUT_NONE;
    } else if (input->code == MENU_INPUT_UP && state->cur == 0 &&
               sEnhScroll > 0) {
        sEnhScroll--;
        input->code = MENU_INPUT_NONE;
    }
}

static void enhApplyStep(MenuInput *input, State *state) {
    const PortInputConfig *cfg = portSettingsConfig();
    s32 step = enhAdjustStep();
    s32 row = enhGlobalRow(state);

    if (step == 0 && input->code == MENU_INPUT_SELECT) {
        step = 1;
    }
    if (step == 0) {
        return;
    }
    if (gMenuState == MENU_ENH_CAMERA &&
        !enhCameraRowEnabled(row, portInputRightStickCameraEnabled())) {
        return; /* greyed out: menuNavigate skips these rows too */
    }
    switch (gMenuState) {
    case MENU_ENH_DISPLAY:
        switch (row) {
        case 0: {
            s32 idx = enhCycle(enhInterpIndex(cfg), 0, 4, step);
            if (idx == 0) {
                portSettingsSetInterpolation(PORT_INTERP_OFF, cfg->interpolation_hz);
            } else if (idx == 1) {
                portSettingsSetInterpolation(PORT_INTERP_DISPLAY, cfg->interpolation_hz);
            } else {
                portSettingsSetInterpolation(PORT_INTERP_FIXED,
                    idx == 2 ? 120 : (idx == 4 ? 240 : 144));
            }
            break;
        }
        case 1:
            portSettingsSetTextureFilter(
                enhCycle(cfg->texture_filter, 0, 2, step));
            break;
        case 2:
            portSettingsSetUpscaleFilter(
                enhCycle(cfg->upscale_filter, 0, 3, step));
            break;
        case 3:
            portSettingsSetWidescreen(!cfg->widescreen);
            break;
        case 4:
            portSettingsSetVsync(!cfg->vsync);
            break;
        case 5:
            portSettingsSetMsaa(enhCycle(cfg->msaa, 0, 3, step));
            break;
        default:
            break;
        }
        sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        break;
    case MENU_ENH_CAMERA:
        switch (row) {
        case 0:
            portSettingsSetRightStickCamera(
                !portInputRightStickCameraEnabled());
            break;
        case 1:
            portSettingsSetCameraFov(enhFovValue(
                enhCycle(enhFovIndex(cfg->camera_fov), 0, 4, step)));
            break;
        case 2:
            portSettingsSetCameraAutoTurn(
                enhCycle(cfg->camera_auto_turn, 0, 2, step));
            break;
        case 3:
            portSettingsSetRightStickCameraInvertY(
                !portInputRightStickCameraInvertY());
            break;
        case 4:
            portSettingsSetRightStickCameraInvertX(
                !portInputRightStickCameraInvertX());
            break;
        case 5:
            portSettingsSetCameraSensitivity(
                enhCycle(cfg->camera_sensitivity, 0, 2, step));
            break;
        default:
            break;
        }
        sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        break;
    case MENU_ENH_CONTROLS:
        switch (row) {
        case 2:
            portSettingsSetStickDeadzone(
                enhCycle(cfg->stick_deadzone, 0, 3, step));
            break;
        case 3:
            portSettingsSetMoveSensitivity(
                enhCycle(cfg->move_sensitivity, 0, 2, step));
            break;
        default:
            break;
        }
        if (row >= 2) {
            sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        }
        break;
    case MENU_ENH_KEYBOARD:
    case MENU_ENH_GAMEPAD:
        if (input->code == MENU_INPUT_SELECT) {
            s32 kind = gMenuState == MENU_ENH_KEYBOARD
                ? PORT_INPUT_CAPTURE_KEY : PORT_INPUT_CAPTURE_PAD;
            s32 limit = gMenuState == MENU_ENH_KEYBOARD
                ? PORT_INPUT_ACTION_COUNT : PORT_INPUT_PAD_BINDINGS;
            if (row >= 0 && row < limit &&
                portInputHostBeginCapture(kind, row)) {
                sEnhCaptureRow = row;
                sEnhCaptureKind = kind;
                sEnhAdjustDelay = 0;
                sfxPlay(SFX_MENU_SELECT, 100, 0x80, 0x80);
            }
        }
        break;
    case MENU_ENH_AUDIO:
        if (row == 0) {
            s32 volume = cfg->master_volume + (step > 0 ? 5 : -5);
            if (volume < 0) volume = 0;
            if (volume > 100) volume = 100;
            portSettingsSetMasterVolume(volume);
        } else if (row == 1) {
            portSettingsSetMute(!portSettingsMuteEnabled());
        }
        sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        break;
    case MENU_ENH_SYSTEM:
        if (row == 0) {
            portSettingsSetFullscreen(!cfg->fullscreen);
            sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        } else if (row == 1) {
            portSettingsSetFullscreenBorderless(!cfg->fullscreen_borderless);
            sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        } else if (row == 2) {
            s32 count = portGfxDisplayModeCount();
            s32 idx;
            int w = 0, h = 0;
            if (count < 1) count = 1;
            idx = enhCycle(enhDisplayModeIndex(cfg), 0, count - 1, step);
            if (idx == 0) {
                portSettingsSetDisplayResolution(0, 0);
            } else if (portGfxDisplayModeInfo(idx, &w, &h)) {
                portSettingsSetDisplayResolution(w, h);
            }
            sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        } else if (row == 3) {
            s32 count = portGfxMonitorCount();
            if (count < 1) count = 1;
            portSettingsSetMonitor(enhCycle(cfg->monitor, 0, count, step));
            sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        } else if (row == 4) {
            portSettingsSetRenderResolution(
                enhCycle(cfg->render_resolution, 0, 4, step));
            sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
        } else if (row == 5 && input->code == MENU_INPUT_SELECT) {
            portSettingsResetDefaults();
            sfxPlay(SFX_MENU_SELECT, 100, 0x80, 0x80);
        }
        break;
    default:
        break;
    }
}

static void enhDrawRows(MenuInput *input, State *state) {
    const PortInputConfig *cfg = portSettingsConfig();
    s32 capturing = portInputHostCaptureActive();
    s32 rsOn = portInputRightStickCameraEnabled();
    s32 visible = enhVisibleRows(gMenuState);
    s32 v;
    char value[48];

    for (v = 0; v < visible; v++) {
        s32 row = sEnhScroll + v;
        f32 y = 70.0f + (f32)v * 30.0f;
        const char *label = "";
        const char *val = "";

        value[0] = '\0';
        switch (gMenuState) {
        case MENU_ENH_DISPLAY:
            switch (row) {
            case 0:
                label = "INTERPOLATION";
                if (cfg->interpolation == PORT_INTERP_FIXED) {
                    sprintf(value, "%d HZ", cfg->interpolation_hz);
                } else {
                    sprintf(value, "%s",
                            cfg->interpolation == PORT_INTERP_DISPLAY
                                ? "DISPLAY" : "OFF");
                }
                val = value;
                break;
            case 1:
                label = "TEXTURE";
                val = cfg->texture_filter == PORT_TEXFILTER_NEAREST ? "NEAREST" :
                      cfg->texture_filter == PORT_TEXFILTER_BILINEAR ? "BILINEAR" :
                      "TRILINEAR";
                break;
            case 2:
                label = "UPSCALE";
                val = cfg->upscale_filter == PORT_UPSCALE_CRISP ? "CRISP" :
                      cfg->upscale_filter == PORT_UPSCALE_SMOOTH ? "SMOOTH" :
                      cfg->upscale_filter == PORT_UPSCALE_CRT ? "CRT" : "AUTO";
                break;
            case 3:
                label = "WIDESCREEN";
                val = cfg->widescreen ? "ON" : "OFF";
                break;
            case 4:
                label = "VSYNC";
                val = cfg->vsync ? "ON" : "OFF";
                break;
            case 5:
                label = "ANTI-ALIASING";
                val = cfg->msaa == PORT_MSAA_2X ? "2X" :
                      cfg->msaa == PORT_MSAA_4X ? "4X" :
                      cfg->msaa == PORT_MSAA_8X ? "8X" : "OFF";
                break;
            default:
                break;
            }
            break;
        case MENU_ENH_CAMERA:
            switch (row) {
            case 0:
                label = "RIGHT-STICK CAM";
                val = rsOn ? "ON" : "OFF";
                break;
            case 1:
                label = "FIELD OF VIEW";
                if (cfg->camera_fov == 0) {
                    val = "DEFAULT";
                } else {
                    sprintf(value, "%d DEG", cfg->camera_fov);
                    val = value;
                }
                break;
            case 2:
                label = "AUTO-TURN";
                val = cfg->camera_auto_turn == PORT_AUTOTURN_OFF ? "OFF" :
                      cfg->camera_auto_turn == PORT_AUTOTURN_REDUCED ? "REDUCED" :
                      "FULL";
                break;
            case 3:
                label = "INVERT Y";
                val = portInputRightStickCameraInvertY() ? "ON" : "OFF";
                break;
            case 4:
                label = "INVERT X";
                val = portInputRightStickCameraInvertX() ? "ON" : "OFF";
                break;
            case 5:
                label = "SENSITIVITY";
                val = cfg->camera_sensitivity == PORT_CAMSENS_LOW ? "LOW" :
                      cfg->camera_sensitivity == PORT_CAMSENS_HIGH ? "HIGH" :
                      "NORMAL";
                break;
            default:
                break;
            }
            break;
        case MENU_ENH_CONTROLS:
            switch (row) {
            case 0:
                label = "KEYBOARD...";
                break;
            case 1:
                label = "GAMEPAD...";
                break;
            case 2:
                label = "DEADZONE";
                val = cfg->stick_deadzone == PORT_DEADZONE_LOW ? "LOW" :
                      cfg->stick_deadzone == PORT_DEADZONE_MEDIUM ? "MED" :
                      cfg->stick_deadzone == PORT_DEADZONE_HIGH ? "HIGH" : "OFF";
                break;
            case 3:
                label = "MOVE SENS";
                val = cfg->move_sensitivity == PORT_MOVESENS_LOW ? "LOW" :
                      cfg->move_sensitivity == PORT_MOVESENS_HIGH ? "HIGH" :
                      "NORMAL";
                break;
            default:
                break;
            }
            break;
        case MENU_ENH_KEYBOARD:
            if (row < PORT_INPUT_ACTION_COUNT) {
                label = sEnhActionLabels[row];
                if (capturing && row == sEnhCaptureRow &&
                    sEnhCaptureKind == PORT_INPUT_CAPTURE_KEY) {
                    val = "PRESS KEY...";
                } else {
                    enhDisplayValue(value, sizeof(value), cfg->key_binding[row]);
                    val = value;
                }
            }
            break;
        case MENU_ENH_GAMEPAD:
            if (row < PORT_INPUT_PAD_BINDINGS) {
                label = sEnhActionLabels[row];
                if (capturing && row == sEnhCaptureRow &&
                    sEnhCaptureKind == PORT_INPUT_CAPTURE_PAD) {
                    val = "PRESS BUTTON...";
                } else {
                    enhDisplayValue(value, sizeof(value), cfg->pad_binding[row]);
                    val = value;
                }
            }
            break;
        case MENU_ENH_AUDIO:
            if (row == 0) {
                label = "MASTER VOLUME";
                sprintf(value, "%d", cfg->master_volume);
                val = value;
            } else if (row == 1) {
                label = "MUTE AUDIO";
                val = portSettingsMuteEnabled() ? "ON" : "OFF";
            }
            break;
        case MENU_ENH_SYSTEM:
            switch (row) {
            case 0:
                label = "FULLSCREEN";
                val = cfg->fullscreen ? "ON" : "OFF";
                break;
            case 1:
                label = "BORDERLESS";
                val = cfg->fullscreen_borderless ? "ON" : "OFF";
                break;
            case 2:
                label = "DISPLAY RES";
                if (cfg->display_width <= 0 || cfg->display_height <= 0) {
                    val = "DESKTOP";
                } else {
                    sprintf(value, "%dX%d", cfg->display_width,
                            cfg->display_height);
                    val = value;
                }
                break;
            case 3:
                label = "MONITOR";
                if (cfg->monitor <= 0) {
                    val = "AUTO";
                } else {
                    sprintf(value, "%d", cfg->monitor);
                    val = value;
                }
                break;
            case 4:
                label = "RENDER RES";
                val = cfg->render_resolution == PORT_RENDERRES_1X ? "1X" :
                      cfg->render_resolution == PORT_RENDERRES_2X ? "2X" :
                      cfg->render_resolution == PORT_RENDERRES_4X ? "4X" :
                      cfg->render_resolution == PORT_RENDERRES_8X ? "8X" :
                      "WINDOW";
                break;
            case 5:
                label = "RESTORE DEFAULTS";
                break;
            default:
                break;
            }
            break;
        default:
            switch (row) {
            case 0:
                label = "DISPLAY...";
                break;
            case 1:
                label = "CAMERA...";
                break;
            case 2:
                label = "CONTROLS...";
                break;
            case 3:
                label = "AUDIO...";
                break;
            case 4:
                label = "SYSTEM...";
                break;
            default:
                break;
            }
            break;
        }
        if (gMenuState == MENU_ENH_CAMERA) {
            enhRow(state, v, y, label, val,
                   enhCameraRowEnabled(row, rsOn));
        } else {
            enhRow(state, v, y, label, val, 1);
        }
    }
}

s32 enhExit(MenuInput *input, State *state) {
    if (gMenuFadeDone == 0) {
        enhUpdate(input, state);
        fgSwingLeave(4);
        enhBannerSwingLeave();
        menuFadeWait();
        return 0;
    }
    portInputHostCancelCapture();
    sEnhCaptureRow = -1;
    fgObjsFree();
    return 1;
}

s32 enhUpdate(MenuInput *input, State *state) {
    s32 i;
    const PortInputConfig *cfg = portSettingsConfig();
    const char *title;
    s32 parent;
    s32 navCode;
    s32 captured = 0;
    char capName[PORT_INPUT_BINDING_MAX];
    int capKind = 0;
    int capAction = -1;

    /* Binding capture completes asynchronously in the SDL event pump. */
    if (portInputHostTakeCapture(capName, sizeof(capName), &capKind,
                                 &capAction)) {
        if (capName[0] != '\0' && capAction >= 0) {
            if (capKind == PORT_INPUT_CAPTURE_KEY) {
                (void)portSettingsSetKeyBinding(capAction, capName);
            } else {
                (void)portSettingsSetPadBinding(capAction, capName);
            }
            sfxPlay(SFX_MENU_SELECT, 100, 0x80, 0x80);
        }
        sEnhCaptureRow = -1;
        captured = 1;
    }
    if (captured) {
        input->code = MENU_INPUT_NONE;
    }
    if (portInputHostCaptureActive()) {
        if (input->code == MENU_INPUT_BACK) {
            portInputHostCancelCapture();
            sEnhCaptureRow = -1;
            sfxPlay(SFX_MENU_BACK, 100, 0x80, 0x80);
        }
        input->code = MENU_INPUT_NONE;
    }
    navCode = input->code;

    if (gMenuState == MENU_ENH_CAMERA) {
        enhSyncCameraKinds(state);
    }
    enhScrollInput(input, state);
    enhApplyStep(input, state);

    textSetFont(TEXT_FONT_HELP);
    textPrint(260, gFgSwingAmp[0] / 4.0f + 227.0f, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgSlot[MSG_SLOT_BACK][gGameState[0].language], TEXT_ALIGN_CENTER);
    textSetFont(TEXT_FONT_BIG);
    if (gBannerSwayOff == 0) {
        gFgObjs[0]->rot.x = gBannerSpin[1];
        gFgObjs[0]->rot.y = sinf(gMenuTimer * 0.2) * 0.1 + 3.14;
        gFgObjs[0]->rot.z = sinf(gMenuTimer * 0.15) * 0.1;
        gFgObjs[1]->rot.x = gBannerSpin[0];
        gFgObjs[1]->rot.y = sinf(gMenuTimer * 0.3) * 0.1 + 3.14;
        gFgObjs[1]->rot.z = sinf(gMenuTimer * 0.15) * 0.1;
        gFgObjs[2]->rot.x = gBannerSpin[3];
        gFgObjs[2]->rot.y = sinf(gMenuTimer * 0.15) * 0.1 + 3.14;
        gFgObjs[2]->rot.z = sinf(gMenuTimer * 0.2) * 0.1;
        gFgObjs[3]->rot.x = gBannerSpin[2];
        gFgObjs[3]->rot.y = sinf(gMenuTimer * 0.19) * 0.1 + 3.14;
        gFgObjs[3]->rot.z = sinf(gMenuTimer * 0.2) * 0.1;
        gFgObjs[5]->rot.x = sEnhBannerSpin;
        gFgObjs[5]->rot.y = sinf(gMenuTimer * 0.18) * 0.1 + 3.14;
        gFgObjs[5]->rot.z = sinf(gMenuTimer * 0.17) * 0.1;
    }

    pauseMenuUpdate();
    for (i = 0; i < gFgObjCount; i++) {
        eulerToQuat(&gFgObjs[i]->orient, &gFgObjs[i]->rot.x);
    }

    switch (gMenuState) {
    case MENU_ENH_DISPLAY:
        title = "DISPLAY";
        parent = MENU_ENHANCEMENTS;
        break;
    case MENU_ENH_CAMERA:
        title = "CAMERA";
        parent = MENU_ENHANCEMENTS;
        break;
    case MENU_ENH_SYSTEM:
        title = "SYSTEM";
        parent = MENU_ENHANCEMENTS;
        break;
    case MENU_ENH_CONTROLS:
        title = "CONTROLS";
        parent = MENU_ENHANCEMENTS;
        break;
    case MENU_ENH_KEYBOARD:
        title = "KEYBOARD";
        parent = MENU_ENH_CONTROLS;
        break;
    case MENU_ENH_GAMEPAD:
        title = "GAMEPAD";
        parent = MENU_ENH_CONTROLS;
        break;
    case MENU_ENH_AUDIO:
        title = "AUDIO";
        parent = MENU_ENHANCEMENTS;
        break;
    default:
        title = "ENHANCEMENTS";
        parent = MENU_OPTIONS;
        break;
    }
    textPrint(160, 30, 0xFF, 0xFF, 0xFF, FADE(gFgSwingAmp[0], 0xFF), 0.8f, 0.8f, TEXT_STATE_NEW, (u8 *)title, TEXT_ALIGN_CENTER);

    enhDrawRows(input, state);

    menuCameraOrbitUpdate();
    menuNavigate(input, state);

    if (navCode == MENU_INPUT_DOWN || navCode == MENU_INPUT_UP) {
        if (state->cur < 4) {
            gBannerSpin[state->cur] = 6.28f;
        } else {
            sEnhBannerSpin = 6.28f;
        }
    }
    gBannerSpin[0] *= 0.9;
    gBannerSpin[1] *= 0.9;
    gBannerSpin[2] *= 0.9;
    gBannerSpin[3] *= 0.9;
    sEnhBannerSpin *= 0.9f;

    if (input->code == MENU_INPUT_BACK) {
        if (gMenuFadeDir == MENU_FADE_CLOSE && gMenuFadeDone == 0) {
            return 0;
        }
        gMenuNextState = parent; /* menuNavigate queued the title */
        menuFadeClose();
        fgSwingLeaveInit(4);
        enhBannerSwingLeaveInit();
        gFgObjs[4]->anim->loop = 0;
        animPlay(gFgObjs[4], 1, 0, 0, 0.7f);
        return 1;
    }
    if (input->code == MENU_INPUT_SELECT &&
        state->items[state->cur].next != MENU_NONE) {
        if (gMenuFadeDir == MENU_FADE_CLOSE && gMenuFadeDone == 0) {
            return 0;
        }
        /* menuNavigate queued the item's next state. */
        menuFadeClose();
        fgSwingLeaveInit(4);
        enhBannerSwingLeaveInit();
        gFgObjs[4]->anim->loop = 0;
        animPlay(gFgObjs[4], 1, 0, 0, 0.7f);
        return 1;
    }
    enhBannerSwingArrive();
    fgSwingArrive(4);
    return 0;
}

s32 enhInit(MenuInput *input, State *state) {
    s32 rows = enhVisibleRows(gMenuState);

    menuFadeOpen();
    gBannerSpin[0] = 0.0f;
    gBannerSpin[1] = 0.0f;
    gBannerSpin[2] = 0.0f;
    gBannerSpin[3] = 0.0f;
    textSetFont(TEXT_FONT_BIG);
    sEnhAdjustDelay = 0;
    sEnhScroll = 0;
    sEnhCaptureRow = -1;
    portInputHostCancelCapture();
    gMenuCursorXOff = 0.0f; /* as initTitleWait: menuNavigate adds it to the item x */
    portSettingsSyncFullscreenFromRenderer();
    if (gMenuState == MENU_ENH_CAMERA) {
        enhSyncCameraKinds(state);
    }
    /* The wavy capsules are the options screen's row backplates
     * (fgObjs 1,0,3,2 top-to-bottom plus the port-only fifth slot at 5);
     * pages with fewer rows park the spare capsule off-screen above. */
    fgObjCreate("newwave.ndo", -25.0f, rows > 1 ? 42.0f : 500.0f, 500.0f, 0.1f, 0.0f, 3.14f, 1.2f, 0.7f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[0], ACTOR_PART_ANIM);
    animPlay(gFgObjs[0], 0, 1, 1, 1.0f);
    gFgObjs[0]->scale.x = 1.3f;
    fgObjCreate("newwave.ndo", -25.0f, rows > 0 ? 97.0f : 500.0f, 500.0f, 0.1f, 0.0f, 3.14f, 1.0f, 0.7f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[1], ACTOR_PART_ANIM);
    animPlay(gFgObjs[1], 0, 1, 1, 1.1f);
    gFgObjs[1]->scale.x = 1.3f;
    fgObjCreate("newwave.ndo", -25.0f, rows > 3 ? -68.0f : 500.0f, 500.0f, 0.1f, 0.0f, 3.14f, 0.9f, 0.9f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[2], ACTOR_PART_ANIM);
    animPlay(gFgObjs[2], 0, 1, 1, 0.9f);
    gFgObjs[2]->scale.x = 1.3f;
    fgObjCreate("newwave.ndo", -25.0f, rows > 2 ? -13.0f : 500.0f, 500.0f, 0.1f, 0.0f, 3.14f, 0.9f, 0.9f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[3], ACTOR_PART_ANIM);
    animPlay(gFgObjs[3], 0, 1, 1, 0.9f);
    gFgObjs[3]->scale.x = 1.3f;
    fgObjCreate("newglove.ndo", 360.0f, 396.0f, 550.0f, 0.0f, 3.5f, 0.0f, 1.0f, 1.0f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[4], ACTOR_PART_ANIM);
    animPlay(gFgObjs[4], 0, 0, 0, 1.0f);
    animPlay(gFgObjs[4], 2, 1, 1, 1.0f);
    fgObjCreate("newwave.ndo", -25.0f, rows > 4 ? -123.0f : 500.0f, 500.0f, 0.1f, 0.0f, 3.14f, 0.9f, 0.9f, 1.0f, 0xFF);
    actorAllocParts(gFgObjs[5], ACTOR_PART_ANIM);
    animPlay(gFgObjs[5], 0, 1, 1, 0.95f);
    gFgObjs[5]->scale.x = 1.3f;
    fgSwingInit(4);
    enhBannerSwingInit();
    gFgSwingDir[0] = 3;
    gFgSwingDir[1] = 0;
    gFgSwingDir[2] = 1;
    gFgSwingDir[3] = 2;
    enhUpdate(input, state);
    return 1;
}
#endif /* GLOVER_PORT */

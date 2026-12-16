/*
 * The records screen (MENU_RECORDS: the high scores and each world's best
 * times) and the credits (MENU_CREDITS, scrolling CreditLines), plus the
 * paged credits levelcode.c draws over its fly-through.
 *
 * Entry points: the handlers recordsInit, recordsUpdate, recordsExit,
 * creditsInit, creditsUpdate and creditsExit; creditsPageInit and
 * creditsPageDraw for levelcode.c.
 * Matching notes and the carve's history: notes/matching/records.md.
 */
#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "draw.h"
#include "input.h"
#include "landload.h"
#include "light.h"
#include "maths.h"
#include "menu.h"
#include "messages.h"
#include "objbank.h"
#include "platform.h"
#include "savegame.h"
#include "sched.h"
#include "screen.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "wind.h"

/* The object's .bss, 0x801F6C90..0x801F6DB4 (notes/data/frontend.md),
 * in address order. One global, which include/records.h declares (the
 * header's .bss rule), so the block stands ahead of that header and of
 * game.h, which includes it. */
static s32 sHiScoresTitleAlpha;
static s32 sBestTimesTitleAlpha;
/* UNKNOWN: a word nothing references. */
static s32 D_801F6C98;
static s32 sCreditsPageRest;
static s16 sCreditsHeading;
static s32 sRecordsLeaving;
static s32 sHiScoresTitleTarget;
static s32 sBestTimesTitleTarget;
s32 gCreditsLine;
static f32 sCreditsSlideX;
static f32 sCreditsRiseY;
static f32 D_801F6CBC;
static s32 sLeftArrowAlphaTarget;
static s32 sRightArrowAlphaTarget;
/* The two arrows, "arrow.bmp" and "arrowrev.bmp". */
static ScreenSpr sRecordsArrows[2];
static s32 sRecordsTicks;

#include "game.h"
#include "records.h"
#include "string.h"

/* The "$Revision" pair every source file emits; it must precede all rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

extern LevelBest   gBestTimes[];

extern HiScore     gHiScores[];

/* THIS OBJECT'S .data, vram 0x801E6630..0x801E66A4 (ROM 0xE7630..0xE76A4),
 * in the ROM's order: 16-aligned behind title.c's "amb" debris;
 * "ey_get@G$0A@" debris above. notes/data/frontend.md. */
static f32 sRightArrowScale = 1024.0f;
static f32 sLeftArrowScale = 1024.0f;
static f32 sRecordsBoxScale = 1.0f;
static f32 sRecordsBoxScaleTarget = 1.0f;
static s32 sRecordsConfirmReset = 0;
static s32 sRecordsPage = -1;
static s32 sRecordsNextPage = -1;
/* UNKNOWN: 0x34 zero bytes nothing references. */
static s32 D_801E664C[13] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
static s32 sCreditsScroll = 0;
/* UNKNOWN: two words nothing references (4 and 0x104). */
static s32 D_801E6684 = 4;
static s32 D_801E6688 = 0x104;
static s32 sCreditsLineGap = 20;
static s32 D_801E6690 = 0;
static f32 sRecordsBounces = 0.0f;
static f32 sRecordsSlide = 250.0f;
static f32 sRecordsSlideSpeed = -53.0f;
static s32 sRecordsStickDelay = 40;
#ifdef GLOVER_PORT
/* Splat's byte at gMenuFadeAlpha + 3 (the N64 big-endian alpha byte). */
#define D_801F652B ((u8)gMenuFadeAlpha)
#else
extern u8          D_801F652B;
#endif
/* The menu cursor sprite. */

extern s32 sprintf(void *buf, void *fmt, ...);
static void recordsDrawTimes(char *title, s32 first);
f32  sinf(f32 x);
s32  abs(s32 x);

void creditsPageInit(void) {
    gCreditsLine = 1;
    sCreditsPageRest = 0;
    sCreditsHeading = 0;
    sCreditsSlideX = -300.0f;
    sCreditsRiseY = 300.0f;
}

#define ABS(x) ((x) > 0 ? (x) : -(x))

/* Draws the credits one page at a time (levelcode.c's fly-through): the
 * heading slides across the middle of the screen while the name rises
 * underneath it, each fading with its distance from rest; a page rests 50
 * ticks. Matching: notes/matching/records.md. */
void creditsPageDraw(void) {
    s32 headingAlpha;
    s32 nameAlpha;

    if (sCreditsSlideX > 500.0f) {
        sCreditsPageRest = 0;
        gCreditsLine++;
        sCreditsSlideX = -300.0f;
        sCreditsRiseY = 300.0f;
        if (gCreditsList[gCreditsLine].name[0] == 0) {
            sCreditsHeading = gCreditsLine;
            if (gCreditsList[gCreditsLine].heading[0] != 0) {
                gCreditsLine++;
            }
        }
    }
    if (sCreditsSlideX < -1.0f) {
        sCreditsRiseY += sCreditsSlideX / 3.0f;
        sCreditsSlideX -= sCreditsSlideX / 3.0f;
        if (sCreditsSlideX > -1.0f) {
            sCreditsSlideX = 0;
        }
    } else {
        sCreditsPageRest++;
        if (sCreditsPageRest > 50) {
            sCreditsRiseY += (sCreditsSlideX / 2.0f < 1.0f) ? 1.0f : sCreditsSlideX / 3.0f;
            sCreditsSlideX += (sCreditsSlideX / 2.0f < 1.0f) ? 1.0f : sCreditsSlideX / 3.0f;
        }
    }
    headingAlpha = (255.0f - ABS(sCreditsSlideX) < 0) ? 0 : 255.0f - ABS(sCreditsSlideX);
    nameAlpha = (255.0f - ABS(sCreditsSlideX * 2) < 0) ? 0 : 255.0f - ABS(sCreditsSlideX * 2);
    textSetFont(TEXT_FONT_HELP);
    if ((sCreditsHeading == gCreditsLine - 1 && sCreditsPageRest < 51) || (gCreditsList[gCreditsLine + 1].name[0] == 0 && sCreditsPageRest > 50)) {
        textPrint((s32)sCreditsSlideX + 160, 180, 0xFF, 0xFF, 0, headingAlpha, 1.0f, 1.0f, TEXT_STATE_NEW, gCreditsList[sCreditsHeading].heading, TEXT_ALIGN_CENTER);
    } else {
        textPrint(160, 180, 0xFF, 0xFF, 0, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, gCreditsList[sCreditsHeading].heading, TEXT_ALIGN_CENTER);
    }
    textPrint(160, (s32)sCreditsRiseY / 3 + 200, 0xFF, 0xFF, 0xFF, nameAlpha, 1.0f, 1.0f, TEXT_STATE_NEW, gCreditsList[gCreditsLine].name, TEXT_ALIGN_CENTER);
    textSetFont(TEXT_FONT_BIG);
}

s32 creditsInit(MenuInput *input, State *state) {
    sCreditsScroll = 0;
    gFrameInterval = 3;
    gTextScale = 1.0f;
    textSetFont(TEXT_FONT_HELP);
    gMenuReady = 1;
    menuFadeOpen();
    gMenuFadeAlpha = 0xFF;
    return 1;
}

s32 creditsUpdate(MenuInput *input, State *state) {
    s32 i;
    s32 y;

    gMenuCursor.x -= (gMenuCursor.x + 32.0f) / 4.0f;
    sCreditsScroll++;
    for (i = 0; gCreditsList[i].heading[0] != ' ' || gCreditsList[i].heading[1] != ' ' || gCreditsList[i].heading[2] != ' '; i++) {
        y = i * sCreditsLineGap - sCreditsScroll + 260;
        if (y > -20 && y < 260) {
            textPrint(0x37, y, 0xFF, 0xFF, 0xFF, D_801F652B, 1.0f, 1.0f, TEXT_STATE_NEW, gCreditsList[i].name, TEXT_ALIGN_LEFT);
            textPrint(0x24, y, 0xFF, 0x9B, 0x9B, D_801F652B, 1.0f, 1.0f, TEXT_STATE_NEW, gCreditsList[i].heading, TEXT_ALIGN_LEFT);
        } else if (y < -19 && i > 0 && gCreditsList[i + 1].heading[0] == ' ' && gCreditsList[i + 1].heading[1] == ' ' && gCreditsList[i + 1].heading[2] == ' ') {
            gMenuNextState = MENU_TITLE;
            menuFadeClose();
            return 1;
        }
    }
    menuCameraOrbitUpdate();
    menuNavigate(input, state);
    if (input->code == MENU_INPUT_SELECT || input->code == MENU_INPUT_BACK) {
        if (gMenuFadeDir != MENU_FADE_CLOSE || gMenuFadeDone != 0) {
            menuFadeClose();
            gMenuNextState = MENU_OPTIONS;
            return 1;
        }
    }
    return 0;
}

/* Scrolls the gCreditsList records up the screen, sCreditsLineGap pixels apart,
 * drawing each one that is on screen as two lines of text. */
s32 creditsExit(MenuInput *input, State *state) {
    s32 i;
    s32 y;

    sCreditsScroll++;
    if (gMenuFadeDone == 0) {
        menuFadeWait();
        for (i = 0; gCreditsList[i].heading[0] != ' ' || gCreditsList[i].heading[1] != ' ' || gCreditsList[i].heading[2] != ' '; i++) {
            y = i * sCreditsLineGap - sCreditsScroll + 260;
            if (y > -20 && y < 260) {
                textPrint(0x37, y, 0xFF, 0xFF, 0xFF, D_801F652B, 1.0f, 1.0f, TEXT_STATE_NEW, gCreditsList[i].name, TEXT_ALIGN_LEFT);
                textPrint(0x24, y, 0xFF, 0x9B, 0x9B, D_801F652B, 1.0f, 1.0f, TEXT_STATE_NEW, gCreditsList[i].heading, TEXT_ALIGN_LEFT);
            }
        }
        return 0;
    }
    gFrameInterval = 2;
    gTextScale = 1.0f;
    return 1;
}

s32 recordsExit(MenuInput *input, State *state) {
    s32 ret;

    if (gMenuFadeDone != 0) {
        screenSprFree(&sRecordsArrows[0]);
        screenSprFree(&sRecordsArrows[1]);
        fgObjsFree();
        ret = 1;
    } else {
        fgSwingLeave(2);
        recordsUpdate(input, state);
        menuFadeWait();
        ret = 0;
    }
    return ret;
}

s32 recordsInit(MenuInput *input, State *state) {
    sHiScoresTitleAlpha = 0xFF;
    sBestTimesTitleAlpha = 0;
    sHiScoresTitleTarget = 0xFF;
    sBestTimesTitleTarget = 0;
    sLeftArrowAlphaTarget = 0;
    sRightArrowAlphaTarget = 0xFF;
    sRecordsTicks = 0;
    sRecordsBounces = 0.0f;
    sRecordsSlideSpeed = 0.0f;
    fgObjCreate("titleboxb.ndo", 0.0f, -48.0f, 400.0f, 0.1f, 0.0f, 3.14f, 1.6f, 3.5f, 1.0f, 0xFF);
    fgObjCreate("titleboxbf.ndo", 0.0f, -48.0f, 400.0f, 0.1f, 0.0f, 3.14f, 1.6f, 3.5f, 1.0f, 100);
    screenObjAdd(&sRecordsArrows[0], "arrow.bmp", 0xCD, 0xD2, 4, 1);
    screenObjAdd(&sRecordsArrows[1], "arrowrev.bmp", 0x7D, 0xD2, 4, 1);
    sRecordsArrows[1].a = 0;
    D_801E6690 = 0;
    sRecordsPage = -1;
    sRecordsNextPage = -1;
    sRecordsBoxScale = 1.0f;
    sRecordsBoxScaleTarget = 1.0f;
    menuFadeOpen();
    fgSwingInit(2);
    sRecordsLeaving = 0;
    sRecordsSlide = 250.0f;
    recordsUpdate(input, state);
    return 1;
}

/* Draws one best-times table: the title, then five rows of stage name,
 * initials and m:ss time for records first..first+4, sliding in from
 * alternate sides by sRecordsSlide. Matching (the buffer's size):
 * notes/matching/records.md. */
static void recordsDrawTimes(char *title, s32 first) {
    char buf[56];

    textPrint(40.0f - sRecordsSlide, 60, 0xFF, 0xFF, 0x80, 0xFF, 0.7f, 0.7f, TEXT_STATE_NEW, title, TEXT_ALIGN_LEFT);
    textSetFont(TEXT_FONT_HELP);
    sprintf(buf, "%6s", gMsgLevelNames[MSG_STAGE_1][gGameState[0].language]);
    textPrint(sRecordsSlide + 55.0f, 80, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%3s", gBestTimes[first].name);
    textPrint(sRecordsSlide + 170.0f, 80, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%i:%02i", (s16)(gBestTimes[first].score / 60), (s16)(gBestTimes[first].score % 60));
    textPrint(sRecordsSlide + 235.0f, 80, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%6s", gMsgLevelNames[MSG_STAGE_2][gGameState[0].language]);
    textPrint(55.0f - sRecordsSlide, 100, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%3s", gBestTimes[first + 1].name);
    textPrint(170.0f - sRecordsSlide, 100, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%i:%02i", (s16)(gBestTimes[first + 1].score / 60), (s16)(gBestTimes[first + 1].score % 60));
    textPrint(235.0f - sRecordsSlide, 100, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%6s", gMsgLevelNames[MSG_STAGE_3][gGameState[0].language]);
    textPrint(sRecordsSlide + 55.0f, 120, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%3s", gBestTimes[first + 2].name);
    textPrint(sRecordsSlide + 170.0f, 120, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%i:%02i", (s16)(gBestTimes[first + 2].score / 60), (s16)(gBestTimes[first + 2].score % 60));
    textPrint(sRecordsSlide + 235.0f, 120, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%6s", gMsgLevelNames[MSG_STAGE_BOSS][gGameState[0].language]);
    textPrint(55.0f - sRecordsSlide, 140, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%3s", gBestTimes[first + 3].name);
    textPrint(170.0f - sRecordsSlide, 140, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%i:%02i", (s16)(gBestTimes[first + 3].score / 60), (s16)(gBestTimes[first + 3].score % 60));
    textPrint(235.0f - sRecordsSlide, 140, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%6s", gMsgLevelNames[MSG_STAGE_BONUS][gGameState[0].language]);
    textPrint(sRecordsSlide + 55.0f, 160, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%3s", gBestTimes[first + 4].name);
    textPrint(sRecordsSlide + 170.0f, 160, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
    sprintf(buf, "%i:%02i", (s16)(gBestTimes[first + 4].score / 60), (s16)(gBestTimes[first + 4].score % 60));
    textPrint(sRecordsSlide + 235.0f, 160, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
}

/* The records screen, drawn and run every frame: the heading, the two boxes
 * fading in and breathing with sRecordsBoxScale, the two arrows, and the
 * page sRecordsPage -- -1 the high-score table, 0..5 a world's best times.
 * The stick turns the page: the old one drops away, the new one
 * (sRecordsNextPage) bounces in. With sRecordsConfirmReset set the screen
 * asks whether to reset the page shown. Matching (the typed memcpy, the
 * arrows' statement order, the buffer): notes/matching/records.md. */
s32 recordsUpdate(MenuInput *input, State *state) {
    char buf[56];
    s32 i;
    s32 j;

    textSetFont(TEXT_FONT_HELP);
    textPrint(260, gFgSwingAmp[0] / 4.0f + 227.0f, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgSlot[MSG_SLOT_BACK][gGameState[0].language], TEXT_ALIGN_CENTER);
    textSetFont(TEXT_FONT_BIG);
    sRecordsArrows[0].scaleX = 0x400;
    sRecordsArrows[0].scaleY = 0x400;
    sRecordsArrows[1].scaleX = 0x400;
    sRecordsArrows[1].scaleY = 0x400;
    if (sRecordsPage == -1) {
        sLeftArrowAlphaTarget = 0;
    } else {
        sLeftArrowAlphaTarget = 0xFF;
    }
    if (sRecordsPage == 5) {
        sRightArrowAlphaTarget = 0;
    } else {
        sRightArrowAlphaTarget = 0xFF;
    }
    D_801F6CBC = (gFgSwingStage[4] < 2)
        ? (((111.0f - gFgSwingAmp[0]) * 255.0f / 110.0f > 255.0f)
            ? 255.0f
            : (((110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f < 0) ? 0 : (110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f))
        : 255.0f;
    if (sRecordsConfirmReset != 0) {
        sLeftArrowAlphaTarget = 0;
        sRightArrowAlphaTarget = 0;
        D_801F6CBC = 0.0f;
    }
    sRecordsTicks++;
    sRightArrowScale = 1024.0f;
    sLeftArrowScale = 1024.0f;
    sRecordsArrows[1].a -= (sRecordsArrows[1].a - sLeftArrowAlphaTarget) / 6;
    sRecordsArrows[0].a -= (sRecordsArrows[0].a - sRightArrowAlphaTarget) / 6;
    fgSwingArrive(2);
    gFgObjs[0]->pos.x = 0.0f;
    gFgObjs[1]->pos.x = 0.0f;
    gFgObjs[0]->pos.y = -48.0f;
    gFgObjs[1]->pos.y = -48.0f;
    gFgObjs[0]->rot.y = 0.0f;
    gFgObjs[1]->rot.y = 0.0f;
    gFgObjs[0]->rot.x = 0.0f;
    gFgObjs[1]->rot.x = 0.0f;
    gFgObjs[0]->rot.z = sinf(gMenuTimer / 7.0f) * 0.05 + 3.14;
    gFgObjs[1]->rot.z = sinf(gMenuTimer / 7.0f) * 0.05 + 3.14;
    gFgObjs[0]->alpha = (gFgSwingStage[4] < 2)
        ? (((111.0f - gFgSwingAmp[0]) * 255.0f / 110.0f > 255.0f)
            ? 0xFF
            : (((110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f < 0) ? 0 : (110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f))
        : 0xFF;
    gFgObjs[1]->alpha = (gFgSwingStage[4] < 2)
        ? (((111.0f - gFgSwingAmp[0]) * 255.0f / 110.0f > 255.0f)
            ? 0x7F
            : (((110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f < 0) ? 0 : (110.0f - gFgSwingAmp[0]) * 255.0f / 110.0f / 2.0f))
        : 0x7F;
    for (i = 0; i < gFgObjCount; i++) {
        eulerToQuat(&gFgObjs[i]->orient, &gFgObjs[i]->rot.x);
    }
    sRecordsBoxScale += (sRecordsBoxScaleTarget - sRecordsBoxScale) / 3.0f;
    gFgObjs[0]->scale.y = sRecordsBoxScale * 3.5;
    gFgObjs[0]->scale.x = sRecordsBoxScale * 1.6;
    gFgObjs[1]->scale.y = sRecordsBoxScale * 3.5;
    gFgObjs[1]->scale.x = sRecordsBoxScale * 1.6;
    if (gMenuReady != 0 && sRecordsConfirmReset == 0) {
        if (abs(gPads[gPadPort].stickX) > 20) {
            if (gPads[gPadPort].stickX > 0) {
                if (sRecordsPage < 5) {
                    gMenuCursor.x = 210.0f;
                    sRightArrowScale = 600.0f;
                    if (sRecordsStickDelay == 0) {
                        sRecordsNextPage = sRecordsPage + 1;
                        sRecordsBoxScaleTarget = 1.2f;
                        sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
                        sRecordsStickDelay = 40;
                        sRecordsBounces = 0.0f;
                        D_801E6690 = 0;
                        sRecordsSlideSpeed = 53.0f;
                    }
                }
            } else if (sRecordsPage >= 0) {
                gMenuCursor.x = 110.0f;
                sLeftArrowScale = 600.0f;
                if (sRecordsStickDelay == 0) {
                    sRecordsNextPage = sRecordsPage - 1;
                    sRecordsBoxScaleTarget = 1.2f;
                    sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
                    sRecordsStickDelay = 40;
                    sRecordsBounces = 0.0f;
                    D_801E6690 = 0;
                    sRecordsSlideSpeed = 53.0f;
                }
            }
        }
    }
    if (sRecordsBoxScale > 1.14) {
        sRecordsBoxScaleTarget = 1.0f;
    }
    sRecordsSlide += sRecordsSlideSpeed;
    if (sRecordsSlide < 0.0f) {
        sRecordsSlideSpeed = -(sRecordsSlideSpeed * 0.2);
        sRecordsBounces += 1.0f;
    }
    if (sRecordsBounces > 2.0f) {
        sRecordsSlideSpeed = 0.0f;
        sRecordsSlide = 0.0f;
    }
    if (sRecordsLeaving == 0 && sRecordsSlide > 250.0f) {
        sRecordsPage = sRecordsNextPage;
        sRecordsSlideSpeed = -(sRecordsSlideSpeed * 0.4);
    }
    if (sRecordsSlide < 0.0f) {
        sRecordsSlide = 0.0f;
    }
    sRecordsArrows[0].scaleY -= (sRecordsArrows[0].scaleY - sRightArrowScale) / 3.0f;
    sRecordsArrows[0].scaleX = sRecordsArrows[0].scaleY;
    sRecordsSlideSpeed -= 1.0f;
    sRecordsArrows[0].x = gFgSwingAmp[0] + 205.0f;
    sRecordsArrows[1].x = 125.0f - gFgSwingAmp[0];
    sRecordsArrows[1].scaleY -= (sRecordsArrows[1].scaleY - sLeftArrowScale) / 3.0f;
    sRecordsArrows[1].scaleX = sRecordsArrows[1].scaleY;
    if (D_801E6690 < 255) {
        D_801E6690 += (255 - D_801E6690) / 3;
    }
    if (D_801E6690 > 255) {
        D_801E6690 = 255;
    }
    if (sRecordsStickDelay != 0) {
        sRecordsStickDelay--;
    }
    for (i = 0; i < gFgObjCount; i++) {
        eulerToQuat(&gFgObjs[i]->orient, &gFgObjs[i]->rot.x);
    }
    textSetFont(TEXT_FONT_BIG);
    if (sRecordsPage == -1) {
        sHiScoresTitleTarget = 0xFF;
        sBestTimesTitleTarget = 0;
    } else {
        sBestTimesTitleTarget = 0xFF;
        sHiScoresTitleTarget = 0;
    }
    sHiScoresTitleAlpha -= (sHiScoresTitleAlpha - sHiScoresTitleTarget) / 5;
    sBestTimesTitleAlpha -= (sBestTimesTitleAlpha - sBestTimesTitleTarget) / 5;
    textPrint(160, 30.0f - gFgSwingAmp[0] / 4.0f, 0xFF, 0xFF, 0xFF, sHiScoresTitleAlpha, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgMenu[MSG_MENU_HI_SCORES][gGameState[0].language], TEXT_ALIGN_CENTER);
    textPrint(160, 30.0f - gFgSwingAmp[0] / 4.0f, 0xFF, 0xFF, 0xFF, sBestTimesTitleAlpha, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgMenu[MSG_MENU_BEST_TIMES][gGameState[0].language], TEXT_ALIGN_CENTER);
    switch (sRecordsPage) {
    case -1:
        textSetFont(TEXT_FONT_HELP);
        for (j = 0; j < 6; j++) {
            gHiScores[j].name[3] = 0;
            textPrint(120.0f - sRecordsSlide, j * 20 + 80, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, gHiScores[j].name, TEXT_ALIGN_CENTER);
            sprintf(buf, "%lu", gHiScores[j].score);
            textPrint(sRecordsSlide + 200.0f, j * 20 + 80, 0xFF, 0x9B, 0x9B, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, buf, TEXT_ALIGN_CENTER);
        }
        break;
    case 0:
        recordsDrawTimes(gMsgLevelNames[MSG_WORLD_ATLANTIS][gGameState[0].language], 0);
        break;
    case 1:
        recordsDrawTimes(gMsgLevelNames[MSG_WORLD_CARNIVAL][gGameState[0].language], 5);
        break;
    case 2:
        recordsDrawTimes(gMsgLevelNames[MSG_WORLD_PIRATES][gGameState[0].language], 10);
        break;
    case 3:
        recordsDrawTimes(gMsgLevelNames[MSG_WORLD_PREHISTORIC][gGameState[0].language], 15);
        break;
    case 4:
        recordsDrawTimes(gMsgLevelNames[MSG_WORLD_FEAR][gGameState[0].language], 20);
        break;
    case 5:
        recordsDrawTimes(gMsgLevelNames[MSG_WORLD_SPACE][gGameState[0].language], 25);
        break;
    }
    menuNavigate(input, state);
    if (sRecordsConfirmReset != 0) {
        gMenuCursor.x = 560.0f;
        if (input->code == MENU_INPUT_SELECT) {
            switch (sRecordsPage) {
            case -1:
                memcpy(gHiScores, gHiScoresDefault, 6 * sizeof(HiScore));
                break;
            case 0:
                memcpy(&gBestTimes[0], &gBestTimesDefault[0], 5 * sizeof(LevelBest));
                break;
            case 1:
                memcpy(&gBestTimes[5], &gBestTimesDefault[5], 5 * sizeof(LevelBest));
                break;
            case 2:
                memcpy(&gBestTimes[10], &gBestTimesDefault[10], 5 * sizeof(LevelBest));
                break;
            case 3:
                memcpy(&gBestTimes[15], &gBestTimesDefault[15], 5 * sizeof(LevelBest));
                break;
            case 4:
                memcpy(&gBestTimes[20], &gBestTimesDefault[20], 5 * sizeof(LevelBest));
                break;
            case 5:
                memcpy(&gBestTimes[25], &gBestTimesDefault[25], 5 * sizeof(LevelBest));
                break;
            }
            input->code = MENU_INPUT_NONE;
            sRecordsConfirmReset = 0;
        }
        if (input->code == MENU_INPUT_BACK) {
            sRecordsConfirmReset = 0;
            input->code = MENU_INPUT_NONE;
        }
    }
    if (input->code == MENU_INPUT_BACK) {
        if (gMenuFadeDir == MENU_FADE_CLOSE && gMenuFadeDone == 0) {
            return 0;
        }
        menuFadeClose();
        sRecordsBounces = 0.0f;
        D_801E6690 = 0;
        sRecordsSlideSpeed = 53.0f;
        fgSwingLeaveInit(2);
        sRecordsLeaving = 1;
        gMenuNextState = MENU_OPTIONS;
        return 1;
    }
    return 0;
}

/* Converts both strings of every gCreditsList record to the large font's glyph
 * encoding. */
static void creditsEncode(void) {
    s16 i;

    for (i = 0; gCreditsList[i].heading[0] != ' ' || gCreditsList[i].heading[1] != ' ' || gCreditsList[i].heading[2] != ' '; i++) {
        textEncodeLarge(gCreditsList[i].name);
        textEncodeLarge(gCreditsList[i].heading);
    }
}

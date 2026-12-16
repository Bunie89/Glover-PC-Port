/*
 * game.c -- the game's flow: level load and teardown, the screens between
 * levels, level exits and the pause menu.
 *
 * stNewLevel starts a level (initLevelSystems, loadLevel, levelSetup, the
 * HUD) and puts the game in GAME_MODE_LEVEL; levelExitRequest asks for an
 * exit, and levelTransition, once the fade is out, frees the level
 * (freeLevel2) and picks the next mode and level by the exit reason. The
 * screens gameLoop runs between levels are here: eolScn (end of level),
 * eowScn (end of world), errorScn, levelSelect, timeTrial, selLang, and the
 * title menu titleScn; so are the per-frame helpers of a level
 * (levelExitObjUpdate, gameOverUpdate, pauseMenuUpdate, screenFadeUpdate)
 * and the frames of LEVEL_CAVE, LEVEL_INTRO and LEVEL_OUTRO.
 *
 * Records: GameState gGameState, Level gLevels[LEVEL_COUNT], the world
 * table sWorlds, Difficulty gDifficulties, LevelBest gBestTimes.
 *
 * How it was carved and matched: notes/matching/game.md.
 */
#include "common.h"
#include "types.h"
#include "PR/os_system.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "cameo.h"
#include "camera.h"
#include "cheat.h"
#include "collect.h"
#include "collide.h"
#include "crc.h"
#include "debug.h"
#include "draw.h"
#include "input.h"
#include "jalloc.h"
#include "landload.h"
#include "levelcode.h"
#include "libsn.h"
#include "light.h"
#include "lzss.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "messages.h"
#include "nme.h"
#include "nmeai.h"
#include "nmetype.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "puzzle.h"
#include "records.h"
#include "savegame.h"
#include "sched.h"
#include "screen.h"
#include "sequencer.h"
#include "shadow.h"
#include "sound.h"
#include "spike.h"
#include "string.h"
#include "texbank.h"
#include "text.h"
#include "title.h"
#include "water.h"
#include "wind.h"
#include "worldobj.h"

/* This object's .bss, in first-declaration order (the .bss rule). It stands
 * above include/game.h because most of it is static. A variable is static
 * where no other file uses it and the alignment rule for statics
 * (notes/BSS_ALIGNMENT.md) leaves it where it is; the rest are global. */
static TextEntry *sTitleText[14];
static s32 sLevelSelectCount;
static TextEntry *sLevelSelectText[14];
static s32 sTimeTrialChanged;
static s32 sTimeTrialPrompt;
static TextEntry *sTimeTrialText[14][3];
static s32 sTimeTrialLevels[48];
static s32 sTimeTrialCount;
static s32 sTimeTrialFirst;
static s16 sEolHoldTimer;
static s32 sEolAllGaribs;
static s32 sEolPrevBest;
static f32 sEowLetterY[100];
static f32 sEowLetterSpeed[100];
static char sEowLetters[100];
static u8 sEowLetterCount;
static s16 sEowLetterBounces[100];
static Backdrop *sEowBackdrop;
/* UNKNOWN: four bytes nothing references, kept for the address behind them. */
s32 D_801F83DC;
static f32 sOutroSummarySlide;
static Vec3f sMenuCamEye;
static Vec3f sMenuCamLook;
static Vec3f sMenuOrbitEye;
static Vec3f sMenuOrbitLook;
static TextEntry *sGameOverText[2];
static f32 sGameOverSpeed;
static f32 sGameOverY[2];
static s32 sCavePlatsUp;
static SfxSlot sCaveBoltSfx;
static s32 sPauseCheckpoint;
static s32 sPauseCheckpointCount;
static s32 sPauseRepeat;
static Plat *sPauseCheckpointPlat;
static u8 sPauseLineOn[2];
static u8 sPauseLines[4];
static u8 sPauseLineCount;
/* UNKNOWN: three bytes nothing references, kept for the address behind them. */
u8 D_801F8461;
u8 D_801F8462;
u8 D_801F8463;
static u8 sPauseTitleY;
static Bullet *sOutroFireball;
static Vec3f sOutroFireballCentre;
static Backdrop *sOutroBackdrop;
static TextEntry *sIntroCaption;
static Bullet *sIntroFireballs[3];
static s32 sIntroFireballCount;
/* UNKNOWN: 0x740 bytes nothing references (sixteen ScreenSprs' worth). */
u8 D_801F8490[0x740];
ScreenSpr gPadSprites[11];
Slide gEolSlides[7];
static LightNode sEowLight;
/* Used only by the front end's files, never by this one: ownership is by
 * position only, among this file's sprites. */
ScreenSpr gMenuCursor;
ScreenSpr gEolTrophySpr;
ScreenSpr D_801F92F8;
ScreenSpr D_801F9370[3];
static f32 sLevelTime;
static ScreenSpr sEolGaribSpr;
ScreenSpr gEolScoreSpr;

#include "game.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

f32  sqrtf(f32 x);

extern Unk801F1B24 gPclTex[];

static s32   sStarFadeStepUp;
static s32   sStarFadeStepDown;


static void freeLevel2(s32 all);

/* A world's record: the object and texture banks its levels load, its five
 * levels (three stages, the boss, the bonus) and its backdrop bitmap. */
typedef struct World {
    /* 0x00 */ s8 objBank;
    /* 0x01 */ s8 texBank;
    /* 0x02 */ s8 levels[5];         /* levels: [0] the first and [2] the last of the world's own;
                                     * levelTransition picks [exitReason - 16] and [4] as the next level */
    /* 0x07 */ u8 pad07;
    /* 0x08 */ char backdrop[0x10];    /* a bitmap name: eowScn hands it to crcString (0x80122238) */
} World; /* 0x18 */

static World sWorlds[7];

extern Level gLevels[];

/* An 8x8 white RGBA16 tile, the fade actors' texture. */
static u8    sFadeTexels[0x80];




static s32 sErrorTick;
static u8  sErrorHoldOff;



static f32   sMenuCamAngle;

f32  sinf(f32 x);

static Vec3f sMenuOrbitEyeBase;
static Vec3f sMenuOrbitLookBase;
static f32   sMenuOrbitAngle;
static s32   sEolTick;


static s16 sU3dtgPrevFov;
static s16 sU3dtgRepeat;

int  abs(int x);

static s16    sEndingTick;   /* the outro's and the cave's step counter; the summary screen's tick */
static s16    sOutroSummaryHoldOff;
#ifdef GLOVER_PORT
/* Splat's D_80299960 is gNmes[0].ai.pause. */
#define D_80299960 gNmes[0].ai.pause
#else
extern s16    D_80299960;
#endif
static u8     sGameOverHoldOff;

static u8   sTitleCursor;
static u8   sTitleRepeat;
static s32  sTitleCursorShown;
/* levelSelect's state: the cursor, the cursor the list was last built for
 * (999 forces a rebuild), the stick's repeat delay. D_802846F8 is the text
 * buffer debug.c also prints into. */
static s32  sLevelSelectCursor;
static s32  sLevelSelectShown;
static s32  sLevelSelectRepeat;
extern char D_802846F8[];

static void hiScoreInsert(s32 score);



extern HiScore gHiScores[];

extern s32 sprintf(void *buf, void *fmt, ...);






extern LevelBest gBestTimes[];

#ifdef GLOVER_PORT
/* Used by loadLevel before their definitions later in this file. */
s32 levelIsStage(s32 level);
s32 levelDoneAnySlot(s32 level);
#endif

/* The head of this object's .rodata run (notes/STITCH_FREE.md; no stamp in
 * front of it: notes/matching/game.md). */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

void func_8011C7F0(void) {
    freeBackdrops();
}

/* Frees every Backdrop of gBackdrops and empties the list.
 * drainSceneList below is its open-coded twin (notes/matching/game.md). */
void freeBackdrops(void) {
    Backdrop *n;
    Backdrop *next;

    for (n = gBackdrops.sentinel.next; n != &gBackdrops.sentinel; n = next) {
        next = n->next;
        jfree(&n);
    }
    backdropListInit();
}

/* The open-coded twin of freeBackdrops, inlined into freeScn, freeLevel2,
 * u3dtg and outroUpdate; the ROM has no out-of-line copy, so the name
 * is ours. A static helper and not freeBackdrops itself: notes/matching/game.md. */
static __inline void drainSceneList(void) {
    Backdrop *n;
    Backdrop *next;

    for (n = gBackdrops.sentinel.next; n != &gBackdrops.sentinel; n = next) {
        next = n->next;
        jfree(&n);
    }
    backdropListInit();
}

/* Puts the debug camera D_802978E8 back and dumps the heap. `__inline`, not
 * static: out of line here and open-coded in stNewLevel. */
__inline void func_8011C870(void) {
    D_802978E8.unk00 = gVec3Zero;
    D_801EC7EA = 2;
    D_802978E8.unk00.y = -700.0f;
    D_802978E8.unk0C.x = 50.0f;
    D_802978E8.unk0C.y = 50.0f;
    D_802978E8.unk0C.z = 50.0f;
    jallocDump();
}

/* Per-level setup: the player, the ball and the camera, the level's landscape
 * (landLoad), the cave's raised platforms, the idle animations, the
 * platforms' shadows and the effect textures.
 * What the ROM decided: notes/matching/game.md. */
static void levelSetup(s32 level) {
    s32 i;
    Plat *p;

    playerInit(1);
    ballInit();
    camInit();
    debugPrint(sprintf(gDebugBuf, "IMP:level:%d\n", level));
    actorUpdateRadius(&gPlayerActor);
    actorUpdateRadius(&gBall);
    gViewFar = 1000;
    landLoad(level);
    if (level == LEVEL_CAVE) {
        for (i = gSaveSlots[gSaveSlotIndex].hubLevel + 1; i < 8; i++) {
            p = platFind(i);
            p->act.alpha = 0;
            p->act.pos.y = -5000.0f;
            p->flags &= ~PLAT_FLAG_STATIC;
        }
    }
    if (gGameState[0].level != LEVEL_SPACE_BOSS_2) {
        animPlay(&gPlayerActor, 0x2A, 1, 0, 0);
    }
    animPlay(&gBall, 0x2A, 1, 0, 0);
    platShadowsCreate();
    texFind(&gTexRestart, crcString("restart.bmp"), 0);
    for (i = 0; i < 50; i++) {
        texBlur((u8 *)gTexRestart->pixels, gTexRestart->width, gTexRestart->height);
    }
    texFind(&gTexBubble, crcString("bubble.bmp"), 0);
    texFind(&gRibbonTex, crcString("lightning.bmp"), 0);
}

/* Screen teardown: stop the scene's sounds, free every bank's allocations,
 * the effect textures and the screen sprites, then hand the upper region back
 * to the heap.
 * What the ROM decided: notes/matching/game.md. */
static void freeScn(void) {
    s32 i;
    s32 j;
    ScreenSpr *b;
    ScreenSpr *bnext;

    sndStopAll(SND_MASK_SOUNDS | SND_MASK_MUSIC, 1);
    while (sndCountPlaying(SND_MASK_SOUNDS | SND_MASK_MUSIC) != 0) {
    }
    stopDrawing("freescn");
    textQueueClear();
    debrisFree();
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
    for (b = gScreenSprs.sentinel.next; b != &gScreenSprs.sentinel; b = bnext) {
        bnext = b->next;
        jfree(&b);
    }
    screenSprListInit();
    drainSceneList();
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

/* Leaves the level: the fog off, the fade plane opaque, every sound stopped,
 * the level freed. (The chained assignment is the ROM's store order.) */
void levelQuit(void) {
    gFog.r = gFog.g = gFog.b = 0;
    gGameState[0].fade = 300;
    sndStopAll(SND_MASK_SOUNDS, 1);
    while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
    }
    freeLevel2(1);
}

/* What loadLevel resets and loads. */
#ifdef GLOVER_PORT
/* Splat's D_801F0124 is the 31st model name (gNmeModelNames + 0x7C).  The
 * ROM rewrites its 11th byte in RAM; the port keeps a writable copy and
 * points the table entry at it when a level loads. */
static char sPortNmeHubChickenName[] = "hubchicken1.ndo";
#define D_801F0124 sPortNmeHubChickenName
#else
extern char  *D_801F0124;
#endif
static s32    sSecretBankToggle;
extern u8     gIntroCues[];
extern u8     gOutroCues[];
static s32  levelGetWorld(s8 level);
void cueTableSet(void *table);
static void levelSetup(s32 level);

extern ScreenSpr    gHudGaribSpr;
extern ScreenSpr    gHudHealthFull;
extern ScreenSpr    gHudHealthEmpty;
extern ScreenSpr    gHudLivesSpr;
extern ScreenSpr    gHudBossBars[];
extern ScreenSpr    gHudTubeSprs[];
static void initLevelSystemsKeepBackdrops(void);

/* Frees a level: stops the sounds, releases the HUD sprites, every bank's
 * allocations, the enemies, the 120 particles, and empties each of the
 * game's lists in turn; then the subsystem init run (with backdropListInit
 * when `all` is set, which is also when the scene list and the effect
 * textures are freed) and the heap hand-back, as freeScn ends.
 * What the ROM decided: notes/matching/game.md. */
static void freeLevel2(s32 all) {
    s32 i;
    s32 j;
    Action *action;
    Action *actionNext;
    Condition *cond;
    Condition *condNext;
    Puzzle *puzzle;
    Puzzle *puzzleNext;
    Footprint *footprint;
    Footprint *footprintNext;
    AmbSnd *amb;
    AmbSnd *ambNext;
    BlurTrail *blur;
    BlurTrail *blurNext;
    Tip *tip;
    Tip *tipNext;
    BuzzerNode *buzzer;
    BuzzerNode *buzzerNext;
    Seq *cameo;
    Seq *cameoNext;
    ScreenSpr *scr;
    ScreenSpr *scrNext;
    Spike *spike;
    Spike *spikeNext;
    Collect *collect;
    Collect *collectNext;
    Water *water;
    Water *waterNext;
    Garib *garib;
    Garib *garibNext;
    GaribGp *group;
    GaribGp *groupNext;
    Wind *wind;
    Wind *windNext;
    LightNode *light;
    LightNode *lightNext;
    VentNode *vent;
    VentNode *ventNext;
    Actor *actor;
    Actor *actorNext;
    Bullet *bullet;
    Bullet *bulletNext;
    Plat *plat;
    Plat *platNext;
    Spr *spr;
    Spr *sprNext;

    gPlayer.inputLock = 0;
    gShowPadSprites = 0;
    gSfxVolumeNow = 0;
    gMusicVolumeNow = 0;
    sndSetMasterVolume(SND_MASK_MUSIC, 0);
    sndSetMasterVolume(SND_MASK_SOUNDS, 0);
    for (i = 0; i < 2; i++) {
        if (gPlayer.sfx[i].handle != 0) {
            sfxSlotStop(&gPlayer.sfx[i]);
        }
        if (gBallState.sfx[i].handle != 0) {
            sfxSlotStop(&gBallState.sfx[i]);
        }
    }
    stopDrawing("freelevel2");
    gWorldFrozen = 0;
    gViewUpRest.x = 0.0f;
    gViewUpRest.y = 1.0f;
    gViewUpRest.z = 0.0f;
    gViewUp.x = 0.0f;
    gViewUp.y = 1.0f;
    gViewUp.z = 0.0f;
    for (i = 0; i < 4; i++) {
        jfree(&gBallHitMarks[i].stats);
        gBallState.hits = 0;
    }
    debrisFree();
    gViewFovTarget = 0x2D;
    gViewFov = 0x2D;
    jfree(&gCamColSphs);
    gPalAnimTexCount = 0;
    gCamera.shotTimer = 0;
    if (gPlayer.otherGlove != 0) {
        playerRestoreGlove();
    }
    if (gFrameIndex != 0) {
        gScreenSprs.dlNext = gScreenSprDl1;
    } else {
        gScreenSprs.dlNext = gScreenSprDl0;
    }
    powerUpEndAll();
    ambSndStopAll();
    gPlayer.inputLock = 0;
    gGameState[0].cameoActive = 0;
    gScreenTick = 0;
    gModeFrames = 0;
    debugPrint(sprintf(gDebugBuf, "\n\nLevel Cleared\n"));
    memZero(gCamEye.col, sizeof(ActCol));
    textQueueClear();
    screenSprFree(&gHudGaribSpr);
    screenSprFree(&gHudHealthFull);
    screenSprFree(&gHudHealthEmpty);
    screenSprFree(&gHudLivesSpr);
    for (i = 0; i < 5; i++) {
        screenSprFree(&gHudBossBars[i]);
    }
    for (i = 0; i < 4; i++) {
        screenSprFree(&gHudTubeSprs[i]);
    }
    for (i = 0; i < 11; i++) {
        screenSprFree(&gPadSprites[i]);
    }
    screenSprFree(&gTipPicSpr);
    screenSprFree(&gTipPaneSpr);
    screenSprFree(&gTipPromptSpr);
    screenSprFree(&D_801F92F8);
    fgObjsFree();
    for (i = 0; i < 5; i++) {
        for (j = 0; j < gObjBanks[i].count; j++) {
            modelFreeDeform(gObjBanks[i].entries[j].obj->root);
        }
        jfree(&gObjBanks[i].data);
        gObjBanks[i].count = 0;
    }
    if (all != 0) {
        for (i = 0; i < 5; i++) {
            jfree(&gTexBanks[i].data);
        }
    }
    for (i = 0; i < 38; i++) {
        jfree(&gPclTex[i].frames);
    }
    for (i = 0; i < gNmeCount; i++) {
        for (j = 0; j < 30; j++) {
            jfree(&gNmes[i].ai.normal[j]);
            jfree(&gNmes[i].ai.conditional[j]);
            jfree(&gNmes[i].ai.attack[j]);
        }
        if (gNmes[i].sfx[0].handle != 0) {
            sfxSlotStop(&gNmes[i].sfx[0]);
        }
        if (gNmes[i].sfx[1].handle != 0) {
            sfxSlotStop(&gNmes[i].sfx[1]);
        }
        nmeFreeModel(&gNmes[i].actor, gNmes[i].actor.kind);
        actorFree(&gNmes[i].actor);
    }
    for (i = 0; i < 120; i++) {
        actorFreeBlocks(&gPcls[i].act, -1);
    }
    for (puzzle = gPuzzleList.sentinel.next; puzzle != &gPuzzleList.sentinel; puzzle = puzzleNext) {
        action = (Action *)puzzle->actions.sentinel.next;
        puzzleNext = puzzle->next;
        for (; action != (Action *)&puzzle->actions.sentinel; action = actionNext) {
            actionNext = (Action *)action->links.next;
            jfree(&action->cam);
            jfree(&action);
        }
        for (cond = (Condition *)puzzle->conds.sentinel.next; cond != (Condition *)&puzzle->conds.sentinel; cond = condNext) {
            condNext = (Condition *)cond->links.next;
            jfree(&cond->volume);
            jfree(&cond);
        }
        jfree(&puzzle);
    }
    for (footprint = gFootprints.sentinel.prev; footprint != &gFootprints.sentinel; footprint = footprintNext) {
        footprintNext = footprint->prev;
        jfree(&footprint);
    }
    for (amb = gAmbSnds.sentinel.prev; amb != &gAmbSnds.sentinel; amb = ambNext) {
        ambNext = amb->prev;
        if (amb->slot.handle != 0) {
            sfxSlotStop(&amb->slot);
        }
        jfree(&amb);
    }
    for (blur = gBlurList.sentinel.prev; blur != &gBlurList.sentinel; blur = blurNext) {
        blurNext = blur->prev;
        jfree(&blur);
    }
    for (tip = gTipList.sentinel.prev; tip != &gTipList.sentinel; tip = tipNext) {
        tipNext = tip->prev;
        jfree(&tip);
    }
    for (buzzer = gBuzzerList.sentinel.prev; buzzer != &gBuzzerList.sentinel; buzzer = buzzerNext) {
        if (buzzer->sfx.handle != 0) {
            sfxSlotStop(&buzzer->sfx);
        }
        buzzerNext = buzzer->prev;
        jfree(&buzzer);
    }
    for (cameo = gCameos.head.next; cameo != &gCameos.head; cameo = cameoNext) {
        cameoNext = cameo->next;
        for (i = 0; i < cameo->count; i++) {
            jfree(&cameo->insts[i]);
        }
        jfree(&cameo);
    }
    for (scr = gScreenSprs.sentinel.next; scr != &gScreenSprs.sentinel; scr = scrNext) {
        scrNext = scr->next;
        screenSprFree(scr);
        scr->next = NULL;
        jfree(&scr);
    }
    screenSprListInit();
    for (spike = gSpikeList.sentinel.prev; spike != &gSpikeList.sentinel; spike = spikeNext) {
        spikeNext = spike->prev;
        jfree(&spike);
    }
    for (collect = gCollectList.sentinel.prev; collect != &gCollectList.sentinel; collect = collectNext) {
        collectNext = collect->prev;
        jfree(&collect);
    }
    for (water = gWaters.sentinel.prev; water != &gWaters.sentinel; water = waterNext) {
        waterNext = water->prev;
        jfree(&water);
    }
    gWaters.count = 0;
    for (group = gGaribGpList.sentinel.next; group != &gGaribGpList.sentinel; group = groupNext) {
        garib = group->list.sentinel.next;
        groupNext = group->next;
        for (; garib != &group->list.sentinel; garib = garibNext) {
            garibNext = garib->next;
            jfree(&garib);
        }
        jfree(&group);
    }
    for (wind = gWindList.sentinel.prev; wind != &gWindList.sentinel; wind = windNext) {
        windNext = wind->prev;
        jfree(&wind);
    }
    for (light = gLights.list.sentinel.next; light != &gLights.list.sentinel; light = lightNext) {
        lightNext = light->next;
        jfree(&light);
    }
    if (all != 0) {
        drainSceneList();
    }
    for (vent = gVentList.sentinel.prev; vent != &gVentList.sentinel; vent = ventNext) {
        if (vent->sfx.handle != 0) {
            sfxSlotStop(&vent->sfx);
        }
        ventNext = vent->prev;
        jfree(&vent);
    }
    actorFree(&gCamEye);
    actorFree(&gCamera.lookAt);
    actorFree(&gPlayerActor);
    actorFree(&gBall);
    actorFree(&gPlayer.unk030);
    actorFree(&gPlayer.probe);
    for (actor = gActors.sentinel.next; actor != &gActors.sentinel; actor = actorNext) {
        actorNext = actor->next;
        nmeFreeModel(actor, actor->kind);
        actorFree(actor);
    }
    for (bullet = gBullets.sentinel.prev; bullet != &gBullets.sentinel; bullet = bulletNext) {
        bulletNext = bullet->prev;
        bulletFree(bullet);
    }
    for (plat = gPlatList.sentinel.next; plat != &gPlatList.sentinel; plat = platNext) {
        platNext = plat->next;
        platDestroy(plat, 0);
    }
    for (spr = gSprs.sentinel.next; spr != &gSprs.sentinel; spr = sprNext) {
        sprNext = spr->next;
        jfree(&spr);
    }
    sprListInit();
    jallocDump();
    textLoadFonts();
    gGameState[0].exitFlags &= ~EXIT_FLAG_PENDING;
    lightsInit();
    footprintListInit();
    gNmeCount = 0;
    if (all != 0) {
        initLevelSystems();
    } else {
        initLevelSystemsKeepBackdrops();
    }
#ifdef GLOVER_PORT
    portHeapInit();
#else
    jallocInit(&gHeap, 0x80400000 - (s32)&gHeap);
#endif
    objBankLoad(OBJ_BANK_SYSTEM);
    camInit();
}



/* Loads a level: resets the per-level state, picks the texture and object
 * banks (the world's, from sWorlds, and the level's own, Level.objBank),
 * loads the HUD and effect bitmaps -- with the eleven controller-diagram
 * sprites when gDemoMode is 2 -- builds the scene (loadCommonModels,
 * levelSetup), starts the level's music and sets the squared draw
 * distance.
 * What the ROM decided: notes/matching/game.md. */
void loadLevel(s32 level) {
    gWorldFrozen = 0;
    stopDrawing("loadlevel");
    gStatMtxBuilt = 0;
    sEndingTick = 0;
    gPlayerStats[PSTAT_GARIBS] = 0;
    gGblBtPalWord = 0;
    gGblBtTexWord = 0;
    gGameState[0].level = level;
    gCheatsOn &= ~(CHEAT_BIT(CHEAT_ENEMY_BALL) | CHEAT_BIT(CHEAT_LOW_GRAVITY) | CHEAT_BIT(CHEAT_BIG_BALL) |
                   CHEAT_BIT(CHEAT_FISH_EYE) | CHEAT_BIT(CHEAT_FROGGY));
#ifdef GLOVER_PORT
    gNmeModelNames[31] = (u8 *)D_801F0124;
#endif
    D_801F0124[10] = nmeHubChickIndex() + '1';
    gFrameInterval = 3;
    gSfxVolumeNow = 0;
    gMusicVolumeNow = 0;
    gCamZoom = 1;
    sndSetMasterVolume(SND_MASK_MUSIC, 0);
    sndSetMasterVolume(SND_MASK_SOUNDS, 0);
    debugPrint(sprintf(gDebugBuf, "Loading Level: %s\n-----------------------------------------------\n", gLevels[level].name));
    gNmeCount = 0;
    nmeClearTypeCounts();
    texBankLoad(TEX_BANK_GENERIC);
    gShowPadSprites = 0;
    if (gDemoMode == 2) {
        gShowPadSprites = 1;
        texBankLoad(TEX_BANK_RCDEMO);
        screenObjInit(&gPadSprites[0], "padnobut1.bmp", 0x2E, 0xB6, 0, 1);
        screenObjInit(&gPadSprites[1], "padnobut2.bmp", 0x5E, 0xB6, 0, 1);
        screenObjInit(&gPadSprites[2], "a_button.bmp", 0x5C, 0xAB, 0, 1);
        screenObjInit(&gPadSprites[3], "b_button.bmp", 0x55, 0xA4, 0, 1);
        screenObjInit(&gPadSprites[4], "z_button.bmp", 0x46, 0xC8, 0, 1);
        screenObjInit(&gPadSprites[5], "cu_button.bmp", 0x63, 0x98, 0, 1);
        screenObjInit(&gPadSprites[6], "cd_button.bmp", 0x63, 0xA4, 0, 1);
        screenObjInit(&gPadSprites[7], "cl_button.bmp", 0x5D, 0x9E, 0, 1);
        screenObjInit(&gPadSprites[8], "cr_button.bmp", 0x69, 0x9E, 0, 1);
        screenObjInit(&gPadSprites[9], "stick.bmp", 0xA0, 0x96, 0, 1);
        screenObjInit(&gPadSprites[10], "r_button.bmp", 0x67, 0x8E, 0, 1);
    }
    texFind(&gTexShadow, crcString("newshadow.bmp"), 1);
    texFind(&gTexAiRipple, crcString("ai_ripple.bmp"), 1);
    texFind(&gTexBlastRing, crcString("blastring.bmp"), 1);
    texFind(&gTexAiWake, crcString("ai_wake.bmp"), 1);
    texFind(&gTipSprites[0], crcString("mrtip.bmp"), 1);
    texFind(&gTipSprites[1], crcString("mrtip2.bmp"), 1);
    texFind(&gTexGlovePrint, crcString("gloveprnt.bmp"), 1);
    screenObjInit(&gTipPicSpr, "mrtip.bmp", 0, 0, 0, 1);
    screenObjInit(&gTipPaneSpr, "tippane.bmp", 0, 0, 0, 1);
    gGameState[0].world = levelGetWorld(gGameState[0].level);
    if (gGameState[0].level < LEVEL_INTRO) {
        if (gGameState[0].level == LEVEL_WAYROOM) {
            texBankLoad(sWorlds[0].texBank);
        } else if (gGameState[0].level == LEVEL_PRESENT) {
            texBankLoad(TEX_BANK_PRESENT);
        } else {
            texBankLoad(sWorlds[gGameState[0].world].texBank);
        }
        objBankLoad(sWorlds[gGameState[0].world].objBank);
    } else {
        if (gGameState[0].level == LEVEL_INTRO) {
            cueTableSet(gIntroCues);
        }
        if (gGameState[0].level == LEVEL_OUTRO) {
            cueTableSet(gOutroCues);
        }
        texBankLoad(TEX_BANK_CAMEO);
    }
    if (gGameState[0].level == LEVEL_CARNIVAL_BONUS) {
        if (gCheatsOn & CHEAT_BIT(CHEAT_SECRET_CHEAT)) {
            sSecretBankToggle = 1 - sSecretBankToggle;
            texBankLoad(sSecretBankToggle + 0x10);
        } else {
            texBankLoad(TEX_BANK_CKBONUS);
        }
    }
    if (level != LEVEL_FLYTHRU) {
        objBankLoad(OBJ_BANK_GENERIC);
    } else {
        texBankLoad(TEX_BANK_FLYTHRU);
        objBankLoad(OBJ_BANK_FLYTHRU);
    }
    objBankLoad(gLevels[gGameState[0].level].objBank);
    loadCommonModels();
    levelSetup(level);
    gGfxFrameCount = 0;
    if (gGameState[0].level == LEVEL_WAYROOM) {
        musicPlay(gLevels[sWorlds[gGameState[0].world].levels[0]].song);
    } else if (gDemoMode != 2 || gGameState[0].level == LEVEL_SPBTWEEN) {
        if (gGameState[0].mode == GAME_MODE_TIME_TRIAL) {
            musicPlay(0x19);
        } else {
            musicPlay(gLevels[level].song);
        }
    }
    switch (level) {
    case LEVEL_HUB_1: case LEVEL_HUB_2: case LEVEL_HUB_3: case LEVEL_HUB_4:
    case LEVEL_HUB_5: case LEVEL_HUB_6: case LEVEL_HUB_7: case LEVEL_HUB_8:
    case LEVEL_CAVE:
    case LEVEL_ATLANTIS_BOSS: case LEVEL_ATLANTIS_BONUS:
    case LEVEL_CARNIVAL_BOSS: case LEVEL_CARNIVAL_BONUS:
    case LEVEL_PIRATES_BOSS: case LEVEL_PIRATES_BONUS:
    case LEVEL_PREHIST_BOSS: case LEVEL_PREHIST_BONUS:
    case LEVEL_FEAR_BOSS: case LEVEL_FEAR_BONUS:
    case LEVEL_SPACE_BOSS_1:
    case LEVEL_SPACE_BOSS_2: case LEVEL_SPACE_BONUS: case LEVEL_WAYROOM: case LEVEL_PRESENT:
    case LEVEL_FLYTHRU: case LEVEL_FLYTHRU2:
        gViewFarSq = gViewFar * gViewFar;
        break;
    default:
        gViewFarSq = 40000.0f;
        break;
    }
    gPads[gPadPort].sincePressed[PAD_Z] = 99999;
}

/* The title screen's menu (nothing calls it in this ROM): continue, a new
 * game, or the level select.
 * What the ROM decided: notes/matching/game.md. */
void titleScn(void) {
    s32 i;
    s32 line = 1;
    s32 spacing = 25;

    gGameState[0].mode = GAME_MODE_MENU;
    if (gScreenTick == 0) {
        textSetFont(TEXT_FONT_BIG);
        gGameState[0].exitFlags = 0;
        gModeTicks = 0;
        gModeFrames = 0;
        sTitleCursor = 0;
        sTitleRepeat = 0;
        initLevelSystems();
        gCamera.follow = &gVec3Zero;
        loadLevel(LEVEL_HUB_8);
        gFog.enable = 0;
        screenFadeIn();
        for (i = 13; i >= 0; i--) {
            sTitleText[i] = NULL;
        }
        sTitleText[13] = textPrint(0xA0, line * spacing, 0xFF, 0xFF, 0xFF, 0xFF,
                                       0.8f, 0.8f, 0, gBuildTag, TEXT_ALIGN_CENTER);
        sTitleCursorShown = 999;
    }
    if (gModeFrames >= 26) {
        startDrawing("titlescn");
    }
    menuCameraUpdate();
    pauseMenuUpdate();
    if (sTitleCursorShown != sTitleCursor) {
        sTitleCursorShown = sTitleCursor;
        for (i = 0; i < 11; i++) {
            textQueueRemove(sTitleText[i]);
        }
        sTitleText[0] = textPrint(0xA0, 0x8C, 0xFF, 0xFF, 0xFF,
                                      (sTitleCursor == 0) ? 0xFF : 100,
                                      1.0f, 1.0f, 0, gMsgMenu[MSG_MENU_START][gGameState[0].language], TEXT_ALIGN_CENTER);
        sTitleText[1] = textPrint(0xA0, 0xAA, 0xFF, 0xFF, 0xFF,
                                      (sTitleCursor != 1) ? 150 : 0xFF,
                                      1.0f, 1.0f, 0, gMsgMenu[MSG_MENU_PRACTICE][gGameState[0].language], TEXT_ALIGN_CENTER);
        sTitleText[2] = textPrint(0xA0, 0xC8, 0xFF, 0xFF, 0xFF,
                                      (sTitleCursor == 2) ? 0xFF : 150,
                                      1.0f, 1.0f, 0, gMsgMenu[MSG_MENU_OPTIONS][gGameState[0].language], TEXT_ALIGN_CENTER);
    }
    gScreenTick = gScreenTick + 1;
    if (sTitleRepeat == 0) {
        if (padABStartPressed(gPadPort) != 0) {
            screenFadeOut();
            sTitleRepeat = 200;
        }
    }
    if (gPads[gPadPort].stickY >= 51) {
        if (sTitleRepeat == 0) {
            if (sTitleCursor != 0) {
                sTitleCursor = sTitleCursor - 1;
                sTitleRepeat = 10;
            }
        }
    } else if (gPads[gPadPort].stickY < -50) {
        if (sTitleRepeat == 0) {
            if (sTitleCursor < 2) {
                sTitleCursor = sTitleCursor + 1;
                sTitleRepeat = 10;
            }
        }
    } else {
        sTitleRepeat = 0;
    }
    if (sTitleRepeat != 0) {
        sTitleRepeat = sTitleRepeat - 1;
    }
    if (screenFadeIsOut() != 0) {
        sTitleRepeat = 0;
        gScreenTick = 0;
        for (i = 0; i < 14; i++) {
            textQueueRemove(sTitleText[i]);
        }
        switch (sTitleCursor) {
        case 0:
            freeBackdrops();
            gModeTicks = 0;
            gModeFrames = 0;
            gFog.r = gFog.g = gFog.b = 0;
            gGameState[0].fade = 300;
            sndStopAll(SND_MASK_SOUNDS, 1);
            while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
            }
            freeLevel2(1);
            gameInitFromSlot();
            stopDrawing("titlescn");
            stNewLevel(gGameState[0].level);
            break;
        case 1:
            freeBackdrops();
            gModeTicks = 0;
            gModeFrames = 0;
            gFog.r = gFog.g = gFog.b = 0;
            gGameState[0].fade = 300;
            sndStopAll(SND_MASK_SOUNDS, 1);
            while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
            }
            freeLevel2(1);
            gameInitNew();
            stopDrawing("titlescn");
            stNewLevel(LEVEL_INTRO);
            break;
        case 2:
            gGameState[0].mode = GAME_MODE_LEVEL_SELECT;
            break;
        }
    }
}

/* The level-select screen (the debug sibling of titleScn's menu, built the
 * same way): the slot is the scratch slot 6; the first frame puts up the
 * banner; the seven entries around the cursor are drawn, the selected one
 * pulsing; the stick moves the cursor with a repeat delay, button 2 plays the
 * level's song, and a press starts the level.
 * Every spelling here is pinned by measurement (`alpha` is a hoisted
 * local): notes/matching/game.md. */
void levelSelect(void) {
    s32 i;
    s32 line = 1;
    s32 spacing = 17;
    u8 col;
    s32 alpha;

    gSaveSlotIndex = 6;
    memZero(&gSaveSlots[6], sizeof(SaveSlot));
    gSaveSlots[gSaveSlotIndex].difficulty = DIFFICULTY_NORMAL;
    if (gScreenTick == 0) {
        stopDrawing("levelselect");
        screenFadeIn();
        for (i = 13; i >= 0; i--) {
            sLevelSelectText[i] = NULL;
        }
        sLevelSelectText[11] = textPrint(0xA0, (line << 1) * spacing, 0xFF, 0xFF, 0xFF, 0xFF,
                                       1.0f, 1.0f, 0, "SELECT LEVEL", TEXT_ALIGN_CENTER);
        startDrawing("levelseect");                    /* sic: the ROM's own string */
        sLevelSelectShown = 999;
        sLevelSelectCount = 42;
    }
    line = 0;
    menuCameraUpdate();
    gScreenTick = gScreenTick + 1;
    if (sLevelSelectShown != sLevelSelectCursor) {
        for (i = 0; i < 11; i++) {
            textQueueRemove(sLevelSelectText[i]);
        }
    }
    textSetFont(TEXT_FONT_HELP);
    for (i = sLevelSelectCursor - 3; i <= sLevelSelectCursor + 3; i++) {
        line++;
        if (i >= 0 && i < sLevelSelectCount) {
            col = (i & 1) ? 0 : 0xFF;
            sprintf(D_802846F8, "%s", gLevels[i].name);
            if (i == sLevelSelectCursor) {
                sLevelSelectText[line - 1] = textPrint(0xA0, (s16)(line * spacing + 0x37), 0xFF, 0xFF, col,
                                                     (u8)(gScreenTick * 40), 1.4f, 1.4f, TEXT_STATE_NEW, D_802846F8, TEXT_ALIGN_CENTER);
            } else if (sLevelSelectShown != sLevelSelectCursor) {
                alpha = 0xFF;                           /* hoisted into $fp: notes/matching/game.md */
                sLevelSelectText[line - 1] = textPrint(0xA0, (s16)(line * spacing + 0x37), 0xFF, 0xFF, col,
                                                     alpha, 1.0f, 1.0f, 0, D_802846F8, TEXT_ALIGN_CENTER);
            }
        }
    }
    textSetFont(TEXT_FONT_BIG);
    sLevelSelectShown = sLevelSelectCursor;
    if (sLevelSelectRepeat != 0) {
        sLevelSelectRepeat--;
    } else {
        if (gPads[gPadPort].stickY >= 51) {
            sLevelSelectCursor--;
            sLevelSelectRepeat = 1;
        }
        if (gPads[gPadPort].stickY < -50) {
            sLevelSelectRepeat = 1;
            sLevelSelectCursor++;
        }
    }
    sndSetMasterVolume(SND_MASK_MUSIC, 20000);
    if (gPads[gPadPort].pressed[PAD_Z] != 0) {
        musicPlay(gLevels[sLevelSelectCursor].song);
    }
    menuFadeUpdate();
    sLevelSelectCursor = sLevelSelectCount - 1 > (sLevelSelectCursor > 0 ? sLevelSelectCursor : 0)
                     ? (sLevelSelectCursor > 0 ? sLevelSelectCursor : 0)
                     : sLevelSelectCount - 1;
    if (sLevelSelectRepeat == 0) {
        if (padABStartPressed(gPadPort) != 0) {
            screenFadeOut();
            sLevelSelectRepeat = 200;
        }
    }
    if (screenFadeIsOut() != 0) {
        sLevelSelectRepeat = 0;
        gCamera.shotTimer = 0;
        freeBackdrops();
        gModeTicks = 0;
        gModeFrames = 0;
        gFog.r = gFog.g = gFog.b = 0;
        gGameState[0].fade = 300;
        sndStopAll(SND_MASK_SOUNDS, 1);
        while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
        }
        freeLevel2(1);
        gameInitNew();
        stopDrawing("levelselec");                    /* sic */
        gSavedBallLevel = -1;
        stNewLevel(sLevelSelectCursor);
    }
}


/* The time-trial screen's messages: gMsgWorldShort holds the world names, three
 * languages each. */
static s32   sTimeTrialCursor;
static s32   sTimeTrialShown;
static s32   sTimeTrialRepeat;
static void freeLevel2(s32 all);

/* The time-trial screen: the levels with a best time, seven lines at a time
 * around the cursor ("world n", the time as m:ss, the initials), the
 * selected line pulsing; button 2 asks to reset the selected time to its
 * default (gBestTimesDefault) and asks again; button 0 plays the level; button 1
 * backs out. Built like levelSelect above it.
 * What the ROM decided: notes/matching/game.md. */
void timeTrial(void) {
    char buf[32];
    s32 i;
    s32 j;
    s32 line = 1;
    s32 spacing = 18;
    u8 col;
    u8 fade;

    gSaveSlotIndex = 6;
    memZero(&gSaveSlots[6], sizeof(SaveSlot));
    gSaveSlots[gSaveSlotIndex].difficulty = DIFFICULTY_TIME_TRIAL;
    pauseMenuUpdate();
    gGameState[0].exitFlags = 0;
    if (gScreenTick == 0) {
        stopDrawing("timetrial");
        sTimeTrialChanged = 0;
        sTimeTrialPrompt = 0;
        screenFadeIn();
        for (i = 0; i < 14; i++) {
            for (j = 2; j >= 0; j--) {
                sTimeTrialText[i][j] = NULL;
            }
        }
        sTimeTrialText[11][0] = textPrint(0xA0, (line << 1) * spacing, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, 0,
                                          gMsgDifficulty[MSG_DIFF_TIME_TRIAL][gGameState[0].language], TEXT_ALIGN_CENTER);
        sTimeTrialRepeat = 0;
        sTimeTrialShown = 999;
        sTimeTrialCount = 0;
        for (j = 0; j < 48; j++) {
            if (levelIsStage(j) != 0 && levelDoneAnySlot(j) != 0) {
                if (sTimeTrialCount == 0) {
                    sTimeTrialFirst = j;
                }
                sTimeTrialLevels[sTimeTrialCount++] = j;
            }
        }
        textSetFont(TEXT_FONT_HELP);
        sTimeTrialText[12][0] = textPrint((s16)(0x104 - textWidth(gMsgSlot[MSG_SLOT_BACK][gGameState[0].language], 1.0f, 1.0f) / 2),
                                          0xCA, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, 0,
                                          gMsgSlot[MSG_SLOT_BACK][gGameState[0].language], TEXT_ALIGN_LEFT);
        if (sTimeTrialCount != 0) {
            sTimeTrialText[13][0] = textPrint(0x28, 0xCA, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, 0,
                                              gMsgSlot[MSG_SLOT_RESET][gGameState[0].language], TEXT_ALIGN_LEFT);
        }
        textSetFont(TEXT_FONT_BIG);
        startDrawing("timetrial");
    }
    menuCameraUpdate();
    gScreenTick++;
    if (sTimeTrialShown != sTimeTrialCursor) {
        for (i = 0; i < 11; i++) {
            for (j = 0; j < 3; j++) {
                textQueueRemove(sTimeTrialText[i][j]);
            }
        }
    }
    textSetFont(TEXT_FONT_HELP);
    line = 0;
    for (i = (sTimeTrialCursor - 3 > sTimeTrialCount - 7) ? sTimeTrialCount - 7 : sTimeTrialCursor - 3; i < sTimeTrialCount && line < 7; i++) {
        if (i >= 0 && i < 48) {
            line++;
            col = (line & 1) ? 0 : 0xFF;
            sprintf(D_802846F8, "%s %d", gMsgWorldShort[(sTimeTrialLevels[i] - 10) / 5][gGameState[0].language],
                    (sTimeTrialLevels[i] - 10) % 5 + 1);
            sprintf(buf, "%d:%02d", (s16)(gBestTimes[gLevels[sTimeTrialLevels[i]].progressIndex].score / 60),
                    (s16)(gBestTimes[gLevels[sTimeTrialLevels[i]].progressIndex].score % 60));
            if (i == sTimeTrialCursor) {
                if (sTimeTrialPrompt != 0) {
                    sTimeTrialText[line - 1][0] = textPrint(0x28, (s16)(line * spacing + 0x2A), 0xFF, 0xFF, 0xFF,
                                                            (u8)(gScreenTick * 40), 1.0f, 1.3f, TEXT_STATE_NEW,
                                                            gMsgSlot[MSG_SLOT_RESET][gGameState[0].language], TEXT_ALIGN_LEFT);
                    sTimeTrialText[line - 1][1] = textPrint(0xAA, (s16)(line * spacing + 0x2A), 0xFF, 0xFF, 0xFF,
                                                            (u8)(gScreenTick * 40), 1.0f, 1.3f, TEXT_STATE_NEW,
                                                            gMsgSlot[MSG_SLOT_BACK][gGameState[0].language], TEXT_ALIGN_LEFT);
                } else {
                    sTimeTrialText[line - 1][0] = textPrint(0x28, (s16)(line * spacing + 0x2A), 0xFF, 0xFF, col,
                                                            (u8)(gScreenTick * 40), 1.0f, 1.3f, TEXT_STATE_NEW, D_802846F8, TEXT_ALIGN_LEFT);
                    sTimeTrialText[line - 1][1] = textPrint(0xAA, (s16)(line * spacing + 0x2A), 0xFF, 0xFF, col,
                                                            (u8)(gScreenTick * 40), 1.0f, 1.3f, TEXT_STATE_NEW, buf, TEXT_ALIGN_LEFT);
                    sTimeTrialText[line - 1][2] = textPrint(0xFA, (s16)(line * spacing + 0x2A), 0xFF, 0xFF, col,
                                                            (u8)(gScreenTick * 40), 1.0f, 1.3f, TEXT_STATE_NEW,
                                                            gBestTimes[gLevels[sTimeTrialLevels[i]].progressIndex].name, TEXT_ALIGN_LEFT);
                }
            } else if (sTimeTrialShown != sTimeTrialCursor) {
                sTimeTrialText[line - 1][0] = textPrint(0x28, (s16)(line * spacing + 0x2D), 0xFF, 0xFF, col, 0xFF,
                                                        1.0f, 1.0f, 0, D_802846F8, TEXT_ALIGN_LEFT);
                sTimeTrialText[line - 1][1] = textPrint(0xAA, (s16)(line * spacing + 0x2D), 0xFF, 0xFF, col, 0xFF,
                                                        1.0f, 1.0f, 0, buf, TEXT_ALIGN_LEFT);
                sTimeTrialText[line - 1][2] = textPrint(0xFA, (s16)(line * spacing + 0x2D), 0xFF, 0xFF, col, 0xFF,
                                                        1.0f, 1.0f, 0,
                                                        gBestTimes[gLevels[sTimeTrialLevels[i]].progressIndex].name, TEXT_ALIGN_LEFT);
            }
        }
    }
    textSetFont(TEXT_FONT_BIG);
    if (sTimeTrialCount == 0) {
        switch (gGameState[0].language) {
        case LANG_ENGLISH:
            fade = sineWave(5.0f, gScreenTick, 0) * 95.0f + 160.0f;
            textPrint(0xA0, 100, 0xFF, 0xFF, 0xFF, fade, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgMenu[MSG_MENU_NO_LEVELS][gGameState[0].language], TEXT_ALIGN_CENTER);
            break;
        case LANG_FRENCH:
            fade = sineWave(5.0f, gScreenTick, 0) * 95.0f + 160.0f;
            textPrint(0xA0, 100, 0xFF, 0xFF, 0xFF, fade, 0.8f, 0.8f, TEXT_STATE_NEW, gMsgMenu[MSG_MENU_NO_LEVELS][gGameState[0].language], TEXT_ALIGN_CENTER);
            break;
        case LANG_GERMAN:
            fade = sineWave(5.0f, gScreenTick, 0) * 95.0f + 160.0f;
            textPrint(0xA0, 100, 0xFF, 0xFF, 0xFF, fade, 0.8f, 0.8f, TEXT_STATE_NEW, gMsgMenu[MSG_MENU_NO_LEVELS][gGameState[0].language], TEXT_ALIGN_CENTER);
            break;
        }
    }
    sTimeTrialShown = sTimeTrialCursor;
    if (sTimeTrialRepeat != 0) {
        sTimeTrialRepeat--;
    } else if (sTimeTrialPrompt == 0) {
        if (gPads[gPadPort].stickY >= 51) {
            if (sTimeTrialCursor > 0) {
                sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
                sTimeTrialCursor--;
            }
            sTimeTrialRepeat = 3;
        }
        if (gPads[gPadPort].stickY < -50) {
            if (sTimeTrialCursor < sTimeTrialCount - 1) {
                sfxPlay(SFX_MENU_MOVE, 100, 0x80, 0x80);
                sTimeTrialCursor++;
            }
            sTimeTrialRepeat = 3;
        }
    }
    menuFadeUpdate();
    sTimeTrialCursor = sTimeTrialCount - 1 > (sTimeTrialCursor > 0 ? sTimeTrialCursor : 0)
                     ? (sTimeTrialCursor > 0 ? sTimeTrialCursor : 0)
                     : sTimeTrialCount - 1;
    if (sTimeTrialRepeat == 0) {
        if (gPads[gPadPort].pressed[PAD_Z] != 0 && sTimeTrialCount != 0) {
            if (sTimeTrialPrompt == 0) {
                sfxPlay(SFX_MENU_SELECT, 100, 0x80, 0x80);
                sTimeTrialPrompt = 1;
            } else {
                sfxPlay(SFX_MENU_SELECT, 100, 0x80, 0x80);
                gBestTimes[gLevels[sTimeTrialLevels[sTimeTrialCursor]].progressIndex] =
                    ((LevelBest *)gBestTimesDefault)[gLevels[sTimeTrialLevels[sTimeTrialCursor]].progressIndex];
                sTimeTrialChanged = 1;
                sTimeTrialPrompt = 0;
            }
        }
        if (gPads[gPadPort].pressed[PAD_A] != 0 && sTimeTrialCount != 0) {
            sfxPlay(SFX_MENU_SELECT, 100, 0x80, 0x80);
            gWorldFrozen = 1;
            screenFadeOut();
            sTimeTrialRepeat = 200;
        } else if (gPads[gPadPort].pressed[PAD_B] != 0 ||
                   (gPads[gPadPort].pressed[PAD_A] != 0 && sTimeTrialCount == 0)) {
            sfxPlay(SFX_MENU_BACK, 100, 0x80, 0x80);
            if (sTimeTrialPrompt != 0) {
                sTimeTrialPrompt = 0;
            } else {
                gWorldFrozen = 1;
                screenFadeOut();
                sTimeTrialRepeat = -200;
            }
        }
    }
    if (screenFadeIsOut() != 0) {
        stopDrawing("timetrial");
        gCamera.shotTimer = 0;
        freeBackdrops();
        gScreenTick = 0;
        gModeTicks = 0;
        gModeFrames = 0;
        gFog.r = gFog.g = gFog.b = 0;
        gGameState[0].fade = 300;
        sndStopAll(SND_MASK_SOUNDS, 1);
        while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
        }
        freeLevel2(1);
        if (sTimeTrialChanged != 0) {
            saveStoreTimes();
            saveStoreChecksums();
        }
        if (sTimeTrialRepeat > 0) {
            gameInitNew();
            stopDrawing("timetrial");
            gGameState[0].mode = GAME_MODE_LEVEL;
            gSavedBallLevel = -1;
            stNewLevel(sTimeTrialLevels[sTimeTrialCursor]);
        } else {
            gGameState[0].mode = GAME_MODE_MENU;
            gMenuState = MENU_TITLE;
            gMenuStep = 0;
        }
    }
}

/* Starts a fresh run: the save slot's run state and the player's counters
 * reset, the lives by the slot's difficulty.
 * What the ROM decided: notes/matching/game.md. */
void gameInitNew(void) {
    s32 i;
    s8 *p;

    gSavedBallLevel = -1;
    gGaribTotal = 0;
    gSavedBallPos.x = gSavedBallPos.y = gSavedBallPos.z = 0.0f;
    gSaveSlots[gSaveSlotIndex].sfxVolume = gSfxVolume;
    gSaveSlots[gSaveSlotIndex].musicVolume = gMusicVolume;
    for (i = 6, p = &gGameState[0].worldDone[6]; i >= 0; i--) {
        *p-- = 0;
    }
    gSaveSlots[gSaveSlotIndex].levelsDone = gSaveSlots[gSaveSlotIndex].hubLevelEarned = 0;
    gSaveSlots[gSaveSlotIndex].hubLevel = 0;
    gGameState[0].prevWorld = WORLD_HUB;
    gGameState[0].world = WORLD_HUB;
    gGameState[0].exitFlags = 0;
    gPlayer.idleFrames = 0;
    memZero(gPlayerStats, 100);
    gSaveSlots[gSaveSlotIndex].lives = gPlayerStats[PSTAT_LIVES] =
        gDifficulties[gSaveSlots[gSaveSlotIndex].difficulty].lives;
    gPlayerStats[PSTAT_HEALTH] = 3;
    gPlayerStats[PSTAT_POTION] = POWERUP_NONE;
    gCamera.follow = &gPlayerActor.pos;
    gCamera.wantDist = 180.0f;
}

/* Reloads a run from the save slot: the worlds done, the hub level, the
 * lives, the score and the initials.
 * What the ROM decided: notes/matching/game.md. */
void gameInitFromSlot(void) {
    s32 i;

    gGaribTotal = 0;
    gSfxVolume = gSaveSlots[gSaveSlotIndex].sfxVolume;
    gMusicVolume = gSaveSlots[gSaveSlotIndex].musicVolume;
    for (i = 1; i < 7; i++) {
        if ((gSaveSlots[gSaveSlotIndex].levelsDone >> ((i - 1) * 5 + 3)) & 1) {
            gGameState[0].worldDone[i] = 1;
        } else {
            gGameState[0].worldDone[i] = 0;
        }
    }
    gGameState[0].prevWorld = WORLD_HUB;
    gGameState[0].world = WORLD_HUB;
    gGameState[0].level = gSaveSlots[gSaveSlotIndex].hubLevel;
    gGameState[0].exitFlags = 0;
    gSavedBallLevel = -1;
    gPlayer.idleFrames = 0;
    memZero(gPlayerStats, 100);
    gPlayerStats[PSTAT_LIVES] = (gSaveSlots[gSaveSlotIndex].lives < 3)
                        ? 3
                        : gSaveSlots[gSaveSlotIndex].lives;
    gPlayerStats[PSTAT_HEALTH] = 3;
    gPlayerStats[PSTAT_POTION] = POWERUP_NONE;
    gPlayerStats[PSTAT_SCORE] = gSaveSlots[gSaveSlotIndex].score;
    gCamera.follow = &gPlayerActor.pos;
    gCamera.wantDist = 180.0f;
    gInitials[0] = gSaveSlots[gSaveSlotIndex].name[0];
    gInitials[1] = gSaveSlots[gSaveSlotIndex].name[1];
    gInitials[2] = gSaveSlots[gSaveSlotIndex].name[2];
}

/* Resets two per-level counters. `__inline`, not static: out of line here
 * and open-coded in stNewLevel. */
__inline void resetIdleAndPotion(void) {
    gPlayer.idleFrames = 0;
    gPlayerStats[PSTAT_POTION] = POWERUP_NONE;
}

/* The subsystem init run: every list of a level emptied. `__inline`, not
 * static: freeLevel2 and titleScn reach it by `jal`, stNewLevel and
 * u3dtg carry it open-coded. initLevelSystemsKeepBackdrops is the
 * same run without backdropListInit (a source pair, not one calling the
 * other). */
__inline void initLevelSystems(void) {
    screenSprListInit();
    lightsInit();
    lightsBInit();
    footprintListInit();
    sprListInit();
    actorListsInit();
    bulletListInit();
    waterListInit();
    windListInit();
    platListInit();
    ventListInit();
    platListInit();
    puzzleListInit();
    spikeListInit();
    garibGpListInit();
    cameoListInit();
    collectListInit();
    blurListInit();
    buzzerListInit();
    tipListInit();
    ambSndInit();
    backdropListInit();
}

static void initLevelSystemsKeepBackdrops(void) {
    screenSprListInit();
    lightsInit();
    lightsBInit();
    footprintListInit();
    sprListInit();
    actorListsInit();
    bulletListInit();
    waterListInit();
    windListInit();
    platListInit();
    ventListInit();
    platListInit();
    puzzleListInit();
    spikeListInit();
    garibGpListInit();
    cameoListInit();
    collectListInit();
    blurListInit();
    buzzerListInit();
    tipListInit();
    ambSndInit();
}

/* Unlinks a ScreenSpr and frees its sprite's tiles and its own. */
void screenSprFree(ScreenSpr *node) {
    screenSprUnlink(node);
    jfree(&node->sprite.bitmap);
    jfree(&node->tiles);
}


/* levelExitObjUpdate's timers and the angle and step of its sparks. */
static s16 sExitDelay;
static f32 sExitSparkStep;
static f32 sExitSparkAngle;

/* What stNewLevel sets up. */
#ifdef GLOVER_PORT
/* Splat's D_801F1BE4 is &gPclTex[12]. */
#define D_801F1BE4 ((u8 *)&gPclTex[12])
#else
extern u8     D_801F1BE4[];
#endif
static s32  bonusLevelOpen(void);

/* Starts a level: the per-run flags, the subsystem init run, the level's
 * load (loadLevel), then the HUD -- the two health sprites, the boss's
 * five-segment hit bar with its colours by boss level or the four test
 * tubes, the lives and card sprites, the nine meters and their three text
 * entries -- and the game mode (GAME_MODE_LEVEL, or GAME_MODE_CUTSCENE from
 * LEVEL_INTRO up).
 * What the ROM decided: notes/matching/game.md. */
void stNewLevel(s32 level) {
    s32 i;

    if (level == LEVEL_SPBTWEEN) {
        gDemoMode = 2;
    }
    gOftcCount = 0;
    if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_EASY) {
        gCheatsOn |= CHEAT_BIT(CHEAT_LOCATE_GARIBS);
    }
    if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_EASY || gSaveSlots[gSaveSlotIndex].hubLevel == 7) {
        gCanLocateGaribs = 1;
    } else {
        gCanLocateGaribs = 0;
    }
    if (level == LEVEL_FEAR_BONUS) {
        gSpikeReach = 0xF;
    } else {
        gSpikeReach = 0x14;
    }
    gPalAnimTexCount = 0;
    gWarpTimer = 0;
    gExitWalkTimer = 0;
    randReset();
    gCamera.follow = &gPlayerActor.pos;
    gModeTicks = 0;
    gModeFrames = 0;
    gGfxFrameCount = 0;
    gGravity = 1.2f;
    stopDrawing("stnewlevel");
    textQueueClear();
    initLevelSystems();
    gSfxRange = gLevels[level].sfxRange;
    if (gDemoMode == 1) {
        gDemoRecord = jalloc(0x2800, 0, "reckey");
        gDemoCursor = gDemoRecord + 2;
    } else if (gDemoMode == 2) {
        gDemoRecord = (s16 *)loadRecord(level);
    }
    func_8011C870();
    resetIdleAndPotion();
    loadLevel(level);
    if (level == LEVEL_WAYROOM) {
        for (i = 1; i < 4; i++) {
            if ((gCheatsOn & CHEAT_BIT(CHEAT_OPEN_LEVELS)) ||
                ((gSaveSlots[gSaveSlotIndex].levelsDone >> ((gGameState[0].world - 1) * 5 + i - 1)) & 1) ||
                ((gSaveSlots[gSaveSlotIndex].levelsDone >> ((gGameState[0].world - 1) * 5 + i)) & 1)) {
                platFind(i)->act.pos.y = -5000.0f;
            }
        }
        if (bonusLevelOpen() != 0) {
            platFind(4)->act.pos.y = -5000.0f;
        }
    }
    gGameState[0].fade = 300;
    gGameState[0].exitFlags &= ~(EXIT_FLAG_PENDING | EXIT_FLAG_COUNTS);
    debrisInit();
    gWeather.timer = 0;
    screenObjInit(&gHudHealthFull, "health01.bmp", 0x28, 0xD2, 1, 0);
    screenObjInit(&gHudHealthEmpty, "health02.bmp", 0x28, 0xD2, 1, 0);
    gSfxReverb = (gGameState[0].level == LEVEL_PIRATES_BONUS || gGameState[0].level == LEVEL_CAVE || gGameState[0].level == LEVEL_PREHIST_BONUS ||
                  gGameState[0].level == LEVEL_ASSAULT_COURSE || gGameState[0].level == LEVEL_WAYROOM);
    if (gGameState[0].level == LEVEL_SPACE_BOSS_2 || gGameState[0].level == LEVEL_ATLANTIS_BOSS || gGameState[0].level == LEVEL_CARNIVAL_BOSS ||
        gGameState[0].level == LEVEL_PIRATES_BOSS || gGameState[0].level == LEVEL_PREHIST_BOSS) {
        screenObjInit(&gHudBossBars[0], "hitbar2.bmp", 0x78, 0x20, 1, 1);
        screenObjInit(&gHudBossBars[1], "hitbar2.bmp", 0x78, 0x20, 1, 1);
        screenObjInit(&gHudBossBars[2], "hitbar2.bmp", 0x78, 0x20, 1, 1);
        screenObjInit(&gHudBossBars[3], "hitbar2.bmp", 0x78, 0x20, 1, 1);
        screenObjInit(&gHudBossBars[4], "hitbar2.bmp", 0x78, 0x20, 1, 1);
        switch (gGameState[0].level) {
        case LEVEL_ATLANTIS_BOSS:
            gHudBossBars[4].r = gHudBossBars[3].r = gHudBossBars[2].r = 0x56;
            gHudBossBars[4].g = gHudBossBars[3].g = gHudBossBars[2].g = 0xA7;
            gHudBossBars[4].b = gHudBossBars[3].b = gHudBossBars[2].b = 0xDD;
            gHudBossBars[1].r = 0xE3;
            gHudBossBars[1].g = 0x2B;
            gHudBossBars[1].b = 0x2B;
            gHudBossBars[0].r = 0xFF;
            gHudBossBars[0].g = 0x6F;
            gHudBossBars[0].b = 0;
            break;
        case LEVEL_PIRATES_BOSS:
            gHudBossBars[0].r = gHudBossBars[1].r = gHudBossBars[2].r = 0xCC;
            gHudBossBars[0].g = gHudBossBars[1].g = gHudBossBars[2].g = 0x60;
            gHudBossBars[0].b = gHudBossBars[1].b = gHudBossBars[2].b = 0;
            break;
        case LEVEL_PREHIST_BOSS:
            gHudBossBars[0].r = gHudBossBars[1].r = gHudBossBars[2].r = 0;
            gHudBossBars[0].g = gHudBossBars[1].g = gHudBossBars[2].g = 0x60;
            gHudBossBars[0].b = gHudBossBars[1].b = gHudBossBars[2].b = 0xC8;
            break;
        case LEVEL_SPACE_BOSS_2:
            gHudBossBars[0].r = 0x98;
            gHudBossBars[0].g = 0;
            gHudBossBars[0].b = 0xA4;
            gHudBossBars[1].r = 0xFF;
            gHudBossBars[1].g = 0x8B;
            gHudBossBars[1].b = 7;
            gHudBossBars[2].r = 0xFF;
            gHudBossBars[2].g = 0x8B;
            gHudBossBars[2].b = 7;
            break;
        case LEVEL_CARNIVAL_BOSS:
            gHudBossBars[0].r = 0xFF;
            gHudBossBars[0].g = 0;
            gHudBossBars[0].b = 0;
            gHudBossBars[1].r = 0;
            gHudBossBars[1].g = 0xFF;
            gHudBossBars[1].b = 0;
            gHudBossBars[2].r = 0;
            gHudBossBars[2].g = 0;
            gHudBossBars[2].b = 0xFF;
            break;
        }
    } else {
        for (i = 0; i < 4; i++) {
            screenObjInit(&gHudTubeSprs[i], "testube.bmp", (i % 2) * 0x104 + 0x22, (i / 2) * 0x50 + 0x50, 1, 1);
            gHudTubeSprs[i].a = 0xB4;
        }
    }
    screenObjInit(&gHudLivesSpr, "numlives01.bmp", 0x10E, 0xD2, 1, 0);
    screenObjInit(&gHudGaribSpr, "acard0001.bmp", 0x23, 0x1B, 5, 0);
    gHudGaribSpr.frames = D_801F1BE4;
    for (i = 0; i < 9; i++) {
        gHudMeters[i].target = 0x400;
        gHudMeters[i].alphaTarget = 0xFF;
    }
    gHudMeters[1].text = textPrint(0xB4, 0x12, 0xFF, 0xFF, 0xFF, gHudMeters[1].alpha, 1.0f, 1.0f, 0, "", TEXT_ALIGN_LEFT);
    gHudMeters[3].text = textPrint(0xDC, 0xC7, 0xFF, 0xFF, 0xFF, gHudMeters[3].alpha, 1.0f, 1.0f, 0, "", TEXT_ALIGN_LEFT);
    gHudMeters[0].text = textPrint(0x36, 0x12, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, 0, "", TEXT_ALIGN_LEFT);
    gPlayerStats[PSTAT_LEVEL_TIME] = 0;
    if (gGameState[0].mode != GAME_MODE_ERROR) {
        if (gGameState[0].level < LEVEL_INTRO) {
            gGameState[0].mode = GAME_MODE_LEVEL;
            gViewFovTarget = 0x2D;
            gViewFov = 0x2D;
        } else {
            gGameState[0].mode = GAME_MODE_CUTSCENE;
            gViewFovTarget = 0x23;
            gViewFov = 0x23;
        }
    }
    if (gGameState[0].level == LEVEL_PREHIST_1 || gGameState[0].level == LEVEL_PREHIST_BOSS) {
        weatherSet(3, 0x40, 1, 0xDC, 0x96, 0x50, 0, -8, 0x64, -1);
    }
    if (gGameState[0].level == LEVEL_FEAR_1 || gGameState[0].level == LEVEL_FEAR_3) {
        weatherSet(2, 0x40, 5, 0x78, 0x50, 0x3C, -8, -0x1E, 7, -1);
        ambSndAdd(0xF6, 0x46, 0x80);
    }
    gSaveSlots[gSaveSlotIndex].levelsEntered |= 1 << gLevels[level].progressIndex;
    screenFadeIn();
}

/* Builds the two fade actors, the plane ("fadeplane.ndo") and the star
 * ("fadestar.ndo"), both drawing the white tile.
 * What the ROM decided: notes/matching/game.md. */
void fadeCreate(void) {
    s16 i;

    gFadeTex[0].pixels = sFadeTexels;
    gFadeTex[0].width = gFadeTex[0].height = 8;
    gFadeTex[0].masks = 3;
    gFadeTex[0].maskt = 3;
    gFadeTex[0].siz = G_IM_SIZ_16b;
    gFadeTex[0].fmt = G_IM_FMT_RGBA;

    actorLoadModel(&gFadePlane, "fadeplane.ndo", 0.0f, 0.0f, 400.0f, 0);
    gFadePlane.scale.x = 1.0f;
    gFadePlane.scale.y = 1.0f;
    gFadePlane.scale.z = 1.0f;
    gFadePlane.rot.x = -1.57f;
    gFadePlane.rot.y = 0.0f;
    gFadePlane.rot.z = 1.57f;
    gFadePlane.model->root->flags.h.h32 |= 2;
    gFadePlane.alpha = 0x80;
    gFadePlane.model->root->mesh->textures[0] = gFadeTex;
    eulerToQuat(&gFadePlane.orient, &gFadePlane.rot.x);

    actorLoadModel(&gFadeStar, "fadestar.ndo", 0.0f, 0.0f, 400.0f, 0);
    gFadeStar.rot.x = 1.57f;
    gFadeStar.rot.y = 0.0f;
    gFadeStar.rot.z = 0.0f;
    gFadeStar.scale.x = 0.2f;
    gFadeStar.scale.y = 0.2f;
    gFadeStar.scale.z = 0.2f;
    gFadeStar.pos.x = 0.0f;
    gFadeStar.pos.y = 0.0f;
    gFadeStar.pos.z = 13.0f;
    gFadeStar.model->root->flags.h.h32 |= 2;
    gFadeStar.alpha = 0x80;
    for (i = 0; i < gFadeStar.model->root->mesh->count; i++) {
        gFadeStar.model->root->mesh->textures[i] = gFadeTex;
    }
    eulerToQuat(&gFadeStar.orient, &gFadeStar.rot.x);
}


/* The end-of-level screen's sliding lines (eolScn): seven records, each
 * easing to a target x from one side after a delay, overshooting and
 * settling; a line carries a sprite or turns a pair of the title boxes.
 * sEolSlideX holds the six target x. */

#ifdef GLOVER_PORT
/* Splat's D_801F1CE4 is &gPclTex[28], indexed with the native PclTex stride. */
#define D_801F1CE4(n) ((WidgetSub *)&gPclTex[28 + (n)])
#else
extern u8     D_801F1CE4[][0x10];
#endif
static s16    sEolSlideX[6];
static u8     sEolHoldOff;
static s32  levelEndSave(void);

/* The end-of-level screen. The first tick does the level-end bookkeeping
 * (levelEndSave), loads the backdrop, the three sprites and four pairs of
 * title boxes, and sets the seven Slide records; then, every tick: the lines
 * slide in, the boxes turn with them, the trophy fades and shrinks in, the
 * bonus counts down into the score two frames at a time, the four numbers
 * are printed, stars are thrown while a new best time stands, and a press
 * (or the hold-off) starts the fade to the next level.
 * What the ROM decided: notes/matching/game.md. */
void eolScn(void) {
    Backdrop *bg;
    Slide *slide;
    s32 i;
    s32 j;
    u8 r;
    u8 g;
    u8 b;
    f32 wobble;
    f32 angle;

    if (gGameState[0].exitFlags & EXIT_FLAG_PENDING) {
        return;
    }
    pauseMenuUpdate();
    if (sEolTick == 0) {
        sEolPrevBest = gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].score;
        sEolAllGaribs = levelEndSave();
        gFrameInterval = 2;
        sEolHoldTimer = -1;
        gGameState[0].fade = 300;
        gFog.r = 0;
        gFog.b = 0;
        gFog.g = 0;
        gFog.enable = 0;
        gViewFar = 1000;
        D_802978E8.unk00.x = 5000.0f;
        if (gGameState[0].world < WORLD_PREHIST) {
            texBankLoad(TEX_BANK_LEVELEND);
        } else {
            texBankLoad(TEX_BANK_LEVELEND2);
        }
        objBankLoad(OBJ_BANK_TITLE);
        screenFadeIn();
        bg = jalloc(sizeof(Backdrop), 1, "Backdrop");
        backdropLink(bg);
        texFind(&bg->tex, crcString(sWorlds[gGameState[0].world].backdrop), 1);
        bg->r = bg->g = bg->b = bg->alpha = 0xFF;
        bg->scaleX = 0x400;
        bg->scaleY = 0x400;
        pclInit();
        screenObjAdd(&D_801F92F8, "eolcl01.bmp", sEolSlideX[0] - 210, 0x3C, 2, 1);
        screenObjAdd(&gEolTrophySpr, "trop0001.bmp", sEolSlideX[2] + 210, 0x6E, 2, 1);
        screenObjAdd(&sEolGaribSpr, "eolgb01.bmp", sEolSlideX[4] - 210, 0xA0, 2, 1);
#ifdef GLOVER_PORT
        sEolGaribSpr.frames = D_801F1CE4(0);
        D_801F92F8.frames = D_801F1CE4(1);
        gEolTrophySpr.frames = D_801F1CE4(2);
#else
        sEolGaribSpr.frames = D_801F1CE4[0];
        D_801F92F8.frames = D_801F1CE4[1];
        gEolTrophySpr.frames = D_801F1CE4[2];
#endif
        for (i = 0; i < 7; i++) {
            gEolSlides[i].speed = 0.0f;
            gEolSlides[i].unk0C = 0;
            gEolSlides[i].moving = 1;
        }
        fgObjCreate("titleboxb.ndo", -110.0f, 150.0f, 500.0f, 0.0f, 1.5f, 0.0f, 1.4f, 1.4f, 1.4f, 0xFF);
        fgObjCreate("titleboxbf.ndo", -110.0f, 150.0f, 500.0f, 0.0f, 1.5f, 0.0f, 1.4f, 1.4f, 1.4f, 0x80);
        fgObjCreate("titleboxb.ndo", 100.0f, 20.0f, 500.0f, 0.0f, -1.64f, 0.0f, 1.4f, 1.4f, 1.4f, 0xFF);
        fgObjCreate("titleboxbf.ndo", 100.0f, 20.0f, 500.0f, 0.0f, -1.64f, 0.0f, 1.4f, 1.4f, 1.4f, 0x80);
        fgObjCreate("titleboxb.ndo", -120.0f, -60.0f, 500.0f, 0.0f, 1.5f, 0.0f, 1.4f, 1.4f, 1.4f, 0xFF);
        fgObjCreate("titleboxbf.ndo", -120.0f, -60.0f, 500.0f, 0.0f, 1.5f, 0.0f, 1.4f, 1.4f, 1.4f, 0x80);
        fgObjCreate("titleboxb.ndo", 0.0f, -160.0f, 500.0f, 0.0f, 0.0f, 0.0f, 2.0f, 1.4f, 1.4f, 0xFF);
        fgObjCreate("titleboxbf.ndo", 0.0f, -160.0f, 500.0f, 0.0f, 0.0f, 0.0f, 2.0f, 1.4f, 1.4f, 0x80);
        gEolSlides[0].x = sEolSlideX[0] - 200;
        gEolSlides[0].y = 52.0f;
        gEolSlides[0].targetX = sEolSlideX[0];
        gEolSlides[0].spr = &D_801F92F8;
        gEolSlides[0].delay = 1;
        gEolSlides[0].fromRight = 0;
        gEolSlides[1].x = sEolSlideX[1] + 200;
        gEolSlides[1].y = 52.0f;
        gEolSlides[1].targetX = sEolSlideX[1];
        gEolSlides[1].spr = NULL;
        gEolSlides[1].delay = 1;
        gEolSlides[1].fromRight = 1;
        gEolSlides[2].x = sEolSlideX[2] + 200;
        gEolSlides[2].y = 110.0f;
        gEolSlides[2].targetX = sEolSlideX[2];
        gEolSlides[2].spr = &gEolTrophySpr;
        gEolSlides[2].delay = 15;
        gEolSlides[2].fromRight = 1;
        gEolSlides[3].x = sEolSlideX[3] - 200;
        gEolSlides[3].y = 118.0f;
        gEolSlides[3].targetX = sEolSlideX[3];
        gEolSlides[3].spr = NULL;
        gEolSlides[3].delay = 15;
        gEolSlides[3].fromRight = 0;
        gEolSlides[4].x = sEolSlideX[4] - 200;
        gEolSlides[4].y = 165.0f;
        gEolSlides[4].targetX = sEolSlideX[4];
        gEolSlides[4].spr = &sEolGaribSpr;
        gEolSlides[4].delay = 30;
        gEolSlides[4].fromRight = 0;
        gEolSlides[5].x = sEolSlideX[5] + 200;
        gEolSlides[5].y = 158.0f;
        gEolSlides[5].targetX = sEolSlideX[5];
        gEolSlides[5].spr = NULL;
        gEolSlides[5].delay = 30;
        gEolSlides[5].fromRight = 1;
        gEolSlides[6].x = 160.0f;
        gEolSlides[6].y = 210.0f;
        gEolSlides[6].delay = 60;
        gEolSlides[6].spr = &gEolScoreSpr;
        gEolScoreSpr.scaleX = 0x2000;
        gEolScoreSpr.scaleY = 0x2000;
        gEolScoreSpr.a = 0;
        debrisInit();
        musicPlay(0x3B);
        gGameState[0].exitFlags &= ~EXIT_FLAG_PENDING;
        startDrawing("eolscn");
    }
    if (sEolHoldTimer > 0) {
        sEolHoldTimer--;
    }
    debrisUpdateAll();
    for (i = 0; i < 6; i++) {
        slide = &gEolSlides[i];
        if (slide->moving != 0) {
            if (slide->delay != 0) {
                slide->delay--;
            } else {
                if (slide->fromRight == 0) {
                    if (slide->speed < 20.0f) {
                        slide->speed += 0.6;
                    }
                    slide->x += slide->speed;
                    if (slide->x > slide->targetX) {
                        if (slide->speed < 5.0f) {
                            slide->moving = 0;
                            slide->x = slide->targetX;
                        }
                        slide->x = slide->targetX;
                        slide->speed = -slide->speed * 0.3;
                    }
                } else {
                    if (slide->speed > -20.0f) {
                        slide->speed -= 0.6;
                    }
                    slide->x += slide->speed;
                    if (slide->x < slide->targetX) {
                        if (slide->speed > -5.0f) {
                            slide->moving = 0;
                            slide->x = slide->targetX;
                        }
                        slide->x = slide->targetX;
                        slide->speed = -slide->speed * 0.3;
                    }
                }
                if (slide->spr != NULL) {
                    slide->spr->x = slide->x;
                    slide->spr->y = slide->y;
                } else {
                    angle = (slide->x - slide->targetX) / 100.0f;
                    gFgObjs[i]->rot.y = gFgObjs[i - 1]->rot.y = angle = MIN(MAX(-1.64, angle), 1.5);
                }
            }
        }
    }
    for (i = 0; i < 8; i++) {
        if (gFgObjs[i]->rot.y <= -1.63 || gFgObjs[i]->rot.y >= 1.49) {
            gFgObjs[i]->alpha = 0;
        } else {
            gFgObjs[i]->alpha = 0xFF - (i % 2) * 0x7F;
        }
        gFgObjs[i]->rot.z = sineWave(15.0f, sEolTick, (i / 2) * 60) / 9.0f;
    }
    for (j = 0; j < gFgObjCount; j++) {
        eulerToQuat(&gFgObjs[j]->orient, &gFgObjs[j]->rot.x);
    }
    slide = &gEolSlides[6];
    gFgObjs[6]->scale.x = gFgObjs[7]->scale.x = (f32)(MIN(slide->spr->a * 2, 0xFF) * 2) / 255.0;
    gFgObjs[6]->scale.y = gFgObjs[7]->scale.y = (f32)(MIN(slide->spr->a * 2, 0xFF) * 1.4) / 255.0;
    gFgObjs[6]->scale.z = gFgObjs[7]->scale.z = (f32)(MIN(slide->spr->a * 2, 0xFF) * 1.4) / 255.0;
    if (slide->delay != 0) {
        slide->delay--;
        if (slide->delay == 0) {
            gEolScoreSpr.a = 5;
        }
    }
    if (slide->delay == 0) {
        gEolScoreSpr.scaleX -= (gEolScoreSpr.scaleX - 0x400) / 3;
        gEolScoreSpr.scaleY -= (gEolScoreSpr.scaleY - 0x400) / 3;
        if (gEolScoreSpr.a < 0xFF) {
            gEolScoreSpr.a += 10;
        }
    }
    if (sEolTick > 150) {
        if (gPlayerStats[PSTAT_GARIBS] != 0) {
            if (sEolTick & 1) {
                gPlayerStats[PSTAT_GARIBS]--;
                sfxPlay(SFX_GARIB, 100, 0x80, 0x80);
                scoreAdd(10);
            }
        }
        if (gPlayerStats[PSTAT_GARIBS] == 0 && sEolHoldTimer == -1) {
            sEolHoldTimer = 60;
        }
    }
    if (sEolTick > 0) {
        if (gGameState[0].exitFlags & EXIT_FLAG_COUNTS) {
            sprintf(D_802846F8, "%d:%02d", (s16)((s16)sLevelTime / 60), (s16)((s16)sLevelTime % 60));
        } else {
            sprintf(D_802846F8, "---");
        }
        textPrint((s16)gEolSlides[1].x, (s16)gEolSlides[1].y, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW,
                      D_802846F8, TEXT_ALIGN_CENTER);
        sprintf(D_802846F8, "%d:%02d", (s16)(gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].score / 60),
                (s16)(gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].score % 60));
        textPrint((s16)gEolSlides[3].x, (s16)gEolSlides[3].y, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW,
                      D_802846F8, TEXT_ALIGN_CENTER);
        if (sEolAllGaribs != 0) {
            b = 0x80;
            r = g = sineWave(4.0f, sEolTick, 0) * 64.0f + 127.0f + 64.0f;
        } else {
            b = 0xFF;
            g = 0xFF;
            r = 0xFF;
        }
        sprintf(D_802846F8, "%4d/%d", gPlayerStats[PSTAT_GARIBS], gLastGaribTotal[0]);
        textPrint((s16)gEolSlides[5].x, (s16)gEolSlides[5].y, r, g, b, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, D_802846F8, TEXT_ALIGN_CENTER);
        sprintf(D_802846F8, "%6d", gPlayerStats[PSTAT_SCORE]);
        textPrint((s16)gEolSlides[6].x, (s16)gEolSlides[6].y, 0xFF, 0xFF, 0xFF, gEolScoreSpr.a, 1.0f,
                      1.0f, TEXT_STATE_NEW, D_802846F8, TEXT_ALIGN_CENTER);
    }
    if (sEolPrevBest >= (s32)sLevelTime && (gGameState[0].exitFlags & EXIT_FLAG_COUNTS) && (sEolTick & 1)) {
        wobble = (s32)(sineWave(15.0f, sEolTick, 0) * 20.0f);
        debrisBurst(gEolSlides[1].x + wobble, gEolSlides[1].y + randInt(11) - 5.0f, randInt(3) + 3, DEBRIS_SPARK_DRIFT);
    }
    sEolTick++;
    if ((sEolHoldOff == 0 && gPads[gPadPort].pressed[PAD_A] != 0) || sEolHoldTimer == 0) {
        sEolHoldTimer = -1;
        sEolHoldOff = 200;
        screenFadeOut();
        gWorldFrozen = 1;
    }
    if (screenFadeIsOut() != 0) {
        sEolHoldOff = 0;
        gFrameInterval = 3;
        screenSprUnlink(&sEolGaribSpr);
        screenSprUnlink(&D_801F92F8);
        screenSprUnlink(&gEolTrophySpr);
        sEolTick = 0;
        fgObjsFree();
        freeScn();
        scoreAdd(gPlayerStats[PSTAT_GARIBS] * 10);
        stNewLevel(gGameState[0].level);
    }
}

void nextLevelStart(void) {
    stNewLevel(gGameState[0].level);
}


/* The three sprites selLang puts away. */
/* The language screen's own state: its tick counter (1000 once a choice is
 * made), the stick's repeat delay, and the period and divisor of the selected
 * flag's swing. Each is reached only by selLang, fully symbolically. */
static s32    sLangTick;
static u8     sLangRepeat;
static f32    sLangFlagPeriod;
static f32    sLangFlagDiv;

/* What eowScn (the end-of-world screen) keeps: the world's name one
 * character to a two-byte string, the letters' drops and bounces, the
 * parameters of their wave, and the text tables by language. */

static s32    sEowTick;
static s16    sEowHoldOff;
static f32    sEowHeadingX;
static f32    sEowHeadingSpeed;
static s16    sEowHeadingBounces;
static f32    sEowWaveY;
static f32    sEowWaveSpeed;
static s16    sEowWaveBounces;
static f32    sEowWavePeriod;
static f32    sEowWaveSpread;
static f32    sEowWaveHeight;
static s32    sEowWellX[3];
static s32    sEowDoneX[3];

/* The end-of-world screen. Tick 1 builds it (the level-end bookkeeping, the
 * world's name split into letters, the backdrop, the two title boxes and the
 * trophy); every tick the two headings slide in from the sides, the letters
 * drop in one after another on a sine wave and bounce (twice, half as high
 * each time), stars are thrown from tick 0x47 on, and a press or 500 ticks
 * starts the fade to the next level.
 * What the ROM decided: notes/matching/game.md. */
void eowScn(void) {
    s32 i;
    s32 j;
    s32 k;
    u32 x;
    f32 t;

    sEowTick++;
    if (sEowTick == 1) {
        stopDrawing("eowscn");
        sEowHoldOff = 0;
        levelEndSave();
        sEowWaveY = 200.0f;
        sEowWaveSpeed = -1.0f;
        sEowWaveBounces = 0;
        for (i = 0; i < 100; i++) {
            sEowLetterY[i] = i * 10 + 200;
            sEowLetterSpeed[i] = -1.0f;
            sEowLetterBounces[i] = 0;
        }
        i = 0;
        sEowLetterCount = strlen(gMsgTimeUp[gGameState[0].prevWorld][gGameState[0].language]);
        for (k = 0; k < sEowLetterCount; k++) {
            sEowLetters[i] = gMsgTimeUp[gGameState[0].prevWorld][gGameState[0].language][k];
            sEowLetters[i + 1] = 0;
            i += 2;
        }
        gFog.r = 0;
        gFog.b = 0;
        gFog.g = 0;
        D_802978E8.unk00.x = 5000.0f;
        if (gGameState[0].prevWorld < WORLD_PREHIST) {
            texBankLoad(TEX_BANK_LEVELEND);
        } else {
            texBankLoad(TEX_BANK_LEVELEND2);
        }
        objBankLoad(OBJ_BANK_TITLE);
        sEowBackdrop = jalloc(sizeof(Backdrop), 1, "Backdrop");
        backdropLink(sEowBackdrop);
        texFind(&sEowBackdrop->tex, crcString(sWorlds[gGameState[0].prevWorld].backdrop), 1);
        sEowBackdrop->r = sEowBackdrop->g = sEowBackdrop->b = sEowBackdrop->alpha = 0xFF;
        sEowBackdrop->scaleX = 0x400;
        sEowBackdrop->scaleY = 0x400;
        fgObjCreate("titleboxb.ndo", 1000.0f, -50.0f, 500.0f, 0.0f, 0.0f, 0.0f, 2.0f, 2.3f, 1.4f, 0xFF);
        fgObjCreate("titleboxbf.ndo", 1000.0f, -50.0f, 500.0f, 0.0f, 0.0f, 0.0f, 2.0f, 2.3f, 1.4f, 0x80);
        fgObjCreate("newwave.ndo", 0.0f, 87.0f, 500.0f, 0.0f, 0.0f, 0.0f, 1.4f, 1.4f, 1.4f, 0xFF);
        actorAllocParts(gFgObjs[2], ACTOR_PART_ANIM);
        animPlay(gFgObjs[2], 0, 1, 1, 0.8f);
        gFgObjs[2]->scale.x = 2.0f;
        gFgObjs[2]->scale.y = 1.5f;
        gViewFar = 10000;
        lightSet(&sEowLight, 0xFF, 0x82, 0xFF, 0xFF, 0x82, 0xFF, 4.0f, 1.0f, 0.0f);
        sEowLight.next = NULL;
        lightAdd(&sEowLight);
        lightsSetAmbient(&gLights, 100, 0x50, 0x50);
        fadeSetRgb(0, 0, 0);
        debrisInit();
        musicPlay(0x3B);
        gFrameInterval = 2;
        gGameState[0].exitFlags &= ~EXIT_FLAG_PENDING;
        screenFadeIn();
        startDrawing("eowscn");
    }
    pauseMenuUpdate();
    if (sEowTick >= 0x47 && (sEowTick & 1)) {
        t = (s32)(sineWave(5.0f, sEowTick, 0) * 40.0f);
        debrisBurst(t + 160.0f, randInt(11) + 0x41, randInt(3) + 3, DEBRIS_SPARK_DRIFT);
    }
    debrisUpdateAll();
    if (sEowTick < 20) {
        sEowHeadingX = 200.0f;
        sEowHeadingSpeed = -1.0f;
        sEowHeadingBounces = 0;
    }
    textPrint((s16)(sEowWellX[gGameState[0].language] - sEowHeadingX), 0x46, 0xFF, 0xFF, 0xFF, 0xFF, 0.8f, 0.8f, TEXT_STATE_NEW,
                  gMsgLevelDone[MSG_DONE_WELL][gGameState[0].language], TEXT_ALIGN_CENTER);
    textPrint((s16)(sEowDoneX[gGameState[0].language] + sEowHeadingX), 0x46, 0xFF, 0xFF, 0xFF, 0xFF, 0.8f, 0.8f, TEXT_STATE_NEW,
                  gMsgLevelDone[MSG_DONE_DONE][gGameState[0].language], TEXT_ALIGN_CENTER);
    k = textWidth(gMsgTimeUp[gGameState[0].prevWorld][gGameState[0].language], 1.0f, 1.0f);
    x = 160.0 - (f32)k / 2.0;
    for (i = 0; i < sEowLetterCount; i++) {
        textPrint(x, (s16)(sEowLetterY[i] + 130.0f + sinf(sEowTick / sEowWavePeriod + i / sEowWaveSpread) * sEowWaveHeight),
                      0xFF, 0xFF, 0, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW, &sEowLetters[i * 2], TEXT_ALIGN_LEFT);
        x += textWidth(&sEowLetters[i * 2], 1.0f, 1.0f) - 3;
    }
    textPrint((s16)(160.0f - sEowLetterY[19]), 0xB4, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW,
                  gMsgLevelDone[MSG_DONE_COMPLETE][gGameState[0].language], TEXT_ALIGN_CENTER);
    if (bonusLevelOpen() != 0) {
        textPrint((s16)(sEowLetterY[15] + 160.0f), 0xD2, 0xFF, 0xFF, 0, 0xFF, 0.8f, 0.8f, TEXT_STATE_NEW,
                      gMsgLevelDone[MSG_DONE_BONUS_OPEN][gGameState[0].language], TEXT_ALIGN_CENTER);
    } else {
        textSetFont(TEXT_FONT_HELP);
        textPrint((s16)(sEowLetterY[15] + 160.0f), 0xD2, 0xFF, 0xFF, 0, 0xFF, 0.8f, 0.8f, TEXT_STATE_NEW,
                      gMsgLevelDone[MSG_DONE_MISSED_GARIBS][gGameState[0].language], TEXT_ALIGN_CENTER);
        textSetFont(TEXT_FONT_BIG);
    }
    gFgObjs[2]->pos.y = sEowWaveY * 1.7 + 87.0;
    gFgObjs[2]->rot.x = sEowWaveY * 6.28 / 200.0;
    for (i = 0; i < 100; i++) {
        sEowLetterY[i] += sEowLetterSpeed[i];
        sEowLetterSpeed[i] -= 1.3;
        if (sEowLetterY[i] <= 0.0f) {
            sEowLetterY[i] = 0.0f;
            if (sEowLetterBounces[i] < 2) {
                sEowLetterBounces[i]++;
                sEowLetterSpeed[i] *= -0.5;
            } else {
                sEowLetterSpeed[i] *= 0.0f;
            }
        }
    }
    sEowHeadingX += sEowHeadingSpeed;
    sEowHeadingSpeed -= 1.3;
    sEowWaveY += sEowWaveSpeed;
    sEowWaveSpeed -= 1.1;
    if (sEowHeadingX <= 0.0f) {
        sEowHeadingX = 0.0f;
        if (sEowHeadingBounces < 2) {
            sEowHeadingBounces++;
            sEowHeadingSpeed *= -0.5;
        } else {
            sEowHeadingSpeed *= 0.0f;
        }
    }
    if (sEowWaveY <= 0.0f) {
        sEowWaveY = 0.0f;
        if (sEowWaveBounces < 2) {
            sEowWaveBounces++;
            sEowWaveSpeed *= -0.5;
        } else {
            sEowWaveSpeed *= 0.0f;
        }
    }
    for (j = 0; j < gFgObjCount; j++) {
        eulerToQuat(&gFgObjs[j]->orient, &gFgObjs[j]->rot.x);
    }
    if (sEowHoldOff == 0 && sEowTick > 500) {
        sEowHoldOff = 200;
        screenFadeOut();
        gWorldFrozen = 1;
    }
    if (sEowHoldOff == 0 && padABStartPressed(gPadPort) != 0) {
        sEowHoldOff = 200;
        screenFadeOut();
        gWorldFrozen = 1;
    }
    if (screenFadeIsOut() != 0) {
        gFrameInterval = 3;
        fgObjsFree();
        freeScn();
        stNewLevel(gGameState[0].level);
        sEowTick = 0;
        sEowHoldOff = 0;
    }
}

/* gameLoop's handler for GAME_MODE_TO_WAYROOM: the same body as
 * nextLevelStart, at an address of its own. */
void wayroomStart(void) {
    stNewLevel(gGameState[0].level);
}

/* The error screen: put it up on the first tick, then wait for a press.
 * sErrorTick is the tick counter, sErrorHoldOff a hold-off timer. */
void errorScn(void) {
    textSetFont(TEXT_FONT_HELP);
    sErrorTick = sErrorTick + 1;
    if (sErrorTick == 1) {
        textQueueClear();
        gFog.r = gFog.g = gFog.b = 0;
        gGameState[0].fade = 300;
        sndStopAll(SND_MASK_SOUNDS, 1);
        while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
        }
        freeLevel2(1);
        screenFadeIn();
        startDrawing("errorscn");
        textPrint(0xA0, 0x3C, 0xFF, 0xFF, 0x9B, 0xFF, 1.0f, 1.0f, 0,
                      gGameState[0].errorText, TEXT_ALIGN_CENTER);
        textPrint(0xA0, 0x64, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, 0,
                      "PRESS A TO CONTINUE", TEXT_ALIGN_CENTER);
    }
    if (sErrorHoldOff == 0) {
        if (gPads[gPadPort].pressed[PAD_A] != 0) {
            sErrorHoldOff = 0xC8;
            screenFadeOut();
        }
    }
    if (screenFadeIsOut() != 0) {
        gGameState[0].mode = GAME_MODE_MENU;
        sErrorTick = 0;
        gFog.r = gFog.g = gFog.b = 0;
        gGameState[0].fade = 300;
        sndStopAll(SND_MASK_SOUNDS, 1);
        while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
        }
        freeLevel2(1);
        sErrorHoldOff = 0;
    }
    textSetFont(TEXT_FONT_BIG);
}

/* Steps the two fades toward their targets: the fade plane's alpha
 * geometrically (snapping to 0 below 10), the star by a fixed step each way;
 * then the plane takes the alpha, clamped to 0..255.
 * What the ROM decided: notes/matching/game.md. */
void screenFadeUpdate(void) {
    s32 alpha;

    if (gGameState[0].fade != gGameState[0].fadeTarget) {
        gGameState[0].fade = gGameState[0].fade + (f32)(gGameState[0].fadeTarget - gGameState[0].fade) / 6.0f;
        if (gGameState[0].fadeTarget == 0) {
            if (gGameState[0].fade < 10) {
                gGameState[0].fade = 0;
            }
        }
    }

    if (gGameState[0].starFade != gGameState[0].starFadeTarget) {
        if (gGameState[0].starFade > gGameState[0].starFadeTarget) {
            gGameState[0].starFade = (gGameState[0].starFade - sStarFadeStepDown < 0) ? 0 : (gGameState[0].starFade - sStarFadeStepDown);
        } else {
            gGameState[0].starFade = (gGameState[0].starFade + sStarFadeStepUp >= gGameState[0].starFadeTarget) ? gGameState[0].starFadeTarget : (gGameState[0].starFade + sStarFadeStepUp);
        }
    }

    alpha = (gGameState[0].fade >= 0) ? gGameState[0].fade : 0;
    if (alpha > 255) {
        alpha = 255;
    }
    gFadePlane.alpha = alpha;
}

/* The end-of-run summary screen after the outro: the score is saved on tick
 * 2, "CONGRATULATIONS" slides in with stars, the bonus levels missed are
 * counted, and a press or tick 200 goes on to the credits (setFlythr2). */
static void outroSummary(void) {
    char buf[64];
    s32 i;
    s32 n;
    s32 mask;
    s16 *lang;
    f32 d;
    f32 scale;

    n = 0;
    if (++sEndingTick == 2) {
        sOutroSummarySlide = 320.0f;
        saveRecordSlot(0);
        hiScoreInsert(gPlayerStats[PSTAT_SCORE]);
    }
    if ((sEndingTick >= 20 && sOutroSummaryHoldOff == 0 && gPads[gPadPort].pressed[PAD_A] != 0) ||
        sEndingTick == 200) {
        sOutroSummaryHoldOff = 200;
        screenFadeOut();
    }
    debrisUpdateAll();
    if (sEndingTick >= 21) {
        if (sEndingTick >= 41) {
            d = -sOutroSummarySlide / 4.0f;
            sOutroSummarySlide = sOutroSummarySlide + MIN(MAX(-50.0f, d), 50.0f);
        }
        if (sOutroSummarySlide < 1.0f) {
            sOutroSummarySlide = 1.0f;
        }
        if (sEndingTick == 21) {
            screenFadeSet(0xFF, 0xFF, 0, 0xFF, -30);
        }
        if (sEndingTick == 26) {
            for (i = 0; i < 10; i++) {
                debrisBurst(8 + i * 32 + randInt(8), 30, 4, DEBRIS_SPARK_DRIFT);
            }
        }
        textPrint(160, 30, 0xFF, 0xFF, 0xFF, 0xFF, 1.0f, 1.0f, TEXT_STATE_NEW,
                      gMsgLevelEnd[MSG_END_CONGRATULATIONS][gGameState[0].language], TEXT_ALIGN_CENTER);
    }
    for (i = 0; i < 6; i++) {
        mask = 1 << (i * 5 + 4);
        if ((gSaveSlots[gSaveSlotIndex].levelsDone & mask) == 0) {
            n++;
        }
    }
    if (n != 0) {
        lang = &gGameState[0].language;
        sprintf(buf, "%s %d", gMsgLevelEnd[MSG_END_YOU_MISSED][*lang], n);
        scale = 0.9f;
        if (*lang == LANG_ENGLISH) {
            scale = 1.0f;
        }
        textPrint((s16)(sOutroSummarySlide + 160.0f), 85, 0xFF, 0xFF, 0xFF, 0xFF,
                      scale, scale, TEXT_STATE_NEW, buf, TEXT_ALIGN_CENTER);
        textPrint((s16)(160.0f - sOutroSummarySlide), 120, 0xFF, 0xFF, 0xFF, 0xFF,
                      scale, scale, TEXT_STATE_NEW, gMsgLevelEnd[MSG_END_BONUS_LEVELS][*lang], TEXT_ALIGN_CENTER);
    }
    if (screenFadeIsOut() != 0) {
        sOutroSummaryHoldOff = 0;
        gFog.r = gFog.g = gFog.b = 0;
        gGameState[0].fade = 300;
        sndStopAll(SND_MASK_SOUNDS, 1);
        while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
        }
        freeLevel2(1);
        freeScn();
        gScreenTick = 0;
        setFlythr2();
    }
}


static void caveUpdate(void);
static void outroUpdate(void);
static void introUpdate(void);
static s32  bonusLevelOpen(void);
void sfxApplyVolume(void);

/* The game's per-frame step while a level is being played (GAME_MODE_LEVEL
 * and GAME_MODE_CUTSCENE).
 *
 * Unless the pause menu is up, one of four countdowns runs: the delay in
 * front of a level change (sExitDelay), the walk into a level's exit
 * (gExitWalkTimer: both characters are drawn to the exit object, the glove's
 * animation is watched for three frames of it, and the end of the animation,
 * the count or the A button makes the change), the warp (gWarpTimer, with
 * its two sounds), or simply the level's clock, gPlayerStats[PSTAT_LEVEL_TIME]. Then the
 * three levels with a frame of their own (LEVEL_CAVE, LEVEL_OUTRO,
 * LEVEL_INTRO). When the fade is over and a change is pending, the
 * level is timed, freed (freeLevel2) and the switch on the reason,
 * gGameState[0].exitReason, sets the next level and mode.
 * What the ROM decided: notes/matching/game.md. */
void levelTransition(void) {
    if (gGameState[0].mode < GAME_MODE_LEVEL || gGameState[0].mode > GAME_MODE_CUTSCENE) {
        return;
    }
    if (gWorldFrozen == 0) {
        if (sExitDelay != 0) {
            if (--sExitDelay == 0) {
                levelExitRequest(gGameState[0].exitReason, 1, 1);
            }
        } else if (gExitWalkTimer != 0) {
            vecXZCombine(&gBall.pos, &gBall.pos, 0.8f, &((Plat *)gGameState[0].exitObj)->act.pos, 0.2f);
            vecXZCombine(&gPlayerActor.pos, &gPlayerActor.pos, 0.8f, &((Plat *)gGameState[0].exitObj)->act.pos, 0.2f);
            actorSteerAngle(&gPlayerActor, STEER_HALF);
            if (gPlayerActor.anim->seg == 3) {
                if (nmeAnimPassed(1163.0f, &gPlayerActor) != 0) {
                    gPlayerActor.stats->state = PLAYER_STATE_SCRIPTED;
                    gBall.vel.y = 9.0f;
                }
                if (nmeAnimPassed(1177.0f, &gPlayerActor) != 0) {
                    musicPlay(gGameState[0].world * 4 + 0x20 + randInt(2));
                    sfxPlayAt(0xA5, &gPlayerActor.pos, 100, 0x8C);
                    pclBurst(&gBall.pos, 5, PCL_STAR);
                    gBall.alpha = 0;
                    ballLetGo();
                    gBall.pos.y = -8000.0f;
                    gBall.flags &= ~ACTOR_FLAG_GRAVITY;
                }
                if (gPlayerActor.anim->frame > 1275.0f) {
                    VSCALE(&gPlayerActor.scale, 0.8);
                }
            }
            if (gWorldFrozen == 0 && (gPlayerActor.anim->ended == 4 || --gExitWalkTimer == 0 ||
                                    (gContPads[gPadPort].button & A_BUTTON))) {
                levelExitRequest(gGameState[0].exitReason, 1, 1);
            }
        } else if (gWarpTimer != 0) {
            if (gGameState[0].exitObj != NULL) {
                vecXZCombine(&gBall.pos, &gBall.pos, 0.8f, &((Plat *)gGameState[0].exitObj)->act.pos, 0.2f);
                gBall.pos.y = ((Plat *)gGameState[0].exitObj)->act.pos.y + 6.0f + gBall.radius;
                gPlayerActor.stats->state = PLAYER_STATE_BALL;
            }
            if (--gWarpTimer == 40) {
                sfxPlayAt(SFX_LEVEL_EXIT, &gPlayerActor.pos, 100, 0x9B);
            }
            if (gWarpTimer == 20) {
                sfxPlayAt(SFX_LEVEL_EXIT, &gPlayerActor.pos, 100, 0xB4);
            }
            if (gWarpTimer == 0) {
                levelExitRequest(EXIT_WORLD_DONE, 0, 1);
            }
        } else if (gModeFrames > gClockDelay * 20) {
            gPlayerStats[PSTAT_LEVEL_TIME]++;
        }
    }
    if (gGameState[0].level == LEVEL_CAVE) {
        caveUpdate();
    } else if (gGameState[0].level == LEVEL_OUTRO) {
        outroUpdate();
        cueUpdate();
    } else if (gGameState[0].level == LEVEL_INTRO) {
        introUpdate();
        cueUpdate();
    }
    if (screenFadeIsOut() != 0 && (gGameState[0].exitFlags & EXIT_FLAG_PENDING)) {
        if (gDemoMode == 1) {
            PCclose(gDemoFile);
        }
        if (D_80000300 == OS_TV_PAL) {
            sLevelTime = (f32)gPlayerStats[PSTAT_LEVEL_TIME] / 16.666666666666668;
        } else {
            sLevelTime = (f32)gPlayerStats[PSTAT_LEVEL_TIME] / 20.0f;
        }
        gFog.r = gFog.g = gFog.b = 0;
        gGameState[0].fade = 300;
        sndStopAll(SND_MASK_SOUNDS, 1);
        while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
        }
        freeLevel2(1);
        switch (gGameState[0].exitReason) {
        case EXIT_TO_OUTRO:
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].level = LEVEL_OUTRO;
            gGameState[0].mode = GAME_MODE_NEXT_LEVEL;
            break;
        case EXIT_TO_ASSAULT_COURSE:
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].prevWorld = gGameState[0].world;
            gGameState[0].level = LEVEL_ASSAULT_COURSE;
            gGameState[0].world = WORLD_HUB;
            gGameState[0].mode = GAME_MODE_NEXT_LEVEL;
            break;
        case EXIT_TO_STAGE_1:
        case EXIT_TO_STAGE_2:
        case EXIT_TO_STAGE_3:
        case EXIT_TO_BOSS:
            gSavedBallLevel = -1;
        case EXIT_TO_BONUS:
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].level = sWorlds[gGameState[0].world].levels[gGameState[0].exitReason - EXIT_TO_STAGE_1];
            gGameState[0].mode = GAME_MODE_NEXT_LEVEL;
            break;
        case EXIT_RESTART:
            gGameState[0].mode = GAME_MODE_NEXT_LEVEL;
            break;
        case EXIT_QUIT:
            gScreenTick = 0;
            gModeFrames = 0;
            gGameState[0].mode = GAME_MODE_MENU;
            break;
        case EXIT_SKIP_INTRO:
            if (gGameState[0].level == LEVEL_INTRO) {
                gGameState[0].mode = GAME_MODE_NEXT_LEVEL;
                gGameState[0].prevLevel = gGameState[0].level;
                gGameState[0].level = LEVEL_HUB_1;
                gGameState[0].prevWorld = gGameState[0].world;
                gGameState[0].world = WORLD_HUB;
            }
            break;
        case EXIT_LEVEL_DONE:
            gSavedBallLevel = -1;
            gGameState[0].mode = GAME_MODE_END_OF_LEVEL;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].level++;
            break;
        case EXIT_NEXT_LEVEL:
            if (gGameState[0].level == LEVEL_SPACE_BOSS_1) {
                gDemoMode = 2;
            }
            gSavedBallLevel = -1;
            gGameState[0].mode = GAME_MODE_NEXT_LEVEL;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].level++;
            break;
        case EXIT_WORLD_DONE:
            if (((gSaveSlots[gSaveSlotIndex].levelsDone >> gLevels[gGameState[0].level].progressIndex) & 1) == 0) {
                gSaveSlots[gSaveSlotIndex].hubLevelEarned++;
            }
            gGameState[0].worldDone[gGameState[0].world] = 1;
            gSavedBallLevel = -1;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].prevWorld = gGameState[0].world;
            if (bonusLevelOpen() != 0) {
                gGameState[0].level = LEVEL_WAYROOM;
            } else {
                if (gCheatsOn & CHEAT_BIT(CHEAT_OPEN_PORTALS)) {
                    gGameState[0].level = LEVEL_HUB_8;
                } else {
                    gGameState[0].level = gSaveSlots[gSaveSlotIndex].hubLevel;
                }
                gGameState[0].world = WORLD_HUB;
            }
            gGameState[0].mode = GAME_MODE_END_OF_WORLD;
            break;
        case EXIT_DONE_TO_BONUS:
            gSavedBallLevel = -1;
            gGameState[0].mode = GAME_MODE_END_OF_LEVEL;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].level = sWorlds[gGameState[0].world].levels[4];
            break;
        case EXIT_DONE_TO_WAYROOM:
            gSavedBallLevel = -1;
            gGameState[0].mode = GAME_MODE_END_OF_LEVEL;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].level = LEVEL_WAYROOM;
            break;
        case EXIT_TO_CAVE:
            gGameState[0].mode = GAME_MODE_NEXT_LEVEL;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].level = LEVEL_CAVE;
            gGameState[0].prevWorld = WORLD_HUB;
            if (gSaveSlots[gSaveSlotIndex].hubLevelEarned == 0) {
                gSaveSlots[gSaveSlotIndex].hubLevelEarned = 1;
            }
            if (gBall.owner != &gPlayerActor && gBallInactive == 0) {
                gSavedBallPos = gBall.pos;
                gSavedBallLevel = gGameState[0].prevLevel;
            } else {
                gSavedBallLevel = -1;
            }
            break;
        case EXIT_TO_HUB:
            if (gGameState[0].level == LEVEL_WAYROOM) {
                if (gBall.owner != &gPlayerActor) {
                    if (gBallInactive == 0) {
                        gSavedBallLevel = LEVEL_WAYROOM;
                        gSavedBallPos = gBall.pos;
                    }
                } else if (gBallInactive == 0) {
                    gSavedBallLevel = -1;
                }
            }
            gGameState[0].mode = GAME_MODE_NEXT_LEVEL;
            gGaribTotal = 0;
            gGameState[0].prevLevel = gGameState[0].level;
            if (gCheatsOn & CHEAT_BIT(CHEAT_OPEN_PORTALS)) {
                gGameState[0].level = LEVEL_HUB_8;
            } else {
                gGameState[0].level = gSaveSlots[gSaveSlotIndex].hubLevel;
            }
            gGameState[0].prevWorld = gGameState[0].world;
            gGameState[0].world = WORLD_HUB;
            levelEndSave();
            if (gPracticeMode != 0) {
                gGameState[0].mode = GAME_MODE_MENU;
            }
            break;
        case EXIT_PORTAL_ATLANTIS:
            gGameState[0].mode = GAME_MODE_TO_WAYROOM;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].prevWorld = gGameState[0].world;
            gGameState[0].level = LEVEL_WAYROOM;
            gGameState[0].world = WORLD_ATLANTIS;
            if (gBall.owner != &gPlayerActor && gBallInactive == 0) {
                gSavedBallPos = gBall.pos;
                gSavedBallLevel = gGameState[0].prevLevel;
            } else if (gSavedBallLevel != LEVEL_WAYROOM) {
                gSavedBallLevel = -1;
            }
            break;
        case EXIT_PORTAL_CARNIVAL:
            gGameState[0].mode = GAME_MODE_TO_WAYROOM;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].prevWorld = gGameState[0].world;
            gGameState[0].level = LEVEL_WAYROOM;
            gGameState[0].world = WORLD_CARNIVAL;
            if (gBall.owner != &gPlayerActor && gBallInactive == 0) {
                gSavedBallPos = gBall.pos;
                gSavedBallLevel = gGameState[0].prevLevel;
            } else if (gSavedBallLevel != LEVEL_WAYROOM) {
                gSavedBallLevel = -1;
            }
            break;
        case EXIT_PORTAL_PIRATES:
            gGameState[0].mode = GAME_MODE_TO_WAYROOM;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].prevWorld = gGameState[0].world;
            gGameState[0].level = LEVEL_WAYROOM;
            gGameState[0].world = WORLD_PIRATES;
            if (gBall.owner != &gPlayerActor && gBallInactive == 0) {
                gSavedBallPos = gBall.pos;
                gSavedBallLevel = gGameState[0].prevLevel;
            } else if (gSavedBallLevel != LEVEL_WAYROOM) {
                gSavedBallLevel = -1;
            }
            break;
        case EXIT_PORTAL_PREHIST:
            gGameState[0].mode = GAME_MODE_TO_WAYROOM;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].prevWorld = gGameState[0].world;
            gGameState[0].level = LEVEL_WAYROOM;
            gGameState[0].world = WORLD_PREHIST;
            if (gBall.owner != &gPlayerActor && gBallInactive == 0) {
                gSavedBallPos = gBall.pos;
                gSavedBallLevel = gGameState[0].prevLevel;
            } else if (gSavedBallLevel != LEVEL_WAYROOM) {
                gSavedBallLevel = -1;
            }
            break;
        case EXIT_PORTAL_FEAR:
            gGameState[0].mode = GAME_MODE_TO_WAYROOM;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].prevWorld = gGameState[0].world;
            gGameState[0].level = LEVEL_WAYROOM;
            gGameState[0].world = WORLD_FEAR;
            if (gBall.owner != &gPlayerActor && gBallInactive == 0) {
                gSavedBallPos = gBall.pos;
                gSavedBallLevel = gGameState[0].prevLevel;
            } else if (gSavedBallLevel != LEVEL_WAYROOM) {
                gSavedBallLevel = -1;
            }
            break;
        case EXIT_PORTAL_SPACE:
            gGameState[0].mode = GAME_MODE_TO_WAYROOM;
            gGameState[0].prevLevel = gGameState[0].level;
            gGameState[0].prevWorld = gGameState[0].world;
            gGameState[0].level = LEVEL_WAYROOM;
            gGameState[0].world = WORLD_SPACE;
            if (gBall.owner != &gPlayerActor && gBallInactive == 0) {
                gSavedBallPos = gBall.pos;
                gSavedBallLevel = gGameState[0].prevLevel;
            } else if (gSavedBallLevel != LEVEL_WAYROOM) {
                gSavedBallLevel = -1;
            }
            break;
        }
        if (gGameState[0].level >= LEVEL_FLYTHRU && gGameState[0].level <= LEVEL_FLYTHRU2) {
            gGameState[0].mode = GAME_MODE_MENU;
            gMenuState = MENU_TITLE;
            gMenuKeepBanks = 0;
            gPauseBlocked = 0;
        }
        if (gGameState[0].level == LEVEL_PRESENT) {
            gGameState[0].mode = GAME_MODE_LANGUAGE;
            gModeFrames = 0;
        }
        if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_TIME_TRIAL && gGameState[0].exitReason != EXIT_QUIT && gGameState[0].exitReason != EXIT_RESTART) {
            gScreenTick = 0;
            gModeFrames = 0;
            if ((gGameState[0].exitFlags & EXIT_FLAG_COUNTS) &&
                sLevelTime < gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].score) {
                gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].score = sLevelTime;
                gGameState[0].mode = GAME_MODE_MENU;
                gMenuState = MENU_NAME;
                gMenuStep = 0;
                gModeFrames = 0;
                gScreenTick = 0;
                musicPlay(0x19);
            } else {
                initLevelSystems();
                gGameState[0].mode = GAME_MODE_TIME_TRIAL;
                loadLevel(LEVEL_HUB_2);
            }
        }
    }
}


/* A level exit, called every frame for a moving object whose unk18 (its
 * kind, the ExitReason it requests) is non-zero. In GAME_MODE_LEVEL only: on
 * odd frames kinds 1 and 3 (and anything on LEVEL_ASSAULT_COURSE) throw two
 * sparks off a point circling the object;
 * `pos` is the player's position or the ball's, by kind and level; then, by
 * kind: 3 is the ball's goal (the ball has to be resting on the object),
 * 6..12 and the hub levels end the level when `pos` is within act.unk30 of
 * the object, the rest start the warp (a ten-thousand-tick lock, the player
 * turned to face away from the camera). The tail drops the ball out of the
 * world (y = -5000) when it reaches an exit of kind 6..12 without the
 * player.
 * What the ROM decided: notes/matching/game.md. */
void levelExitObjUpdate(Plat *o) {
    Vec3f spark;
    Vec3f at;
    Vec3f *pos;

    if (gGameState[0].mode != GAME_MODE_LEVEL) {
        return;
    }
    if (gModeFrames & 1) {
        if (o->exitKind == EXIT_LEVEL_DONE || o->exitKind == EXIT_WORLD_DONE || gGameState[0].level == LEVEL_ASSAULT_COURSE) {
            spark.x = 2.0f;
            spark.y = 12.0f;
            spark.z = 0.0f;
            vec3RotateY(&spark, &spark, sExitSparkAngle);
            sExitSparkAngle += sExitSparkStep;
            vecXZAddScaled(&at, &o->act.pos, &spark, 9.0f);
            at.y = o->act.pos.y + 4.0f;
            colourPuffSpawn(&at, &spark, 1.0f);
            vecXZNegate(&spark);
            vecXZAddScaled(&at, &o->act.pos, &spark, 9.0f);
            at.y = o->act.pos.y + 4.0f;
            colourPuffSpawn(&at, &spark, 1.0f);
        }
    }
    if (gBallInactive == 0 && gGameState[0].world == WORLD_HUB && gGameState[0].level != LEVEL_CAVE && gGameState[0].level != LEVEL_ASSAULT_COURSE &&
        gSaveSlots[gSaveSlotIndex].hubLevelEarned != gSaveSlots[gSaveSlotIndex].hubLevel && o->exitKind != EXIT_TO_CAVE && o->exitKind != EXIT_TO_ASSAULT_COURSE &&
        gGameState[0].worldDone[o->exitKind - 5] == 0) {
        return;
    }
    if (o->exitKind == EXIT_TO_CAVE || o->exitKind == EXIT_TO_ASSAULT_COURSE || o->exitKind == EXIT_PORTAL_ATLANTIS || o->exitKind == EXIT_PORTAL_PIRATES || o->exitKind == EXIT_PORTAL_CARNIVAL ||
        o->exitKind == EXIT_PORTAL_PREHIST || o->exitKind == EXIT_PORTAL_FEAR || o->exitKind == EXIT_PORTAL_SPACE ||
        (o->exitKind == EXIT_TO_HUB && gGameState[0].level != LEVEL_ASSAULT_COURSE) || gGameState[0].level == LEVEL_WAYROOM ||
        gGameState[0].level == LEVEL_ATLANTIS_BONUS || gGameState[0].level == LEVEL_ATLANTIS_3 || gGameState[0].level == LEVEL_CARNIVAL_1) {
        pos = &gPlayerActor.pos;
    } else {
        pos = &gBall.pos;
    }
    if (o->exitKind == EXIT_WORLD_DONE) {
        if (gBall.col->plats[0] == o && playerHoldsBall() != 0) {
            playerLockInput(500);
            gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
            if (gWarpTimer == 0 && (gGameState[0].exitFlags & EXIT_FLAG_PENDING) == 0) {
                if (gPlayerActor.stats->state != PLAYER_STATE_BALL) {
                    playerSetState(PLAYER_STATE_BALL);
                    gBallState.unk160 = 0;
                }
                gCamera.mode = 1;
                gCamera.glideTo = gCamEye.pos;
                gWarpTimer = 60;
                o->path->wait = 30;
                sfxPlayAt(randInt(4) + 0x10D, &gPlayerActor.pos, 100, 0x80);
                sfxPlayAt(SFX_LEVEL_EXIT, &gPlayerActor.pos, 100, 0x82);
                gGameState[0].exitObj = o;
            }
        }
    } else if (gGameState[0].level == LEVEL_WAYROOM || gGameState[0].level == LEVEL_CAVE || o->exitKind == EXIT_TO_CAVE || o->exitKind == EXIT_PORTAL_ATLANTIS ||
               o->exitKind == EXIT_PORTAL_CARNIVAL || o->exitKind == EXIT_PORTAL_PIRATES || o->exitKind == EXIT_PORTAL_PREHIST || o->exitKind == EXIT_PORTAL_FEAR || o->exitKind == EXIT_PORTAL_SPACE ||
               gGameState[0].level == LEVEL_ATLANTIS_3 || gGameState[0].level == LEVEL_CARNIVAL_1) {
        if ((gGameState[0].exitFlags & EXIT_FLAG_PENDING) == 0 && vec3Dist(pos, &o->act.pos) < o->act.radius) {
            if (gGameState[0].level == LEVEL_ATLANTIS_3 || gGameState[0].level == LEVEL_CARNIVAL_1) {
                if (sExitDelay == 0) {
                    sExitDelay = 50;
                    musicPlay(gGameState[0].world * 4 + 0x20 + randInt(2));
                    gGameState[0].exitReason = o->exitKind;
                }
            } else {
                levelExitRequest(o->exitKind, 1, 1);
            }
        }
    } else if (gExitWalkTimer == 0 && (gGameState[0].exitFlags & EXIT_FLAG_PENDING) == 0 &&
               vec3Dist(pos, &o->act.pos) < o->act.radius) {
        if (o->exitKind == EXIT_TO_ASSAULT_COURSE || gGameState[0].level == LEVEL_WAYROOM || gGameState[0].level == LEVEL_ATLANTIS_BONUS ||
            (o->exitKind == EXIT_TO_HUB && (gSaveSlots[gSaveSlotIndex].hubLevel == gSaveSlots[gSaveSlotIndex].hubLevelEarned || gBallInactive != 0)) ||
            (o->exitKind != EXIT_TO_HUB && (playerHoldsBall() != 0 || gBall.owner == &gPlayerActor))) {
            if ((o->exitKind == EXIT_LEVEL_DONE || gGameState[0].level == LEVEL_ASSAULT_COURSE) && gGameState[0].level != LEVEL_SPACE_BOSS_1 &&
                gGameState[0].level != LEVEL_ATLANTIS_3 && gGameState[0].level != LEVEL_CARNIVAL_1) {
                if (gGameState[0].level != LEVEL_ASSAULT_COURSE || playerHoldsBall() != 0 || gBall.owner == &gPlayerActor) {
                    sfxPlayAt(randInt(4) + 0x10D, &gPlayerActor.pos, 100, 0x80);
                    gExitWalkTimer = 10000;
                    powerUpEnd(POWERUP_HERCULES);
                    gGameState[0].exitObj = o;
                    playerLockInput(10000);
                    gPlayer.stateLock = 10000;
                    playerSetState(0x2B);
                    gPlayerActor.targetRot.y = angleWrap(gCamEye.rot.y + 3.141592654);
                    gBall.flags &= ~(ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
                    gGameState[0].exitReason = o->exitKind;
                }
            } else {
                levelExitRequest(o->exitKind, 1, 1);
            }
        }
    }
    if (gBall.owner != &gPlayerActor && playerHoldsBall() == 0) {
        if ((o->exitKind == EXIT_TO_CAVE || o->exitKind == EXIT_PORTAL_ATLANTIS || o->exitKind == EXIT_PORTAL_CARNIVAL || o->exitKind == EXIT_PORTAL_PIRATES || o->exitKind == EXIT_PORTAL_PREHIST ||
             o->exitKind == EXIT_PORTAL_FEAR || o->exitKind == EXIT_PORTAL_SPACE) &&
            (gGameState[0].exitFlags & EXIT_FLAG_PENDING) == 0 && gBallInactive != 2 &&
            vec3Dist(&gBall.pos, &o->act.pos) < o->act.radius) {
            pclSpawn(PCL_POPB, &gBall.pos, &gVec3Zero, 0, 0);
            pclBurst(&gBall.pos, 5, PCL_STAR);
            gBall.pos.x = 0.0f;
            gBall.pos.y = -5000.0f;
            gBall.pos.z = 0.0f;
            gBallInactive = 2;
            if (o->exitKind == EXIT_TO_CAVE) {
                gSavedBallLevel = LEVEL_CAVE;
            } else {
                gSavedBallLevel = o->exitKind + 0x24;
            }
        }
    }
}

/* Maps a level onto its world (7 for the intro and the outro).
 * What the ROM decided: notes/matching/game.md. */
static s32 levelGetWorld(s8 level) {
    if ((level >= LEVEL_HUB_1 && level <= LEVEL_ASSAULT_COURSE) || level == LEVEL_FLYTHRU) {
        return WORLD_HUB;
    }
    if (level == LEVEL_FLYTHRU2) {
        return WORLD_HUB;
    }
    if (level >= LEVEL_ATLANTIS_1 && level <= LEVEL_ATLANTIS_BONUS) {
        return WORLD_ATLANTIS;
    }
    if (level >= LEVEL_CARNIVAL_1 && level <= LEVEL_CARNIVAL_BONUS) {
        return WORLD_CARNIVAL;
    }
    if (level >= LEVEL_PIRATES_1 && level <= LEVEL_PIRATES_BONUS) {
        return WORLD_PIRATES;
    }
    if (level >= LEVEL_PREHIST_1 && level <= LEVEL_PREHIST_BONUS) {
        return WORLD_PREHIST;
    }
    if (level >= LEVEL_FEAR_1 && level <= LEVEL_FEAR_BONUS) {
        return WORLD_FEAR;
    }
    if (level == LEVEL_WAYROOM) {
        return gGameState[0].world;
    }
    return (level < LEVEL_INTRO) ? WORLD_SPACE : 7;
}

/* Whether the current game mode has a level loaded.
 * What the ROM decided: notes/matching/game.md. */
s32 gameModeHasWorld(void) {
    s32 ret;

    if (gGameState[0].mode == GAME_MODE_MENU) {
        ret = 0;
    } else if (gGameState[0].mode == GAME_MODE_LEVEL_SELECT) {
        ret = 0;
    } else if (gGameState[0].mode == 3) {
        ret = 0;
    } else if (gGameState[0].mode == GAME_MODE_END_OF_LEVEL) {
        ret = 0;
    } else if (gGameState[0].mode == 11) {
        ret = 0;
    } else {
        ret = gGameState[0].mode != GAME_MODE_ERROR;
    }
    return ret;
}

/* The title screen's camera: the eye along two sine paths, turning about y.
 * What the ROM decided: notes/matching/game.md. */
void menuCameraUpdate(void) {
    sMenuCamEye.x = 0.0f;
    sMenuCamEye.y = sinf(sMenuCamAngle * 3.0f) * 300.0f + 400.0f;
    sMenuCamEye.z = sinf(sMenuCamAngle * 2.4) * 400.0f + 1000.0f;
    vec3RotateY(&sMenuCamEye, &sMenuCamEye, sMenuCamAngle);
    sMenuCamLook.x = sMenuCamLook.z = 0.0f;
    sMenuCamLook.y = sinf(sMenuCamAngle) * 400.0f + 400.0f;
    sMenuCamAngle += 0.005;
    camFixedShot(sMenuCamEye.x, sMenuCamEye.y, sMenuCamEye.z, &sMenuCamLook,
                  &gVec3Zero, 5, 0);
}

/* The front-end screens' camera: a fixed eye and look-at point turning about y.
 * What the ROM decided: notes/matching/game.md. */
void menuCameraOrbitUpdate(void) {
    sMenuOrbitEyeBase.y = sMenuOrbitEyeBase.y + sinf(sMenuOrbitAngle * 2.4);
    vec3RotateY(&sMenuOrbitEye, &sMenuOrbitEyeBase, sMenuOrbitAngle);
    vec3RotateY(&sMenuOrbitLook, &sMenuOrbitLookBase, sMenuOrbitAngle);
    sMenuOrbitAngle = sMenuOrbitAngle + 0.005;
    camFixedShot(sMenuOrbitEye.x, sMenuOrbitEye.y, sMenuOrbitEye.z, &sMenuOrbitLook, &gVec3Zero, 5, 0);
}

/* The game-over flyby: on LEVEL_SPACE_BOSS_2 the player's ship breaks up
 * first; then "GAME" and "OVER" fly in from the top and the bottom and
 * bounce, and a press or tick 100 goes to the front end.
 * What the ROM decided: notes/matching/game.md. */
void gameOverUpdate(void) {
    Bullet *bullet;
    f32 speed;

    if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
        if (gGameOverTick == 1) {
            fgObjsFree();
            gWorldFrozen = 0;
            cameoStart(2);
            gPlayerActor.alpha = 100;
            D_80299960 = 200;
        } else if (gGameOverTick < 20) {
            gPlayerActor.pos.x = randInt(21) - 10;
            gPlayerActor.pos.y = randInt(21) + 240;
            gPlayerActor.pos.z = randInt(21) - 10;
            gGameOverTick++;
            return;
        } else if (gGameOverTick == 20) {
            gPlayerActor.alpha = 0;
            bullet = bulletNew(BULLET_BOMB);
            bullet->act.pos = gPlayerActor.pos;
            bullet->act.orient = gQuatIdentity;
            bullet->act.timer = gBombBlastFrames;
            bulletLink(bullet);
        } else if (gGameOverTick < 40) {
            gGameOverTick++;
            return;
        }
    }
    if (gGameOverTick == 1) {
        musicPlay(gGameState[0].world * 4 + 30 + randInt(2));
        textSetFont(TEXT_FONT_BIG);
        sGameOverText[0] = (TextEntry *)textPrint(160, -32, 0xFF, 0xFF, 0xFF, 0xFF,
                                      1.0f, 1.0f, 0, gMsgGame[gGameState[0].language], TEXT_ALIGN_CENTER);
        sGameOverText[1] = (TextEntry *)textPrint(160, 288, 0xFF, 0xFF, 0xFF, 0xFF,
                                      1.0f, 1.0f, 0, gMsgOver[gGameState[0].language], TEXT_ALIGN_CENTER);
        sGameOverSpeed = 0.0f;
        sGameOverY[0] = -32.0f;
        sGameOverY[1] = 288.0f;
        hiScoreInsert(gPlayerStats[PSTAT_SCORE]);
    }
    speed = sGameOverSpeed + 1.5;
    sGameOverY[0] = sGameOverY[0] + speed;
    sGameOverY[1] = sGameOverY[1] - speed;
    sGameOverText[0]->y = sGameOverY[0];
    sGameOverText[1]->y = sGameOverY[1];
    sGameOverSpeed = speed;
    gGameOverTick++;
    if (sGameOverY[0] + speed >= 104.0f) {
        if (speed > 0.0f) {
            sGameOverText[0]->y = 104;
            sGameOverY[0] = 104.0f;
            sGameOverText[1]->y = 120;
            sGameOverY[1] = 120.0f;
            if (speed < 5.0f) {
                sGameOverSpeed = 0.0f;
            } else {
                sGameOverSpeed = -speed * 0.7;
            }
        }
    }
    if ((sGameOverHoldOff == 0 && gPads[gPadPort].pressed[PAD_A] != 0 && gGameOverTick >= 20) ||
        gGameOverTick == 100) {
        sGameOverHoldOff = 200;
        screenFadeOut();
        gGameState[0].exitFlags |= EXIT_FLAG_PENDING;
    }
    if (screenFadeIsOut() != 0) {
        gGameOverTick = 0;
        sGameOverHoldOff = 0;
        gWorldFrozen = 0;
        gFog.r = gFog.g = gFog.b = 0;
        gGameState[0].fade = 300;
        sndStopAll(SND_MASK_SOUNDS, 1);
        while (sndCountPlaying(SND_MASK_SOUNDS) != 0) {
        }
        freeLevel2(1);
        freeScn();
        gGameState[0].mode = GAME_MODE_MENU;
    }
}


/* What caveUpdate reaches: D_8029F458's record, whose two words are copied
 * through gCballTexWord and gCballPalWord every frame, and the ball's carry speed. */
typedef struct Unk8029F458 {
    /* 0x00 */ u8  pad00[0x1C];
#ifdef GLOVER_PORT
    u8 *pixels;
    u8 *palette;
#else
    /* 0x1C */ s32 pixels;
    /* 0x20 */ s32 palette;
#endif
} Unk8029F458;

#ifdef GLOVER_PORT
/* Splat's D_8029F458 is &gBallTextures[6]. */
#define D_8029F458 ((Unk8029F458 *)gBallTextures[6])
#else
extern Unk8029F458 *D_8029F458;
#endif
static f32     sCaveBallSpeed;

/* LEVEL_CAVE's frame (levelTransition). With all seven crystals in (slot unk13 == 7)
 * the platforms rise in turn, drift to (0, 70, 925) and on past z = 1200,
 * where the seventh ends the game mode. Otherwise the platforms already up
 * pulse, and while the slot has a crystal to place (unk13 < unk12) the ball
 * is taken from the player (step 0), carried under the next platform with
 * two bolts a frame crackling from platform 10 (step 1), and on arrival
 * either the player is turned to watch (step 2) or the ball is put away and
 * the platform counted (step 3 -> 0).
 * What the ROM decided: notes/matching/game.md. */
static void caveUpdate(void) {
    Vec3f dir;
    Vec3f to;
    s32 i;
    s16 n;
    Plat *p;
    s16 r;
    s16 g;
    s16 b;
    f32 len;

    if (gModeFrames == 1) {
        sEndingTick = 0;
        gPlayerActor.rot.y = gPlayerActor.targetRot.y = 3.141592654f;
    }
    ballTextureMixKind(BALL_KIND_CBALL);
    ballBlendPalette(BALL_KIND_CBALL, BALL_KIND_NORMAL, 1.0f);
    *gCballTexWord = D_8029F458->pixels;
    *gCballPalWord = D_8029F458->palette;
    if (gPlayerActor.anim->seg == 0x17) {
        actorSteerAngle(&gPlayerActor, STEER_HALF);
        eulerToQuat(&gPlayerActor.orient, &gPlayerActor.rot.x);
    }
    if (gSaveSlots[gSaveSlotIndex].hubLevel == 7) {
        if (sEndingTick == 0) {
            cameoStart(0);
            gCamDist = 150;
        }
        sEndingTick++;
        playerLockInput(2);
        for (i = 1; i < 8; i++) {
            n = (sEndingTick - (i - 1) * 10 < 0) ? 0 : sEndingTick - (i - 1) * 10;
            if (n != 0) {
                p = platFind(i);
                if (p->act.pos.y < 30.0f) {
                    p->act.pos.y += 1.0f;
                } else if (p->act.pos.z > 1200.0f) {
                    p->maxSpeed = 0.0f;
                    p->act.vel.x = p->act.vel.y = p->act.vel.z = 0.0f;
                    if (i == 7) {
                        levelExitRequest(EXIT_TO_OUTRO, 1, 1);
                        return;
                    }
                } else if (p->act.pos.z < 925.0f) {
                    p->maxSpeed = 20.0f;
                    to.x = 0.0f;
                    to.y = 70.0f;
                    to.z = 925.0f;
                    VSUB(&dir, &to, &p->act.pos);
                    vec3Normalize(&dir);
                    vec3AccScaled(&p->act.vel, &dir, 0.5f);
                }
                p->act.rot.y += n / 200.0f;
                eulerToQuat(&p->act.orient, &p->act.rot.x);
                polysFromMesh(p->act.model->root->mesh, &p->act.pos, p->act.planes, &p->act.scale, &p->act.orient, 1);
            }
        }
    } else {
        sEndingTick = 0;
    }
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_CBALL)] != 0) {
        gPlayerStats[PSTAT_POWERUP(POWERUP_CBALL)] = 2;
    }
    if (sCaveBoltSfx.handle != 0) {
        sfxSlotUpdate(&sCaveBoltSfx);
    }
    if (gModeFrames == 1) {
        sCavePlatsUp = gSaveSlots[gSaveSlotIndex].hubLevel;
        sCaveBoltSfx.handle = 0;
        gGameState[0].caveStep = 0;
    }
    for (i = 0; i < sCavePlatsUp; i++) {
        platFind(i + 1)->act.alpha = sineWave(5.0f, i * 10, gModeFrames) * 30.0f + 110.0f;
    }
    if (gSaveSlots[gSaveSlotIndex].hubLevel < gSaveSlots[gSaveSlotIndex].hubLevelEarned) {
        if (gBall.pos.z < 500.0f || gModeFrames >= 0x47) {
            if (gBallInactive == 0) {
                if (gGameState[0].caveStep == 0) {
                    gGameState[0].caveStep = 1;
                    gBall.flags &= ~(ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
                    gBall.col->onGround = 0;
                    gBall.col->planes[0] = 0;
                    if (gBall.owner == &gPlayerActor) {
                        playerSetState(9);
                    }
                    gBall.owner = &gPlayerActor;
                    gPlayer.letGoFrames = 0;
                    gBallState.ownerTimer = 0;
                } else {
                    playerLockInput(2000);
                    if (gSaveSlots[gSaveSlotIndex].hubLevel != gSaveSlots[gSaveSlotIndex].hubLevelEarned && randInt(10) < 8) {
                        dir.x = 25.0f;
                        dir.y = 0.0f;
                        dir.z = 0.0f;
                        vec3RotateY(&dir, &dir, platFind(10)->spin->angle.y);
                        if (sCaveBoltSfx.handle == 0) {
                            sfxSlotStart(&sCaveBoltSfx, 0x3C, 100, &gVec3Zero, 0x80);
                        } else {
                            sCaveBoltSfx.level = 100;
                        }
                        r = randInt(0xA0) + 0x28;
                        g = randInt(0x78) + 0xC3;
                        b = randInt(0xA0) + 0x28;
                        r = MIN(MAX(r, 0), 255);
                        g = MIN(MAX(g, 0), 255);
                        b = MIN(MAX(b, 0), 255);
                        to.x = dir.x + platFind(10)->act.pos.x;
                        to.y = dir.y + platFind(10)->act.pos.y;
                        to.z = dir.z + platFind(10)->act.pos.z;
                        ribbonQueue(&to, &gBall.pos, r, g, b, 8, 1, 6, 0.5f, 1.0f);
                        r = randInt(0xA0) + 0x28;
                        g = randInt(0x78) + 0xC3;
                        b = randInt(0xA0) + 0x28;
                        r = MIN(MAX(r, 0), 255);
                        g = MIN(MAX(g, 0), 255);
                        b = MIN(MAX(b, 0), 255);
                        to.x = platFind(10)->act.pos.x - dir.x;
                        to.y = platFind(10)->act.pos.y - dir.y;
                        to.z = platFind(10)->act.pos.z - dir.z;
                        ribbonQueue(&to, &gBall.pos, r, g, b, 8, 1, 6, 0.5f, 1.0f);
                    } else if (sCaveBoltSfx.handle != 0) {
                        sCaveBoltSfx.level -= 5;
                        if (sCaveBoltSfx.level <= 0) {
                            sfxSlotStop(&sCaveBoltSfx);
                        }
                    }
                    vecXZCopy(&dir, &platFind(gSaveSlots[gSaveSlotIndex].hubLevelEarned)->act.pos);
                    if (gGameState[0].caveStep == 1) {
                        dir.y = 50.0f;
                    } else {
                        dir.y = -30.0f;
                    }
                    VSUB(&gBall.vel, &dir, &gBall.pos);
                    len = VEC_LEN(&gBall.vel);
                    if (len > sCaveBallSpeed) {
                        VSCALE(&gBall.vel, sCaveBallSpeed / len);
                    } else {
                        gGameState[0].caveStep++;
                        if (gGameState[0].caveStep == 2) {
                            sfxPlayAt(randInt(4) + 0x10D, &gPlayerActor.pos, 100, 0x80);
                            animPlay(&gPlayerActor, 0x17, 0, 0, 0);
                            gPlayerActor.targetRot.y = angleWrap(gCamEye.rot.y - 1.570796327);
                            gPlayerActor.stats->state = PLAYER_STATE_SCRIPTED;
                            gPlayer.stateLock = 0x3FF;
                            playerLockInput(20);
                            gBall.pos = dir;
                            sfxPlayAt(0x61, &gBall.pos, 100, 0x80);
                            powerUpStart(POWERUP_CBALL, 2);
                            screenFadeSet(0, 0xC8, 0, 0x118, -30);
                            gBall.flags &= ~(ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
                        } else {
                            gBall.pos = dir;
                            gGameState[0].caveStep = 0;
                            gSaveSlots[gSaveSlotIndex].hubLevel++;
                            gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
                            gBall.col->spheres[0].targetRadius *= 2.0f;
                            gBallTaken = 0;
                            gBall.pos.x = 0.0f;
                            gBall.pos.y = -5000.0f;
                            gBall.pos.z = 300.0f;
                            gBall.owner = NULL;
                            p = platFind(gSaveSlots[gSaveSlotIndex].hubLevel);
                            p->act.pos.y = -30.0f;
                            gBallStart = gBall.pos;
                            gBallInactive = 2;
                            sCavePlatsUp++;
                            polysFromMesh(p->act.model->root->mesh, &p->act.pos, p->act.planes, &p->act.scale, &p->act.orient, 1);
                            gPlayer.inputLock = 1;
                        }
                    }
                }
            }
        }
    } else if (sCaveBoltSfx.handle != 0) {
        sCaveBoltSfx.level -= 5;
        if (sCaveBoltSfx.level <= 0) {
            sfxSlotStop(&sCaveBoltSfx);
        }
    }
}

/* The pause menu's state (pauseMenuUpdate). sPauseTick is its clock: 0
 * builds it, 1..5 the two panels grow in, 6..11 the text fades up, then it
 * holds at 100; 1000 is "closing" and 1012 puts everything away.
 * sPauseLines lists the lines the menu has this time (0 always first, 3
 * always last, 1 and 2 as sPauseLineOn allows). gMsgPauseMenu is five rows of
 * three languages. */
/* sPauseLines[]: the menu's lines, numbered as gMsgPauseMenu's rows (the
 * label each prints; line 1 prints MSG_PAUSE_RESTART in a time trial, line
 * 2 TIME TRIAL), and what A does on each. */
enum PauseLine {
    PAUSE_LINE_CONTINUE,    /* closes the menu */
    PAUSE_LINE_CHECKPOINT,  /* back to the chosen checkpoint; a time trial restarts (EXIT_RESTART) */
    PAUSE_LINE_CASTLE,      /* EXIT_TO_HUB */
    PAUSE_LINE_QUIT         /* EXIT_QUIT */
};
/* sPausePrompt: the yes/no prompt the last three lines ask through. A
 * acts on YES and closes the prompt on NO; the stick moves between them,
 * and the one not chosen (sPausePromptL is DEBRIS_YES, sPausePromptR
 * DEBRIS_NO) is moved off screen. */
enum PausePrompt {
    PAUSE_PROMPT_NONE,
    PAUSE_PROMPT_YES,
    PAUSE_PROMPT_NO
};
static u8     sPauseAlpha;
static u8     sPauseCursor;
static u8     sPauseStickHeld;
static u8     sPausePrompt;
static ScreenDebris  *sPausePromptL;
static ScreenDebris  *sPausePromptR;
static s32    sPauseTick;
static f32    D_801E7660;


/* Every frame: the two volumes, then the pause menu if it is up.
 *
 * While the menu is up (or gGameState[0].exitFlags bit 0) both volumes decay by a
 * tenth a frame; otherwise they ease a tenth of the way to what the options
 * ask for. The menu: build the list on tick 0, let a controller event or B
 * close it, left/right pick a platform on line 1, draw the title and the
 * lines (the one under the cursor at full size and flashing), A acts on the
 * cursor's line -- three of them through a yes/no prompt -- then run the
 * clock and the cursor.
 * What the ROM decided: notes/matching/game.md. */
void pauseMenuUpdate(void) {
    char buf[24];
    Plat *p;
    s32 i;
    s32 row;
    s32 sfxTarget;
    s32 musicTarget;
    s16 y;
    u8 alpha;

    if (gWorldFrozen != 0 || (gGameState[0].exitFlags & EXIT_FLAG_PENDING)) {
        if (gTimeUpTimer == 0 && gTipOpen == 0 && gGameOverTick == 0 &&
            (gSaveSlots[gSaveSlotIndex].difficulty != DIFFICULTY_TIME_TRIAL || gClock != 0)) {
            gMusicVolumeNow *= 0.9;
        }
        gSfxVolumeNow *= 0.9;
        sndSetMasterVolume(SND_MASK_MUSIC, gMusicVolumeNow);
        sfxApplyVolume();
    } else {
        sfxTarget = gSfxVolume * 0x7FFF / 160;
        musicTarget = gMusicVolume * 0x7FFF / 160;
        gSfxVolumeNow += (sfxTarget - gSfxVolumeNow) * 0.1;
        gMusicVolumeNow += (musicTarget - gMusicVolumeNow) * 0.1;
        sndSetMasterVolume(SND_MASK_MUSIC, gMusicVolumeNow);
        sndSetMasterVolume(SND_MASK_SOUNDS, gSfxVolumeNow);
    }
    if (gPaused == 0) {
        return;
    }
    textSetFont(TEXT_FONT_HELP);
    if (sPausePromptL != NULL) {
        debrisUpdate(sPausePromptL);
    }
    if (sPausePromptR != NULL) {
        debrisUpdate(sPausePromptR);
    }
    if (sPauseTick == 0) {
        memFill(gCheatCode, 0xFF, 8);
        gCheatCodeLen = 0;
        sPausePromptR = NULL;
        sPausePromptL = NULL;
        sPauseLineCount = 1;
        sPauseLines[0] = PAUSE_LINE_CONTINUE;
        if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_TIME_TRIAL ||
            (gGameState[0].level != LEVEL_ATLANTIS_BOSS && gGameState[0].level != LEVEL_CARNIVAL_BOSS && gGameState[0].level != LEVEL_PIRATES_BOSS &&
             gGameState[0].level != LEVEL_PREHIST_BOSS && gGameState[0].level != LEVEL_FEAR_BOSS && gGameState[0].cameoActive == 0 &&
             gGameState[0].level != LEVEL_ATLANTIS_BONUS && gGameState[0].level != LEVEL_CARNIVAL_BONUS && gGameState[0].level != LEVEL_PIRATES_BONUS &&
             gGameState[0].level != LEVEL_PREHIST_BONUS && gGameState[0].level != LEVEL_FEAR_BONUS && gGameState[0].level != LEVEL_SPACE_BONUS &&
             (gPlayerActor.col->onGround != 0 || gBall.owner == &gPlayerActor) &&
             gPlayer.deathTimer == 0 && gBallState.lostTimer == 0 &&
             (gBallInactive != 0 || gBall.col->onGround != 0 ||
              ((gBall.flags & 0x200000) && gBall.stats->waterState != WATER_OUT)))) {
            sPauseLineOn[0] = 1;
            sPauseLines[sPauseLineCount++] = PAUSE_LINE_CHECKPOINT;
        } else {
            sPauseLineOn[0] = 0;
        }
        if (gPracticeMode == 0 && (gGameState[0].level < LEVEL_HUB_1 || gGameState[0].level >= LEVEL_CAVE)) {
            sPauseLineOn[1] = 1;
            sPauseLines[sPauseLineCount++] = PAUSE_LINE_CASTLE;
        } else {
            sPauseLineOn[1] = 0;
        }
        sPauseLines[sPauseLineCount++] = PAUSE_LINE_QUIT;
        switch (sPauseLineCount) {
        case 2:
            sPauseTitleY = 90;
            break;
        case 3:
            sPauseTitleY = 80;
            break;
        case 4:
            sPauseTitleY = 70;
            break;
        }
        sPausePrompt = PAUSE_PROMPT_NONE;
        gWorldFrozen = 1;
        sPauseCursor = 0;
        gTipPaneSpr.x = gTipPaneSpr.y = gTipPicSpr.x = gTipPicSpr.y = 0.0f;
        screenSprLink(&gTipPaneSpr);
        gTipPicSpr.scaleX = 0;
        gTipPicSpr.scaleY = 0;
        gTipPaneSpr.scaleX = 0;
        gTipPaneSpr.scaleY = 0;
        gTipPaneSpr.a = 200;
        gTipPaneSpr.r = 0;
        gTipPaneSpr.g = 200;
        gTipPaneSpr.b = 0;
        sPauseAlpha = 0;
        sPauseCheckpointCount = 0;
        D_801E7660 = 0.5f;
        for (p = gPlatList.sentinel.next; p != &gPlatList.sentinel; p = p->next) {
            if (p->rest != NULL && (p->rest->armed == 0 || (gCheatsOn & CHEAT_BIT(CHEAT_CHECKPOINTS)))) {
                if (gPlayer.restPlat == p) {
                    sPauseCheckpoint = sPauseCheckpointCount;
                }
                sPauseCheckpointCount++;
            }
        }
        sPauseRepeat = 0;
        sPauseCheckpointPlat = gPlayer.restPlat;
    }
    if (sPauseTick > 6 && sPauseTick < 1000 && levelIsBonus() == 0 && gGameState[0].level != LEVEL_SPACE_BOSS_2 &&
        cheatEnterUpdate() != 0) {
        sPauseTick = 1000;
        if (sPausePromptL != NULL) {
            sPausePromptL->flags &= ~DEBRIS_KEEP;
        }
        if (sPausePromptR != NULL) {
            sPausePromptR->flags &= ~DEBRIS_KEEP;
        }
        sPausePrompt = PAUSE_PROMPT_NONE;
    }
    if (sPauseRepeat == 0) {
        if (sPauseCursor == 1 && sPauseCheckpointCount >= 2 && gSaveSlots[gSaveSlotIndex].difficulty != DIFFICULTY_TIME_TRIAL) {
            if (gPads[gPadPort].stickX >= 40) {
                sfxPlay(0xB4, 100, 0x80, 0x80);
                sPauseCheckpoint = (sPauseCheckpoint + 1) % sPauseCheckpointCount;
                sPauseRepeat = 5;
                p = &gPlatList.sentinel;
                for (i = 0; i < sPauseCheckpoint + 1; i++) {
                    for (p = p->next; p != &gPlatList.sentinel; p = p->next) {
                        if (p->rest != NULL && (p->rest->armed == 0 || (gCheatsOn & CHEAT_BIT(CHEAT_CHECKPOINTS)))) {
                            break;
                        }
                    }
                }
                sPauseCheckpointPlat = p;
            }
            if (gPads[gPadPort].stickX < -39) {
                sfxPlay(0xB4, 100, 0x80, 0x80);
                sPauseCheckpoint = (sPauseCheckpoint + sPauseCheckpointCount - 1) % sPauseCheckpointCount;
                sPauseRepeat = 5;
                p = &gPlatList.sentinel;
                for (i = 0; i < sPauseCheckpoint + 1; i++) {
                    for (p = p->next; p != &gPlatList.sentinel; p = p->next) {
                        if (p->rest != NULL && (p->rest->armed == 0 || (gCheatsOn & CHEAT_BIT(CHEAT_CHECKPOINTS)))) {
                            break;
                        }
                    }
                }
                sPauseCheckpointPlat = p;
            }
        }
    }
    if (sPauseRepeat > 0) {
        sPauseRepeat--;
    }
    if (sPauseTick < 6) {
        gTipPicSpr.x += 26.0f;
        gTipPicSpr.y += 18.0f;
        gTipPicSpr.scaleX += 0xE9;
        gTipPicSpr.scaleY += (sPauseLineCount * 0x80 + 0x200) / 6;
        gTipPaneSpr.x += 26.0f;
        gTipPaneSpr.y += 18.0f;
        gTipPaneSpr.scaleX += 0x3A5;
        gTipPaneSpr.scaleY += (sPauseLineCount * 0x80 + 0x200) * 4 / 6;
    } else if (sPauseTick < 12) {
        sPauseAlpha += 0x2A;
        gTipPicSpr.x = 160.0f;
        gTipPicSpr.y = 110.0f;
        gTipPicSpr.scaleX = 0x578;
        gTipPicSpr.scaleY = sPauseLineCount * 0x80 + 0x200;
        gTipPaneSpr.x = 160.0f;
        gTipPaneSpr.y = 110.0f;
        gTipPaneSpr.scaleX = 0x15E0;
        gTipPaneSpr.scaleY = (sPauseLineCount * 0x80 + 0x200) * 4;
    }
    y = sPauseTitleY;
    textSetFont(TEXT_FONT_BIG);
    textPrint(0xA0, y, 0xFF, 0xFF, 0xFF, sPauseAlpha, 1.0f, 1.0f, TEXT_STATE_NEW, gMsgPause[gGameState[0].language], TEXT_ALIGN_CENTER);
    textSetFont(TEXT_FONT_HELP);
    y += 30;
    if (sPauseCursor == 0 && !(gModeTicks & 4)) {
        alpha = sPauseAlpha >> 1;
    } else {
        alpha = sPauseAlpha;
    }
    textPrint(0xA0, y, 0xFF, 0xFF, 0xFF, alpha, (sPauseCursor == 0) ? 1.0f : 0.8f,
                  (sPauseCursor == 0) ? 1.0f : 0.8f, TEXT_STATE_NEW, gMsgPauseMenu[MSG_PAUSE_CONTINUE][gGameState[0].language], TEXT_ALIGN_CENTER);
    y += 20;
    if (sPauseLineOn[0] != 0) {
        if (sPauseLines[sPauseCursor] == PAUSE_LINE_CHECKPOINT && !(gModeTicks & 4)) {
            alpha = sPauseAlpha >> 1;
        } else {
            alpha = sPauseAlpha;
        }
        row = (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_TIME_TRIAL) ? MSG_PAUSE_RESTART : MSG_PAUSE_CHECKPOINT;
        if (sPauseCheckpointCount >= 2 && row == MSG_PAUSE_CHECKPOINT) {
            sprintf(buf, "%s %d/%d", gMsgPauseMenu[MSG_PAUSE_CHECKPOINT][gGameState[0].language], sPauseCheckpoint + 1, sPauseCheckpointCount);
        } else {
            sprintf(buf, "%s", gMsgPauseMenu[row][gGameState[0].language]);
        }
        textPrint(0xA0, y, 0xFF, 0xFF, 0xFF, alpha, (sPauseLines[sPauseCursor] == PAUSE_LINE_CHECKPOINT) ? 1.0f : 0.8f,
                      (sPauseLines[sPauseCursor] == PAUSE_LINE_CHECKPOINT) ? 1.0f : 0.8f, TEXT_STATE_NEW, buf, TEXT_ALIGN_CENTER);
        y += 20;
    }
    if (sPauseLineOn[1] != 0) {
        if (sPauseLines[sPauseCursor] == PAUSE_LINE_CASTLE && !(gModeTicks & 4)) {
            alpha = sPauseAlpha >> 1;
        } else {
            alpha = sPauseAlpha;
        }
        if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_TIME_TRIAL) {
            textPrint(0xA0, y, 0xFF, 0xFF, 0xFF, alpha, (sPauseLines[sPauseCursor] == PAUSE_LINE_CASTLE) ? 1.0f : 0.8f,
                          (sPauseLines[sPauseCursor] == PAUSE_LINE_CASTLE) ? 1.0f : 0.8f, TEXT_STATE_NEW, gMsgDifficulty[MSG_DIFF_TIME_TRIAL][gGameState[0].language],
                          TEXT_ALIGN_CENTER);
        } else {
            textPrint(0xA0, y, 0xFF, 0xFF, 0xFF, alpha, (sPauseLines[sPauseCursor] == PAUSE_LINE_CASTLE) ? 1.0f : 0.8f,
                          (sPauseLines[sPauseCursor] == PAUSE_LINE_CASTLE) ? 1.0f : 0.8f, TEXT_STATE_NEW,
                          gMsgPauseMenu[MSG_PAUSE_CASTLE][gGameState[0].language], TEXT_ALIGN_CENTER);
        }
        y += 20;
    }
    if (sPauseLines[sPauseCursor] == PAUSE_LINE_QUIT && !(gModeTicks & 4)) {
        alpha = sPauseAlpha >> 1;
    } else {
        alpha = sPauseAlpha;
    }
    textPrint(0xA0, y, 0xFF, 0xFF, 0xFF, alpha, (sPauseLines[sPauseCursor] == PAUSE_LINE_QUIT) ? 1.0f : 0.8f,
                  (sPauseLines[sPauseCursor] == PAUSE_LINE_QUIT) ? 1.0f : 0.8f, TEXT_STATE_NEW, gMsgPauseMenu[MSG_PAUSE_QUIT][gGameState[0].language], TEXT_ALIGN_CENTER);
    if (gPads[gPadPort].pressed[PAD_START] != 0 && sPauseTick > 12 && sPauseTick < 1000) {
        sPauseTick = 1000;
        sPausePrompt = PAUSE_PROMPT_NONE;
        if (sPausePromptL != NULL) {
            sPausePromptL->flags &= ~DEBRIS_KEEP;
        }
        if (sPausePromptR != NULL) {
            sPausePromptR->flags &= ~DEBRIS_KEEP;
        }
    }
    if (gPads[gPadPort].pressed[PAD_A] != 0 && sPauseTick > 12 && sPauseTick < 1000) {
        sfxPlay(SFX_PAUSE_SELECT, 100, 0x80, 0x80);
        gPads[gPadPort].ignore[PAD_A] = 1;
        sPauseStickHeld = 0;
        gPads[gPadPort].sincePressed[PAD_A] = 99999;
        switch (sPauseLines[sPauseCursor]) {
        case PAUSE_LINE_CONTINUE:
            sPauseTick = 1000;
            break;
        case PAUSE_LINE_CHECKPOINT:
            if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_TIME_TRIAL) {
                if (sPausePrompt != PAUSE_PROMPT_NONE) {
                    if (sPausePrompt == PAUSE_PROMPT_YES) {
                        sPauseTick = 1000;
                        gPlayerStats[PSTAT_LIVES] = gDifficulties[gSaveSlots[gSaveSlotIndex].difficulty].lives;
                        gPlayerStats[PSTAT_HEALTH] = 3;
                        levelExitRequest(EXIT_RESTART, 1, 0);
                        gGaribTotal = 0;
                        gPlayerStats[PSTAT_SCORE] = 0;
                        sPausePrompt = PAUSE_PROMPT_NONE;
                    } else {
                        sPausePrompt = PAUSE_PROMPT_NONE;
                        if (sPausePromptL != NULL) {
                            sPausePromptL->flags &= ~DEBRIS_KEEP;
                        }
                        if (sPausePromptR != NULL) {
                            sPausePromptR->flags &= ~DEBRIS_KEEP;
                        }
                    }
                } else {
                    sPausePromptL = debrisSpawn(120, y - 40, 0.0f, 0.0f, DEBRIS_YES, 1);
                    sPausePromptR = debrisSpawn(200, y - 40, 0.0f, 0.0f, DEBRIS_NO, 1);
                    sPausePrompt = PAUSE_PROMPT_YES;
                }
            } else {
                gPlayer.restPlat = sPauseCheckpointPlat;
                gPlayer.restPlat->rest->countdown = 0x41;
                if (sPauseCheckpointPlat->rest->armed != 0) {
                    sPauseCheckpointPlat->rest->camPos = sPauseCheckpointPlat->act.pos;
                    sPauseCheckpointPlat->rest->camPos.z += 100.0f;
                }
                sPauseTick = 1000;
            }
            break;
        case PAUSE_LINE_CASTLE:
            if (sPausePrompt != PAUSE_PROMPT_NONE) {
                if (sPausePrompt == PAUSE_PROMPT_YES) {
                    sPauseTick = 1000;
                    levelExitRequest(EXIT_TO_HUB, 1, 0);
                    gPlayerStats[PSTAT_HEALTH] = 3;
                    sPausePrompt = PAUSE_PROMPT_NONE;
                } else {
                    sPausePrompt = PAUSE_PROMPT_NONE;
                    if (sPausePromptL != NULL) {
                        sPausePromptL->flags &= ~DEBRIS_KEEP;
                    }
                    if (sPausePromptR != NULL) {
                        sPausePromptR->flags &= ~DEBRIS_KEEP;
                    }
                }
            } else {
                sPausePromptL = debrisSpawn(120, y - 20, 0.0f, 0.0f, DEBRIS_YES, 1);
                sPausePromptR = debrisSpawn(200, y - 20, 0.0f, 0.0f, DEBRIS_NO, 1);
                sPausePrompt = PAUSE_PROMPT_YES;
            }
            break;
        case PAUSE_LINE_QUIT:
            if (sPausePrompt != PAUSE_PROMPT_NONE) {
                if (sPausePrompt == PAUSE_PROMPT_YES) {
                    sPauseTick = 1000;
                    levelExitRequest(EXIT_QUIT, 1, 0);
                    sPauseTick = 0;
                    gPaused = 0;
                    gWorldFrozen = 0;
                    sPausePrompt = PAUSE_PROMPT_NONE;
                    gModeFrames = 0;
                    gScreenTick = 0;
                    return;
                } else {
                    sPausePrompt = PAUSE_PROMPT_NONE;
                    if (sPausePromptL != NULL) {
                        sPausePromptL->flags &= ~DEBRIS_KEEP;
                    }
                    if (sPausePromptR != NULL) {
                        sPausePromptR->flags &= ~DEBRIS_KEEP;
                    }
                }
            } else {
                sPausePromptL = debrisSpawn(100, y, 0.0f, 0.0f, DEBRIS_YES, 1);
                sPausePromptR = debrisSpawn(220, y, 0.0f, 0.0f, DEBRIS_NO, 1);
                sPausePrompt = PAUSE_PROMPT_YES;
            }
            break;
        }
    }
    if (!(sPauseTick >= 100 && sPauseTick < 1000)) {
        sPauseTick++;
    }
    if (sPauseTick >= 1000 && sPauseTick < 1007) {
        sPauseAlpha -= 0x2A;
    }
    if (sPauseTick >= 1007) {
        gTipPicSpr.x += 26.0f;
        gTipPicSpr.y += 20.0f;
        gTipPicSpr.scaleX -= 0xE9;
        gTipPicSpr.scaleY -= (sPauseLineCount * 0x80 + 0x200) / 6;
        gTipPaneSpr.x += 26.0f;
        gTipPaneSpr.y += 20.0f;
        gTipPaneSpr.scaleX -= 0x3A5;
        gTipPaneSpr.scaleY -= (sPauseLineCount * 0x80 + 0x200) * 4 / 6;
        sPauseAlpha = 0;
        gCheatCodeLen = 0;
        memFill(gCheatCode, 0xFF, 8);
    }
    if (sPauseTick == 1012) {
        gPaused = 0;
        gWorldFrozen = 0;
        screenSprUnlink(&gTipPicSpr);
        screenSprUnlink(&gTipPaneSpr);
        sPauseTick = 0;
    }
    if (sPausePrompt == PAUSE_PROMPT_NONE) {
        if (gPads[gPadPort].stickY > 50) {
            if (sPauseStickHeld == 0) {
                if (sPauseCursor != 0) {
                    sPauseCursor--;
                    sfxPlay(SFX_PAUSE, 100, 0x80, 0x80);
                }
            }
            sPauseStickHeld = 1;
        } else if (gPads[gPadPort].stickY < -50) {
            if (sPauseStickHeld == 0) {
                if (sPauseCursor < sPauseLineCount - 1) {
                    sPauseCursor++;
                    sfxPlay(SFX_PAUSE, 100, 0x80, 0x80);
                }
            }
            sPauseStickHeld = 1;
        } else {
            sPauseStickHeld = 0;
        }
    } else {
        if (sPausePromptL != NULL) {
            sPausePromptL->y = y + sineWave(1.0f, gModeTicks / 2, 0) * 6.0f;
        }
        if (sPausePromptR != NULL) {
            sPausePromptR->y = y + sineWave(1.0f, gModeTicks / 2, 0) * 6.0f;
        }
        if (sPauseLines[sPauseCursor] == PAUSE_LINE_CASTLE) {
            if (sPausePromptL != NULL) {
                sPausePromptL->y -= 20.0f;
            }
            if (sPausePromptR != NULL) {
                sPausePromptR->y -= 20.0f;
            }
        }
        if (sPauseLines[sPauseCursor] == PAUSE_LINE_CHECKPOINT) {
            if (sPausePromptL != NULL) {
                sPausePromptL->y -= 40.0f;
            }
            if (sPausePromptR != NULL) {
                sPausePromptR->y -= 40.0f;
            }
        }
        if (sPausePrompt == PAUSE_PROMPT_NO) {
            if (sPausePromptL != NULL) {
                sPausePromptL->x = 400.0f;
            }
            if (sPausePromptR != NULL) {
                sPausePromptR->x = 220.0f;
            }
        }
        if (sPausePrompt == PAUSE_PROMPT_YES) {
            if (sPausePromptL != NULL) {
                sPausePromptL->x = 220.0f;
            }
            if (sPausePromptR != NULL) {
                sPausePromptR->x = 400.0f;
            }
        }
        if ((gPads[gPadPort].stickX > 50 || gPads[gPadPort].stickY < -50) &&
            sPausePrompt == PAUSE_PROMPT_YES) {
            sPausePrompt = PAUSE_PROMPT_NO;
            sfxPlay(SFX_PAUSE, 100, 0x80, 0x80);
        }
        if ((gPads[gPadPort].stickX < -50 || gPads[gPadPort].stickY > 50) &&
            sPausePrompt == PAUSE_PROMPT_NO) {
            sPausePrompt = PAUSE_PROMPT_YES;
            sfxPlay(SFX_PAUSE, 100, 0x80, 0x80);
        }
    }
    textSetFont(TEXT_FONT_BIG);
}

/* End-of-level bookkeeping: beat the level's best time if the run counts,
 * mark the level (and its no-death variant) complete in the save slot, then
 * roll the run counters and commit. */
static s32 levelEndSave(void) {
    s32 ret;

    ret = 0;
    if (sLevelTime < gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].score) {
        if (gGameState[0].exitFlags & EXIT_FLAG_COUNTS) {
            gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].score = sLevelTime;
            gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].name[0] = gInitials[0];
            gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].name[1] = gInitials[1];
            gBestTimes[gLevels[gGameState[0].prevLevel].progressIndex].name[2] = gInitials[2];
        }
    }
    if (gGameState[0].exitFlags & EXIT_FLAG_COUNTS) {
        gSaveSlots[gSaveSlotIndex].levelsDone |= 1 << gLevels[gGameState[0].prevLevel].progressIndex;
        if (gPlayerStats[PSTAT_GARIBS] >= gLastGaribTotal[1] && gLastGaribTotal[1] > 0) {
            gSaveSlots[gSaveSlotIndex].levelsAllGaribs |= 1 << gLevels[gGameState[0].prevLevel].progressIndex;
            ret = 1;
        }
    }
    gLastGaribTotal[0] = gLastGaribTotal[1];
    gLastGaribTotal[1] = 0;
    gSaveSlots[gSaveSlotIndex].score = gPlayerStats[PSTAT_SCORE] + gPlayerStats[PSTAT_GARIBS] * 10;
    saveRecordSlot(ret);
    saveStoreTimes();
    saveStoreScores();
    saveStoreChecksums();
    return ret;
}

/* A front-end driver labelled "u3dtg" that nothing calls: the level-1
 * scene behind the menu state machine (menuRunState), fed from the pad.
 * What the ROM decided: notes/matching/game.md. */
void u3dtg(void) {
    MenuInput mode;

    mode.code = MENU_INPUT_NONE;
    if (gScreenTick == 0) {
        gModeTicks = 0;
        gModeFrames = 0;
        initLevelSystems();
        gCamera.follow = &gVec3Zero;
        loadLevel(LEVEL_HUB_2);
        gFog.enable = 0;
        screenFadeIn();
    }
    if (gModeFrames >= 0x1A) {
        startDrawing("u3dtg");
    }
    menuCameraUpdate();
    if (gScreenTick == 0) {
        sU3dtgPrevFov = gViewFov;
        gViewFovTarget = 0x2D;
        gViewFov = 0x2D;
        gFog.r = 0x82;
        gFog.g = 0x82;
        gFog.b = 0xC8;
        gFog.enable = 1;
        gViewFar = 0x9C4;
        texBankLoad(TEX_BANK_TITLE);
        drainSceneList();
        screenFadeIn();
        textSetFont(TEXT_FONT_HELP);
    }
    gScreenTick = gScreenTick + 1;
    if (gDrawStopped == 0) {
        mode.code = MENU_INPUT_NONE;
        if (gPads[gPadPort].pressed[PAD_A] != 0 || gPads[gPadPort].pressed[PAD_B] != 0 ||
            gPads[gPadPort].pressed[PAD_START] != 0) {
            mode.code = MENU_INPUT_SELECT;
        }
        if (gPads[gPadPort].pressed[PAD_Z] != 0) {
            mode.code = MENU_INPUT_BACK;
        }
        if (sU3dtgRepeat == 0) {
            if (gPads[gPadPort].stickY != 0) {
                if (abs(gPads[gPadPort].stickY) >= 0x29) {
                    sU3dtgRepeat = 2;
                }
                if (gPads[gPadPort].stickY >= 0x29) {
                    mode.code = MENU_INPUT_UP;
                } else if (gPads[gPadPort].stickY < -0x28) {
                    mode.code = MENU_INPUT_DOWN;
                }
            }
        } else {
            sU3dtgRepeat = sU3dtgRepeat - 1;
        }
        menuRunState(&mode);
    }
}



/* The language select screen (three flags; gGameState[0].language is the
 * language). With osTvType non-zero it picks language 0 and leaves at once.
 * Otherwise the first tick loads the three flag models and the backdrop;
 * left/right move the selection with a five-tick repeat delay; the selected
 * flag swings (sineWave) and the others ease their z rotation back to 0
 * by at most 0.1 a tick, the short way round; a press, or 400 ticks, starts
 * the ten-tick exit.
 * What the ROM decided: notes/matching/game.md. */
void selLang(void) {
    s32 i;
    s32 j;
    Actor *a;

    if (D_80000300 != OS_TV_PAL) {
        gGameState[0].language = LANG_ENGLISH;
        gGameState[0].mode = GAME_MODE_MENU;
        gModeTicks = 0;
        gModeFrames = 0;
        setFlythru();
        return;
    }
    if (gModeFrames == 0) {
        sLangTick = 0;
        gGameState[0].language = LANG_ENGLISH;
        stopDrawing("sellang");
        texBankLoad(TEX_BANK_TITLE);
        texBankLoad(TEX_BANK_GENERIC);
        debrisInit();
        screenFadeIn();
        objBankLoad(OBJ_BANK_TITLE);
        fgObjCreate("flaguk.ndo", 400.0f, -200.0f, 1000.0f, 0.0f, 3.141592654f, 0.0f, 1.6f, 1.6f, 1.6f, 0xFF);
        fgObjCreate("flagfr.ndo", 100.0f, -200.0f, 1000.0f, 0.0f, 3.141592654f, 0.0f, 1.6f, 1.6f, 1.6f, 0xFF);
        fgObjCreate("flagge.ndo", -200.0f, -200.0f, 1000.0f, 0.0f, 3.141592654f, 0.0f, 1.6f, 1.6f, 1.6f, 0xFF);
        for (i = 0; i < 3; i++) {
            actorAllocParts(gFgObjs[i], ACTOR_PART_ANIM);
            gFgObjs[i]->scale.x = 1.6f;
            gFgObjs[i]->scale.y = 1.6f;
            gFgObjs[i]->scale.z = 1.6f;
            animPlay(gFgObjs[i], 0, 1, 0, 0);
            gFgObjs[i]->anim->frame = i * 10;
        }
        gMenuBackdrop = jalloc(sizeof(Backdrop), 1, "Backdrop");
        gMenuBackdrop->r = gMenuBackdrop->g = gMenuBackdrop->b = gMenuBackdrop->alpha = 0xFF;
        backdropLink(gMenuBackdrop);
        texFind(&gMenuBackdrop->tex, crcString("backgr.bmp"), 1);
        gMenuBackdrop->scaleX = 0x400;
        gMenuBackdrop->scaleY = 0x400;
        gFog.r = 0;
        gFog.g = 0;
        gFog.b = 0;
        startDrawing("sellang");
        sndSetMasterVolume(SND_MASK_SOUNDS, 22000);
    }
    debrisUpdateAll();
    if (sLangTick < 1000) {
        if (gModeFrames > 400 || padABStartPressed(gPadPort) != 0) {
            sLangTick = 1000;
            screenFadeOut();
            sfxPlay(SFX_MENU_SELECT, 0x80, 0x78, 0x78);
        }
    }
    if (gPads[gPadPort].stickX >= 51) {
        if (sLangRepeat == 0) {
            sLangRepeat = 5;
            if (gGameState[0].language < LANG_GERMAN) {
                gGameState[0].language++;
                sfxPlay(SFX_MENU_MOVE, 0x80, 0x78, 0x78);
            }
        }
    } else if (gPads[gPadPort].stickX < -50) {
        if (sLangRepeat == 0) {
            sLangRepeat = 5;
            if (gGameState[0].language > LANG_ENGLISH) {
                gGameState[0].language--;
                sfxPlay(SFX_MENU_MOVE, 0x80, 0x78, 0x78);
            }
        }
    } else {
        sLangRepeat = 0;
    }
    if (sLangRepeat != 0) {
        sLangRepeat--;
    }
    for (i = 0; i < 3; i++) {
        if (i == gGameState[0].language) {
            gFgObjs[i]->alpha = 100;
            gFgObjs[i]->rot.z = sineWave(sLangFlagPeriod, gModeFrames, 0) / sLangFlagDiv;
        } else {
            gFgObjs[i]->alpha = 50;
            a = gFgObjs[i];
            if (angleDist(a->rot.z, 0.0f) <= 0.01) {
                a->rot.z = 0.0f;
            } else if (a->rot.z < 0.0f) {
                if (-a->rot.z > 3.141592654) {
                    a->rot.z = a->rot.z - MIN(angleDist(a->rot.z, 0.0f) / 2.0f, 0.1);
                } else {
                    a->rot.z = a->rot.z + MIN(angleDist(a->rot.z, 0.0f) / 2.0f, 0.1);
                }
            } else if (a->rot.z > 0.0f) {
                if (a->rot.z > 3.141592654) {
                    a->rot.z = a->rot.z + MIN(angleDist(a->rot.z, 0.0f) / 2.0f, 0.1);
                } else {
                    a->rot.z = a->rot.z - MIN(angleDist(a->rot.z, 0.0f) / 2.0f, 0.1);
                }
            }
        }
    }
    for (j = 0; j < gFgObjCount; j++) {
        eulerToQuat(&gFgObjs[j]->orient, &gFgObjs[j]->rot.x);
    }
    gModeFrames++;
    gModeTicks++;
    if (sLangTick < 100 || sLangTick >= 1000) {
        sLangTick++;
    }
    if (sLangTick == 1010 || gPad0Present == 0) {
        if (D_80000300 != OS_TV_PAL) {
            gGameState[0].language = LANG_ENGLISH;
        }
        for (i = 0; i < 3; i++) {
            screenSprUnlink(&D_801F9370[i]);
        }
        fgObjsFree();
        freeScn();
        jfree(&gMenuBackdrop);
        gGameState[0].mode = GAME_MODE_MENU;
        gModeTicks = 0;
        gModeFrames = 0;
        setFlythru();
    }
}

/* Whether the current world's bonus level is open: OPEN LEVELS, or (not on
 * EASY) the bonus done before, or all three stages' garibs collected.
 * What the ROM decided: notes/matching/game.md. */
static s32 bonusLevelOpen(void) {
    s32 ret;
    s32 shift;

    ret = 0;
    if (gCheatsOn & CHEAT_BIT(CHEAT_OPEN_LEVELS)) {
        ret = 1;
    } else if (gSaveSlots[gSaveSlotIndex].difficulty != DIFFICULTY_EASY) {
        shift = (gGameState[0].world - 1) * 5;
        if ((gSaveSlots[gSaveSlotIndex].levelsDone >> (shift + 4)) & 1) {
            ret = 1;
        } else if (((gSaveSlots[gSaveSlotIndex].levelsAllGaribs >> shift) & 1) &&
                   ((gSaveSlots[gSaveSlotIndex].levelsAllGaribs >> (shift + 1)) & 1) &&
                   ((gSaveSlots[gSaveSlotIndex].levelsAllGaribs >> (shift + 2)) & 1)) {
            ret = 1;
        }
    }
    return ret;
}

/* (reason, freeze, counts): asks levelTransition for exit `reason` once the
 * fade is done; `counts` sets exitFlags bit 1 (the exit counts for the best
 * time and the level's completion). The reasons are ExitReason
 * (include/game.h).
 * What the ROM decided: notes/matching/game.md. */
void levelExitRequest(s32 reason, s32 freeze, s32 counts) {
    if ((gGameState[0].exitFlags & EXIT_FLAG_PENDING) == 0 || reason == EXIT_QUIT) {
        gGameState[0].exitFlags |= EXIT_FLAG_PENDING;
        if (counts != 0) {
            gGameState[0].exitFlags |= EXIT_FLAG_COUNTS;
        }
        gGameState[0].exitReason = reason;
        if (gGameState[0].fadeTarget == 0) {
            screenFadeOut();
        }
        sEolTick = 0;
        if (D_80000300 == OS_TV_PAL) {
            sLevelTime = (f32)gPlayerStats[PSTAT_LEVEL_TIME] / 16.666666666666668;
        } else {
            sLevelTime = (f32)gPlayerStats[PSTAT_LEVEL_TIME] / 20.0f;
        }
        if (freeze != 0) {
            gWorldFrozen = 1;
        }
        if (reason == EXIT_QUIT) {
            hiScoreInsert(gPlayerStats[PSTAT_SCORE]);
        }
    }
}

/* Whether the current level is a world's bonus level.
 * What the ROM decided: notes/matching/game.md. */
s32 levelIsBonus(void) {
    s32 ret = 0;

    if (gGameState[0].level == LEVEL_ATLANTIS_BONUS || gGameState[0].level == LEVEL_CARNIVAL_BONUS || gGameState[0].level == LEVEL_PIRATES_BONUS ||
        gGameState[0].level == LEVEL_PREHIST_BONUS || gGameState[0].level == LEVEL_FEAR_BONUS || gGameState[0].level == LEVEL_SPACE_BONUS) {
        ret = 1;
    }
    return ret;
}



/* The ending's own state: the wizard's fireball and where it circles, the
 * backdrop it fades to, the white-out counter, the frame of the throw and the
 * fireball's speeds. */
static s16    sOutroThrowFrame;
static f32    sOutroCircleRate;
static f32    sOutroFireballSpeed;
static f32    sOutroSmokeRise;
static s32    sOutroWhiteout;

/* LEVEL_OUTRO's frame (levelTransition), keyed on the animation time `t` of the first
 * actor in the list (its ActAnim.unk4C). When that animation reports done
 * the screen whites out over three calls, every actor but the scene's is
 * dropped to y = -8000, the "wizend2" backdrop replaces the scene and fades
 * in; when it is opaque sEndingTick hands over to the summary screen
 * (outroSummary). Before that: sparks along the staff (t in 200..260,
 * 450..500 and below 200), a flash at 428, the fireball thrown at frame
 * sOutroThrowFrame and steered round gCamColSphs's first joint until it comes
 * within sOutroFireballSpeed, and smoke shrunk by 0.6 from 520 to 570.
 * What the ROM decided: notes/matching/game.md. */
static void outroUpdate(void) {
    Vec3f vec;
    Quat turn;
    Actor *a;
    Pcl *pcl;
    f32 t;
    s32 i;

    if (sEndingTick != 0) {
        outroSummary();
        return;
    }
    if (gModeFrames == 1) {
        sOutroFireball = NULL;
        sOutroWhiteout = 0;
    }
    if (sOutroWhiteout != 0) {
        sOutroWhiteout++;
        if (sOutroWhiteout < 4) {
            gFog.r = gFog.g = gFog.b = 0xFF;
            D_8028D7E0.r = D_8028D7E0.g = D_8028D7E0.b = 0xFF;
            for (a = gActors.sentinel.next; a != &gActors.sentinel; a = a->next) {
                if (a != &gCamEye) {
                    a->pos.y = -8000.0f;
                }
            }
            gSprs.sentinel.next->pos.y = -8000.0f;
            sOutroBackdrop = jalloc(sizeof(Backdrop), 1, "Backdrop");
            texFind(&sOutroBackdrop->tex, crcString("wizend2.bmp"), 1);
            sOutroBackdrop->r = sOutroBackdrop->g = sOutroBackdrop->b = 0xFF;
            sOutroBackdrop->scaleX = 0x400;
            sOutroBackdrop->scaleY = 0x400;
            drainSceneList();
            backdropLink(sOutroBackdrop);
        }
        sOutroBackdrop->alpha = MIN(sOutroWhiteout * 30, 0xFF);
        if (sOutroBackdrop->alpha == 0xFF) {
            sEndingTick = 1;
            sOutroWhiteout = 0;
        }
        return;
    }
    if (gActors.sentinel.next != NULL && gActors.sentinel.next->anim != NULL &&
        gActors.sentinel.next->anim->ended != 0) {
        sOutroWhiteout = 1;
        gFog.r = gFog.g = gFog.b = 0xFF;
        D_8028D7E0.r = D_8028D7E0.g = D_8028D7E0.b = 0xFF;
    }
    t = gActors.sentinel.next->anim->frame;
    if (t > 200.0f && t < 260.0f) {
        VSUB(&vec, &gCamColSphs[0].prevPos, &gCamColSphs[0].pos);
        if (randInt(30) < 20) {
            bulletSpawnScaled(&gCamColSphs[0].pos, &vec, 6, 3.0f, 2.0f);
        } else {
            bulletSpawnScaled(&gCamColSphs[0].pos, &vec, 0x11, 2.0f, 1.5f);
        }
    }
    if (t >= 428.0f && t < 429.0f) {
        pclRingScaled(&gCamColSphs[0].pos, 4, 0.0f, 2.0f);
    }
    if (t > 450.0f && t < 500.0f) {
        if (gModeFrames & 1) {
            vec = gCamColSphs[0].pos;
            vec.y -= 14.0f;
            vec.x += randInt(9) - 4;
            vec.z += randInt(9) - 4;
            pclSpawn(PCL_SMOKE, &vec, &gVec3Zero, 0, 0);
        }
    }
    if (t >= sOutroThrowFrame && t < sOutroThrowFrame + 1) {
        screenFadeSet(0xFF, 0xFF, 0, 0xFF, -30);
        sOutroFireball = bulletNew(7);
        sOutroFireball->act.pos = gCamColSphs[1].pos;
        VSUB(&sOutroFireball->act.vel, &gCamColSphs[0].pos, &sOutroFireball->act.pos);
        vec3Normalize(&sOutroFireball->act.vel);
        VSCALE(&sOutroFireball->act.vel, 7.0f);
        bulletSetup(sOutroFireball, 0, 0);
        sOutroFireball->sub[0].r = 0xFF;
        sOutroFireball->sub[0].g = 0x32;
        sOutroFireball->sub[0].b = 0x32;
        bulletLink(sOutroFireball);
        VADD(&vec, &sOutroFireball->act.pos, &sOutroFireball->act.vel);
        bulletFlash(&vec);
        sOutroFireball->act.vel.x = sOutroFireball->act.vel.y = sOutroFireball->act.vel.z = 0.0f;
        sOutroFireballCentre = sOutroFireball->act.pos;
    }
    if (sOutroFireball != NULL) {
        VSUB(&turn.xyz, &gCamColSphs[0].pos, &sOutroFireballCentre);
        if (VEC_LEN(&turn.xyz) < sOutroFireballSpeed) {
            pclSpawn(PCL_POPB, &sOutroFireball->act.pos, &gVec3Zero, 0, 0);
            pclBurst(&sOutroFireball->act.pos, 5, PCL_STAR);
            bulletFree(sOutroFireball);
            sOutroFireball = NULL;
        } else {
            vec3Normalize(&turn.xyz);
            turn.w = gModeFrames / sOutroCircleRate;
            vec.x = 6.0f;
            vec.y = 0.0f;
            vec.z = 0.0f;
            vec3RotateAxisAngle(&vec, &vec, &turn);
            VSCALE(&turn.xyz, sOutroFireballSpeed);
            VADD(&sOutroFireballCentre, &sOutroFireballCentre, &turn.xyz);
            VADD(&sOutroFireball->act.pos, &sOutroFireballCentre, &vec);
        }
    }
    if (t > 520.0f && t < 570.0f) {
        if ((gModeFrames & 1) == 0) {
            if (t < 555.0f) {
                vec.x = (randInt(9) - 4) / 5.0f;
                vec.y = 2.0f;
                vec.z = (randInt(9) - 4) / 5.0f;
            } else {
                vec.x = -1.5f;
                vec.y = 0.2f;
                vec.z = (randInt(9) - 4) / 7.0f;
            }
            pcl = pclSpawn(PCL_SMK, &gCamColSphs[1].pos, &vec, 0, 0);
            if (pcl != NULL) {
                pcl->act.pos.y += sOutroSmokeRise;
                pcl->spr.pos.y += sOutroSmokeRise;
                pcl->spr.anim.desc.scaleStart = (f32)pcl->spr.anim.desc.scaleStart * 0.6;
                pcl->spr.anim.desc.scaleEnd = (f32)pcl->spr.anim.desc.scaleEnd * 0.6;
                pcl->spr.scaleX = (f32)pcl->spr.scaleX * 0.6;
                pcl->spr.scaleY = (f32)pcl->spr.scaleY * 0.6;
                pcl->spr.r = 0xFF;
                pcl->spr.g = 0xFF;
                pcl->spr.b = 0xFF;
                pcl->spr.a = 0xFF;
                pcl->spr.anim.desc.alphaStart = 0xFF;
                pcl->spr.anim.desc.alphaEnd = 0x40;
            }
        }
    }
    if (t < 200.0f) {
        for (i = 2; i < 9; i++) {
            if (gModeFrames & 1) {
                vec.x = gCamColSphs[i].pos.x + randInt(19) - 9.0f;
                vec.y = gCamColSphs[i].pos.y + randInt(19) - 9.0f;
                vec.z = gCamColSphs[i].pos.z + randInt(19) - 9.0f;
                pclSpawn(PCL_FARDUS, &vec, &gVec3Zero, 0, 0);
            }
        }
    }
}


/* The hub cutscene's captions: the animation frame each goes up on and how
 * long it stays, ended by a zero frame; gMsgCutsceneTitles has the three languages'
 * text for each. The three bytes at 0x801E76A0 are a colour read r, g, b;
 * they are u8[3] and not src/game/screen.c's 8-byte Rgb, because the s16
 * sIntroCaptionTimer sits four bytes in. */
typedef struct Caption {
    /* 0x00 */ s16 frame;
    /* 0x02 */ s16 duration;
} Caption;

static Caption sIntroCaptions[9];
static s16     sIntroCaptionTimer;
static u8      sIntroSmokeRgb[3];
static s32     sIntroDimStart;
static s32     sIntroDimEnd;
static f32     sIntroDimFactor;

/* This object's .data, in the ROM's order (the order of the definitions is
 * the layout; notes/data/game.md has the extent). Pieces nothing
 * references are marked UNKNOWN where they stand.
 *
 * The best times by level, five a world, and the defaults they are reset
 * to (records.c, savegame.c and main.c reach them too). */
LevelBest gBestTimes[32] = {
    { 90, "WUK" },
    { 150, "CAD" },
    { 270, "MAT" },
    { 135, "DIB" },
    { 245, "STE" },
    { 450, "KEV" },
    { 360, "NIK" },
    { 330, "ALX" },
    { 120, "FLN" },
    { 110, "JIM" },
    { 500, "TDY" },
    { 315, "JOF" },
    { 360, "TOM" },
    { 160, "XRS" },
    { 190, "JON" },
    { 180, "RIK" },
    { 450, "TNY" },
    { 450, "ASH" },
    { 145, "DAZ" },
    { 85, "PST" },
    { 315, "ROB" },
    { 225, "GRM" },
    { 315, "GDY" },
    { 280, "SCT" },
    { 40, "JSE" },
    { 315, "TEE" },
    { 180, "IAN" },
    { 600, "MIK" },
    { 360, "BEN" },
    { 190, "SAT" },
    { 15, "BUM" },
    { 15, "BUM" },
};
LevelBest gBestTimesDefault[32] = {
    { 90, "WUK" },
    { 150, "CAD" },
    { 270, "MAT" },
    { 135, "DIB" },
    { 225, "STE" },
    { 450, "KEV" },
    { 360, "NIK" },
    { 330, "ALX" },
    { 120, "FLN" },
    { 110, "JIM" },
    { 500, "TDY" },
    { 315, "JOF" },
    { 360, "TOM" },
    { 150, "XRS" },
    { 190, "JON" },
    { 180, "RIK" },
    { 450, "TNY" },
    { 450, "ASH" },
    { 135, "DAZ" },
    { 85, "PST" },
    { 315, "ROB" },
    { 225, "GRM" },
    { 315, "GDY" },
    { 270, "SCT" },
    { 40, "JSE" },
    { 315, "TEE" },
    { 180, "IAN" },
    { 600, "MIK" },
    { 360, "BEN" },
    { 190, "SAT" },
    { 15, "BUM" },
    { 15, "BUM" },
};

/* The levels, 48 of them, 0x38 bytes each: the name the debug menu and the
 * level select print, then the members include/game.h's Level gives.
 * Several name buffers hold bytes after their NUL ("50%", "90%" and the like,
 * at +0x18): the ROM has them, so the initialisers spell them, as string
 * literals with the NULs written out. */
Level gLevels[LEVEL_COUNT] = {
    { "HUB 1", 2, 30, 1000, { 0 }, 28, 0xFFFF },
    { "HUB 2", 3, 30, 1000, { 0 }, 28, 0xFFFF },
    { "HUB 3\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "50%", 4, 30, 1000, { 0 }, 29, 0xFFFF },
    { "HUB 4\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "50%", 5, 30, 1000, { 0 }, 30, 0xFFFF },
    { "HUB 5\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "50%", 6, 30, 1000, { 0 }, 31, 0xFFFF },
    { "HUB 6\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "50%", 7, 30, 1000, { 0 }, 32, 0xFFFF },
    { "HUB 7\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "50%", 8, 30, 1000, { 0 }, 32, 0xFFFF },
    { "HUB 8\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "50%", 9, 30, 1000, { 0 }, 33, 0xFFFF },
    { "CAVE\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\090%", 10, 30, 2000, { 0 }, 0, 0xFFFF },
    { "ASSAULT COURSE\0\0\0\0\0\0\0\0\0\090%", 11, 30, 1000, { 0 }, 25, 0xFFFF },
    { "ATLANTIS 1\0\0\0\0\0\0\0\0\0\0\0\0\0\095%", 13, 0, 800, { 0 }, 1, 0xFFFF },
    { "ATLANTIS 2\0\0\0\0\0\0\0\0\0\0\0\0\0\090%", 14, 1, 1000, { 0 }, 2, 0xFFFF },
    { "ATLANTIS 3\0\0\0\0\0\0\0\0\0\0\0\0\0\090%", 15, 2, 1000, { 0 }, 3, 0xFFFF },
    { "ATLANTIS BOSS\0\0\0\0\0\0\0\0\0\0\095%", 17, 3, 1500, { 0 }, 4, 0xFFFF },
    { "ATLANTIS BONUS\0\0\0\0\0\0\0\0\0\0" "0%", 18, 4, 1100, { 0 }, 58, 0x168 },
    { "CARNIVAL 1\0\0\0\0\0\0\0\0\0\0\0\0\0\090%", 20, 5, 1000, { 0 }, 5, 0xFFFF },
    { "CARNIVAL 2\0\0\0\0\0\0\0\0\0\0\0\0\0\080%", 21, 6, 1000, { 0 }, 6, 0xFFFF },
    { "CARNIVAL 3\0\0\0\0\0\0\0\0\0\0\0\0\0\080%", 23, 7, 1000, { 0 }, 7, 0xFFFF },
    { "CARNIVAL BOSS\0\0\0\0\0\0\0\0\0\0\095%", 25, 8, 1800, { 0 }, 8, 0xFFFF },
    { "CARNIVAL BONUS\0\0\0\0\0\0\0\0\0\080%", 26, 9, 1200, { 0 }, 58, 0x5A },
    { "PIRATES 1\0\0\0\0\0\0\0\0\0\0\0\0\0\0\080%", 39, 10, 1000, { 0 }, 9, 0xFFFF },
    { "PIRATES 2\0\0\0\0\0\0\0\0\0\0\0\0\0\0\090%", 40, 11, 1000, { 0 }, 10, 0xFFFF },
    { "PIRATES 3\0\0\0\0\0\0\0\0\0\0\0\0\0\0\080%", 43, 12, 1000, { 0 }, 11, 0xFFFF },
    { "PIRATES BOSS\0\0\0\0\0\0\0\0\0\0\0\095%", 44, 13, 1200, { 0 }, 12, 0xFFFF },
    { "PIRATES BONUS\0\0\0\0\0\0\0\0\0\0\0" "0%", 45, 14, 800, { 0 }, 58, 0xB4 },
    { "PREHIST 1\0\0\0\0\0\0\0\0\0\0\0\0\0\0\080%", 47, 15, 1000, { 0 }, 13, 0xFFFF },
    { "PREHIST 2\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "60%", 49, 16, 1000, { 0 }, 14, 0xFFFF },
    { "PREHIST 3\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "60%", 52, 17, 1000, { 0 }, 15, 0xFFFF },
    { "PREHIST BOSS\0\0\0\0\0\0\0\0\0\0\0\0" "60%", 53, 18, 3000, { 0 }, 16, 0xFFFF },
    { "PREHIST BONUS\0\0\0\0\0\0\0\0\0\0\0" "0%", 54, 19, 1200, { 0 }, 58, 0x3C },
    { "FEAR 1\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\080%", 56, 20, 1000, { 0 }, 17, 0xFFFF },
    { "FEAR 2\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\080%", 58, 21, 1000, { 0 }, 18, 0xFFFF },
    { "FEAR 3\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "70%", 61, 22, 1000, { 0 }, 19, 0xFFFF },
    { "FEAR BOSS\0\0\0\0\0\0\0\0\0\0\0\0\0\0\095%", 62, 23, 1800, { 0 }, 20, 0xFFFF },
    { "FEAR BONUS\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 63, 24, 800, { 0 }, 58, 0x5A },
    { "SPACE 1\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "70%", 29, 25, 1000, { 0 }, 21, 0xFFFF },
    { "SPACE 2\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 30, 26, 1000, { 0 }, 22, 0xFFFF },
    { "SPACE 3\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "50%", 31, 27, 1000, { 0 }, 23, 0xFFFF },
    { "SPACE BOSS 1\0\0\0\0\0\0\0\0\0\0\0\080%", 33, 28, 3750, { 0 }, 24, 0xFFFF },
    { "SPBTWEEN\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 71, 30, 800, { 0 }, 24, 0xFFFF },
    { "SPACE BOSS 2\0\0\0\0\0\0\0\0\0\0\0\0" "50%", 33, 28, 5000, { 0 }, 24, 0xFFFF },
    { "SPACE BONUS\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 35, 29, 1000, { 0 }, 58, 0x96 },
    { "WAYROOM\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 67, 30, 800, { 0 }, 0, 0xFFFF },
    { "PRESENT\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 68, 30, 800, { 0 }, 59, 0xFFFF },
    { "FLYTHRU\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 9, 30, 800, { 0 }, 33, 0xFFFF },
    { "FLYTHRU2\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 9, 30, 800, { 0 }, 33, 0xFFFF },
    { "INTRO\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 65, 30, 800, { 0 }, 26, 0xFFFF },
    { "OUTRO\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "0%", 66, 30, 800, { 0 }, 27, 0xFFFF },
};

/* The worlds' records (World, above). */
static World sWorlds[7] = {
    { 64, 9, { 0, 0, 0, 0, 0 }, 0, "endlev2.bmp" },
    { 12, 3, { LEVEL_ATLANTIS_1, LEVEL_ATLANTIS_2, LEVEL_ATLANTIS_3, LEVEL_ATLANTIS_BOSS, LEVEL_ATLANTIS_BONUS }, 12, "atlantis.bmp" },
    { 19, 4, { LEVEL_CARNIVAL_1, LEVEL_CARNIVAL_2, LEVEL_CARNIVAL_3, LEVEL_CARNIVAL_BOSS, LEVEL_CARNIVAL_BONUS }, 17, "carnivbg.bmp" },
    { 38, 6, { LEVEL_PIRATES_1, LEVEL_PIRATES_2, LEVEL_PIRATES_3, LEVEL_PIRATES_BOSS, LEVEL_PIRATES_BONUS }, 22, "pirmoon.bmp" },
    { 46, 7, { LEVEL_PREHIST_1, LEVEL_PREHIST_2, LEVEL_PREHIST_3, LEVEL_PREHIST_BOSS, LEVEL_PREHIST_BONUS }, 27, "prehist.bmp" },
    { 55, 8, { LEVEL_FEAR_1, LEVEL_FEAR_2, LEVEL_FEAR_3, LEVEL_FEAR_BOSS, LEVEL_FEAR_BONUS }, 32, "fearme.bmp" },
    { 27, 5, { LEVEL_SPACE_1, LEVEL_SPACE_2, LEVEL_SPACE_3, LEVEL_SPACE_BOSS_1, LEVEL_SPACE_BONUS }, 37, "space2.bmp" },
};
/* UNKNOWN: a word holding 1, behind the last World, that nothing
 * references. s32 is the smallest declaration that keeps the captions at
 * 0x801E743C; it is not a recovered type. */
static s32 D_801E7438 = 1;

/* The hub cutscene's captions (Caption, above): seven, the zero frame that
 * ends them, and one more record the loop never reaches. */
static Caption sIntroCaptions[9] = {
    { 88, 30 }, { 268, 30 }, { 473, 30 }, { 756, 30 }, { 873, 30 }, { 1018, 30 }, { 1139, 30 }, { 0, 0 }, { 0, 30 },
};
s16 gExitWalkTimer = 0;
s16 D_801E7462 = 0;
s16 gCanLocateGaribs = 0;
static s16 sExitDelay = 0;
static s16 sEndingTick = 0;
static s32 sEolTick = 0;
s32 gGameOverTick = 0;
static s32 sEowTick = 0;
static s32 sErrorTick = 0;
s32 gScreenTick = 0;

/* 0x80 bytes of 0xFF, and the descriptor-like words below hold its address. */
static u8 sFadeTexels[0x80] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
};

/* The three difficulties (collect.c reads them too). */
Difficulty gDifficulties[3] = {
    { 10, 40, 5000 }, { 5, 50, 10000 }, { 3, 60, 15000 },
};
/* UNKNOWN, all eight: 0x24 bytes nothing references by name; they read like
 * a descriptor of sFadeTexels (its size and address), but no code shows its
 * shape, so each piece is its own smallest declaration. */
static s32 D_801E750C[3] = { 0, 0, 0 };
static s16 D_801E7518[4] = { 8, 8, 4, 4 };
static s32 D_801E7520 = 0x80;
static s32 D_801E7524 = 2;
static u8 *D_801E7528 = sFadeTexels;
static s32 D_801E752C = 0;

/* The game's state record, read by some thirty files (include/game.h's
 * GameState): mode 1 at start. */
GameState gGameState[1] = {
    { 1, -1, -1, 0, 0, { 0, 0, 0, 0, 0, 0, 0 }, 0, 0, 0, 0, 0,
      "",
      0, 0, 0, 0, 0, 0 },
};

static s32 sSecretBankToggle = 0;
static s32 sTitleCursorShown = 999;
static u8 sTitleCursor = 0;
static u8 sTitleRepeat = 0;
static s32 D_801E759C = 0;
static s32 sLevelSelectCursor = 0;
static s32 sLevelSelectShown = 999;
static s32 sLevelSelectRepeat = 0;
static s32 sTimeTrialCursor = 0;
static s32 sTimeTrialShown = 999;
static s32 sTimeTrialRepeat = 0;

static s16 sEolSlideX[6] = { 110, 220, 210, 110, 120, 195 };
static u8 sEolHoldOff = 0;
static s32 D_801E75C8 = 10;
static s32 D_801E75CC = 17;
static f32 sEowWavePeriod = 4.0f;
static f32 sEowWaveSpread = 3.0f;
static f32 sEowWaveHeight = 10.0f;

static s32 sEowWellX[3] = { 130, 130, 110 };
static s32 sEowDoneX[3] = { 190, 190, 185 };
static s16 sEowHoldOff = 0;
static f32 sEowHeadingX = 0.0f;
static f32 sEowHeadingSpeed = 1.0f;
static s16 sEowHeadingBounces = 0;
static f32 sEowWaveY = 0.0f;
static f32 sEowWaveSpeed = 1.0f;
static s16 sEowWaveBounces = 0;
static u8 sErrorHoldOff = 0;
static s32 sStarFadeStepUp = 50;
static s32 sStarFadeStepDown = 20;
static s16 sOutroSummaryHoldOff = 0;
static f32 sCaveBallSpeed = 7.0f;
s16 gWarpTimer = 0;
static f32 sExitSparkStep = 0.4f;
static f32 sExitSparkAngle = 0.0f;
static f32 sMenuCamAngle = 0.0f;

static Vec3f sMenuOrbitEyeBase = { 0.0f, 600.0f, 900.0f };
static Vec3f sMenuOrbitLookBase = { -160.0f, 300.0f, 200.0f };
static f32 sMenuOrbitAngle = 0.0f;
static u8 sGameOverHoldOff = 0;
static ScreenDebris *sPausePromptL = 0;
static ScreenDebris *sPausePromptR = 0;

s16 gMusicVolumeNow = 0;
s16 gSfxVolumeNow = 0;
static s32 sPauseTick = 0;
static f32 D_801E7660 = 0.0f;
static u8 sPauseAlpha = 0;
static u8 sPauseCursor = 0;
static u8 sPauseStickHeld = 1;
static u8 sPausePrompt = 0;
static s16 sU3dtgPrevFov = 0;
static s16 sU3dtgRepeat = 0;
static f32 sLangFlagPeriod = 5.0f;
static f32 sLangFlagDiv = 2.0f;
static u8 sLangRepeat = 0;
static s32 sLangTick = 0;
static s16 sOutroThrowFrame = 456;
static f32 sOutroCircleRate = 1.5f;
static f32 sOutroFireballSpeed = 8.0f;
static f32 sOutroSmokeRise = 6.0f;
static s32 sOutroWhiteout = 0;
static s32 sIntroDimStart = 530;
static s32 sIntroDimEnd = 551;
static f32 sIntroDimFactor = 0.85f;
static s32 D_801E769C = 3;

static u8 sIntroSmokeRgb[3] = { 0x82, 0xFF, 0x14 };
static s16 sIntroCaptionTimer = 0;

/* LEVEL_INTRO's frame (levelTransition; it swaps in "hubevil.bmp"), keyed on the frame counter gModeFrames and on the animation of the
 * first actor in the list (nmeAnimPassed answers "did it reach frame x this
 * tick"): captions from sIntroCaptions, flashes at 777..779, the fog and the
 * backdrop changed at 779, smoke between 0x152 and 0x1A4, a burst of twelve
 * at 0x1BD, the lights dimmed by sIntroDimFactor a frame between sIntroDimStart and
 * sIntroDimEnd, three fireballs at 831, 841 and 851 (released at 0x36C), and
 * sparks along joints 3..9.
 * What the ROM decided: notes/matching/game.md. */
static void introUpdate(void) {
    Vec3f pos;
    Actor *a = gActors.sentinel.next;
    Bullet *m;
    LightNode *n;
    Pcl *pcl;
    s32 i;

    if (gModeFrames < 2) {
        sIntroCaptionTimer = 0;
        sIntroFireballs[0] = sIntroFireballs[1] = sIntroFireballs[2] = NULL;
        sIntroFireballCount = 0;
    }
    if (sIntroCaptionTimer != 0) {
        if (sIntroCaptionTimer < 10) {
            sIntroCaption->a -= 25;
        }
        if (--sIntroCaptionTimer == 0) {
            textQueueRemove(sIntroCaption);
            return;
        }
    } else {
        for (i = 0; sIntroCaptions[i].frame != 0; i++) {
            if (nmeAnimPassed(sIntroCaptions[i].frame, a) != 0) {
                screenFadeSet(0xFF, 0xFF, 0xFF, 0x118, 1);
                sIntroCaption = textPrint(0xA0, 0xC8, 0xFF, 0xFF, 0xFF, 0xFF, 0.8f, 0.8f, 0,
                                           gMsgCutsceneTitles[i][gGameState[0].language], TEXT_ALIGN_CENTER);
                sIntroCaptionTimer = sIntroCaptions[i].duration + 10;
            }
        }
    }
    if (nmeAnimPassed(777.0f, a) != 0 || nmeAnimPassed(778.0f, a) != 0 || nmeAnimPassed(779.0f, a) != 0) {
        screenFadeSet(0xFF, 0, 0, 0xFF, 0);
    }
    if (nmeAnimPassed(779.0f, a) != 0) {
        gFog.r = 0xA4;
        gFog.g = 0x10;
        gFog.b = 2;
        gFog.min = 0x3D4;
        D_8028D7E0 = gFog;
        gViewFar = 3000;
        texFind(&gBackdrops.sentinel.next->tex, crcString("hubevil.bmp"), 1);
        gBackdrops.sentinel.next->tex->height--;
    }
    if (gModeFrames >= 0x35C && gModeFrames <= 0x36C) {
        if (gModeFrames == 0x36C) {
            for (i = 0; i < 3; i++) {
                bulletFree(sIntroFireballs[i]);
            }
        } else {
            pos.x = 0.707f;
            pos.y = -0.707f;
            pos.z = 0.0f;
            vec3AddScaled(&sIntroFireballs[0]->act.pos, &gCamColSphs[2].pos, &pos, (0x36B - gModeFrames) * 4);
        }
    }
    if (gModeFrames >= 0x152 && gModeFrames <= 0x1A4) {
        if ((gModeFrames & 1) == 0) {
            m = bulletNew(0x11);
            m->act.pos.x = -25.0f;
            m->act.pos.y = -40.0f;
            m->act.pos.z = 0.0f;
            m->act.pos.x += randInt(0x19) - 12;
            m->act.pos.z += randInt(0x19) - 12;
            m->act.vel.x = 0.0f;
            m->act.vel.y = randInt(4) + 4;
            m->act.vel.z = 0.0f;
            bulletSetup(m, 0, 0);
            m->sub[0].anim.desc.scaleStart = (gModeFrames * 3 - 0x3DE + randInt(0x38)) / 2;
            m->sub[0].anim.desc.scaleEnd = (gModeFrames * 3 - 0x366 + randInt(0x38)) / 2;
            m->sub[0].r = sIntroSmokeRgb[0] + randInt(0x28);
            m->sub[0].g = sIntroSmokeRgb[1];
            m->sub[0].b = sIntroSmokeRgb[2] + randInt(0x28);
            bulletLink(m);
        }
    }
    if (gModeFrames == 0x280) {
        pclRing(&gCamColSphs[1].pos, 5, 1.0f);
    }
    if (gModeFrames == 0x284) {
        pclRing(&gCamColSphs[1].pos, 3, 1.0f);
    }
    if (gModeFrames == 0x1BD) {
        screenFadeSet(0xFF, 0x80, 0, 0xC8, 0);
        for (i = 0; i < 12; i++) {
            m = bulletNew(4);
            m->act.pos.x = -25.0f;
            m->act.pos.y = -40.0f;
            m->act.pos.z = 0.0f;
            m->act.vel.x = randInt(10) - 5;
            m->act.vel.y = randInt(4) + 7;
            m->act.vel.z = randInt(10) - 5;
            bulletSetup(m, 0, 0);
            m->sub[0].anim.desc.scaleStart = (randInt(0x100) + 0xD4) / 3;
            m->sub[0].anim.desc.scaleEnd = (randInt(0x38) + 0x100) / 3;
            m->sub[1].anim.desc.scaleStart = (randInt(0x100) + 0xD4) / 3;
            m->sub[1].anim.desc.scaleEnd = (randInt(0x38) + 0x100) / 3;
            bulletLink(m);
        }
    }
    if (gModeFrames > sIntroDimStart && gModeFrames <= sIntroDimEnd) {
        if (gModeFrames == sIntroDimEnd) {
            gLights.a.l.col[0] = gLights.a.l.colc[0] = gAmbientR = 0x6E;
            gLights.a.l.col[1] = gLights.a.l.colc[1] = gAmbientG = 0x6E;
            gLights.a.l.col[2] = gLights.a.l.colc[2] = gAmbientB = 0x96;
            i = 0;
            for (n = gLights.list.sentinel.next; n != &gLights.list.sentinel; n = n->next) {
                n->cur.x = n->tgt.x = 160.0f;
                n->cur.y = n->tgt.y = 160.0f;
                n->cur.z = n->tgt.z = i * 60 + 160;
                i++;
            }
        } else {
            gLights.a.l.col[0] = gLights.a.l.colc[0] = gAmbientR = gLights.a.l.col[0] * sIntroDimFactor;
            gLights.a.l.col[1] = gLights.a.l.colc[1] = gAmbientG = gLights.a.l.col[1] * sIntroDimFactor;
            gLights.a.l.col[2] = gLights.a.l.colc[2] = gAmbientB = gLights.a.l.col[2] * sIntroDimFactor;
            for (n = gLights.list.sentinel.next; n != &gLights.list.sentinel; n = n->next) {
                n->cur.x = n->tgt.x = n->cur.x * sIntroDimFactor;
                n->cur.y = n->tgt.y = n->cur.y * sIntroDimFactor;
                n->cur.z = n->tgt.z = n->cur.z * sIntroDimFactor;
            }
        }
    }
    if (nmeAnimPassed(831.0f, a) != 0 || nmeAnimPassed(841.0f, a) != 0 || nmeAnimPassed(851.0f, a) != 0) {
        sIntroFireballs[sIntroFireballCount] = bulletNew(0);
        sIntroFireballs[sIntroFireballCount]->effect = -1;
        sIntroFireballs[sIntroFireballCount]->castKind = -1;
        sIntroFireballs[sIntroFireballCount]->act.pos = gCamColSphs[0].pos;
        VSUB(&sIntroFireballs[sIntroFireballCount]->act.vel, &gCamColSphs[0].pos, &gCamColSphs[1].pos);
        VADD(&sIntroFireballs[sIntroFireballCount]->act.pos, &sIntroFireballs[sIntroFireballCount]->act.pos, &sIntroFireballs[sIntroFireballCount]->act.vel);
        bulletFlash(&sIntroFireballs[sIntroFireballCount]->act.pos);
        bulletSetup(sIntroFireballs[sIntroFireballCount], 0, 0);
        sIntroFireballs[sIntroFireballCount]->sub[0].r = gBulletPalette[0].r;
        sIntroFireballs[sIntroFireballCount]->sub[0].g = gBulletPalette[0].g;
        sIntroFireballs[sIntroFireballCount]->sub[0].b = gBulletPalette[0].b;
        bulletLink(sIntroFireballs[sIntroFireballCount]);
        sIntroFireballCount++;
    }
    for (i = 3; i < 10; i++) {
        if (gModeFrames & 1) {
            pos.x = gCamColSphs[i].pos.x + randInt(19) - 9.0f;
            pos.y = gCamColSphs[i].pos.y + randInt(19) - 9.0f;
            pos.z = gCamColSphs[i].pos.z + randInt(19) - 9.0f;
            pcl = pclSpawn(PCL_FARDUS, &pos, &gVec3Zero, 0, 0);
            if (pcl != NULL) {
                if (a->anim->frame > 373.0f && a->anim->frame < 424.0f) {
                    pcl->act.vel.y = 8.0f;
                }
            }
        }
    }
}

/* Paints one colour into the fade plane's four vertex colours.
 * What the ROM decided: notes/matching/game.md. */
void fadeSetRgb(u8 r, u8 g, u8 b) {
    u8 *p;
    s32 i;

#ifdef GLOVER_PORT
    if (gFadePlane.model == NULL || gFadePlane.model->root == NULL ||
        gFadePlane.model->root->mesh == NULL) {
        return;
    }
#endif
    p = (u8 *)gFadePlane.model->root->mesh->colours2;
    for (i = 0; i < 4; i++) {
        p[0] = r;
        p[1] = g;
        p[2] = b;
        p += 4;
    }
}

/* Inserts a score into the six-entry high-score table and saves it.
 * What the ROM decided: notes/matching/game.md. */
static void hiScoreInsert(s32 score) {
    s32 i;
    s32 rank = 7;

    for (i = 0; i < 6; i++) {
        if (score >= gHiScores[i].score) {
            rank = i;
            break;
        }
    }

    if (rank < 7) {
        for (i = 5; i > rank; i--) {
            gHiScores[i] = gHiScores[i - 1];
        }
        gHiScores[rank].score = score;
        sprintf(gHiScores[rank].name, gInitials);
        saveStoreScores();
        saveStoreChecksums();
    }
}

/* Re-scales one live sound's volume by the master level (ten sites,
 * written as a macro: notes/matching/game.md). */
#define RESCALE_SFX(s)                                                  \
    if ((s).handle != 0 && (s).vol > 0) {                               \
        sndSetVolume((s).handle, (s).vol * gSfxVolumeNow / 0x8000);       \
    }

/* Re-scales every live sound by gSfxVolumeNow: the buzzers, the platforms
 * and their parts, the enemies, the vents, the bullets, the player and the
 * ball.
 * What the ROM decided: notes/matching/game.md. */
void sfxApplyVolume(void) {
    BuzzerNode *buzzer;
    VentNode *vent;
    Bullet *bullet;
    Plat *plat;
    s32 i;
    s32 j;

    for (buzzer = gBuzzerList.sentinel.prev; buzzer != &gBuzzerList.sentinel; buzzer = buzzer->prev) {
        RESCALE_SFX(buzzer->sfx);
    }
    for (plat = gPlatList.sentinel.next; plat != &gPlatList.sentinel; plat = plat->next) {
        RESCALE_SFX(plat->sfx);
        if (plat->spin != NULL) {
            RESCALE_SFX(plat->spin->sfx);
        }
        if (plat->orbit != NULL) {
            RESCALE_SFX(plat->orbit->sfx);
        }
        if (plat->crumb != NULL) {
            RESCALE_SFX(plat->crumb->sfx);
        }
    }
    for (i = 0; i < gNmeCount; i++) {
        for (j = 0; j < 2; j++) {
            RESCALE_SFX(gNmes[i].sfx[j]);
        }
    }
    for (vent = gVentList.sentinel.prev; vent != &gVentList.sentinel; vent = vent->prev) {
        RESCALE_SFX(vent->sfx);
    }
    for (bullet = gBullets.sentinel.prev; bullet != &gBullets.sentinel; bullet = bullet->prev) {
        RESCALE_SFX(bullet->sfx);
    }
    for (i = 0; i < 2; i++) {
        RESCALE_SFX(gPlayer.sfx[i]);
        RESCALE_SFX(gBallState.sfx[i]);
    }
}

/* Whether a level is one of a world's three stages.
 * What the ROM decided: notes/matching/game.md. */
s32 levelIsStage(s32 level) {
    s32 i;

    for (i = 1; i < 7; i++) {
        if (level >= sWorlds[i].levels[0] && level <= sWorlds[i].levels[2]) {
            return 1;
        }
    }
    return 0;
}

/* Whether any save slot has completed the level (ATLANTIS 1 always counts).
 * What the ROM decided: notes/matching/game.md. */
s32 levelDoneAnySlot(s32 level) {
    s32 i;

    for (i = 0; i < 6; i++) {
        if (level == LEVEL_ATLANTIS_1) {
            return 1;
        }
        if ((gSaveSlots[i].levelsDone >> gLevels[level].progressIndex) & 1) {
            return 1;
        }
    }
    return 0;
}


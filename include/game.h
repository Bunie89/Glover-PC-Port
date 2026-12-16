#ifndef GAME_H
#define GAME_H

/*
 * src/game/game.c (flow): the game state, the level table, level start and
 * exit (stNewLevel, levelExitRequest, levelTransition), the screens between
 * levels (eolScn, eowScn, errorScn, levelSelect, timeTrial, selLang) and the
 * pause menu; the game's enums (modes, levels, worlds, exit reasons,
 * difficulties, languages).
 */

#include "types.h"
#include "messages.h"
#include "actor.h"
#include "menu.h"
#include "records.h"
#include "screen.h"

/* gGameState[0].mode: what gameLoop runs each frame (notes/CALL_TREE.md).
 * Modes 3 and 11 are tested by gameModeHasWorld and set by nothing: every
 * store to the member in the C writes one of the values below (menu.c's
 * cheatStart takes its mode from its two callers, 15 and 2). */
enum GameMode {
    GAME_MODE_MENU = 1,          /* doMenu: the front end */
    GAME_MODE_LEVEL_SELECT = 2,  /* levelSelect */
    GAME_MODE_LEVEL = 4,         /* a level is being played */
    GAME_MODE_CUTSCENE = 5,      /* the levels from LEVEL_INTRO up; a button exits (EXIT_SKIP_INTRO) */
    GAME_MODE_END_OF_LEVEL = 7,  /* eolScn */
    GAME_MODE_NEXT_LEVEL = 8,    /* stNewLevel(gGameState[0].level) */
    GAME_MODE_END_OF_WORLD = 9,  /* eowScn */
    GAME_MODE_TO_WAYROOM = 10,   /* as 8, after a hub portal (EXIT_PORTAL_*) */
    GAME_MODE_ERROR = 13,        /* errorScn */
    GAME_MODE_LANGUAGE = 14,     /* selLang */
    GAME_MODE_TIME_TRIAL = 15    /* timeTrial */
};

/* The 48 records of gLevels, by the names they carry. */
enum LevelId {
    LEVEL_HUB_1,
    LEVEL_HUB_2,
    LEVEL_HUB_3,
    LEVEL_HUB_4,
    LEVEL_HUB_5,
    LEVEL_HUB_6,
    LEVEL_HUB_7,
    LEVEL_HUB_8,
    LEVEL_CAVE,
    LEVEL_ASSAULT_COURSE,
    LEVEL_ATLANTIS_1,           /* 10 */
    LEVEL_ATLANTIS_2,
    LEVEL_ATLANTIS_3,
    LEVEL_ATLANTIS_BOSS,
    LEVEL_ATLANTIS_BONUS,
    LEVEL_CARNIVAL_1,           /* 15 */
    LEVEL_CARNIVAL_2,
    LEVEL_CARNIVAL_3,
    LEVEL_CARNIVAL_BOSS,
    LEVEL_CARNIVAL_BONUS,
    LEVEL_PIRATES_1,            /* 20 */
    LEVEL_PIRATES_2,
    LEVEL_PIRATES_3,
    LEVEL_PIRATES_BOSS,
    LEVEL_PIRATES_BONUS,
    LEVEL_PREHIST_1,            /* 25 */
    LEVEL_PREHIST_2,
    LEVEL_PREHIST_3,
    LEVEL_PREHIST_BOSS,
    LEVEL_PREHIST_BONUS,
    LEVEL_FEAR_1,               /* 30 */
    LEVEL_FEAR_2,
    LEVEL_FEAR_3,
    LEVEL_FEAR_BOSS,
    LEVEL_FEAR_BONUS,
    LEVEL_SPACE_1,              /* 35 */
    LEVEL_SPACE_2,
    LEVEL_SPACE_3,
    LEVEL_SPACE_BOSS_1,
    LEVEL_SPBTWEEN,
    LEVEL_SPACE_BOSS_2,         /* 40 */
    LEVEL_SPACE_BONUS,
    LEVEL_WAYROOM,              /* 0x2A */
    LEVEL_PRESENT,
    LEVEL_FLYTHRU,
    LEVEL_FLYTHRU2,
    LEVEL_INTRO,                /* 0x2E */
    LEVEL_OUTRO,
    LEVEL_COUNT
};

/* gGameState[0].world (levelGetWorld; the index of game.c's world table).
 * levelGetWorld also answers 7 for LEVEL_INTRO and LEVEL_OUTRO. */
enum WorldId {
    WORLD_HUB,
    WORLD_ATLANTIS,
    WORLD_CARNIVAL,
    WORLD_PIRATES,
    WORLD_PREHIST,
    WORLD_FEAR,
    WORLD_SPACE
};

/* gGameState[0].exitReason: levelExitRequest's first argument, what
 * levelTransition does next (notes/subsystems/flow.md has the table). An
 * exit object's kind (Plat.exitKind) is the reason it requests. */
enum ExitReason {
    EXIT_LEVEL_DONE = 1,        /* the score screen, then the next level */
    EXIT_NEXT_LEVEL = 2,        /* the next level */
    EXIT_WORLD_DONE = 3,        /* the warp: the world's boss is beaten */
    EXIT_DONE_TO_BONUS = 4,     /* the score screen, then the world's bonus level */
    EXIT_DONE_TO_WAYROOM = 5,   /* the score screen, then the wayroom: the clock ran out (levelcode.c),
                                 * a bonus level ended or a life was lost in one (levplat.c, player.c) */
    EXIT_PORTAL_ATLANTIS = 6,   /* 6..11: a hub portal, to that world's wayroom */
    EXIT_PORTAL_CARNIVAL = 7,
    EXIT_PORTAL_PIRATES = 8,
    EXIT_PORTAL_PREHIST = 9,
    EXIT_PORTAL_FEAR = 10,
    EXIT_PORTAL_SPACE = 11,
    EXIT_TO_CAVE = 12,
    EXIT_TO_HUB = 13,           /* the pause menu's "return to castle" */
    EXIT_SKIP_INTRO = 14,       /* mode 5's button: from LEVEL_INTRO to LEVEL_HUB_1 */
    EXIT_QUIT = 15,             /* to the front end */
    EXIT_TO_STAGE_1 = 16,       /* 16..20: the world's level [reason - 16] */
    EXIT_TO_STAGE_2 = 17,
    EXIT_TO_STAGE_3 = 18,
    EXIT_TO_BOSS = 19,
    EXIT_TO_BONUS = 20,
    EXIT_TO_ASSAULT_COURSE = 21,
    EXIT_TO_OUTRO = 22,         /* caveUpdate: all seven crystals placed */
    EXIT_TIME_TRIAL_UP = 23,    /* the time trial's clock ran out */
    EXIT_RESTART = 24           /* the pause menu's restart (time trial) */
};

/* gGameState[0].exitFlags: levelExitRequest sets PENDING before the fade,
 * and COUNTS when its `counts` argument is set; eolScn reads COUNTS for the
 * best time, stNewLevel clears both. */
#define EXIT_FLAG_PENDING 0x01
#define EXIT_FLAG_COUNTS  0x02

/* A save slot's unk11, gDifficulties' index (gMsgDifficulty's strings). */
enum DifficultyLevel {
    DIFFICULTY_EASY,
    DIFFICULTY_NORMAL,
    DIFFICULTY_TIME_TRIAL
};

/* gGameState[0].language (selLang). */
/* enum Language (LANG_ENGLISH, LANG_FRENCH, LANG_GERMAN) is in messages.h,
 * which indexes every message table by it. */

/* ---- the game-state record at 0x801E7530 ------------------------------ */

/* The game's state: the mode, the level and world (and the ones the last
 * exit left), the fades, the exit pending, the language. Declared as an
 * array of one because five files write gGameState[0].member; the members
 * are members of one object and the alignment of 4 is load-bearing
 * (notes/matching/game.md, "GameState"). */
struct GameState {
    /* 0x00 */ s8  mode;            /* game mode (gameLoop's dispatch). 8010E0D0, 8011C7F0, 8014A5C0 */
    /* 0x01 */ s8  level;           /* index into gLevels. all five */
    /* 0x02 */ s8  prevLevel;       /* the level the last exit left. 8011C7F0 */
    /* 0x03 */ s8  world;           /* levelGetWorld(level): 0 the hub, 1..6 the worlds. 8011C7F0, 80165340 */
    /* 0x04 */ s8  prevWorld;       /* the world the last exit left. 8011C7F0 (stores), 80182090 (reads it with lb) */
    /* 0x05 */ s8  worldDone[7];    /* [world] set when its boss is beaten (exit reason 3). 8011C7F0, 80165340 */
    /* 0x0C */ s16 fade;            /* the fade plane's alpha (screenFadeUpdate). 8014A5C0, 801B7B40, 8010E0D0, 8011C7F0 */
    /* 0x0E */ s16 fadeTarget;      /* what `fade` steps toward. 8014A5C0 */
    /* 0x10 */ u8  unk10;           /* 8014A5C0 */
    /* 0x11 */ s8  exitReason;      /* levelExitRequest's reason, levelTransition's switch. 8011C7F0.
                                     * SIGNED: levelTransition reads it with `lb` four times
                                     * (0x80123588, 0x801237F4, 0x80123B48, 0x801244C8) and its switch
                                     * on it sign-extends from eight bits (lbu, addiu -1, sll 24, sra 24
                                     * at 0x80123A80). It was u8 from the functions that only store
                                     * to it (levelExitRequest, levelExitObjUpdate; nmeUpdateRobot in 8019A990):
                                     * `sb` under either type */
    /* 0x12 */ s16 cameoActive;     /* set by cameoUpdateAll while a cameo runs. 801B7B40 and seven more */
    /* 0x14 */ char errorText[0x40]; /* errorScn's message: 80150110 sprintf's into it */
    /* 0x54 */ u8  exitFlags;       /* bit 0 an exit is pending, bit 1 it counts (levelExitRequest). 8011C7F0 */
    /* 0x55 */ u8  caveStep;        /* caveUpdate's step counter, `la $v1` + `lbu`/`sb 0($v1)` at 0x80125C14 */
    /* 0x56 */ s16 language;        /* 0 English, 1 French, 2 German (selLang). 801B7B40 and the front end */
    /* 0x58 */ void *exitObj;       /* 8011C7F0: levelExitObjUpdate stores the object it was called for,
                                     * `sw $s2,%lo(gGameState + 0x58)` at 0x80124A94 and 0x80124D54.
                                     * 8019A990: `sw $s3,%lo(D_801E7588)($at)` at 0x801A0684
                                     * (nmeUpdateRobot), the object platFind(3) returned */
    /* 0x5C */ s16 starFade;        /* the fade star's z (backdropDrawAll). 8014A5C0 */
    /* 0x5E */ s16 starFadeTarget;  /* what `starFade` steps toward. 8014A5C0 */
}; /* 0x60 */

/* Difficulty: one definition for 2 files (8011C7F0, 8018B310). The text is src/game/collect.c's. */
struct Difficulty {
    /* 0x00 */ u8  lives;
    /* 0x01 */ u8  garibsPerLife;
    /* 0x02 */ s16 scorePerLife;
}; /* 0x04 */

/* Level: one definition for 3 files (80118B70, 8011C7F0, 8012C5E0). Merged by notes/reconcile/unify.py from the members each file's code reaches; each member names the first file that does. */
struct Level {
    /* 0x00 */ char name[0x28]; /* 8011C7F0 */
    /* 0x28 */ s32 objBank; /* 8011C7F0 */
    /* 0x2C */ s32 progressIndex; /* 80118B70 */
    /* 0x30 */ s32 sfxRange; /* 8011C7F0 */
    /* 0x34 */ u8 pad34[0x1];
    /* 0x35 */ u8 song; /* 8011C7F0 */
    /* 0x36 */ u16 timeLimit; /* 8012C5E0 */
}; /* 0x38 */

void freeBackdrops(void);
void levelQuit(void);
void loadLevel(s32 level);
void levelSelect(void);
void timeTrial(void);
void gameInitNew(void);
void gameInitFromSlot(void);
void initLevelSystems(void);
/* Takes the level index as an ordinary int: the two callers below both load
 * the byte with a sign-extending `lb` and pass it with no mask, so the
 * parameter cannot be narrower than the sign-extended value. (game.c) */
void stNewLevel(s32 level);
void fadeCreate(void);
void eolScn(void);
void nextLevelStart(void);
void eowScn(void);
void wayroomStart(void);
void errorScn(void);
void screenFadeUpdate(void);
void levelTransition(void);
void levelExitObjUpdate(Plat *o);
s32 gameModeHasWorld(void);
void menuCameraUpdate(void);
void menuCameraOrbitUpdate(void);
void screenSprFree(ScreenSpr *node);
void gameOverUpdate(void);
void pauseMenuUpdate(void);
void selLang(void);
void levelExitRequest(s32 reason, s32 freeze, s32 counts);
s32 levelIsBonus(void);
void fadeSetRgb(u8 r, u8 g, u8 b);

extern s32 D_80000300;
extern s32 D_801F83DC;
extern u8 D_801F8461;
extern u8 D_801F8462;
extern u8 D_801F8463;
extern u8 D_801F8490[0x740];
extern ScreenSpr gPadSprites[11];
extern Slide gEolSlides[7];
extern ScreenSpr gMenuCursor;
extern ScreenSpr gEolTrophySpr;
extern ScreenSpr D_801F92F8;
extern ScreenSpr D_801F9370[3];
extern ScreenSpr gEolScoreSpr;
extern ListC gBackdrops;
/* The default best times, gBestTimes's backup: complete LevelBest records,
 * because records.c's memcpy of them needs the alignment (notes/matching/
 * game.md, "gBestTimesDefault"). */
extern LevelBest gBestTimesDefault[];

extern s16 gExitWalkTimer;
extern s16 gCanLocateGaribs;
extern s32 gGameOverTick;
extern s32 gScreenTick;
extern Difficulty gDifficulties[];

/* The game-state record; see GameState in include/game.h for what is and is not
 * established about it. */
extern GameState gGameState[];

extern s16 gWarpTimer;
extern s16 gMusicVolumeNow;

/* `lh`/`sh` at every reference in the ROM, and a real variable rather than a
 * constant -- it drives a real `mult`. (game.c) */
extern s16 gSfxVolumeNow;

extern u8 D_801ED403;

extern s32 gModeTicks;

/* u8 in src/game/main.c. (game.c) */
extern u8 gPadPort;
extern ActorList gActors;

/* The two frames' sprite display lists, which gScreenSprs.dlNext runs through. */
#ifdef GLOVER_PORT
enum { PORT_SPR_DL_LIMIT = 0x4380 / 8, PORT_SPR_DL_CAPACITY = PORT_SPR_DL_LIMIT + 0xC0 / 8 };
#endif
extern Gfx gScreenSprDl1[];
extern Gfx gScreenSprDl0[];
extern Fog D_8028D7E0;
extern Actor gFadePlane;
extern Actor gFadeStar;
extern u8 gHeap;

#endif /* GAME_H */

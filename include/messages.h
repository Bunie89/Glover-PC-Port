#ifndef MESSAGES_H
#define MESSAGES_H

/*
 * src/game/messages.c (frontend): text-less: every message the game draws
 * (run 15) and the tables pointing at them
 */

#include "types.h"
#ifdef GLOVER_PORT
/* Modern C requires the complete TipLine element type for the extern arrays
 * below; the matching cc1 accepts the forward declaration. worldobj.h does
 * not include this header, so there is no cycle. */
#include "worldobj.h"
#endif

/* The column of every message table: GameState.language. */
enum Language {
    LANG_ENGLISH,
    LANG_FRENCH,
    LANG_GERMAN,
    LANG_COUNT
};

/* The rows of the tables read with a fixed row. */
enum MsgLevelEnd {          /* gMsgLevelEnd */
    MSG_END_CONGRATULATIONS,
    MSG_END_YOU_MISSED,     /* "BUT YOU MISSED" */
    MSG_END_BONUS_LEVELS
};
enum MsgLevelNames {        /* gMsgLevelNames */
    MSG_WORLD_ATLANTIS,
    MSG_WORLD_CARNIVAL,
    MSG_WORLD_PIRATES,
    MSG_WORLD_PREHISTORIC,
    MSG_WORLD_FEAR,         /* "FORTRESS OF FEAR" */
    MSG_WORLD_SPACE,        /* "OUT OF THIS WORLD" */
    MSG_STAGE_1,            /* "LEVEL 1" */
    MSG_STAGE_2,
    MSG_STAGE_3,
    MSG_STAGE_BOSS,
    MSG_STAGE_BONUS
};
enum MsgLevelDone {         /* gMsgLevelDone */
    MSG_DONE_WELL,
    MSG_DONE_COMPLETE,
    MSG_DONE_BONUS_OPEN,    /* "BONUS LEVEL OPEN!" */
    MSG_DONE_DONE,          /* "DONE!" */
    MSG_DONE_MISSED_GARIBS
};
enum MsgPauseMenu {         /* gMsgPauseMenu */
    MSG_PAUSE_CONTINUE,
    MSG_PAUSE_CHECKPOINT,
    MSG_PAUSE_CASTLE,       /* "RETURN TO CASTLE" */
    MSG_PAUSE_QUIT,
    MSG_PAUSE_RESTART
};
enum MsgMenu {              /* gMsgMenu */
    MSG_MENU_START,
    MSG_MENU_PRACTICE,
    MSG_MENU_OPTIONS,
    MSG_MENU_ENTER_NAME,
    MSG_MENU_START_GAME,
    MSG_MENU_EMPTY,
    MSG_MENU_SLOT,
    MSG_MENU_LEVEL_SELECT,
    MSG_MENU_BEST_TIMES,
    MSG_MENU_HI_SCORES,
    MSG_MENU_NEW_BEST_TIME,
    MSG_MENU_NO_LEVELS      /* "NO LEVELS COMPLETE" */
};
enum MsgDifficulty {        /* gMsgDifficulty */
    MSG_DIFF_EASY,
    MSG_DIFF_NORMAL,
    MSG_DIFF_TIME_TRIAL,
    MSG_DIFF_RESET,
    MSG_DIFF_SELECT         /* "SELECT DIFFICULTY" */
};
enum MsgSlot {              /* gMsgSlot */
    MSG_SLOT_CONTINUE,
    MSG_SLOT_NEW_GAME,
    MSG_SLOT_COPY,
    MSG_SLOT_PASTE,
    MSG_SLOT_CANCEL,
    MSG_SLOT_YES,
    MSG_SLOT_NO,
    MSG_SLOT_SURE,          /* "ARE YOU SURE?" */
    MSG_SLOT_ERASE_WARNING, /* "THIS WILL ERASE YOUR SLOT!" */
    MSG_SLOT_CONFIRM,       /* "(A) TO CONFIRM OR (B) TO CANCEL" */
    MSG_SLOT_BACK,          /* "(B) BACK" */
    MSG_SLOT_COMPLETE,      /* "%i%% COMPLETE" */
    MSG_SLOT_SCORE,         /* "SCORE: %i - %i LIVES" */
    MSG_SLOT_RESET,
    MSG_SLOT_BONUS_CLOSED   /* "BONUS LEVELS CLOSED" */
};

/* CreditLine: one definition for 2 files (80114740, 8012C5E0). The text is src/game/records.c's. */
struct CreditLine {
    /* 0x00 */ u8 *name;
    /* 0x04 */ u8 *heading;
};

/* The tables of src/game/messages.c, in its order. */
extern char *gMsgPressStart[LANG_COUNT];
extern char *gMsgNoController[LANG_COUNT];
extern char *gMsgPause[LANG_COUNT];
extern char *gMsgGame[LANG_COUNT];
extern char *gMsgOver[LANG_COUNT];
extern char *gMsgTipSays[LANG_COUNT];
extern char *gMsgLevelEnd[][LANG_COUNT];
extern char *gMsgTimeUp[][LANG_COUNT];
extern char *gMsgLevelNames[][LANG_COUNT];
extern char *gMsgLevelDone[][LANG_COUNT];
extern char *gMsgCutsceneTitles[][LANG_COUNT];
extern char *gBuildTag;
extern char *gMsgPauseMenu[][LANG_COUNT];
extern char *gMsgMenu[][LANG_COUNT];
extern char *gMsgDifficulty[][LANG_COUNT];
extern char *gMsgCredits[LANG_COUNT];
extern char *gMsgSlot[][LANG_COUNT];
extern char *gMsgWorldShort[][LANG_COUNT];
extern char *gMsgGo[LANG_COUNT];
extern CreditLine gCreditsList[];
extern TipLine gTipsEnglish[];
extern TipLine gTipsFrench[];
extern TipLine gTipsGerman[];

#endif /* MESSAGES_H */

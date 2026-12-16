#ifndef MENU_H
#define MENU_H

/*
 * src/game/menu.c (frontend): doMenu, the front-end state table gMenuStates;
 * "domenu"
 */

#include "types.h"
#include "screen.h"

/* The front end's screens: the index of gMenuStates (src/game/menu.c), the
 * value of gMenuState and gMenuNextState; MENU_NONE queues nothing. */
enum MenuScreen {
    MENU_LOGOS,       /* the N64 and licence logos */
    MENU_TITLE,       /* START, PRACTICE, OPTIONS, TIME TRIAL */
    MENU_SLOTS,       /* the six save slots */
    MENU_OPTIONS,     /* music and sound-effect volume, CREDITS, HI SCORES */
    MENU_RECORDS,     /* the high scores and best times */
    MENU_NAME,        /* name entry */
    MENU_CREDITS,
    MENU_DEMO,        /* the attract demo, after 600 idle ticks on the title */
    MENU_CONTINUE,    /* into the saved game */
    MENU_LEVELSEL,    /* the level select cheat */
    MENU_DIFFICULTY,
    MENU_PRACTICE,
    MENU_TIMETRIAL,
#ifdef GLOVER_PORT
    /* Port-only Enhancements pages (Options > ENHANCEMENTS); appended so
     * the matching build's numbering is unchanged. */
    MENU_ENHANCEMENTS,
    MENU_ENH_DISPLAY,
    MENU_ENH_CAMERA,
    MENU_ENH_SYSTEM,
    MENU_ENH_CONTROLS,
    MENU_ENH_KEYBOARD,
    MENU_ENH_GAMEPAD,
    MENU_ENH_AUDIO,
#endif
    MENU_COUNT,
    MENU_NONE = MENU_COUNT
};

/* A State's handler slots, run in turn, and its most items. */
#define MENU_STEPS      7
#define MENU_MAX_ITEMS  10

/* MenuInput.code: what doMenu made of the pad this tick (NEXT and PREV
 * are menuNavigate's; no caller passes them). */
enum MenuInputCode {
    MENU_INPUT_DOWN,
    MENU_INPUT_UP,
    MENU_INPUT_NEXT,
    MENU_INPUT_PREV,
    MENU_INPUT_SELECT,  /* A or Start */
    MENU_INPUT_BACK,    /* B */
    MENU_INPUT_NONE
};

/* MenuItem.kind, as menuNavigate reads it: 1..3 can be stepped to by
 * NEXT/PREV, SKIP is passed over by DOWN/UP, END closes the list. Every
 * item in gMenuStates is PLAIN. */
enum MenuItemKind {
    MENU_ITEM_PLAIN = 0,
    MENU_ITEM_SKIP = 3,
    MENU_ITEM_END = 4
};

/* gMenuFadeDir: the fade sprites sliding apart (opening the screen),
 * standing, or sliding together (closing it). */
enum MenuFadeDir {
    MENU_FADE_OPEN = -1,
    MENU_FADE_STILL = 0,
    MENU_FADE_CLOSE = 1
};

/* What a state handler is handed first: the tick's MenuInputCode. A record
 * rather than an s32 *: slotSelUpdate's load order needs the store through
 * it to be a member store (notes/matching/menu.md). */
struct MenuInput {
    /* 0x00 */ s32 code;
};

/* Fog: one definition for 9 files (8010E0D0, 8011C7F0, 801425D0, 8014A5C0, 80182090, 80188F90, 8018E660, 801A6820, 801B4010). The text is src/game/menu.c's. */
struct Fog {
    /* 0x00 */ u8  r;
    /* 0x01 */ u8  g;
    /* 0x02 */ u8  b;
    /* 0x03 */ u8  enable;
    /* 0x04 */ s16 min;
    /* 0x06 */ s16 max;
};

/* Unk801F1B24: one definition for 3 files (8010E0D0, 80117020, 8011C7F0). The text is src/game/menu.c's. */
#ifdef GLOVER_PORT
/* Native view of particle.c's PclTex (frames pointer widened; 0x18 stride). */
struct Unk801F1B24 {
    /* 0x00 */ void *frames;
    /* 0x08 */ s16   count;
    /* 0x0A */ s16   fixedCount;
    /* 0x0C */ char  name[8];
};
#else
struct Unk801F1B24 {
    /* 0x00 */ void *frames;
    /* 0x04 */ u8    pad04[0xC];
}; /* 0x10 */
#endif

/* MenuItem: one definition for 6 files (8010E0D0, 80110520, 80112830, 80114740, 80117020, 80118B70). The text is src/game/title.c's. */
struct MenuItem {
    /* 0x00 */ s32 kind;
    /* 0x04 */ u32 x;
    /* 0x08 */ s32 y;
    /* 0x0C */ void (*onLeave)(void);
    /* 0x10 */ s32 next;
}; /* 0x14 */

/* One slot of a State: called with the tick's input and the State; a
 * non-zero return moves the state machine on to the next slot. */
typedef s32 (*MenuHandler)(MenuInput *input, State *state);

/* State: one definition for 6 files (8010E0D0, 80110520, 80112830, 80114740, 80117020, 80118B70). The text is src/game/menu.c's. */
struct State {
    /* 0x00 */ MenuHandler funcs[MENU_STEPS];
    /* 0x1C */ s32 cur;              /* signed in the four screens (bgtz/blez/slti at 0x80111114,
                                      * 0x80111138, 0x80111B4C, 0x80111D4C and more), unsigned in
                                      * menuNavigate's two bound tests (sltu at 0x8011027C,
                                      * 0x80110328), which cast: EXCEPTIONS.md */
    /* 0x20 */ s32 count;
    /* 0x24 */ MenuItem items[MENU_MAX_ITEMS];
}; /* 0xEC */

s32 timeTrialStart(MenuInput *input, State *state);
void menuFadeClose(void);
void menuFadeWait(void);
void menuFadeOpen(void);
void menuFadeUpdate(void);
void killTitle(void);
/* As src/game/menu.c defines it. (nmetype.c) */
void fgObjCreate(char *name, f32 x, f32 y, f32 z, f32 rx, f32 ry, f32 rz, f32 sx, f32 sy, f32 sz, s32 alpha);
void fgSwingInit(s32 n);
void fgSwingLeaveInit(s32 n);
void fgSwingLeave(s32 n);
void fgSwingArrive(s32 n);
void fgObjsFree(void);
void menuRunState(MenuInput *input);
void actContGame(void);
void cheatStart(s32 mode);
void doMenu(void);
s32 menuNavigate(MenuInput *input, State *state);

extern s32 gMenuExitFade;
extern s32 gMenuReady;
extern s32 gPracticeMode;
extern f32 gMenuTimer;
extern s32 gMenuNextState;
extern s32 gMenuStep;
extern s32 gMenuState;
extern s32 gMenuKeepBanks;
extern s32 gMenuFadeDir;
extern s32 gMenuFadeDone;

/* The four swing slots' kinds, src/game/menu.c's array. (slotsel.c) */
extern s32 gFgSwingDir[];

extern f32 gMenuCursorXOff;

/* The .bss globals of src/game/menu.c, in address order: that file
 * defines them, with its statics, above its #include of this header (the
 * .bss rule). */
extern Backdrop *gMenuBackdrop;
extern f32 gFgSwingAmp[4];
/* [0..3] are the four swing slots' stages. [4] is a word of its own that the
 * screens set each tick and menuRunState clears (the FGObj fade and
 * menuNavigate read it); it is reached through this array
 * (notes/matching/menu.md). */
extern s32 gFgSwingStage[5];
extern ScreenSpr gHighlightB;
extern s32 gMenuCursorX;
extern s32 gMenuCursorY;
extern u8 D_801F6408[0x28];
extern s32 gMenuFadeAlpha;

/* A table of actor pointers: drawScene walks it after the three lists
 * below (five files). */
extern Actor *gFgObjs[];

#endif /* MENU_H */

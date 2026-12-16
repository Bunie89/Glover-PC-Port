#ifndef OPTIONS_H
#define OPTIONS_H

/*
 * src/game/options.c (frontend): the options screen, its music and
 * sound-effect sliders
 */

#include "types.h"

/* The options screen's handlers, state 3 of src/game/menu.c's sMenuStates. */
s32 optionsExit(MenuInput *input, State *state);
s32 optionsUpdate(MenuInput *input, State *state);
s32 optionsStartSway(MenuInput *input, State *state);
s32 optionsInit(MenuInput *input, State *state);

#ifdef GLOVER_PORT
/* The Enhancements pages (MENU_ENHANCEMENTS and below in menu.c's table):
 * one handler set branching on gMenuState (root/display/camera/system). */
s32 enhExit(MenuInput *input, State *state);
s32 enhUpdate(MenuInput *input, State *state);
s32 enhInit(MenuInput *input, State *state);
#endif

#endif /* OPTIONS_H */

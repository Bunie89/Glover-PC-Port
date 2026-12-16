/*
 * player.c -- Glover, the player.
 *
 * The player is the actor gPlayerActor and the record gPlayer (Player, in
 * include/player.h: state timers and locks, the probe and companion actors,
 * the ridden actor, the footprint, the thought bubble, the sound slots), with
 * the counters in gPlayerStats (PSTAT_*: score, garibs, lives, health, the
 * power-up timers, the potion).
 *
 * Entry points: playerInit (level load), playerUpdate (once a frame, from
 * levelUpdate, after input.c's playerControls), playerSetState (from fifteen
 * files), playerDamage / playerDie / playerLoseLife, playerLockInput, and the
 * ride and glove-shape changes (playerLetGoRide, playerRestoreGlove).
 *
 * The state machine: gPlayerActor.stats->state is a PLAYER_STATE_* (45 states,
 * enum PlayerState).  playerSetState enters a state (its clips, contact size,
 * velocities, sounds, and a stateLock that holds it); playerStateUpdate runs
 * the current state's body each frame; and while stateLock is 0 playerUpdate
 * walks the state's row of sPlayerStateTable and enters the first state that
 * playerCanEnterState accepts.  Bodies and other files also call
 * playerSetState, or store a state directly, which skips its entry.
 *
 * [Mn] in a comment points at note n of notes/matching/player.md, which keeps
 * the measurements behind a spelling; each function's "Matching notes" are
 * there too.  notes/subsystems/player.md has the states and their evidence.
 */
#include "common.h"
#include "types.h"
#include "actor.h"
#include "anim.h"
#include "ball.h"
#include "bullet.h"
#include "camera.h"
#include "cheat.h"
#include "collect.h"
#include "collide.h"
#include "crc.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "input.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "nme.h"
#include "nmeai.h"
#include "nmetype.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "records.h"
#include "savegame.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#include "wind.h"
#include "worldobj.h"

/* THIS OBJECT'S INITIALISED DATA: its .data, vram [0x801EEBD0,
 * 0x801EF47C), DEFINED here in the ROM's order (glover.yaml;
 * notes/DATA_HIGH_EXTENTS.md has the extent's evidence, notes/STITCH_FREE.md
 * the rules). The order of these lines is the layout; the three bytes at
 * 0x801EF42D and the two at 0x801EF472 are cc1's `.align 2` ahead of a
 * float. Defined here, ahead of everything, because the transition table
 * below is read by the first function. What no other file reads is static
 * (measured byte-identical, the unreferenced ones included).
 *
 * The motion-blur trail objects of the player's state handler (playerStateUpdate
 * allocates the first as "Blur"). */
static BlurTrail *sPlayerBlur = NULL;
static BlurTrail *sRideBlur = NULL;
/* The identity rotation. */
static Quat sPlayerTargetOrient = { 0.0f, 0.0f, 0.0f, 1.0f };
static f32 sRunLeanScale = -0.4f;
static s32 sSoundCycle = 0;
/* UNKNOWN. Two zero bytes nothing in the ROM references; defined as bytes
 * because sCrawlSfx's address depends on them, the type is not known. */
static u8 D_801EEBF0[2] = { 0, 0 };
/* The sound and the range of a nmeAnimPassed test in playerStateUpdate. */
static s16 sCrawlSfx = 257;
static s32 sCrawlSfxFrame = 275;
static f32 sFrogHopForward = 7.0f;
static f32 sFrogHopUp = 7.0f;
static f32 sTongueDotSteps = 8.0f;
static f32 sTongueFrames = 10.0f;
/* UNKNOWN. Two words nothing references, 10.0f and 1.0f by their bytes,
 * defined as what the bytes say because sTongueDotScale's address depends on
 * them (the D_801EC790 precedent in src/game/input.c). */
static f32 D_801EEC08 = 10.0f;
static f32 D_801EEC0C = 1.0f;
static u16 sTongueDotScale = 28;
static u16 sTongueTipScale = 48;
/* [0] is a reach two functions compare against (here and in
 * src/game/bullet.c); [1..10] the squash-and-stretch steps the player's
 * frame reads by gPlayer.squashStep (1..10). Eleven: the next variable,
 * read by four objects, follows. include/player.h declares both. */
f32 gPlayerSquash[11] = {
    10.0f, 0.07f, 0.082f, 0.09f, 0.082f, 0.07f,
    0.057f, 0.046f, 0.055f, 0.063f, 0.07f,
};
f32 gPlayerSizeScale = 0.05f;
/* Which player state may follow which: row the current state, column the
 * next, 1 where the change is allowed (playerStateAllowed returns an element;
 * playerUpdate walks a row). 45 x 45 by the row stride (cc1's multiply by
 * 45) and the extent: 2025 bytes and the float pad end at 0x801EF430. */
static u8 sPlayerStateTable[45][45] = {
    /*  0 */ { 0, 1, 1, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 1, 0, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0 },
    /*  1 */ { 1, 0, 1, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 1, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0 },
    /*  2 */ { 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0 },
    /*  3 */ { 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /*  4 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /*  5 */ { 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /*  6 */ { 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /*  7 */ { 1, 1, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0 },
    /*  8 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /*  9 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 10 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 11 */ { 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 12 */ { 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 13 */ { 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 14 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 15 */ { 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 16 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 17 */ { 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 18 */ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 19 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 20 */ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 21 */ { 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 22 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 23 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 24 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 25 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 26 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 27 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 28 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 29 */ { 1, 1, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 30 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 31 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 32 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 33 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 34 */ { 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 35 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 36 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 37 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1 },
    /* 38 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0 },
    /* 39 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0 },
    /* 40 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 41 */ { 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 42 */ { 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 43 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    /* 44 */ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
};
static f32 D_801EF430 = 2.0f;
static f32 D_801EF434 = 5.0f;
static f32 sCrawlDamping = 0.2f;
static f32 sLedgePull = 0.5f;
static f32 D_801EF440 = 0.0f;
/* include/player.h declares it. */
f32 gRideAnimScale = 1.5f;
static f32 sRideAnimScaleMin = 1.0f;
static f32 sRideAnimScaleMax = 2.5f;
static f32 D_801EF450 = 2.0f;
static f32 D_801EF454 = 3.5f;
static f32 D_801EF458 = 2.0f;
/* The frames of a blend (gPlayer.blendTimer counts them down). */
static s32 sBlendFrames = 20;
static f32 sLungePush = 0.0f;
/* The period of the hover bob (sineWave). */
static s32 sBobPeriod = 4;
static s32 sBallCopyOneHit = 1;
static u8 sAimHighR = 0xFF;
static u8 sAimHighG = 0x80;
static u8 sAimHighB = 0x00;
static u8 sAimLongR = 0xFF;
static u8 sAimLongG = 0xFF;
static u8 sAimLongB = 0xFF;
/* include/player.h declares it. */
f32 gSteepSlopeY = 0.5f;
static f32 sFootprintBlastScale = 10.0f;

/* THIS OBJECT'S UNINITIALISED GLOBALS: its .bss, vram [0x8028FBA0,
 * 0x802903BC), in the order include/player.h declares them (address
 * order; COMM_IN_ORDER keeps it). The player's state: a rotation, the shin
 * palettes and skins, a vector, the player record (Player, 0x5AC), the
 * power-up timers, the hold vectors and the bullet held, two tables of eight
 * vectors, two pointers and the player actor. Every gap is the global
 * ladder's (notes/DATA_HIGH_EXTENTS.md, which also has why the bases stay
 * where they are declared).
 * All of them stay global, even those only this file uses: the block needs
 * Player from include/player.h above it, and a static in it would need that
 * header below it (include/README.md, the .bss rule). The ROM shows
 * gTakeBallTarget is global: a static's alignment would put it at 0x802901EC
 * (notes/BSS_ALIGNMENT.md). */
Quat gLocateOrient;
TexWord *gShinTexWords[2];
Texture *gGloveTex[2];
Vec3f gTakeBallFollow;
f32 gPlayerDamping;
s32 gSavedContactCount;
Player gPlayer;
s32 gPlayerStats[25];
Vec3f gTakeBallTarget;
s32 gTongueCaught;
Vec3f gPlayerEdgePoint;
Bullet *gTongue;
Vec3f gSavedSpherePos[8];
Vec3f gSavedSphereOffset[8];
TexWord *gShinPalWords[2];
Actor gPlayerActor;

/* ---- records and declarations this file uses ----
 * The records it shares are declared in their owners' headers; what is
 * here is used by this file alone. */

/* A surface the object is in contact with: a plane (normal, then the
 * constant; case 34 evaluates n.p + d on both actors) and a kind byte.
 * vecXZCopy copies its first three floats as a Vec3f. */
typedef struct ObjPlane {
    /* 0x00 */ Vec3f n;     /* lwc1 0x0($v1) at 0x8016EBC8 */
    /* 0x0C */ f32  d;
    /* 0x10 */ Vec3f v[3];  /* its corners: playerFindEdge walks them with a
                                 * 12-byte stride, 0x10($a2) / 0x18($a2) */
    /* 0x34 */ u8   pad34[0x24];
    /* 0x58 */ f32  edgeLen[3];   /* one per edge, -1 for an edge that is not
                                 * tested (playerFindEdge, lwc1 0x58($t0)) */
    /* 0x64 */ u8   pad64[0x10];
    /* 0x74 */ u8   surf;
} Plane;

/* ODDITY: 1 of playerStateUpdate's list: the base of this object is inferred
 * at its low end, 0x8028F9C8 or 0x8028F9C4; include/camera.h has the
 * evidence, notes/matching/player.md the derivation. */
extern Camera gCamera;

extern s16      D_801E7462;
extern s32      gContactCount;
extern s16      gTongueMissFrames;
#ifdef GLOVER_PORT
/* Splat names for gHudMeters[2].value and gHudLivesSpr.x/.y. */
#define D_80284DF0 gHudMeters[2].value
#define D_8028F714 gHudLivesSpr.x
#define D_8028F718 gHudLivesSpr.y
extern SprList   gSprs;
extern ScreenSpr gHudLivesSpr;
#else
extern s32      D_80284DF0;
extern f32      D_8028F714;
extern f32      D_8028F718;
#endif
extern Vec3f     gTonguePath[];

void playerOrientFromNode(void *o, f32 t, s16 lo, s16 hi, f32 dt);
void quatSlerp(Quat *a, Quat *b, f32 t, Quat *out);
void quatTurnTowardLong(Quat *a, Quat *b, f32 t, Quat *out);
void quatFromYawAndNormal(Actor *a, Quat *out, Plane *pl);
void quatTurnToward(Quat *a, Quat *b, f32 c, Quat *d);
MdlNode *mdlFindNode(MdlNode *root, s32 key);
f32 findFloor(Vec3f *pos, Plane **pl, Plat **plat, struct ActCol *col);
void platCarry(Vec3f *arg0, Vec3f *arg1, Vec3f *arg2, Vec3f *arg3, Vec3f *arg4, Quat *arg5, u8 arg6, s32 arg7, Plat *arg8, Plat *arg9);
void actorTopPlane(Actor *a, Plane **best, s32 *bestIdx);
void blurStart(void *a, Vec3f *b, Vec3f *c, u8 arg3, u8 arg4, u8 arg5, u8 arg6);
void blurAddSeg(void *a, Vec3f *b, Vec3f *c);
void blurAdd(void *a);
f32 sqrtf(f32);
int abs(int x);
s32 sprintf(void *buf, void *fmt, ...);

/* This file's own functions, in the order it defines them. */
static s32 playerCanEnterState(s32 state);
static void playerCatapultUpdate(void);
static s32 playerFindEdge(Actor *a, Plane *pl);
static void playerDrivePlats(void);
static s32 playerBallInReach(void);
static void playerCompanionsUpdate(void);
static void playerThrowHigh(Actor *a);
static void playerThrowLong(Actor *a);
static void playerMakeBallCopy(void);
static void playerCheckSlide(Plane *pl);
static void playerRideUpdate(void);
static void playerLetGo(void);
static void playerGloveChangeUpdate(void);
static s32 playerOnBouncyPlat(void);
static void playerMakeFootprint(void);
static void playerFootprintUpdate(void);
static s32 playerCanTakeBall(void);
static void playerThoughtBubble(void *widget);
static void playerFootsteps(void);
static void playerTongueDot(Vec3f *a);
static void playerSoundCycle(void);

/* The textbook pair, as screen.c / objbank.c already define it.
 * MIN(MAX(lo, x), hi) is the ROM's clamp shape (test x<lo, test x<hi, RE-test
 * x<lo): the outer condition is `(x<lo ? lo : x) < hi`, and the inner
 * conditional is expanded twice. */
/* Which side of plane `pl` the point at `v` is on: the plane's normal dotted
 * with it, plus the plane's constant.  `v` is an address, as the shared
 * vector macros take theirs (notes/matching/player.md, playerCanTakeBall). */
#define PLANE_SIDE(pl, v) ((v)->x * (pl)->n.x + (v)->y * (pl)->n.y + (v)->z * (pl)->n.z + (pl)->d)

#ifndef ABS
#define ABS(x) ((x) > 0.0f ? (x) : -(x))
#endif
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

/* The head of this object's .rodata run: the "$Revision:" pair every source
 * file in this ROM emits, as the two `#ident` lines it came from. They have
 * to stay ahead of everything in this file that emits rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

static u8 playerStateAllowed(s32 from, s32 to) {
    return sPlayerStateTable[from][to];
}

/* playerCanEnterState -- may the player go to state `state` now?
 *
 * playerUpdate walks the current state's row of sPlayerStateTable and asks
 * this about each state the row allows; a 1 is followed by
 * playerSetState(state).  One case per target state, each a list of
 * conditions on the pad (stickMag, stickAngle, down[], pressed[],
 * stateFrames[], sincePressed[]), on gControlMode, on the player (ground
 * contact, flags, the state it is in and for how long) and on the ball.  A
 * few cases act as well as answer: 9 drops the player to the ball's height
 * and plays a sound, 14 sets unk08, EDGE_HANG and LEDGE_GRAB turn the player
 * and record the plane and platform found, PUSH counts wallFrames, CAST
 * copies the potion on, LOCATE clears locateGaribs.  BALL asks about ON_BALL by
 * calling itself.  LEDGE_GRAB moves the probe actor 18 units ahead and
 * collides it with the collision scratch saved and restored around the
 * second call, and refuses if a plane the probe touched lies between it and
 * the player.  A failed condition is `break`.
 * Matching notes: notes/matching/player.md, playerCanEnterState. */
static s32 playerCanEnterState(s32 state) {
    Vec3f v;
    Vec3f pos;
    Vec3f off;
    Vec3f dir;
    Plane *pl = NULL;
    Plat *plat;
    s32 i;
    f32 d;
    f32 f;

    VSUB(&v, &gPlayerActor.pos, &gPlayerActor.prevPos);
    switch (state) {
    case PLAYER_STATE_IDLE:
        if (gPlayerActor.stats->state == PLAYER_STATE_SCRIPTED && gPlayerActor.owner != NULL) {
            break;
        }
        if (gPlayerActor.stats->state == PLAYER_STATE_POUND_LAND && ballPlayerOnTop() != 0) {
            break;
        }
        if (gPlayerActor.stats->state == PLAYER_STATE_CAST) {
            return 1;
        }
        if (gPads[gPadPort].stickMag == 0.0f) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.stats->waterState != WATER_OUT && !(gPlayerActor.flags & 0x200000) &&
                (gPlayerActor.col->onGround != 0 || (gPlayerActor.flags & 0x1000))) {
                if (VEC_LEN_XZ(&v) < 1.0f) {
                    return 1;
                }
            }
            if (gPlayerActor.stats->state == PLAYER_STATE_PUSH || gPlayerActor.stats->state == PLAYER_STATE_POUND_LAND) {
                return 1;
            }
            if (gPlayerActor.stats->state == PLAYER_STATE_SLIDE &&
                (gPlayerActor.col->onGround != 0 || (gPlayerActor.flags & 0x1000))) {
                if (VEC_LEN_XZ(&v) < 1.5) {
                    return 1;
                }
                if (gQuake.timer != 0) {
                    return 1;
                }
            }
            if (VEC_LEN_XZ(&v) < 0.3 || gQuake.timer != 0) {
                if (gPlayerActor.col->onGround != 0 || (gPlayerActor.flags & 0x1000)) {
                    if (gPlayerActor.stats->state != 9) {
                        return 1;
                    }
                    if (gPlayerActor.stats->prevState != PLAYER_STATE_ON_BALL && gPlayerActor.stats->prevState != PLAYER_STATE_RIDE) {
                        return 1;
                    }
                }
            }
        }
        break;
    case PLAYER_STATE_WALK:
        if (gPads[gPadPort].stickMag > 5.0f) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (!(gPlayerActor.flags & 0x1000) && gPlayerActor.col->onGround == 0) {
                break;
            }
            if (gPlayerActor.stats->state == PLAYER_STATE_SCRIPTED && gPlayerActor.owner != NULL) {
                break;
            }
            if (gPlayerActor.stats->state == PLAYER_STATE_SLIDE && gPlayerActor.col->onGround != 0 && gPlayerActor.speed < 0.25) {
                return 1;
            }
            if (gPlayerActor.stats->state != PLAYER_STATE_PUSH) {
                return 1;
            }
            v = gPlayer.unk4A8;
            vec3Normalize(&v);
            for (i = 0; i < 4; i++) {
                if (gPlayerActor.col->planes[i] != NULL && gPlayerActor.col->planes[i]->n.y < 0.5 &&
                    v.x * gPlayerActor.col->planes[i]->n.x + v.z * gPlayerActor.col->planes[i]->n.z <
                        -0.7) {
                    return 0;
                }
            }
            return 1;
        }
        break;
    case PLAYER_STATE_AIR:
        if (gPlayerActor.stats->state == PLAYER_STATE_POUND && ballPlayerOnTop() != 0) {
            return 1;
        }
        if (gPads[gPadPort].down[PAD_A] != 0) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.col->onGround == 0 && gPlayerActor.stats->state != PLAYER_STATE_ON_BALL) {
                break;
            }
            if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
                break;
            }
            if (gPlayerActor.stats->state != PLAYER_STATE_POUND) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_BALL:
        if (gBallInactive != 0) {
            break;
        }
        if (gBallState.lostTimer != 0) {
            break;
        }
        if (gPlayerActor.stats->state == PLAYER_STATE_POUND_LAND && playerCanEnterState(PLAYER_STATE_ON_BALL) != 0) {
            break;
        }
        if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
            break;
        }
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_VANISH)] != 0) {
            break;
        }
        if (gBall.stats->warpTimer > 0) {
            break;
        }
        if (gPlayerActor.stats->warpTimer > 0) {
            break;
        }
        if (gPlayer.blendTimer != 0) {
            break;
        }
        if (gPlayerActor.stats->state == 0xF) {
            return 1;
        }
        if (gBall.owner != NULL) {
            break;
        }
        if (ABS(gPlayerActor.pos.y - gBall.pos.y) <= gPlayerActor.radius + gBall.radius) {
            if (gPlayer.unk532 != 0) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_AIM_HIGH:
        if (gPads[gPadPort].down[PAD_B] == 0) {
            break;
        }
        if (gPads[gPadPort].stateFrames[PAD_B] < 5) {
            break;
        }
        if (gControlMode != CONTROL_MODE_NORMAL) {
            break;
        }
        if (ABS(gPlayerActor.pos.y - gBall.pos.y) < gBall.radius * 5.0f) {
            return 1;
        }
        break;
    case 12:
        if (gPads[gPadPort].pressed[PAD_Z] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            return 1;
        }
        break;
    case PLAYER_STATE_THROW_HIGH:
        if (gPlayerActor.stats->prevState == 0x1F) {
            break;
        }
        if (gPads[gPadPort].down[PAD_B] == 0 && gControlMode == CONTROL_MODE_NORMAL) {
            return 1;
        }
        break;
    case PLAYER_STATE_SKID:
        if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
            break;
        }
        if (gPlayerActor.stats->state == PLAYER_STATE_IDLE) {
            if (gPads[gPadPort].stickMag < 5.0f) {
                if (gControlMode != CONTROL_MODE_NORMAL) {
                    break;
                }
                if (gPlayerActor.col->planes[0] == NULL) {
                    break;
                }
                if (gPlayerActor.col->planes[0]->n.y <=
                    1.0f - (1.0f - gPlayerActor.beh->slopeLimit) / gSurfTypes[gPlayerActor.col->planes[0]->surf].slopeDiv) {
                    if (VEC_LEN_XZ(&gPlayerActor.vel) > 0.6) {
                        return 1;
                    }
                }
            }
            break;
        }
        if (gPads[gPadPort].stickMag < 5.0f && gControlMode == CONTROL_MODE_NORMAL &&
            ((gPlayer.gaitPrev == 2 && gPlayer.stateFrames > 10) ||
             (gPlayerActor.col->planes[0] != NULL &&
              gSurfTypes[gPlayerActor.col->planes[0]->surf].slip > 1.0f && VEC_LEN_XZ(&gPlayerActor.vel) > 1.5))) {
            if (gPlayerActor.col->onGround != 0) {
                return 1;
            }
            break;
        }
        if (gPlayerActor.col->onGround != 0) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.stats->state != PLAYER_STATE_WALK) {
                break;
            }
            if (gPlayer.stateFrames < 3) {
                break;
            }
            if (angleDist(gPads[gPadPort].stickAngle3, gPads[gPadPort].stickAngle) > 2.5) {
                if (VEC_LEN_XZ(&gPlayerActor.vel) > 3.0) {
                    return 1;
                }
            }
        }
        break;
    case PLAYER_STATE_CRAWL:
        if (gPads[gPadPort].stickMag != 0.0f) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayer.stateFrames >= 5) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_CROUCH:
        if (gPlayerActor.col->onGround != 0 && gPads[gPadPort].down[PAD_Z] != 0 && gControlMode == CONTROL_MODE_NORMAL &&
            !(gPlayerActor.flags & ACTOR_FLAG_CAP_3D) && gPads[gPadPort].stateFrames[PAD_Z] == 4 && gPlayerActor.stats->state != PLAYER_STATE_CRAWL) {
            return 1;
        }
        if (gPlayerActor.stats->state == PLAYER_STATE_CRAWL && gPads[gPadPort].stickMag == 0.0f && gControlMode == CONTROL_MODE_NORMAL) {
            return 1;
        }
        break;
    case PLAYER_STATE_CROUCH_END:
        if (gPads[gPadPort].down[PAD_Z] == 0 && gControlMode == CONTROL_MODE_NORMAL && gPlayer.inputLock == 0) {
            return 1;
        }
        if (gPlayerActor.col->onGround == 0 && gPlayerActor.stats->state == PLAYER_STATE_CROUCH) {
            return 1;
        }
        break;
    case PLAYER_STATE_AIM_LONG:
        if (gPads[gPadPort].down[PAD_A] != 0) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPads[gPadPort].stateFrames[PAD_A] >= 3) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_THROW_LONG:
        if (gPads[gPadPort].down[PAD_A] == 0 && gControlMode == CONTROL_MODE_NORMAL) {
            return 1;
        }
        break;
    case 9:
        if (gPads[gPadPort].pressed[PAD_Z] != 0) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if ((gPlayerStats[PSTAT_POWERUP(POWERUP_POWER)] != 0 || gPlayerStats[PSTAT_POWERUP(POWERUP_BEARING)] != 0) && gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] == 0) {
                gPlayerActor.pos.y = gBall.pos.y;
            }
            sfxPlayAt(0xA8, &gPlayerActor.pos, 0x64, 0x80);
            return 1;
        }
        break;
    case 13:
        if (gPlayer.fallFrames >= 3) {
            return 1;
        }
        break;
    case 14:
        if ((gControlMode == CONTROL_MODE_BALL_CAM && gPads[gPadPort].down[PAD_A] == 0 && gPads[gPadPort].sincePressed[PAD_A] < 6) ||
            (gPads[gPadPort].down[PAD_B] == 0 && gControlMode != CONTROL_MODE_LOOK && gPads[gPadPort].sincePressed[PAD_B] < 6)) {
            gPlayer.unk08 = 1;
            return 1;
        }
        break;
    case 15:
        if (gPlayerActor.stats->state == 0xE && gPlayer.stateFrames < 2) {
            break;
        }
        f = gPlayerActor.pos.y - gBall.pos.y;
        if (f < gBall.col->spheres[0].radius - 9.0 + 5.0 &&
            gBall.shadow->groundDist < gBall.col->spheres[0].radius - 9.0 + 20.0 && gBall.vel.y < 0.0f) {
            return 1;
        }
        if (f < gBall.col->spheres[0].radius - 9.0 + 5.0 && gBall.stats->waterState != WATER_OUT &&
            gBall.vel.y < 0.0f) {
            return 1;
        }
        if (gBall.shadow->groundDist < D_801EF434 && gBall.vel.y > 0.0f && gBall.vel.y < D_801EF430) {
            return 1;
        }
        break;
    case 16:
        if (gPads[gPadPort].down[PAD_A] != 0) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.pos.y - gBall.pos.y < gBall.radius * 1.5) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_LAND:
        if (gPlayerActor.col->onGround == 1 || (gPlayerActor.flags & 0x1000)) {
            if (gPlayer.stateFrames < 2) {
                break;
            }
            if (gPlayer.catapult == NULL) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_POUND:
        if (gPads[gPadPort].pressed[PAD_Z] != 0) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.vel.y > -9.0f) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_POUND_LAND:
        if (gPlayerActor.col->onGround == 1 || (gPlayerActor.flags & 0x1000)) {
            return 1;
        }
        if (ballPlayerOnTop() != 0) {
            return 1;
        }
        break;
    case PLAYER_STATE_ON_BALL:
        if (ballPlayerOnTop() != 0) {
            return 1;
        }
        break;
    case PLAYER_STATE_LUNGE:
        if (gPlayerActor.col->onGround == 0) {
            break;
        }
        if (gPads[gPadPort].down[PAD_Z] != 0) {
            break;
        }
        if (gControlMode != CONTROL_MODE_NORMAL) {
            break;
        }
        if (gPads[gPadPort].sincePressed[PAD_Z] > 0 && gPads[gPadPort].sincePressed[PAD_Z] < 6) {
            if (!(gPlayerActor.flags & ACTOR_FLAG_CAP_3D)) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_EDGE_HANG:
        if (gPlayerActor.col->onGround == 0) {
            break;
        }
        if (gPlayerActor.col->plats[0] != NULL && (gPlayerActor.col->plats[0]->flags & PLAT_FLAG_CARRIES)) {
            break;
        }
        if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
            break;
        }
        if (gPlayerActor.speed > 0.0f) {
            if ((gPlayerActor.speed < 3.0 && gPads[gPadPort].stickMag < 50.0f) || gPlayerActor.stats->state == PLAYER_STATE_SKID) {
                if (gControlMode != CONTROL_MODE_NORMAL) {
                    break;
                }
                d = findFloor(&gPlayer.unk030.pos, &pl, &plat, NULL);
                if (gPlayerActor.shadow->ground == NULL) {
                    break;
                }
                if (gPlayerActor.shadow->ground->n.y > 0.92) {
                    if (d - gPlayerActor.shadow->groundDist > 30.0f || d < 0.0f) {
                        if (playerFindEdge(&gPlayer.unk030, gPlayerActor.shadow->ground) != 0) {
                            gPlayerActor.targetRot.y = gPlayerActor.rot.y = angleWrap(gPlayerActor.rot.y + 3.141592654);
                            gPlayer.unk4BC = gPlayerActor.col->plats[0];
                            gPlayer.unk4D4[0] = gPlayerActor.shadow->ground;
                            return 1;
                        }
                    }
                }
            }
        }
        break;
    case PLAYER_STATE_LEDGE_GRAB:
        if (gPlayerActor.col->onGround != 0 && !(gPlayerActor.col->contactFlags & 2)) {
            break;
        }
        if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
            break;
        }
        if (gPlayerActor.shadow->groundDist > 45.0f || gPlayerActor.shadow->groundDist < 0.0f) {
            d = findFloor(&gPlayer.probe.pos, &pl, &plat, NULL);
            if (pl != NULL && !(plat != NULL && (plat->flags & PLAT_FLAG_CARRIES)) && pl->n.y > 0.92 &&
                (d < 12.0 && d > 0.0f)) {
                f = gPlayerActor.rot.y;
                gPlayer.ledgeDepth = d;
                if (playerFindEdge(&gPlayer.probe, pl) == 0) {
                    break;
                }
                off.x = 0.0f;
                off.z = 18.0f;
                off.y = gProbeHeight;
                vec3RotateY(&off, &off, f);
                VADD(&gPlayer.probe.pos, &gPlayerActor.pos, &off);
                pos = gPlayer.probe.pos;
                gPlayer.probe.prevPos = gPlayerActor.pos;
                actorPlaceSpheres(&gPlayer.probe);
                gSavedContactCount = gContactCount;
                for (i = 0; i < 8; i++) {
                    gSavedSphereOffset[i] = gSphereOffset[i];
                    gSavedSpherePos[i] = gSpherePos[i];
                }
                actorCollideWorld(&gPlayer.probe);
                gCollideRecordOnly = 0;
                for (i = 0; i < 8; i++) {
                    gSphereOffset[i] = gSavedSphereOffset[i];
                    gSpherePos[i] = gSavedSpherePos[i];
                }
                gPlayer.probe.pos = pos;
                gContactCount = gSavedContactCount;
                /* UNINITIALISED READ, the ROM's own: `dir` is written only
                 * when the probe's first plane is there. [M1] */
                for (i = 0; i < 4; i++) {
                    if (gPlayer.probe.col->planes[i] != NULL) {
                        if (i == 0) {
                            dir = off;
                            vecXZNormalize(&dir);
                            dir.x = dir.x * gPlayer.probe.col->spheres[0].radius;
                            dir.z = dir.z * gPlayer.probe.col->spheres[0].radius;
                        }
                        pl = gPlayer.probe.col->planes[i];
                        vecXZAdd(&off, &gPlayer.probe.pos, &dir);
                        off.y = gPlayer.probe.pos.y;
                        if (PLANE_SIDE(pl, &off) * PLANE_SIDE(pl, &gPlayerActor.pos) < 0.0f) {
                            gPlayerActor.rot.y = gPlayerActor.targetRot.y = f;
                            return 0;
                        }
                    }
                }
                gPlayer.unk4D0 = plat;
                return 1;
            }
            gPlayer.ledgeDepth = -1.0f;
        }
        break;
    case PLAYER_STATE_LEDGE_CLIMB:
        if (gPads[gPadPort].pressed[PAD_A] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            return 1;
        }
        if (gPads[gPadPort].stickMag != 0.0f) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (angleDist(gPlayerActor.rot.y,
                              angleWrap(-gPads[gPadPort].stickAngle + 3.141592654 + gCamEye.rot.y)) >
                1.570796327) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_EDGE_CLIMB:
        if (gPads[gPadPort].pressed[PAD_A] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            return 1;
        }
        if (gPads[gPadPort].stickMag != 0.0f) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.stats->state != PLAYER_STATE_EDGE_HANG) {
                break;
            }
            if (angleDist(gPlayerActor.rot.y,
                              angleWrap(-gPads[gPadPort].stickAngle + gCamEye.rot.y)) > 1.570796327) {
                return 1;
            }
        }
        break;
    case PLAYER_STATE_LEDGE_DROP:
        if (gPads[gPadPort].pressed[PAD_Z] != 0) {
            return 1;
        }
        if (gPads[gPadPort].stickMag != 0.0f) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.stats->state == PLAYER_STATE_EDGE_HANG) {
                if (angleDist(gPlayerActor.rot.y,
                                  angleWrap(-gPads[gPadPort].stickAngle + gCamEye.rot.y)) < 1.570796327) {
                    return 1;
                }
            } else {
                if (angleDist(gPlayerActor.rot.y,
                                  angleWrap(-gPads[gPadPort].stickAngle + 3.141592654 +
                                                gCamEye.rot.y)) < 1.570796327) {
                    return 1;
                }
            }
        }
        break;
    case PLAYER_STATE_PUSH:
        if (gPads[gPadPort].stickMag != 0.0f) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.col->onGround == 0) {
                break;
            }
            if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
                break;
            }
            v = gPlayer.unk4A8;
            vec3Normalize(&v);
            for (i = 0; i < 4; i++) {
                if (gPlayerActor.col->planes[i] != NULL && gPlayerActor.col->planes[i]->n.y < 0.5 &&
                    v.x * gPlayerActor.col->planes[i]->n.x + v.z * gPlayerActor.col->planes[i]->n.z <
                        -0.7) {
                    if (gPlayer.wallFrames++ < 3) {
                        break;
                    }
                    gPlayerActor.targetRot.x = atan2Table(gPlayerActor.col->planes[i]->n.y,
                                                       VEC_LEN_XZ(&gPlayerActor.col->planes[i]->n));
                    return 1;
                }
            }
            if (i >= 4) {
                gPlayer.wallFrames = 0;
            }
        }
        break;
    case 30:
        if (gPads[gPadPort].down[PAD_A] != 0) {
            break;
        }
        if (gControlMode != CONTROL_MODE_NORMAL) {
            break;
        }
        if (gPads[gPadPort].sincePressed[PAD_A] < 4) {
            return 1;
        }
        break;
    case 31:
        if (playerBallInReach() != 0) {
            return 1;
        }
        break;
    case PLAYER_STATE_CAST:
        if (gPlayer.unk04 != 0) {
            break;
        }
        if (gPads[gPadPort].down[PAD_R] != 0) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerStats[PSTAT_POTION] == POWERUP_NONE && !(gCheatsOn & CHEAT_BIT(CHEAT_LOCATE_GARIBS)) && gCanLocateGaribs == 0) {
                break;
            }
            gPlayerStats[24] = gPlayerStats[PSTAT_CAST] = gPlayerStats[PSTAT_POTION];
            return 1;
        }
        break;
    case PLAYER_STATE_TAKE_BALL:
        if (gPads[gPadPort].pressed[PAD_B] != 0 ||
            (gPads[gPadPort].down[PAD_B] != 0 && gPlayerActor.stats->state == PLAYER_STATE_LOCATE && gPlayer.locateGaribs == 0)) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
                break;
            }
            if (playerCanTakeBall() != 0) {
                return 1;
            }
        }
        break;
    case 37:
        if (gPlayerActor.col->onGround != 0 ||
            (gPlayerActor.col->planes[0] != NULL && gPlayerActor.col->planes[0]->n.y > 0.0f)) {
            if (gPlayerActor.stats->state != 0x27) {
                return 1;
            }
            if (gPlayer.hopCount >= 2) {
                return 1;
            }
        }
        break;
    case 38:
        if (gPads[gPadPort].down[PAD_A] != 0) {
            if (gControlMode != CONTROL_MODE_NORMAL) {
                break;
            }
            if (gPlayerActor.col->onGround == 0) {
                break;
            }
            if (angleDist(gPlayerActor.rot.y, gPlayerActor.targetRot.y) < 0.1) {
                return 1;
            }
        }
        break;
    case 39:
        if (gControlMode != CONTROL_MODE_NORMAL) {
            break;
        }
        if (gPads[gPadPort].down[PAD_B] == 0) {
            break;
        }
        if (gPlayerActor.col->onGround == 0) {
            break;
        }
        if (angleDist(gPlayerActor.rot.y, gPlayerActor.targetRot.y) < 0.1) {
            return 1;
        }
        break;
    case PLAYER_STATE_LOCATE:
        if (gBallInactive != 2 || gGameState[0].level == LEVEL_WAYROOM || gGameState[0].level == LEVEL_CAVE ||
            (gGameState[0].level >= LEVEL_HUB_1 && gGameState[0].level <= LEVEL_HUB_7)) {
            if (gPads[gPadPort].down[PAD_B] == 0) {
                break;
            }
            if (playerCanTakeBall() != 0) {
                break;
            }
            if (gPlayerActor.vel.y > -9.0f) {
                gPlayer.locateGaribs = 0;
                return 1;
            }
        }
        break;
    case 44:
        if (gPads[gPadPort].down[PAD_Z] != 0) {
            return 1;
        }
        break;
    }
    return 0;
}

/* playerSetState -- puts the player into state `state`.
 *
 * playerCanEnterState says whether the player may go to a state; this enters
 * it.  Ahead of the switch: powerUpEnd(6) on leaving state 0x21; the camera
 * put back on the player if it was following gTakeBallFollow; a return if
 * stateLock is set while a cameo runs; then the old state goes to
 * stats->prevState, the time in state is zeroed after being read into
 * `prev`, the ball's moveSpeed is 13 and the probe's flag 0x10 is cleared.  Each
 * case starts the state's clips (animPlay), may set stateLock, scales the
 * player's contact size (playerScaleSize) and does what the move needs: the
 * jump's velocity from gPlayerSizeScale, a sound, the ball taken or pushed,
 * the camera's target.  Case 9 probes ahead as playerCanEnterState's
 * LEDGE_GRAB does, with the probe's sizes set to 26 for the collision and
 * restored, and pushes the ball or the player by what it finds.  CAST
 * switches on the potion (gPlayerStats[PSTAT_CAST]): a sound, a clip and two
 * lights; potion 15 instead goes to LOCATE or becomes state 0x29.  Case 44
 * makes the bullet gTongue and sizes its sprite.  LAND and POUND_LAND may
 * go on to AIR, and CAST to LOCATE, by calling this again.
 * Matching notes: notes/matching/player.md, playerSetState. */
void playerSetState(s32 state) {
    Vec3f v;
    Plane *pl;
    s32 i;
    s32 prev = gPlayer.stateFrames;
    s32 found;
    f32 rad;
    f32 kick;
    f32 rate;
    s32 count;
    LightNode *l;

    if (gPlayerActor.stats->state == 0x21) {
        powerUpEnd(POWERUP_BLADES);
    }
    if (gCamera.follow == &gTakeBallFollow) {
        gCamera.follow = &gPlayerActor.pos;
        gCamera.lead = &gPlayerActor.vel;
    }
    if (gPlayer.stateLock != 0 && gGameState[0].cameoActive != 0) {
        return;
    }
    if (state == PLAYER_STATE_HURT && playerHoldsBall() != 0) {
        ballLetGo();
    }
    gPlayerActor.stats->prevState = gPlayerActor.stats->state;
    gPlayerActor.stats->state = state;
    gBall.beh->moveSpeed = 13.0f;
    gPlayer.stateFrames = 0;
    gPlayer.unk0C = 0;
    gPlayer.probe.flags &= ~ACTOR_FLAG_HIT_WORLD;
    actorUpdateRadius(&gPlayerActor);
    if (state != PLAYER_STATE_LEDGE_GRAB && state != PLAYER_STATE_LEDGE_CLIMB) {
        gPlayer.unk4D0 = NULL;
    }
    switch (state) {
    case PLAYER_STATE_IDLE:
        if (gPlayerActor.anim->seg == 0x3D) {
            gPlayerActor.anim->speed = 0.666f;
            animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
        } else if (gPlayerActor.stats->prevState == PLAYER_STATE_PUSH) {
            animPlay(&gPlayerActor, 0x34, 0, 0, 0.0f);
            animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
        } else if (gPlayerActor.anim->qSeg[0] != 0x2A) {
            if (gPlayerActor.anim->seg == 7) {
                animClearQueue(&gPlayerActor);
                animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
            } else {
                animPlay(&gPlayerActor, 0x2A, 1, 0, 0.0f);
            }
        }
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        break;
    case PLAYER_STATE_WALK:
        if (gPlayer.idleFrames > 400) {
            animPlay(&gPlayerActor, 7, 0, 0, 1.0f);
            animPlay(&gPlayerActor, 0x18, 1, 1, 0.0f);
            gPlayer.gait = 0;
        } else {
            if (gPlayerActor.stats->prevState == PLAYER_STATE_PUSH) {
                animPlay(&gPlayerActor, 0x34, 0, 0, 0.0f);
                gPlayerActor.anim->speed *= 2.0f;
                animPlay(&gPlayerActor, 0x18, 1, 1, 0.0f);
            } else {
                animPlay(&gPlayerActor, 0x18, 1, 0, 0.0f);
            }
            gPlayer.gait = -1;
        }
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        break;
    case PLAYER_STATE_SKID:
        gPlayerActor.damping = 0.85f;
        playerLockInput(8);
        gPlayer.stateLock = 8;
        animPlay(&gPlayerActor, 0x3D, 0, 0, 0.0f);
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        gPlayerActor.targetRot.y = gPlayerActor.rot.y;
        sfxPlayAt(0x96, &gPlayerActor.pos, 0x32, 0x80);
        break;
    case PLAYER_STATE_AIR:
        gPlayerActor.beh->moveSpeed = 7.0f;
        if (gPlayerActor.stats->prevState == PLAYER_STATE_ON_BALL) {
            gPlayer.unk04 = 5;
            if (gBall.stats->waterState != WATER_OUT) {
                gBall.vel.y = -5.0f;
            }
            ballLetGo();
        }
        gPlayer.airJumpUsed = 0;
        animClearQueue(&gPlayerActor);
        animPlay(&gPlayerActor, 0x2C, 0, 0, 0.0f);
        if (gBall.beh->squashMax != 0.0f && gPlayerActor.stats->prevState == PLAYER_STATE_POUND && gPlayerActor.col->onGround == 0) {
            actorSquash(&gBall, &gUpAxisAngle.xyz, 10.0f, gBall.beh->squashMax);
            gPlayerActor.vel.y = gPlayerSizeScale * 15.0 / 0.05;
            sfxPlayAt(0x13, &gBall.pos, 0x64, 0x80);
        } else {
            gPlayerActor.vel.y = gPlayerSizeScale * 7.0 / 0.05;
        }
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        sfxPlayAt(randInt(2) + 0xF9, &gPlayerActor.pos, 0x6E, 0x82);
        gPlayer.stateLock = 1;
        gPlayerActor.damping = gPlayerDamping;
        if (gPlayer.lastState == PLAYER_STATE_ON_BALL && gBall.beh->squashMax != 0.0f) {
            gPlayerActor.vel.x = gPlayerActor.vel.z = 0.0f;
            gPlayerActor.vel.y += (f32)gPlayer.hopCount * 1.2;
            if (gPlayer.hopCount < 3) {
                gPlayer.hopCount++;
            }
            sfxPlayAt(0x13, &gBall.pos, gPlayer.hopCount * 20 + 0x32, gPlayer.hopCount * 10 + 0x64);
        }
        if (gPlayerActor.col->plats[0] != NULL && gPlayerActor.col->plats[0]->bounce != 0.0f) {
            gPlayerActor.vel.y += (f32)gPlayer.bounceCount * 2.0;
            if (gPlayer.bounceCount < 4) {
                gPlayer.bounceCount++;
            }
        }
        break;
    case PLAYER_STATE_BALL:
        gBallTaken = 1;
        if (gPlayerActor.stats->prevState != 0xC && gPlayerActor.stats->prevState != 0xF) {
            /* Actor +0x64 is copied whole (three lw/sw, 0x80167D5C..0x80167D74):
             * it is a Vec3f, and include/maths.h has it as one since this copy. */
            gBall.vel = gBall.prevVel;
            playerEaseToPushSpot();
            if (gPlayerStats[PSTAT_POWERUP(POWERUP_BOOMER)] != 0 && gBallState.boomerFrames >= 0x32) {
                VSCALE(&gBall.vel, 0.35);
            }
            gPlayerActor.vel = gBall.vel;
            if (gPlayerActor.stats->prevState != PLAYER_STATE_TAKE_BALL) {
                animPlay(&gPlayerActor, 0x36, 0, 0, 0.0f);
            }
            gPlayer.stateLock = 4;
            gBall.owner = &gPlayerActor;
            /* Stored again below with nothing reading it between: the ROM has
             * both, `sb $zero` at 0x80167E74 and 0x80167EB4 (2707 words
             * without this one). */
            gPlayer.letGoFrames = 0;
            gBallState.ownerTimer = 0;
            gPlayerActor.shadow->alphaTo = 0;
            gPlayerActor.shadow->alphaStep = 0x14;
            gCamera.lookSpeedDelay = 1;
            gCamera.lookSpeed = 0.0f;
        }
        gPlayer.letGoFrames = 0;
        gPlayerActor.col->spheres[0].targetRadius = gBall.col->spheres[0].targetRadius + 0.05;
        gBallState.boomerFrames = 0;
        gBall.flags |= ACTOR_FLAG_GRAVITY;
        break;
    case PLAYER_STATE_AIM_LONG:
        animPlay(&gPlayerActor, 0x48, 0, 0, 1.0f);
        animPlay(&gPlayerActor, 0x49, 1, 1, 0.0f);
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 8.0f);
        break;
    case PLAYER_STATE_THROW_LONG:
        animPlay(&gPlayerActor, 0x47, 0, 0, 1.0f);
        gBall.rot = gPlayerActor.rot;
        gPlayer.stateLock = 3;
        gPlayer.actionDelay = 1;
        gPlayer.unk04 = 10;
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        gPlayerActor.shadow->alphaTo = 0xFF;
        gPlayerActor.shadow->alphaStep = 0x1E;
        gBall.stats->unk0A = 0;
        break;
    case 9:
        gPlayerActor.damping = 0.8f;
        animPlay(&gPlayerActor, 0x35, 0, 0, 0.6f);
        gPlayer.stateLock = 5;
        gPlayer.probe.pos = gPlayerActor.pos;
        gPlayer.probe.prevPos = gPlayerActor.pos;
        rad = gPlayer.probe.col->spheres[0].radius;
        gPlayer.probe.radius = gPlayer.probe.col->spheres[0].targetRadius =
            gPlayer.probe.col->spheres[0].radius = 26.0f;
        actorPlaceSpheres(&gPlayer.probe);
        gSavedContactCount = gContactCount;
        for (i = 0; i < 8; i++) {
            gSavedSphereOffset[i] = gSphereOffset[i];
            gSavedSpherePos[i] = gSpherePos[i];
        }
        actorCollideWorld(&gPlayer.probe);
        gCollideRecordOnly = 0;
        for (i = 0; i < 8; i++) {
            gSphereOffset[i] = gSavedSphereOffset[i];
            gSpherePos[i] = gSavedSpherePos[i];
        }
        gPlayer.probe.pos = gPlayerActor.pos;
        gContactCount = gSavedContactCount;
        gPlayer.probe.radius = gPlayer.probe.col->spheres[0].targetRadius =
            gPlayer.probe.col->spheres[0].radius = rad;
        found = 0;
        for (i = 0; i < 4; i++) {
            if (gPlayer.probe.col->planes[i] != NULL && gPlayer.probe.col->planes[i]->n.y < 0.7) {
                v.x = 0.0f;
                v.y = 0.0f;
                v.z = 1.0f;
                vec3RotateY(&v, &v, gPlayerActor.rot.y);
                if (VDOT(&v, &gPlayer.probe.col->planes[i]->n) > 0.2) {
                    found = 1;
                    break;
                }
            }
        }
        if (found) {
            actorPushAlongHeading(&gPlayerActor, &gBall, 4.0f, gBall.beh->maxSpeed);
        } else {
            actorAccelFacing(&gPlayerActor, -10.0f, gPlayerActor.beh->maxSpeed);
            gPlayerActor.vel.y += 1.0f;
        }
        ballLetGo();
        gPlayer.unk04 = 10;
        break;
    case PLAYER_STATE_CROUCH:
        if (gPlayerActor.stats->prevState != PLAYER_STATE_CRAWL) {
            animPlay(&gPlayerActor, 0x24, 0, 0, 0.0f);
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 4.0f);
            gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius;
            gPlayer.stateLock = 0x40C;
            playerLockInput(8);
            gPlayerActor.beh->moveSpeed = 17.0f;
        } else {
            gPlayerActor.anim->loop = 0;
        }
        break;
    case PLAYER_STATE_CRAWL:
        animPlay(&gPlayerActor, 0x23, 1, 0, 0.0f);
        gPlayerActor.beh->damping = gPlayerActor.damping = sCrawlDamping;
        break;
    case PLAYER_STATE_CROUCH_END:
        /* The condition in the positive, as the ROM tests it. [M2] */
        if (gPlayerActor.stats->prevState == PLAYER_STATE_CROUCH && prev < 4 && gPlayerActor.anim->seg != 0x23) {
        } else {
            animPlay(&gPlayerActor, 0x25, 0, 0, 0.0f);
            animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
            gPlayerActor.vel.y += 4.0f;
            gPlayer.stateLock = 6;
            playerScaleSize(&gPlayerActor.col->spheres[0].radius, 1.0f);
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        }
        gPlayerActor.beh->moveSpeed = 7.0f;
        gPlayerActor.beh->damping = 0.8f;
        gPlayerActor.damping = gPlayerDamping;
        break;
    case 12:
        gPlayerActor.rot.x = gPlayerActor.targetRot.x = 0.0f;
        animPlay(&gPlayerActor, 0x4B, 0, 0, 0.0f);
        gPlayer.stateLock = 5;
        gPlayerActor.col->spheres[0].targetRadius = gBall.col->spheres[0].targetRadius + 0.05;
        break;
    case PLAYER_STATE_AIM_HIGH:
        if (gPlayerActor.stats->prevState == PLAYER_STATE_BALL) {
            animPlay(&gPlayerActor, 0x44, 0, 0, 0.7f);
        } else {
            animPlay(&gPlayerActor, 0x44, 0, 1, 2.0f);
            gPlayerActor.vel.x *= 0.3;
            gPlayerActor.vel.y = 0.0f;
            gPlayerActor.vel.z *= 0.3;
        }
        if (gPlayerActor.col->onGround == 0) {
            gPlayerActor.flags &= ~ACTOR_FLAG_GRAVITY;
        }
        gPlayer.unk08 = 0;
        gPlayer.stateLock = 4;
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 19.0f);
        break;
    case PLAYER_STATE_THROW_HIGH:
        gPlayer.stateLock = 10;
        gPlayer.actionDelay = 1;
        gPlayerActor.shadow->alphaTo = 0xFF;
        gPlayerActor.shadow->alphaStep = 0x1E;
        gBall.stats->unk0A = 0;
        break;
    case 13:
        animPlay(&gPlayerActor, 0x2C, 0, 0, 0.0f);
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        break;
    case 15:
        animPlay(&gPlayerActor, 0x1C, 0, 0, 0.7f);
        gPlayer.stateLock = 0x404;
        gPlayerActor.col->spheres[0].targetRadius = gBall.col->spheres[0].targetRadius + 0.05;
        break;
    case 14:
        gBall.owner = &gPlayerActor;
        gBallState.ownerTimer = 0;
        gPlayer.letGoFrames = 0;
        gPlayerActor.shadow->alphaTo = 0;
        gPlayerActor.shadow->alphaStep = 0x1E;
        animPlay(&gPlayerActor, 0x37, 0, 0, 0.0f);
        gPlayerActor.col->plats[0] = gPlayerActor.col->plats[1] = gPlayerActor.col->plats[2] =
            gPlayerActor.col->plats[3] = NULL;
        gPlayerActor.col->onGround = 0;
        gPlayerActor.col->planes[0] = NULL;
        actorTopPlane(&gBall, &pl, &i);
        if (pl != NULL && pl->n.y > 0.1) {
            gBall.vel.y = gPlayerSizeScale * 84.0 / 0.05 / MIN(MAX(gBall.beh->mass, 10.0f), 15.0);
        }
        gBall.beh->moveSpeed = ballBounceMoveSpeed();
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 12.0f);
        gBall.stats->unk0A = 0;
        break;
    case 16:
        animPlay(&gPlayerActor, 0x47, 0, 0, 1.0f);
        gBall.rot = gPlayerActor.rot;
        gBall.pos = gPlayerActor.pos;
        gPlayer.stateLock = 9;
        gPlayer.actionDelay = 1;
        gPlayer.unk08 = 0;
        gPlayer.unk04 = 10;
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        gPlayerActor.shadow->alphaTo = 0xFF;
        gPlayerActor.shadow->alphaStep = 0x1E;
        break;
    case PLAYER_STATE_LAND:
        /* Two calls, as the ROM has them (0x80168A10, 0x80168A20). */
        if (playerOnBouncyPlat() != 0 || (playerOnBouncyPlat() != 0 && gPlayerActor.prevVel.y < -12.0)) {
            playerSetState(PLAYER_STATE_AIR);
            break;
        }
        gPlayer.bounceCount = 0;
        gPads[gPadPort].sincePressed[PAD_Z] = 100;
        if (gPlayerActor.stats->prevState == 9) {
            sfxPlayAt(0x9A, &gPlayerActor.pos, 0x5A, 0x80);
        }
        animPlay(&gPlayerActor, 0x2D, 0, 0, 0.8f);
        animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
        if (gPads[gPadPort].down[PAD_A] == 0) {
            if (gPads[gPadPort].stickMag == 0.0f) {
                gPlayerActor.vel.x *= 0.7;
                gPlayerActor.vel.z *= 0.7;
            }
            gPlayer.stateLock = 3;
        }
        if (gPlayerActor.col->onGround != 0) {
            footprintStep(4);
            footprintStep(-4);
        }
        break;
    case PLAYER_STATE_POUND:
        sfxPlayAt(0xA8, &gPlayerActor.pos, 0x64, 0x80);
        animPlay(&gPlayerActor, 0x3E, 0, 0, 2.0f);
        gPlayer.stateLock = 4;
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 16.0f);
        break;
    case PLAYER_STATE_POUND_LAND:
        if (gPlayerActor.col->onGround != 0) {
            footprintStep(0);
        }
        v = gPlayerActor.pos;
        v.y -= 10.0f;
        gPlayer.stateLock = 3;
        if (gPlayer.bubbleFlags & 1) {
            gPlayerActor.vel.y = 0.0f;
            break;
        }
        if (gPlayerActor.col->contactFlags != 0) {
            sfxPlayAt(0xA6, &gPlayerActor.pos, 0x64, 0x80);
            pclRing(&v, 8, 4.0f);
            playerMakeFootprint();
            if (playerOnBouncyPlat() != 0) {
                playerSetState(PLAYER_STATE_AIR);
            }
        }
        break;
    case PLAYER_STATE_ON_BALL:
        kick = ABS(gPlayerActor.vel.y / 25.0f);
        if (gBall.beh->squashMax != 0.0f) {
            sfxPlayAt(0x13, &gBall.pos,
                          (-gPlayerActor.prevVel.y * 2.0f < 50.0f) ? 100 : -gPlayerActor.prevVel.y * 2.0f + 50.0f, 0x80);
            actorSquash(&gBall, &gUpAxisAngle.xyz, kick, gBall.beh->squashMax);
        }
        if (gPlayerActor.stats->prevState != PLAYER_STATE_POUND_LAND) {
            animPlay(&gPlayerActor, 0x2D, 0, 0, 0.0f);
            animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
        }
        gBall.owner = &gPlayerActor;
        gBallState.ownerTimer = 0;
        gPlayer.letGoFrames = 0;
        gPlayer.gait = -1;
        if (gPlayerActor.stats->prevState != PLAYER_STATE_AIR) {
            gPlayer.stateLock = 0xF;
        }
        gPlayerActor.shadow->alphaTo = 0;
        gPlayerActor.shadow->alphaStep = 0x1E;
        vecXZAddScaled(&gBall.vel, &gBall.vel, &gPlayerActor.vel,
                      gPlayerActor.beh->mass / (MAX(10.0f, gBall.beh->mass) * 1.5));
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius;
        break;
    case PLAYER_STATE_LUNGE:
        animPlay(&gPlayerActor, 0x1D, 0, 0, 0.8f);
        gPlayer.stateLock = 0x405;
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 17.0f);
        gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
        break;
    case PLAYER_STATE_EDGE_HANG:
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 2.0f);
        gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius;
        gPlayerActor.vel = gVec3Zero;
        gPlayer.stateLock = 0x14;
        animPlay(&gPlayerActor, 0x3C, 0, 0, 0.0f);
        animPlay(&gPlayerActor, 0x12, 0, 1, 0.0f);
        gPlayerActor.shadow->alphaTo = 0;
        gPlayerActor.shadow->alphaStep = 0x1E;
        break;
    case PLAYER_STATE_LEDGE_GRAB:
        sfxPlayAt(randInt(4) + 0x101, &gPlayerActor.pos, 0x64, 0x80);
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 2.0f);
        gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius;
        gPlayer.probe.flags |= ACTOR_FLAG_HIT_WORLD;
        animPlay(&gPlayerActor, 0x1F, 0, 0, 0.0f);
        animPlay(&gPlayerActor, 0x21, 1, 1, 0.0f);
        gPlayer.probe.rot.y = gPlayerActor.targetRot.y;
        gPlayerActor.vel = gVec3Zero;
        gPlayer.stateLock = 0x14;
        vecXZCombine(&gPlayerEdgePoint, &gPlayerEdgePoint, 0.8f, &gPlayerActor.pos, 0.2f);
        break;
    case PLAYER_STATE_LEDGE_CLIMB:
        sfxPlayAt(randInt(4) + 0x101, &gPlayerActor.pos, 0x64, 0x80);
        animPlay(&gPlayerActor, 0x22, 0, 0, 0.0f);
        animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        gPlayerEdgePoint = gPlayer.probe.pos;
        gPlayerEdgePoint.y += 16.0f;
        gPlayer.stateLock = 10;
        break;
    case PLAYER_STATE_EDGE_CLIMB:
        sfxPlayAt(SFX_EDGE_CLIMB, &gPlayerActor.pos, 0x78, 0x80);
        animPlay(&gPlayerActor, 0x13, 0, 0, 0.0f);
        gPlayerActor.shadow->alphaTo = 0xFF;
        gPlayerActor.shadow->alphaStep = 0x1E;
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius;
        gPlayer.stateLock = 0x14;
        gPlayerActor.flags |= ACTOR_FLAG_GRAVITY;
        playerLockInput(0x14);
        break;
    case PLAYER_STATE_LEDGE_DROP:
        gPlayerActor.shadow->alphaTo = 0xFF;
        gPlayerActor.shadow->alphaStep = 0x1E;
        gPlayer.unk4D0 = NULL;
        gPlayer.unk4BC = NULL;
        if (gPlayerActor.stats->prevState == PLAYER_STATE_EDGE_HANG) {
            actorAccelForward(&gPlayerActor, 4.0f, gPlayerActor.beh->maxSpeed);
            animPlay(&gPlayerActor, 0x11, 0, 0, 0.0f);
        } else {
            actorAccelForward(&gPlayerActor, -4.0f, gPlayerActor.beh->maxSpeed);
            animPlay(&gPlayerActor, 0x20, 0, 0, 0.0f);
        }
        break;
    case PLAYER_STATE_HURT:
        if (gBall.owner == &gPlayerActor) {
            ballLetGo();
        }
        gPlayer.stateLock = 0x7D3;
        animPlay(&gPlayerActor, 0x29, 0, 0, 0.5f);
        gPlayerActor.shadow->alphaTo = 0xFF;
        gPlayerActor.shadow->alphaStep = 0x1E;
        break;
    case PLAYER_STATE_PUSH:
        sfxPlayAt(randInt(4) + 0x101, &gPlayerActor.pos, 0x64, 0x80);
        animPlay(&gPlayerActor, 0x2B, 0, 0, 0.0f);
        animPlay(&gPlayerActor, 0x33, 1, 1, 0.0f);
        gPlayer.stateLock = 0x40C;
        break;
    case 30:
        gPlayer.stateLock = 0x416;
        gCamera.follow = &gPlayerActor.pos;
        gCamera.lead = &gPlayerActor.vel;
        gBall.vel = gPlayerActor.vel;
        gBall.stats->unk0A = 0;
        animPlay(&gPlayerActor, 0x2E, 0, 0, 0.8f);
        break;
    case 31:
        animPlay(&gPlayerActor, 0x44, 0, 0, 2.0f);
        gPlayerActor.rot.x = gPlayerActor.targetRot.x = 0.5f;
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 19.0f);
        gPlayerActor.col->spheres[0].radius = gPlayerActor.radius;
        gBall.owner = &gPlayerActor;
        gBallState.ownerTimer = 0;
        gPlayer.letGoFrames = 0;
        break;
    case PLAYER_STATE_CAST:
        switch (gPlayerStats[PSTAT_CAST]) {
        case -1:
        case POWERUP_BOWLING:
        case POWERUP_POWER:
        case POWERUP_BEARING:
        case POWERUP_BEACH:
        case POWERUP_SNOW:
        case POWERUP_CBALL:
        case POWERUP_BOOMER:
        case POWERUP_VANISH:
            playerSoundCycle();
            animPlay(&gPlayerActor, 0x19, 0, 0, 1.0f);
            count = 1;
            rate = 8.0f;
            break;
        case POWERUP_RBLADES:
        case POWERUP_DEATH:
        case POWERUP_FROG:
            playerSoundCycle();
            animPlay(&gPlayerActor, 0x2F, 0, 0, 0.0f);
            count = 10;
            rate = 8.0f;
            break;
        case POWERUP_NONE:
            if (!(gCheatsOn & CHEAT_BIT(CHEAT_LOCATE_GARIBS)) && gCanLocateGaribs == 0) {
                return;
            }
            if (gGaribTotal > gPlayerStats[PSTAT_GARIBS]) {
                gPlayer.locateGaribs = 1;
                playerSetState(PLAYER_STATE_LOCATE);
                return;
            }
            animPlay(&gPlayerActor, 0xD, 0, 0, 0.0f);
            gPlayerActor.targetRot.y = gCamEye.rot.y;
            gPlayerActor.stats->state = PLAYER_STATE_SCRIPTED;
            gPlayer.stateLock = 0x3F5;
            playerLockInput(0x14);
            VSCALE(&gPlayerActor.vel, 0.5);
            return;
        default:
            playerSoundCycle();
            animPlay(&gPlayerActor, 0x3B, 0, 0, 0.6f);
            count = 0xF;
            rate = 4.0f;
            break;
        }
        gPlayer.stateLock = gPlayerActor.anim->seg + 1000;
        l = jalloc(sizeof(LightNode), 1, "Light");
        lightSet(l, 0xFF, 0x32, 0x32, 0xFF, 0x50, 0x50, 0.0f, 0.0f, rate);
        l->life = count;
        l->unk09 = 2;
        l->spinX = 0.7f;
        lightAdd(l);
        l = jalloc(sizeof(LightNode), 1, "Light");
        lightSet(l, 0x32, 0xFF, 0x32, 0x50, 0xFF, 0x50, 0.0f, 0.0f, rate);
        l->life = count;
        l->unk09 = 2;
        l->spinY = 1.0f;
        lightAdd(l);
        break;
    case 33:
        animPlay(&gPlayerActor, 0x44, 0, 0, 2.0f);
        gPlayerActor.col->spheres[0].flags &= ~HIT_CENTRED;
        gPlayerActor.col->spheres[0].pos.y = -9.0f;
        gPlayerActor.rot.x = gPlayerActor.targetRot.x = 3.141592654f;
        gPlayerActor.pos.y -= 9.0f;
        eulerToQuat(&gPlayerActor.orient, &gPlayerActor.rot.x);
        sfxSlotStart(&gPlayer.sfx[1], 0x138, 0x28, &gPlayerActor.pos, 0x14);
        break;
    case PLAYER_STATE_TAKE_BALL:
        animPlay(&gPlayerActor, 8, 0, 0, 2.0f);
        sfxPlayAt(0xA7, &gPlayerActor.pos, 0x64, 0xA0);
        gTakeBallFollow = gPlayerActor.pos;
        gPlayerEdgePoint = gPlayerActor.pos;
        gBall.owner = &gPlayerActor;
        gTakeBallTarget = gBall.pos;
        gCamera.follow = &gTakeBallFollow;
        gBallState.ownerTimer = 0;
        gPlayer.letGoFrames = 0;
        gCamera.lead = &gVec3Zero;
        if (gBall.radius > 9.0) {
            gTakeBallTarget.y += (gBall.radius - 9.0) * 2.0;
        }
        VSUB(&v, &gBall.pos, &gPlayerActor.pos);
        gPlayerActor.targetRot.y = angleWrap(atan2Table(v.x, v.z));
        gPads[gPadPort].ignore[PAD_B] = 1;
        gPlayer.unk4BC = gPlayerActor.col->plats[0];
        break;
    case PLAYER_STATE_SLIDE:
        if (gPlayer.deathTimer == 0 && !(gPlayerActor.flags & 0x2000) && gPlayer.unk530 == 0) {
            animPlay(&gPlayerActor, 0x3D, 0, 0, 0.0f);
        }
        gPlayer.stateLock = 10;
        break;
    case PLAYER_STATE_RIDE:
        animPlay(&gPlayerActor, 0xF, 1, 0, 0.7719f);
        gPlayer.ridden = gPlayerActor.owner;
        gPlayerActor.targetRot.y = gPlayerActor.owner->targetRot.y;
        gCamera.follow = &gPlayerActor.owner->pos;
        gPlayerActor.flags &= ~0x100;
        break;
    case 37:
        if (gBall.owner == &gPlayerActor) {
            ballLetGo();
            actorAccelFacing(&gPlayerActor, -10.0f, gPlayerActor.beh->maxSpeed);
            gPlayer.letGoFrames = 0;
            gBall.owner = NULL;
            gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius = gPlayerActor.beh->sphereRadius;
        }
        gPlayerActor.damping = 0.9f;
        animPlay(&gPlayerActor, 5, 1, 1, 0.0f);
        break;
    case 39:
        gPlayerActor.damping = 0.9f;
        animPlay(&gPlayerActor, 0xF, 0, 0, 0.9f);
        gPlayer.hopCount = 0;
        break;
    case 38:
        gPlayerActor.damping = 0.9f;
        gPlayerActor.anim->seg = 0;
        animPlay(&gPlayerActor, 7, 0, 0, 0.0f);
        gPlayerActor.vel.y = sFrogHopUp;
        sfxPlayAt(0x68, &gPlayerActor.pos, 0x64, 0x76);
        actorAccelForward(&gPlayerActor, sFrogHopForward, gPlayerActor.beh->moveSpeed);
        gPlayer.stateLock = 5;
        if (gPlayerActor.col->plats[0] != NULL) {
            vecXZAddTo(&gPlayerActor.vel, &gPlayerActor.col->plats[0]->act.vel);
        }
        break;
    case 40:
        animPlay(&gPlayerActor, 9, 0, 0, 0.0f);
        break;
    case PLAYER_STATE_LOCATE:
        if (gPlayer.ridden != NULL) {
            nmeReleaseGlover();
        }
        animPlay(&gPlayerActor, 0x30, 0, 0, 0.0f);
        animPlay(&gPlayerActor, 0x31, 1, 1, 0.0f);
        gLocateOrient = gPlayerActor.orient;
        if (gPlayer.locateGaribs == 0) {
            if (gBallState.lostTimer != 0) {
                playerThoughtBubble(&gGaribSprites[1]);
            } else {
                playerThoughtBubble(&gGaribSprites[2]);
            }
        } else {
            if (gCheatsOn & CHEAT_BIT(CHEAT_MAD_GARIBS)) {
                playerThoughtBubble(&gGaribSprites[3]);
            } else {
                playerThoughtBubble(&gGaribSprites[0]);
            }
        }
        break;
    case 43:
        if (gExitWalkTimer != 0 || randInt(0x32) < 0x14 || gBallState.unk160 != 0) {
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 19.0f);
            if (gBallState.unk160 != 0) {
                animPlay(&gPlayerActor, 0x38, 0, 0, 2.5f);
                animPlay(&gPlayerActor, 0x40, 1, 1, 2.5f);
            } else {
                animPlay(&gPlayerActor, 0x38, 0, 0, 0.0f);
                animPlay(&gPlayerActor, 0x40, 1, 1, 0.0f);
            }
        } else {
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 10.0f);
            animPlay(&gPlayerActor, 0x10, 0, 0, 0.0f);
            animPlay(&gPlayerActor, 0xE, 1, 1, 0.0f);
        }
        gPlayer.idleFrames = 0;
        break;
    case 44:
        sfxPlayAt(8, &gPlayerActor.pos, 0x64, 0x3C);
        gTongue = bulletFire(&gPlayerActor, 0x1D, 0);
        /* Read through before it is tested for NULL, as the ROM does: lw
         * 0x164($v0) at 0x80169F1C, the test at 0x80169F78. */
        if (gTongue->target != 0) {
            sTongueFrames = gTongueOutFrames;
        } else {
            sTongueFrames = gTongueMissFrames;
        }
        gTongueCaught = 0;
        gPlayerActor.targetRot.y = gPlayerActor.rot.y;
        if (gTongue != NULL) {
            gTongue->sub[0].flags = 0;
            gTongue->sub[0].scaleX = sTongueTipScale;
            gTongue->sub[0].scaleY = sTongueTipScale;
            gTongue->sub[0].anim.desc.scaleStart = sTongueTipScale;
            gTongue->sub[0].anim.desc.scaleEnd = sTongueTipScale;
            sprUnlink(&gTongue->sub[0]);
            sprLink(&gTongue->sub[0], NULL);
            VSUB(&gTonguePath[0], &gTongue->act.pos, &gPlayerActor.pos);
        }
        break;
    }
}

/* playerStateUpdate -- the per-frame state handler of the player actor.
 *
 *   head    runs before every state: the "Blur" trail in sPlayerBlur while
 *           power-up 10 runs, the sound slot gPlayer.sfx[1], the contact
 *           flag bits, and the countdowns in gPlayer.
 *   switch  on gPlayerActor.stats->state: 39 bodies for the 45 states (PUSH
 *           shares WALK's and 16 THROW_LONG's; CROUCH_END, 12, 13 and 15
 *           have none), written in the ROM's physical order, which is the
 *           order cc1 lays a switch out in.  Code shared between cases is
 *           what cross-jumping leaves of statements written out in each case;
 *           there is no goto.
 *   tail    reached by every `break`.
 *
 * One set of locals serves the head, every body and the tail, and their
 * order is load-bearing (stack slots and pseudo numbers follow it): `fv` is
 * the one float most bodies share, `vec`/`vec2`/`quat`/`quat2` the shared
 * scratch.  Matching notes, the measurements behind every spelling and the
 * history: notes/matching/player.md, playerStateUpdate.
 *
 * KNOWN ODDITIES (landed under an owner ruling of 2026-11-26, to be resolved)
 * The ruling, verbatim: "for a function this large, its okay for now to have
 * some oddities in my opinion. i would say start an agent and start including
 * that in the build please".  It covers this function, for now, and is not a
 * precedent for another function.  Each entry is tagged `ODDITY:` at its
 * site; an entry comes off this list when it is resolved.
 *
 *    1. Two object bases are inferred at their low end, not shown:
 *       `BallState gBallState` (that the word at +0 is its first member rests
 *       on adjacency and alignment) and `Camera gCamera` (0x8028F9C8 or
 *       0x8028F9C4; the lower is never referenced).  This function matches
 *       either way.  Resolved by an instruction relating the doubtful word to
 *       a neighbour; addrscan.py finds none in .text.
 *    2. `u8 sp68[0x18]`: 24 bytes of the frame that nothing touches.  Of the
 *       ROM's 104 untouched bytes 80 are stack slots the compiler allocates
 *       and abandons; 24 are unexplained (three more such slots, or an unused
 *       aggregate in the original).  Resolved by a spelling that gives three
 *       more such slots without changing an instruction, or never.
 *    3. Case 44 reads `pick` on a path where it was never assigned.  This is
 *       the ROM's own read; an initialisation of either kind adds
 *       instructions.  Listed because the contract forbids the construct in
 *       general and the owner's ruling is what admits it here.
 *    4. Case 20's flag `chg`, assigned and tested once.  The ROM computes the
 *       comparison as a value (`xori; beqz`) where every direct spelling of
 *       the test gives `li; beq`; a variable is the plainest thing that makes
 *       a value.  Three spellings with a value are byte-identical and the ROM
 *       cannot choose among them.
 */
static void playerStateUpdate(void) {
    /* Never reorder: stack slots (vec 0x28, vec2 0x38, quat 0x48, quat2 0x58)
     * and pseudo numbers follow the declaration order. */
    Actor *body;
    Vec3f vec;
    Vec3f vec2;
    f32 fv;
    Pcl *pcl;
    Plane *plane;
    s32 i;
    f32 ballRadius;
    f32 w;
    s32 mode;
    f32 dy;
    f32 pull;
    f32 speedScale;
    f64 slideScale;
    s32 prevGait;
    s32 chg;
    Quat quat;
    f32 stickScale;
    f32 reach;
    f64 ballSize;
    Plane **planeP;
    f32 lenSq;
    f32 nx;
    f32 nz;
    s32 pick;
    f32 g;
    f32 gc;
    f32 gb;
    f32 blend;
    f32 blendb;
    f32 hi;
    f32 lo;
    f64 dv;
    Quat quat2;
    Plat *plat;
    GaribGp *group;
    Garib *garib;
    Spr *bubble;
    Spr *bubble2;
    f32 nearest;
    f32 v;
    f32 animSpeed;
    f32 rate;
    s16 sprScale;
    s16 sprScale2;
    s32 dd;
    Garib *member;
    Bullet *bullet;
    f32 dist;
    f32 tb;
    f32 ta;
    f32 u;
    s32 j;
    /* ODDITY: 2 (owner ruling of 2026-11-26): 24 bytes of the frame that
     * nothing reads or writes; the ROM's frame is 0x120, without them it is
     * 0x108. [M3] */
    u8 sp68[0x18];

    /* ---- head: 0x8016A058..0x8016A874 ---- */
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] >= 0x28) {
        vec.y = 0.0f;
        vec.z = 0.0f;
        vec.x = 8.0f;
        vec3RotateQuat(&vec2, &vec, &gPlayerActor.orient);
        vec.x = gPlayerActor.pos.x + vec2.x;
        vec.y = gPlayerActor.pos.y + vec2.y;
        vec.z = gPlayerActor.pos.z + vec2.z;
        vec2.x = gPlayerActor.pos.x - vec2.x;
        vec2.y = gPlayerActor.pos.y - vec2.y;
        vec2.z = gPlayerActor.pos.z - vec2.z;
        fv = (f32)(randInt(5) - 2);
        vec.y = vec.y + fv;
        vec2.y = vec2.y - fv;
        if (sPlayerBlur == NULL) {
            /* "Blur" is a string literal: cc1 emits it into .rodata ahead of
             * this function's float pool, which is the ROM's 0x80107B90
             * "Blur\0" + pad with the first pooled float at 0x80107B98. */
            sPlayerBlur = jalloc(sizeof(BlurTrail), 1, "Blur");
            blurAdd(sPlayerBlur);
            blurStart(sPlayerBlur, &vec, &vec2, 0xFF, 0xFF, 0x1E, 0x1E);
        } else {
            blurAddSeg(sPlayerBlur, &vec, &vec2);
        }
        if (gPlayerActor.anim->seg == 0x3A || gPlayerActor.anim->seg == 1) {
            gPlayer.sfx[1].level = 0x64;
            if (gPlayer.sfx[1].handle == 0) {
                sfxSlotStart(&gPlayer.sfx[1], 0x81, 0x64, &gPlayerActor.pos, 0xB4);
            } else if (gModeFrames % 10 == 0) {
                /* The macro clamp, its value evaluated four times as in the
                 * ROM. [M4] */
                gPlayer.sfx[1].pitch =
                    MIN(MAX(0xA0, gPlayer.sfx[1].pitch + randInt(0xD) - 6), 0xC8);
            }
        } else {
            /* 0x8016A2F4: the ROM forms &slot into $a0, reads the handle as
             * 0($a0) and folds the unk04 accesses that follow. */
            if (gPlayer.sfx[1].handle != 0) {
                gPlayer.sfx[1].level = gPlayer.sfx[1].level - 0xA;
                if (gPlayer.sfx[1].level <= 0) {
                    sfxSlotStop(&gPlayer.sfx[1]);
                }
            }
        }
    } else if (gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] == 1 || gModeFrames == 1 ||
               (gPlayer.restPlat != NULL && gPlayer.restPlat->rest->countdown != 0)) {
        if (sPlayerBlur != NULL) {
            blurRemove(sPlayerBlur);
            jfree(&sPlayerBlur);
        }
    }
    if (gModeFrames == 1) {
        if (sRideBlur != NULL) {
            blurRemove(sRideBlur);
            jfree(&sRideBlur);
        }
    }
    if ((gPlayerActor.stats->state == PLAYER_STATE_SCRIPTED && gExitWalkTimer == 0) ||
        ((gPlayerActor.stats->state == PLAYER_STATE_AIM_HIGH ||
          (gPlayerActor.stats->state == PLAYER_STATE_LOCATE && gPlayerActor.anim->seg != 0x32)) &&
         gPlayerActor.col->onGround == 0)) {
        gPlayerActor.flags = gPlayerActor.flags & ~ACTOR_FLAG_GRAVITY;
    } else {
        gPlayerActor.flags = gPlayerActor.flags | ACTOR_FLAG_GRAVITY;
    }
    if (gPlayerActor.stats->state != PLAYER_STATE_AIM_LONG && gPlayerActor.stats->state != PLAYER_STATE_AIM_HIGH) {
        if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
            gPlayerActor.beh->turnSpeed = 0.5f;
        } else if (gPlayerActor.stats->state == 0x21) {
            gPlayerActor.beh->turnSpeed = 0.2f;
        } else {
            gPlayerActor.beh->turnSpeed = 0.6f;
        }
    }
    if (gPlayerActor.stats->state == 0xE || gPlayerActor.stats->state == 0x21) {
        gPlayerActor.flags = gPlayerActor.flags | ACTOR_FLAG_HALF_GRAVITY;
    } else {
        gPlayerActor.flags = gPlayerActor.flags & ~ACTOR_FLAG_HALF_GRAVITY;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_POUND) {
        gPlayerActor.flags = gPlayerActor.flags | 0x200;
    } else {
        gPlayerActor.flags = gPlayerActor.flags & ~0x200;
    }
    if (gPlayerActor.stats->state != 0xE) {
        gPlayer.unk08 = 0;
    }
    if (gPlayer.unk04 > 0) {
        gPlayer.unk04 = gPlayer.unk04 - 1;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_BALL || gPlayerActor.stats->state == PLAYER_STATE_AIM_LONG ||
        gPlayerActor.stats->state == 0xE) {
        gPlayerActor.flags = gPlayerActor.flags & ~(ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
        gPlayerActor.col->plats[0] = gBall.col->plats[0];
        gPlayerActor.col->plats[1] = gBall.col->plats[1];
        gPlayerActor.col->plats[2] = gBall.col->plats[2];
        gPlayerActor.col->plats[3] = gBall.col->plats[3];
        gPlayerActor.col->onGround = gBall.col->onGround;
    } else if (gPlayer.deathTimer == 0 && gPlayerActor.stats->state != PLAYER_STATE_SCRIPTED) {
        gPlayerActor.flags = gPlayerActor.flags | (ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_BALL) {
        if ((gPlayerActor.flags & 0x2000) == 0) {
            gBall.flags = gBall.flags & ~ACTOR_FLAG_NO_SPEED_CAP;
        }
        body = &gBall;
    } else {
        body = &gPlayerActor;
    }
    if (gPlayer.blendTimer != 0) {
        gPlayer.blendTimer = gPlayer.blendTimer - 1;
    }
    if (playerHoldsBall() == 0 && gPlayerActor.stats->state != 0x21 &&
        gPads[gPadPort].down[PAD_B] != 0) {
        gPlayer.blendTimer = gPlayer.blendTimer + 1;
    }
    if (gPlayerActor.col->onGround == 1 && gPlayerActor.stats->state != 0x27) {
        gPlayer.hopCount = 0;
        gPlayer.airJumpUsed = 0;
    }
    /* One store, no goto: hoisting the `letGoFrames != 0` test into both arms lets
     * the final else be the single `= 0`, which is what the ROM has (it folds
     * that store at 0x8016A844 while using the $a1 base at 0x8016A7F8/0x820). */
    if (gPlayer.letGoFrames != 0 && gBall.owner == &gPlayerActor) {
        gPlayer.letGoFrames = gPlayer.letGoFrames - 1;
        if (gPlayer.letGoFrames == 0) {
            gBall.owner = NULL;
        }
    } else if (gPlayer.letGoFrames != 0 && gPlayerActor.owner != 0) {
        gPlayer.letGoFrames = gPlayer.letGoFrames - 1;
        if (gPlayer.letGoFrames == 0) {
            gPlayerActor.owner = 0;
        }
    } else {
        gPlayer.letGoFrames = 0;
    }

    switch (gPlayerActor.stats->state) {
    case PLAYER_STATE_BALL:    /* 0x8016A874 */
        if ((gBall.stats->waterState != WATER_OUT && (gBall.flags & 0x200000) != 0) &&
            gBall.shadow->groundDist > gBall.col->spheres[0].radius + 11.0) {
            ballLetGo();
            playerSetState(PLAYER_STATE_ON_BALL);
            break;
        }
        if (gPads[gPadPort].pressed[PAD_L] != 0) {
            if (gControlMode == CONTROL_MODE_NORMAL) {
                playerSetState(PLAYER_STATE_ON_BALL);
                break;
            }
        } else if (gControlMode == CONTROL_MODE_NORMAL && gPlayer.idleFrames == 400) {
            playerSetState(0x2B);
            break;
        }
        if ((gCheatsOn & CHEAT_BIT(CHEAT_ENEMY_BALL)) == 0 && gControlMode == CONTROL_MODE_NORMAL && gBallState.extraSphereFrames == 0 &&
            gBallState.growth <= 0.9 &&
            gPads[gPadPort].down[PAD_R] != 0 && gBallState.unk160 == 0) {
            gBallState.unk160 = 0x1E;
            playerSoundCycle();
            playerSetState(0x2B);
            break;
        }
        if (gPlayerActor.anim->ended != 0 && randInt(500) < 10) {
            animPlay(&gPlayerActor, 0x39, 0, 0, 0.0f);
        }
        gBall.beh->moveSpeed = ballPushSpeed();
        gPlayerActor.col->spheres[0].targetRadius = gBall.col->spheres[0].targetRadius + 0.05;
        if (gBallState.unk160 != 0 || gPlayer.stateFrames < 11 || gPlayerStats[PSTAT_POWERUP(POWERUP_VANISH)] != 0) { break; }
        if (gPlayer.restPlat != NULL && gPlayer.restPlat->rest->countdown != 0) { break; }
        ballSize = gBall.col->spheres[0].radius - 9.0;
        reach = ballSize;
        if (reach > 0.0f) {
            /* MIN, not an if/else on a local: 0x8016AB34 divides into $f4 with
             * ballSize's $f2 free, and the 0.5 is in $f2.  fold distributes the add
             * over the conditional and converts h once ahead of the test, so the
             * conversion is live across it in $f0 and the quotient takes $f4. */
            reach = reach + MIN(ballSize / 2.0, 0.5);
        }
        if (D_801E7462 == 0) {
            if (vecXZDist(&gPlayerActor.pos, &gBall.pos) > reach + 13.0 &&
                gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] == 0) {
                gPlayerActor.vel = gBall.vel;
                playerSetState(PLAYER_STATE_SKID);
                gPlayer.stateLock = 10;
                ballLetGo();
            }
        }
        /* One expression.  With the height difference in a local and the rest
         * as here, five instructions differ; with the difference written out
         * and `9.0 - unk030` in a local, twenty-one (both measured). */
        if (gPlayerActor.pos.y - gBall.pos.y >
            gBall.col->spheres[0].radius + 5.0 + MAX(0.0, 9.0 - gBall.radius)) {
            playerSetState(0xE);
            gPlayerActor.vel.y = gBall.vel.y;
        }
        break;
    case PLAYER_STATE_IDLE:    /* 0x8016ACBC */
        if (gPlayer.idleFrames < 0x191 || gControlMode != CONTROL_MODE_NORMAL) { break; }
        if (gPlayerActor.anim->seg == 0x2A) {
            if (randInt(0x32) < 0x19 || gPlayerStats[PSTAT_POWERUP(POWERUP_STICKY)] != 0) {
                animPlay(&gPlayerActor, 6, 0, 0, 1.0f);
                animPlay(&gPlayerActor, 0x1A, 0, 1, 0.0f);
            } else {
                animPlay(&gPlayerActor, 0xB, 0, 0, 0.0f);
                animPlay(&gPlayerActor, 0x46, 0, 1, 0.0f);
                animPlay(&gPlayerActor, 0xB, 0, 1, (-0.66f));
                animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
                gPlayerActor.targetRot.y = angleWrap((f32)(gCamEye.rot.y + 3.141592654));
                gPlayer.idleFrames = 0;
            }
        } else {
            if (600.0 < (f64)gPlayer.idleFrames) {
                animPlay(&gPlayerActor, 7, 0, 0, 0.0f);
                animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
                gPlayer.idleFrames = 0;
            }
            if (gPlayerActor.anim->seg == 0x1A &&
                nmeAnimPassed(328.0f, &gPlayerActor) != 0) {
                sfxPlayAt(0xA4, &gPlayerActor.pos, 0x5A,
                              (s16)(randInt(0x10) + 0x78));
            }
        }
        if (gModeFrames % 0x1E != 0 || randInt(10) > 3) { break; }
        animPlay(&gPlayerActor, 0x1A, 0, 1, 0.0f);
        animPlay(&gPlayerActor, 0x1A, 0, 1, 0.0f);
        if (randInt(10) > 4) { break; }
        animPlay(&gPlayerActor, 0x1A, 0, 1, 0.0f);
        break;
    case PLAYER_STATE_CRAWL:    /* 0x8016AF64 */
        if (nmeAnimPassed((f32)sCrawlSfxFrame, &gPlayerActor) != 0) {
            sfxPlayAt(sCrawlSfx, &gPlayerActor.pos, 0x50,
                          (s16)(randInt(0x38) + 0x64));
        }
        break;
    case PLAYER_STATE_WALK:
    case PLAYER_STATE_PUSH:    /* 0x8016AFB8 */
        if (gPlayerActor.stats->prevState == PLAYER_STATE_SKID && gPlayer.stateFrames < 3) {
            gPlayerActor.rot.y = gPlayerActor.targetRot.y;
        }
        /* Two separate tests, not one || chain: 0x8016B008 branches to .L8016B024
         * (skipping the unk04 check) while 0x8016B01C returns, and the
         * D_8028FBEC read sits BETWEEN them at 0x8016B028. */
        if (gPlayerActor.anim->qSeg[0] != ANIM_NO_SEG) {
            if (gPlayerActor.stats->state == PLAYER_STATE_WALK) {
                break;
            }
        }
        prevGait = gPlayer.gait;
        if (gPlayerActor.anim->seg == 0x50 || gPlayerActor.anim->seg == 0x34) {
            break;
        }
        vec.x = gPlayerActor.pos.x - gPlayerActor.prevPos.x;
        vec.y = gPlayerActor.pos.y - gPlayerActor.prevPos.y;
        vec.z = gPlayerActor.pos.z - gPlayerActor.prevPos.z;
        if ((gPlayerActor.flags & ACTOR_FLAG_CAP_3D) != 0) {
            gPlayerActor.beh->moveSpeed = 2.3333333f;
            lenSq = vec.x * vec.x + vec.y * vec.y + vec.z * vec.z;
        /* 0x8016B0C4 reads 0x188($v0), i.e. ActCol.onGround (+0x188) -- not unk062 -- and the
         * ROM tests the positive form (`onGround == 0 && flags & 0x1000`) falling
         * into the x^2+z^2 arm, so the arms go this way round. */
        } else if (gPlayerActor.col->onGround == 0 &&
                   (gPlayerActor.flags & 0x1000) != 0) {
            gPlayerActor.beh->moveSpeed = 1.4f;
            lenSq = vec.x * vec.x + vec.z * vec.z;
        } else {
            gPlayerActor.beh->moveSpeed = 7.0f;
            lenSq = vec.x * vec.x + vec.y * vec.y + vec.z * vec.z;
        }
        fv = sqrtf(lenSq);
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] != 0) { fv = (f32)(fv * 1.5); }
        /* One if / else-if chain, every arm storing gait itself. [M5] */
        if ((gPlayer.bubbleFlags & 1) != 0) {
            fv = 1.0f;
            gPlayer.gait = 2;
        } else if (fv == 0.0f) {
            gPlayer.gait = -1;
        } else if (fv < 1.6 || (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) != 0) {
            gPlayer.gait = 0;
            gPlayer.unk26 = gPlayer.unk26 + 1;
            /* 0x8016B1F0..0x8016B230: the product is formed into $f6 and
             * 0x8016B218 does cvt.d.s on THAT before comparing; bc1tl with
             * mov.s in the annulled slot is a conditional expression. */
            fv = ((f32)(fv * 4.0f) < 2.8)
                    ? (f32)(fv * 4.0f) : 2.8f;
        /* 0x8016B248: `c.lt.d; bc1f skip` then `lbu unk09; beq 3, skip`: the
         * positive form, falling into this arm. */
        } else if (fv < 3.5 && gPlayerActor.stats->waterState != WATER_UNDER) {
            gPlayer.gait = 1;
            /* 0x8016B2B8 increments the counter BEFORE the c.lt.d, so the
             * increment precedes the test. */
            gPlayer.unk26 = gPlayer.unk26 + 1;
            /* The arms compute into a temporary and `mov.s $f22,$f4` rides the
             * j's delay slot (0x8016B238/B2D0): the value tested and the value
             * assigned are one variable, the function-wide float. */
            fv = ((fv - 0.7) * 0.8 < 1.4) ? (f32)((fv - 0.7) * 0.8) : 1.4f;
        } else {
            gPlayer.unk26 = 0;
            fv = 1.0f;
            gPlayer.gait = 2;
        }
        if (gPlayerActor.stats->state == PLAYER_STATE_PUSH) {
            pick = -1;
            /* the running minimum is the function-wide float too (ROM $f22) */
            fv = 2.0f;
            /* 0x8016B390 advances the cursor by 4 in the loop's delay slot and
             * 0x8016B368 loads through it -- a walking pointer, not arr[i]. */
            /* Absolute gPlayerActor.unk0D8 here (ROM 0x8016B310 lui/lw), not body->;
             * and the assignment below re-reads the cursor (ROM 0x8016B368). */
            planeP = gPlayerActor.col->planes;
            for (i = 0; i < 4; i++, planeP++) {
                plane = *planeP;
                if (plane != NULL) {
                    /* 0x8016B330 tests 0.0f < b ONCE and branches to one of two
                     * compares (neg.s rides the annulled bc1fl slot at 0x8016B338);
                     * `pick = i` is in the bc1t delay slot at 0x8016B37C, so it
                     * lands BEFORE the negation. */
                    if ((0.0f < plane->n.y) ? (plane->n.y < fv) : (-plane->n.y < fv)) {
                        fv = (*planeP)->n.y;
                        pick = i;
                        if (!(0.0f < fv)) { fv = -fv; }
                    }
                }
            }
            /* The ROM re-indexes the plane at each use (0x8016B40C via body->unk0D8,
             * 0x8016B45C and 0x8016B4A0 via gPlayerActor.unk0D8) instead of caching
             * it, and passes the plane's normal to vecXZCopy (matched
             * prototype: vecXZCopy(Vec3f *dst, Vec3f *src)). */
            if (pick != -1) {
                fv = gPlayer.unk4A8.x * gPlayerActor.col->planes[pick]->n.x
                   + gPlayer.unk4A8.z * gPlayerActor.col->planes[pick]->n.z;
                /* The ROM keeps the SIGNED value in $f22 and scales unk058.x/.z
                 * by it (0x8016B42C/B438 `mul.s ..,$f22`); the fabs is only the
                 * test operand (0x8016B3E0 bc1t + mov.s/neg.s into $f0). */
                if (0.01 < ((0.0f < fv) ? fv : -fv)) {
                    vecXZCopy(&gPlayerActor.vel,
                                  &body->col->planes[pick]->n);
                    gPlayerActor.vel.x = gPlayerActor.vel.x * fv;
                    gPlayerActor.vel.z = gPlayerActor.vel.z * fv;
                    gPlayerActor.targetRot.y = angleWrap(atan2Table(
                        gPlayerActor.vel.x, gPlayerActor.vel.z));
                    nx = gPlayerActor.col->planes[pick]->n.x;
                    nz = gPlayerActor.col->planes[pick]->n.z;
                    gPlayerActor.targetRot.x = atan2Table(
                        gPlayerActor.col->planes[pick]->n.y,
                        sqrtf(nx * nx + nz * nz));
                }
            }
        } else {
            if (prevGait != gPlayer.gait && gPlayerActor.anim->qSeg[0] == ANIM_NO_SEG) {
                switch (gPlayer.gait) {
                case 0:
                    animPlay(&gPlayerActor, 0x18, 1, 0, 0.0f);
                    break;
                case 1:
                    animPlay(&gPlayerActor, 0xC, 1, 0, 0.0f);
                    break;
                case 2:
                    animPlay(&gPlayerActor, 0x3A, 1, 0, 0.0f);
                    break;
                }
            }
            if (gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] != 0) { fv = (f32)(fv * 1.5); }
            animSetSpeed(&gPlayerActor, fv);
        }
        playerFootsteps();
        break;
    case PLAYER_STATE_HURT:    /* 0x8016B5AC */
        if (gPlayerActor.anim->ended == 0x2A) { gPlayerActor.stats->state = PLAYER_STATE_AIR; }
        break;
    case PLAYER_STATE_CROUCH:    /* 0x8016B5CC */
        gPlayerActor.vel.x = gPlayerActor.vel.x * 0.8;
        gPlayerActor.vel.y = gPlayerActor.vel.y * 0.8;
        gPlayerActor.vel.z = gPlayerActor.vel.z * 0.8;
        break;
    case 9:    /* 0x8016B634 */
        gPlayerActor.damping = 0.8f;
        if (gPlayerActor.stats->prevState == 0xE) {
            /* The five factors are the pool doubles at 0x80107D38/40/50/58/60,
             * read in that order by the five arms: 1.05, 1.4, 1.1, 1.05, 1.1. */
            gPlayerActor.vel.x = gPlayerActor.vel.x * 1.05;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 1.05;
        }
        if (gPlayerActor.stats->waterState >= WATER_AFLOAT && gPlayerActor.stats->waterState <= WATER_UNDER) {
            gPlayerActor.vel.x = gPlayerActor.vel.x * 1.4;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 1.4;
        }
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0 || 9.0 < gBall.radius) {
            gPlayerActor.vel.x = gPlayerActor.vel.x * 1.1;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 1.1;
        }
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0 && gPlayerStats[PSTAT_POWERUP(POWERUP_BEACH)] != 0) {
            gPlayerActor.vel.x = gPlayerActor.vel.x * 1.05;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 1.05;
        }
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_BEACH)] != 0) {
            gPlayerActor.vel.x = gPlayerActor.vel.x * 1.1;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 1.1;
        }
        if (gPlayerActor.stats->prevState == PLAYER_STATE_ON_BALL && 9.0 < gBall.radius) {
            gPlayerActor.vel.x = gPlayerActor.vel.x * 1.1;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 1.1;
        }
        if ((gPlayerActor.flags & 0x1000) == 0) {
            if (gPlayerActor.stats->waterState == WATER_OUT) { break; }
        }
        if (gPlayer.stateLock != 0) { break; }
        /* .L8016B8E8 -- case 28 cross-jumps into this store */
        gPlayerActor.stats->state = PLAYER_STATE_AIR;
        break;
    case PLAYER_STATE_THROW_LONG:
    case 16:    /* 0x8016B8FC */
        /* The actionDelay == 0 arm is the else.  Cross-jumping merges its call into
         * case 42's `unk04 == 0x33` compare at 0x801710C4 with 0x48 in the j's
         * delay slot (the ROM's 0x8016B9C0 block), and as the else it lands at
         * the end of the case (ROM `beqz -> 0x8016B9C0`). */
        if (gPlayer.actionDelay != 0) {
            gPlayer.actionDelay = gPlayer.actionDelay - 1;
            gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
            gBall.vel = gPlayerActor.vel;
            if (gPlayer.actionDelay != 0) { break; }
            playerThrowLong(&gBall);
            sfxPlayAt(0xAB, &gPlayerActor.pos, 0x64, 0x80);
            ballLetGo();
            gPlayer.stateLock = 7;
            actorRoll(&gBall, gBall.vel.x, gBall.vel.z);
            gBallState.unk1D = 1;
            if (gPlayerStats[PSTAT_POWERUP(POWERUP_BOOMER)] != 0) { gBallState.boomerFrames = 1; }
        } else {
            if (gPlayerActor.anim->ended == 0x48) { playerToIdle(); }
        }
        break;
    case PLAYER_STATE_AIM_LONG:    /* 0x8016B9D4 */
        if (gPads[gPadPort].down[PAD_Z] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            gPads[gPadPort].ignore[PAD_A] = 1;
            playerSetState(PLAYER_STATE_BALL);
            animPlay(&gPlayerActor, 0x48, 0, 0, (-1.0f));
            break;
        }
        playerSnapToPushSpot();
        gPlayerActor.vel = gVec3Zero;
        if (gPlayer.stateFrames < 0x15) { break; }
        if (gPlayer.ballCopy != NULL) { break; }
        if (gPlayer.unk51C != 0) { break; }
        playerMakeBallCopy();
        if (gPlayer.ballCopy == NULL) { break; }
        playerThrowLong(&gPlayer.ballCopy->act);
        break;
    case PLAYER_STATE_AIM_HIGH:    /* 0x8016BAD0 */
        gPlayerActor.vel.x = gPlayerActor.vel.x * 0.5;
        gPlayerActor.vel.y = gPlayerActor.vel.y * 0.5;
        gPlayerActor.vel.z = gPlayerActor.vel.z * 0.5;
        if (gPlayerActor.stats->prevState == 0x1F && gPlayer.stateFrames > 3) {
            playerSetState(PLAYER_STATE_BALL);
            animPlay(&gPlayerActor, 0x44, 0, 0, (-1.0f));
            break;
        }
        if (gPlayerActor.col->onGround == 0 && (gModeFrames & 1) == 0) {
            vec.x = (f32)(randInt(0xB) - 5);
            vec.y = (-22.0f);
            vec.z = (f32)(randInt(0xB) - 5);
            vec.x = vec.x + gPlayerActor.pos.x;
            vec.y = vec.y + gPlayerActor.pos.y;
            vec.z = vec.z + gPlayerActor.pos.z;
            pcl = pclSpawn(PCL_NEWISP, &vec, &gPlayerActor.vel, 0, 0);
            if (pcl != NULL) {
                pcl->act.flags = pcl->act.flags | (ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HALF_GRAVITY);
                pcl->act.beh->damping = 0.6f;
                pcl->act.damping = 0.6f;
            }
        }
        gPlayerActor.vel.y = 0.0f;
        if (gPads[gPadPort].down[PAD_Z] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            gPads[gPadPort].ignore[PAD_B] = 1;
            playerSetState(PLAYER_STATE_BALL);
            animPlay(&gPlayerActor, 0x44, 0, 0, (-1.0f));
            break;
        }
        if (gPlayer.stateFrames > 0x14 && gPlayer.ballCopy == NULL && gPlayer.unk51C == 0) {
            playerMakeBallCopy();
            if (gPlayer.ballCopy != NULL) { playerThrowHigh(&gPlayer.ballCopy->act); }
        }
        break;
    case PLAYER_STATE_THROW_HIGH:    /* 0x8016BD34 */
        if (gPlayer.actionDelay == 0) { break; }
        gPlayer.actionDelay = gPlayer.actionDelay - 1;
        if (gPlayer.actionDelay != 0) { break; }
        animPlay(&gPlayerActor, 0x43, 0, 0, 0.5f);
        animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
        gPlayer.stateLock = 0xC;
        playerThrowHigh(&gBall);
        actorRoll(&gBall, gBall.vel.x, gBall.vel.z);
        gPlayerActor.vel.y = (f32)(gPlayerActor.vel.y + gGravity * 0.7 * 10.0);
        gPlayerActor.vel.y =
            gPlayerActor.vel.y * (gPlayerActor.beh->mass / 1.0e1f);
        ballLetGo();
        sfxPlayAt(0xA7, &gPlayerActor.pos, 100, 0x80);
        if (gBallState.kind == BALL_KIND_BOWLING) {
            sfxPlayAt(0x104, &gPlayerActor.pos, 100, 0x80);
        }
        /* 0x8016BE80..88: `beqz -> tail; li $v0,1; j 0x8016D894`, the store
         * case 30 makes under the same test: cross-jumping merges the two. */
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_BOOMER)] != 0) { gBallState.boomerFrames = 1; }
        break;
    case PLAYER_STATE_SKID:    /* 0x8016BE90 */
        gPlayerActor.damping = 0.85f;
        vec = gPlayerActor.pos;
        vec.y = vec.y - 1.0e1f;
        if ((gPlayer.bubbleFlags & 1) == 0 && gPlayer.stateFrames < 4) {
            pclRing(&vec, 2, 0);
        }
        /* 0x8016BF0C is `bnez $v0 -> 0x8016CAA4`, case 20's `jal playerSetState`
         * with 3 in the delay slot, not the tail: this arm makes the call too. */
        if (playerCanEnterState(PLAYER_STATE_BALL) != 0) { playerSetState(PLAYER_STATE_BALL); break; }
        if (playerCanEnterState(PLAYER_STATE_AIR) != 0) { playerSetState(PLAYER_STATE_AIR); break; }
        /* 0x8016BF44 is `beq $v1,$v0 -> 0x8016D434`, case 17's jal, not the tail:
         * this arm calls playerToIdle.  With the call here jump2's cross-jumping
         * keeps case 17's copy and cases 31 and 42 lose theirs, as in the ROM. */
        if (gPlayerActor.anim->ended == 0x3E) { playerToIdle(); break; }
        if (playerCanEnterState(PLAYER_STATE_EDGE_HANG) != 0) { playerSetState(PLAYER_STATE_EDGE_HANG); }
        break;
    case 14:    /* 0x8016BF6C */
        if (gBall.stats->waterState != WATER_OUT && (gBall.flags & 0x200000) != 0) {
            if (gBall.shadow->groundDist > gBall.col->spheres[0].radius + 11.0) {
                gBall.vel.x = gBall.vel.x * 0.4;
                gBall.vel.y = gBall.vel.y * 0.4;
                gBall.vel.z = gBall.vel.z * 0.4;
                playerSetState(PLAYER_STATE_ON_BALL);
            }
        }
        if (14.0 < gPlayerActor.pos.y - gBall.pos.y) {
            gPlayerActor.vel.y =
                (f32)(gPlayerActor.vel.y * 0.85 + gBall.vel.y * 0.15);
        }
        fv = vec3Dist(&gPlayerActor.pos, &gBall.pos);
        if (((gControlMode == CONTROL_MODE_BALL_CAM && gPlayer.unk08 != 0) ||
             /* unk01B / unk01A: ROM 0x8016C120 lbu +0x1B, 0x8016C158
              * lbu +0x1A */
             (gPlayer.unk08 != 0 && gPads[gPadPort].down[PAD_B] == 0 &&
              gControlMode != CONTROL_MODE_LOOK)) &&
            gPads[gPadPort].down[PAD_A] == 0) {
            if (fv < gBall.col->spheres[0].radius + gPlayerSizeScale * 7.0 / 0.05) {
                if (gBall.vel.y < gPlayerSizeScale / 0.05) {
                    if (gControlMode != CONTROL_MODE_BALL_CAM) {
                        sfxPlayAt(0xAC, &gPlayerActor.pos, 100, 0x80);
                    }
                    if ((gBall.col->contactFlags & 2) != 0) {
                        /* One store with a clamp for a divisor. [M6] */
                        gBall.vel.y = (f32)(gPlayerSizeScale * 84.0 / 0.05 /
                            MIN(MAX(gBall.beh->mass, 1.0e1f), 15.0));
                    } else {
                        /* -15.0f: pool word 0x80107E08 = 0xC1700000 */
                        gBall.vel.y = (f32)(gPlayerSizeScale * (-15.0f) / 0.05);
                    }
                    gPlayer.unk08 = 0;
                    gBall.prevVel.y = gBall.vel.y;
                    if (gPlayer.lastState == 0xE) {
                        if (3.0e1f < gBall.shadow->groundDist) {
                            animPlay(&gPlayerActor, 0x1B, 0, 0, 1.2f);
                        } else {
                            animPlay(&gPlayerActor, 0x1B, 0, 0, 2.2f);
                        }
                    }
                }
            }
        }
        /* unk036 / unk037 (ROM 0x8016C380 +0x36, 0x8016C394 +0x37), not
         * unk03A / unk03B. */
        if ((gPads[gPadPort].pressed[PAD_A] != 0 ||
             gPads[gPadPort].pressed[PAD_B] != 0) && gControlMode != CONTROL_MODE_LOOK) {
            /* 0x8016C3BC stores unk08 BETWEEN `lw unk0DC` and `lw 0x4($v0)`:
             * sched keeps a pointer load behind a store only when the store is
             * to a struct member (true_dependence); past a fixed scalar it moves
             * the load up. */
            gPlayer.unk08 = 1;
            if (gPlayerActor.anim->ended != 0 && gPlayer.unk0C == 0) {
                gPlayer.unk0C = 1;
            }
        }
        break;
    case PLAYER_STATE_POUND:    /* 0x8016C3EC */
        if (gPlayer.stateFrames < 3) { gPlayerActor.vel.y = 0.0f; }
        else                { gPlayerActor.vel.y = (-14.0f); }
        if ((gPlayerActor.flags & 0x2000) == 0) {
            gPlayerActor.vel.x = gPlayerActor.vel.x / 2.0f;
            gPlayerActor.vel.z = gPlayerActor.vel.z / 2.0f;
        }
        break;
    case PLAYER_STATE_POUND_LAND:    /* 0x8016C46C */
        if (gPlayer.stateFrames == 3) {
            animPlay(&gPlayerActor, 0x3F, 0, 0, 1.0f);
            animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
            gPlayer.stateLock = 6;
        }
        if (ballPlayerOnTop() != 0) { playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 11.0f); }
        else                      { playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f); }
        break;
    case PLAYER_STATE_AIR:    /* 0x8016C508 */
        if (gBall.owner == NULL && gPlayerActor.vel.y < 0.0f) {
            ballRadius = gBall.col->spheres[0].radius;
            /* `<`, not `>`: 0x8016C578 is `c.lt.s diff,limit; bc1f out`, so the
             * arm runs when the height difference is BELOW r1 + 3 * r2; with the
             * next test it lies between r1 + r2 and r1 + 3 * r2. */
            if (gPlayerActor.pos.y - gBall.pos.y <
                    ballRadius + gPlayerActor.col->spheres[0].radius * 3.0f &&
                ballRadius + gPlayerActor.col->spheres[0].radius < gPlayerActor.pos.y - gBall.pos.y &&
                gPlayerActor.stats->prevState != PLAYER_STATE_ON_BALL) {
                if (vecXZDist(&gPlayerActor.pos, &gBall.pos) <
                    gBall.col->spheres[0].radius + 1.0e1f) {
                    vecXZSub(&vec, &gPlayerActor.pos, &gBall.pos);
                    /* 0.15: pool double at 0x80107E2C = 0x3FC3333333333333,
                     * loaded at 0x8016C600 */
                    vec.x = (f32)(vec.x * 0.15);
                    vec.z = (f32)(vec.z * 0.15);
                    vecXZSub(&gPlayerActor.vel, &gPlayerActor.vel, &vec);
                }
            }
        }
        if (gPlayer.stateFrames > 1 && gBall.owner == &gPlayerActor) { gBall.owner = NULL; }
        if (gPlayer.stateFrames >= 1 && gPlayer.stateFrames <= 4 && gPlayerActor.stats->prevState != PLAYER_STATE_POUND &&
            /* unk01A: ROM 0x8016C6C0 `lbu $v0,-0x5556($at)` is
             * gPads + 0x1A */
            gPads[gPadPort].down[PAD_A] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            gPlayerActor.vel.y =
                (f32)(gPlayerActor.vel.y + gPlayerSizeScale * 1.2 / 0.05);
        }
        if (gPads[gPadPort].pressed[PAD_A] != 0 &&
            gPlayerActor.col->onGround == 0 && gPlayer.stateFrames > 1) {
            /* The ROM keeps gControlMode in $s1 from here (0x8016C780) to the
             * store at the end of the block (0x8016C8B0 `sw $s1`).  Reading
             * the global again at the store reloads it after the calls and
             * is two instructions longer (measured). */
            mode = gControlMode;
            if (mode == CONTROL_MODE_NORMAL && gPlayer.airJumpUsed == 0 && (-13.0f) <= gPlayerActor.vel.y) {
                sfxPlayAt((s16)(randInt(4) + 0xFB), &gPlayerActor.pos,
                              100, 0x80);
                animPlay(&gPlayerActor, 0x42, 0, 0, 1.4f);
                /* The quotient is case 42's `w`, not `fv`. [M7] */
                w = sqrtf(gPlayerActor.vel.x * gPlayerActor.vel.x +
                          gPlayerActor.vel.z * gPlayerActor.vel.z) / 4.0f;
                gPlayerActor.vel.x = gPlayerActor.vel.z = 0.0f;
                actorAccelForward(&gPlayerActor, -w, gPlayerActor.beh->maxSpeed);
                gPlayerActor.vel.y = (f32)(gPlayerSizeScale * 8.0 / 0.05);
                gPlayer.airJumpUsed = mode;
            }
        }
        break;
    case PLAYER_STATE_ON_BALL:    /* 0x8016C8C0 */
        /* the saved gPlayer.gait is case 1's `prevGait`: the ROM holds both in $s0 */
        if (nmeAnimPassed(934.1f, &gPlayerActor) != 0 ||
            nmeAnimPassed(942.0f, &gPlayerActor) != 0 ||
            nmeAnimPassed(9.5e2f, &gPlayerActor) != 0 ||
            nmeAnimPassed(1079.1f, &gPlayerActor) != 0 ||
            nmeAnimPassed(1084.0f, &gPlayerActor) != 0 ||
            nmeAnimPassed(1088.0f, &gPlayerActor) != 0) {
            sfxPlayAt(SFX_STEP_1, &gPlayerActor.pos, 0x78,
                          (s16)(randInt(0x28) + 0x6E));
        } else {
            if (nmeAnimPassed(937.0f, &gPlayerActor) != 0 ||
                nmeAnimPassed(946.0f, &gPlayerActor) != 0 ||
                nmeAnimPassed(954.0f, &gPlayerActor) != 0 ||
                nmeAnimPassed(1082.0f, &gPlayerActor) != 0 ||
                nmeAnimPassed(1086.0f, &gPlayerActor) != 0 ||
                nmeAnimPassed(1.09e3f, &gPlayerActor) != 0) {
                sfxPlayAt(SFX_STEP_2, &gPlayerActor.pos, 0x78,
                              (s16)(randInt(0x28) + 0x6E));
            }
        }
        gBall.beh->moveSpeed = gPlayerActor.beh->moveSpeed;
        /* 0x8016CAA4 -- case 7 cross-jumps into this call */
        if (((gBall.flags & 0x200000) == 0 || gBall.stats->waterState == WATER_OUT) &&
            gPads[gPadPort].pressed[PAD_L] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            playerSetState(PLAYER_STATE_BALL);
            break;
        }
        if (gPads[gPadPort].down[PAD_Z] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            playerLetGo();
            break;
        }
        if (gPads[gPadPort].down[PAD_A] == 0 && gControlMode == CONTROL_MODE_NORMAL) {
            gPlayer.hopCount = 0;
        }
        if (gPlayer.stateLock == 0 &&
            ((gBall.flags & 0x200000) == 0 || gBall.stats->waterState == WATER_OUT) &&
            gPlayer.stateFrames > 1 &&
            (gPlayerActor.pos.y - gBall.pos.y >
                 gBall.radius + gPlayerActor.col->spheres[0].radius + 1.0f ||
             gGravity * 3.0f < gBall.vel.y)) {
            playerSetState(PLAYER_STATE_WALK);
            ballLetGo();
            gBall.owner = NULL;
            gPlayerActor.vel.y = gBall.vel.y;
        }
        actorRoll(&gBall, gBall.vel.x, gBall.vel.z);
        if (0.1 < sqrtf(gBall.vel.x * gBall.vel.x +
                               gBall.vel.z * gBall.vel.z)) {
            gPlayerActor.targetRot.y = angleWrap(
                (f32)(atan2Table(gBall.vel.x, gBall.vel.z) + 3.141592654));
        }
        gPlayerActor.col->onGround = 1;
        fv = vecXZDist(&gBall.pos, &gBall.prevPos);
        prevGait = gPlayer.gait;
        if (fv < 0.1) {
            if (prevGait != -1) {
                animPlay(&gPlayerActor, 2, 0, 0, 0.0f);
                animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
            }
            gPlayer.gait = -1;
            break;
        }
        gPlayer.gait = 3;
        /* ODDITY: 4 (owner ruling of 2026-11-26): a single-use flag; the ROM
         * computes the comparison as a value (`xori; beqz`). [M8] */
        chg = prevGait != 3;
        if (chg) {
            if (gPlayerActor.anim->seg == 0x2A) {
                animPlay(&gPlayerActor, 2, 0, 0, (-0.6f));
                animPlay(&gPlayerActor, 0, 1, 1, 0.0f);
            } else {
                animPlay(&gPlayerActor, 0, 1, 0, 0.0f);
            }
        }
        if (gPlayerActor.anim->seg == 2) { break; }
        if (fv > D_801EF454 && gPlayerActor.anim->seg != 1) {
            animPlay(&gPlayerActor, 1, 1, 0, 0.0f);
        } else if (fv <= D_801EF454 && gPlayerActor.anim->seg != 0) {
            animPlay(&gPlayerActor, 0, 1, 0, 0.0f);
        }
        if (gPlayerActor.anim->seg == 0) {
            fv = (f32)(fv / D_801EF450);
        } else {
            fv = (f32)(fv / (D_801EF450 * 3.0f));
        }
        animSetSpeed(&gPlayerActor, fv);
        break;
    case PLAYER_STATE_LUNGE:    /* 0x8016CED0 */
        if (gPlayer.stateFrames == 3) {
            sLungePush = 3.5f;
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 6.5f);
        }
        if (gPlayer.stateFrames >= 4 && gPlayer.stateFrames <= 0x15) {
            gPlayerActor.beh->maxSpeed = 14.0f;
            actorAccelForward(&gPlayerActor, sLungePush, gPlayerActor.beh->maxSpeed);
            sLungePush = (f32)(sLungePush * 0.95);
            gPlayerActor.beh->maxSpeed = 35.0f;
        }
        if (gPlayer.stateFrames == 0x16) {
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        }
        if (gPlayer.stateFrames == 4) {
            gPlayerActor.vel.y = (f32)(gPlayerActor.vel.y + 6.0);
            sfxPlayAt((s16)(randInt(2) + 0xFF), &gPlayerActor.pos,
                          100, 0x8A);
        }
        if (gPlayerActor.anim->ended != 0 && gPlayerActor.col->onGround != 0) {
            gPlayerActor.rot.y = gPlayerActor.targetRot.y = gPlayerActor.rot.y;
        }
        break;
    case PLAYER_STATE_EDGE_CLIMB:    /* 0x8016D054 */
        if (gPlayer.stateFrames == 0xA) {
            gPlayerActor.targetRot.y = angleWrap(gPlayerActor.rot.y + 3.141592654);
        }
        /* -0.2f on the fall-through arm (0x8016D0B0 `lui $a1,0xBE4C`), +0.2f on
         * the else (0x8016D0C8, 0x3E4C) */
        if (gPlayer.stateFrames < 0xB) { actorAccelForward(&gPlayerActor, -0.2f, gPlayerActor.beh->maxSpeed); }
        else                  { actorAccelForward(&gPlayerActor, 0.2f, gPlayerActor.beh->maxSpeed); }
        if (gPlayerActor.anim->ended != 0) { playerToIdle(); }
        break;
    case PLAYER_STATE_EDGE_HANG:    /* 0x8016D0EC */
        gPlayerActor.vel = gVec3Zero;
        vec.x = vec.y = vec.z = 0.0f;
        platCarry(&gPlayerEdgePoint, &vec, &gVec3Zero, 0, 0, 0, 0, 0x20,
                      gPlayer.unk4BC, gPlayer.unk4BC);
        vecXZCombine(&gPlayerActor.pos, &gPlayerActor.pos, 0.5f,
                      &gPlayerEdgePoint, 0.5f);
        if (gPlayer.stateFrames > 0x14 && gPlayerActor.anim->ended == 0x13 &&
            randInt(200) < 10) {
            animPlay(&gPlayerActor, 0x12, 0, 0, 0.0f);
        }
        if (gPlayer.unk4D4[0]->n.y <= 0.92) { playerSetState(PLAYER_STATE_LEDGE_DROP); }
        gPlayerActor.col->onGround = 1;
        break;
    case PLAYER_STATE_LEDGE_CLIMB:    /* 0x8016D224 */
        if (nmeAnimPassed(825.0f, &gPlayerActor) != 0) {
            sfxPlayAt(0x9A, &gPlayerActor.pos, 0x5A, 0x80);
        }
        vec.x = vec.y = vec.z = 0.0f;
        platCarry(&gPlayerEdgePoint, &vec, &gVec3Zero, 0, 0, 0, 0, 0x20,
                      gPlayer.unk4D0, gPlayer.unk4D0);
        vec.x = gPlayerEdgePoint.x - gPlayerActor.pos.x;
        vec.y = gPlayerEdgePoint.y - gPlayerActor.pos.y;
        vec.z = gPlayerEdgePoint.z - gPlayerActor.pos.z;
        vec3AccScaled(&gPlayerActor.pos, &vec, 0.4f);
        if (gPlayerActor.anim->ended == 0x23) { playerToIdle(); }
        break;
    case PLAYER_STATE_LEDGE_GRAB:    /* 0x8016D318 */
        vec.x = vec.y = vec.z = 0.0f;
        platCarry(&gPlayerEdgePoint, &vec, &gVec3Zero, 0, 0, 0, 0, 0x20,
                      gPlayer.unk4D0, gPlayer.unk4D0);
        gPlayer.probe.pos.y = gPlayer.probe.pos.y - gPlayer.ledgeDepth;
        gPlayerActor.vel.y = 0.0f;
        if (gPlayer.stateFrames < 0xB) {
            vecXZSub(&vec, &gPlayerEdgePoint, &gPlayerActor.pos);
            vec.x = vec.x * sLedgePull;
            vec.z = vec.z * sLedgePull;
            vec.y = (gPlayerEdgePoint.y + D_801EF440) - gPlayerActor.pos.y;
            vec3AccScaled(&gPlayerActor.pos, &vec, 0.4f);
        }
        break;
    case PLAYER_STATE_LAND:    /* 0x8016D420 */
        if (gPlayerActor.anim->ended != 0) {
            playerToIdle();
        }
        break;
    case PLAYER_STATE_LEDGE_DROP:    /* 0x8016D444 */
        if (gPlayer.stateFrames > 3) {
            /* One compound assignment with the macro clamp. [M9] */
            if (gPlayerActor.col->spheres[0].targetRadius != gPlayerActor.col->spheres[0].radius) {
                gPlayerActor.col->spheres[0].radius += MIN(MAX(-gPlayerActor.beh->sphereRate,
                    (gPlayerActor.col->spheres[0].targetRadius -
                     gPlayerActor.col->spheres[0].radius) / 4.0f),
                    gPlayerActor.beh->sphereRate);
            }
            if (gPlayerActor.stats->prevState == PLAYER_STATE_EDGE_HANG && gPlayer.stateFrames < 6) {
                actorAccelForward(&gPlayerActor, 1.0f, gPlayerActor.beh->maxSpeed);
            }
        }
        if (gPlayer.stateFrames == 3) {
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
            gPlayerActor.flags = gPlayerActor.flags | ACTOR_FLAG_GRAVITY;
            if (gPlayerActor.stats->prevState == PLAYER_STATE_EDGE_HANG) {
                actorAccelForward(&gPlayerActor, 4.0f, gPlayerActor.beh->maxSpeed);
            } else {
                actorAccelForward(&gPlayerActor, -4.0f, gPlayerActor.beh->maxSpeed);
            }
        }
        break;
    case 30:    /* 0x8016D604 */
        if (gPlayer.stateFrames < 5) {
            /* The += comes first: the block's first gBall member. [M10] */
            gBall.pos.y += D_801EF458;
            gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
            gBall.flags = gBall.flags & ~ACTOR_FLAG_GRAVITY;
            gPlayerActor.vel.x = gPlayerActor.vel.x * 0.9;
            gPlayerActor.vel.y = gPlayerActor.vel.y * 0.9;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 0.9;
            break;
        }
        if (gPlayer.stateFrames == 5) {
            gBall.flags = gBall.flags | ACTOR_FLAG_GRAVITY;
            sfxPlayAt(0xA8, &gPlayerActor.pos, 100, 0x80);
            gBall.targetRot.y = gPlayerActor.rot.y;
            gBall.rot.y = gPlayerActor.rot.y;
            ballLetGo();
            gBall.vel.y = (f32)(gPlayerActor.beh->mass * 13.5 /
                (5.0f < gBall.beh->mass
                     ? (f64)gBall.beh->mass : 5.0));
            gBall.vel.x = gBall.vel.z = 0.0f;
            gBall.col->planes[0] = NULL;
            actorAccelForward(&gBall,
                          (f32)(gPlayerActor.beh->mass * 3.0 / gBall.beh->mass),
                          gBall.beh->maxSpeed);
            actorRoll(&gBall, gBall.vel.x, gBall.vel.z);
            gPlayerActor.vel = gVec3Zero;
            gPads[gPadPort].down[PAD_Z] = 0;
            gPads[gPadPort].sincePressed[PAD_Z] = 1000;
            gPlayer.blendTimer = 10;
            if (gPlayerStats[PSTAT_POWERUP(POWERUP_BOOMER)] != 0) {
                gBallState.boomerFrames = 1;
            }
            break;
        }
        /* 0x8016D8A4 */
        if (playerCanEnterState(PLAYER_STATE_WALK) != 0) { playerSetState(PLAYER_STATE_WALK); }
        break;
    case 31:    /* 0x8016D8C4 */
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_VANISH)] != 0 || (gPlayerStats[PSTAT_POWERUP(POWERUP_BOOMER)] != 0 && gBallState.boomerFrames > 0x31)) {
            vecXZSub(&vec, &gBall.pos, &gPlayerActor.pos);
            if (1.0e1f < sqrtf(vec.x * vec.x + vec.z * vec.z)) {
                gPlayerActor.targetRot.y = angleWrap(atan2Table(vec.x, vec.z));
            }
        }
        if (5.9 < gPlayerActor.rot.x || gPlayerActor.rot.x < 4.0f) {
            /* unk084.x is stored first (0x8016D9DC, absolute), unk078 second
             * (0x8016D9E0, through the $s0 the test loaded it with). */
            gPlayerActor.rot.x = gPlayerActor.targetRot.x =
                angleWrap((f32)(gPlayerActor.rot.x - 0.24));
        }
        dy = gBall.pos.y - gPlayerActor.pos.y;
        if (dy > 0.0f ? dy < 15.0f : -dy < 15.0f) {
            if (vecXZDist(&gBall.pos, &gPlayerActor.pos) <
                (gBall.col->spheres[0].radius + gPlayerActor.col->spheres[0].radius) - 18.0f) {
                sfxPlayAt(0xAB, &gPlayerActor.pos, 0x46, 0x8A);
                gPlayerActor.stats->state = PLAYER_STATE_AIM_HIGH;
                gPlayerActor.stats->prevState = 0x1F;
                gBall.vel.x = gBall.vel.x * 0.0f;
                gBall.vel.y = gBall.vel.y * 0.0f;
                gBall.vel.z = gBall.vel.z * 0.0f;
                gPlayer.stateFrames = 0;
                break;
            }
        }
        if (playerBallInReach() == 0) {
            gBall.owner = NULL;
            playerToIdle();
            break;
        }
        /* The height difference and, below, the distance are both the
         * function-wide `fv`. [M11] */
        fv = gBall.pos.y - gPlayerActor.pos.y;
        if (fv < 6.0e1f) {
            vec.x = gPlayerActor.pos.x - gBall.pos.x;
            vec.y = gPlayerActor.pos.y - gBall.pos.y;
            vec.z = gPlayerActor.pos.z - gBall.pos.z;
            if (vec.x * vec.x + vec.z * vec.z < 2.5e2f) {
                pull = (6.0e1f - fv) / 1.2e2f;
                /* Scale, double y, add to one actor, clear y, subtract from
                 * the other: the ROM's order. [M12] */
                vec.x = vec.x * pull;
                vec.y = vec.y * pull;
                vec.z = vec.z * pull;
                vec.y = vec.y + vec.y;
                gBall.pos.x = gBall.pos.x + vec.x;
                gBall.pos.y = gBall.pos.y + vec.y;
                gBall.pos.z = gBall.pos.z + vec.z;
                vec.y = 0.0f;
                gPlayerActor.pos.x = gPlayerActor.pos.x - vec.x;
                gPlayerActor.pos.y = gPlayerActor.pos.y - vec.y;
                gPlayerActor.pos.z = gPlayerActor.pos.z - vec.z;
                if (gPlayer.restPlat->act.scale.x <= 0.001) {
                    /* Member stores: the six coordinates below are read again.
                     * [M13] */
                    gCamera.lookSpeedDelay = 2;
                    gCamera.lookSpeed = 0.0f;
                }
                /* y last, z before x. [M14] */
                vec.z = gPlayerActor.pos.z - gBall.pos.z;
                vec.x = gPlayerActor.pos.x - gBall.pos.x;
                vec.y = gPlayerActor.pos.y - gBall.pos.y;
                fv = sqrtf(vec.x * vec.x + vec.y * vec.y + vec.z * vec.z);
                if (fv < gBall.speed) {
                    /* The quotient is a value of its own: `div.s $f4,$f22,$f0`
                     * (0x8016DCFC) leaves the distance in $f22, and the scale k
                     * above was in $f2. */
                    speedScale = fv / gBall.speed;
                    gBall.vel.x = gBall.vel.x * speedScale;
                    gBall.vel.y = gBall.vel.y * speedScale;
                    gBall.vel.z = gBall.vel.z * speedScale;
                }
            }
        }
        break;
    case PLAYER_STATE_CAST:    /* 0x8016DD44 */
        if (gPlayerStats[PSTAT_CAST] != POWERUP_NONE) {
            gPlayerActor.vel.x = gPlayerActor.vel.x * 0.6;
            gPlayerActor.vel.y = gPlayerActor.vel.y * 0.6;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 0.6;
        }
        if (gPlayerActor.stats->prevState == PLAYER_STATE_AIR && gPlayer.stateFrames < 0x1E) {
            gPlayerActor.vel.y = 0.0f;
        }
        switch (gPlayerStats[PSTAT_CAST]) {
        case -1:
        case POWERUP_BOWLING: case POWERUP_POWER: case POWERUP_BEARING: case POWERUP_BEACH:
        case POWERUP_SNOW: case POWERUP_CBALL: case POWERUP_BOOMER: case POWERUP_VANISH:
            if (gPlayer.stateFrames != 8) { break; }
            sfxPlayAt(0xB0, &gPlayerActor.pos, 0x64, 0x80);
            bulletFire(&gPlayerActor, 0, 1);
            gPlayerActor.targetRot.y = gPlayerActor.rot.y;
            break;
        case POWERUP_RBLADES: case POWERUP_DEATH: case POWERUP_FROG:
            if (gPlayer.stateFrames != 0xA) { break; }
            sfxPlayAt(0xB0, &gPlayerActor.pos, 0x64, 0x80);
            bulletFire(&gPlayerActor, 2, 1);
            gPlayerActor.targetRot.y = gPlayerActor.rot.y;
            break;
        case POWERUP_STICKY: case POWERUP_HERCULES: case POWERUP_FAST: case POWERUP_BLADES:
            if (nmeAnimPassed(561.0f, &gPlayerActor) == 0) { break; }
            sfxPlayAt(0xB0, &gPlayerActor.pos, 0x64, 0x80);
            bulletFire(&gPlayerActor, 1, 1);
            gPlayerActor.targetRot.y = gPlayerActor.rot.y;
            break;
        default:
            break;
        }
        break;
    case 33:    /* 0x8016DEE0 */
        /* No locals: one store per statement. [M15] */
        gPlayer.sfx[1].level = MIN(gPlayer.bladeSpin * 60.0f + 60.0f, 220.0f);
        gPlayer.sfx[1].pitch = MIN(MAX(10.0f, gPlayer.bladeSpin * 200.0f - 50.0f), 200.0f);
        gPlayer.bladeSpin = gPlayer.bladeSpin * 0.95;
        if (gPads[gPadPort].down[PAD_A] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            dv = gPlayer.bladeSpin + gGravity * 0.06;
            if (gGravity * 1.001 < dv) { dv = gGravity * 1.001; }
            gPlayer.bladeSpin = dv;
        }
        g = gPlayer.bladeSpin;
        if (g < gGravity * 0.25) { g = gGravity * 0.25; }
        gPlayer.bladeSpin = g;
        if (gControlMode == CONTROL_MODE_NORMAL) {
            if (gPads[gPadPort].down[PAD_B] != 0) {
                gb = gPads[gPadPort].stickMag / 300.0f;
                gPlayerActor.targetRot.x =
                    angleWrap(gb < 0.6 ? gb + 3.141592654 : 3.7415926f);
                gPlayerActor.vel.x = gPlayerActor.vel.x * 0.85;
                gPlayerActor.vel.z = gPlayerActor.vel.z * 0.85;
                gPlayerActor.beh->moveSpeed = 2.3333333f;
                gPlayerActor.flags = gPlayerActor.flags & ~ACTOR_FLAG_GRAVITY;
                gPlayerActor.vel.y = gPlayerActor.vel.y * 0.98;
                gPlayer.bladeSpin = gPlayer.bladeSpin * 0.8 + gGravity * 0.8 * 0.2;
            } else {
                gc = gPads[gPadPort].stickMag / 90.0f;
                gPlayerActor.targetRot.x =
                    /* 3.84159255f, NOT 3.8415927f: cc1n64 rounds "3.8415927f" to 0x4075DCA8,
                     * the ROM pool word at 0x80108018 is 0x4075DCA7 (pi+0.7 rounded in f32). */
                    angleWrap(gc < 0.7 ? gc + 3.141592654 : 3.84159255f);
                gPlayerActor.flags = gPlayerActor.flags | ACTOR_FLAG_GRAVITY;
                if (gPads[gPadPort].downPrev[PAD_B] == 0) {
                    g = angleWrap(gPlayerActor.rot.x - 3.141592654);
                    gPlayerActor.vel.y = gPlayerActor.vel.y +
                        gPlayer.bladeSpin * (1.0 - g / 1.8);
                }
            }
        } else {
            gPlayerActor.targetRot.x = 3.1415927f;
        }
        if (gBallState.ownerTimer == 0 && gBall.owner == NULL &&
            (gBall.flags & ACTOR_FLAG_TOUCHED_PLAYER) != 0) {
            gBall.owner = &gPlayerActor;
            gPlayer.letGoFrames = 0;
            gPlayer.blendTimer = sBlendFrames - 1;
        }
        if (gBall.owner == &gPlayerActor && gBallState.ownerTimer == 0) {
            ballTurnWithPlayer();
            hi = gGravity * 5.0f *
                 (gPlayerActor.beh->mass /
                  (gPlayerActor.beh->mass + gBall.beh->mass * 3.0f / 4.0f));
            gPlayerActor.beh->moveSpeed = hi;
            lo = -gGravity * 6.0f *
                 ((gPlayerActor.beh->mass + gBall.beh->mass / 2.0f) /
                  gPlayerActor.beh->mass);
            vec.x = 0.0f;
            vec.z = 0.0f;
            if (gBall.col->contactFlags != 0) {
                gBall.flags = gBall.flags | ACTOR_FLAG_GRAVITY;
                gBall.vel = gPlayerActor.vel;
                vec.y = gBall.col->spheres[0].radius + -9.0f;
                lo = -gGravity;
                vec3RotateAxis(&vec, &vec,
                              angleWrap(gPlayerActor.rot.x - 3.141592654), AXIS_X);
                vec3RotateY(&vec, &vec, gPlayerActor.rot.y);
                /* The two arms are separate copies down to the call. [M16] */
                blend = (f32)gPlayer.blendTimer / (f32)sBlendFrames;
                vec2.x = gBall.pos.x + vec.x;
                vec2.y = gBall.pos.y + vec.y;
                vec2.z = gBall.pos.z + vec.z;
                vec3Combine(&gPlayerActor.pos, &gPlayerActor.pos, blend, &vec2,
                              1.0f - blend);
            } else {
                gBall.flags = gBall.flags & ~ACTOR_FLAG_GRAVITY;
                gBall.vel = gPlayerActor.vel;
                vec.y = -(gBall.col->spheres[0].radius + -9.0f);
                vec3RotateAxis(&vec, &vec,
                              angleWrap(gPlayerActor.rot.x - 3.141592654), AXIS_X);
                vec3RotateY(&vec, &vec, gPlayerActor.rot.y);
                blendb = (f32)gPlayer.blendTimer / (f32)sBlendFrames;
                vec2.x = gPlayerActor.pos.x + vec.x;
                vec2.y = gPlayerActor.pos.y + vec.y;
                vec2.z = gPlayerActor.pos.z + vec.z;
                vec3Combine(&gBall.pos, &gBall.pos, blendb, &vec2,
                              1.0f - blendb);
            }
            if (gPads[gPadPort].down[PAD_Z] != 0 &&
                gBall.col->contactFlags == 0) {
                gBallState.ownerTimer = 6;
                gCamera.follow = &gPlayerActor.pos;
                gCamera.lead = &gPlayerActor.vel;
                gBall.flags = gBall.flags | ACTOR_FLAG_GRAVITY;
            }
        } else {
            hi = gGravity * 6.0f;
            lo = -gGravity * 5.0f;
        }
        if (gPlayerActor.vel.y < lo) {
            gPlayerActor.vel.y = lo;
        } else if (hi < gPlayerActor.vel.y) {
            gPlayerActor.vel.y = hi;
        }
        break;
    case PLAYER_STATE_TAKE_BALL:    /* 0x8016E790 */
        for (i = 0; i < 4; i++) {
            /* The two positions go to VDOT as addresses. [M17] */
            plane = gPlayerActor.col->planes[i];
            if (plane != NULL) {
                if ((VDOT(&gPlayerActor.pos, &plane->n) + plane->d) *
                    (VDOT(&gBall.pos, &plane->n) + plane->d) < 0.0f) {
                    playerToIdle();
                    if (gBall.owner == &gPlayerActor) { gBall.owner = NULL; }
                    break;
                }
            }
        }
        if (gPlayerActor.stats->state != PLAYER_STATE_TAKE_BALL) { break; }
        actorSteerAngle(&gPlayerActor, STEER_HALF);
        gPlayerActor.col->spheres[0].targetRadius = (f32)(gBall.col->spheres[0].targetRadius + 0.05);
        platCarry(&gPlayerEdgePoint, &vec, &gVec3Zero, 0, 0, 0, 0, 0x20,
                      gPlayer.unk4BC, gPlayer.unk4BC);
        if (gPlayerActor.anim->ended != 0) {
            gBall.pos = gPlayerEdgePoint;
            gBall.pos.y = (f32)(gBall.pos.y +
                (gBall.radius - gPlayerActor.scale.x * 13.0 / 0.05));
            playerSetState(PLAYER_STATE_BALL);
            break;
        }
        vec.x = gTakeBallTarget.x - gPlayerEdgePoint.x;
        vec.y = gTakeBallTarget.y - gPlayerEdgePoint.y;
        vec.z = gTakeBallTarget.z - gPlayerEdgePoint.z;
        if ((f32)(gPlayerActor.anim->segs[8].first +
                  (gPlayerActor.anim->segs[8].last -
                   gPlayerActor.anim->segs[8].first) / 2) < gPlayerActor.anim->frame) {
            vec3AccScaled(&gPlayerActor.pos, &vec, -0.15f);
            gPlayerActor.pos.y = (gBall.pos.y + gPlayerActor.pos.y) / 2.0f;
            if (9.0 < gBall.radius) {
                gPlayerActor.pos.y = (f32)(gPlayerActor.pos.y + (gBall.radius - 9.0));
            }
            vecXZCopy(&gBall.pos, &gPlayerActor.pos);
        } else {
            vec3AccScaled(&gPlayerActor.pos, &vec, (f32)(0.4 / gPlayer.stateFrames));
        }
        gTakeBallFollow.y = gPlayerActor.pos.y;
        break;
    case PLAYER_STATE_SLIDE:    /* 0x8016EAFC */
        if (playerCanEnterState(PLAYER_STATE_LEDGE_GRAB) != 0) {
            playerSetState(PLAYER_STATE_LEDGE_GRAB);
            break;
        }
        if (gPlayer.unk530 == 1) { break; }
        if (gPlayer.stateFrames == 4) { animSetSpeed(&gPlayerActor, 0); }
        /* The ROM's constant is the f64 at 0x80108094 (3FB999999999999A = 0.1);
         * splat labels 0x80108090 as a .double and 0x80108098 as a .float, so the
         * real literal straddles that boundary -- same class of rodata mis-split
         * as jtbl_80107BA8. Spelled as the literal here. */
        if (0.1 < sqrtf(gPlayerActor.vel.x * gPlayerActor.vel.x +
                        gPlayerActor.vel.z * gPlayerActor.vel.z)) {
            if (gPlayerActor.col->planes[0] != NULL &&
                gPlayerActor.col->onGround == 0) {
                gPlayerActor.targetRot.y = angleWrap(
                    atan2Table(gPlayerActor.col->planes[0]->n.x,
                                  gPlayerActor.col->planes[0]->n.z));
                if (gPlayerActor.speed != 0.0f && gPlayerActor.speed < 5.0f) {
                    /* 2nd arg is unk084.y -- the angleWrap result just stored to it.  ROM
                     * 0x8016EBF0 `mov.s $f14,$f0` keeps that value in the arg register and
                     * stores it from $f14; the old `0.1` 2nd arg emitted a spurious extra pool
                     * literal (0.1f) and broke the pool order from 0x801080A0 on. */
                    if (angleDist(gPlayerActor.rot.y, gPlayerActor.targetRot.y) < 0.1) {
                        slideScale = (gPlayerActor.speed + 1.5) / gPlayerActor.speed;
                        /* VSCALE with the vector's address as its operand.
                         * [M18] */
                        VSCALE(&gPlayerActor.vel, slideScale);
                    }
                }
            } else {
                gPlayerActor.targetRot.y = angleWrap(
                    atan2Table(gPlayerActor.vel.x, gPlayerActor.vel.z));
            }
            /* inside the speed test: ROM 0x8016EBA0 `bc1f` goes to the tail,
             * not to the unk000 test at 0x8016ECDC */
            if (gPlayerActor.col->planes[0] != NULL) {
                vec3AddScaled(&vec, &gPlayerActor.pos, &gPlayerActor.col->planes[0]->n,
                              (f32)(-gPlayerActor.radius * 0.88));
                vec.x = vec.x + (f32)(randInt(7) - 3);
                vec.z = vec.z + (f32)(randInt(7) - 3);
                vec2.x = (f32)(gPlayerActor.vel.x / 1.4);
                vec2.y = 2.0f;
                vec2.z = (f32)(gPlayerActor.vel.z / 1.4);
                pclSpawn(PCL_SMOKE, &vec, &vec2, 0, 0);
            }
        }
        break;
    case PLAYER_STATE_RIDE:    /* 0x8016EDD0 */
        gPlayerActor.owner->targetRot = gPlayerActor.targetRot;
        actorSteerAngle(gPlayerActor.owner, STEER_HALF);
        gNmes[gPlayerActor.owner->stats->enemyIndex].ai.pause = 10;
        if (gPads[gPadPort].down[PAD_A] == 0 && gControlMode == CONTROL_MODE_NORMAL) {
            gPlayer.hopCount = 0;
        }
        playerRideUpdate();
        if (gPads[gPadPort].down[PAD_A] != 0 && gControlMode == CONTROL_MODE_NORMAL &&
            gPlayerActor.owner->col->onGround != 0 && gPlayer.actionDelay == 0 &&
            gPlayer.stateFrames > 5) {
            if (gPlayer.hopCount == 0) {
                animPlay(gPlayerActor.owner, 10, 0, 0, 0.0f);
                animPlay(gPlayerActor.owner, 7, 0, 1, 0.0f);
                gPlayer.actionDelay = 5;
            } else {
                gPlayer.actionDelay = 1;
                animPlay(gPlayerActor.owner, 7, 0, 0, 0.0f);
                sfxPlayAt(0x13, &gPlayerActor.pos, 100, 0x80);
            }
        }
        /* 0x8016EF98 and 0x8016EFB8 both go to 0x80170238, the unk038 test, not to
         * the tail and not to the unk058.y store: the countdown block is nested,
         * the store belongs to the `== 0` arm, and the unk038 test always runs. */
        if (gPlayer.actionDelay != 0) {
            gPlayer.actionDelay = gPlayer.actionDelay - 1;
            if (gPlayer.actionDelay == 0) {
                sfxPlayAt(0x13, &gPlayerActor.pos, 100, 0x80);
                if (gPlayer.hopCount < 0xF) { gPlayer.hopCount = gPlayer.hopCount + 4; }
                gPlayerActor.owner->vel.x = gPlayerActor.owner->vel.y =
                    gPlayerActor.owner->vel.z = 0.0f;
                gPlayerActor.owner->vel.y = (f32)(gPlayer.hopCount + 8);
            }
        }
        /* the same statement ends case 40; jump2 cross-jumps the two copies and
         * keeps case 40's (0x80170238), so no goto is needed */
        if (gPads[gPadPort].pressed[PAD_Z] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            playerLetGoRide();
        }
        break;
    case 44:    /* 0x8016F02C */
        if ((f32)gPlayer.stateFrames <= sTongueFrames) {
            gTonguePath[gPlayer.stateFrames].x = gTongue->act.pos.x - gPlayerActor.pos.x;
            gTonguePath[gPlayer.stateFrames].y = gTongue->act.pos.y - gPlayerActor.pos.y;
            gTonguePath[gPlayer.stateFrames].z = gTongue->act.pos.z - gPlayerActor.pos.z;
            /* Element unk12 + 1 through its address: indexed in place,
             * `gTonguePath[unk12 + 1].x`, this block is three instructions
             * longer (measured). */
            (&gTonguePath[gPlayer.stateFrames + 1])->x = gTongue->act.pos.x - gPlayerActor.pos.x;
            (&gTonguePath[gPlayer.stateFrames + 1])->y = gTongue->act.pos.y - gPlayerActor.pos.y;
            (&gTonguePath[gPlayer.stateFrames + 1])->z = gTongue->act.pos.z - gPlayerActor.pos.z;
            pick = gPlayer.stateFrames;
        } else if (gTongue != NULL) {
            gTongue->target = 0;
            gTongue->act.vel.x = gTongue->act.vel.y = gTongue->act.vel.z = 0.0f;
            pick = (s32)((sTongueFrames + sTongueFrames) - (f32)gPlayer.stateFrames + 1.0f);
            if (pick >= 0) {
                /* The element through its address. [M19] */
                gTongue->act.pos.x = (&gTonguePath[pick])->x + gPlayerActor.pos.x;
                gTongue->act.pos.y = (&gTonguePath[pick])->y + gPlayerActor.pos.y;
                gTongue->act.pos.z = (&gTonguePath[pick])->z + gPlayerActor.pos.z;
                gTongue->sub[0].pos = gTongue->act.pos;
            }
        }
        /* ODDITY: 3 (owner ruling of 2026-11-26): `pick` is read unassigned on
         * one path, as the ROM does. [M20] */
        for (i = 0; i <= pick; i++) {
            if (i < pick) {
                /* 0x8016F258..278: the entry copy of the test runs `mov.s $f0,$f22`
                 * and the body's division uses the test's own $f0/$f2 on both
                 * paths.  That is cse_around_loop, which needs the quotient to be
                 * the first thing in a loop whose test is at the bottom. */
                for (j = 0; (f32)j < sTongueDotSteps; j++) {
                    u = (f32)j / sTongueDotSteps;
                    vec3Combine(&vec, &gTonguePath[i], u,
                                  &gTonguePath[i + 1], 1.0f - u);
                    /* VADD with the player's position as an address, as in
                     * case 34. [M21] */
                    VADD(&vec, &vec, &gPlayerActor.pos);
                    playerTongueDot(&vec);
                }
            } else {
                /* ROM 0x8016F308 walks the element address in $s3 (+0xC).  The
                 * element through its address, as above; indexed in place the
                 * function changes length (measured). */
                vec.x = (&gTonguePath[i])->x + gPlayerActor.pos.x;
                vec.y = (&gTonguePath[i])->y + gPlayerActor.pos.y;
                vec.z = (&gTonguePath[i])->z + gPlayerActor.pos.z;
                playerTongueDot(&vec);
            }
        }
        /* 0x8016F368/374 go to 0x8016F79C, the first of the two closing tests,
         * not to the tail: everything up to there is inside this `if`. */
        if (gTongue != NULL && gTongue->prev != 0) {
            /* The array is indexed, not walked by a pointer. [M22] */
            for (i = 0; i < gNmeCount; i++) {
                if (gTongueCaught == 0 && gNmes[i].actor.liveState == 1 &&
                    gNmes[i].actor.radius <= gPlayerSquash[0]) {
                    if (vec3DistSq(&gNmes[i].actor.pos, &gTongue->act.pos) <
                        (gNmes[i].actor.radius + 1.0e1f) *
                        (gNmes[i].actor.radius + 1.0e1f)) {
                        gNmes[i].actor.liveState = 10;
                        gNmes[i].ai.flags = gNmes[i].ai.flags | NME_FLAG_CAPTURED;
                        gTongue->target = 0;
                        if (sTongueFrames >= (f32)gPlayer.stateFrames) {
                            sTongueFrames = (f32)gPlayer.stateFrames;
                        }
                        gTongueCaught = 1;
                    }
                }
                if ((gNmes[i].ai.flags & NME_FLAG_CAPTURED) != 0) {
                    ta = (f32)gPlayer.stateFrames / (sTongueFrames + sTongueFrames);
                    vec3Combine(&gNmes[i].actor.pos, &gTongue->act.pos, ta,
                                  &gNmes[i].actor.pos, 1.0f - ta);
                }
            }
            for (group = gGaribGpList.sentinel.next; group != &gGaribGpList.sentinel; group = group->next) {
                for (garib = group->list.sentinel.next; garib != &group->list.sentinel; garib = garib->next) {
                    /* 0x8016F544/550 go to the `== 10` test at 0x8016F5C8, so that
                     * test is not inside this one. */
                    if (gTongueCaught == 0 && garib->state != GARIB_HIDDEN && garib->unk0F != 10) {
                        if (vec3DistSq(&garib->spr.pos, &gTongue->act.pos) <
                            256.0f) {
                            garib->unk0F = 10;
                            if (sTongueFrames >= (f32)gPlayer.stateFrames) {
                                sTongueFrames = (f32)gPlayer.stateFrames;
                            }
                            gTongueCaught = 1;
                        }
                    }
                    if (garib->unk0F == 10) {
                        tb = (f32)gPlayer.stateFrames / (sTongueFrames + sTongueFrames);
                        vec3Combine(&garib->spr.pos, &gTongue->act.pos, tb, &garib->spr.pos,
                                      1.0f - tb);
                        group->centre.x = group->centre.y = group->centre.z = 0.0f;
                        for (member = group->list.sentinel.next; member != &group->list.sentinel; member = member->next) {
                            group->centre.x = group->centre.x + member->spr.pos.x;
                            group->centre.y = group->centre.y + member->spr.pos.y;
                            group->centre.z = group->centre.z + member->spr.pos.z;
                        }
                        group->centre.x = group->centre.x * (1.0f / (f32)group->list.count);
                        group->centre.y = group->centre.y * (1.0f / (f32)group->list.count);
                        group->centre.z = group->centre.z * (1.0f / (f32)group->list.count);
                        for (member = group->list.sentinel.next; member != &group->list.sentinel; member = member->next) {
                            dist = vec3Dist(&group->centre, &member->spr.pos);
                            if (group->radius < dist) { group->radius = dist; }
                        }
                        group->radius = group->radius + 3.0e1f;
                    }
                }
            }
            if (gTongueCaught == 0 && gTongue->act.col != NULL &&
                gTongue->act.col->contactFlags != 0) {
                gTongue->target = 0;
                gTongue->act.vel.x = gTongue->act.vel.y = gTongue->act.vel.z = 0.0f;
                if (sTongueFrames >= (f32)gPlayer.stateFrames) { sTongueFrames = (f32)gPlayer.stateFrames; }
                gTongueCaught = 1;
            }
        }
        if (sTongueFrames + sTongueFrames + 1.0f <= (f32)gPlayer.stateFrames) {
            for (i = 0; i < gNmeCount; i++) {
                if ((gNmes[i].ai.flags & NME_FLAG_CAPTURED) != 0) {
                    nmeKill(&gNmes[i]);
                    gainLife();
                    sfxPlayAt(0x6F, &gPlayerActor.pos, 100, 0xA0);
                    gPlayerActor.scale.x = (f32)(gPlayerActor.scale.x * 1.4);
                    gPlayerActor.scale.y = (f32)(gPlayerActor.scale.y * 1.4);
                    gPlayerActor.scale.z = (f32)(gPlayerActor.scale.z * 1.4);
                }
            }
        }
        if (sTongueFrames + sTongueFrames + 2.0f <= (f32)gPlayer.stateFrames) {
            bullet = gTongue;
            gTongue = NULL;
            bullet->act.timer = 1;
            playerSetState(0x25);
        }
        break;
    case 37:    /* 0x8016F908 */
        if (nmeAnimPassed(35.0f, &gPlayerActor) != 0 && randInt(0x32) < 5) {
            sfxPlayAt(0xDA, &gPlayerActor.pos, 0x64, 0x76);
        }
        if (gPlayerActor.col->onGround != 0 && gPlayerActor.col->wasOnGround == 0) {
            gPlayerActor.vel.x = gPlayerActor.vel.x * 0.25;
            gPlayerActor.vel.z = gPlayerActor.vel.z * 0.25;
        }
        break;
    case 38:    /* 0x8016F9B8 */
        gPlayerActor.damping = 0.9f;
        if (gPlayerActor.col->onGround == 0) {
            if (gPlayerActor.anim->ended != 8) { break; }
            if (gPlayerActor.col->planes[0] == NULL) { break; }
            if (!(0.0f < gPlayerActor.col->planes[0]->n.y)) { break; }
        }
        if (gPlayerActor.anim->qSeg[0] != ANIM_NO_SEG) { break; }
        if (gPlayerActor.anim->seg != 7) { break; }
        if (!((f32)(gPlayerActor.anim->segs[7].first + 5) <
              gPlayerActor.anim->frame)) { break; }
        sfxPlayAt(0xDA, &gPlayerActor.pos, 0x64, 0x76);
        animPlay(&gPlayerActor, 8, 0, 1, 0.0f);
        break;
    case 39:    /* 0x8016FA98 */
        gPlayerActor.damping = 0.9f;
        if (gPlayer.hopCount != 0) { gPlayer.hopCount = gPlayer.hopCount + 1; }
        if (gPlayerActor.col->onGround != 0) {
            if (gPlayerActor.col->wasOnGround == 0) {
                gPlayerActor.vel.x = gPlayerActor.vel.x * 0.25;
                gPlayerActor.vel.z = gPlayerActor.vel.z * 0.25;
            }
            if (nmeAnimPassed(5.0f, &gPlayerActor) != 0) {
                sfxPlayAt(0xDA, &gPlayerActor.pos, 0x32, 0x76);
                gPlayerActor.vel.y = 3.0f;
                actorAccelFacing(&gPlayerActor, 4.0f, gPlayerActor.beh->moveSpeed);
                gPlayer.hopCount = 1;
            }
        }
        if (gPlayerActor.anim->ended != 0) {
            animPlay(&gPlayerActor, 0xF, 0, 0, -gPlayerActor.anim->speed);
        }
        break;
    case 40:    /* 0x8016FBC0 */
        /* The quaternion is the stack variable case 42 also uses: the ROM has it
         * at $sp+0x48 in both (0x8016FC64 `addiu $s1,$sp,0x48`), with case 42's
         * second one at $sp+0x58.  Slots follow declaration order. */
        /* No pointer local shared by this call and the test below. [M23] */
        playerOrientFromNode(gPlayer.ridden->model->root->child,
                      gPlayer.ridden->anim->frame,
                      gPlayer.ridden->anim->segs[gPlayer.ridden->anim->seg].first,
                      gPlayer.ridden->anim->segs[gPlayer.ridden->anim->seg].last,
                      gPlayer.ridden->anim->speed);
        vec.x = 0.0f;
        vec.y = 9.0f;
        vec.z = sqrtf(gPlayer.ridden->vel.x * gPlayer.ridden->vel.x +
                       gPlayer.ridden->vel.z * gPlayer.ridden->vel.z) - 8.0f;
        quatToAxisAngle(&quat, &gPlayerActor.orient);
        vec3RotateAxisAngle(&gPlayer.rideOffset, &vec, &quat);
        /* The sphere reached through its address. [M24] */
        gPlayerActor.pos = (&gPlayer.ridden->col->spheres[gPlayer.rideSphere])->pos;
        vec3RotateQuat(&vec, &gPlayer.rideOffset, &gPlayer.ridden->orient);
        gPlayerActor.pos.x = gPlayerActor.pos.x + vec.x;
        gPlayerActor.pos.y = gPlayerActor.pos.y + vec.y;
        gPlayerActor.pos.z = gPlayerActor.pos.z + vec.z;
        gPlayer.ridden->targetRot.y = gPlayerActor.targetRot.y;
        gPlayerActor.targetRot.y = gPlayerActor.rot.y = gPlayer.ridden->rot.y;
        /* The macro clamp, with the lower bound added on the right: written
         * `sRideAnimScaleMin + MIN(..)` the add.s at 0x8016FE3C and 0x8016FE64 come
         * out with their operands exchanged (measured). */
        stickScale = MIN(MAX(gPads[gPadPort].stickMag / 24.0f, 0.0f),
                   sRideAnimScaleMax - sRideAnimScaleMin) + sRideAnimScaleMin;
        gRideAnimScale = stickScale;
        if (gPlayer.ridden->anim->seg == 0xF) {
            /* 0x8016FEB0..0x8016FEFC: the flag is the ENT's unk28, not the Actor's,
             * and it is cleared around the call and set again after it. */
            gPlayer.ridden->anim->speed =
                (f32)(gPlayer.ridden->anim->segs[0xF].speed * stickScale);
            gPlayer.ridden->flags = gPlayer.ridden->flags & ~ACTOR_FLAG_NO_SPEED_CAP;
            actorAccelForward(gPlayer.ridden, gPlayer.ridden->beh->accel,
                          (f32)(gPlayer.ridden->beh->moveSpeed * stickScale));
            gPlayer.ridden->flags = gPlayer.ridden->flags | ACTOR_FLAG_NO_SPEED_CAP;
        } else {
            gPlayerActor.flags &= ~ACTOR_FLAG_HIT_ACTORS;
            if (131.0f <= gPlayer.ridden->anim->frame &&
                gPlayer.ridden->anim->frame <= 172.0f) {
                vec.x = gPlayer.ridden->col->spheres[1].pos.x - gPlayer.ridden->pos.x;
                vec.y = gPlayer.ridden->col->spheres[1].pos.y - gPlayer.ridden->pos.y;
                vec.z = gPlayer.ridden->col->spheres[1].pos.z - gPlayer.ridden->pos.z;
                vec3Normalize(&vec);
                vec3AddScaled(&vec2, &gPlayer.ridden->pos, &vec, 13.0f);
                vec3AddScaled(&vec, &gPlayer.ridden->col->spheres[1].pos, &vec, 13.0f);
                if (gPlayer.ridden->anim->frame <
                    gPlayer.ridden->anim->segs[gPlayer.ridden->anim->seg].speed + 131.0f) {
                    if (sRideBlur != NULL) {
                        if (sRideBlur->prev != NULL) {
                            blurRemove(sRideBlur);
                        }
                    } else {
                        sRideBlur = jalloc(sizeof(BlurTrail), 1, "Blur");
                    }
                    blurAdd(sRideBlur);
                    blurStart(sRideBlur, &vec, &vec2, 0xFF, 0, 0x1E, 0x1E);
                }
                blurAddSeg(sRideBlur, &vec, &vec2);
            }
            for (i = 0; i < gNmeCount; i++) {
                if (gNmes[i].actor.liveState == 1 &&
                    &gNmes[i].actor != gPlayer.ridden) {
                    if (vec3Dist(&gNmes[i].actor.pos,
                                      &gPlayer.ridden->col->spheres[1].pos) <=
                        gNmes[i].actor.radius +
                            gPlayer.ridden->col->spheres[1].radius + 5.0f) {
                        nmeKill(&gNmes[i]);
                    }
                }
            }
        }
        gUpAxisAngle.w = gPlayerActor.rot.y;
        axisAngleToQuat(&quat, &gUpAxisAngle);
        quatMul(&gPlayerActor.orient, &quat, &gPlayerActor.orient);
        /* unk036 (ROM 0x801701C0 lbu +0x36), not unk03A. */
        if (gPads[gPadPort].pressed[PAD_A] != 0 &&
            gPlayer.ridden->col->onGround != 0) {
            animPlay(gPlayer.ridden, 0, 0, 0, 0.0f);
            animPlay(gPlayer.ridden, 0xF, 1, 1,
                          gPlayer.ridden->anim->segs[0xF].speed *
                              gRideAnimScale);
        }
        if (gPads[gPadPort].pressed[PAD_Z] != 0 && gControlMode == CONTROL_MODE_NORMAL) {
            playerLetGoRide();
        }
        break;
    case PLAYER_STATE_SCRIPTED:    /* 0x80170288 */
        playerFootsteps();
        if (gPlayerActor.anim->seg == 0xD || gPlayerActor.anim->seg == 0x17) {
            gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
            /* indexed in place and with unk4C on the left: 0x801702EC adds
             * index*12 + base (a pointer local gives base + index) and 0x80170314
             * loads unk4C ahead of the int->double conversions */
            if (gPlayerActor.anim->frame >
                gPlayerActor.anim->segs[gPlayerActor.anim->seg].first +
                    (gPlayerActor.anim->segs[gPlayerActor.anim->seg].last -
                     gPlayerActor.anim->segs[gPlayerActor.anim->seg].first) * 0.6) {
                animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
                gPlayerActor.stats->state = PLAYER_STATE_IDLE;
            }
        }
        break;
    case PLAYER_STATE_LOCATE:    /* 0x8017035C */
        /* VSUB with both positions as addresses, written out at every site.
         * [M25] */
        vec.x = (-12.0f);
        vec.z = 0.0f;
        vec3RotateY(&vec, &vec, gCamEye.rot.y);
        for (i = 0; i < 2; i++) {
            if (gPlayer.thought[i] != NULL) {
                vecXZAdd(&gPlayer.thought[i]->pos, &gPlayerActor.pos, &vec);
                gPlayer.thought[i]->pos.y = gPlayerActor.pos.y + 20.0f;
            }
        }
        if (gPlayerActor.anim->seg >= 0x30 && gPlayerActor.anim->seg <= 0x31) {
            for (i = 0; i < 2; i++) {
                bubble = gPlayer.thought[i];
                if (bubble != NULL) {
                    /* `dd`: the difference is a value of its own inside the
                     * expression. [M26] */
                    sprScale = bubble->anim.desc.scaleEnd +
                         (s16)(((1 - i) * 0x28 - (dd = bubble->scaleX - 0x30)) / 2);
                    bubble->anim.desc.scaleEnd = sprScale;
                    bubble->anim.desc.scaleStart = sprScale;
                    bubble->scaleY = sprScale;
                    bubble->scaleX = sprScale;
                }
            }
            if (gPlayer.locateGaribs == 0 && gBallState.lostTimer != 0) {
                /* One chained assignment of the macro MAX. [M27] */
                v = 1.0f;
                gPlayer.thought[1]->scaleY = gPlayer.thought[1]->scaleX =
                    MAX(0.0f, (f32)gPlayer.thought[1]->scaleX +
                              sineWave(v, (f32)gModeFrames, 0) * 16.0f);
            }
            if (nmeAnimPassed(776.0f, &gPlayerActor) != 0) {
                sfxPlayAt((s16)(0xB2 - gPlayer.locateGaribs), &gPlayerActor.pos, 100, 0x80);
            }
            if (gPlayerActor.stats->prevState == PLAYER_STATE_AIR || gPlayerActor.stats->prevState == PLAYER_STATE_CAST) {
                gPlayerActor.vel.y = (f32)(gPlayerActor.vel.y * 0.5);
            }
            /* 0x801705BC..0x8017064C: .L80170650 is reached two ways -- either the
             * first conjunction holds, or (at .L8017060C) gPlayer.locateGaribs == 1 with
             * Pad.unk01A[5] == 0. The second arm was missing entirely. */
            if ((gPlayer.locateGaribs == 0 && gPads[gPadPort].down[PAD_B] == 0 &&
                 gBallState.state != BALL_STATE_DESTROYED) ||
                (gPlayer.locateGaribs == 1 && gPads[gPadPort].down[PAD_R] == 0)) {
                if (gPlayerActor.anim->seg == 0x31) {
                    gPlayerActor.anim->loop = 0;
                    animPlay(&gPlayerActor, 0x32, 0, 1, 1.0f);
                    animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
                }
            }
            if (gPlayer.locateGaribs == 1) {
                nearest = 1.0e7f;
                for (group = gGaribGpList.sentinel.next; group != &gGaribGpList.sentinel; group = group->next) {
                    for (garib = group->list.sentinel.next; garib != &group->list.sentinel; garib = garib->next) {
                        if (garib->state != GARIB_HIDDEN && garib->kind != GARIB_KIND_LIFE) {
                            v = vec3Dist(&garib->spr.pos, &gPlayerActor.pos);
                            if (v < nearest) {
                                vec = garib->spr.pos;
                                nearest = v;
                            }
                        }
                    }
                }
                for (i = 0; i < gNmeCount; i++) {
                    if ((gNmes[i].ai.flags & NME_FLAG_HAS_GARIB) != 0 &&
                        (gNmes[i].ai.flags & NME_FLAG_GARIB_DROPPED) == 0) {
                        v = vec3Dist(&gNmes[i].actor.pos,
                                          &gPlayerActor.pos);
                        if (v < nearest) {
                            vec = gNmes[i].actor.pos;
                            nearest = v;
                        }
                    }
                }
                if (nearest < 1.0e7f) {
                    vec.x = vec.x - gPlayerActor.pos.x;
                    vec.y = vec.y - gPlayerActor.pos.y;
                    vec.z = vec.z - gPlayerActor.pos.z;
                } else {
                    vec.x = (f32)(randInt(20000) - 10000);
                    vec.y = (f32)(randInt(20000) - 10000);
                    vec.z = (f32)(randInt(20000) - 10000);
                }
            } else if (gBallInactive < 2) {
                vec.x = gBall.pos.x - gPlayerActor.pos.x;
                vec.y = gBall.pos.y - gPlayerActor.pos.y;
                vec.z = gBall.pos.z - gPlayerActor.pos.z;
                if ((gCheatsOn & CHEAT_BIT(CHEAT_ENEMY_BALL)) == 0 &&
                    gPads[gPadPort].pressed[PAD_R] != 0 &&
                    gBallState.growth <= 0.9 &&
                    (gBallState.holder == NULL ||
                     gBallState.holder->actor.kind == NME_BUGLE ||
                     gBallState.holder->actor.kind == NME_CHUCK)) {
                    /* 0x801709B0..D0: lh / sw [23] / lh again / sh castTime /
                     * sw [24].  The table is read twice; one chained
                     * assignment reads it once and is shorter (measured). */
                    gPlayerStats[PSTAT_CAST] = gBallKindPowerUp[gBallState.kind];
                    gPlayerStats[24] = gBallKindPowerUp[gBallState.kind];
                    gPlayer.castTime = -1;
                    playerSetState(PLAYER_STATE_CAST);
                    break;
                }
            } else {
                /* An if / else-if chain on the level, the subtraction written
                 * out in every arm. [M28] */
                for (plat = gPlatList.sentinel.next; plat != &gPlatList.sentinel; plat = plat->next) {
                    if (gSavedBallLevel == LEVEL_CAVE && plat->exitKind == EXIT_TO_CAVE) {
                        VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                        break;
                    }
                    if (gSavedBallLevel == plat->exitKind + 0x24) {
                        VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                        break;
                    }
                    if (gGameState[0].level == LEVEL_CAVE) {
                        if (plat->exitKind != 0) { VSUB(&vec, &plat->act.pos, &gPlayerActor.pos); }
                    } else if (gGameState[0].level == LEVEL_WAYROOM) {
                        if (gSavedBallLevel >= LEVEL_HUB_2 && gSavedBallLevel <= LEVEL_HUB_7 && plat->exitKind == EXIT_TO_HUB) {
                            VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                            break;
                        }
                        if (((gSaveSlots[gSaveSlotIndex].levelsDone >>
                              ((gGameState[0].world - 1) * 5)) & 1) == 0) {
                            if (plat->exitKind == EXIT_TO_STAGE_1) { VSUB(&vec, &plat->act.pos, &gPlayerActor.pos); }
                        } else if (((gSaveSlots[gSaveSlotIndex].levelsDone >>
                                     ((gGameState[0].world - 1) * 5 + 1)) & 1) == 0) {
                            if (plat->exitKind == EXIT_TO_STAGE_2) { VSUB(&vec, &plat->act.pos, &gPlayerActor.pos); }
                        } else if (((gSaveSlots[gSaveSlotIndex].levelsDone >>
                                     ((gGameState[0].world - 1) * 5 + 2)) & 1) == 0) {
                            if (plat->exitKind == EXIT_TO_STAGE_3) { VSUB(&vec, &plat->act.pos, &gPlayerActor.pos); }
                        } else if (((gSaveSlots[gSaveSlotIndex].levelsDone >>
                                     ((gGameState[0].world - 1) * 5 + 3)) & 1) == 0) {
                            if (plat->exitKind == EXIT_TO_BOSS) { VSUB(&vec, &plat->act.pos, &gPlayerActor.pos); }
                        } else if (plat->exitKind == EXIT_TO_BONUS) {
                            VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                        }
                    } else if (plat->exitKind == EXIT_PORTAL_ATLANTIS && gGameState[0].level == LEVEL_HUB_2) {
                        VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                    } else if (gGameState[0].level >= LEVEL_HUB_3 && gGameState[0].level <= LEVEL_HUB_4) {
                        if (plat->exitKind == EXIT_PORTAL_PIRATES &&
                            (gGameState[0].worldDone[2] != 0 ||
                             (gGameState[0].worldDone[3] == 0 &&
                              gPlayer.stateFrames % 0x3C > 0x1D))) {
                            VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                            break;
                        }
                        if (plat->exitKind == EXIT_PORTAL_CARNIVAL &&
                            (gGameState[0].worldDone[3] != 0 ||
                             (gGameState[0].worldDone[2] == 0 &&
                              gPlayer.stateFrames % 0x3C < 0x1E))) {
                            VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                            break;
                        }
                    } else if (gGameState[0].level >= LEVEL_HUB_5 && gGameState[0].level <= LEVEL_HUB_6) {
                        if (plat->exitKind == EXIT_PORTAL_FEAR &&
                            (gGameState[0].worldDone[4] != 0 ||
                             (gGameState[0].worldDone[5] == 0 &&
                              gPlayer.stateFrames % 0x3C > 0x1D))) {
                            VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                            break;
                        }
                        if (plat->exitKind == EXIT_PORTAL_PREHIST &&
                            (gGameState[0].worldDone[5] != 0 ||
                             (gGameState[0].worldDone[4] == 0 &&
                              gPlayer.stateFrames % 0x3C < 0x1E))) {
                            VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                            break;
                        }
                    } else if (plat->exitKind == EXIT_PORTAL_SPACE && gGameState[0].level == LEVEL_HUB_7) {
                        VSUB(&vec, &plat->act.pos, &gPlayerActor.pos);
                    }
                }
            }
            w = sqrtf(vec.x * vec.x + vec.z * vec.z);
            if (gPlayerActor.anim->seg == 0x31) {
                if ((gPlayer.locateGaribs == 1 && gPads[gPadPort].down[PAD_R] != 0) ||
                    ((gPads[gPadPort].down[PAD_B] != 0 || gBallState.state == BALL_STATE_DESTROYED) &&
                     gPlayer.locateGaribs == 0)) {
                    rate = 3.0e2f / sqrtf(vec.x * vec.x + vec.y * vec.y +
                                           vec.z * vec.z);
                    /* The macro clamp, stored through the member. [M29] */
                    gPlayerActor.anim->speed = MIN(MAX(0.2, rate), 3.0);
                } else {
                    animSpeed = gPlayerActor.anim->segs[0x31].speed;
                    if (animSpeed < gPlayerActor.anim->speed) { animSpeed = gPlayerActor.anim->speed; }
                    gPlayerActor.anim->speed = animSpeed;
                }
            }
            /* 0x80170FA0 puts the div.s/atan2Table block FIRST and the constant
             * quaternion build second (0x80170FF4), so the test is `w != 0`. */
            if (w != 0.0f) {
                /* chained assignment: ROM stores unk084.y (0x80170FC0) BEFORE unk07C
                 * (0x80170FC8) and then vec2.y -- right-to-left evaluation of one chain,
                 * not `unk07C = f(); unk084.y = unk07C; vec2.y = unk07C;`. */
                vec2.y = gPlayerActor.rot.y = gPlayerActor.targetRot.y =
                    atan2Table(vec.x / w, vec.z / w);
                vec2.x = -atan2Table(vec.y, w);
                vec2.z = 0.0f;
                eulerToQuat(&quat2, &vec2.x);
            } else {
                quat.xyz.x = 1.0f;
                quat.xyz.z = quat.xyz.y = 0.0f;
                if (vec.y > 0.0f) {
                    quat.w = (-1.5707964f);
                } else {
                    quat.w = 1.5707964f;
                }
                axisAngleToQuat(&quat2, &quat);
            }
        } else {
            /* 0x8017103C: the pointer is $v1 and the halved value $v0 here, $a1
             * and $v1 in the first loop above -- one pseudo cannot be in two hard
             * registers, so these are not that loop's variables. */
            for (i = 0; i < 2; i++) {
                bubble2 = gPlayer.thought[i];
                if (bubble2 != NULL) {
                    sprScale2 = (s16)((u16)bubble2->anim.desc.scaleEnd >> 1);
                    bubble2->anim.desc.scaleEnd = sprScale2;
                    bubble2->anim.desc.scaleStart = sprScale2;
                    bubble2->scaleY = sprScale2;
                    bubble2->scaleX = sprScale2;
                }
            }
            gUpAxisAngle.w = gPlayerActor.rot.y;
            axisAngleToQuat(&quat2, &gUpAxisAngle);
        }
        quatTurnToward(&gPlayerActor.orient, &quat2, 0.15f, &gPlayerActor.orient);
        /* 0x801710C4 -- cases 6/16 and 26 are cross-jumped into this test */
        if (gPlayerActor.anim->ended == 0x33) {
            playerToIdle();
        }
        break;
    case 43:    /* 0x801710D4 */
        if ((gExitWalkTimer == 0 && gPlayerActor.anim->seg == 0x40 &&
             gBallState.unk160 > -0x10 && gPads[gPadPort].pressed[PAD_R] != 0) ||
            (gBallState.unk160 == 0 && gPads[gPadPort].down[PAD_R] != 0)) {
            ballEndGrowth();
            gPlayer.stateFrames = 0;
        }
        if (gPlayerActor.anim->loop != 0 &&
            (gPlayerActor.anim->seg == 0x40 || gPlayerActor.anim->seg == 0xE)) {
            if (gPlayer.stateFrames >= 0x3F ||
                !((gPads[gPadPort].stickMag == 0.0f ||
                   gPads[gPadPort].down[PAD_R] != 0 || gBallState.unk160 < -0x11) &&
                  (gExitWalkTimer == 0 || gPlayer.stateFrames < 0x1A))) {
                gPlayerActor.anim->loop = 0;
                if (gExitWalkTimer != 0) {
                    animPlay(&gPlayerActor, 3, 0, 1, 1.2f);
                } else {
                    if (gPlayerActor.anim->seg == 0x40) {
                        animPlay(&gPlayerActor, 0x41, 0, 0, 0.0f);
                    } else {
                        animPlay(&gPlayerActor, 0x10, 0, 0, (-0.66f));
                    }
                }
            }
        }
        if (gPlayerActor.anim->seg == 0x41 && gExitWalkTimer == 0) {
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius,
                          (f32)(gBall.col->spheres[0].targetRadius + 0.05));
        }
        if (gPlayerActor.anim->ended == 0x42 ||
            (gPlayerActor.anim->ended == 0x11 && gPlayerActor.anim->seg != 0xE)) {
            gPlayerActor.stats->state = PLAYER_STATE_BALL;
            gPlayer.stateFrames = 0;
        }
        if (nmeAnimPassed(1289.0f, &gPlayerActor) != 0) {
            sfxPlayAt(SFX_STEP_1, &gPlayerActor.pos, 0x78,
                          (s16)(randInt(0x38) + 100));
        }
        if (nmeAnimPassed(1293.0f, &gPlayerActor) != 0) {
            sfxPlayAt(SFX_STEP_2, &gPlayerActor.pos, 0x78,
                          (s16)(randInt(0x38) + 100));
        }
        if (gPlayerActor.anim->seg == 0x41 &&
            5.0f < gPads[gPadPort].stickMag) {
            gPlayerActor.stats->state = PLAYER_STATE_BALL;
            gPlayer.stateFrames = 0;
        }
        break;
    case PLAYER_STATE_CROUCH_END:   /* straight to the tail */
    case 12:   /* straight to the tail */
    case 13:   /* straight to the tail */
    case 15:   /* straight to the tail */
    default:
        break;
    }

    /* ---- shared tail: 0x80171480..0x80171924 ---- */
    if (gPlayer.unk16 == 2) {
        vec = gPlayerActor.pos;
        /* The jitter goes through the function-wide float. [M30] */
        fv = (f32)(randInt(0x1E) - 0xF);
        fv = fv / 1.0e1f;
        vec.x = vec.x + fv;
        fv = (f32)(randInt(0x1E) - 0xF);
        fv = fv / 1.0e1f;
        vec.y = vec.y + fv;
        fv = (f32)(randInt(0x1E) - 0xF);
        fv = fv / 1.0e1f;
        vec.z = vec.z + fv;
        pclSpawn(PCL_GLOW, &vec, &gVec3Zero, 0, 0);
        gPlayerActor.timer = gPlayerActor.timer - 1;
        if (gPlayerActor.timer == 0) {
            gPlayer.unk16 = 0;
        }
    }
    /* `la $t0,gBallState.lostTimer` + lw / sw 0($t0) for the read and the first write
     * (0x80171568, 0x801715F4), a folded `lui $at / sw -0xB98($at)` for the
     * second (0x8017163C): three plain member accesses. */
    if (gBallState.lostTimer == 0) {
        if (gBallState.unk18 >= 0x13 && gBall.col->contactFlags != 0 &&
            /* pool doubles: -14.25 here (0x801081AC); -7.0 (0x801081B4) and
             * -15.0 (0x801081BC) below are two distinct doubles, so the ==
             * test reloads; 0.8 (0x801081D0) at the end */
            gBall.col->contactFlags != 8 && gBall.prevVel.y < -14.25) {
            gBallState.lostTimer = 0x1E;
            gBallState.state = BALL_STATE_DESTROYED;
            sfxSlotStart(gPlayer.sfx, SFX_BALL_GONE, 0x64, &gPlayerActor.pos, 0x8C);
        }
        if (gBallState.unk18 >= 0x29) {
            gBallState.lostTimer = 0x1E;
            gBallState.state = BALL_STATE_DESTROYED;
            sfxSlotStart(gPlayer.sfx, SFX_BALL_GONE, 0x64, &gPlayerActor.pos, 0x8C);
        }
    }
    if (gPlayerActor.col->onGround == 1 && gPlayer.contactPrev == 0 &&
        playerHoldsBall() == 0 && gPlayer.otherGlove == 0) {
        if (gPlayerActor.prevVel.y < -7.0) {
            if (gPlayerActor.vel.y == -15.0) {
                animPlay(&gPlayerActor, 0x50, 0, 0, 0.0f);
                animPlay(&gPlayerActor, 0x2A, 1, 1, 0.0f);
                gPlayer.stateLock = 0x438;
            }
            vec = gPlayerActor.pos;
            vec.y = vec.y - 1.0e1f;
            if ((gPlayer.bubbleFlags & 1) == 0) {
                pclRing(&vec, 4, 0);
            }
        }
        /* The macro clamp as the argument (0x80171790..0x801717E8): three
         * tests -- t<0 (bc1tl, 0), t<128 (bc1fl, 0x80), t<0 again (bc1t, 0) --
         * then the conversion, with 0.0 materialised once in $f4. */
        sfxPlayAt(0x9A, &gPlayerActor.pos,
                      (s16)MIN(MAX(0.0f, -gPlayerActor.prevVel.y * 15.0f), 128.0f), 0x80);
    }
    if (gBall.col->onGround == 1 && gBallState.unk1C == 0 &&
        gBall.col->planes[0] != NULL && gBall.col->planes[0]->surf != SURF_WATER) {
        vec = gBall.pos;
        vec.y = vec.y - gBall.col->spheres[0].radius * 0.8;
        if (gBall.prevVel.y < (-1.0e1f)) {
            pclSpawn(PCL_SMOKE, &vec, &gVec3Zero, 0, 0);
        }
    }
}

/* playerUpdate -- the player's frame: everything around the state handler
 * playerStateUpdate, which it calls in the middle.
 *
 *   before  the turn while running and the lean decay; the fall damage tests
 *           (fallFrames counts frames of falling); the two looping sounds;
 *           mass and flag 0x10000000 by level and state; a dozen countdowns
 *           in gPlayer; the squash-and-stretch table gPlayerSquash[]; the hurt
 *           blink (deathTimer, gPlayerStats[PSTAT_HURT_FRAMES]); the long-fall
 *           test on whichever actor carries the fall (`a`: the ball while it
 *           is held, else what the player is tied to, else the player), which
 *           ends in AIR.  While deathTimer runs the function stops here.
 *   middle  playerCatapultUpdate, playerDrivePlats, playerStateUpdate,
 *           playerCompanionsUpdate; the ball while gPlayerStats[19] holds it
 *           to the player.
 *   after   stateLock (n counts down; 1000 + n until animation n ends; 2000
 *           until landing); the orientation sPlayerTargetOrient the player is turned
 *           toward: upright on the plane under it in the rolling states,
 *           carried round with the platform's spin; in water (flag 0x8000)
 *           the plane most against the current instead; otherwise landing on
 *           a slope (playerCheckSlide); the heading snapped to eight
 *           directions on level 0xE; the next state, while stateLock is 0, by
 *           sPlayerStateTable[state][] (playerCanEnterState asks,
 *           playerSetState enters); and the frame's bookkeeping: idle time,
 *           last state, ground-contact run lengths, the walking speeds by
 *           power-up.
 * Matching notes: notes/matching/player.md, playerUpdate. */
void playerUpdate(void) {
    Quat target;
    Quat turn;
    Vec3f dir;
    Plane *plane;
    s32 i;
    /* The number of headings the turn is snapped to on level 0xE: a variable,
     * as the ROM converts it at run time. [M31] */
    s32 n = 8;
    s32 j;
    s32 k;
    s32 step;
    s32 found;
    Actor *a;
    Bullet *p;
    Plane *prev;
    f32 f;
    f32 best;
    f32 d;
    s32 ang;

    playerFootprintUpdate();
    if (gPlayerActor.stats->state == PLAYER_STATE_WALK && gPlayerActor.speed > 2.5) {
        f = angleDiff(gPlayerActor.targetRot.y, gPlayerActor.rot.y) * sRunLeanScale;
        if (ABS(f) > 0.08) {
            gPlayerActor.targetRot.z = angleWrap(f);
        } else {
            gPlayerActor.targetRot.z = 0.0f;
        }
        gPlayerActor.beh->steer[2] = 1;
        actorSteerAngle(&gPlayerActor, STEER_FULL);
        gPlayerActor.beh->steer[2] = 0;
    } else if (gPlayer.restPlat->rest->countdown < 0xB) {
        gPlayerActor.rotVel[2] = gPlayerActor.rotVel[2] / 2.0f;
        gPlayerActor.targetRot.z = 0.0f;
        gPlayerActor.beh->steer[2] = 1;
        actorSteerAngle(&gPlayerActor, STEER_FULL);
        gPlayerActor.beh->steer[2] = 0;
    }
    if (((gPlayerActor.flags & ACTOR_FLAG_CAP_3D) && gPlayerActor.prevVel.y < -10.5) || gPlayerActor.prevVel.y < -14.25) {
        if (gPlayerActor.col->contactFlags != 0 && gPlayerActor.col->contactFlags != 8) {
            if (gPlayer.fallFrames > 0x10) {
                if (playerOnBouncyPlat() == 0) {
                    playerDamage(2, -1);
                }
            } else if (gPlayer.fallFrames > 8) {
                if (playerOnBouncyPlat() == 0) {
                    playerDamage(2, 1);
                }
            }
        }
    }
    if (gPlayer.fallFrames > 0x10) {
        if (gPlayerActor.shadow->groundDist == -1.0f ||
            (gPlayerActor.owner != NULL && gPlayerActor.owner->shadow->groundDist == -1.0f)) {
            playerDie(2);
        }
    }
    for (i = 0; i < 2; i++) {
        if (gPlayer.sfx[i].handle != 0) {
            sfxSlotUpdate(&gPlayer.sfx[i]);
            if (i == 0) {
                if (gPlayer.sfx[0].sound == 0xA0) {
                    if (gPlayer.deathTimer == 0) {
                        if (gPlayerActor.stats->waterState != WATER_OUT || gPlayerActor.col->onGround != 0) {
                            sfxSlotStop(&gPlayer.sfx[0]);
                        }
                    }
                } else if (gPlayer.sfx[0].level != 0) {
                    gPlayer.sfx[0].level--;
                } else {
                    sfxSlotStop(&gPlayer.sfx[0]);
                }
            } else if (gPlayerActor.stats->state != 0x21 && gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] == 0) {
                sfxSlotStop(&gPlayer.sfx[1]);
            }
        }
    }
    if (gGameState[0].level == LEVEL_SPACE_BOSS_2 || gPlayerActor.stats->state == PLAYER_STATE_EDGE_HANG || gPlayerActor.stats->state == PLAYER_STATE_LEDGE_GRAB) {
        gPlayerActor.beh->mass = 999999.0f;
        gPlayerActor.flags |= 0x10000000;
    } else {
        gPlayerActor.flags &= ~0x10000000;
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0) {
            gPlayerActor.beh->mass = 18.0f;
        } else {
            gPlayerActor.beh->mass = 10.0f;
        }
    }
    if (gPlayerActor.stats->waterState != WATER_OUT ||
        (gPlayerActor.col->planes[0] != NULL && gPlayerActor.col->planes[0]->surf == SURF_WATER)) {
        gPlayer.unk572 = 0x64;
    } else if (gPlayer.unk572 != 0) {
        gPlayer.unk572--;
    }
    if (gPlayerActor.stats->state != PLAYER_STATE_LOCATE || gPlayer.deathTimer != 0) {
        for (i = 0; i < 2; i++) {
            if (gPlayer.thought[i] != NULL) {
                sprUnlink(gPlayer.thought[i]);
                jfree((void **)&gPlayer.thought[i]);
            }
        }
    }
    if (gPlayer.unk560 != 0) {
        gPlayer.unk560--;
        if (randInt(0x23) < 0xB) {
            p = bulletFire(&gPlayerActor, 0x11, 0);
            if (p != NULL) {
                p->act.vel.y = p->act.vel.y + 2.0f;
                /* dir.y is not set here: the ROM stores 0x38 and 0x40 only
                 * (0x80171EC8, 0x80171ED0) and hands the vector on.  With a
                 * store to y the function is one word long (1842). */
                dir.x = 0.0f;
                dir.z = -4.0f;
                vec3RotateY(&dir, &dir, gPlayerActor.rot.y);
                vecXZAddTo(&p->act.pos, &dir);
            }
        }
    }
    if (gPlayerActor.col->onGround == 0 && !(gPlayerActor.flags & 0x2000) && gPlayerActor.stats->state != PLAYER_STATE_SLIDE &&
        gPlayer.otherGlove == 0) {
        if (VEC_LEN(&gPlayer.unk4A8) == 0.0f) {
            VEC_SCALE_XZ(&gPlayerActor.vel, 0.7);
        }
    }
    if (gPlayer.releaseTimer != 0) {
        if (--gPlayer.releaseTimer == 0) {
            gPlayerActor.owner = NULL;
        }
    }
    if (gPlayer.unk51C != 0) {
        gPlayer.unk51C--;
    }
    if (gPlayer.squashStep != 0) {
        if (gPlayer.unk514 == 0) {
            gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = gPlayerSquash[gPlayer.squashStep++];
        } else {
            gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = 0.12 - gPlayerSquash[gPlayer.squashStep++];
        }
        if (gPlayer.squashStep > 10) {
            gPlayer.squashStep = 0;
        }
        playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
        gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius;
        gPlayerActor.shadow->size = gPlayerActor.col->spheres[0].radius * 0.6;
    }
    if (gPlayer.deathTimer != 0) {
        if (((gPlayerActor.col->contactFlags & 1) || (gPlayerActor.col->contactFlags & 2)) && gPlayerActor.anim->seg == 5) {
            animPlay(&gPlayerActor, 0x26, 0, 0, 0.0f);
        }
        gPlayerStats[PSTAT_HURT_FRAMES] = 1;
        gPlayer.fallFrames = 0;
        if (--gPlayer.deathTimer == 0) {
            playerLoseLife();
        }
        playerCompanionsUpdate();
        if (gPlayerActor.col->planes[0] != NULL && gPlayer.deathTimer < 0x46) {
            actorTopPlane(&gPlayerActor, &plane, &i);
            gPlayerActor.flags |= ACTOR_FLAG_SPIN;
            quatFromYawAndNormal(&gPlayerActor, &target, plane);
            quatSlerp(&gPlayerActor.orient, &target, 0.1f, &gPlayerActor.orient);
        }
    }
    if (gPlayerStats[PSTAT_HURT_FRAMES] != 0) {
        gPlayerStats[PSTAT_HURT_FRAMES]--;
        if (gGameState[0].level != LEVEL_SPACE_BOSS_2) {
            if (gPlayerStats[PSTAT_HURT_FRAMES] & 2) {
                gPlayerActor.alpha = 0;
            } else {
                gPlayerActor.alpha = 0x64;
            }
        }
    }
    if (gPlayer.inputLock != 0) {
        gPlayer.inputLock--;
    }
    if (playerHoldsBall() != 0) {
        a = &gBall;
    } else if (gPlayerActor.owner != NULL) {
        a = gPlayerActor.owner;
    } else {
        a = &gPlayerActor;
    }
    if ((gPlayerActor.stats->state != PLAYER_STATE_SLIDE || gPlayerActor.shadow->groundDist == -1.0f) && gPlayerActor.stats->state != 0x21 &&
        a->col->onGround == 0 &&
        (((gPlayerActor.flags & ACTOR_FLAG_CAP_3D) && a->vel.y < -10.5) || a->vel.y < -14.25)) {
        gPlayer.fallFrames++;
        if (a == &gPlayerActor && gPlayer.fallFrames > 0xF) {
            if (gPlayer.sfx[0].handle == 0) {
                sfxSlotStart(&gPlayer.sfx[0], 0xA0, 0x64, &a->pos, 0x80);
            }
            if (gPlayer.otherGlove == 0) {
                animPlay(a, 5, 1, 0, 0.0f);
                gPlayer.airJumpUsed = 1;
                gPlayerActor.stats->state = PLAYER_STATE_AIR;
                gPlayer.gait = -1;
            }
            if (gCamera.riseFrames == 0) {
                gCamera.riseFrames = 1;
            }
        }
    } else if (gPlayer.deathTimer == 0) {
        gPlayer.fallFrames = 0;
        gCamera.riseFrames = 0;
    }
    if (gPlayer.deathTimer != 0) {
        return;
    }
    for (i = 0; i < 3; i++) {
        if (gPlayer.unk540[i] != 0) {
            if (--gPlayer.unk540[i] == 0) {
                gloverEffectEnd(i);
            }
        }
    }
    if (gPlayer.unk540[2] != 0) {
        playerGloveChangeUpdate();
    }
    if (gPlayerActor.stats->state != PLAYER_STATE_TAKE_BALL && gPlayerActor.stats->state != PLAYER_STATE_EDGE_HANG && gPlayerActor.stats->state != PLAYER_STATE_EDGE_CLIMB) {
        gPlayer.unk4BC = NULL;
    }
    playerCatapultUpdate();
    playerDrivePlats();
    playerStateUpdate();
    playerCompanionsUpdate();
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_VANISH)] != 0) {
        gBall.owner = &gPlayerActor;
        gBallState.ownerTimer = 0;
        gPlayer.letGoFrames = 0;
        if (gBallState.boomerFrames == 0 && playerHoldsBall() != 0) {
            gBall.col->spheres[0].targetRadius = 0.0f;
            ballLetGo();
            playerToIdle();
        }
        if (gBall.radius <= 0.1) {
            gBall.pos.x = -10000.0f;
            gBall.pos.y = -10000.0f;
            gBall.pos.z = -10000.0f;
        } else if (gBall.col->spheres[0].targetRadius == 0.0f) {
            gBall.pos = gPlayerActor.pos;
        }
    }
    if (gPlayer.stateLock >= 1000 && gPlayer.stateLock < 2000) {
        if (gPlayerActor.anim->seg != gPlayer.stateLock - 1000 || gPlayerActor.anim->ended != 0) {
            gPlayer.stateLock = 0;
        }
    } else if (gPlayer.stateLock > 2000) {
        gPlayer.stateLock--;
    } else if (gPlayer.stateLock == 2000) {
        if (gPlayerActor.col->onGround == 1 || (gPlayerActor.flags & 0x1000)) {
            gPlayer.stateLock = 0;
        }
    } else if (gPlayer.stateLock != 0) {
        gPlayer.stateLock--;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_CROUCH || gPlayerActor.stats->state == PLAYER_STATE_CRAWL || gPlayerActor.stats->state == 0x28 ||
        gPlayerActor.stats->state == PLAYER_STATE_SCRIPTED || gPlayerActor.stats->state == PLAYER_STATE_BALL || gPlayerActor.stats->state == PLAYER_STATE_AIM_LONG ||
        (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) || gPlayerActor.stats->state == PLAYER_STATE_LOCATE) {
        gPlayerActor.flags |= ACTOR_FLAG_SPIN;
        actorSteerAngle(&gPlayerActor, STEER_HALF);
    } else {
        gPlayerActor.flags &= ~ACTOR_FLAG_SPIN;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_CROUCH || gPlayerActor.stats->state == PLAYER_STATE_CRAWL || gPlayerActor.stats->state == PLAYER_STATE_BALL ||
        gPlayerActor.stats->state == PLAYER_STATE_AIM_LONG || (gPlayerActor.owner == NULL && gPlayerActor.stats->state == PLAYER_STATE_SCRIPTED)) {
        if (gPlayerActor.col->plats[0] != NULL && gPlayerActor.col->plats[0]->spin != NULL) {
            gPlayerActor.rot.y = angleWrap(gPlayerActor.rot.y + gPlayerActor.col->plats[0]->spin->angle.y -
                                               gPlayerActor.col->plats[0]->spin->prevAngle.y);
            gPlayerActor.targetRot.y = angleWrap(gPlayerActor.targetRot.y + gPlayerActor.col->plats[0]->spin->angle.y -
                                               gPlayerActor.col->plats[0]->spin->prevAngle.y);
        }
        if (gPlayerActor.stats->state == PLAYER_STATE_CROUCH || gPlayerActor.stats->state == PLAYER_STATE_CRAWL) {
            actorTopPlane(&gPlayerActor, &plane, &i);
            k = gPlayerActor.col->contactFrames[i];
        } else {
            actorTopPlane(&gBall, &plane, &i);
            k = gBall.col->contactFrames[i];
        }
        if (plane != NULL && plane->n.y > 0.0f) {
            dir.x = 0.0f;
            dir.y = 0.0f;
            dir.z = 1.0f;
            vec3RotateY(&dir, &dir, gPlayerActor.rot.y);
            if (k >= 2) {
                gPlayerActor.targetRot.x =
                    angleWrap(1.570796327 - acosTable(dir.x * plane->n.x + dir.z * plane->n.z));
                actorSteerAngle(&gPlayerActor, STEER_OFF);
                quatFromYawAndNormal(&gPlayerActor, &sPlayerTargetOrient, plane);
            }
        } else {
            gUpAxisAngle.w = gPlayerActor.rot.y;
            if (k >= 2) {
                axisAngleToQuat(&sPlayerTargetOrient, &gUpAxisAngle);
                gPlayerActor.targetRot.x = 0.0f;
                actorSteerAngle(&gPlayerActor, STEER_OFF);
            }
        }
        if (gPlayerActor.col->plats[0] != NULL && gPlayerActor.col->plats[0]->spin != NULL) {
            gUpAxisAngle.w = gPlayerActor.col->plats[0]->spin->angle.y - gPlayerActor.col->plats[0]->spin->prevAngle.y;
            axisAngleToQuat(&turn, &gUpAxisAngle);
            quatMul(&sPlayerTargetOrient, &turn, &sPlayerTargetOrient);
        }
        quatTurnTowardLong(&gPlayerActor.orient, &sPlayerTargetOrient, gPlayerActor.beh->turnSpeed * 1.5, &gPlayerActor.orient);
    } else {
        if (gPlayerActor.stats->state != PLAYER_STATE_PUSH && gPlayerActor.stats->state != 0x21 && gPlayerActor.stats->state != PLAYER_STATE_AIM_HIGH &&
            gPlayerActor.stats->state != 0x1F &&
            ((!(gPlayerActor.flags & 0x2000) && gPlayer.catapult == NULL) || gPlayerActor.stats->state == PLAYER_STATE_BALL)) {
            if (gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] != 0 && gPlayerActor.anim->seg == 0x3A) {
                gPlayerActor.targetRot.x = 5.5f;
            } else {
                gPlayerActor.targetRot.x = 0.0f;
            }
        }
        sPlayerTargetOrient = gPlayerActor.orient;
    }
    if ((gPlayerActor.flags & ACTOR_FLAG_CAP_3D) && (gPlayerActor.stats->state != PLAYER_STATE_LOCATE || gPlayerActor.anim->seg == 0x32)) {
        best = 200000.0f;
        actorSteerAngle(&gPlayerActor, STEER_HALF);
        prev = gPlayer.unk4E4;
        for (i = 0; i < 4; i++) {
            if (gPlayerActor.col->planes[i] != NULL) {
                d = VDOT(&gPlayer.unk4A8, &gPlayerActor.col->planes[i]->n);
                if (d <= best) {
                    gPlayer.unk4E4 = gPlayerActor.col->planes[i];
                    best = d;
                }
            }
        }
        if (prev == gPlayer.unk4E4) {
            gPlayer.unk4E8++;
        } else {
            gPlayer.unk4E8 = 0;
        }
        if (gPlayer.unk4EC == 6) {
            gPlayer.unk4E4 = NULL;
            gPlayer.unk4E8 = 0;
        }
        if (gPlayer.unk4E4 != NULL) {
            quatFromYawAndNormal(&gPlayerActor, &target, gPlayer.unk4E4);
        } else {
            gUpAxisAngle.w = gPlayerActor.rot.y;
            axisAngleToQuat(&target, &gUpAxisAngle);
        }
        quatSlerp(&gPlayerActor.orient, &target, MIN(gPlayer.unk4E8 * 0.16, 1.0), &gPlayerActor.orient);
        if (gPads[gPadPort].pressed[PAD_Z] != 0) {
            powerUpEnd(POWERUP_STICKY);
            gPads[gPadPort].sincePressed[PAD_Z] = 6;
            gPads[gPadPort].ignore[PAD_Z] = 1;
        }
    } else if (gPlayerActor.stats->state != 0x21 && gPlayer.otherGlove == 0 && gPlayerActor.stats->waterState == WATER_OUT &&
               playerHoldsBall() == 0 && playerCanEnterState(PLAYER_STATE_BALL) == 0 &&
               (gBall.owner != &gPlayerActor || gPlayer.letGoFrames != 0) && gPlayerActor.col->planes[0] != NULL) {
        if (gPlayerActor.shadow->ground != NULL && gPlayerActor.shadow->ground->n.y > 0.0f) {
            found = 0;
            plane = gPlayerActor.shadow->ground;
            for (i = 0; i < 4; i++) {
                if (gPlayerActor.col->planes[i] == plane ||
                    (gPlayerActor.col->planes[i] != NULL &&
                     VDOT(&gPlayerActor.shadow->ground->n, &gPlayerActor.col->planes[i]->n) > 0.95)) {
                    found = 1;
                    break;
                }
            }
            if (found) {
                playerCheckSlide(plane);
            }
        }
        if (gPlayerActor.stats->state == PLAYER_STATE_AIR && gPlayerActor.col->onGround == 0 && gPlayer.contactFrames >= 3) {
            for (i = 0; i < 4; i++) {
                plane = gPlayerActor.col->planes[i];
                if (plane != NULL && plane->n.y > 0.0f && VDOT(&gPlayerActor.vel, &plane->n) < 0.0f) {
                    playerCheckSlide(plane);
                }
            }
        }
    }
    if (gGameState[0].level == LEVEL_ATLANTIS_BONUS) {
        /* In thousandths: 6283.185308 is 2000 pi.  The half step is added to
         * `ang` in a statement of its own ($a0 is added to in place,
         * 0x80173078); `(ang + step / 2) / step * step` is 1838/1841.  The
         * first two statements match in either order (CHOICE). */
        ang = gPlayerActor.targetRot.y * 1000.0f;
        step = 6283.185308 / n;
        ang += step / 2;
        ang = ang / step * step;
        gPlayerActor.targetRot.y = angleWrap((f32)ang / 1000.0);
    }
    if (gPlayer.stateLock == 0) {
        for (j = 0; j < 0x2D; j++) {
            if (sPlayerStateTable[gPlayerActor.stats->state][j] != 0 && playerCanEnterState(j) != 0 && gExitWalkTimer == 0) {
                playerSetState(j);
                break;
            }
        }
    }
    if (gPlayerActor.col->onGround != 0 && gPads[gPadPort].stickMag == 0.0f &&
        gPads[gPadPort].down[PAD_B] == 0 && gPads[gPadPort].down[PAD_A] == 0 &&
        gPads[gPadPort].down[PAD_Z] == 0 && gPads[gPadPort].down[PAD_R] == 0 &&
        gPads[gPadPort].down[PAD_L] == 0 && gGameState[0].cameoActive == 0) {
        gPlayer.idleFrames++;
    } else {
        gPlayer.idleFrames = 0;
    }
    gPlayer.gaitPrev = gPlayer.gait;
    gPlayer.lastState = gPlayerActor.stats->state;
    if (gPlayer.contactPrev == gPlayerActor.col->onGround) {
        gPlayer.contactFrames++;
    } else {
        gPlayer.contactFrames = 0;
    }
    gPlayer.contactPrev = gPlayerActor.col->onGround;
    gBallState.unk1C = gBall.col->onGround;
    gPlayer.stateFrames++;
    if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
        if (gPlayerActor.col->planes[0] != NULL) {
            gPlayer.unk4EC = 0;
        } else {
            gPlayer.unk4EC++;
        }
    }
    if (gBall.owner != &gPlayerActor) {
        if (gBall.col->onGround == 0 && gBall.vel.y < -14.25 && gBall.col->planes[0] == NULL) {
            gBallState.unk18++;
        } else {
            gBallState.unk18 = 0;
        }
    }
    gPlayerActor.beh->accel = 5.0f;
    gPlayerActor.beh->moveSpeed = 7.0f;
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0) {
        gPlayerActor.beh->accel = gPlayerActor.beh->accel * 2.8;
        gPlayerActor.beh->moveSpeed = 10.5f;
    }
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_FAST)] != 0) {
        gPlayerActor.beh->moveSpeed = 10.0f;
        gPlayerActor.beh->accel = gPlayerActor.beh->accel * 2.5;
    }
    if (gPlayerStats[PSTAT_POWERUP(POWERUP_STICKY)] != 0) {
        gPlayerActor.beh->moveSpeed = gPlayerActor.beh->moveSpeed / 3.0f;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_SLIDE) {
        gPlayerActor.beh->moveSpeed = gPlayerActor.beh->moveSpeed * 3.0f;
    }
    if (gPlayer.bubbleFlags & 1) {
        gPlayerActor.beh->accel = gPlayerActor.beh->accel * 2.5;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_CRAWL) {
        if (gPlayerActor.anim->frame >= 270.0f && gPlayerActor.anim->frame <= 280.0f) {
            gPlayerActor.beh->moveSpeed = 1.0f;
        } else {
            gPlayerActor.beh->moveSpeed = gPlayerActor.beh->accel = 0.0f;
            VEC_SCALE_XZ(&gPlayerActor.vel, 0.5);
        }
    }
}

/* The catapults.  Three parts, in this order every frame:
 *  - a player (or, in state 3, the ball) that has been thrown (flag 0x2000)
 *    lands: the flag comes off when it touches something, and until then it
 *    is kept clear of the ground logic (flag 0x10);
 *  - the catapult at work, gPlayer.catapult: for unk18 frames the thing is
 *    drawn 0.2 of the way to the arm's cup each frame and held still; then
 *    the arm swings (its Spin's unk50.x) for unk1A frames, and at the end of
 *    that the thing is thrown with push unk0C and upward speed unk10; a
 *    negative unk1A counts the arm back down, after which the catapult is
 *    let go;
 *  - arming: standing on a platform with an armed arm (unk14) at rest, and
 *    within 10 of the cup (the ball: 100, squared), starts it.
 * Matching notes: notes/matching/player.md, playerCatapultUpdate. */
static void playerCatapultUpdate(void) {
    Vec3f cup;
    Plat *o;

    if (gPlayerActor.flags & 0x2000) {
        if ((gPlayerActor.col->onGround != 0 && gPlayerActor.stats->state != PLAYER_STATE_BALL) ||
            (gPlayerActor.stats->state == PLAYER_STATE_BALL && gBall.col->onGround != 0)) {
            gPlayerActor.flags &= ~0x01002000;
            if (gPlayerActor.stats->state == PLAYER_STATE_BALL) {
                gBall.flags &= ~ACTOR_FLAG_NO_SPEED_CAP;
            }
        } else {
            gPlayerActor.flags |= ACTOR_FLAG_HIT_WORLD;
            gPlayerActor.damping = gPlayerDamping;
            playerLockInput(2);
        }
    }
    if (gPlayer.catapult != NULL) {
        o = gPlayer.catapult;
        gPlayerActor.damping = gPlayerDamping;
        if (o->cat->settleTimer > 0) {
            cup = o->cat->seat;
            if (o->spin != NULL) {
                vec3RotateY(&cup, &cup, o->spin->angle.y);
            }
            VADD(&cup, &o->act.pos, &cup);
            if (gPlayerActor.stats->state == PLAYER_STATE_BALL) {
                vecXZCombine(&gBall.pos, &gBall.pos, 0.8f, &cup, 0.2f);
            } else {
                vecXZCombine(&gPlayerActor.pos, &gPlayerActor.pos, 0.8f, &cup, 0.2f);
            }
            o->cat->settleTimer--;
            if (o->cat->settleTimer == 0 && gPlayerActor.col->plats[0] == o && o->cat->launchTimer == 0) {
                if (gPlayerActor.stats->state != PLAYER_STATE_BALL) {
                    gPlayerActor.targetRot.x = 1.5707964f;
                }
                gPlayerActor.col->plats[0]->spin->turn.x = -o->cat->swing;
                o->cat->launchTimer = o->cat->launchDelay;
            }
            if (gPlayerActor.stats->state == PLAYER_STATE_BALL) {
                vecXZCopy(&gBall.vel, &gVec3Zero);
                playerEaseToPushSpot();
            } else {
                vecXZCopy(&gPlayerActor.vel, &gVec3Zero);
            }
        }
        if (o->cat->launchTimer > 0) {
            if (--o->cat->launchTimer == 0) {
                o->spin->turn.x = -o->spin->turn.x / 4.0f;
                o->cat->launchTimer = -1;
                gPlayerActor.flags = (gPlayerActor.flags | 0x2000) & ~ACTOR_FLAG_HIT_WORLD;
                if (gPlayerActor.stats->state == PLAYER_STATE_BALL) {
                    gBall.vel = gVec3Zero;
                    actorPushAlongHeading(&gPlayerActor, &gBall, o->cat->throwSpeed, 100000.0f);
                    gBall.vel.y = o->cat->throwLift;
                    gBall.flags |= ACTOR_FLAG_NO_SPEED_CAP;
                } else {
                    gPlayerActor.vel = gVec3Zero;
                    playerSetState(PLAYER_STATE_AIR);
                    actorAccelForward(&gPlayerActor, gPlayer.catapult->cat->throwSpeed, 100000.0f);
                    gPlayerActor.vel.y = o->cat->throwLift;
                    gPlayerActor.damping = gPlayerDamping;
                    gPlayerActor.flags |= ACTOR_FLAG_NO_SPEED_CAP;
                }
            }
        } else if (o->cat->launchTimer != 0) {
            if (--o->cat->launchTimer == (1 - o->cat->launchDelay) * 4) {
                gPlayer.catapult = NULL;
                o->spin->turn.x = 0.0f;
                o->spin->angle.x = 0.0f;
                o->cat->launchTimer = 0;
            }
        }
    }
    if (gPlayerActor.col->plats[0] != NULL && gPlayerActor.col->plats[0]->cat != NULL &&
        gPlayerActor.col->plats[0]->cat->on != 0 &&
        gPlayerActor.col->plats[0]->cat->settleTimer == 0 && gPlayerActor.col->plats[0]->cat->launchTimer == 0) {
        cup = gPlayerActor.col->plats[0]->cat->seat;
        if (gPlayerActor.col->plats[0]->spin != NULL) {
            vec3RotateY(&cup, &cup, gPlayerActor.col->plats[0]->spin->angle.y);
        }
        VADD(&cup, &gPlayerActor.col->plats[0]->act.pos, &cup);
        if ((gPlayerActor.stats->state == PLAYER_STATE_BALL && vec3DistSq(&gBall.col->points[0], &cup) < 100.0f) ||
            (gPlayerActor.stats->state != PLAYER_STATE_BALL && vec3Dist(&gPlayerActor.col->points[0], &cup) < 10.0f)) {
            if (gPlayerActor.stats->state == PLAYER_STATE_BALL) {
                vecXZCopy(&gBall.vel, &gVec3Zero);
                playerSnapToPushSpot();
                gBall.spin.w = 0.0f;
            } else {
                playerToIdle();
                vecXZCopy(&gPlayerActor.vel, &gVec3Zero);
            }
            debugPrint(sprintf(gDebugBuf, "catapult activated\n"));
            gPlayer.catapult = gPlayerActor.col->plats[0];
            gPlayer.catapult->cat->settleTimer = 10;
            gPlayer.catapult->cat->unk16 = 0;
            gPlayer.stateLock = gPlayer.catapult->cat->launchDelay + 0xB;
            playerLockInput(gPlayer.stateLock);
            gPlayerActor.targetRot.y = angleWrap(gPlayerActor.col->plats[0]->spin->angle.y + 3.141592654);
        }
    }
}

/* Raises gPlayer.inputLock to at least `frames`, in game modes 4 and 5 only.
 * Non-static `__inline`, as the ROM shows: the functions below it have it
 * inlined, playerCatapultUpdate above it calls it.
 * Matching notes: notes/matching/player.md, playerLockInput. */
__inline void playerLockInput(s16 frames) {
    if (gGameState[0].mode == GAME_MODE_LEVEL || gGameState[0].mode == GAME_MODE_CUTSCENE) {
        if (gPlayer.inputLock < frames) {
            gPlayer.inputLock = frames;
        }
    }
}

/* Whether the player and actor `a` are on opposite sides of an edge of plane
 * `pl`, in plan (x and z only).  Edges whose unk58 is -1 are not tested.  At
 * the first edge that separates them the player is turned to face along it,
 * gPlayerEdgePoint gets the point of the edge between its two corners in the ratio
 * of the player's distances to them, and the answer is 1.
 * Matching notes: notes/matching/player.md, playerFindEdge. */
static s32 playerFindEdge(Actor *a, Plane *pl) {
    Vec3f edge;
    Vec3f rel;
    f32 d1;
    f32 d2;
    s32 i;
    s32 j;

    for (i = 0; i < 3; i++) {
        if (pl->edgeLen[i] == -1.0f) {
            continue;
        }
        j = (i + 1) % 3;
        edge.x = -pl->v[i].z + pl->v[j].z;
        edge.z = pl->v[i].x - pl->v[j].x;
        rel.x = gPlayerActor.pos.x - pl->v[j].x;
        rel.z = gPlayerActor.pos.z - pl->v[j].z;
        d1 = rel.x * edge.x + rel.z * edge.z;
        rel.x = a->pos.x - pl->v[j].x;
        rel.z = a->pos.z - pl->v[j].z;
        d2 = rel.x * edge.x + rel.z * edge.z;
        if (d1 * d2 < 0.0f) {
            gPlayerActor.rot.y = gPlayerActor.targetRot.y = angleWrap(atan2Table(edge.x, edge.z));
            vecXZSub(&edge, &gPlayerActor.pos, &pl->v[i]);
            vecXZSub(&rel, &gPlayerActor.pos, &pl->v[j]);
            d1 = VEC_LEN_XZ(&edge);
            d2 = VEC_LEN_XZ(&rel);
            vec3Combine(&gPlayerEdgePoint, &pl->v[i], d2 / (d1 + d2), &pl->v[j], d1 / (d1 + d2));
            return 1;
        }
    }
    return 0;
}

/* Releases the player from what holds it (gPlayerActor.owner): velocity and
 * the ride cleared, AIR, input locked for 0x14 frames, and `frames` frames
 * later (releaseTimer, counted down by playerUpdate) the owner is cleared.  Unless
 * a fixed shot is running the camera is pointed back at the player.
 * Matching notes: notes/matching/player.md, playerRelease. */
void playerRelease(s16 frames) {
    gPlayerActor.vel = gVec3Zero;
    gPlayer.unk16 = 0;
    gPlayer.ridden = NULL;
    gPlayer.rideOffset = gVec3Zero;
    playerSetState(PLAYER_STATE_AIR);
    playerLockInput(0x14);
    gPlayer.releaseTimer = frames;
    if (gCamera.shotTimer == 0) {
        gCamera.follow = &gPlayerActor.pos;
        gCamera.lead = &gPlayerActor.vel;
    }
}

/* The player is hurt (`kind` says how: 2 knocked back, 3 burnt, anything else
 * plain).  Holding is cancelled, state 0x1C, the fifteen counters from
 * gPlayerStats[5] capped at 0x28; then, unless already invulnerable
 * (gPlayer.deathTimer), level 0x28 goes to the continue screen and every other
 * level gets the hurt animation and sound for `kind` and 0x50 frames of
 * invulnerability.
 * Matching notes: notes/matching/player.md, playerDie. */
void playerDie(s16 kind) {
    s32 i;

    gPlayerStats[PSTAT_HEALTH] = 0;
    powerUpEnd(POWERUP_BLADES);
    if (gPlayer.ridden != NULL) {
        nmeReleaseGlover();
    }
    if (gControlMode == CONTROL_MODE_LOOK) {
        lookViewExit();
    }
    gPlayerActor.flags = (gPlayerActor.flags & ~ACTOR_FLAG_HIT_ACTORS) | ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_WORLD;
    gPlayerActor.stats->state = PLAYER_STATE_HURT;
    for (i = 0; i < 15; i++) {
        if (gPlayerStats[5 + i] > 0x28) {
            gPlayerStats[5 + i] = 0x28;
        }
    }
    if (gPlayer.deathTimer == 0) {
        if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
            playerLoseLife();
        } else {
            playerSetState(PLAYER_STATE_HURT);
            playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, 13.0f);
            playerLockInput(0x3C);
            switch (kind) {
            case 2:
                if (gPlayerActor.col->contactFlags != 0) {
                    if (gPlayer.sfx[0].handle != 0) {
                        sfxSlotStop(&gPlayer.sfx[0]);
                    }
                    sfxPlayAt(randInt(3) + 0x111, &gPlayerActor.pos, 0x64, 0x80);
                    if (gPlayer.otherGlove == 0) {
                        animPlay(&gPlayerActor, 0x26, 0, 0, 0.5f);
                    }
                } else {
                    if (gPlayer.sfx[0].handle == 0) {
                        sfxSlotStart(&gPlayer.sfx[0], 0xA0, 0x64, &gPlayerActor.pos, 0x80);
                    }
                    animPlay(&gPlayerActor, 5, 1, 0, 0.0f);
                    gPlayerActor.stats->state = PLAYER_STATE_AIR;
                    gPlayer.airJumpUsed = 1;
                    gPlayer.gait = -1;
                    if (gCamera.riseFrames == 0) {
                        gCamera.riseFrames = 1;
                    }
                }
                break;
            case PLAYER_HIT_CRUSH:
                sfxPlayAt(randInt(3) + 0x111, &gPlayerActor.pos, 0x64, 0x80);
                animPlay(&gPlayerActor, 0x14, 0, 0, 0.0f);
                gPlayerActor.flags &= ~0x100;
                break;
            default:
                sfxPlayAt(randInt(3) + 0x111, &gPlayerActor.pos, 0x64, 0x80);
                animPlay(&gPlayerActor, 0x28, 0, 0, 0.6f);
                break;
            }
            gPlayer.deathTimer = 0x50;
            if (gBallState.lostTimer != 0) {
                gBallState.lostTimer = 0x51;
            }
            gPlayer.stateLock = 0x50;
        }
    }
}

/* The player takes `amount` points of damage (1 if 0 is passed; a negative
 * amount empties the meter) from a hit of kind `kind`.  Nothing happens while
 * paused (gControlMode == CONTROL_MODE_BALL_CAM), invulnerable (gPlayer.deathTimer) or still in the
 * last hit's pause (gPlayerStats[PSTAT_HURT_FRAMES]).  The other glove is lost in place of
 * health.  Whatever is held is let go; with nothing left it is
 * playerDie(kind); otherwise a sound, 0x3C frames of pause, state 0x1C,
 * an upward speed of 9 and a push of 13: kind 1 away from gPlayer.unk4C0
 * (taken relative to the platform unk4CC if there is one), kind 0 straight
 * back.
 * Matching notes: notes/matching/player.md, playerDamage. */
void playerDamage(s32 kind, s16 amount) {
    Vec3f away;
    s16 dmg = amount;
    f32 push = 13.0f;

    powerUpEnd(POWERUP_BLADES);
    if (gControlMode == CONTROL_MODE_BALL_CAM) {
        return;
    }
    if (gPlayer.deathTimer != 0) {
        return;
    }
    if (gPlayerStats[PSTAT_HURT_FRAMES] != 0) {
        return;
    }
    if (amount == 0) {
        dmg = 1;
    }
    if (gPlayer.otherGlove != 0) {
        playerRestoreGlove();
        playerDie(kind);
        gPlayer.deathTimer = 1;
        gBallState.lostTimer = 0;
        return;
    }
    playerScaleSize(&gPlayerActor.col->spheres[0].targetRadius, push);
    gPlayerActor.damping = gPlayerDamping;
    if (dmg >= 0) {
        if (!(gCheatsOn & CHEAT_BIT(CHEAT_INFINITE_ENERGY))) {
            gPlayerStats[PSTAT_HEALTH] -= dmg;
        }
    } else {
        gPlayerStats[PSTAT_HEALTH] = 0;
    }
    playerLockInput(0x14);
    if (playerHoldsBall() == 1) {
        playerSetState(9);
        gPlayerActor.vel = gVec3Zero;
        gPlayerActor.flags |= ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD;
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_RIDE || gPlayerActor.stats->state == 0x28) {
        playerLetGoRide();
    }
    if (gPlayerActor.stats->state == PLAYER_STATE_ON_BALL) {
        playerLetGo();
    }
    if (gPlayerStats[PSTAT_HEALTH] <= 0) {
        if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
            gPlayerStats[PSTAT_HURT_FRAMES] = 5;
        }
        playerDie(kind);
        return;
    }
    D_80284DF0 = 0x800;
    sfxPlayAt(randInt(4) + 0x105, &gPlayerActor.pos, 0x8C, 0x80);
    if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
        gPlayerStats[PSTAT_HURT_FRAMES] = 5;
        return;
    }
    gPlayerStats[PSTAT_HURT_FRAMES] = 0x3C;
    playerSetState(PLAYER_STATE_HURT);
    gPlayerActor.vel.y = 9.0f;
    switch (kind) {
    case 1:
        if (gPlayer.unk4CC == NULL) {
            vecXZSub(&away, &gPlayerActor.pos, &gPlayer.unk4C0);
        } else {
            vecXZSub(&away, &gPlayerActor.pos, &gPlayer.unk4CC->act.pos);
            vecXZAdd(&away, &away, &gPlayer.unk4C0);
        }
        vecXZNormalize(&away);
        push = -push;
        away.x *= push;
        away.z *= push;
        if (VEC_LEN_XZ(&away) != 0.0f) {
            vecXZSub(&gPlayerActor.vel, &gPlayerActor.vel, &away);
        } else {
            actorAccelForward(&gPlayerActor, push, gPlayerActor.beh->maxSpeed);
        }
        break;
    case 0:
        push = -push;
        actorAccelForward(&gPlayerActor, push, gPlayerActor.beh->maxSpeed);
        break;
    case 2:
        break;
    }
}

/* The end of a death: playerUpdate calls it when gPlayer.deathTimer runs out
 * (playerDie at once on level 0x28).  If levelIsBonus() says so the health
 * is refilled and the level left with EXIT_DONE_TO_WAYROOM; otherwise a life is
 * taken (the HUD call, then the decrement, unless gCheatsOn & CHEAT_BIT(CHEAT_INFINITE_LIVES)), at -1
 * lives gGameOverTick and gWorldFrozen are set, and the health is refilled.
 * Off level 0x28 a zero restPlat->rest->countdown is set to 0x41.
 * Matching notes: notes/matching/player.md, playerLoseLife. */
void playerLoseLife(void) {
    if (levelIsBonus() != 0) {
        gPlayerStats[PSTAT_HEALTH] = 3;
        levelExitRequest(EXIT_DONE_TO_WAYROOM, 1, 0);
        return;
    }
    if (!(gCheatsOn & CHEAT_BIT(CHEAT_INFINITE_LIVES))) {
        debrisSpawn(D_8028F714, D_8028F718, -4.0f, 12.0f, DEBRIS_LIVES, 1);
        gPlayerStats[PSTAT_LIVES]--;
        if (gPlayerStats[PSTAT_LIVES] == -1) {
            gGameOverTick = 1;
            gWorldFrozen = 1;
        }
    }
    if (gPlayerStats[PSTAT_LIVES] != -1) {
        gPlayerStats[PSTAT_HEALTH] = 3;
    }
    if (gGameState[0].level != LEVEL_SPACE_BOSS_2 && gPlayer.restPlat != NULL && gPlayer.restPlat->rest->countdown == 0) {
        gPlayer.restPlat->rest->countdown = 0x41;
    }
    if (gControlMode == CONTROL_MODE_LOOK) {
        lookViewExit();
    }
}

/* What the platform under the player drives.  If the first thing the player
 * stands on (unkD8->unk178[0]) has a path whose unk50 is -1 or -2: when it
 * also has a gear with an id list, every platform with that id
 * (platFindNext walks the list at gPlatList.sentinel) gets the gear's vector as its
 * velocity, plus its own gear's unk34; otherwise, in state 0x12, the path is
 * started (unk50 = 1) and, if it was at -1, the platform's flags get 2 and
 * lose 0x800.  Failing all that the same velocity pass is made for the
 * second thing stood on, if its path is at -1.
 * Matching notes: notes/matching/player.md, playerDrivePlats. */
static void playerDrivePlats(void) {
    Plat *q;

    if (gPlayerActor.col->plats[0] != NULL && gPlayerActor.col->plats[0]->path != NULL &&
        (gPlayerActor.col->plats[0]->path->wait == -1 || gPlayerActor.col->plats[0]->path->wait == -2)) {
        if (gPlayerActor.col->plats[0]->mvSpn != NULL && gPlayerActor.col->plats[0]->mvSpn->standId != NULL) {
            for (q = platFindNext(&gPlatList.sentinel, gPlayerActor.col->plats[0]->mvSpn->standId[0]); q != NULL;
                 q = platFindNext(q, gPlayerActor.col->plats[0]->mvSpn->standId[0])) {
                q->act.vel = gPlayerActor.col->plats[0]->mvSpn->vel;
                if (q->mvSpn != NULL) {
                    q->act.vel.x += q->mvSpn->velBias.x;
                    q->act.vel.y += q->mvSpn->velBias.y;
                    q->act.vel.z += q->mvSpn->velBias.z;
                }
            }
        } else if (gPlayerActor.stats->state == PLAYER_STATE_POUND) {
            if (gPlayerActor.col->plats[0]->path->wait == -1) {
                gPlayerActor.col->plats[0]->pathStop |= PLAT_STOP_AT_NEXT;
                gPlayerActor.col->plats[0]->pathStop &= ~PLAT_STOP_STOPPED;
            }
            gPlayerActor.col->plats[0]->path->wait = 1;
        }
    } else if (gPlayerActor.col->plats[1] != NULL && gPlayerActor.col->plats[1]->path != NULL &&
               gPlayerActor.col->plats[1]->path->wait == -1 &&
               gPlayerActor.col->plats[1]->mvSpn != NULL && gPlayerActor.col->plats[1]->mvSpn->standId != NULL) {
        for (q = platFindNext(&gPlatList.sentinel, gPlayerActor.col->plats[1]->mvSpn->standId[0]); q != NULL;
             q = platFindNext(q, gPlayerActor.col->plats[1]->mvSpn->standId[0])) {
            q->act.vel = gPlayerActor.col->plats[1]->mvSpn->vel;
            if (q->mvSpn != NULL) {
                q->act.vel.x += q->mvSpn->velBias.x;
                q->act.vel.y += q->mvSpn->velBias.y;
                q->act.vel.z += q->mvSpn->velBias.z;
            }
        }
    }
}

/* Whether the player can reach the ball from where it is: not while someone
 * else holds the ball, not while gBallState says the player is busy (unk00,
 * unk1E 1 or 5), not with flag 0x8000, and for a ball flagged 0x200000 only
 * while it is free and the player is not in position 3.  Then either the
 * two are within their radii plus 2.5 * a (after 0x32 frames of gBallState.boomerFrames), or
 * the ball is in the air, falling, more than b above the player and within
 * a of it in plan.  a and b are 0x1E and 0 in state 0x1F, 0x14 and 0x14
 * otherwise.
 * Matching notes: notes/matching/player.md, playerBallInReach. */
static s32 playerBallInReach(void) {
    s32 a;
    s32 b;

    if (gBall.owner != NULL && gBall.owner != &gPlayerActor) {
        return 0;
    }
    if (gBallState.lostTimer != 0) {
        return 0;
    }
    if (gBallState.state == BALL_STATE_HELD || gBallState.state == BALL_STATE_INSIDE) {
        return 0;
    }
    if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
        return 0;
    }
    if (gBall.flags & 0x200000) {
        if (gBall.stats->waterState != WATER_OUT) {
            return 0;
        }
        if (gPlayerActor.stats->waterState == WATER_UNDER) {
            return 0;
        }
    }
    if (gPlayerActor.stats->state == 0x1F) {
        a = 0x1E;
        b = 0;
    } else {
        a = 0x14;
        b = 0x14;
    }
    if (gBallState.boomerFrames >= 0x32) {
        if (vec3Dist(&gPlayerActor.pos, &gBall.pos) < gBall.radius + gPlayerActor.radius + a * 2.5) {
            return 1;
        }
    }
    if (gBall.col->onGround != 0) {
        return 0;
    }
    if (gBall.vel.y < 0.0f) {
        if (gBall.pos.y - gPlayerActor.pos.y > b) {
            if (vecXZDist(&gPlayerActor.pos, &gBall.pos) < a) {
                return 1;
            }
        }
    }
    return 0;
}

/* The three helpers that fly with the player, each an actor record inside
 * gPlayer and live while its model (unkC8) is set.
 * potionActor and fastActor circle the player, 20 out, bobbing 3..8 above it on
 * sineWave, turning 0.3 a frame in opposite senses; while their timer
 * D_8028F1FC[unk20] runs they shrink (the first clamped at zero, the second
 * not) and every other frame from 0x10 on they leave a particle of kind 6.
 * bladesActor hangs 22 off whatever it is tied to (unk2C: the player, or
 * something carried differently), spinning by gPlayer.bladeSpin, its
 * orientation composed from that actor's turn and tilt.
 * Matching notes: notes/matching/player.md, playerCompanionsUpdate. */
static void playerCompanionsUpdate(void) {
    Quat axis;
    Quat turn;
    Quat base;
    Vec3f off;
    Actor *t;

    if (gPlayer.potionActor.model != NULL) {
        off.x = 20.0f;
        off.y = sineWave(sBobPeriod, 0.0f, gModeFrames) * 5.0f + 3.0f;
        off.z = 0.0f;
        vec3RotateY(&off, &off, -gPlayer.potionActor.rot.y);
        VADD(&gPlayer.potionActor.pos, &gPlayerActor.pos, &off);
        gPlayer.potionActor.rot.y = angleWrap(gPlayer.potionActor.rot.y + 0.3);
        eulerToQuat(&gPlayer.potionActor.orient, &gPlayer.potionActor.rot.x);
        if (D_8028F1FC[gPlayer.potionActor.kind] < 0x19) {
            gPlayer.potionActor.scale.x = MAX(0.0, gPlayer.potionActor.scale.x - 0.008);
            gPlayer.potionActor.scale.y = MAX(0.0, gPlayer.potionActor.scale.y - 0.008);
            gPlayer.potionActor.scale.z = MAX(0.0, gPlayer.potionActor.scale.z - 0.008);
        }
        if (D_8028F1FC[gPlayer.potionActor.kind] >= 0x10 && !(gModeFrames & 1)) {
            off.x = off.z = 0.0f;
            off.y = 5.0f;
            pclSpawnShort(PCL_GLOW, &gPlayer.potionActor.pos, &off, gPlayer.potionActor.kind - 0x3E8);
        }
    }
    if (gPlayer.fastActor.model != NULL) {
        off.x = 20.0f;
        off.y = sineWave(sBobPeriod, 0.0f, gModeFrames) * 5.0f + 3.0f;
        off.z = 0.0f;
        vec3RotateY(&off, &off, -gPlayer.fastActor.rot.y);
        VADD(&gPlayer.fastActor.pos, &gPlayerActor.pos, &off);
        gPlayer.fastActor.rot.y = angleWrap(gPlayer.fastActor.rot.y - 0.3);
        eulerToQuat(&gPlayer.fastActor.orient, &gPlayer.fastActor.rot.x);
        if (D_8028F1FC[gPlayer.fastActor.kind] < 0x1E) {
            gPlayer.fastActor.scale.x = gPlayer.fastActor.scale.x - 0.01;
            gPlayer.fastActor.scale.y = gPlayer.fastActor.scale.y - 0.01;
            gPlayer.fastActor.scale.z = gPlayer.fastActor.scale.z - 0.01;
        }
        if (D_8028F1FC[gPlayer.fastActor.kind] >= 0x10 && !(gModeFrames & 1)) {
            off.x = off.z = 0.0f;
            off.y = 5.0f;
            pclSpawnShort(PCL_GLOW, &gPlayer.fastActor.pos, &off, gPlayer.fastActor.kind - 0x3E8);
        }
    }
    if (gPlayer.bladesActor.model != NULL) {
        t = gPlayer.bladesActor.owner;
        off.x = 0.0f;
        if (t == &gPlayerActor) {
            off.y = 1.0f;
            off.z = -0.13636364f;
        } else {
            off.y = -0.9f;
            off.z = -0.45f;
        }
        vec3RotateAxis(&off, &off, t->rot.x, AXIS_X);
        vec3RotateY(&off, &off, t->rot.y);
        vec3AddScaled(&gPlayer.bladesActor.pos, &t->pos, &off, -22.0f);
        gPlayer.bladesActor.rot.y = angleWrap(gPlayer.bladesActor.rot.y - gPlayer.bladeSpin);
        axis.xyz.x = 1.0f;
        axis.xyz.y = 0.0f;
        axis.xyz.z = 0.0f;
        if (t == &gPlayerActor) {
            axis.w = gPlayerActor.rot.x + 3.141592654;
        } else {
            axis.w = t->rot.x;
        }
        axisAngleToQuat(&turn, &axis);
        gUpAxisAngle.w = t->rot.y;
        axisAngleToQuat(&axis, &gUpAxisAngle);
        quatMul(&base, &axis, &turn);
        off.x = 0.0f;
        off.z = 0.0f;
        off.y = 1.0f;
        vec3RotateAxis(&off, &off, t->rot.x, AXIS_X);
        vec3RotateY(&off, &off, t->rot.y);
        axis.xyz.x = off.x;
        axis.xyz.y = off.y;
        axis.xyz.z = off.z;
        axis.w = gPlayer.bladesActor.rot.y - t->rot.y;
        axisAngleToQuat(&turn, &axis);
        quatMul(&gPlayer.bladesActor.orient, &turn, &base);
    }
}

/* *a = b scaled by gPlayerSizeScale, per frame (the 0.05); with gPlayerStats[9] set
 * it is scaled again by the player's x scale, or by gPlayerSquash[10] when that is
 * zero.  Not on level 0x28.
 * Matching notes: notes/matching/player.md, playerScaleSize. */
void playerScaleSize(f32 *a, f32 b) {
    f32 s;

    if (gGameState[0].level != LEVEL_SPACE_BOSS_2) {
        *a = b * gPlayerSizeScale / 0.05;
        if (gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0) {
            s = gPlayerActor.scale.x;
            if (s == 0.0f) {
                s = gPlayerSquash[10];
            }
            *a = *a * (s / 0.05);
        }
    }
}

/* Throws `a` with the player's velocity: a push of 5.25 scaled by the ratio
 * of the two masses (beh->mass), and twice that as upward speed.
 * Matching notes: notes/matching/player.md, playerThrowHigh. */
static void playerThrowHigh(Actor *a) {
    f32 f = 5.25f;

    a->vel = gPlayerActor.vel;
    f *= gPlayerActor.beh->mass / a->beh->mass;
    actorPushAlongHeading(&gPlayerActor, a, f, a->beh->maxSpeed);
    a->vel.y = f * 2.0f;
    actorCapSpeed(a, a->beh->maxSpeed);
}

/* Throws `a` with the player's velocity: the same mass ratio as
 * playerThrowHigh, here in double, 5.25 of it upward and 14 as the push.
 * Matching notes: notes/matching/player.md, playerThrowLong. */
static void playerThrowLong(Actor *a) {
    f32 y;
    f32 s;

    a->vel = gPlayerActor.vel;
    y = gPlayerActor.beh->mass * 5.25 / a->beh->mass;
    s = gPlayerActor.beh->mass * 14.0 / a->beh->mass;
    a->vel.y = y;
    actorPushAlongHeading(&gPlayerActor, a, s, a->beh->maxSpeed);
}

/* Makes the ball's stand-in (particle kind 0xD at the ball) and keeps it in
 * gPlayer.ballCopy: the ball's ActBeh copied whole, its flags (plus 0x80
 * when sBallCopyOneHit is set, minus 8, plus 0x40000000), the player as owner,
 * the ball's radius pair and unk70, and one of two colours by the player's
 * state.
 * Matching notes: notes/matching/player.md, playerMakeBallCopy. */
static void playerMakeBallCopy(void) {
    gPlayer.ballCopy = pclSpawn(PCL_TRAJ, &gBall.pos, &gVec3Zero, 0, 0);
    if (gPlayer.ballCopy != NULL) {
        *gPlayer.ballCopy->act.beh = *gBall.beh;
        if (sBallCopyOneHit != 0) {
            gPlayer.ballCopy->act.flags = gBall.flags | ACTOR_FLAG_ONE_HIT;
        } else {
            gPlayer.ballCopy->act.flags = gBall.flags;
        }
        gPlayer.ballCopy->act.flags &= ~ACTOR_FLAG_HIT_ACTORS;
        gPlayer.ballCopy->act.flags |= ACTOR_FLAG_TOUCHED_PLAYER;
        gPlayer.ballCopy->act.owner = &gPlayerActor;
        gPlayer.ballCopy->act.col->spheres[0].radius = gBall.col->spheres[0].radius;
        gPlayer.ballCopy->act.col->spheres[0].targetRadius = gBall.col->spheres[0].targetRadius;
        gPlayer.ballCopy->act.damping = gBall.damping;
        if (gPlayerActor.stats->state == PLAYER_STATE_AIM_HIGH) {
            gPlayer.ballCopy->spr.r = sAimHighR;
            gPlayer.ballCopy->spr.g = sAimHighG;
            gPlayer.ballCopy->spr.b = sAimHighB;
        } else {
            gPlayer.ballCopy->spr.r = sAimLongR;
            gPlayer.ballCopy->spr.g = sAimLongG;
            gPlayer.ballCopy->spr.b = sAimLongB;
        }
    }
}

/* The player has come down on plane `pl`: on a surface kind that allows it
 * (unk10 >= 1) and a slope flatter than 1 - 0.25 / unk18, either state 0x23
 * is confirmed (gPlayer.stateLock = 1) or it is entered, with unk570 and
 * unk530 recording how steep the plane is.
 * `moved` is stored and never read: the ROM's own three stores.
 * Matching notes: notes/matching/player.md, playerCheckSlide. */
static void playerCheckSlide(Plane *pl) {
    Vec3f moved;

    if (gSurfTypes[pl->surf].grip < 1.0f) {
        return;
    }
    VSUB(&moved, &gPlayerActor.pos, &gPlayerActor.prevPos);
    if (pl->n.y <= (f32)(1.0 - 0.25 / gSurfTypes[pl->surf].unk18)) {
        if (gPlayerActor.stats->state == PLAYER_STATE_SLIDE) {
            gPlayer.stateLock = 1;
        } else {
            if (pl->n.y <= gSteepSlopeY / gSurfTypes[pl->surf].unk18) {
                gPlayer.unk570 = 0;
            } else {
                gPlayer.unk570 = 1;
            }
            if (pl->n.y > gSteepSlopeY) {
                gPlayer.unk530 = 0;
            } else {
                gPlayer.unk530 = 1;
            }
            playerSetState(PLAYER_STATE_SLIDE);
        }
    }
}

/* Sets the player up as the plain glove: the two "white" textures, a fresh
 * ActBeh with the glove's constants, radius 13 at gPlayerSizeScale's scale (halved
 * on level 0x13), shadow, flags.  With `reset` set the object at gPlayer is
 * started over as well: the whole of it zeroed (0x5AC bytes; this call is
 * what gives the object its base and size, see Player) and its two embedded
 * actors made again.  On level 0x28 the player is the robot instead: the
 * behaviour gActBeh[38], radius 180, state 0x29, and four of its model's
 * parts ("bot_foot_R" ...) tied to collision records 1..4.
 * Matching notes: notes/matching/player.md, playerInit. */
void playerInit(s32 reset) {
    char name[16];

    sPlayerTargetOrient = gQuatIdentity;
    gPlayerActor.kind = ACTOR_KIND_GLOVER;
    sPlayerBlur = NULL;
    sRideBlur = NULL;
    sprintf(name, "white.bmp");
    texFind(&gGloveTex[0], crcString(name), 1);
    sprintf(name, "whitered.bmp");
    texFind(&gGloveTex[1], crcString(name), 1);
    memZero(gPlayerActor.beh, sizeof(ActBeh));
    gPlayerActor.damping = 0.6f;
    gPlayerActor.beh->unk2C = 1.0f;
    gPlayerActor.beh->spinDamping = 0.8f;
    gPlayerActor.beh->sphereRate = 10.0f;
    gPlayerDamping = 0.6f;
    gPlayerActor.beh->steer[1] = STEER_HALF;
    gPlayerActor.beh->steer[0] = 1;
    gPlayerActor.flags = 0x40091D;
    gPlayerActor.rot.z = gPlayerActor.targetRot.z = 0.0f;
    gPlayerActor.rot.x = gPlayerActor.targetRot.x = 0.0f;
    if (gGameState[0].level == LEVEL_CARNIVAL_BONUS) {
        gPlayerSizeScale = 0.025f;
    } else {
        gPlayerSizeScale = 0.05f;
    }
    gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius = gPlayerSizeScale * 13.0 / 0.05;
    gPlayerActor.shadow->size = gPlayerActor.col->spheres[0].radius * 0.65;
    gPlayerActor.shadow->groundDist = -1.0f;
    gPlayerActor.beh->turnSpeed = 0.6f;
    gPlayerActor.beh->maxSpeed = 14.0f;
    gPlayerActor.beh->moveSpeed = 7.0f;
    gPlayerActor.beh->damping = 0.8f;
    gPlayerActor.beh->minSpeed = 0.1f;
    gPlayerActor.beh->slopeLimit = 0.5f;
    gPlayerActor.liveState = 1;
    gPlayerActor.beh->mass = 10.0f;
    if (reset != 0) {
        gPlayer.thought[0] = NULL;
        gPlayer.thought[1] = NULL;
        gPlayerActor.stats->state = PLAYER_STATE_IDLE;
        gPlayerActor.stats->prevState = PLAYER_STATE_IDLE;
        memZero(&gPlayer, sizeof(Player));
        gPlayer.unk16 = 0;
        memZero(&gPlayer.unk030, sizeof(Actor));
        actorAllocParts(&gPlayer.unk030, ACTOR_PART_BEH);
        memZero(&gPlayer.probe, sizeof(Actor));
        actorAllocParts(&gPlayer.probe, ACTOR_PART_BEH | ACTOR_PART_COL);
        gPlayer.probe.col->spheres[0].targetRadius = gPlayer.probe.col->spheres[0].radius = 10.0f;
        gPlayer.probe.radius = 10.0f;
        if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
            playerSetState(PLAYER_STATE_SCRIPTED);
            *gPlayerActor.beh = gActBeh[38];
            gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius = gPlayerActor.beh->sphereRadius = 180.0f;
            gPlayerActor.beh->mass = 999999.0f;
            gPlayer.unk16 = 5;
            gPlayerDamping = 0.92f;
            gPlayerActor.damping = 0.92f;
            gPlayerActor.beh->damping = 0.92f;
            mdlFindNode(gPlayerActor.model->root, crcString("bot_foot_R"))->hit = &gPlayerActor.col->spheres[1];
            gPlayerActor.col->spheres[1].flags = HIT_IGNORE_PLAYER | HIT_IGNORE_BALL | HIT_IGNORE_WORLD | HIT_SOFT | HIT_ABSOLUTE;
            mdlFindNode(gPlayerActor.model->root, crcString("bot_foot_L"))->hit = &gPlayerActor.col->spheres[2];
            gPlayerActor.col->spheres[2].flags = HIT_IGNORE_PLAYER | HIT_IGNORE_BALL | HIT_IGNORE_WORLD | HIT_SOFT | HIT_ABSOLUTE;
            mdlFindNode(gPlayerActor.model->root, crcString("bot_sac01"))->hit = &gPlayerActor.col->spheres[3];
            gPlayerActor.col->spheres[3].flags = HIT_IGNORE_PLAYER | HIT_IGNORE_BALL | HIT_IGNORE_WORLD | HIT_SOFT | HIT_ABSOLUTE;
            mdlFindNode(gPlayerActor.model->root, crcString("bot_hed_UFO"))->hit = &gPlayerActor.col->spheres[4];
            gPlayerActor.col->spheres[4].flags = HIT_IGNORE_PLAYER | HIT_IGNORE_BALL | HIT_IGNORE_WORLD | HIT_SOFT | HIT_ABSOLUTE;
            mdlFindNode(gPlayerActor.model->root, crcString("bot_hed_light"))->flags.h.h32 |= 0x40;
            gPlayerActor.flags = ACTOR_FLAG_SPIN;
            gPlayerActor.vel.x = gPlayerActor.vel.y = gPlayerActor.vel.z = 0.0f;
            gPlayerActor.rot.x = gPlayerActor.rot.y = gPlayerActor.rot.z = 0.0f;
            gPlayerActor.orient = gQuatIdentity;
        }
    }
    gPlayerStats[PSTAT_CAST] = gPlayerStats[24] = POWERUP_NONE;
    eulerToQuat(&gPlayerActor.orient, &gPlayerActor.rot.x);
}

/* The player rides what it is tied to (gPlayerActor.owner): each frame it is
 * moved to a point on that actor's back, found by sampling the actor's
 * model animation at its clock (unkDC->unk4C + unk0C) -- the height from the
 * y of the position and scale tracks, the lean from the rotation track --
 * and takes the actor's velocity.  For the first five frames
 * (gPlayer.stateFrames) it goes half the way.
 * Matching notes: notes/matching/player.md, playerRideUpdate. */
static void playerRideUpdate(void) {
    Vec3f seat;
    Vec3f step;
    Quat trackRot;
    MdlNode *o;
    f32 time;
    f32 frac;
    f32 py;
    f32 sy;
    s32 d;
    s32 i0, i1;
    s16 lo, hi;
    s32 k;

    o = gPlayerActor.owner->model->root;
    i1 = -1;
    i0 = -1;
    time = gPlayerActor.owner->anim->frame + gPlayerActor.owner->anim->speed;
    if (o->nPos >= 2) {
        for (k = 0; k < o->nPos; k++) {
            if (time < (f32)o->pos[k].t) {
                i0 = k;
                i1 = k - 1;
                break;
            }
        }
        if (i1 != -1) {
            d = o->pos[i0].t - o->pos[i1].t;
            frac = (f32)abs(d);
            frac = (time - (f32)o->pos[i1].t) / frac;
        } else {
            i0 = o->nPos - 1;
            i1 = i0;
            frac = 1.0f;
        }
        py = o->pos[i1].v[1] + (o->pos[i0].v[1] - o->pos[i1].v[1]) * frac;
    } else {
        py = o->pos[0].v[1];
    }
    if (o->nScale >= 2) {
        i0 = -1;
        i1 = -1;
        for (k = 0; k < o->nScale; k++) {
            if (time < (f32)o->scale[k].t) {
                i0 = k;
                i1 = k - 1;
                break;
            }
        }
        if (i1 != -1) {
            d = o->scale[i0].t - o->scale[i1].t;
            frac = (f32)abs(d);
            frac = (time - (f32)o->scale[i1].t) / frac;
        } else {
            i0 = o->nScale - 1;
            i1 = i0;
            frac = 1.0f;
        }
        sy = o->scale[i1].v[1] + (o->scale[i0].v[1] - o->scale[i1].v[1]) * frac;
    } else {
        sy = o->scale[0].v[1];
    }
    if (o->nRot >= 2) {
        i0 = -1;
        i1 = -1;
        hi = o->nRot - 1;
        lo = 0;
        while (lo <= hi) {
            k = (lo + hi) >> 1;
            if ((f32)o->rot[k].t == time) {
                break;
            }
            if (time < (f32)o->rot[k].t) {
                hi = k - 1;
            } else {
                lo = k + 1;
            }
        }
        if (lo > 0) {
            lo--;
        }
        for (k = lo; k < o->nRot; k++) {
            if (time < (f32)o->rot[k].t) {
                i0 = k;
                i1 = k - 1;
                break;
            }
        }
        if (i1 != -1) {
            d = o->rot[i0].t - o->rot[i1].t;
            frac = (f32)abs(d);
            frac = (time - (f32)o->rot[i1].t) / frac;
        } else {
            i0 = o->nRot - 1;
            i1 = i0;
            frac = 1.0f;
        }
        quatSlerp((Quat *)o->rot[i1].v, (Quat *)o->rot[i0].v, frac, &trackRot);
    }
    /* `trackRot` is read unassigned when the rotation track has fewer than two
     * keys: the ROM's own (the standing ruling on uninitialised reads the ROM
     * performs). [M32] */
    if (gNmes[gPlayerActor.owner->stats->enemyIndex].ai.flags & NME_FLAG_FROG) {
        seat.y = sy * 4.0f + py * 0.05;
    } else {
        seat.y = sy * 21.0f + py * 0.05;
    }
    seat.x = 0.0f;
    seat.z = -5.0f;
    vec3RotateQuat(&seat, &seat, &trackRot);
    vec3RotateY(&seat, &seat, gPlayerActor.rot.y);
    VADD(&seat, &seat, &gPlayerActor.owner->pos);
    VSUB(&step, &seat, &gPlayerActor.pos);
    if (gPlayer.stateFrames < 5) {
        VSCALE(&step, 0.5);
    } else {
        VSCALE(&step, 1.0f);
    }
    VADD(&gPlayerActor.pos, &gPlayerActor.pos, &step);
    gPlayerActor.vel = gPlayerActor.owner->vel;
}

/* The player lets go of the enemy it holds (gPlayer.ridden, a record of
 * gNmes[] found by its unkD4->unk02): the enemy's program is restarted
 * at instruction 7 (kind 0x1D) or 1, its two counters set, its animation
 * rewound for kinds 0x10 and 0x1D; then the same release as playerLetGo,
 * the camera back on the player, an upward speed of 5 and flag 0x100.
 * Matching notes: notes/matching/player.md, playerLetGoRide. */
void playerLetGoRide(void) {
    if (gNmes[gPlayer.ridden->stats->enemyIndex].actor.kind == NME_DENNIS) {
        nmeSetStep(&gNmes[gPlayer.ridden->stats->enemyIndex], 7, 0);
    } else {
        nmeSetStep(&gNmes[gPlayer.ridden->stats->enemyIndex], 1, 0);
    }
    gNmes[gPlayer.ridden->stats->enemyIndex].ai.pause = 0;
    gNmes[gPlayer.ridden->stats->enemyIndex].ai.cooldown = 0x32;
    if (gPlayer.ridden->kind == NME_SWISH) {
        if (gPlayer.ridden->anim->seg == 0xF) {
            gPlayer.ridden->anim->speed = gPlayer.ridden->anim->segs[15].speed;
        } else {
            gPlayer.ridden->anim->qSpeed[0] = gPlayer.ridden->anim->segs[15].speed;
        }
    } else if (gPlayer.ridden->kind == NME_DENNIS) {
        animPlay(gPlayer.ridden, 5, 1, 0, 0.0f);
    }
    gPlayer.letGoFrames = 5;
    gPlayer.ridden = NULL;
    gPlayer.unk16 = 0;
    playerSetState(PLAYER_STATE_AIR);
    gPlayerActor.stats->state = 9;
    gPlayerActor.vel.y = gPlayerActor.vel.y * 0.5;
    actorAccelForward(&gPlayerActor, -10.0f, gPlayerActor.beh->maxSpeed);
    gPads[gPadPort].pressed[PAD_Z] = 0;
    gCamera.follow = &gPlayerActor.pos;
    gCamera.lead = &gPlayerActor.vel;
    gPlayerActor.vel.y = 5.0f;
    gPlayerActor.flags |= 0x100;
}

/* The player lets go: hands to state 2, state 9, half the vertical speed and
 * a push of -10, and the pad's third "pressed" flag cleared. */
static void playerLetGo(void) {
    playerSetState(PLAYER_STATE_AIR);
    gPlayerActor.stats->state = 9;
    gPlayerActor.vel.y = gPlayerActor.vel.y * 0.5;
    actorAccelForward(&gPlayerActor, -10.0f, gPlayerActor.beh->maxSpeed);
    gPads[gPadPort].pressed[PAD_Z] = 0;
}

/* The player's size, once a frame while it changes shape (gPlayer.otherGlove
 * says which glove it is, unk540[2] counts the frames).  Out of the other glove:
 * the scale is halved until it is under 0.001 and playerRestoreGlove puts the
 * plain glove back, or eased up to gNmeTypes[58].scale.  Into it: eased up to 0.05
 * for the first 0x32 frames, then halved, and under 0.001 the actor is
 * rebuilt as the other glove (model gNmeFrogModel, behaviour gActBeh[58], model
 * slot 0x3A, state 0x25).
 * Matching notes: notes/matching/player.md, playerGloveChangeUpdate. */
static void playerGloveChangeUpdate(void) {
    if (gPlayer.otherGlove != 0) {
        if (gPlayer.unk540[2] < 0x32) {
            VSCALE(&gPlayerActor.scale, 0.5);
            if (gPlayerActor.scale.x <= 0.001) {
                playerRestoreGlove();
            }
        } else {
            if (gPlayerActor.scale.x < gNmeTypes[58].scale - 0.001) {
                gPlayerActor.scale.z = gPlayerActor.scale.y = gPlayerActor.scale.x =
                    gPlayerActor.scale.x + (gNmeTypes[58].scale - gPlayerActor.scale.x) / 2.0f;
            } else {
                gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = gNmeTypes[58].scale;
            }
        }
    } else {
        if (gPlayer.unk540[2] < 0x32) {
            if (gPlayerActor.scale.x < 0.049) {
                gPlayerActor.scale.z = gPlayerActor.scale.y = gPlayerActor.scale.x =
                    gPlayerActor.scale.x + (0.05 - gPlayerActor.scale.x) / 2.0;
            } else {
                gPlayer.unk540[2] = 1;
                gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = 0.05f;
            }
        } else {
            VSCALE(&gPlayerActor.scale, 0.5);
            if (gPlayerActor.scale.x <= 0.001) {
                actorUnlink(&gPlayerActor);
                gPlayer.otherGlove = 1;
                gPlayerActor.model = gNmeFrogModel;
                screenFadeSet(0, 0xC8, 0, 0xFA, -0x1E);
                *gPlayerActor.beh = gActBeh[58];
                gPlayerActor.damping = gPlayerDamping;
                gPlayerActor.flags = gPlayerActor.beh->flags;
                gPlayerActor.col->spheres[0].radius = gPlayerActor.col->spheres[0].targetRadius = gPlayerActor.beh->sphereRadius;
                nmeUniqueModel(&gPlayerActor, 0x3A);
                animReset(&gPlayerActor);
                actorLink(&gPlayerActor);
                gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = 0.0f;
                gPlayerActor.rot.z = gPlayerActor.targetRot.z = 0.0f;
                gPlayerActor.rot.x = gPlayerActor.targetRot.x = 0.0f;
                gPlayerActor.stats->squash.f = 0.0f;
                gPlayer.stateLock = 0;
                playerSetState(0x25);
                gPlayerActor.shadow->size = 8.0f;
                gPlayer.stateLock = 0;
            }
        }
    }
}

/* Puts the player back into the plain glove: flag 0x100000 off, the actor
 * unlinked and its model slot 0x3A released, "goodglov.ndo" loaded in its
 * place, the object at gPlayer reset (playerInit), scale zeroed, state
 * 2.  Every enemy record loses flag 0x400 and goes from kind 10 back to 1,
 * and whatever gTongue pointed at is released.
 * Matching notes: notes/matching/player.md, playerRestoreGlove. */
void playerRestoreGlove(void) {
    s32 i;

    gCheatsOn &= ~CHEAT_BIT(CHEAT_FROGGY);
    actorUnlink(&gPlayerActor);
    nmeFreeModel(&gPlayerActor, NME_NMEFROG);
    objFind(&gPlayerActor.model, crcString("goodglov.ndo"), "goodglov.ndo", 1);
    gPlayer.otherGlove = 0;
    playerInit(0);
    animReset(&gPlayerActor);
    actorLink(&gPlayerActor);
    gPlayerActor.scale.x = gPlayerActor.scale.y = gPlayerActor.scale.z = 0.0f;
    playerToIdle();
    for (i = 0; i < gNmeCount; i++) {
        gNmes[i].ai.flags &= ~NME_FLAG_CAPTURED;
        if (gNmes[i].actor.liveState == 10) {
            gNmes[i].actor.liveState = 1;
        }
    }
    if (gTongue != NULL) {
        gTongue->act.timer = 1;
        gTongue = NULL;
    }
}

/* Whether the first platform under the player has unk70 set: landing on it
 * bounces (LAND and POUND_LAND go straight back to AIR, AIR's entry counts
 * bounceCount up) and a long fall onto it does no damage.
 * Matching notes: notes/matching/player.md, playerOnBouncyPlat. */
static s32 playerOnBouncyPlat(void) {
    Plat *s = gPlayerActor.col->plats[0];

    return (s != NULL) && (s->bounce != 0.0f);
}

/* The player's ground marker: a "Footprnt" particle on the plane the player
 * stands on most squarely (actorTopPlane), lowered by the player's unk30
 * over 1.1, with the player's contact object as its unk0C.  Its size n is 15
 * with gPlayerStats[9] set and 10 without.  The particle, its position and n
 * are kept in gPlayer (unk558, unk548, unk554), and a sound is played
 * with n * 100 and n * 25 as its distances.
 * Matching notes: notes/matching/player.md, playerMakeFootprint. */
static void playerMakeFootprint(void) {
    Plane *plane;
    s32 planeIdx;
    Footprint *p;
    s32 n;

    actorTopPlane(&gPlayerActor, &plane, &planeIdx);
    p = jalloc(sizeof(Footprint), 1, "Footprnt");
    p->plat = gPlayerActor.col->plats[0];
    n = gPlayerStats[PSTAT_POWERUP(POWERUP_HERCULES)] != 0 ? 15 : 10;
    if (footprintInit(p, &gPlayerActor.pos, &plane->n, n / 2 + 1, n, gTexBlastRing, 6, 0x800) != 0) {
        p->pos.y = p->pos.y - gPlayerActor.radius / 1.1;
        p->alpha = 0x96;
        p->alphaTo = 0;
        p->size = n / 10;
        p->alphaStep = (f32)p->alpha / n;
        p->r = 0xFF;
        p->g = 0xFF;
        p->b = 0xFF;
        footprintLink(p);
        gPlayer.footprint = p;
        gPlayer.footprintPos = p->pos;
        gPlayer.footprintFrames = n;
        quakeStartAt(&gPlayerActor.pos, 0xA, n * 100, n * 25, 1, 0xE);
    }
}

/* The ground marker's blast, each frame while gPlayer.footprintFrames counts down:
 * centred on the marker's kept position (carried along with the platform it
 * was made on, unk558->unk0C), with radii unk38 and unk3C times sFootprintBlastScale.
 * A ball lying within 10 of the centre's height and inside the inner radius
 * is thrown up, and every live enemy of kind 1 in the same slab (or, if it
 * is above the centre and not flagged 0x100, within 25 by its own unk30) and
 * inside the radius is handed to nmeHit.
 * Matching notes: notes/matching/player.md, playerFootprintUpdate. */
static void playerFootprintUpdate(void) {
    Vec3f centre;
    f32 r2;
    f32 r1;
    s32 i;

    if (gPlayer.footprintFrames > 0 && gPlayer.footprint != NULL) {
        if (gPlayer.footprint->plat != NULL) {
            centre.x = gPlayer.footprintPos.x + gPlayer.footprint->plat->act.pos.x;
            centre.y = gPlayer.footprintPos.y + gPlayer.footprint->plat->act.pos.y;
            centre.z = gPlayer.footprintPos.z + gPlayer.footprint->plat->act.pos.z;
        } else {
            centre = gPlayer.footprintPos;
        }
        r2 = gPlayer.footprint->sizeTo * sFootprintBlastScale;
        r1 = gPlayer.footprint->size * sFootprintBlastScale;
        gPlayer.footprintFrames--;
        if (gBall.col->onGround != 0 && gBall.col->planes[0] != NULL && gBall.col->isFloor[0] != 0) {
            if (ABS(gBall.pos.y - centre.y - gBall.shadow->groundDist) <= 10.0f) {
                if (vecXZDist(&gBall.pos, &centre) <= r1) {
                    gBall.vel.y = ((r2 - r1) / 8.0f + 1.0f) * 10.0f / 10.0f;
                }
            }
        }
        for (i = 0; i < gNmeCount; i++) {
            if (!(gNmes[i].ai.flags & NME_FLAG_NO_HIT) && gNmes[i].actor.liveState == 1) {
                if ((!(gNmes[i].actor.flags & 0x100) && gNmes[i].actor.pos.y > centre.y &&
                     ABS(gNmes[i].actor.pos.y - centre.y - gNmes[i].actor.radius) <= 25.0f) ||
                    ABS(gNmes[i].actor.pos.y - centre.y - gNmes[i].actor.shadow->groundDist) <= 10.0f) {
                    if (vecXZDist(&gNmes[i].actor.pos, &centre) <= r1) {
                        nmeHit(&gNmes[i]);
                    }
                }
            }
        }
    }
}

/* Whether the player may take the ball: nobody holds it, it is in contact
 * with something and so is the player, none of the player's (up to four)
 * contact planes lies between the two, and they are within 40 units
 * (vec3DistSq is the squared distance).
 * Matching notes: notes/matching/player.md, playerCanTakeBall. */
static s32 playerCanTakeBall(void) {
    s32 i;
    Plane *pl;

    if (gBall.owner != NULL) {
        return 0;
    }
    if (gBallState.state == BALL_STATE_DESTROYED) {
        return 0;
    }
    if (gBall.col->onGround == 0) {
        return 0;
    }
    if (gPlayerActor.col->onGround != 0) {
        for (i = 0; i < 4; i++) {
            pl = gPlayerActor.col->planes[i];
            if (pl != NULL) {
                if (PLANE_SIDE(pl, &gPlayerActor.pos) * PLANE_SIDE(pl, &gBall.pos) < 0.0f) {
                    return 0;
                }
            }
        }
        if (vec3DistSq(&gPlayerActor.pos, &gBall.pos) < 1600.0f) {
            return 1;
        }
    }
    return 0;
}

/* (Re)makes the two sprites of the thought bubble, gPlayer.thought[]: [0]
 * is "thought.bmp", centred on its own size; [1] is the widget described by
 * `widget`, offset (-14, -21).  Both white, opaque, zero-sized; [0] goes to
 * the head of the sprite list and [1] behind it.
 * Matching notes: notes/matching/player.md, playerThoughtBubble. */
static void playerThoughtBubble(void *widget) {
    s32 i;

    for (i = 0; i < 2; i++) {
        if (gPlayer.thought[i] != NULL) {
            sprUnlink(gPlayer.thought[i]);
            jfree((void **)&gPlayer.thought[i]);
        }
        gPlayer.thought[i] = jalloc(sizeof(Spr), 1, "Spr");
        if (i == 1) {
            sprAnimStart(gPlayer.thought[i], widget, 0);
            gPlayer.thought[i]->offsetX = -0xE;
            gPlayer.thought[i]->offsetY = -0x15;
        } else {
            texFind(&gPlayer.thought[i]->pic, crcString("thought.bmp"), 1);
            gPlayer.thought[i]->offsetX = -gPlayer.thought[i]->pic->width / 2;
            gPlayer.thought[i]->offsetY = -gPlayer.thought[i]->pic->height / 2;
        }
        gPlayer.thought[i]->a = 0xFF;
        gPlayer.thought[i]->flags = SPR_FLAG_LATE;
        gPlayer.thought[i]->r = 0xFF;
        gPlayer.thought[i]->g = 0xFF;
        gPlayer.thought[i]->b = 0xFF;
        gPlayer.thought[i]->scaleX = 0;
        gPlayer.thought[i]->scaleY = 0;
        gPlayer.thought[i]->anim.desc.scaleStart = 0;
        gPlayer.thought[i]->anim.desc.scaleEnd = 0;
    }
    sprLink(gPlayer.thought[0], NULL);
    sprLink(gPlayer.thought[1], gPlayer.thought[0]);
}

/* The player's footsteps, by animation frame.  Left foot at frames 27, 69
 * and 85, right at 58, 76 and 90: a splash (3) in water or on a plane of
 * kind 5, 0x139 with flag 0x8000, else the step sound 0x94 / 0x95, louder
 * with D_801E7462.  footprintStep(-4) and (4) at two more sets of frames.
 * Nothing while the player is in the air, unless D_801E7462 is set.
 * Matching notes: notes/matching/player.md, playerFootsteps. */
static void playerFootsteps(void) {
    if (gPlayerActor.col->onGround != 0 || D_801E7462 != 0) {
        if (animAtFrame(&gPlayerActor, 27.0f) || animAtFrame(&gPlayerActor, 69.0f) || animAtFrame(&gPlayerActor, 85.0f)) {
            if (gPlayerActor.stats->waterState != WATER_OUT || (gPlayerActor.col->planes[0] != NULL && gPlayerActor.col->planes[0]->surf == SURF_WATER)) {
                sfxPlayAt(SFX_STEP_WATER, &gPlayerActor.pos, 0x32, randInt(0x14) + 0x8C);
            } else if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
                sfxPlayAt(SFX_STEP_STICKY, &gPlayerActor.pos, 0x82, 0x80);
            } else if (D_801E7462 != 0) {
                sfxPlayAt(SFX_STEP_1, &gPlayerActor.pos, D_801E7462 * 3 + 0x28, randInt(0x24) + 0x6E);
            } else {
                sfxPlayAt(SFX_STEP_1, &gPlayerActor.pos, 0x82, randInt(0x38) + 0x64);
            }
        }
        if (animAtFrame(&gPlayerActor, 58.0f) || animAtFrame(&gPlayerActor, 76.0f) || animAtFrame(&gPlayerActor, 90.0f)) {
            if (gPlayerActor.stats->waterState != WATER_OUT || (gPlayerActor.col->planes[0] != NULL && gPlayerActor.col->planes[0]->surf == SURF_WATER)) {
                sfxPlayAt(SFX_STEP_WATER, &gPlayerActor.pos, 0x32, randInt(0x14) + 0x8C);
            } else if (gPlayerActor.flags & ACTOR_FLAG_CAP_3D) {
                sfxPlayAt(SFX_STEP_STICKY, &gPlayerActor.pos, 0x82, 0x80);
            } else if (D_801E7462 != 0) {
                sfxPlayAt(SFX_STEP_2, &gPlayerActor.pos, D_801E7462 * 3 + 0x28, randInt(0x24) + 0x6E);
            } else {
                sfxPlayAt(SFX_STEP_2, &gPlayerActor.pos, 0x82, randInt(0x38) + 0x64);
            }
        }
        if (animAtFrame(&gPlayerActor, 77.0f) || animAtFrame(&gPlayerActor, 15.0f) || animAtFrame(&gPlayerActor, 86.0f)) {
            footprintStep(-4);
        }
        if (animAtFrame(&gPlayerActor, 69.0f) || animAtFrame(&gPlayerActor, 44.0f) || animAtFrame(&gPlayerActor, 91.0f)) {
            footprintStep(4);
        }
    }
}

/* A particle of kind 0x16 at `a`, with its sprite sized from sTongueDotScale and
 * moved to the head of the sprite list (unlinked, then inserted with no
 * predecessor named).
 * Matching notes: notes/matching/player.md, playerTongueDot. */
static void playerTongueDot(Vec3f *a) {
    Pcl *p;

    p = pclSpawn(PCL_TRAIL, a, &gVec3Zero, 0, 0);
    if (p != NULL) {
        p->spr.g = 0;
        p->spr.b = 0;
        p->spr.flags = 0;
        p->act.timer = 1;
        p->spr.scaleX = sTongueDotScale;
        p->spr.scaleY = sTongueDotScale;
        p->spr.anim.desc.scaleStart = sTongueDotScale;
        p->spr.anim.desc.scaleEnd = sTongueDotScale;
        sprUnlink(&p->spr);
        sprLink(&p->spr, NULL);
    }
}

/* Plays the next of four sounds (0x109..0x10C) at the player. */
static void playerSoundCycle(void) {
    sfxPlayAt(sSoundCycle + 0x109, &gPlayerActor.pos, 0x64, 0x8A);
    sSoundCycle = (sSoundCycle + 1) % 4;
}

/* Hands to state 0 and, unless the player is in contact with something
 * (col->onGround), state 2. */
void playerToIdle(void) {
    playerSetState(PLAYER_STATE_IDLE);
    if (gPlayerActor.col->onGround == 0) {
        gPlayerActor.stats->state = PLAYER_STATE_AIR;
    }
}

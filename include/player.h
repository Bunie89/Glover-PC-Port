#ifndef PLAYER_H
#define PLAYER_H

/*
 * src/game/player.c (player): Glover -- the player record, its states and
 * the state machine (playerSetState, playerUpdate, playerDamage, ...)
 */

#include "types.h"
#include "actor.h"
#include "bullet.h"
#include "maths.h"
#include "sound.h"

/* ---- the two large state objects at 0x8028FBD8 and 0x8029F468 ------------ */

/* Both were established by player.c from playerStateUpdate ("this
 * function", "here" and "this file" in the two comments below are that
 * function and that file) and moved here with its evidence. Members other
 * files reach are added with the file and the instruction. Pointees only one
 * file describes are tags that file completes. */

/* The 0x5AC-byte object at 0x8028FBD8.  Base and size are the ROM's own:
 *
 *   - playerInit holds &D_80290140 in $s0, forms 0x8028FBD8 as
 *     "addiu $a0,$s0,-0x568" (0x80175BC0) and passes it to memZero with
 *     0x5AC in $a1.  memZero zeroes n bytes (matched, in
 *     src/game/jalloc.c), so the object is [0x8028FBD8, 0x80290184).  cse's
 *     use_related_value can only derive one address from another when both
 *     share a symbol, so 0x80290140 is inside the same symbol, and nothing
 *     lower is: 0x8028FBD8 is the address the whole is cleared from.
 *   - The same function forms 0x8028FC08 as "addiu $s1,$s0,-0x538"
 *     (0x80175BD0) and 0x8028FCEC as "addiu $s0,$s0,-0x454" (0x80175BF4),
 *     zeroes 0xE4 bytes at each and hands each to actorAllocParts, which
 *     allocates an actor record's sub-objects (src/game/draw.c): two
 *     embedded Scenes, at +0x30 and +0x114.
 *     playerSetState forms 0x8028FCEC as "addiu $a0,$a0,0x114" off
 *     &gPlayer itself (0x801680B8).
 *   - physicsLateUpdate forms 0x802900CC as "addiu $a1,$s0,0x4DE" off
 *     &D_8028FBEE (0x8016161C, twice more below) and 0x802900AC as
 *     "addiu $a1,$s0,0x470" off &D_8028FC3C (0x80161068).
 *   - playerUpdate reads 0x8028FBF6 as "lh -0x556($s0)" off &D_8029014C
 *     (0x80171C20), reads 0x8029014C as "lw 0x54C($a0)" off &D_8028FC00
 *     (0x801723B8) and forms 0x80290118 as "addiu $s0,$v1,0x522" off
 *     &D_8028FBF6 (0x80172474).  freeLevel2 forms 0x8029014C as
 *     "addiu $s0,$s0,0x558" off &D_8028FBF4 (0x8011CDC8).
 *
 * So the counters at 0x8028FBD8.., the pointers and vectors around
 * 0x80290094 and the two sound slots at 0x8029014C, which end exactly at
 * +0x5AC, are members of one object.  notes/history/func_8016A058/addrscan.py lists
 * every such relation in the ROM for an address range; bzscan.py lists the
 * memZero calls.
 *
 * It began with only the members playerStateUpdate touches; other functions and
 * files have named more since, each with its instruction.  Between +0x1F8
 * and +0x4A4 the ROM takes addresses at 0xE4 spacing (0x8028FDD0,
 * 0x8028FEB4, 0x8028FF98, each related to its own +0xC8 in powerUpStart or
 * powerUpEnd): three more actor records, five in all from +0x30, which
 * playerCompanionsUpdate confirms.  Other matched files still declare several of these addresses
 * as their own externs (gPlayer as an s16 in src/game/ball.c,
 * D_8028FBF4 in src/game/levplat.c, D_8029014C in two); those files touch
 * them once per block, where the two spellings assemble identically. */
struct Player {
    /* 0x000 */ s16    stateLock;
    /* 0x002 */ s16    actionDelay;
    /* 0x004 */ s16    unk04;      /* the head's decrement: la $a0 + lh/sh 0($a0),
                                    * where a plain scalar folds both */
    /* 0x006 */ u8     unk06[2];
    /* 0x008 */ s32    unk08;
    /* 0x00C */ s32    unk0C;
    /* 0x010 */ s16    lastState;
    /* 0x012 */ s16    stateFrames;
    /* 0x014 */ s8     gait;      /* la + lb 0x0($s1), 0x8016CD18 */
    /* 0x015 */ s8     gaitPrev;      /* signed: lb at 0x80165D28 (playerCanEnterState, `== 2`); its one
                                    * store copies the s8 unk14 (playerUpdate) */
    /* 0x016 */ s16    unk16;
    /* 0x018 */ s32    contactPrev;
    /* 0x01C */ s16    inputLock;      /* 80133E60 (lh at 0x801367B8), 80179810, 8011C7F0; playerLockInput:
                                    * la + lh/sh 0($a1), 0x80173D00. 8011AB30 had it as a global
                                    * of its own, D_8028FBF4 */
    /* 0x01E */ s16    deathTimer;
    /* 0x020 */ s16    idleFrames;      /* case 0 opens by putting &it in $s1
                                    * (0x8016ACBC) and works off that base */
    /* 0x022 */ u8     hopCount;      /* case 39: la + lbu/sb 0($s2) */
    /* 0x023 */ u8     letGoFrames;      /* lbu/sb 0($a1) across 0x8016A7D0..0x8016A820 */
    /* 0x024 */ s16    bounceCount;      /* 80165340 (playerSetState): la + lh / sh 0($a0) at
                                    * 0x80167CD0..0x80167D18 (`slti 4`, then `addiu 1`),
                                    * `sh $zero` at 0x80168A64 */
    /* 0x026 */ s16    unk26;
    /* 0x028 */ s16    fallFrames;      /* 80179810; lh at 0x80166210, 0x80171B18, sh at 0x8017218C */
    /* 0x02A */ u8     pad02A[2];
    /* 0x02C */ s32    airJumpUsed;
    /* 0x030 */ Actor  unk030;
    /* 0x114 */ Actor  probe;
    /* 0x1F8 */ Actor  potionActor;     /* three more actor records: playerCompanionsUpdate works on each by */
    /* 0x2DC */ Actor  fastActor;     /* its members (their unkC8, unk78, unk9C, unkBC ...) off one */
    /* 0x3C0 */ Actor  bladesActor;     /* base register each */
    /* 0x4A4 */ f32    ledgeDepth;
    /* 0x4A8 */ Vec3f   unk4A8;
    /* 0x4B4 */ s16    wallFrames;     /* 80165340 (playerCanEnterState): lhu / addiu 1 / sh 0($a1) at
                                    * 0x80167138..0x80167150, the old value sign-extended and
                                    * compared (`slti 3`); `sh $zero` at 0x801671D0 */
    /* 0x4B6 */ u8     unk4B6[2];
    /* 0x4B8 */ struct Plat *catapult; /* the catapult at work (playerCatapultUpdate) */
    /* 0x4BC */ void  *unk4BC;     /* loaded twice for args 9/10 of platCarry
                                    * (0x8016D124..30): a member is reloaded
                                    * after the outgoing-argument store, a
                                    * scalar global is not */
    /* 0x4C0 */ Vec3f  unk4C0;     /* playerDamage passes its address to the vector functions,
                                    * formed as &unk4CC - 0xC (0x80174698) */
    /* 0x4CC */ struct Plat *unk4CC; /* its actor's position is taken, `addiu $a2,$a2,0xB4` at
                                    * 0x801746B0 */
    /* 0x4D0 */ struct Plat *unk4D0; /* a platform: fearBossUpdate (levelcode.c) tests its flags word,
                                    * `lw $v0,0x14($v0)` / `andi $v0,$v0,0x4000` at 0x8012FA24, the bit that
                                    * function sets on a platform it found by id (0x8012FBCC..E0). It was
                                    * void * from player.c, which only passes it on, twice, as the
                                    * last two arguments of platCarry (`Plat *` in that function's
                                    * definition) */
    /* 0x4D4 */ struct ObjPlane *unk4D4[4]; /* Glover's four contact planes, copied one word at a time
                                    * (physicsLateUpdate, sw 0x0($a1) at 0x80161084) */
    /* 0x4E4 */ struct ObjPlane *unk4E4; /* 80133E60: lw at 0x801367E8, lwc1 0x4 off it at 0x801367FC,
                                    * passed on as a plane at 0x80138698 */
    /* 0x4E8 */ s32    unk4E8;     /* 80165340 (playerUpdate): lw / addiu 1 / sw at 0x80172C60,
                                    * `sw $zero` at 0x80172C7C; frames the plane in unk4E4 has
                                    * stayed the same */
    /* 0x4EC */ s32    unk4EC;     /* 80165340 (playerUpdate): lw at 0x80172C84 (compared with 6),
                                    * lw / addiu 1 / sw at 0x80173314 */
    /* 0x4F0 */ Actor *ridden;     /* case 40 reloads it at 0x8016FBCC, 0x8016FD50,
                                    * 0x8016FEA0, ... after each pointer store */
    /* 0x4F4 */ Vec3f   rideOffset;
    /* 0x500 */ s16    rideSphere;
    /* 0x502 */ s16    releaseTimer;     /* 80191120, 8019A990, 80165340 (playerRelease); sh at 0x8012BAE4,
                                    * 0x8017401C, 0x80194F5C */
    /* 0x504 */ s16    blendTimer;     /* head: la $s0 + lh/sh 0($s0), 0x8016A708 */
    /* 0x506 */ u8     unk506[2];
    /* 0x508 */ struct Plat *restPlat;
    /* 0x50C */ f32    bladeSpin;     /* la + lwc1 0($reg) at 0x8016DF74, 0x8016E048 */
    /* 0x510 */ s32    squashStep;     /* 80179810; lw at 0x80172024, sw at 0x80172044 */
    /* 0x514 */ s32    unk514;     /* 80165340 (playerUpdate): lw at 0x80172034, tested for zero */
    /* 0x518 */ Pcl   *ballCopy;     /* playerMakeBallCopy stores pclSpawn's result here; 801B4010
                                    * reads it as an actor, which a Pcl opens with */
    /* 0x51C */ s16    unk51C;
    /* 0x51E */ u8     unk51E[2];
    /* 0x520 */ Vec3f  unk520;     /* 80139D70 (levelUpdate) copies the player actor's unk78
                                    * into it whole; 801AE510 (ballTurnWithPlayer) reads .x and .y.
                                    * Both files had it as a global of their own, D_802900F8 */
    /* 0x52C */ s32    contactFrames;     /* 80165340 (playerUpdate): lw at 0x80172F68 (`slti 3`),
                                    * lw / addiu 1 / sw at 0x80173284, `sw $zero` at 0x801732A0 */
    /* 0x530 */ s16    unk530;
    /* 0x532 */ s16    unk532;     /* 80165340 (playerCanEnterState): lh at 0x80165A58, tested for zero.
                                    * 80139D70 has it as a global of its own, D_8029010A */
    /* 0x534 */ u8     unk534[0xC];
    /* 0x540 */ s16    unk540[3];  /* AN ARRAY OF THREE, and that is the ROM's: two loops run a
                                    * variable index over it with the bound `slti 3`
                                    * (playerUpdate: base formed at 0x80172474, index scaled
                                    * `sll 1` and added at 0x80172480/84, slti at 0x801724C0;
                                    * platRestSequence: 0x8017E808, slti at 0x8017E82C), and
                                    * gloverAddEffectTime (801A8E30, which had it as a u16 global of its own,
                                    * D_80290118) indexes it by its argument (0x801ADFD8..E8).
                                    * The third element is +0x544, which player.c had
                                    * as a scalar `unk544` (playerGloveChangeUpdate: lh at 0x80176780,
                                    * sh at 0x8017691C) and levplat.c as a global of its
                                    * own; a constant index gives the same instructions. Not
                                    * four: both loops stop at 3, and unk546 is its own member */
    /* 0x546 */ s16    otherGlove;     /* 8011AB30, 801A8E30, 8011C7F0 */
    /* 0x548 */ Vec3f  footprintPos;     /* playerMakeFootprint copies a particle's position here, three
                                    * words off &unk548 (0x80176E04..20) */
    /* 0x554 */ s16    footprintFrames;     /* playerMakeFootprint: sh at 0x80176E6C */
    /* 0x556 */ s16    castTime;
    /* 0x558 */ Footprint  *footprint;     /* playerMakeFootprint: sw at 0x80176E00; lw at 0x80176EE8,
                                    * 0x8017A030. 80179810 compares it with the nodes of the
                                    * list at 0x8029F170 as it walks them */
    /* 0x55C */ s32    bubbleFlags;
    /* 0x560 */ s32    unk560;     /* 80165340 (playerUpdate): lw / addiu -1 / sw 0($v1) at
                                    * 0x80171E54..0x80171E60 */
    /* 0x564 */ s32    locateGaribs;
    /* 0x568 */ Spr   *thought[2]; /* the two sprites of the thought bubble (playerThoughtBubble) */
    /* 0x570 */ s16    unk570;     /* 80133E60 (lh at 0x80137F4C); playerCheckSlide: sh at 0x80175870 */
    /* 0x572 */ s16    unk572;     /* 80165340 (playerUpdate): sh at 0x80171DA8; lh / sh 0($a0) at
                                    * 0x80171DBC..0x80171DCC */
    /* 0x574 */ SfxSlot sfx[2];
};                                  /* 0x5AC */

/* The player's states: gPlayerActor.stats->state, set by playerSetState,
 * run by playerStateUpdate, chained by sPlayerStateTable and
 * playerCanEnterState (notes/subsystems/player.md has the evidence for each).
 * Only the states whose bodies show what they are have a name; the others
 * stay numbers (45 in all, the table's size). "High" and "long" are the two
 * throws' paths: playerThrowHigh launches upward twice its push,
 * playerThrowLong pushes 14 for 5.25 upward. */
enum PlayerState {
    PLAYER_STATE_IDLE        = 0x00, /* stick still, on the ground, slow; idle animations past 400 frames */
    PLAYER_STATE_WALK        = 0x01, /* stick > 5 on the ground; gait and footsteps by speed */
    PLAYER_STATE_AIR         = 0x02, /* entered (playerSetState) it is the jump, A on the ground; stored directly it is the fall */
    PLAYER_STATE_BALL        = 0x03, /* the ball is the player's (ball.unk2C), the stick pushes the ball */
    PLAYER_STATE_THROW_HIGH  = 0x04, /* B let go in AIM_HIGH (its only way in): a frame later playerThrowHigh launches the ball; sound 0xA7 */
    PLAYER_STATE_AIM_LONG    = 0x05, /* A held 3 frames with the ball: the player held still, a stand-in of the ball sent along playerThrowLong's path; Z cancels */
    PLAYER_STATE_THROW_LONG  = 0x06, /* A let go in AIM_LONG (its only way in): a frame later playerThrowLong launches the ball; sound 0xAB */
    PLAYER_STATE_SKID        = 0x07, /* the stick reversed at speed, or a slippery surface; dust */
    PLAYER_STATE_CROUCH      = 0x08, /* Z held on the ground: contact size 4 */
    PLAYER_STATE_CROUCH_END  = 0x0A, /* Z let go: size 13 again */
    PLAYER_STATE_AIM_HIGH    = 0x0B, /* B held 5 frames with the ball within five radii in height: as AIM_LONG, along playerThrowHigh's path */
    PLAYER_STATE_LAND        = 0x11, /* touching ground after the air states */
    PLAYER_STATE_POUND       = 0x12, /* Z in the air: held still, then falling at -14 */
    PLAYER_STATE_POUND_LAND  = 0x13, /* its landing: dust, sound, the footprint blast */
    PLAYER_STATE_ON_BALL     = 0x14, /* L with the ball: standing on it (contact forced), the stick rolls it */
    PLAYER_STATE_CRAWL       = 0x15, /* the stick while crouched */
    PLAYER_STATE_LUNGE       = 0x16, /* Z tapped on the ground: size 6.5, a hop at frame 4, pushed forward to frame 21 */
    PLAYER_STATE_EDGE_CLIMB  = 0x17, /* back up from EDGE_HANG */
    PLAYER_STATE_EDGE_HANG   = 0x18, /* walked slowly over an edge with a drop of 30 beyond: turned round and held at the edge */
    PLAYER_STATE_LEDGE_GRAB  = 0x19, /* in the air, the probe 18 ahead finds a floor within 12: held at its edge */
    PLAYER_STATE_LEDGE_CLIMB = 0x1A, /* up from LEDGE_GRAB, 16 above the probe */
    PLAYER_STATE_LEDGE_DROP  = 0x1B, /* Z, or the stick one way, from EDGE_HANG / LEDGE_GRAB: pushed off */
    PLAYER_STATE_HURT        = 0x1C, /* playerDamage and playerDie */
    PLAYER_STATE_PUSH        = 0x1D, /* walking into a wall for more than three frames */
    PLAYER_STATE_CAST        = 0x20, /* R with a potion (gPlayerStats[PSTAT_POTION]): the potion's projectiles and lights */
    PLAYER_STATE_TAKE_BALL   = 0x22, /* B with the ball within 40 (playerCanTakeBall): moved onto it, then BALL */
    PLAYER_STATE_SLIDE       = 0x23, /* landed on a slope steeper than its surface allows (playerCheckSlide) */
    PLAYER_STATE_RIDE        = 0x24, /* on the back of gPlayerActor.unk2C (playerRideUpdate); Z lets go */
    PLAYER_STATE_SCRIPTED    = 0x29, /* stored by the code that moves Glover itself: the exit walk and
                                      * caveUpdate (game.c), the space sight (levelcode.c), the
                                      * carnival bonus turret and the SPBTWEEN cannon (levplat.c),
                                      * playerInit for LEVEL_SPACE_BOSS_2's robot; only IDLE and WALK
                                      * may follow it (sPlayerStateTable), and its body returns to
                                      * IDLE once clip 0xD or 0x17 is 60% played */
    PLAYER_STATE_LOCATE      = 0x2A  /* B held with no ball to take: the thought bubble points to the ball (or the nearest garib) */
};

/* playerDamage's and playerDie's kind. Only 3 is named: 0 (knocked back
 * along his heading), 1 (pushed away from gPlayer.unk4C0) and 2 (no
 * knock-back) are partly shown and stay numbers (notes/MAGIC.md B8). */
#define PLAYER_HIT_CRUSH 3 /* ACTOR_FLAG_CRUSHES: an actor falling onto Glover (collide.c);
                            * playerDie plays the flattened clip 0x14 */

/* Indices of gPlayerStats (s32[25]) that the code shows. */
#define PSTAT_SCORE       0  /* scoreAdd adds to it; the HUD prints it "%6d"; hiScoreInsert takes it */
#define PSTAT_GARIBS      1  /* collect.c counts a garib into it; compared with gGaribTotal; the HUD prints it "%4d/%d" */
#define PSTAT_LIVES       2  /* playerLoseLife decrements it; the HUD prints it "%2d"; collect.c adds one */
#define PSTAT_HEALTH      3  /* playerDamage subtracts from it, playerDie at 0; refilled to 3 */
#define PSTAT_LEVEL_TIME  4  /* the level clock: game.c zeroes it at the start, adds one a frame, and divides it by the frame rate into sLevelTime */
/* 5..19: a timer per power-up kind (enum PowerUpKind, collect.h): powerUpStart
 * sets or extends gPlayerStats[5 + kind], gloverAddEffectTime caps them, the
 * code tests a kind's timer for its effect. */
#define PSTAT_POWERUP(kind) (5 + (kind))
#define PSTAT_HURT_FRAMES 21 /* 0x3C after a hit: playerDamage ignores hits and playerUpdate flickers the player while it counts down */
#define PSTAT_POTION      22 /* the potion R casts: PLAYER_STATE_CAST's test copies it to [23] and [24] */
#define PSTAT_CAST        23 /* the potion being cast: PLAYER_STATE_CAST's entry and body switch on it */

void playerSetState(s32 state);
void playerUpdate(void);
void playerLockInput(s16 frames);
void playerRelease(s16 frames);
void playerDie(s16 kind);
void playerDamage(s32 kind, s16 amount);
void playerLoseLife(void);
void playerScaleSize(f32 *a, f32 b);
void playerInit(s32 reset);
void playerLetGoRide(void);
void playerRestoreGlove(void);
void playerToIdle(void);

extern f32 gPlayerSquash[];
extern f32 gPlayerSizeScale;
extern f32 gRideAnimScale;
extern f32 gSteepSlopeY;
extern s32 D_8028F1FC[];

/* Where Glover's left and right shin materials keep their palette words:
 * objReloc fills [0] for "GShinL" and [1] for "GShinR", once per
 * material kind (this pair for one, gShinPalWords below for the other), and
 * src/game/collect.c writes the skin texture's words through them when a
 * power-up recolours him.
 * AN ARRAY OF TWO AND NOT TWO POINTERS, by the ROM (powerUpStart, case 3):
 * the load of [0] at 0x8018C8EC stands BEHIND the store to
 * gPlayerActor.unk28 (0x8018C8E8, through a register). A pointer variable of
 * its own is a scalar at a fixed address, which sched1 moves above a store
 * to a structure member; an array element is not, and stays. Measured: two
 * scalars 801/807 in the best of the 24 orders of that case's four
 * statements, the array 807/807.
 * RULING NEEDED (both pairs): in form this is the contract's "declaring a
 * scalar as an array".  What the ROM shows is that each first pointer is a
 * member of an aggregate, by codegen two scalars cannot give.  What it does
 * not show is the aggregate's extent, that it is exactly the pair: that is
 * read from objReloc (left and right of one material) and from
 * gGloveTex[2], the two skin textures these words come from.
 * LARGER STRUCT? Checked 2026-12-09 (notes/BLANKET_REVISIT.md), for this
 * pair and gShinPalWords: none shown. Every instruction in the ROM that touches
 * either pair addresses it by its own symbol (%hi/%lo of the pair, [1] as
 * +4); nothing reaches it off a neighbour's base or a neighbour off its base.
 * The neighbours (gGloveTex[2] here, the Actor gPlayerActor behind gShinPalWords)
 * are aggregates already, so their codegen could not tell a larger record
 * from separate globals either. The other materials' words that
 * dlRelocate records (gGballTexWord/gGballPalWord for "gball", gCballTexWord/
 * gCballPalWord for "cball", gGblBtTexWord/gGblBtPalWord for "gbl_bt") sit at no
 * common offset from anything, so they show no per-character record. The
 * pair is the smallest aggregate the ROM requires and the largest its users
 * show. */
/* player.c's .bss begins: a rotation. */
extern Quat gLocateOrient;
extern TexWord *gShinTexWords[2];
/* Glover's two skin textures (collect.c binds into them). */
extern Texture *gGloveTex[2];
extern Vec3f gTakeBallFollow;

extern f32 gPlayerDamping;
extern s32 gSavedContactCount;

/* The 0x5AC-byte object at 0x8028FBD8, whose base and extent
 * src/game/player.c derives (playerInit zeroes exactly that); see Player
 * in include/player.h. */
extern Player gPlayer;

/* The 100 bytes behind it, [0x80290188, 0x802901EC).  gameInitNew and
 * gameInitFromSlot (matched, src/game/game.c) zero exactly that with
 * memZero(gPlayerStats, 100), and gameInitFromSlot stores 0x802901E0 as
 * "sw 0x58($s0)" off &gPlayerStats (0x8011FCE0).  Every access anywhere is a
 * word, or a byte of one narrowed by a byte store (src/game/savegame.c), so
 * twenty-five s32; an array, as that file declares it -- a struct of words
 * would assemble identically.  [18] is shown to be an element here too: its
 * load keeps its place after case 30's gPads[i].unk0E8 store in
 * playerStateUpdate (a varying in-struct store may alias an in-struct load, not a
 * scalar), landing in $v1 just ahead of the test, so case 6's tail
 * cross-jumps to 0x8016D88C.  [5..19] are fifteen counters walked as one run
 * (src/game/screen.c, src/game/bullet.c, src/game/ball.c). */
extern s32 gPlayerStats[25];
extern Vec3f gTakeBallTarget;
extern s32 gTongueCaught;
extern Vec3f gPlayerEdgePoint;
extern Bullet *gTongue;
extern Vec3f gSavedSpherePos[8];
extern Vec3f gSavedSphereOffset[8];

/* The second pair of shin palette words (see gShinTexWords above).
 * AN ARRAY OF TWO AND NOT TWO POINTERS, by the ROM, at two sites
 * (powerUpEnd 0x8018D698..0x8018D6DC, powerUpStart 0x8018C914..0x8018C958):
 * `if (p[0] != NULL) *p[0] = v; if (p[1] != NULL) *p[1] = v;` loads [0]
 * TWICE, once for the test and once for the store, and [1] once. For a
 * pointer variable of its own both loads are the same (mem (symbol_ref)) and
 * cse makes them one (measured: 605 instructions for the ROM's 607). For an
 * element, expand puts the address in a register for the test and not for
 * the pointer being stored through; cse's find_best_addr folds an address
 * back only when it is not a bare register, so at offset 0 the two loads
 * never meet, while at offset 4 the address is a sum, is folded, and they
 * do. The asymmetry between the two elements is that rule and nothing else
 * produces it. No larger struct is shown (see gShinTexWords above): in
 * particular nothing addresses gPlayerActor, the actor directly behind, from
 * this pair's base. */
extern TexWord *gShinPalWords[2];

/* An actor record: Glover, in actor.c's reading of actorTouchWarp
 * (the ROM does not name it). BASE: spBtweenUpdate (levplat.c)
 * forms 0x802902D8 as "addiu $a0,$s0,-0x34" off &0x8029030C, and 0x8029030C
 * itself as -0x54 off &0x80290360; ballCamModeExit forms 0x8029030C and
 * 0x80290330 as -0x88 and -0x64 off &0x80290394. cse's use_related_value can
 * only relate two addresses that share a symbol base, so these are one
 * object and it starts at or below 0x802902D8. That it starts AT 0x802902D8
 * is from its being passed where an actor is expected. */
extern Actor gPlayerActor;
#ifndef GLOVER_PORT
extern Blk D_80290300;
#endif

#endif /* PLAYER_H */

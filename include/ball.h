#ifndef BALL_H
#define BALL_H

/*
 * The ball (src/game/ball.c): its state record, its actor and hit marks, the
 * ball-state constants, and the functions that run the ball, Glover's push
 * and carry, and the roll every rolling actor uses.
 */

#include "types.h"
#include "actor.h"
#include "maths.h"
#include "sound.h"

/* The ball's state, gBallState (0x8029F468..0x8029F5CC). That this is one
 * object, where it starts and ends, and what is inferred about its base:
 * notes/matching/ball.md (an ODDITY is recorded there). +0x20 is an actor
 * record, likely the carried power-up's. */
struct BallState {
    /* 0x000 */ s32     lostTimer;  /* frames until playerLoseLife once the ball is gone */
    /* 0x004 */ Nme *holder;     /* the enemy holding the ball. `Nme *` in src/game/nme.c;
                                     * case 42 reads the s16 at +0x20 of what it points at */
    /* 0x008 */ Vec3f   holdOffset; /* where on the holder */
    /* 0x014 */ s16     holdSphere; /* the holder's sphere, -1 none. 80191120; lh at 0x8016120C, sh at
                                     * 0x80194EB4 */
    /* 0x016 */ s16     ownerTimer; /* gBall.owner is cleared when it runs out */
    /* 0x018 */ s16     unk18;
    /* 0x01A */ s16     boomerFrames;
    /* 0x01C */ s8      unk1C;
    /* 0x01D */ u8      unk1D;
    /* 0x01E */ s8      state;      /* 0 free, 1 held, 2 destroyed, 5 inside its holder */
    /* 0x01F */ s8      kind;       /* 0..6, the look (gBallTextures) */
    /* 0x020 */ Actor   powerUpActor;     /* see above */
    /* 0x104 */ s32     extraSphereFrames;
    /* 0x108 */ f32     extraSphereScale;     /* 801AE510: lwc1 at 0x801AFFA0 and 0x801AFFE8 (as +4 off a
                                     * register holding &extraSphereFrames), swc1 at 0x801AFFD8; ballUpdate
                                     * eases it between 0 and 1 while extraSphereFrames counts down */
    /* 0x10C */ s32     unk10C;     /* 80179810, 8019A990; lw/sw at 0x8013F924/34, sw at 0x8017E5F0 */
    /* 0x110 */ Vec3f   holderRot;  /* 80191120: the holder's rot copied here whole (0x80194EF8) */
    /* 0x11C */ s32     lookFrames; /* 801AE510: a frame count; lwc1 / cvt.s.w at 0x801AF6CC, lw /
                                     * addiu 1 / sw at 0x801AF70C..20 */
    /* 0x120 */ s32     prevKind;   /* 801AE510: lw into $a1 for ballBlendPalette at 0x801AF6F4 */
    /* 0x124 */ SfxSlot sfx[2];     /* [0] rolling, [1] hit. 8011C7F0 (it was D_8029F58C there): addiu
                                     * at 0x8011CDC4, lw at 0x8011CDF4 and 0x8012AB8C; handles tested,
                                     * slots passed to sfxSlotStop */
    /* 0x15C */ f32     growth;     /* non-zero while the ball is grown */
    /* 0x160 */ s8      unk160;     /* its load at 0x8016AAA0 does not move above the
                                     * `unk0D8->... = ` store at 0x8016AA98, as a
                                     * scalar global's would */
    /* 0x161 */ u8      hits;       /* 8011C7F0; sb at 0x8011CE84, lbu at 0x801431D8 (801425D0 has
                                     * it as a global of its own, D_8029F5C9), 0x801AECF0 */
    /* 0x162 */ u8      hitGrace;   /* 8019A990: `lbu $v0,%lo(D_8029F5CA)` at 0x8019CD0C (nmeUpdateRobes) */
    /* 0x163 */ u8      maxHits;    /* 801AE510: `lbu %lo(D_8029F5CB)` at 0x801AECF8, compared with
                                     * hits (ballHit) */
};

/* BallState.state. */
enum BallStateKind {
    BALL_STATE_FREE      = 0,
    BALL_STATE_HELD      = 1, /* by an enemy, BallState.holder (nme.c sets it) */
    BALL_STATE_DESTROYED = 2, /* ballDestroy, ballShatter: the burst ballUpdate plays */
    BALL_STATE_INSIDE    = 5  /* inside its holder: physicsLateUpdate puts it there, actorCollideAndFall
                               * confines it (actorConfineToSphere) */
};

/* BallState.kind (gBallKind): the ball's material. Each is named after the
 * texture ballInit loads into gBallTextures[kind]; powerUpStart turns the
 * ball into kind (power-up - 6) for POWERUP_BOWLING..POWERUP_CBALL, and
 * actorCollideWorld plays one bounce sound per kind. */
enum BallMaterial {
    BALL_KIND_NORMAL  = 0, /* "newball2.bmp"; powerUpEnd returns the ball to it */
    BALL_KIND_BOWLING = 1, /* "bowling.bmp"; breaks PLAT_FLAG_BOWLING_BREAKS platforms (collide.c) */
    BALL_KIND_POWER   = 2, /* "power.bmp" */
    BALL_KIND_BEARING = 3, /* "bearing.bmp" */
    BALL_KIND_BEACH   = 4, /* "beach.bmp" */
    BALL_KIND_SNOW    = 5, /* "snow2.bmp"; POWERUP_SNOW grows the ball with this look */
    BALL_KIND_CBALL   = 6, /* "cball.bmp", with a model of its own (ballSetKind): the fragile
                            * ball, broken by one hit (ballHit) */
    BALL_KIND_COUNT   = 7  /* gBallTextures[] */
};

void ballInit(void);
void ballSproutSpheres(s32 frames);
void ballHit(void);
void ballUpdate(void);
void ballDestroy(void);
void ballSetLost(s32 frames);
void actorSquash(Actor *actor, Vec3f *dir, f32 speed, f32 max);
void ballRelease(s16 ownerFrames);
void ballLetGo(void);
f32 ballBounceMoveSpeed(void);
f32 ballPushSpeed(void);
s32 ballPlayerOnTop(void);
void playerEaseToPushSpot(void);
void playerSnapToPushSpot(void);
void ballCarry(void);
void ballTurnWithPlayer(void);
s32 ballCameraWanted(void);
void actorRoll(Actor *actor, f32 dx, f32 dz);
void actorRollWithPlatform(Actor *actor);
void ballShatter(void);
void actorThrowPieces(Actor *actor, struct ActSkel *model, s32 n, f32 speed);
void ballTextureMixKind(s32 tex);
void ballBlendPalette(s32 dst, s32 src, f32 t);
void ballSetKind(s32 kind);
void ballEndGrowth(void);
void ballPlaceHitMarks(void);

extern f32 gHitMarkScaleTarget;
extern s16 gBallKindPowerUp[];

/* The ball's hold height, now and where it is heading (ball.c). */
extern f32 gBallHoldOffset;
extern f32 gBallHoldTarget;
extern TexWord *gGballTexWord;
extern struct ActSkel *gBoulderBitModel;
extern Texture *gBallTextures[];
extern TexWord *gCballTexWord;
extern struct ActSkel *gSnowBitModel;

/* The object at 0x8029F468; see BallState in include/ball.h for its layout
 * and what is and is not shown about its base and extent. */
extern BallState gBallState;

extern struct ActSkel *gBallSpareModel;
extern TexWord *gGblBtPalWord;
extern Actor gBallHitMarks[];
extern TexWord *gGblBtTexWord;
extern TexWord *gGballPalWord;
extern struct ActSkel *gFragModel;

/* An actor record: the ball, in the same reading. BASE: ballSetKind
 * (ball.c) forms
 * 0x8029F978 as "addiu $s0,$v0,-0xC8" off a register holding 0x8029FA40, so
 * the object starts at or below 0x8029F978 and 0x8029FA40 is its +0xC8. It
 * is not 0x8029F9A0, which that file once took for the base: 0x8029F9A0,
 * 0x8029F9D0 and 0x8029FA48 are one object (ballRelease only falls into
 * place with 0x8029FA48 a member of the object its 12-byte copy writes
 * into). 0x8029F978 is also what bulletFreeHoming compares a pointer against
 * and what ballShrink passes to actorThrowPieces. */
extern Actor gBall;

extern TexWord *gCballPalWord;

/* The save slots, 0x1C bytes each, as src/game/game.c has them; this
 * file reads the byte at +0x11 of the one in use. (ball.c) */
extern struct ActSkel *gBallBitModel;

#endif /* BALL_H */

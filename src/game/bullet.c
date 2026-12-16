/*
 * bullet.c -- bullets: the list gBullets, the thirty kinds gBulletKinds
 * (BULLET_*, with their sprites gBulletSprites and palette gBulletPalette),
 * firing (bulletFire: bulletNew, bulletSetup, bulletFindTarget, bulletLink),
 * the frame (bulletUpdateAll: each kind's onUpdate, the life countdown and
 * onEnd, hits and homing), hits (bulletHit) and the effects a bullet leaves
 * on an enemy or on Glover (nmeAddEffectTime, gloverAddEffectTime,
 * nmeEffectEnd).
 *
 * Records: Bullet, BulletList, BulletKind, KindSpr, Rgb (include/bullet.h).
 * Entry points: bulletListInit, bulletFire, bulletNew/bulletSetup/bulletLink
 * (other files' own bullets), bulletUpdateAll (levelUpdate), bulletFree,
 * bulletFreeHoming.
 *
 * Object 9 of main1f's fourteen (notes/MAIN1F_CARVE.md): vram
 * 0x801A8E30-0x801AE510, rcsid run 45, -O2; the run is this file's, so
 * constants are plain C literals. The matching notes that stood in this
 * file's comments are in notes/matching/bullet.md.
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
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "jalloc.h"
#include "landload.h"
#include "levelcode.h"
#include "light.h"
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
#include "screen.h"
#include "sequencer.h"
#include "shadow.h"
#include "sound.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#include "wind.h"
#include "worldobj.h"

/* A kind's onEnd takes the bullet's Actor and its onUpdate the Bullet: the
 * positions the two read differ by exactly the 8 bytes of list links
 * (notes/matching/bullet.md). */

/* The registry water.c owns; bulletWaterUpdate walks it. */

/* One colour of the palette at gBulletPalette, 8-byte stride, as
 * screen.c has it: a player's bullet is tinted by entry castKind + 1. */

/* The particle textures (src/game/particle.c), as far as this table needs
 * them: records of 0x10 bytes, whose head is a WidgetSub. */
extern Unk801F1B24 gPclTex[];
/* The particle kinds' sprite descriptions (src/game/particle.c). */
extern WidgetDesc gPclSprites[];

extern f32 sinf(f32);
extern f32 cosf(f32);

/* The kinds' per-frame and on-hit routines, defined below. */
static void bulletBoltEnd(Actor *b);
static void bulletGball25End(Actor *b);
static void bulletCannonEnd(Actor *b);
static void bulletPre1toothEnd(Actor *b);
static void bulletSoundEnd(Actor *b);
static void bulletKlospieEnd(Actor *b);
static void bulletBoulderEnd(Actor *b);
static void bulletFireballEnd(Actor *b);
static void bulletSnowballEnd(Actor *b);
static void bulletRingEnd(Actor *b);
static void bulletPuffEnd(Actor *b);
static void bulletSpiderbombEnd(Actor *b);
static void bulletStingEnd(Actor *b);
static s32 bulletMissileUpdate(Bullet *o);
static s32 bulletBoltUpdate(void);
static s32 bulletBoulderUpdate(Bullet *o);
static s32 bulletFireballUpdate(Bullet *o);
static s32 bulletGball25Update(Bullet *self);
static s32 bulletGball22Update(Bullet *self);
static s32 bulletSnowballUpdate(Bullet *o);
static s32 bulletSpiderbombUpdate(Bullet *b);
static s32 bulletBombUpdate(Bullet *b);
static s32 bulletWaterUpdate(Bullet *o);
static s32 bulletBubble1Update(Bullet *b);
static s32 bulletBubble2Update(Bullet *b);
static s32 bulletStingUpdate(Bullet *b);

/* THIS OBJECT'S UNINITIALISED GLOBAL: its .bss, the bullet list at
 * [0x8029F210, 0x8029F398) (notes/DATA_HIGH_EXTENTS.md; include/bullet.h
 * declares it). */
BulletList gBullets;

/* This object's .data, defined in the ROM's order (the order is the layout).
 * The bullets' sprite descriptions, which the kinds' KindSpr point at; each
 * names a particle texture. nme.c and levelcode.c reach [4] and [10] through
 * offsets in linker_scripts/hardcoded_syms.txt. */
WidgetDesc gBulletSprites[11] = {
    { (WidgetSub *)&gPclTex[7], 0, SPR_ANIM_RANDOM_LOOP, 255, 255, 56, 16, 0, 0 },
    { (WidgetSub *)&gPclTex[8], 0, SPR_ANIM_PINGPONG, 255, 160, 192, 192, 1, 0 },
    { (WidgetSub *)&gPclTex[11], 0, SPR_ANIM_PINGPONG, 255, 200, 160, 160, 1, 0 },
    { (WidgetSub *)&gPclTex[1], 16, SPR_ANIM_ONCE, 200, 32, 128, 128, 1, 0 },
    { (WidgetSub *)&gPclTex[16], 0, SPR_ANIM_RANDOM_LOOP, 255, 255, 48, 48, 0, 0 },
    { (WidgetSub *)&gPclTex[17], 0, SPR_ANIM_STILL, 160, 160, 16, 48, 1, 0 },
    { (WidgetSub *)&gPclTex[1], 64, SPR_ANIM_ONCE, 190, 100, 128, 128, 1, 0 },
    { (WidgetSub *)&gPclTex[20], 0, SPR_ANIM_STILL, 140, 20, 25, 120, 1, 0 },
    { (WidgetSub *)&gPclTex[21], 32, SPR_ANIM_ONCE, 200, 30, 40, 80, 1, 0 },
    { (WidgetSub *)&gPclTex[25], 0, SPR_ANIM_OFF, 255, 255, 64, 64, 0, 0 },
    { (WidgetSub *)&gPclTex[32], 0, SPR_ANIM_LOOP, 160, 160, 32, 32, 1, 0 },
};
/* The thirty bullet kinds (BulletKind). Four members are reached elsewhere in
 * this file and in nmetype.c through offsets in hardcoded_syms.txt;
 * bulletBoltUpdate takes no argument and is cast to the slot's type. */
BulletKind gBulletKinds[30] = {
    /*  0 */ { "", NULL, 2, { 0 }, { { &gBulletSprites[1], 255, 128, 0, 0 }, { &gBulletSprites[2], 255, 255, 255, 0 } },
             { { 0.0f, 0.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 11.0f, 8.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             1.0f, 0.04f, 10, 24, 1, 0, 0.01f, 0.0f, 5000, 0, 1, { 0 }, 0x0, 15.0f, 1.0f, 7.0f, 0x11,
             NULL, NULL },
    /*  1 */ { "", NULL, 2, { 0 }, { { &gBulletSprites[1], 0, 160, 255, 0 }, { &gBulletSprites[2], 255, 255, 255, 0 } },
             { { -1.0f, 8.0f, 1.0f }, { 1.0f, 8.0f, 1.0f }, { -1.0f, 8.0f, -1.0f }, { 1.0f, 8.0f, -1.0f } },
             { { 10.0f, 7.0f, 5.0f }, { -10.0f, 7.0f, 5.0f }, { 10.0f, 7.0f, -5.0f }, { -10.0f, 7.0f, -5.0f } },
             0.5f, 0.02f, 12, 24, 4, 0, 0.01f, 0.0f, 5000, 40, 2, { 0 }, 0x0, 10.0f, 1.0f, 7.0f, 0x12,
             NULL, NULL },
    /*  2 */ { "", NULL, 2, { 0 }, { { &gBulletSprites[1], 255, 0, 200, 0 }, { &gBulletSprites[2], 255, 255, 255, 0 } },
             { { 0.0f, 0.0f, 12.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 7.0f, 7.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.4f, 0.02f, 10, 24, 1, 0, 0.01f, 10.0f, 100, 0, 4, { 0 }, 0x98, 15.0f, 1.0f, 7.0f, 0x11,
             bulletPuffEnd, NULL },
    /*  3 */ { "", NULL, 1, { 0 }, { { &gBulletSprites[0], 255, 255, 255, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { -7.0f, -4.0f, 0.0f }, { 7.0f, -4.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 2, 0, 0.0f, 0.0f, 6, 0, 0, { 0 }, 0x20000, 30.0f, 1.0f, 7.0f, 0xD,
             NULL, NULL },
    /*  4 */ { "", NULL, 2, { 0 }, { { &gBulletSprites[7], 255, 200, 0, 0 }, { &gBulletSprites[8], 255, 255, 255, 0 } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 3.0f, 0.0f, 16, 0, 16, { 0 }, 0x60000, 50.0f, 1.0f, 5.0f, 0x1,
             NULL, NULL },
    /*  5 */ { "", NULL, 1, { 0 }, { { &gBulletSprites[3], 255, 255, 255, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 1.0f, 0.0f, 0, 0, 0, { 0 }, 0x60000, 15.0f, 1.0f, 5.0f, 0x1,
             NULL, NULL },
    /*  6 */ { "", NULL, 2, { 0 }, { { &gBulletSprites[7], 255, 180, 0, 0 }, { &gBulletSprites[8], 255, 255, 255, 0 } },
             { { 0.0f, -3.0f, 9.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 2.0f, -8.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 3.0f, 0.0f, 16, 0, 16, { 0 }, 0x60000, 15.0f, 1.0f, 5.0f, 0x5,
             NULL, NULL },
    /*  7 */ { "", NULL, 2, { 0 }, { { &gBulletSprites[1], 50, 255, 50, 0 }, { &gBulletSprites[2], 255, 255, 255, 0 } },
             { { 0.0f, 0.0f, 8.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, -14.0f, 28.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.2f, 0.02f, 10, 24, 1, 0, 0.01f, 10.0f, 70, 0, 2, { 0 }, 0x20000, 5.0f, 1.0f, 7.0f, 0x11,
             NULL, NULL },
    /*  8 */ { "", NULL, 1, { 0 }, { { &gBulletSprites[0], 255, 255, 255, 0 }, { &gBulletSprites[2], 255, 255, 255, 0 } },
             { { 0.0f, -16.0f, 12.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 22.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 11, 24, 1, 0, 3.0f, 0.0f, 30, 0, 0, { 0 }, 0x60090, 10.0f, 1.0f, 5.0f, 0x1,
             bulletPuffEnd, NULL },
    /*  9 */ { "", NULL, 1, { 0 }, { { &gBulletSprites[4], 255, 255, 255, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 10.0f, 8.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { -7.0f, -14.0f, -12.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 17, 1, 0, 3.0f, 0.0f, 60, 0, 0, { 0 }, 0x20191, 30.0f, 0.95f, 5.0f, 0x2,
             bulletSoundEnd, NULL },
    /* 10 */ { "sting.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, -12.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, -8.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 3.0f, 0.0f, 60, 0, 0, { 0 }, 0x60010, 30.0f, 1.0f, 1.0f, 0x1,
             bulletStingEnd, bulletStingUpdate },
    /* 11 */ { "bubble2.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.5f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, -5.0f, 20.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.4f, 0.04f, 24, 24, 1, 0, 5.0f, 10.0f, 250, 0, 2, { 0 }, 0x118, 1.5f, 0.9f, 27.0f, 0x21,
             NULL, bulletBubble2Update },
    /* 12 */ { "bubble1.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.5f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, -5.0f, 20.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.2f, 0.04f, 24, 24, 1, 0, 3.0f, 0.0f, 1000, 0, 0, { 0 }, 0x110, 2.5f, 1.0f, 13.0f, 0x21,
             NULL, bulletBubble1Update },
    /* 13 */ { "", NULL, 1, { 0 }, { { &gBulletSprites[5], 255, 255, 255, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, -1.0f, 12.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 20.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.1f, 0.1f, 24, 24, 1, 0, 4.0f, 6.0f, 1000, 0, 2, { 0 }, 0x80000C1, 30.0f, 0.95f, 5.0f, 0x6,
             bulletRingEnd, bulletWaterUpdate },
    /* 14 */ { "cancerclaw.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 10.0f }, { 0.0f, 0.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 2.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 1, 24, 2, 0, 4.0f, 0.0f, 1000, 0, 0, { 0 }, 0x60090, 30.0f, 1.0f, 10.0f, 0x45,
             bulletPuffEnd, NULL },
    /* 15 */ { "bomb.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 8.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 3.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 20.0f, 0.0f, 200, 0, 0, { 0 }, 0x19, 30.0f, 0.98f, 10.0f, 0x42,
             NULL, bulletBombUpdate },
    /* 16 */ { "klospie.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 8.0f, 14.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 17, 1, 0, 2.0f, 0.0f, 200, 0, 0, { 0 }, 0x20099, 30.0f, 0.96f, 20.0f, 0x42,
             bulletKlospieEnd, NULL },
    /* 17 */ { "", NULL, 1, { 0 }, { { &gBulletSprites[6], 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 3.0f, 0.0f, 0, 0, 0, { 0 }, 0x0, 15.0f, 0.95f, 5.0f, 0x1,
             NULL, NULL },
    /* 18 */ { "snowball.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 999999.0f, 0.0f, 500, 0, 0, { 0 }, 0x8000139, 50.0f, 1.0f, 17.0f, 0x1,
             bulletSnowballEnd, bulletSnowballUpdate },
    /* 19 */ { "boulder.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 100000.0f, 0.0f, 500, 0, 0, { 0 }, 0x88080139, 50.0f, 1.0f, 17.0f, 0x1,
             bulletBoulderEnd, bulletBoulderUpdate },
    /* 20 */ { "pre1tooth.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 100000.0f, 0.0f, 500, 0, 0, { 0 }, 0xC0199, 50.0f, 1.0f, 17.0f, 0x1,
             bulletPre1toothEnd, NULL },
    /* 21 */ { "", NULL, 1, { 0 }, { { &gBulletSprites[9], 255, 255, 255, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 100000.0f, 0.0f, 500, 0, 0, { 0 }, 0x260109, 50.0f, 0.9f, 9.0f, 0x1,
             NULL, NULL },
    /* 22 */ { "gball.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 30.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, -24.0f, 14.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 10.0f, 0.0f, 60, 0, 0, { 0 }, 0x4031, 50.0f, 1.0f, 9.0f, 0x1,
             NULL, bulletGball22Update },
    /* 23 */ { "fireball.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 22.0f, 30.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 8.0f, 5.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 100000.0f, 0.0f, 500, 0, 0, { 0 }, 0x8180139, 50.0f, 1.0f, 25.0f, 0x1,
             bulletFireballEnd, bulletFireballUpdate },
    /* 24 */ { "cannon.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 3.0f, 0.0f, 100, 0, 0, { 0 }, 0x8004199, 50.0f, 1.0f, 12.0f, 0x1,
             bulletCannonEnd, NULL },
    /* 25 */ { "gball.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 10.0f, 95.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 10.0f, 14.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.0f, 0.0f, 24, 24, 1, 0, 10.0f, 0.0f, 60, 0, 0, { 0 }, 0x1004039, 50.0f, 1.0f, 36.0f, 0x1,
             bulletGball25End, bulletGball25Update },
    /* 26 */ { "missile.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, 0.0f, 10.0f }, { 0.0f, 0.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 4.0f, 0.0f, 100.0f }, { 5.0f, 0.0f, 100.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.6f, 0.02f, 12, 24, 2, 0, 0.0001f, 0.0f, 80, 0, 2, { 0 }, 0x20080, 50.0f, 1.0f, 46.0f, 0x41,
             bulletMissileEnd, bulletMissileUpdate },
    /* 27 */ { "bolt.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, -20.0f, 80.0f }, { 0.0f, -20.0f, 80.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, 30.0f, 20.0f }, { 0.0f, 30.0f, 20.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             2.0f, 0.05f, 24, 24, 2, 0, 10.0f, 0.0f, 40, 0, 2, { 0 }, 0x20000, 90.0f, 1.0f, 36.0f, 0x1,
             bulletBoltEnd, (BulletUpdateFn)bulletBoltUpdate },
    /* 28 */ { "spiderbomb.ndo", NULL, 0, { 0 }, { { NULL, 0, 0, 0, 0 }, { NULL, 0, 0, 0, 0 } },
             { { 0.0f, -8.0f, 0.0f }, { -18.0f, -8.0f, 0.0f }, { 18.0f, -8.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, -8.0f, 0.0f }, { 0.0f, -8.0f, 0.0f }, { 0.0f, -8.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             0.5f, 0.01f, 24, 24, 3, 0, 20.0f, 0.0f, 400, -50, 2, { 0 }, 0x11, 30.0f, 0.98f, 30.0f, 0x22,
             bulletSpiderbombEnd, bulletSpiderbombUpdate },
    /* 29 */ { "", NULL, 1, { 0 }, { { &gPclSprites[22], 255, 0, 0, 0 }, { NULL, 255, 255, 255, 0 } },
             { { 0.0f, 0.0f, 15.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             { { 0.0f, -0.5f, -4.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
             8.0f, 0.8f, 24, 24, 1, 0, 0.01f, 10.0f, 400, 500, 4, { 0 }, 0x18, 15.0f, 1.0f, 2.0f, 0x21,
             NULL, NULL },
};
/* The bullet range check's scale (bulletFindTarget) and its partner, which
 * src/game/player.c reads as a name of its own; the damage a hit does
 * (bulletHit, gloverAddEffectTime). include/bullet.h declares gTongueOutFrames. */
s16 gTongueOutFrames = 10;
s16 gTongueMissFrames = 4;
static s32 sEffectTime = 600;
/* Live bullets of two kind pairs (bulletLink counts them up, bulletFree
 * down): BULLET_BUBBLE2 and BULLET_GBALL2, then BULLET_BUBBLE1 and
 * BULLET_SPIDERBOMB. nmetype.c and levelcode.c cap their firing by them.
 * Unnamed: nothing shows what the pairing stands for. include/bullet.h
 * declares both. */
s32 D_801F19B8 = 0;
s32 D_801F19BC = 0;
/* The palette, two colours an entry; a player's bullet is tinted by entry
 * castKind + 1. Seventeen by extent. The fourth byte of each colour is 0xFF in
 * every entry: an alpha, which the shared Rgb (include/bullet.h) carries as
 * padding. */
Rgb gBulletPalette[17] = {
    { 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xDC, 0x00, 0xFF },
    { 0xFF, 0x00, 0xC8, 0xFF, 0xFF, 0xC8, 0xDC, 0xFF },
    { 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xC8, 0xDC, 0xFF },
    { 0x28, 0xFF, 0x28, 0xFF, 0xFF, 0xC8, 0xDC, 0xFF },
    { 0xFF, 0x64, 0x64, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
    { 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
    { 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
    { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
    { 0x20, 0x20, 0x20, 0xFF, 0x40, 0x40, 0x80, 0xFF },
    { 0xFF, 0x00, 0xC8, 0xFF, 0xFF, 0x80, 0x00, 0xFF },
    { 0x80, 0x80, 0x80, 0xFF, 0xFF, 0xFF, 0xC8, 0xFF },
    { 0xFF, 0xC8, 0x00, 0xFF, 0xFF, 0xDC, 0x80, 0xFF },
    { 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF },
    { 0x32, 0xFF, 0x32, 0xFF, 0xA0, 0xFF, 0xFF, 0xFF },
    { 0xE6, 0x00, 0x00, 0xFF, 0xFF, 0x20, 0x20, 0xFF },
    { 0xFF, 0xFF, 0x00, 0xFF, 0xFF, 0xFF, 0x64, 0xFF },
    { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
};
/* UNKNOWN. Four zero bytes nothing in the ROM references. Defined as bytes
 * because sBoltScale's address depends on them; the type is not known. */
static u8 D_801F1A48[4] = { 0, 0, 0, 0 };
/* Tuning words, each read by one function: bulletSetup (1A4C), bulletStingEnd
 * (1A50, 1A54), bulletSpiderbombUpdate (1A58..1A60), bulletBombUpdate
 * (1A64..1A74; game.c and nme.c read 1A6C too), bulletWaterUpdate
 * (sWaterKillY), bulletBubble1Update (1A7C), bulletBubble2Update (1A80,
 * 1A84). */
static f32 sBoltScale = 6.0f;
static f32 sStingHitRange = 50.0f;
static f32 sStingPushRange = 100.0f;
static f32 D_801F1A58 = 4.0f;
static f32 D_801F1A5C = 10.0f;
static f32 D_801F1A60 = 2.0f;
static f32 sBombBlastGrow = 2000.0f;
static f32 sBombBlastReach = 40.0f;
f32 gBombBlastFrames = 100.0f;
static f32 D_801F1A70 = 100.0f;
static f32 sBombKillAlpha = 30.0f;
static f32 sWaterKillY = 0.0f;
static f32 sBubble1Scale = 0.2777778f;
static f32 sBubble2MinSquash = 0.08f;
static f32 sBubble2Scale = 0.75f;


f32 sqrtf(f32 x);

/* pclRingScaled (particle.h): its arg3 is an f32, and o32 puts the fourth
 * argument in $a3 as a word, which is why the ROM materialises the constant
 * with lui (plus ori when the low half is non-zero) instead of loading it
 * from a pool. Without the prototype cc1 passes a double instead: two swc1 to
 * the stack and a pooled constant, 0/11. */

static void bulletFindTarget(Bullet *b, Vec3f *pos);
static void bulletHit(Bullet *b, Actor *t);

#define ABS(x) ((x) > 0.0f ? (x) : -(x))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

/* Same forced chained assignment as footprintListInit; see the note there. */
void bulletListInit(void) {
    gBullets.sentinel.prev = gBullets.sentinel.next = &gBullets.sentinel;
    gBullets.count = 0;
}

/* Links a bullet into gBullets and counts it in one of two per-kind tallies.
 * Non-static __inline: bulletMissileEnd and bulletFireballUpdate open-code
 * it. */
__inline void bulletLink(Bullet *n) {
    Bullet *tail = gBullets.sentinel.prev;

    n->next = tail;
    n->prev = tail->prev;
    tail->prev->next = n;
    tail->prev = n;
    gBullets.count++;
    if (n->kind == BULLET_BUBBLE2 || n->kind == BULLET_GBALL2) {
        D_801F19B8++;
    } else if (n->kind == BULLET_BUBBLE1 || n->kind == BULLET_SPIDERBOMB) {
        D_801F19BC++;
    }
}

/* The head of this object's .rodata run (rcsid run 45): the unreferenced
 * "$Revision:" pair, as the two #ident lines it came from; it must stay ahead
 * of everything that emits rodata. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* Unlinks a bullet from gBullets (bulletLink's inverse, with the same
 * tallies), takes its sprites out of the sprite list, stops its sound, frees
 * its actor and jfrees it. An unlinked bullet (prev NULL) is skipped
 * (notes/matching/bullet.md). */
void bulletFree(Bullet *n) {
    s32 i;

    if (n->prev != NULL) {
        if (n->kind == BULLET_BUBBLE2 || n->kind == BULLET_GBALL2) {
            D_801F19B8--;
        } else if (n->kind == BULLET_BUBBLE1 || n->kind == BULLET_SPIDERBOMB) {
            D_801F19BC--;
        }
        n->next->prev = n->prev;
        n->prev->next = n->next;
        gBullets.count--;
        for (i = 0; i < gBulletKinds[n->kind].count; i++) {
            sprUnlink(&n->sub[i]);
        }
        sfxSlotStop(&n->sfx);
        actorFreeBlocks(&n->act, -1);
        n->prev = NULL;
        jfree(&n);
    }
}

/* Fires bullets of one kind from src and returns the last one made. A kind
 * has up to four shots (vel[], offset[], `shots` of them). An enemy fires all
 * of them at once with shotMode 2, otherwise the one shotIndex names, which
 * shotMode 1 steps round; anything else fires the first, or all for kind 1.
 * fireFlags: 2 turns the velocity by the source's heading, 1 by its
 * orientation, 4 scatters it, 8 adds the source's own; 0x40 starts the bullet
 * on one of the source's hit spheres (the offset's x names it). `flash` puts
 * bulletFlash on the first shot. The append is bulletLink inlined
 * (notes/matching/bullet.md). */
Bullet *bulletFire(Actor *src, s16 kind, s16 flash) {
    Vec3f off;
    BulletKind *k = &gBulletKinds[kind];
    Bullet *b;
    s32 first;
    s32 count;
    s32 i;
    s32 cur;

    if (src->stats != NULL && src->stats->enemyIndex != -1) {
        cur = gNmes[src->stats->enemyIndex].ai.shotIndex;
        if (gNmes[src->stats->enemyIndex].ai.shotMode == 2) {
            count = gBulletKinds[kind].shots;
            first = 0;
        } else {
            first = cur;
            count = first + 1;
            if (gNmes[src->stats->enemyIndex].ai.shotMode == 1) {
                gNmes[src->stats->enemyIndex].ai.shotIndex++;
                if (gNmes[src->stats->enemyIndex].ai.shotIndex >= gBulletKinds[kind].shots) {
                    gNmes[src->stats->enemyIndex].ai.shotIndex = 0;
                }
            }
        }
    } else if (kind == 1) {
        first = 0;
        count = gBulletKinds[kind].shots;
    } else {
        first = 0;
        count = 1;
    }
    for (i = first; i < count; i++) {
        b = bulletNew(kind);
        b->act.owner = src;
        if (src == &gPlayerActor) {
            b->effect = gPlayerStats[PSTAT_CAST];
            b->castKind = gPlayerStats[24];
            gPlayerStats[PSTAT_CAST] = POWERUP_NONE;
            b->effectTime = gPlayer.castTime;
        } else {
            b->effect = 0xF;
        }
        if (k->fireFlags & 2) {
            vec3RotateY(&b->act.vel, &k->vel[i], src->rot.y);
        } else if (k->fireFlags & 1) {
            vec3RotateQuat(&b->act.vel, &k->vel[i], &src->orient);
        } else {
            b->act.vel = k->vel[i];
        }
        if (k->fireFlags & 4) {
            b->act.vel.x += (randInt(11) - 5) / 20.0f;
            b->act.vel.y += (randInt(11) - 5) / 20.0f;
            b->act.vel.z += (randInt(11) - 5) / 20.0f;
        }
        if (k->fireFlags & 0x40) {
            off.x = 0.0f;
            off.y = 0.0f;
            off.z = k->offset[i].z;
            vec3RotateQuat(&off, &off, &src->orient);
            b->act.pos = (src->col->spheres + (s32)k->offset[i].x)->pos;
            b->act.pos.x += off.x;
            b->act.pos.y += off.y;
            b->act.pos.z += off.z;
        } else {
            if (src == &gPlayerActor && gPlayerActor.stats->state == PLAYER_STATE_LOCATE) {
                off.x = 0.0f;
                off.y = 2.0f;
                off.z = 8.0f;
                vec3RotateQuat(&off, &off, &src->orient);
            } else {
                vec3RotateQuat(&off, &k->offset[i], &src->orient);
            }
            off.x *= src->scale.x / 0.05;
            off.y *= src->scale.x / 0.05;
            off.z *= src->scale.x / 0.05;
            b->act.pos.x = src->pos.x + off.x;
            b->act.pos.y = src->pos.y + off.y;
            b->act.pos.z = src->pos.z + off.z;
        }
        b->act.pos.x += b->act.vel.x;
        b->act.pos.y += b->act.vel.y;
        b->act.pos.z += b->act.vel.z;
        if (k->fireFlags & 8) {
            b->act.vel.x += src->vel.x;
            b->act.vel.y += src->vel.y;
            b->act.vel.z += src->vel.z;
        }
        bulletSetup(b, src, i);
        bulletFindTarget(b, &src->pos);
        if (src == &gPlayerActor && b->castKind != 0xF) {
            b->sub[0].r = gBulletPalette[b->castKind + 1].r;
            b->sub[0].g = gBulletPalette[b->castKind + 1].g;
            b->sub[0].b = gBulletPalette[b->castKind + 1].b;
        }
        if (flash != 0 && i == first) {
            bulletFlash(&b->act.pos);
        }
        bulletLink(b);
    }
    return b;
}

/* Dresses a new bullet. A kind with no sprites is a model kind: the kind's
 * model and what the kind needs (size and orientation from the source, a
 * spin, a behaviour record, a sound) and flags 0x14000. A sprite kind gets
 * each sprite bound to the kind's animation and colour, centred, placed on
 * the bullet and chained behind the one before. BULLET_MISSILE also throws
 * three kind-4 bullets (notes/matching/bullet.md). */
void bulletSetup(Bullet *b, Actor *src, s16 shot) {
    Vec3f d;
    Quat q;
    Quat r;
    Bullet *o;
    s32 i;
    f32 s;

    if (gBulletKinds[b->kind].count == 0) {
        b->act.model = gBulletKinds[b->kind].model;
        switch (b->kind) {
        case BULLET_MISSILE:
            sfxSlotStart(&b->sfx, 0x24, 0x46, &b->act.pos, 100);
            b->act.scale = src->scale;
            b->act.scale.x *= 4.0f;
            b->act.scale.y *= 4.0f;
            b->act.scale.z *= 4.0f;
            vecXZSub(&d, &gPlayerActor.pos, &b->act.pos);
            if (randInt(0x18) < (gNmes[0].actor.stats->health - 1) * 3) {
                b->act.vel.y = -2.0f;
                if (d.x > 0.0f) {
                    d.x += 400.0f;
                } else {
                    d.x -= 400.0f;
                }
                b->age = -1;
            }
            vecXZNormalize(&d);
            gUpAxisAngle.w = angleWrap(atan2Table(d.x, d.z));
            axisAngleToQuat(&b->act.orient, &gUpAxisAngle);
            gUpAxisAngle.w = angleWrap(gUpAxisAngle.w + 3.141592654);
            vec3RotateY(&b->act.vel, &b->act.vel, gUpAxisAngle.w);
            b->act.radius = gBulletKinds[26].radius;
            b->act.spin.xyz.x = d.x;
            b->act.spin.xyz.y = 0.0f;
            b->act.spin.xyz.z = d.z;
            b->act.spin.w = 0.2f;
            b->act.beh->spinDamping = 1.0f;
            for (i = 0; i < 3; i++) {
                o = bulletNew(4);
                o->act.pos = b->act.pos;
                o->act.vel = b->act.vel;
                o->act.vel.x += randInt(21) - 10;
                o->act.vel.y += randInt(21) - 10;
                bulletSetup(o, 0, 0);
                bulletLink(o);
                o->sub[0].anim.desc.scaleStart = randInt(0x100) + 0x138;
                o->sub[0].anim.desc.scaleEnd = randInt(0x38) + 0x164;
                o->sub[1].anim.desc.scaleStart = randInt(0x100) + 0x138;
                o->sub[1].anim.desc.scaleEnd = randInt(0x38) + 0x164;
                o->act.flags = o->act.flags & ~ACTOR_FLAG_HURTS_PLAYER;
            }
            break;
        case BULLET_BOLT:
            b->act.scale = src->scale;
            b->act.scale.x *= sBoltScale;
            b->act.scale.y *= sBoltScale;
            b->act.scale.z *= sBoltScale;
            vecXZSub(&d, &b->act.pos, &gPlayerActor.pos);
            vecXZNormalize(&d);
            gUpAxisAngle.w = angleWrap(atan2Table(d.x, d.z));
            axisAngleToQuat(&b->act.orient, &gUpAxisAngle);
            b->act.beh->spinDamping = 1.0f;
            b->act.spin.xyz.x = d.x;
            b->act.spin.xyz.y = 0.0f;
            b->act.spin.xyz.z = d.z;
            b->act.spin.w = 1.0f;
            b->act.beh->spinDamping = 1.0f;
            break;
        case BULLET_CANNON:
            b->act.scale.x = gNmeTypes[8].scale;
            b->act.scale.y = gNmeTypes[8].scale;
            b->act.scale.z = gNmeTypes[8].scale;
            actorRandomSpinAxis(&b->act);
            b->act.orient = gQuatIdentity;
            b->act.spin.w = 2.0f;
            b->act.beh->spinDamping = gActBeh[0].spinDamping;
            break;
        case BULLET_GBALL2:
            sfxPlayAt(0x1B, &b->act.pos, 0x50, randInt(0x18) + 0x74);
        case BULLET_GBALL:
            s = b->act.col->spheres[0].radius * 0.05 / 9.0;
            b->act.scale.x = s;
            b->act.scale.y = s;
            b->act.scale.z = s;
            actorRandomSpinAxis(&b->act);
            b->act.spin.w = 2.0f;
            axisAngleToQuat(&b->act.orient, &b->act.spin);
            b->act.kind = ACTOR_KIND_BALL;
            b->act.spin.w = 1.0f;
            *b->act.beh = gActBeh[0];
            if (b->kind == BULLET_GBALL) {
                b->act.damping = b->act.beh->damping;
            } else {
                b->act.beh->moveSpeed = b->act.beh->maxSpeed = 1000.0f;
            }
            break;
        case BULLET_KLOSPIE:
            b->act.orient = src->orient;
            b->act.scale = src->scale;
            break;
        case BULLET_SPIDERBOMB:
            b->act.vel.y += (f32)randInt(0x18) / 3.0;
            b->act.stats->health = 2;
            b->age = randInt(8) * 3;
            vecXZSub(&d, &b->act.pos, &gPlayerActor.pos);
            vecXZNormalize(&d);
            gUpAxisAngle.w = angleWrap(atan2Table(d.x, d.z) + 1.570796327);
            axisAngleToQuat(&b->act.orient, &gUpAxisAngle);
        case BULLET_BOMB:
            actorAllocParts(&b->act, ACTOR_PART_ANIM);
            animReset(&b->act);
            if (b->kind == BULLET_BOMB) {
                animPlay(&b->act, 0, 1, 0, 0.0f);
                b->act.orient = src->orient;
            } else {
                b->act.anim->frame = 1.0f;
            }
            b->act.beh->bounce = 0.7f;
            b->act.scale = src->scale;
            b->act.scale.x *= 4.0f;
            b->act.scale.y *= 4.0f;
            b->act.scale.z *= 4.0f;
            break;
        case BULLET_STING:
            b->act.orient = src->orient;
            b->act.beh->bounce = 0.0f;
            b->act.scale = src->scale;
            break;
        case BULLET_CANCERCLAW:
            b->act.orient = src->orient;
            b->act.beh->bounce = 0.0f;
            b->act.scale = src->scale;
            if (shot == 0) {
                q.xyz.x = 0.0f;
                q.xyz.y = 0.0f;
                q.xyz.z = 1.0f;
                q.w = 3.1415927f;
                axisAngleToQuat(&r, &q);
                quatMul(&q, &b->act.orient, &r);
                b->act.orient = q;
            }
            break;
        case BULLET_BUBBLE2:
            b->act.stats->health = 3;
            b->act.beh->bounce = 1.0f;
            b->act.beh->squashMax = 0.3f;
            b->act.beh->squashScale = 3.0f;
            b->act.beh->squashStop = 0.01f;
            b->act.beh->squashFreq = -40.0f;
            b->act.beh->squashDecay = 0.95f;
            b->act.scale = src->scale;
            b->act.scale.x *= 0.3;
            b->act.scale.y *= 0.3;
            b->act.scale.z *= 0.3;
            b->act.orient = gQuatIdentity;
            actorSquash(&b->act, &gUpAxisAngle.xyz, 0.1f, b->act.beh->squashMax);
            b->act.col->spheres[0].radius = b->act.col->spheres[0].targetRadius / 8.0f;
            b->act.beh->sphereRate = 0.5f;
            b->act.shadow->alpha = 0;
            b->act.shadow->alphaTo = 0xB4;
            b->act.beh->spinDamping = 1.0f;
            b->act.spin.xyz.x = 1.0f;
            b->act.spin.xyz.y = 0.0f;
            b->act.spin.xyz.z = 0.0f;
            b->act.spin.w = 0.1f;
            b->act.owner = &gPlayerActor;
            break;
        case BULLET_BUBBLE1:
            b->act.beh->bounce = 1.0f;
            b->act.beh->squashMax = 0.4f;
            b->act.beh->squashScale = 3.0f;
            b->act.beh->squashStop = 0.01f;
            b->act.beh->squashFreq = -40.0f;
            b->act.beh->squashDecay = 1.0f;
            b->act.scale = src->scale;
            b->act.scale.x *= 0.3;
            b->act.scale.y *= 0.3;
            b->act.scale.z *= 0.3;
            b->act.orient = gQuatIdentity;
            d.x = randInt(5) + 1;
            d.y = randInt(11) - 5;
            d.z = randInt(11) - 5;
            vec3Normalize(&d);
            actorSquash(&b->act, &d, 0.07f, b->act.beh->squashMax);
            b->act.col->spheres[0].radius = b->act.col->spheres[0].targetRadius / 6.0f;
            b->act.beh->sphereRate = 0.2f;
            b->act.shadow->alpha = 0;
            b->act.shadow->alphaTo = 0xB4;
            b->act.beh->spinDamping = 1.0f;
            b->act.spin.xyz.x = 1.0f;
            b->act.spin.xyz.y = 0.0f;
            b->act.spin.xyz.z = 0.0f;
            b->act.spin.w = 0.1f;
            break;
        case BULLET_FIREBALL:
            b->act.beh->bounce = 0.0f;
            b->act.beh->slopeLimit = 0.99f;
            b->act.orient = gQuatIdentity;
            b->act.scale.x = 0.43f;
            b->act.scale.y = 0.43f;
            b->act.scale.z = 0.43f;
            b->act.shadow->size = 14.0f;
            break;
        case BULLET_SNOWBALL:
            sfxSlotStart(&b->sfx, SFX_ROLL, 0x78, &b->act.pos, 0x50);
        case BULLET_BOULDER:
            if (b->kind == BULLET_BOULDER) {
                sfxSlotStart(&b->sfx, 0x4A, 0x78, &b->act.pos, 0x3C);
            }
            b->act.beh->bounce = -1.0f;
            b->act.beh->slopeLimit = 0.99f;
            b->act.orient = gQuatIdentity;
            b->act.scale.x = 0.43f;
            b->act.scale.y = 0.43f;
            b->act.scale.z = 0.43f;
            b->act.shadow->size = 14.0f;
            break;
        case BULLET_PRE1TOOTH:
            b->act.orient = gQuatIdentity;
            b->act.shadow->size = 20.0f;
            break;
        case 0x15:
            b->act.orient = gQuatIdentity;
            b->act.scale.x = 0.05f;
            b->act.scale.y = 0.05f;
            b->act.scale.z = 0.05f;
            break;
        }
        b->act.flags |= 0x14000;
    } else {
        if (b->act.flags & 0x200000) {
            b->act.beh->unk2C = 1.5f;
        }
        for (i = 0; i < gBulletKinds[b->kind].count; i++) {
            sprAnimStart(&b->sub[i], gBulletKinds[b->kind].spr[i].desc, b->act.timer);
            b->sub[i].offsetX = -b->sub[i].pic->width / 2;
            b->sub[i].offsetY = -b->sub[i].pic->height / 2;
            b->sub[i].pos = b->act.pos;
            b->sub[i].r = gBulletKinds[b->kind].spr[i].r;
            b->sub[i].g = gBulletKinds[b->kind].spr[i].g;
            b->sub[i].b = gBulletKinds[b->kind].spr[i].b;
            if (i == 0) {
                sprLink(&b->sub[0], NULL);
            } else {
                sprLink(&b->sub[i], &b->sub[i - 1]);
            }
        }
    }
}

Bullet *bulletNew(s16 kind) {
    BulletKind *k = &gBulletKinds[kind];
    s32 flags;
    Bullet *b;

    flags = 0x11;
    if (k->flags & 0x18) {
        flags |= 0x2;
    }
    if (k->flags & 0x100) {
        flags |= 0x8;
    }
    b = jalloc(sizeof(Bullet), 1, "Bullet");
    actorAllocParts(&b->act, flags);
    if (k->flags & 0x100) {
        b->act.shadow->size = k->radius * 0.7;
        b->act.shadow->alpha = 0;
        b->act.shadow->alphaTo = 0xFF;
        b->act.shadow->alphaStep = 0x28;
    }
    b->age = 0;
    b->kind = kind;
    b->act.timer = k->life;
    b->act.beh->mass = k->mass;
    b->act.kind = ACTOR_KIND_PROJECTILE;
    b->act.flags = k->flags;
    b->homing = k->homing;
    b->act.beh->maxSpeed = k->maxSpeed;
    if (b->act.col != NULL) {
        b->act.col->spheres[0].radius = b->act.col->spheres[0].targetRadius = b->act.radius = k->radius;
    }
    b->act.damping = k->damping;
    b->act.beh->damping = k->damping;
    b->act.beh->bounce = 1.0f;
    b->act.stats->enemyIndex = -1;
    b->act.liveState = 1;
    return b;
}

/* From here to bulletStingUpdate: the per-kind routines of gBulletKinds, each
 * named after the model of the kind whose onEnd/onUpdate it is (two kinds load
 * "gball.ndo": 22 and 25). */

/* BULLET_BOLT's onEnd: a sound and five ribbons of random colour from the
 * bullet to points 40 out in random directions (notes/matching/bullet.md). */
static void bulletBoltEnd(Actor *b) {
    Vec3f tip;
    s32 i;
    s32 a;
    s32 c;

    sfxPlayAt(0x3E, &b->pos, 100, 160);
    for (i = 0; i < 5; i++) {
        tip.x = 0.0f;
        tip.z = 0.0f;
        tip.y = 40.0f;
        vec3RotateAxis(&tip, &tip, (f32) randInt(0x40) / 10.0, AXIS_Z);
        tip.x += b->pos.x;
        tip.y += b->pos.y;
        tip.z += b->pos.z;
        a = (randInt(0x60) - 0x60) & 0xFF;
        c = (randInt(0x60) - 0x60) & 0xFF;
        ribbonQueue(&b->pos, &tip, a, c, (randInt(0x60) - 0x60) & 0xFF, 8, 2, 0x16,
                      6.0f, 1.0f);
    }
}

static void bulletGball25End(Actor *b) {
    pclRingScaled(&b->pos, 3, 0, 5.0f);
}

/* BULLET_MISSILE's onEnd (bulletSpiderbombEnd's too): two kind-4 bullets at
 * its position, linked in. */
void bulletMissileEnd(Actor *b) {
    s32 i;

    sfxPlayAt(0x6A, &b->pos, 100, 128);
    for (i = 0; i < 2; i++) {
        Bullet *o = bulletNew(4);

        o->act.pos = b->pos;
        o->act.vel.x = randInt(7) - 3;
        o->act.vel.y = randInt(7) - 3;
        o->act.vel.z = randInt(7) - 3;
        bulletSetup(o, 0, 0);
        bulletLink(o);
        o->sub[0].anim.desc.scaleStart = randInt(0x100) + 0xC4;
        o->sub[0].anim.desc.scaleEnd = randInt(0x38) + 0xDC;
        o->sub[1].anim.desc.scaleStart = randInt(0x100) + 0xC4;
        o->sub[1].anim.desc.scaleEnd = randInt(0x38) + 0xDC;
        o->act.flags = o->act.flags & ~ACTOR_FLAG_HURTS_PLAYER;
    }
}

static void bulletCannonEnd(Actor *b) {
    Vec3f *pos = &b->pos;

    sfxPlayAt(0x6A, pos, 100, 128);
    pclRing(pos, 5, 1.0f);
#ifdef GLOVER_PORT
    if (vec3DistSq(&gPlayerActor.pos, pos) < 1600.0f) {
#else
    if (vec3DistSq(&D_80290300.unk00C, pos) < 1600.0f) {
#endif
        playerDamage(2, 1);
    }
}

static void bulletPre1toothEnd(Actor *b) {
    actorThrowPieces(b, gFragModel, 5, 1.0f);
}

static void bulletSoundEnd(Actor *b) {
    Vec3f *pos = &b->pos;

    sfxPlayAt(22, pos, 100, 128);
    sfxPlayAt(31, pos, 50, 128);
}

static void bulletKlospieEnd(Actor *b) {
    Vec3f *pos = &b->pos;

    pclBurst(pos, 5, PCL_STAR);
    sfxPlayAt(31, pos, 100, 128);
}

static void bulletBoulderEnd(Actor *b) {
    actorThrowPieces(b, gBoulderBitModel, 10, 1.8f);
}

/* Character-identical to bulletBoulderEnd; they really are two functions. */
static void bulletFireballEnd(Actor *b) {
    actorThrowPieces(b, gBoulderBitModel, 10, 1.8f);
}

/* BULLET_SNOWBALL's onEnd. `blk` is a variable because the ROM keeps the
 * block's address in one register (notes/matching/bullet.md). */
static void bulletSnowballEnd(Actor *b) {
    Blk *blk;

    if (gPlayer.ridden == b) {
        playerRelease(1);
#ifdef GLOVER_PORT
        gCamera.follow = &gPlayerActor.pos;
        gCamera.lead = &gPlayerActor.vel;
        gPlayerActor.flags = gPlayerActor.flags & ~0x4000;
#else
        blk = &D_80290300;
        gCamera.follow = &blk->unk00C;
        gCamera.lead = &blk->unk030;
        blk->flags = blk->flags & ~0x4000;
#endif
        playerDamage(2, 1);
    }
    actorThrowPieces(b, gSnowBitModel, 10, 1.8f);
    sfxPlayAt(SFX_BOUNCE_SNOW, &b->pos, 0xFF, 0x28);
}

static void bulletRingEnd(Actor *b) {
    if (randInt(10) < 5) {
        if (gGameState[0].level == LEVEL_ATLANTIS_BOSS) {
            if (randInt(10) < 5) {
                sfxPlayAt(2, &b->pos, 0x50, 0x96);
            }
        }
        pclRingRandom(&b->pos, 1, 2.0f);
    }
}

static void bulletPuffEnd(Actor *b) {
    Pcl *p = pclSpawn(PCL_FARDUS4, &b->prevPos, &gVec3Zero, 0, 0);

    if (p != NULL) {
        p->spr.anim.desc.mode = SPR_ANIM_ONCE;
        p->spr.scaleX = p->spr.scaleX * 3;
        p->spr.scaleY = p->spr.scaleY * 3;
        p->act.timer = 0;
        p->life = 0;
        p->spr.anim.desc.scaleEnd = p->spr.anim.desc.scaleEnd * 3;
        p->spr.anim.desc.scaleStart = p->spr.anim.desc.scaleStart * 3;
    }
}

static void bulletSpiderbombEnd(Actor *b) {
    bulletMissileEnd(b);
}

/* BULLET_STING's onEnd: a burst of six random particles at its position, then
 * follow-up effects and sounds (notes/matching/bullet.md). */
static void bulletStingEnd(Actor *b) {
    Vec3f vel;
    s32 i;
    Pcl *o;

    for (i = 0; i < 6; i++) {
        /* (f32) cast forces int->single (cvt.s.w); dividing by the *double*
         * 10.0 then promotes single->double (cvt.d.s) and the result is cut
         * back to float (cvt.s.d) for the arg.  Writing `/ 10.0f` or dropping
         * the (f32) cast would collapse this to a single cvt and not match. */
        f32 t = (f32) randInt(0x3F) / 10.0;
        vel.x = 4.0f;
        vel.y = 10.0f;
        vel.z = 0.0f;
        vec3RotateY(&vel, &vel, t);
        o = pclSpawn(PCL_PLAT, &b->pos, &vel, 0, 0);
        if (o != NULL) {
            /* 0xFF and 0x64 recur every iteration past a call, so the compiler
             * hoists them into callee-saved $s3/$s1 as loop invariants. */
            o->spr.r = 0xFF;
            o->spr.g = 0x64;
            o->spr.b = 0;
        }
    }
    screenFadeSet(0xFF, 0xC8, 0x32, 0xC8, -0x14);
    sfxPlayAt(0x6A, &b->pos, 0xFF, 0x80);
    /* sStingHitRange/54 are float globals passed in GPRs (mfc1) because arg0 is a
     * pointer: the O32 ABI then routes all later FP args through integer regs.
     * The 25.0f/0.2f go on the stack; 500.0f/250.0f below are lui-built since
     * their low 16 bits are zero. */
    blastAt(&b->pos, sStingHitRange, sStingPushRange, (Nme *) b->owner, 25.0f, 0.2f);
    quakeStartAt(&b->pos, 0xE, 500.0f, 250.0f, 1, 3);
    pclSpawn(PCL_POPA, &b->pos, &gVec3Zero, 0, 0);
    pclSpawn(PCL_POPB, &b->pos, &gVec3Zero, 0, 0);
}

static s32 bulletMissileUpdate(Bullet *o) {
    f32 len;

    if (o->target == NULL) {
        len = sqrtf(o->act.vel.x * o->act.vel.x +
                    o->act.vel.z * o->act.vel.z);
        if (len != 0.0f) {
            o->act.vel.x = o->act.vel.x *
                ((len + gBulletKinds[o->kind].accel) / len);
            o->act.vel.z = o->act.vel.z *
                ((len + gBulletKinds[o->kind].accel) / len);
        }
    }
    return 0;
}

static s32 bulletBoltUpdate(void) {
    return 0;
}

/* BULLET_BOULDER's onUpdate. The two block-scoped locals are the ROM's
 * registers (notes/matching/bullet.md). */
static s32 bulletBoulderUpdate(Bullet *o) {
    if (o->act.col->onGround != 0) {
        s32 hot = o->sfx.level + 40;

        if (hot > 120) {
            hot = 120;
        }
        o->sfx.level = hot;
    } else {
        s32 cool = o->sfx.level - 10;

        if (cool < 0) {
            cool = 0;
        }
        o->sfx.level = cool;
    }
    if (o->age >= 21) {
        if (o->act.col->onGround != 0) {
            if (o->act.col->wasOnGround == 0) {
                if (o->act.prevVel.y <= -8.0f) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* Slot-1 handler of kind 5: on every other frame (gModeFrames is the frame
 * counter bulletBubble1Update also reads) it drops a kind-6 bullet at its own
 * position, falling with a random sideways drift, and makes the sound 0xC6
 * while it rests on something. (notes/matching/bullet.md) */
static s32 bulletFireballUpdate(Bullet *o) {
    if (!(gModeFrames & 1)) {
        Bullet *n = bulletNew(6);

        n->act.pos = o->act.pos;
        bulletSetup(n, 0, 0);
        bulletLink(n);
        n->act.vel.x = randInt(10) - 5.0f;
        n->act.vel.y = -1.0f;
        n->act.vel.z = 0.0f;
        n->sub[0].anim.desc.scaleStart = n->sub[0].anim.desc.scaleStart * 7;
        n->sub[1].anim.desc.scaleStart = n->sub[1].anim.desc.scaleStart * 7;
    }
    if (o->act.col->onGround != 0) {
        if (o->act.col->wasOnGround == 0) {
            sfxPlayAt(0xC6, &o->act.pos, 0x64, 0x80);
        }
    }
    if (o->age >= 21) {
        if (o->act.col->onGround != 0) {
            if (o->act.col->wasOnGround == 0) {
                return 1;
            }
        }
    }
    return 0;
}

/* BULLET_GBALL2's onUpdate. The reach is squared inline, as the ROM computes
 * it after the call (notes/matching/bullet.md). */
static s32 bulletGball25Update(Bullet *self) {
    Bullet *n;

    for (n = gBullets.sentinel.prev; n != &gBullets.sentinel;
         n = n->prev) {
        if (n->kind == BULLET_MISSILE || n->kind == BULLET_SPIDERBOMB) {
            if (vec3DistSq(&self->act.pos, &n->act.pos) <=
                (self->act.radius + n->act.radius) *
                    (self->act.radius + n->act.radius)) {
                ActStats *c = n->act.stats;

                if (c->health != 0) {
                    c->health--;
                    vecXZAccScaled(&n->act.vel, &self->act.vel, 0.9f);
                    sfxPlayAt(0x77, &self->act.pos, 100, 128);
                    return 1;
                }
                scoreAdd(500);
                n->act.timer = 1;
                return 1;
            }
        }
    }
    return 0;
}

static s32 bulletGball22Update(Bullet *self) {
    GaribGp *g;
    Garib *p;

    if (self->act.pos.y < -80.0f) {
        return 1;
    }
    for (g = gGaribGpList.sentinel.next; g != &gGaribGpList.sentinel; g = g->next) {
        for (p = g->list.sentinel.next; p != &g->list.sentinel; p = p->next) {
            if (p->state != GARIB_HIDDEN) {
                if (vec3DistSq(&self->act.pos, &p->spr.pos) <
                    (self->act.radius + 10.0f) * (self->act.radius + 10.0f)) {
                    if (p->kind == GARIB_KIND_LIFE) {
                        gainLife();
                        scoreAdd(500);
                        p->state = GARIB_HIDDEN;
                        sprUnlink(&p->spr);
                        pclSpawn(PCL_BSTAR, &p->spr.pos, &gVec3Zero, 0, 0);
                        pclSpawn(PCL_SCORE + 4, &p->spr.pos, &gVec3Zero, 0, 0);
                    } else {
                        garibCollected(&p->spr.pos, 0x80, SFX_GARIB);
                        scoreAdd(10);
                        p->state = GARIB_HIDDEN;
                        sprUnlink(&p->spr);
                        pclSpawn(PCL_BSTAR, &p->spr.pos, &gVec3Zero, 0, 0);
                        pclSpawn(PCL_SCORE, &p->spr.pos, &gVec3Zero, 0, 0);
                    }
                }
            }
        }
    }
    return 0;
}

static s32 bulletSnowballUpdate(Bullet *o) {
    if (o->act.col->onGround != 0) {
        s32 hot = o->sfx.level + 40;

        if (hot > 120) {
            hot = 120;
        }
        o->sfx.level = hot;
    } else {
        s32 cool = o->sfx.level - 10;

        if (cool < 0) {
            cool = 0;
        }
        o->sfx.level = cool;
    }
    if (gPlayer.ridden != &o->act && (o->act.flags & ACTOR_FLAG_TOUCHED_BALL)) {
        if (gBall.owner == &gPlayerActor && randInt(100) < 50) {
            o->act.flags |= ACTOR_FLAG_TOUCHED_PLAYER;
            ballLetGo();
        } else {
            if (gBallState.growth == 0.0f && !(gCheatsOn & CHEAT_BIT(CHEAT_ENEMY_BALL)) &&
                gBallState.kind != BALL_KIND_CBALL) {
                powerUpStart(POWERUP_SNOW, 1);
            }
            gBall.col->spheres[0].targetRadius = (gBall.col->spheres[0].targetRadius + 3.0f < 18.0f)
                                           ? gBall.col->spheres[0].targetRadius + 3.0f : 18.0f;
            gBall.prevVel.x = gBall.prevVel.y = gBall.prevVel.z =
                gBall.vel.x = gBall.vel.y = gBall.vel.z = 0.0f;
            return 1;
        }
    }
    if (gPlayer.ridden == NULL && (o->act.flags & ACTOR_FLAG_TOUCHED_PLAYER)) {
        gPlayer.rideOffset.x = 0.0f;
        gPlayer.rideOffset.y = 0.0f;
        gPlayer.rideOffset.z = 13.0f;
        gPlayerActor.owner = &o->act;
        gPlayer.unk16 = 3;
        gPlayer.releaseTimer = 0;
        gPlayer.letGoFrames = 0;
        gPlayer.rideSphere = -1;
        gPlayer.ridden = &o->act;
        animPlay(&gPlayerActor, 0x2C, 0, 0, 0);
        gCamera.follow = &o->act.pos;
        gCamera.lead = &o->act.vel;
    }
    if (gPlayer.ridden == &o->act) {
        gPlayerActor.stats->state = PLAYER_STATE_SCRIPTED;
        gPlayerActor.anim->seg = 0x2C;
        gPlayerActor.anim->loop = 0;
        gPlayerActor.orient = o->act.orient;
        gPlayerActor.flags = (gPlayerActor.flags | ACTOR_FLAG_SPIN) & ~ACTOR_FLAG_HIT_WORLD;
    }
    if (o->age >= 21) {
        if (o->act.col->onGround != 0) {
            if (o->act.col->wasOnGround == 0) {
                if (o->act.prevVel.y <= -8.0f) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

static s32 bulletSpiderbombUpdate(Bullet *b) {
    Vec3f dir;
    f32 speed;
    Bullet *o;

    if (b->act.col->planes[0] != NULL && b->act.col->isFloor[0] == 0) {
        sfxPlayAt(0xBE, &b->act.pos, MIN(ABS(b->act.prevVel.y * 8.0f), 100),
                      randInt(60) + 50);
    }
    if (b->act.anim->speed == 0.0f) {
        vecXZSub(&dir, &b->act.pos, &gPlayerActor.pos);
        vecXZNormalize(&dir);
        gUpAxisAngle.w = angleWrap(atan2Table(dir.x, dir.z) + 1.570796327);
        axisAngleToQuat(&b->act.orient, &gUpAxisAngle);
        if (-gBulletKinds[28].minHitAge < b->age) {
            animPlay(&b->act, 0, 1, 0, 0.0f);
            sfxSlotStart(&b->sfx, 0x2B, 0x14, &b->act.pos, 0xF0);
        }
    } else {
        speed = sqrtf(b->act.vel.x * b->act.vel.x + b->act.vel.z * b->act.vel.z);
        b->act.anim->speed = speed / D_801F1A58;
        sndSetPitch(b->sfx.handle, speed * D_801F1A5C < 159.0f ?
                                         (speed * D_801F1A5C - 32.0f) / 10.0 : 12.7f);
        b->sfx.level = MIN(speed * D_801F1A60 + 20.0f, 60);
    }
    if (b->act.stats->health < 2) {
        if (b->act.stats->health == 0 || randInt(20) < 7) {
            o = bulletNew(0x11);
            o->act.pos = b->act.pos;
            o->act.pos.y += 25.0f;
            o->act.vel.x = b->act.vel.x + (randInt(4) - 2);
            o->act.vel.z = b->act.vel.z + (randInt(4) - 2);
            o->act.vel.y = b->act.vel.y + 7.0f;
            bulletSetup(o, 0, 0);
            o->sub[0].scaleX = o->sub[0].scaleY = o->sub[0].anim.desc.scaleStart = o->sub[0].anim.desc.scaleEnd =
                randInt(0x38) + 0x9C;
            o->sub[0].anim.desc.frameDelay = 0x20;
            bulletLink(o);
        }
    }
    if (vecXZDist(&b->act.pos, &gPlayerActor.pos) < gPlayerActor.radius) {
        quakeStart(10, 50, 25, 1, 2);
        playerDamage(0, 1);
        return 1;
    }
    return 0;
}

#ifdef GLOVER_PORT
/* Splat's D_801F0F0C is the s16 at gBulletKinds[15] + 0x9C (the u16 life). */
#define D_801F0F0C ((s16)gBulletKinds[15].life)
#else
extern s16 D_801F0F0C;
#endif
#define MAX(a, b) ((a) > (b) ? (a) : (b))

/* BULLET_BOMB's onUpdate. The red channel `r` is a variable, shown by the ROM
 * (owner ruling of 2026-12-09 on the blanket-instruction items,
 * notes/BLANKET_REVISIT.md; the measurement is in notes/matching/bullet.md). */
static s32 bulletBombUpdate(Bullet *b) {
    Vec3f d1;
    Vec3f d2;
    f32 dist1;
    f32 dist2;
    s16 r;
    s16 g;
    s16 bl;

    if (b->act.timer <= gBombBlastFrames) {
        if (b->act.timer == gBombBlastFrames) {
            sfxPlayAt(0x63, &b->act.pos, 0xFF, 0x80);
            quakeStartAt(&b->act.pos, 0x32, 3000.0f, 0.0f, 1, 6);
            b->act.scale.x = b->act.scale.y = b->act.scale.z = 0.0f;
            b->act.model = gExplosionModel;
            b->act.flags &= ~(ACTOR_FLAG_GRAVITY | ACTOR_FLAG_HIT_ACTORS | ACTOR_FLAG_HIT_WORLD);
        }
        if (gBombBlastFrames / 2.0f < b->act.timer) {
            if (gBombBlastFrames * 7.0f / 8.0f < b->act.timer) {
                r = 0xFF;
                g = 0xFF;
                bl = 0xFF;
            } else {
                r = 0xFF;
                g = b->act.timer * 8 / (gBombBlastFrames * 7.0f) * 255.0f;
                bl = (b->act.timer - gBombBlastFrames / 2.0f) * 16.0f / (gBombBlastFrames * 7.0f) * 255.0f;
            }
            screenFadeSet(r, g, bl, b->act.timer / gBombBlastFrames * 255.0f, -30);
        }
        if (gGameState[0].level == LEVEL_SPACE_BOSS_2) {
            b->act.scale.x += sBombBlastGrow * 2 / (gBombBlastFrames * D_801F1A70 - b->act.timer);
            b->act.timer--;
        } else {
            b->act.scale.x += sBombBlastGrow / (gBombBlastFrames * D_801F1A70 - b->act.timer);
        }
        b->act.scale.y = b->act.scale.x * 0.9;
        b->act.scale.z = b->act.scale.x;
        b->act.alpha = b->act.timer / gBombBlastFrames * 100.0f;
        b->act.rot.y = angleWrap(b->act.rot.y + 0.2);
        eulerToQuat(&b->act.orient, &b->act.rot.x);
        if (gGameState[0].level != LEVEL_SPACE_BOSS_2) {
        d1.x = gPlayerActor.pos.x - b->act.pos.x;
        d1.y = gPlayerActor.pos.y - b->act.pos.y;
        d1.z = gPlayerActor.pos.z - b->act.pos.z;
        dist1 = sqrtf(d1.x * d1.x + d1.z * d1.z);
        d2.x = gBall.pos.x - b->act.pos.x;
        d2.y = gBall.pos.y - b->act.pos.y;
        d2.z = gBall.pos.z - b->act.pos.z;
        dist2 = sqrtf(d2.x * d2.x + d2.z * d2.z);
        if (gPlayer.deathTimer == 0 && dist1 <= b->act.scale.x * sBombBlastReach) {
            if (sBombKillAlpha <= b->act.alpha) {
                playerDie(0);
            }
            vec3AccScaled(&gPlayerActor.vel, &d1, 14.0f / dist1);
            gPlayerActor.vel.y = MAX(5.0f, gPlayerActor.vel.y);
            gPlayerActor.flags |= 0x1002010;
            gPlayerActor.damping = gPlayerDamping;
            gPlayerActor.pos.y += 1.0f;
        }
        if (dist2 <= b->act.scale.x * sBombBlastReach) {
            if (sBombKillAlpha <= b->act.alpha) {
                ballDestroy();
            }
            vec3AccScaled(&gBall.vel, &d2, 7.0f / dist2);
            gBall.vel.y = MAX(5.0f, gBall.vel.y);
        }
        }
    } else {
        b->act.anim->speed = ((D_801F0F0C - b->act.timer) * 0.03 < 0.6) ?
                                  0.6 : (D_801F0F0C - b->act.timer) * 0.03;
        if (nmeAnimPassed(10.0f, &b->act) != 0) {
            sfxPlayAt(0xB6, &b->act.pos, 0xFF, 0x80);
        }
    }
    return 0;
}

static s32 bulletWaterUpdate(Bullet *o) {
    Water *p;

    if (gGameState[0].level == LEVEL_ATLANTIS_BOSS) {
        if (o->act.pos.y < sWaterKillY) {
            o->act.timer = 1;
        }
    }
    for (p = gWaters.sentinel.prev; p != &gWaters.sentinel; p = p->prev) {
        if (waterTestActor(&o->act, p, 0) != 0) {
            return 1;
        }
    }
    return 0;
}

static s32 bulletBubble1Update(Bullet *b) {
    f32 bob;
    f32 s;

    bob = sineWave(12.0f, 0.0f, gModeFrames) / 20.0f;
    if (bob > 0.0f) {
        bob = bob * 1.2;
    }
    b->act.vel.y += bob;
    vec3RotateY(&b->act.vel, &b->act.vel, (f32)(randInt(21) - 10) / 100.0f);
    b->act.vel.x *= gBulletKinds[b->kind].accel + 1.0f;
    b->act.vel.z *= gBulletKinds[b->kind].accel + 1.0f;
    if (b->act.scale.x != sBubble1Scale) {
        s = b->act.col->spheres[0].radius * sBubble1Scale / b->act.col->spheres[0].targetRadius;
        b->act.scale.x = b->act.scale.y = b->act.scale.z = s;
        b->act.shadow->size = b->act.radius * 0.85;
    }
    return 0;
}

/* BULLET_BUBBLE2's onUpdate: a drifting bubble bigger than Glover that takes
 * him in. While one holds him (bit 0 of gPlayer.bubbleFlags) it rises and wanders
 * as bulletBubble1Update's does; otherwise it homes on him, and when his
 * centre is well inside it takes him, unless he knocks it down (state 0x13).
 * Merely touching, the two are drawn together. Above y = 320 it is done
 * (notes/matching/bullet.md). */
static s32 bulletBubble2Update(Bullet *b) {
    Vec3f d;
    f32 bob;
    f32 s;
    f32 dist;

    b->act.alpha = 100;
    if (gPlayer.bubbleFlags & 1) {
        b->target = NULL;
        bob = sineWave(12.0f, 0.0f, gModeFrames) / 10.0f;
        if (bob > 0.0f) {
            bob = bob * 2.5;
        }
        b->act.vel.y += bob;
        if (sqrtf(b->act.vel.x * b->act.vel.x + b->act.vel.z * b->act.vel.z) == 0.0f) {
            b->act.vel.x = 0.1f;
        }
        vec3RotateY(&b->act.vel, &b->act.vel, (f32)(randInt(21) - 10) / 100.0f);
        b->act.vel.x *= gBulletKinds[b->kind].accel + 1.0f;
        b->act.vel.z *= gBulletKinds[b->kind].accel + 1.0f;
    } else {
        b->target = &gPlayerActor;
    }
    if (b->act.pos.y > 320.0f) {
        return 1;
    }
    if (b->act.scale.x != sBubble2Scale) {
        s = b->act.col->spheres[0].radius * sBubble2Scale / b->act.col->spheres[0].targetRadius;
        b->act.scale.x = b->act.scale.y = b->act.scale.z = s;
        b->act.shadow->size = b->act.radius * 0.85;
    }
    if (b->act.stats->squash.f < sBubble2MinSquash) {
        b->act.stats->squash.f = sBubble2MinSquash;
    }
    if (b->act.radius > gPlayerActor.radius && !(gPlayer.bubbleFlags & 1)) {
        dist = vec3Dist(&b->act.pos, &gPlayerActor.pos);
        if (dist < b->act.radius - gPlayerActor.radius / 2.0f) {
            b->target = NULL;
            if (b->act.col->contactFlags != 0) {
                b->act.vel.y = b->act.pos.y - b->act.prevPos.y;
            }
            gPlayer.blendTimer = 2;
            gPlayer.bubbleFlags |= 1;
            if (b->homing & 2) {
                b->homing &= ~2;
                b->act.vel.y = 0.0f;
            }
            vecXZCombine(&b->act.vel, &b->act.vel, 0.9f, &gPlayerActor.vel, 0.1f);
            actorConfineToSphere(&gPlayerActor, &b->act.pos, b->act.radius);
            if (gPlayerActor.col->onGround != 0) {
                vecXZCopy(&gPlayerActor.vel, &b->act.vel);
                gPlayerActor.vel.x *= 0.6;
                gPlayerActor.vel.z *= 0.6;
                gPlayerActor.vel.y = b->act.vel.y;
            }
            if (gPlayerActor.stats->state == PLAYER_STATE_POUND_LAND && gPlayer.stateFrames == 1) {
                actorSquash(&b->act, &gUpAxisAngle.xyz, 3.0f, b->act.beh->squashMax);
                b->act.stats->squashFrame = b->act.beh->squashFreq * -3.141592654 / 10.0;
                b->act.alpha = 200;
                b->act.flags |= ACTOR_FLAG_NO_SPEED_CAP;
                b->act.vel.y -= 5.0f;
                if (--b->act.stats->health == 0) {
                    b->act.timer = 1;
                }
            } else if (!(b->act.flags & ACTOR_FLAG_NO_SPEED_CAP) || b->act.vel.y >= -0.5) {
                b->act.flags &= ~ACTOR_FLAG_NO_SPEED_CAP;
                bob = sineWave(12.0f, 0.0f, gModeFrames) / 10.0f;
                if (bob > 0.0f) {
                    bob = bob * 2.5;
                }
                b->act.vel.y += bob;
            }
        } else if (dist < b->act.radius + gPlayerActor.radius) {
            if (gPlayerActor.stats->state == PLAYER_STATE_POUND || gPlayerActor.stats->state == PLAYER_STATE_POUND_LAND) {
                gPlayer.bubbleFlags |= 1;
            }
            if (gBall.owner == &gPlayerActor && gPlayer.letGoFrames == 0) {
                playerSetState(9);
            }
            d.x = gPlayerActor.pos.x - b->act.pos.x;
            d.y = gPlayerActor.pos.y - b->act.pos.y;
            d.z = gPlayerActor.pos.z - b->act.pos.z;
            vec3Normalize(&d);
            d.x *= 1.5;
            d.y *= 1.5;
            d.z *= 1.5;
            b->act.vel.x = d.x + gPlayerActor.vel.x;
            b->act.vel.y = d.y + gPlayerActor.vel.y;
            b->act.vel.z = d.z + gPlayerActor.vel.z;
            vec3Negate(&d);
            if (gPlayerActor.stats->state == PLAYER_STATE_POUND) {
                gPlayerActor.vel = d;
            } else {
                vecXZAccScaled(&gPlayerActor.vel, &d, 0.2f);
            }
        }
    }
    return 0;
}

/* vel's initializer is the twelve bytes at 0x8010B4EC: cc1 puts it in this
 * function's .rdata chunk, ahead of its float pool, and copies it with three
 * lw/sw. While the function was assembly they needed a standalone pragma. */
static s32 bulletStingUpdate(Bullet *b) {
    Vec3f vel = { 0.0f, 4.0f, 0.0f };
    Vec3f pos;

    if (b->act.col->planes[0] != NULL) {
        b->act.vel.x = b->act.vel.y = b->act.vel.z = 0.0f;
        if (!(b->act.flags & ACTOR_FLAG_NO_SPEED_CAP)) {
            b->act.beh->spinDamping = 1.06f;
            b->act.timer = 20;
            b->act.flags |= ACTOR_FLAG_NO_SPEED_CAP;
            b->act.spin.xyz.x = randInt(21) - 10;
            b->act.spin.xyz.y = randInt(21) - 10;
            b->act.spin.xyz.z = randInt(21) - 10;
            vec3Normalize(&b->act.spin.xyz);
            b->act.spin.w = 0.2f;
        } else {
            b->act.spin.w = -b->act.spin.w;
        }
        vel.x = randInt(5) - 2;
        vel.z = randInt(5) - 2;
        vel.y = 6.0f;
        pos.x = 0.0f;
        pos.y = 0.0f;
        pos.z = 9.0f;
        vec3RotateQuat(&pos, &pos, &b->act.orient);
        pos.x += b->act.pos.x;
        pos.y += b->act.pos.y;
        pos.z += b->act.pos.z;
        pclSpawn(PCL_SMK, &pos, &vel, 0, 0);
    } else {
        vel = b->act.vel;
        vel.x = vel.x * 0.7;
        vel.y = vel.y * 0.7;
        vel.z = vel.z * 0.7;
        pclSpawn(PCL_SMK, &b->act.pos, &vel, 0, 0);
    }
    return 0;
}

/* The bullets' frame: for each bullet its sound, its kind's onUpdate (non-zero
 * ends it), the water it is in, its life (act.timer counts down to onEnd, the
 * kind's endPtcl and removal), its move (actorUpdate), what it touches (the
 * actor actorUpdate left in act.owner, Glover or the ball, by flags), its
 * sprites, its trail (trailPtcl) and its homing on `target`
 * (notes/matching/bullet.md). */
void bulletUpdateAll(void) {
    Vec3f d;
    Bullet *b;
    Bullet *next;
    Water *p;
    Actor *held;
    Pcl *o;
    s32 i;
    f32 turn;
    f32 speed;
    f32 want;
    f32 cur;
    f32 diff;
    f32 t;
    f32 stop;

    for (b = gBullets.sentinel.prev; b != &gBullets.sentinel; b = next) {
        next = b->prev;
        if (b->sfx.level != 0) {
            sfxSlotUpdate(&b->sfx);
        }
        if (gBulletKinds[b->kind].onUpdate != NULL) {
            if (gBulletKinds[b->kind].onUpdate(b) != 0) {
                b->act.timer = 1;
            }
        }
        if (b->act.flags & 0x200000) {
            b->act.stats->waterState = WATER_OUT;
            for (p = gWaters.sentinel.prev; p != &gWaters.sentinel; p = p->prev) {
                if (boxContains(&p->box, &b->act.pos) != 0) {
                    waterTestActor(&b->act, p, 1);
                }
            }
        }
        if (b->act.timer > 0) {
            b->act.timer--;
            if (b->act.timer <= 0) {
                if (gBulletKinds[b->kind].onEnd != NULL) {
                    gBulletKinds[b->kind].onEnd(&b->act);
                }
                if (gBulletKinds[b->kind].endPtcl != 0x18) {
                    pclSpawn(gBulletKinds[b->kind].endPtcl, &b->act.pos, &gVec3Zero, 0, 0);
                }
                bulletFree(b);
                continue;
            }
        }
        if (b->act.model == NULL && b->sub[0].pic == NULL) {
            if (gBulletKinds[b->kind].onEnd != NULL) {
                gBulletKinds[b->kind].onEnd(&b->act);
            }
            bulletFree(b);
            continue;
        }
        held = b->act.owner;
        b->act.flags &= ~(ACTOR_FLAG_TOUCHED_BALL | ACTOR_FLAG_TOUCHED_PLAYER);
        actorUpdate(&b->act);
        if (held != b->act.owner) {
            bulletHit(b, b->act.owner);
            continue;
        }
        if (gGameState[0].level != LEVEL_SPACE_BOSS_2 && !(b->act.flags & ACTOR_FLAG_HIT_ACTORS)) {
            if (b->act.flags & ACTOR_FLAG_HURTS_PLAYER) {
                if (vec3DistSq(&gPlayerActor.pos, &b->act.pos) <=
                    (gPlayerActor.radius + b->act.radius) * (gPlayerActor.radius + b->act.radius)) {
                    if (b->homing & 0x10) {
                        gPlayer.unk560 = 40;
                    }
                    playerDamage(0, 1);
                    if (b->kind == BULLET_MISSILE) {
                        b->act.timer = 1;
                    }
                }
            }
            if (b->act.flags & (ACTOR_FLAG_HITS_BALL | ACTOR_FLAG_BURSTS_BALL)) {
                if (vec3DistSq(&gBall.pos, &b->act.pos) <=
                    (gPlayerActor.radius + b->act.radius) * (gBall.radius + b->act.radius)) {
                    if (b->act.flags & ACTOR_FLAG_BURSTS_BALL) {
                        ballDestroy();
                    } else {
                        ballHit();
                    }
                }
            }
        }
        for (i = 0; i < gBulletKinds[b->kind].count; i++) {
            b->sub[i].pos = b->act.pos;
        }
        if (b->act.liveState == 0) {
            bulletFree(b);
            continue;
        }
        b->age++;
        if (gBulletKinds[b->kind].trailPtcl != 0x18) {
            o = pclSpawn(gBulletKinds[b->kind].trailPtcl, &b->act.prevPos, &gVec3Zero, 0, 0);
            if (o != NULL) {
                o->spr.r = gBulletPalette[b->effect + 1].r2;
                o->spr.g = gBulletPalette[b->effect + 1].g2;
                o->spr.b = gBulletPalette[b->effect + 1].b2;
                if (b->kind == BULLET_MISSILE) {
                    o->spr.scaleX = o->spr.scaleX * 5;
                    o->spr.scaleY = o->spr.scaleY * 5;
                    o->spr.anim.desc.scaleStart = o->spr.anim.desc.scaleStart * 5;
                    o->spr.anim.desc.scaleEnd = o->spr.anim.desc.scaleEnd * 5;
                }
            }
        }
        if (b->homing & 8) {
            bulletFindTarget(b, &b->act.pos);
        }
        if (b->kind == 2) {
            d.x = 4.0f;
            d.z = 0.0f;
            d.y = 0.0f;
            vec3RotateY(&d, &d, randInt(7));
            pclSpawnShort(PCL_FARDUS, &b->act.prevPos, &d, b->castKind);
        }
        if (b->target == NULL) {
            continue;
        }
        if (b->kind == 0x1D) {
            d.x = ((Vec3f *)b->target)->x - b->act.pos.x;
            d.y = ((Vec3f *)b->target)->y - b->act.pos.y;
            d.z = ((Vec3f *)b->target)->z - b->act.pos.z;
        } else {
            d.x = b->target->pos.x - b->act.pos.x;
            d.y = b->target->pos.y - b->act.pos.y;
            d.z = b->target->pos.z - b->act.pos.z;
        }
        if (b->kind == BULLET_MISSILE) {
            d.y += 150.0f;
        } else if (b->kind == BULLET_BOLT) {
            d.y += 150.0f;
        }
        if (!(b->act.flags & ACTOR_FLAG_HIT_ACTORS) && b->age > gBulletKinds[b->kind].minHitAge &&
            d.x * d.x + d.y * d.y + d.z * d.z <=
                (b->target->radius + b->act.radius) * (b->target->radius + b->act.radius)) {
            bulletHit(b, b->target);
            continue;
        }
        if (b->age < -gBulletKinds[b->kind].minHitAge) {
            continue;
        }
        if (gBulletKinds[b->kind].fireFlags & 0x20) {
            vec3Normalize(&d);
            vec3AccScaled(&b->act.vel, &d, gBulletKinds[b->kind].accel);
            continue;
        }
        if (gBulletKinds[b->kind].fireFlags & 0x10) {
            turn = gBulletKinds[b->kind].turnRate * b->age;
        } else {
            turn = gBulletKinds[b->kind].turnRate;
        }
        t = b->act.vel.x * b->act.vel.x + b->act.vel.z * b->act.vel.z;
        speed = sqrtf(t);
        want = angleWrap(atan2Table(d.x, d.z));
        if (speed != 0.0f) {
            b->act.vel.x *= 1.0f / speed;
            b->act.vel.z *= 1.0f / speed;
            cur = angleWrap(atan2Table(b->act.vel.x, b->act.vel.z));
        } else {
            cur = want;
        }
        diff = angleDiff(cur, want);
        if (diff > 0.0f) {
            cur = angleWrap(cur - MIN(turn, diff));
        } else if (diff < 0.0f) {
            cur = angleWrap(cur + MIN(turn, -diff));
        }
        b->act.vel.x = sinf(cur);
        b->act.vel.z = cosf(cur);
        stop = (gBulletKinds[b->kind].accel + ABS(b->act.vel.y)) * b->act.vel.y;
        t = gBulletKinds[b->kind].accel;
        stop = stop / (t * 2.0f);
        if (stop < d.y) {
            turn = t;
        } else {
            turn = -t;
        }
        if (b->age >= 0) {
            b->act.vel.y += turn;
            b->act.vel.x *= speed + gBulletKinds[b->kind].accel;
            b->act.vel.z *= speed + gBulletKinds[b->kind].accel;
        }
    }
}

/* A bullet reaching t: hurts Glover or the ball by its flags, runs the kind's
 * onEnd, applies its effect (nmeAddEffectTime, gloverAddEffectTime, a
 * power-up) and frees it (notes/matching/bullet.md). */
static void bulletHit(Bullet *b, Actor *t) {
    Footprint *p;

    if (t == &gPlayerActor) {
        if (b->act.flags & ACTOR_FLAG_HURTS_PLAYER) {
            if (b->kind == BULLET_MISSILE) {
                b->act.timer = 1;
                quakeStart(10, 50, 25, 1, 2);
            } else if (b->kind == BULLET_BOLT) {
                if (gSpaceShield != 0) {
                    sfxPlayAt(0x58, &b->act.pos, 70, 250);
                    vec3Negate(&b->act.vel);
                    b->target = NULL;
                    p = jalloc(sizeof(Footprint), 1, "Footprint");
                    footprintInit(p, &b->act.pos, NULL, 5.0f, 8.0f, gTexBlastRing, 5, 0x800);
                    p->alpha = 150;
                    p->plat = NULL;
                    p->size = 0.0f;
                    p->alphaTo = 0;
                    p->alphaStep = (f32)p->alpha / 8.0;
                    p->normal.x = 0.0f;
                    p->normal.y = 0.0f;
                    p->normal.z = -1.0f;
                    vec3RotateQuat(&p->normal, &p->normal, &gPlayerActor.orient);
                    footprintLink(p);
                    if (gFgObjs[0] != NULL) {
                        gFgObjs[0]->alpha = 200;
                    }
                    return;
                } else {
                    b->act.timer = 1;
                    b->act.vel.x = b->act.vel.y = b->act.vel.z = 0.0f;
                    quakeStart(10, 50, 25, 1, 2);
                }
            }
            playerDamage(0, 1);
        }
    } else if (t == &gBall) {
        if (b->act.flags & ACTOR_FLAG_BURSTS_BALL) {
            ballDestroy();
        } else if (b->act.flags & ACTOR_FLAG_HITS_BALL) {
            ballHit();
        }
    }
    if (gBulletKinds[b->kind].onEnd != NULL) {
        gBulletKinds[b->kind].onEnd(&b->act);
    }
    switch (b->effect) {
    case NME_EFFECT_SHRINK:
        if (t->stats != NULL && t->stats->enemyIndex != -1) {
            nmeAddEffectTime(t, NME_EFFECT_SHRINK, 50);
        } else if (t == &gPlayerActor) {
            gloverAddEffectTime(b->effect);
        }
        break;
    case NME_EFFECT_STUN:
    case NME_EFFECT_FROG:
        if (t->stats != NULL && t->stats->enemyIndex != -1) {
            nmeAddEffectTime(t, b->effect, sEffectTime);
        } else if (t == &gPlayerActor) {
            gloverAddEffectTime(b->effect);
        }
        break;
    case 15:
        break;
    default:
        if (t != &gBall || gBallInactive == 0) {
            powerUpStart(b->effect, b->effectTime);
        }
        break;
    }
    if (b->kind != BULLET_BUBBLE2) {
        bulletFree(b);
    }
}

/* Picks the bullet's target. For a kind-0x1D bullet unk164 ends up holding a
 * POSITION, not an actor: the nearest enemy's is turned into &actor->unk34
 * (`addiu 0x34` on the stored pointer at 0x801ADCDC) and a group element's
 * &spr.unk0C is stored as is (0x801ADD44). */
static void bulletFindTarget(Bullet *b, Vec3f *pos) {
    f32 best;
    f32 d;
    s32 i;
    GaribGp *g;
    Garib *p;

    if (b->homing & 1) {
        b->target = &gBall;
    } else if (b->homing & 2) {
        if (b->kind != BULLET_MISSILE || b->age == 0) {
            b->target = &gPlayerActor;
        }
    } else if (b->homing & 4) {
        best = 1000000000.0f;
        b->target = NULL;
        for (i = 0; i < gNmeCount; i++) {
            if ((gNmes[i].actor.kind < NME_BRUNDLE && b->kind != 0x1D) ||
                (b->kind == 0x1D && gNmes[i].actor.radius <= gPlayerSquash[0])) {
                if (gNmes[i].actor.liveState != 0 && gNmes[i].actor.liveState != 2 &&
                    gNmes[i].ai.effectTime[NME_EFFECT_STUN] == 0 && gNmes[i].ai.effectTime[NME_EFFECT_FROG] == 0) {
                    d = vec3DistSq(&gNmes[i].actor.pos, &gPlayerActor.pos);
                    if (d < best) {
                        best = d;
                        b->target = &gNmes[i].actor;
                    }
                }
            }
        }
        if (b->kind == 0x1D) {
            if ((gTongueOutFrames * gBulletKinds[29].maxSpeed) * (gTongueOutFrames * gBulletKinds[29].maxSpeed) < best) {
                b->target = NULL;
            } else {
                b->target = (Actor *)&b->target->pos;
            }
            for (g = gGaribGpList.sentinel.next; g != &gGaribGpList.sentinel; g = g->next) {
                for (p = g->list.sentinel.next; p != &g->list.sentinel; p = p->next) {
                    if (p->state != GARIB_HIDDEN) {
                        d = vec3DistSq(&p->spr.pos, &gPlayerActor.pos);
                        if (d < best) {
                            best = d;
                            b->target = (Actor *)&p->spr.pos;
                        }
                    }
                }
            }
            if ((gTongueOutFrames * gBulletKinds[29].maxSpeed) * (gTongueOutFrames * gBulletKinds[29].maxSpeed) < best) {
                b->target = NULL;
            }
        }
    }
}

/* Adds delta to effect timer `effect` of the enemy whose actor is t, with the
 * per-effect special cases: NME_EFFECT_STUN stops its sounds; NME_EFFECT_FROG
 * on kloset and robot, and in level 0x17, restores a sphere's radius and
 * clears the timer instead (notes/matching/bullet.md). */
void nmeAddEffectTime(Actor *t, s16 effect, s16 delta) {
    s32 i;

    if (t->kind != NME_HUBCHICKEN) {
        gNmes[t->stats->enemyIndex].ai.effectTime[effect] += delta;
        switch (effect) {
        case NME_EFFECT_FROG:
            if (gGameState[0].level == LEVEL_PIRATES_BOSS) {
                if (t->kind == NME_SPANK) {
                    t->col->spheres[7].targetRadius = t->beh->sphereRadius;
                    gNmes[t->stats->enemyIndex].ai.effectTime[effect] = 0;
                } else if (gNmes[1].ai.effectTime[NME_EFFECT_FROG] == 0 && gNmes[2].ai.effectTime[NME_EFFECT_FROG] == 0) {
                    gNmes[0].actor.col->spheres[7].targetRadius = gNmes[0].actor.beh->sphereRadius;
                    gNmes[0].ai.effectTime[NME_EFFECT_FROG] = 0;
                } else {
                    gNmes[t->stats->enemyIndex].ai.effectTime[effect] = 50;
                }
            } else if (t->kind == NME_KLOSET || t->kind == NME_ROBOT) {
                t->col->spheres[0].targetRadius = t->beh->sphereRadius;
                gNmes[t->stats->enemyIndex].ai.effectTime[effect] = 0;
            }
            break;
        case NME_EFFECT_STUN:
            for (i = 0; i < 2; i++) {
                if (gNmes[t->stats->enemyIndex].sfx[i].handle != 0) {
                    sfxSlotStop(&gNmes[t->stats->enemyIndex].sfx[i]);
                }
            }
            break;
        case NME_EFFECT_SHRINK:
            break;
        }
    }
}

/* The i == 4 test is spelled inverted -- `if (i != 4) { table } else { call }`
 * -- because the ROM reaches the call arm by a TAKEN branch and falls through
 * into the table arm with an explicit `j` past it. The natural
 * `if (i == 4) { call } else { table }` puts the table store into a `bnel`
 * annulled slot instead: 57/65, same length and same multiset. */
void gloverAddEffectTime(s16 effect) {
    s32 i;

    gPlayer.unk540[effect] += sEffectTime;
    if (effect == 2) {
        if (gBall.owner == &gPlayerActor) {
            playerSetState(9);
            gPlayer.letGoFrames = 0;
            gBall.owner = NULL;
        }
        for (i = 0; i < 15; i++) {
            if (gPlayerStats[i + 5] >= 41) {
                if (i < 7 || i > 12) {
                    if (i != 4) {
                        gPlayerStats[i + 5] = 40;
                    } else {
                        powerUpEnd(POWERUP_HERCULES);
                        gPlayer.squashStep = 0;
                    }
                }
            }
        }
    }
}

/* An enemy's effect timer reached zero: NME_EFFECT_STUN restarts its sounds,
 * NME_EFFECT_SHRINK kills it. The empty third case is recovered from the
 * ROM's case tree, its value is not (notes/matching/bullet.md). */
void nmeEffectEnd(Nme *o, s16 effect) {
    s32 i;

    switch (effect) {
    case NME_EFFECT_STUN:
        if (gNmes[o->actor.stats->enemyIndex].actor.kind != NME_FRANKIE) {
            for (i = 0; i < 2; i++) {
                if (gNmes[o->actor.stats->enemyIndex].sfx[i].vol != 0) {
                    sfxSlotStart(&gNmes[o->actor.stats->enemyIndex].sfx[i],
                                  gNmes[o->actor.stats->enemyIndex].sfx[i].sound,
                                  gNmes[o->actor.stats->enemyIndex].sfx[i].vol,
                                  gNmes[o->actor.stats->enemyIndex].sfx[i].pos,
                                  gNmes[o->actor.stats->enemyIndex].sfx[i].pitch);
                }
            }
        }
        break;
    case NME_EFFECT_SHRINK:
        nmeKill(&gNmes[o->actor.stats->enemyIndex]);
        break;
    case NME_EFFECT_FROG:
        break;
    }
}

/* The parameter really is s16 here -- the ROM sign-extends it with sll/sra
 * before the compare. Contrast waterFind, where an s16 parameter is
 * excluded because the sign extension would steal a delay slot. */
void gloverEffectEnd(s16 effect) {
    if (effect == 2) {
        if (gPlayer.otherGlove != 0) {
            playerRestoreGlove();
        }
    }
}

/* n->unk164 is loaded once and compared against both addresses, which are
 * hoisted into $s4/$s3 because the loop contains a call. */
void bulletFreeHoming(void) {
    Bullet *n;
    Bullet *next;

    for (n = gBullets.sentinel.prev; n != &gBullets.sentinel; n = next) {
        next = n->prev;
        if (n->target == &gPlayerActor || n->target == &gBall ||
            gGameState[0].level == LEVEL_PREHIST_BOSS) {
            bulletFree(n);
        }
    }
}

/* A particle of kind `kind` with a short life, sunk by 5. arg3 is not read,
 * but all four callers load it (notes/matching/bullet.md). */
void pclSpawnShort(s16 kind, Vec3f *pos, Vec3f *vel, s32 arg3) {
    Pcl *p = pclSpawn(kind, pos, vel, 0, 0);

    if (p != NULL) {
        p->spr.anim.life = 0xF;
        p->spr.anim.desc.life = 0xF;
        p->act.flags = p->act.flags | ACTOR_FLAG_GRAVITY;
        p->act.pos.y = p->act.pos.y - 5.0f;
    }
}

void bulletFlash(Vec3f *pos) {
    Pcl *p;

    p = pclSpawn(PCL_SFAIR, pos, &gVec3Zero, 0, 0);
    if (p != NULL) {
        p->spr.r = 0;
        p->spr.g = 0xA0;
        p->spr.b = 0xFF;
        p->spr.scaleX = p->spr.scaleX * 4;
        p->spr.scaleY = p->spr.scaleY * 4;
        p->spr.anim.desc.scaleEnd = p->spr.anim.desc.scaleEnd * 0.5;
        p->spr.anim.desc.mode = SPR_ANIM_STILL;
        p->act.timer = 12;
        p->life = 12;
        p->spr.anim.life = 6;
        p->spr.anim.desc.life = 6;
        p->spr.anim.desc.scaleStart = p->spr.anim.desc.scaleStart * 4;
    }
    p = pclSpawn(PCL_FARDUS4, pos, &gVec3Zero, &p->spr, 0);
    if (p != NULL) {
        p->spr.scaleX = p->spr.scaleX * 4;
        p->spr.scaleY = p->spr.scaleY * 4;
        p->spr.anim.desc.scaleEnd = p->spr.anim.desc.scaleEnd * 0.5;
        p->spr.anim.desc.mode = SPR_ANIM_STILL;
        p->act.timer = 12;
        p->life = 12;
        p->spr.anim.life = 6;
        p->spr.anim.desc.life = 6;
        p->spr.anim.desc.scaleStart = p->spr.anim.desc.scaleStart * 4;
    }
}

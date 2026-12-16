/*
 * landload.c: the level ("landscape") script loader. landLoad reads the
 * level's script one 16-bit opcode at a time (enum LandOp below) until
 * LAND_OP_END, offering each to the handlers in turn: landOpScenery (sounds,
 * hints, lights, starts, fog, actors, wind, water, backdrops), landOpCameo,
 * landOpPuzzle, landOpGarib, the platform handlers landOpPlatMvSpn,
 * landOpPlatAttach, landOpPlatOrbit, landOpPlatSpin, landOpPlatPath,
 * landOpPlatProps and landOpPlatRow, and its own cases (platforms, vents,
 * enemies). Afterwards it gives the actors their collision planes, marks the
 * platforms nothing moves as static, and settles the pickups, garib groups
 * and hints on the ground.
 *
 * Entry points: landLoad (flow's level set-up), landRead (also nmeai.c),
 * platAddPathPoint and platPlace (also levplat.c).
 * notes/subsystems/world.md has the life cycle; notes/matching/landload.md
 * the measurements behind the spellings.
 */
#include "common.h"
#include "types.h"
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
#include "game.h"
#include "jalloc.h"
#include "landload.h"
#include "light.h"
#include "main.h"
#include "maths.h"
#include "menu.h"
#include "nme.h"
#include "nmeai.h"
#include "objbank.h"
#include "particle.h"
#include "platform.h"
#include "player.h"
#include "puzzle.h"
#include "records.h"
#include "savegame.h"
#include "screen.h"
#include "shadow.h"
#include "sound.h"
#include "spike.h"
#include "texbank.h"
#include "text.h"
#include "water.h"
#include "wind.h"
#include "worldobj.h"

/* The level script's opcodes: a 16-bit opcode, then its operands, read with
 * landRead until LAND_OP_END. Names are the script's own keywords where its
 * warnings give one (AND, OR, NUMTIMES, ANY, POINTS, PARENTTAG, TELEPORT,
 * ORBITPAUSE, ORBITFLIP, SPINPAUSE, SPINFLIP, LOOKATHAND, LOOKATBALL,
 * LOOKATPOINT, GOFORWARDS), otherwise what the handler builds or sets.
 * 0x80, 0x81 (two spin set-ups with limits), 0xB3, 0xB4 and 0xBA stay
 * numbers. A platform opcode works on the current platform, the last made
 * by LAND_OP_PLATFORM or LAND_OP_NULL_PLATFORM. */
/* A CONDITION's script type is its kind (enum CondKind) plus LAND_COND_BASE,
 * an ACTION's its kind (enum ActionKind) plus LAND_ACTION_BASE. */
#define LAND_COND_BASE   9
#define LAND_ACTION_BASE 0x2D

enum LandOp {
    /* landOpScenery */
    LAND_OP_PLAYER_START     = 0x01,
    LAND_OP_BALL_START       = 0x02,
    LAND_OP_CAMERA_START     = 0x03,
    /* landOpPuzzle */
    LAND_OP_PUZZLE           = 0x04,
    LAND_OP_AND              = 0x05,
    LAND_OP_OR               = 0x06,
    LAND_OP_NUMTIMES         = 0x07,
    LAND_OP_ANY              = 0x08,
    /* landOpPlatMvSpn: the PlatMvSpn couplings */
    LAND_OP_MVSPN_TURN_VEL   = 0x58,
    LAND_OP_MVSPN_MOVE_SPIN  = 0x59,
    LAND_OP_MVSPN_TURN_SPIN  = 0x5A,
    LAND_OP_PUSH             = 0x5B, /* "Plat_Push" */
    LAND_OP_ADVANCE          = 0x5C, /* run the last platform or vent n frames ahead */
    LAND_OP_NULL_PLATFORM    = 0x5D, /* a "Platform" with no model */
    LAND_OP_LOOKATPOINT      = 0x5E,
    LAND_OP_GOFORWARDS       = 0x5F,
    LAND_OP_LOOKATHAND       = 0x60,
    LAND_OP_LOOKATBALL       = 0x61,
    LAND_OP_PLATFORM         = 0x62, /* a "Platform" with a model */
    LAND_OP_REST             = 0x63, /* "Plat_Rest" */
    LAND_OP_INTANGIBLE       = 0x64,
    LAND_OP_DEST             = 0x65, /* "Plat_Dest" */
    LAND_OP_PATH_REVERSES    = 0x66,
    LAND_OP_CRUMB            = 0x67, /* "Plat_Crumb" */
    LAND_OP_CARRY            = 0x68, /* Plat.carry, PLAT_FLAG_CARRIES */
    LAND_OP_CATAPULT         = 0x69, /* "Plat_Cat" */
    LAND_OP_SURFACE          = 0x6A, /* every collision plane's surface kind */
    LAND_OP_POINT            = 0x6B, /* a "Path_Point" (POINTS) */
    LAND_OP_MAX_SPEED        = 0x6C,
    LAND_OP_PATH_ACCEL       = 0x6D,
    LAND_OP_BOUNCE           = 0x6E, /* Plat.bounceAxes and bounce (the factor) */
    LAND_OP_ID               = 0x6F,
    LAND_OP_SPRING           = 0x70, /* a spin with a spring back to rest, and a "Blur" */
    LAND_OP_PARENTTAG        = 0x71,
    LAND_OP_CONF             = 0x72, /* "Plat_Conf" */
    LAND_OP_MVSPN_STAND_VEL  = 0x73,
    LAND_OP_MVSPN_VEL_BIAS   = 0x74,
    LAND_OP_ORBIT            = 0x75, /* "Plat_Orbit" */
    LAND_OP_ORBITPAUSE       = 0x76,
    LAND_OP_ORBITFLIP        = 0x77,
    LAND_OP_SPIN_SNAPS       = 0x78,
    LAND_OP_SCALE            = 0x79,
    LAND_OP_STR              = 0x7A, /* "Plat_Str" */
    LAND_OP_SPIN_WITH_PARENT = 0x7B,
    LAND_OP_SPINPAUSE        = 0x7C,
    LAND_OP_SPINFLIP         = 0x7D,
    LAND_OP_SPIN_LIMIT       = 0x7E,
    LAND_OP_SPIN             = 0x7F, /* "Plat_Spin": an axis, an angle and a speed */
    LAND_OP_SPIKE            = 0x82, /* "spike" */
    LAND_OP_NME              = 0x83, /* an enemy (nmeCreate) */
    LAND_OP_NME_START        = 0x84,
    LAND_OP_GARIB_GROUP      = 0x85, /* "GaribGp%d" */
    LAND_OP_GARIB            = 0x86, /* "Garib" */
    LAND_OP_PICKUP           = 0x87, /* a "Collect" (collectNew) */
    LAND_OP_TELEPORT         = 0x89, /* "Plat_Tele" */
    LAND_OP_FAN              = 0x8A, /* "Plat_Fan" */
    LAND_OP_MAGNET           = 0x8B, /* "Plat_Magnet" */
    LAND_OP_WIND             = 0x8C, /* "Wind" */
    LAND_OP_ROPE             = 0x8D, /* a row of "Rope_Plat" */
    LAND_OP_HARMFUL          = 0x8E,
    LAND_OP_ORBIT_RING       = 0x8F, /* a ring of "Orbit_Plat" */
    LAND_OP_SINE_ROW         = 0x90, /* a row of "Sine_Plat" */
    LAND_OP_BKG_ACTOR        = 0x91, /* "Bkg_Actor" */
    LAND_OP_LAND_ACTOR       = 0x92, /* "Land_Actor" */
    LAND_OP_ACTOR_ORIENT     = 0x93,
    LAND_OP_ACTOR_SCALE      = 0x94,
    LAND_OP_CONDITION        = 0x95, /* "Condition" (CONDITION) */
    LAND_OP_ACTION           = 0x96, /* "Action" (ACTION) */
    LAND_OP_LIGHT            = 0x97, /* "Light" */
    LAND_OP_AMBIENT_LIGHT    = 0x98,
    LAND_OP_BACKDROP         = 0x99, /* "Backdrop" */
    LAND_OP_NME_NORMAL       = 0x9A, /* nmeAddNormal */
    LAND_OP_NME_CONDITIONAL  = 0x9B, /* nmeAddConditional */
    LAND_OP_NME_ATTACK       = 0x9C, /* nmeAddAttack */
    LAND_OP_FALLS            = 0x9D, /* actor flag 1: platMove drops it under gravity */
    LAND_OP_CARRY_PULL       = 0x9E, /* Plat.carry and pull */
    LAND_OP_SELF_RIGHTING    = 0x9F,
    LAND_OP_WATER            = 0xA0, /* "Water" and its "Wtr_Actor" */
    LAND_OP_NME_BOUNDS       = 0xA1,
    LAND_OP_VENT             = 0xA2, /* "Vent" */
    LAND_OP_VENT_SPAN        = 0xA3,
    LAND_OP_FLOATS           = 0xA4, /* actor flag 0x200000: platWaterUpdate */
    LAND_OP_FOG              = 0xA5,
    LAND_OP_POSITION         = 0xA6,
    LAND_OP_START_STOP       = 0xA7,
    LAND_OP_EXIT             = 0xA8, /* Plat.exitKind */
    LAND_OP_GRAVITY          = 0xA9,
    LAND_OP_CAMEO            = 0xAA, /* "Cameo" */
    LAND_OP_CAMEO_INST       = 0xAB, /* "CameoInst" */
    LAND_OP_BUZZER           = 0xB5, /* "Buzzer" */
    LAND_OP_BUZZER_SPAN      = 0xB6,
    LAND_OP_PLANE_LIFT       = 0xB7, /* the height platSetupPlanes lifts the planes by */
    LAND_OP_NOT_STATIC       = 0xB8,
    LAND_OP_CAMERA_PASSES    = 0xB9, /* actor flag 0x20000000: the camera is not collided with it */
    LAND_OP_TIP              = 0xBB, /* "tip" */
    LAND_OP_BKG_ACTOR_ANIM   = 0xBC, /* an animated "Bkg_Actor" */
    LAND_OP_AMBSND           = 0xBD,
    LAND_OP_AMBSND_AT        = 0xBE,
    LAND_OP_CAM_SPHERE       = 0xBF, /* "CamColSph" */
    LAND_OP_ANIM             = 0xC0, /* "PlatAnim" */
    LAND_OP_SOUND            = 0xC1,
    LAND_OP_POINT_SOUND      = 0xC2,
    LAND_OP_SPIN_SOUND       = 0xC3,
    LAND_OP_ORBIT_SOUND      = 0xC4,
    LAND_OP_SPIN_STOP_SOUND  = 0xC5,
    LAND_OP_ORBIT_STOP_SOUND = 0xC6,
    LAND_OP_CRUMB_SOUND      = 0xC7,
    LAND_OP_DEST_SOUND       = 0xC8,
    LAND_OP_END              = 0x7D00
};

/* A collision plane as far as this file reaches into it: the surface kind
 * at +0x74 (collide.c's ObjPlane, `surf`). */
typedef struct ObjPlane { Vec3f n; f32 d; u8 pad10[0x64]; u8 surf; u8 pad75[3]; } PolyInfo;

/* The level's "Buzzer" (0x80 bytes) as the loader fills it: worldobj.c's
 * BuzzerNode, in this file's own view (its halfwords' signedness differs). */
typedef struct Buzzer {
    /* 0x00 */ u8    pad00[0x8];
    /* 0x08 */ Vec3f unk08;
    /* 0x14 */ Vec3f unk14;
    /* 0x20 */ Plat *unk20;
    /* 0x24 */ Plat *unk24;
    /* 0x28 */ u16   unk28;
    /* 0x2A */ u16   unk2A;
    /* 0x2C */ u8    unk2C;
    /* 0x2D */ u8    unk2D;
    /* 0x2E */ u8    unk2E;
    /* 0x2F */ u8    unk2F;
    /* 0x30 */ u8    unk30;
    /* 0x31 */ u8    unk31;
    /* 0x32 */ s16   unk32;
    /* 0x34 */ s16   unk34[6];
    /* 0x40 */ s16   unk40[6];
    /* 0x4C */ s16   unk4C;
    /* 0x4E */ u8    pad4E[2];
    /* 0x50 */ f32   unk50;
    /* 0x54 */ f32   unk54;
    /* 0x58 */ SfxSlot unk58;
    /* 0x74 */ Vec3f unk74;
} Buzzer;

extern f32 cosf(f32 a);
extern f32 sinf(f32 a);

extern void ventUpdate(void *arg0);
/* The level's "Vent" (0x70 bytes) as the loader fills it: worldobj.c's
 * VentNode, in this file's own view (its halfwords' signedness differs). */
typedef struct Vent {
    /* 0x00 */ u8    pad00[0x8];
    /* 0x08 */ s16   unk08;
    /* 0x0A */ s16   unk0A;
    /* 0x0C */ u8    unk0C;
    /* 0x0D */ u8    unk0D;
    /* 0x0E */ u8    unk0E;
    /* 0x0F */ u8    unk0F;
    /* 0x10 */ u16   unk10[6];
    /* 0x1C */ s16   unk1C[6];
    /* 0x28 */ u16   unk28;
    /* 0x2A */ u8    pad2A[0x2];
    /* 0x2C */ Vec3f unk2C;
    /* 0x38 */ Vec3f unk38;
    /* 0x44 */ Plat *unk44;
    /* 0x48 */ SfxSlot unk48;
    /* 0x64 */ Vec3f unk64;
} Vent;

/* This object's .bss, in definition order (the header declares none of it):
 * the puzzle, action and condition being built, the garib group, the
 * Plat_Rest count, the next rope id, the model-name buffer the script reads
 * eight bytes into, two more counters. */
static Puzzle *gLandPuzzle;
static Action *gLandAction;
static Condition *gLandCondition;
static GaribGp *gLandGaribGp;
static s16 gLandRestCount; /* a scalar: notes/matching/landload.md */
static s16 gLandRowId;
/* Not static although only this file uses it: a static's alignment would put
 * it at 0x80297C14, the ROM has it on 8 (notes/BSS_ALIGNMENT.md; measured). */
u8 gLandModelName[8];
static s16 gCamColSphCount;
static s16 gLandChainCount;
/* The opcode that made the last object (a platform, a land or background
 * actor, a vent), for the opcodes that modify "the last object". Defined
 * below, the last of this object's .data. */
extern s16 gLandLastOp;

extern s32 sprintf(void *buf, void *fmt, ...);
extern void *memcpy(void *dst, void *src, s32 n);
extern f32   sqrtf(f32);
extern void  blurAdd(Blur *blur);
extern void blurStart(Blur *blur, Vec3f *arg1, Vec3f *arg2, u8 arg3, u8 arg4, u8 arg5, u8 arg6);

static s32 landOpCameo(s16 op, u8 **pp);
static s32 landOpPlatMvSpn(s16 op, u8 **pp, Plat *plat);
static s32 landOpPlatOrbit(s16 op, u8 **pp, Plat *plat);
static s32 landOpPlatSpin(s16 op, u8 **pp, Plat *plat);
static s32 landOpPlatPath(s16 op, u8 **ppArg, Plat *platArg);
static s32 landOpPlatProps(s16 op, u8 **pp, Plat *plat);
static void actorSetSurface(Actor *actor, u8 surf);

/* Declared here without const/size_t: with the standard prototype this cc1
 * expands strlen/memcpy in line, and the ROM calls libc's copies. */
extern s32   strlen(u8 *s);
extern void  ventAdd(Vent *vent);
extern f32 findFloor(void *arg0, void *arg1, void *arg2, void *arg3);

static s32 landOpScenery(s16 op, u8 **pp);
static s32 landOpPuzzle(s16 op, u8 **pp);
static s32 landOpGarib(s16 op, u8 **pp);
static s32 landOpPlatAttach(s16 op, u8 **pp, Plat *plat);
static s32 landOpPlatRow(s16 op, u8 **pp);

extern void    buzzerAdd(Buzzer *arg0);

/* The "$Revision:" pair every game object puts at the head of its .rodata
 * run (rcsid run 35); everything this file emits into .rodata follows it in
 * address order. */
#ident "$Revision: 1.17 $"
#ident "$Revision: 1.49 $"

/* This object's .data, in the ROM's order: the script's player start, the
 * ball's start, the ball's checkpoint position (include/landload.h). */
static Vec3f gPlayerStart = { 0.0f, 0.0f, 0.0f };
Vec3f gBallStart = { 0.0f, 0.0f, 0.0f };
Vec3f gSavedBallPos = { 0.0f, 0.0f, 0.0f };
/* UNKNOWN. A zero word nothing in the ROM references; defined as bytes
 * because gLandVent's address depends on them, the type is not known. */
static u8 D_801EFCE4[4] = { 0, 0, 0, 0 };
/* The level's "Vent", "Cameo" and the actor the level's mesh came from. */
static Vent *gLandVent = NULL;
static Seq *gLandCameo = NULL;
static Actor *gLandActor = NULL;
/* Copied from the level script by op 0xB7 (four bytes). */
static f32 gLandPlatLift = 0.0f;
/* The checkpoint state: whether the ball is placed, how it was placed and
 * the level the checkpoint was taken in (-1: none). include/landload.h
 * declares the three. */
s32 gBallTaken = 0;
s32 gBallInactive = 0;
s32 gSavedBallLevel = -1;
/* The level's "Buzzer" (landOpPlatAttach's ops 0xB5/0xB6). */
static Buzzer *gLandBuzzer = NULL;
/* The power-up models, indexed by the pickup's kind (enum PowerUpKind;
 * collect.c reads it). This file's .data, its strings in front of the
 * first function's literals, as cc1 writes them (notes/matching/landload.md). */
u8 *gPowerUpModels[15] = {
    "rblades.ndo", "death.ndo", "frogspell.ndo",
    "sticky.ndo", "hercules.ndo", "fast.ndo",
    "blades.ndo", "bowling.ndo", "power.ndo",
    "bearing.ndo", "beach.ndo", "",
    "", "boomer.ndo", "vanish.ndo"
};
s16 gLandLastOp = 0;

void landLoad(s32 level) {
    s16 shorts[2];
    u8 *p;
    s32 modelKey;
    s16 nmeType;
    f32 x;
    f32 y;
    f32 z;
    f32 heading;
    PolyInfo *script;
    Plat *plat;
    GaribGp *group;
    GaribGp *nextGroup;
    Actor *actor;
    Actor *nextActor;
    Collect *pickup;
    Tip *tip;
    Garib *garib;
    s32 i;
    s16 op;
    f32 maxDist;
    s32 numPolys;

    gLandRowId = 10000;
    gLandChainCount = 0;
    /* gLandRestCount is the s16 platform counter landOpPlatAttach bumps (see its
     * declaration for why it is a scalar). */
    gLandRestCount = 0;
    gBallInactive = 0;
    gNmeGaribGroup = 0;
    gPlayer.ballCopy = 0;
    D_801F19BC = 0;
    D_801F19B8 = 0;
    if (level == LEVEL_WAYROOM && gSavedBallLevel >= LEVEL_WAYROOM) {
        gSavedBallLevel = level;
    }
    if (gSavedBallLevel == level) {
        gBall.pos = gSavedBallPos;
        gBallTaken = 0;
        gBallInactive = 0;
    } else if (gSavedBallLevel != -1) {
        gBallInactive = 2;
        gBall.pos.x = 0.0f;
        gBall.pos.z = 0.0f;
        gBallStart.x = 0.0f;
        gBallStart.z = 0.0f;
        gBall.owner = 0;
        gBallTaken = 0;
        gBall.pos.y = -5000.0f;
        gBallStart.y = -5000.0f;
    } else {
        gBallTaken = 1;
    }
    if (level == LEVEL_ASSAULT_COURSE) {
        gSavedBallLevel = -1;
        gBallTaken = 1;
    }

    p = loadLandscape(level);
    for (i = 0; i < 10; i++) {
        memZero(&gPlatChains[i], sizeof(Chain));
    }
    collectListInit();
    pclInit();
    if (p == NULL) {
        return;
    }
    script = (PolyInfo *)p;
    p = p + 4;
    debugPrint(sprintf(gDebugBuf, "\nParsing landscape file %s\n", p));
    p += strlen(p) + 1;

    /* plat is only given a value by the platform opcodes (0x62/0x5D); the
     * handlers receive whatever it last held, and the script format
     * guarantees a platform comes before anything that needs one. The ROM
     * does the same: the register carrying plat is passed uninitialised on
     * the first iteration. */
#ifdef GLOVER_PORT
    op = (s16)(((u16)p[0] << 8) | (u16)p[1]);
#else
    op = *(u16 *)p;
#endif
    while (op != LAND_OP_END) {
        p += 2;
        if (gGameState[0].mode == GAME_MODE_ERROR) {
            break;
        }
        if (!landOpScenery(op, &p) && !landOpCameo(op, &p) && !landOpPuzzle(op, &p) &&
            !landOpGarib(op, &p) && !landOpPlatMvSpn(op, &p, plat) &&
            !landOpPlatAttach(op, &p, plat) && !landOpPlatOrbit(op, &p, plat) &&
            !landOpPlatSpin(op, &p, plat) && !landOpPlatPath(op, &p, plat) &&
            !landOpPlatProps(op, &p, plat) && !landOpPlatRow(op, &p)) {
        if (op == LAND_OP_VENT) {
            gLandLastOp = LAND_OP_VENT;
            gLandVent = jalloc(sizeof(Vent), 1, "Vent");
            landRead(&gLandVent->unk08, &p, 2);
            landRead(&gLandVent->unk0A, &p, 2);
            landRead(shorts, &p, 2);
            if (shorts[0] != 0) {
                gLandVent->unk44 = platFind(shorts[0]);
            }
            landRead(&gLandVent->unk38, &p, 0xC);
            landRead(&gLandVent->unk2C, &p, 0xC);
            gLandVent->unk0D = 1;
            switch (gLandVent->unk08) {
            case 9:
                gLandVent->unk0C = 0x18;
                break;
            case 0:
                gLandVent->unk0C = 4;
                if (gLandVent->unk44 != NULL) {
                    gLandVent->unk64.x = gLandVent->unk38.x + gLandVent->unk44->act.pos.x;
                    gLandVent->unk64.y = gLandVent->unk38.y + gLandVent->unk44->act.pos.y;
                    gLandVent->unk64.z = gLandVent->unk38.z + gLandVent->unk44->act.pos.z;
                } else {
                    gLandVent->unk64 = gLandVent->unk38;
                }
                sfxSlotStart(&gLandVent->unk48, 0x24, 0x64, &gLandVent->unk64, 0x64);
                break;
            case 1:
            case 2:
                gLandVent->unk0C = 5;
                break;
            case 3:
                gLandVent->unk0C = 0x11;
                break;
            case 4:
                gLandVent->unk0C = 0x12;
                break;
            case 5:
                gLandVent->unk0C = 0x13;
                break;
            case 6:
                gLandVent->unk0C = 0x14;
                break;
            case 7:
                gLandVent->unk0C = 0x15;
                break;
            case 10:
                gLandVent->unk0C = 0xD;
                break;
            }
            ventAdd(gLandVent);
        } else if (op == LAND_OP_VENT_SPAN) {
            landRead(&gLandVent->unk10[gLandVent->unk0F], &p, 2);
            landRead(&gLandVent->unk1C[gLandVent->unk0F], &p, 2);
            if (gLandVent->unk0F == 0) {
                if (gLandVent->unk1C[0] == -1) {
                    gLandVent->unk0E = 1;
                }
                gLandVent->unk28 = gLandVent->unk10[0];
            }
            gLandVent->unk0F = gLandVent->unk0F + 1;
        } else if (op == LAND_OP_PLATFORM) {
            gLandPlatLift = 0.0f;
            gLandLastOp = LAND_OP_PLATFORM;
            plat = jalloc(sizeof(Plat), 1, "Platform");
            platAdd(plat);
            actorAllocParts(&plat->act, 0);
            landRead(&modelKey, &p, 4);
            landRead(gLandModelName, &p, 8);
            objFind(&plat->act.model, modelKey, gLandModelName, 1);
            if (modelKey == crcString("exitpost.ndo")) {
                plat->act.radius = 20.0f;
                actorAllocParts(&plat->act, ACTOR_PART_ANIM);
                animPlay(&plat->act, 0, 1, 0, 0);
                plat->act.scale.x = plat->act.scale.z = 1.5f;
                plat->act.scale.y = 2.0f;
            }
            numPolys = plat->act.model->root->mesh->count;
            plat->act.planes = jalloc(numPolys * 0x78, 1, "Plat_Plane");
            plat->act.flags = 0x10004;
            plat->act.kind = ACTOR_KIND_PLAT;
            actorLink(&plat->act);
            plat->act.orient = gQuatIdentity;
            plat->act.damping = 1.0f;
        } else if (op == LAND_OP_NULL_PLATFORM) {
            plat = jalloc(sizeof(Plat), 1, "Platform");
            plat->act.orient = gQuatIdentity;
            platAdd(plat);
            plat->act.kind = ACTOR_KIND_PLAT;
            plat->flags |= PLAT_FLAG_NO_MODEL;
            actorAllocParts(&plat->act, 0);
            plat->act.damping = 1.0f;
        } else if (op == LAND_OP_NME) {
            landRead(&nmeType, &p, 2);
            landRead(shorts, &p, 2);
            landRead(&x, &p, 4);
            landRead(&y, &p, 4);
            landRead(&z, &p, 4);
            landRead(&heading, &p, 4);
            nmeCreate(nmeType, x, y, z, shorts[0], heading);
            gNmes[gNmeCount - 1].ai.bounds.size.x = -1.0f;
            if (gNmeTypes[nmeType].aiFlags & NME_FLAG_HAS_GARIB) {
                gGaribTotal = gGaribTotal + 1;
            }
        } else if (op == LAND_OP_NME_BOUNDS) {
            landRead(&gNmes[gNmeCount - 1].ai.bounds, &p, 0x18);
        } else if (op == 0xBA) {
            gNmes[gNmeCount - 1].ai.flags |= NME_FLAG_NO_BLOCK_CHECK;
        } else if (op == LAND_OP_NME_START) {
            nmeSetStep(&gNmes[gNmeCount - 1], 0, 0);
        } else if (op == LAND_OP_NME_NORMAL) {
            nmeAddNormal(&p);
        } else if (op == LAND_OP_NME_CONDITIONAL) {
            nmeAddConditional(&p);
        } else if (op == LAND_OP_NME_ATTACK) {
            nmeAddAttack(&p);
        }
        }
#ifdef GLOVER_PORT
        op = (s16)(((u16)p[0] << 8) | (u16)p[1]);
#else
        op = *(u16 *)p;
#endif
    }

    jfree(&script);
    if (gGameState[0].mode == GAME_MODE_ERROR) {
        return;
    }

    for (actor = gActors.sentinel.next; actor != &gActors.sentinel; actor = nextActor) {
        nextActor = actor->next;
        if (actor->kind == ACTOR_KIND_LAND || actor->kind == ACTOR_KIND_WATER) {
            numPolys = actor->model->root->mesh->count;
            if (numPolys > 0) {
                actor->planes = jalloc(numPolys * 0x78, 1, "Obj_Planes");
                actor->radius = polysFromMesh(actor->model->root->mesh, &actor->pos,
                                             actor->planes, &actor->scale, &actor->orient,
                                             actor->kind == ACTOR_KIND_LAND && (actor->flags & ACTOR_FLAG_NO_PLANES) == 0);
                if (actor->kind == ACTOR_KIND_LAND) {
                    /* unk24 is an s16 and actorSetSurface's parameter a u8: the
                     * narrowing at the call is the ROM's `lbu 0x25` (0x80182B7C,
                     * the low byte of the halfword, read directly). This file
                     * once had a view of the actor with a u8 at +0x25 for it. */
                    actorSetSurface(actor, actor->timer);
                } else {
                    jfree(&actor->planes);
                }
            } else {
                debugPrint(sprintf(gDebugBuf, "WARNING - zero poly object %s\n\n",
                                            actor->model->root->name));
                actorFree(actor);
            }
        }
    }

    for (plat = gPlatList.sentinel.next; plat != &gPlatList.sentinel; plat = plat->next) {
        if (plat->flags & PLAT_FLAG_STATIC) {
            plat->flags &= ~PLAT_FLAG_STATIC;
        } else if (plat->path == 0 && plat->spin == 0 && plat->orbit == 0 &&
                   plat->push == 0 && plat->str == 0 && plat->mvSpn == 0 &&
                   plat->crumb == 0 && plat->parent == 0) {
            plat->flags |= PLAT_FLAG_STATIC;
        }
    }

    for (pickup = gCollectList.sentinel.prev; pickup != &gCollectList.sentinel; pickup = pickup->prev) {
        pickup->act.shadow->groundDist = findFloor(&pickup->act.pos, &pickup->act.shadow->ground, &plat, 0);
    }

    for (group = gGaribGpList.sentinel.next; group != &gGaribGpList.sentinel; group = nextGroup) {
        nextGroup = group->next;
        if (group->list.count == 0) {
            garibGpRemove(group);
            jfree((PolyInfo **)&group);
        } else {
            group->centre.x = group->centre.y = group->centre.z = 0.0f;
            for (garib = group->list.sentinel.next; garib != &group->list.sentinel; garib = garib->next) {
                group->centre.x += garib->spr.pos.x;
                group->centre.y += garib->spr.pos.y;
                group->centre.z += garib->spr.pos.z;
                if (garib->state != GARIB_HIDDEN) {
                    garib->height = findFloor(&garib->spr.pos, &garib->plane, &plat, 0);
                }
            }
            group->centre.x = group->centre.x * (1.0f / group->list.count);
            group->centre.y = group->centre.y * (1.0f / group->list.count);
            group->centre.z = group->centre.z * (1.0f / group->list.count);
            maxDist = 1.0f;
            for (garib = group->list.sentinel.next; garib != &group->list.sentinel; garib = garib->next) {
                f32 d = vec3Dist(&group->centre, &garib->spr.pos);
                if (maxDist < d) {
                    maxDist = d;
                }
            }
            group->radius = maxDist + 30.0f;
        }
    }

    for (tip = gTipList.sentinel.prev; tip != &gTipList.sentinel; tip = tip->prev) {
        tip->height = findFloor(&tip->pos, &tip->plane, &plat, 0);
    }
}

static void platSetSurface(Plat *plat, u8 surf) {
    s32 i;
    PolyInfo *plane;

    for (i = 0; i < plat->act.model->root->mesh->count; i++) {
        plane = &plat->act.planes[i];
        plane->surf = surf;
    }
}

static void actorSetSurface(Actor *actor, u8 surf) {
    s32 i;
    PolyInfo *plane;

    for (i = 0; i < actor->model->root->mesh->count; i++) {
        plane = &actor->planes[i];
        plane->surf = surf;
    }
}

void platAddPathPoint(Plat *plat, f32 x, f32 y, f32 z, s32 wait) {
    if (plat->path == NULL) {
        plat->path = jalloc(sizeof(PlatPath), 1, "Plat_Path");
    }
    if (plat->path->numPoints < 20) {
        plat->path->dir = 1;
        if (plat->orbit == 0) {
            plat->path->stops[plat->path->numPoints] = jalloc(sizeof(Stop), 1, "Path_Point");
            if (wait == 0) {
                plat->path->stops[plat->path->numPoints]->wait = 1;
            } else {
                plat->path->stops[plat->path->numPoints]->wait = wait;
            }
            plat->path->stops[plat->path->numPoints]->pos.x = x;
            plat->path->stops[plat->path->numPoints]->pos.y = y;
            plat->path->stops[plat->path->numPoints]->pos.z = z;
            plat->path->numPoints = plat->path->numPoints + 1;
            if (plat->path->numPoints == 1) {
                platPlace(plat, &plat->path->stops[0]->pos, 0);
                plat->path->wait = wait;
                if (plat->path->wait == 0) {
                    plat->path->wait = plat->path->wait + 1;
                }
            }
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d cannot follow path - it is an orbiter\n", gPlatList.count));
        }
    } else {
        debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d has too many POINTS!\n", gPlatList.count));
    }
}

void platPlace(Plat *plat, Vec3f *pos, f32 lift) {
    plat->act.pos = *pos;
    if (plat->parent != NULL) {
        plat->act.pos.x += plat->parent->act.pos.x;
        plat->act.pos.y += plat->parent->act.pos.y;
        plat->act.pos.z += plat->parent->act.pos.z;
    }
    plat->act.prevPos = plat->act.pos;
    platSetupPlanes(plat, lift);
}

/* Reads n bytes of the script and steps past them. A non-static `inline`:
 * the handlers below have it in line at every read, which is what the ROM
 * shows, and the callers above use this copy (notes/matching/landload.md). */
inline void landRead(void *dst, u8 **pp, s32 n) {
#ifdef GLOVER_PORT
    u8 *src = *pp;
    u8 *out = (u8 *)dst;
    s32 i;

    /* The script is big-endian.  Scalar halfword/word reads and vectors of
     * words are byte-swapped into the native destination; n == 8 is the
     * model-name byte string and stays byte-for-byte.  Multi-element arrays
     * use the looped wrappers below so 2 x s16 is not mistaken for one word. */
    if (n == 2) {
        u16 v = (u16)(((u16)src[0] << 8) | src[1]);
        memcpy(out, &v, 2);
    } else if (n == 8) {
        memcpy(out, src, 8);
    } else if ((n & 3) == 0) {
        for (i = 0; i < n; i += 4) {
            u32 v = ((u32)src[i] << 24) | ((u32)src[i + 1] << 16) |
                    ((u32)src[i + 2] << 8) | (u32)src[i + 3];
            memcpy(out + i, &v, 4);
        }
    } else if ((n & 1) == 0) {
        for (i = 0; i < n; i += 2) {
            u16 v = (u16)(((u16)src[i] << 8) | src[i + 1]);
            memcpy(out + i, &v, 2);
        }
    } else {
        memcpy(out, src, n);
    }
    *pp = src + n;
#else
    memcpy(dst, *pp, n);
    *pp = *pp + n;
#endif
}

/* The typed readers: one field of the script each, in the width the file
 * stores it, so every read below says what it reads. They add nothing to the
 * code: each is landRead in line with a constant size. */
static inline void landReadU8(u8 *dst, u8 **pp) {
    landRead(dst, pp, sizeof(u8));
}

static inline void landReadS16(s16 *dst, u8 **pp) {
    landRead(dst, pp, sizeof(s16));
}

static inline void landReadU16(u16 *dst, u8 **pp) {
    landRead(dst, pp, sizeof(u16));
}

static inline void landReadS32(s32 *dst, u8 **pp) {
    landRead(dst, pp, sizeof(s32));
}

static inline void landReadU32(u32 *dst, u8 **pp) {
    landRead(dst, pp, sizeof(u32));
}

static inline void landReadF32(f32 *dst, u8 **pp) {
    landRead(dst, pp, sizeof(f32));
}

static inline void landReadVec3f(Vec3f *dst, u8 **pp) {
    landRead(dst, pp, sizeof(Vec3f));
}

static inline void landReadS16s(s16 *dst, u8 **pp, s32 count) {
#ifdef GLOVER_PORT
    s32 i;
    for (i = 0; i < count; i++) {
        landRead(&dst[i], pp, sizeof(s16));
    }
#else
    landRead(dst, pp, count * sizeof(s16));
#endif
}

static inline void landReadU16s(u16 *dst, u8 **pp, s32 count) {
#ifdef GLOVER_PORT
    s32 i;
    for (i = 0; i < count; i++) {
        landRead(&dst[i], pp, sizeof(u16));
    }
#else
    landRead(dst, pp, count * sizeof(u16));
#endif
}

static inline void landReadF32s(f32 *dst, u8 **pp, s32 count) {
#ifdef GLOVER_PORT
    s32 i;
    for (i = 0; i < count; i++) {
        landRead(&dst[i], pp, sizeof(f32));
    }
#else
    landRead(dst, pp, count * sizeof(f32));
#endif
}

/* Loads an actor's model by key and places it with unit scale. `inline`
 * like landRead: nothing calls it in the ROM, and landOpScenery has its body
 * in line three times. */
inline void landActorSetup(Actor *actor, s32 modelKey, f32 x, f32 y, f32 z, s32 parts) {
    objFind(&actor->model, modelKey, gLandModelName, 1);
    if (actor->model != NULL) {
        actorAllocParts(actor, parts);
        actor->pos.x = x;
        actor->pos.y = y;
        actor->pos.z = z;
        actor->scale.x = actor->scale.y = actor->scale.z = 1.0f;
        actor->orient = gQuatIdentity;
        if (!(actor->flags & ACTOR_FLAG_NO_PLANES)) {
            if (actor->model->root->mesh->count == 0) {
                actor->flags |= ACTOR_FLAG_NO_PLANES;
            }
        }
    }
}

/* Ops LAND_OP_CAMEO and LAND_OP_CAMEO_INST: a "Cameo" and its "CameoInst"
 * steps. The cases stand in the ROM's order, not numeric. */
static s32 landOpCameo(s16 op, u8 **pp) {
#ifdef GLOVER_PORT
    u8 *inst;
    CameoInst *step;
    Seq *c;

    if (op == LAND_OP_CAMEO) {
        /* The N64 record is 0x60 bytes: a 0x10-byte header and 20 4-byte
         * inst pointers. Keep the same 20-entry capacity with 8-byte host
         * pointers. */
        gLandCameo = jalloc(sizeof(Seq) + 19 * sizeof(CameoInst *), 1, "Cameo");
        cameoLink(gLandCameo);
        return 1;
    }
    if (op != LAND_OP_CAMEO_INST) {
        return 0;
    }
    inst = jalloc(0x1C, 1, "CameoInst");
    step = (CameoInst *)inst;
    landRead(&step->op, pp, 2);
    switch (step->op) {
    case 0:
        landRead(&step->target, pp, 2);
        landRead(&step->arg.s.unk00, pp, 2);
        landRead(&step->arg.s.unk02, pp, 2);
        landRead(&step->speed, pp, 4);
        break;
    case 1:
        landRead(&step->target, pp, 2);
        landRead(&step->arg.v, pp, 0xC);
        break;
    case 5:
        landRead(&step->target, pp, 2);
        break;
    case 2:
        landRead(&step->target, pp, 2);
        landRead(&step->arg.v, pp, 0xC);
        landRead(&step->speed, pp, 4);
        break;
    case 3:
        landRead(&step->target, pp, 2);
        landRead(&step->arg.f, pp, 4);
        break;
    case 4:
        landRead(&step->target, pp, 2);
        landRead(&step->arg.s.unk00, pp, 2);
        landRead(&step->arg.s.unk02, pp, 2);
        break;
    case 6:
        landRead(&step->arg.s.unk00, pp, 2);
        landRead(&step->arg.s.unk02, pp, 2);
        break;
    }
    landRead(&step->length, pp, 2);
    landRead(&step->trigger, pp, 2);
    c = gLandCameo;
    c->insts[c->count] = step;
    c->count = c->count + 1;
    return 1;
#else
    u8 *inst;
    Seq *c;

    if (op == LAND_OP_CAMEO) {
        gLandCameo = jalloc(0x60, 1, "Cameo");
        cameoLink(gLandCameo);
        return 1;
    }
    if (op != LAND_OP_CAMEO_INST) {
        return 0;
    }
    inst = jalloc(0x1C, 1, "CameoInst");
    memcpy(inst, *pp, 2);
    *pp = *pp + 2;
    switch (*(s16 *)inst) {
    case 0:
        memcpy(inst + 0xA, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0xC, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0xE, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0x18, *pp, 4);
        *pp = *pp + 4;
        break;
    case 1:
        memcpy(inst + 0xA, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0xC, *pp, 0xC);
        *pp = *pp + 0xC;
        break;
    case 5:
        memcpy(inst + 0xA, *pp, 2);
        *pp = *pp + 2;
        break;
    case 2:
        memcpy(inst + 0xA, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0xC, *pp, 0xC);
        *pp = *pp + 0xC;
        memcpy(inst + 0x18, *pp, 4);
        *pp = *pp + 4;
        break;
    case 3:
        memcpy(inst + 0xA, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0xC, *pp, 4);
        *pp = *pp + 4;
        break;
    case 4:
        memcpy(inst + 0xA, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0xC, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0xE, *pp, 2);
        *pp = *pp + 2;
        break;
    case 6:
        memcpy(inst + 0xC, *pp, 2);
        *pp = *pp + 2;
        memcpy(inst + 0xE, *pp, 2);
        *pp = *pp + 2;
        break;
    }
    memcpy(inst + 4, *pp, 2);
    *pp = *pp + 2;
    memcpy(inst + 6, *pp, 2);
    *pp = *pp + 2;
    c = gLandCameo;
    c->insts[c->count] = (CameoInst *)inst;
    c->count = c->count + 1;
    return 1;
#endif
}

extern void ambSndAddAt(s32 arg0, s32 arg1, Vec3f *arg2, s16 arg3, s16 arg4, s16 arg5, s16 arg6, s16 arg7,
                          s16 arg8, f32 arg9);
extern MdlNode *mdlFindNode(MdlNode *arg0, s32 arg1);

/* The opcode handler for level scenery: ambient sounds (0xBD, 0xBE), the
 * gravity (0xA9, read straight into gGravity), a hint-giver (0xBB), lights (0x97, 0x98), the
 * player's, ball's and camera's starts (1, 2, 3), fog (0xA5), camera
 * collision spheres (0xBF), background and land actors (0x91, 0x92, 0xBC)
 * with their orientation (0x93) and scale (0x94), wind (0x8C), water (0xA0)
 * and a backdrop layer (0x99).
 * Matching notes: notes/matching/landload.md. */
static s32 landOpScenery(s16 op, u8 **pp) {
    s16 shorts[8];
    Vec3f vec;
    f32 x;
    f32 y;
    f32 z;
    s32 key;
    s32 word;
    Tip *tip;
    LightNode *light;
    MdlNode *mesh;
    Actor *act;
    Wind *wind;
    Water *water;
    Backdrop *bd;

    if (op == LAND_OP_AMBSND) {
        landReadS16s(shorts, pp, 3);
        if (gGameState[0].mode != GAME_MODE_TIME_TRIAL) {
            ambSndAdd(shorts[0], shorts[1], shorts[2]);
        }
        return 1;
    }
    if (op == LAND_OP_AMBSND_AT) {
        landReadS16s(shorts, pp, 8);
        landReadVec3f(&vec, pp);
        landReadF32(&x, pp);
        if (gGameState[0].mode != GAME_MODE_TIME_TRIAL) {
            ambSndAddAt(shorts[0], shorts[1], &vec, shorts[2], shorts[3], shorts[4], shorts[5], shorts[6], shorts[7], x);
        }
        return 1;
    }
    if (op == LAND_OP_GRAVITY) {
        landReadF32(&gGravity, pp);
        return 1;
    }
    if (op == LAND_OP_TIP) {
        landReadF32(&x, pp);
        landReadF32(&y, pp);
        landReadF32(&z, pp);
        landReadS16(&shorts[0], pp);
        tip = jalloc(sizeof(Tip), 1, "tip");
        tip->state = 0;
        tip->hint = shorts[0];
        if (gSaveSlots[gSaveSlotIndex].difficulty == DIFFICULTY_EASY && tip->hint == 0xE) {
            tip->hint = 0x20;
        }
        tip->pos.x = x;
        tip->pos.y = y;
        tip->pos.z = z;
        tip->unkB0 = randInt(100);
        tip->spr.flags |= SPR_FLAG_LATE;
        tip->shadowAlpha = 0xFF;
        if (gSaveSlots[gSaveSlotIndex].difficulty != DIFFICULTY_EASY || tip->hint != 0x1F) {
            tipAdd(tip);
            tip->spr.pic = gTipSprites[0];
            tip->spr.pos = tip->pos;
            tip->spr.scaleX = tip->spr.scaleY = 0x2C;
            tip->spr.r = tip->spr.g = tip->spr.b = tip->spr.a = 0xFF;
            tip->spr.offsetX = -tip->spr.pic->width / 2;
            tip->spr.offsetY = -tip->spr.pic->height / 2;
            sprLink(&tip->spr, 0);
        }
        return 1;
    }
    if (op == LAND_OP_LIGHT) {
        landReadS16s(shorts, pp, 3);
        landReadF32(&x, pp);
        landReadF32(&y, pp);
        light = jalloc(sizeof(LightNode), 1, "Light");
        lightSet(light, shorts[0], shorts[1], shorts[2], shorts[0], shorts[1], shorts[2], x, y, 1.0f);
        lightAdd(light);
        light->life = -1;
        light->unk09 = 0;
        light->turnStep = 0.2f;
        return 1;
    }
    if (op == LAND_OP_AMBIENT_LIGHT) {
        landReadS16s(shorts, pp, 3);
        lightsSetAmbient(&gLights, shorts[0], shorts[1], shorts[2]);
        return 1;
    }
    if (op == LAND_OP_PLAYER_START) {
        landReadVec3f(&gPlayerStart, pp);
        gPlayerActor.pos = gPlayerStart;
        return 1;
    }
    /* The ball's position is read only when it is used: with the ball's
     * checkpoint saved in this level, or a kind-2 start in a slot where
     * unk12 != unk13, its twelve bytes stay in the stream and are read as
     * six opcodes. That happens (the hubs, the cave and the wayroom all have
     * this opcode and are where gSavedBallLevel points), and it is harmless
     * in the shipped scripts: in all 22 uses of the opcode in the 48 scripts
     * none of the six halfwords is an opcode a handler knows, and an
     * unknown opcode reads no operands, so the walk is back in step at the
     * next real opcode (notes/subsystems/world.md). */
    if (op == LAND_OP_BALL_START) {
        landReadS16(&shorts[0], pp);
        if (gSavedBallLevel != gGameState[0].level) {
            if (shorts[0] != 2 || gSaveSlots[gSaveSlotIndex].hubLevelEarned == gSaveSlots[gSaveSlotIndex].hubLevel) {
                landReadVec3f(&gBallStart, pp);
                if (shorts[0] == 3 || (gSavedBallLevel != -1 && gSavedBallLevel != gGameState[0].level)) {
                    gBallInactive = 2;
                } else {
                    gBallInactive = shorts[0];
                }
                gBall.pos = gBallStart;
                gBallTaken = 0;
                gBall.owner = NULL;
            }
        }
        if (gGameState[0].level == LEVEL_WAYROOM && gBallInactive == 0) {
            gBallTaken = 1;
        }
        return 1;
    }
    if (op == LAND_OP_CAMERA_START) {
        landReadVec3f(&gCamEye.pos, pp);
        landReadF32s(&gCamEye.rot.x, pp, 2);
        gCamera.lookAt.pos = gPlayerActor.pos;
        return 1;
    }
    if (op == LAND_OP_FOG) {
        landReadU8(&gFog.enable, pp);
        landReadU8(&gFog.r, pp);
        landReadU8(&gFog.g, pp);
        landReadU8(&gFog.b, pp);
        landReadS16(&gFog.min, pp);
        landReadS16(&gViewFar, pp);
        colourTintGreen(&gFog.r, &gFog.g, &gFog.b);
        D_8028D7E0 = gFog;
        return 1;
    }
    if (op == LAND_OP_CAM_SPHERE) {
        landReadS16(&shorts[0], pp);
        landReadS32(&key, pp);
        mesh = mdlFindNode(gLandActor->model->root, key);
        if (shorts[0] == 0) {
            gCamColSphs = jalloc(10 * sizeof(Hit), 1, "CamColSph");
            gCamColSphCount = 0;
            mesh->hit = &gCamColSphEye;
            gCamColSphEye.pos.x = gCamColSphEye.pos.y = gCamColSphEye.pos.z = 0.0f;
        } else if (shorts[0] == 1) {
            mesh->hit = &gCamColSphLook;
            mesh->hit->pos.x = 0.0f;
            mesh->hit->pos.y = 0.0f;
            mesh->hit->pos.z = 100.0f;
        } else {
            mesh->hit = &gCamColSphs[gCamColSphCount++];
            mesh->hit->pos.x = 0.0f;
            mesh->hit->pos.y = 0.0f;
            mesh->hit->pos.z = 0.0f;
        }
        mesh->hit->flags = HIT_ABSOLUTE;
        mesh->hit->radius = 0;
    }
    if (op == LAND_OP_BKG_ACTOR || op == LAND_OP_LAND_ACTOR || op == LAND_OP_BKG_ACTOR_ANIM) {
        if (op == LAND_OP_BKG_ACTOR || op == LAND_OP_BKG_ACTOR_ANIM) {
            act = jalloc(sizeof(Actor), 1, "Bkg_Actor");
            act->flags = 0x10004;
            gLandLastOp = op;
            gLandActor = act;
        } else if (op == LAND_OP_LAND_ACTOR) {
            act = jalloc(sizeof(Actor), 1, "Land_Actor");
            act->flags = 0x10000;
            gLandLastOp = LAND_OP_LAND_ACTOR;
            gLandActor = act;
        }
        landReadS32(&word, pp);
        landRead(gLandModelName, pp, 8);
        landReadF32(&x, pp);
        landReadF32(&y, pp);
        landReadF32(&z, pp);
        if (op == LAND_OP_BKG_ACTOR_ANIM) {
            act->kind = ACTOR_KIND_BKG_ANIM;
            landActorSetup(act, word, x, y, z, 4);
            if (gGameState[0].level < LEVEL_INTRO && gGameState[0].level != LEVEL_CARNIVAL_BOSS) {
                animPlay(act, 0, 1, 0, 1.0f);
            } else {
                animPlay(act, 0, 0, 0, 1.0f);
            }
        } else {
            act->kind = ACTOR_KIND_LAND;
            landActorSetup(act, word, x, y, z, 0);
        }
        actorLink(act);
        return 1;
    }
    if (op == LAND_OP_ACTOR_ORIENT) {
        landReadVec3f(&vec, pp);
        eulerToQuat(&gLandActor->orient, &vec.x);
        return 1;
    }
    if (op == LAND_OP_ACTOR_SCALE) {
        landReadVec3f(&gLandActor->scale, pp);
        return 1;
    }
    if (op == LAND_OP_WIND) {
        wind = jalloc(sizeof(Wind), 1, "Wind");
        landReadF32s(wind->corner, pp, 3);
        landReadF32s(wind->size, pp, 3);
        landReadVec3f(&wind->dir, pp);
        landReadF32(&wind->strength, pp);
        landReadF32(&wind->falloff, pp);
        landReadS32(&wind->on, pp);
        landReadS32(&wind->id, pp);
        windAdd(wind);
        return 1;
    }
    if (op == LAND_OP_WATER) {
        water = jalloc(sizeof(Water), 1, "Water");
        landReadVec3f(&water->box.pos, pp);
        landReadVec3f(&water->box.size, pp);
        landReadF32(&water->level, pp);
        landReadF32(&water->current.x, pp);
        landReadF32(&water->current.z, pp);
        landReadS16(&water->id, pp);
        waterAdd(water);
        water->levelTo = water->level;
        if (water->level - 25.0f < water->box.pos.y) {
            water->box.pos.y = water->level - 25.0f;
        }
        if (water->box.size.y < (water->level + 25.0f) - water->box.pos.y) {
            water->box.size.y = (water->level + 25.0f) - water->box.pos.y;
        }
        act = jalloc(sizeof(Actor), 1, "Wtr_Actor");
        act->kind = ACTOR_KIND_WATER;
        act->flags |= 0x10004;
        landReadS32(&word, pp);
        landRead(gLandModelName, pp, 8);
        landReadF32(&x, pp);
        landReadF32(&y, pp);
        landReadF32(&z, pp);
        landActorSetup(act, word, x, y, z, 0);
        actorLink(act);
        water->actor = act;
        act->model->root->flags.h.h32 |= 0x20;
        return 1;
    }
    if (op == LAND_OP_BACKDROP) {
        bd = jalloc(sizeof(Backdrop), 1, "Backdrop");
        backdropLink(bd);
        landReadS32(&key, pp);
        texFind(&bd->tex, key, 1);
        bd->tex->height--;
        landReadS16s(shorts, pp, 3);
        bd->offsetX = shorts[0];
        bd->offsetY = shorts[1];
        bd->depth = shorts[2];
        landReadS16(&bd->unk66, pp);
        landReadS16(&bd->scaleX, pp);
        landReadS16(&bd->scaleY, pp);
#ifdef GLOVER_PORT
        memcpy(&bd->unk5C, *pp, 2);
        *pp += 2;
        memcpy(&bd->unk5E, *pp, 2);
        *pp += 2;
#else
        landRead(&bd->unk5C, pp, 2);
        landRead(&bd->unk5E, pp, 2);
#endif
        landReadS16(&bd->scroll, pp);
        landReadS16(&bd->unk64, pp);
        landReadS16(&shorts[0], pp);
        if (gGameState[0].level >= LEVEL_HUB_1 && gGameState[0].level < LEVEL_CAVE) {
            bd->r = gHubBackdropTint[gGameState[0].level][0];
            bd->g = gHubBackdropTint[gGameState[0].level][1];
            bd->b = gHubBackdropTint[gGameState[0].level][2];
            bd->alpha = 0xFF;
        } else {
            bd->r = 0xFF;
            bd->g = 0xFF;
            bd->b = 0xFF;
            bd->alpha = 0xFF;
        }
        if (shorts[0] != 0) {
            bd->parent = &gBackdrops.sentinel;
            for (word = 0; word < shorts[0]; word++) {
                bd->parent = bd->parent->next;
            }
        }
        return 1;
    }
    return 0;
}

typedef struct CamCond {
    /* 0x00 */ f32 unk00[3];
    /* 0x0C */ f32 unk0C[3];
    /* 0x18 */ s32 unk18;
    /* 0x1C */ u8  pad1C[0x8];
} CamCond;

static s32 landOpPuzzle(s16 op, u8 **pp) {
    s16 shorts[12];
    s16 *hdr;
    s32 type;
    s32 sub;

    if (op == LAND_OP_PUZZLE) {
        gLandPuzzle = puzzleNew();
        return 1;
    }
    if (op == LAND_OP_AND) {
        if (gLandPuzzle != NULL) {
            gLandPuzzle->conds.needed = COND_NEEDED_ALL;
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have an AND without a PUZZLE\n"));
        }
        return 1;
    }
    if (op == LAND_OP_OR) {
        if (gLandPuzzle != NULL) {
            gLandPuzzle->conds.needed = COND_NEEDED_ONE;
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have an OR without a PUZZLE\n"));
        }
        return 1;
    }
    if (op == LAND_OP_NUMTIMES) {
        if (gLandPuzzle != NULL) {
            landReadS16(&gLandPuzzle->conds.repeats, pp);
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have a NUMTIMES without a PUZZLE\n"));
        }
        return 1;
    }
    if (op == LAND_OP_ANY) {
        if (gLandPuzzle != NULL) {
            landReadS16(&gLandPuzzle->conds.needed, pp);
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have an ANY without a PUZZLE\n"));
        }
        return 1;
    }
    if (op == LAND_OP_CONDITION) {
        if (gLandPuzzle != NULL) {
            hdr = shorts;
            landReadS16(hdr, pp);
            type = shorts[0];
            gLandCondition = jalloc(sizeof(Condition), 1, "Condition");
            sub = type - LAND_COND_BASE;
            condListAdd(&gLandCondition->links, &gLandPuzzle->conds);
            gLandCondition->kind = sub;
            if (condHasCamCond(sub)) {
                gLandCondition->volume = jalloc(sizeof(CamCond), 1, "CamCond");
                switch (type) {
                case LAND_COND_BASE + COND_ALWAYS:
                    landReadF32s(gLandCondition->volume->unk00, pp, 3);
                    landReadF32s(gLandCondition->volume->unk0C, pp, 3);
                    landReadS32(&gLandCondition->volume->unk18, pp);
                    break;
                case LAND_COND_BASE + COND_PLAYER_IN_BOX:
                case LAND_COND_BASE + COND_BALL_IN_BOX:
                case LAND_COND_BASE + COND_CAMERA_IN_BOX:
                    landReadF32s(gLandCondition->volume->unk00, pp, 3);
                    landReadF32s(gLandCondition->volume->unk0C, pp, 3);
                    break;
                case LAND_COND_BASE + COND_PLAYER_IN_SPHERE:
                case LAND_COND_BASE + COND_BALL_IN_SPHERE:
                case LAND_COND_BASE + COND_CAMERA_IN_SPHERE:
                    landReadF32s(gLandCondition->volume->unk00, pp, 3);
                    landReadS32(&gLandCondition->volume->unk18, pp);
                    break;
                case LAND_COND_BASE + COND_PLAYER_IN_CYLINDER:
                    landReadF32s(gLandCondition->volume->unk00, pp, 3);
                    landReadF32s(gLandCondition->volume->unk0C, pp, 2);
                    break;
                }
            } else {
                landReadS16(hdr, pp);
                gLandCondition->subject = shorts[0];
                landReadS16(&gLandCondition->value, pp);
            }
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have a CONDITION without a PUZZLE\n"));
        }
        return 1;
    }
    if (op == LAND_OP_ACTION) {
        if (gLandPuzzle != NULL) {
            gLandAction = jalloc(sizeof(Action), 1, "Action");
            landReadS16(&shorts[0], pp);
            type = shorts[0];
            sub = type - LAND_ACTION_BASE;
            gLandAction->kind = sub;
            gLandAction->timer = -1;
            actionListAdd(&gLandAction->links, &gLandPuzzle->actions);
            if (actionHasCamAction(sub)) {
                gLandAction->cam = jalloc(sizeof(CamAction), 1, "CamAction");
                switch (type) {
                case LAND_ACTION_BASE + ACTION_FOG:
                    landReadS16s(gLandAction->args.w, pp, 5);
                    break;
                case LAND_ACTION_BASE + ACTION_BACKDROP:
#ifdef GLOVER_PORT
                    landRead(&gLandAction->cam->unk00, pp, 4);
#else
                    memcpy(&gLandAction->cam->unk00, *pp, 4);
                    *pp += 4;
#endif
                    break;
                case LAND_ACTION_BASE + ACTION_SOUND:
                    landReadS16s(shorts, pp, 8);
                    landReadVec3f(&gLandAction->cam->unk00, pp);
                    gLandAction->args.w[0] = shorts[0];
                    gLandAction->args.w[1] = shorts[1];
                    gLandAction->args.w[2] = shorts[2];
                    gLandAction->args.w[3] = shorts[3];
                    gLandAction->args.w[4] = shorts[4];
                    gLandAction->args.w[5] = shorts[5];
                    gLandAction->value = shorts[6];
                    gLandAction->target = shorts[7];
                    break;
                case LAND_ACTION_BASE + ACTION_CAM_BASE_HEIGHT:
                case LAND_ACTION_BASE + ACTION_CAM_WANT_DIST:
                case LAND_ACTION_BASE + 27:
                    landReadF32(&gLandAction->cam->unk00.x, pp);
                    break;
                case LAND_ACTION_BASE + 29:
                    landReadF32(&gLandAction->cam->unk00.x, pp);
                    landReadF32(&gLandAction->cam->unk0C, pp);
                    break;
                case LAND_ACTION_BASE + ACTION_CAM_GLIDE:
                case LAND_ACTION_BASE + 32:
                    landReadVec3f(&gLandAction->cam->unk00, pp);
                    break;
                }
                landReadS16(&gLandAction->delay, pp);
            } else {
                if (sub == ACTION_CAM_SHOT_PLAT || sub == ACTION_CAM_SHOT || sub == ACTION_CAM_MARK || sub == ACTION_PICKUP ||
                    sub == ACTION_NME_APPEAR || sub == ACTION_VELOCITY || sub == ACTION_CARRY) {
                    landReadVec3f(&gLandAction->args.vec, pp);
                } else if (sub == ACTION_QUAKE) {
                    landReadS16s(gLandAction->args.w, pp, 4);
                }
                landReadF32(&gLandAction->value, pp);
                landReadS16(&gLandAction->target, pp);
                landReadS16(&gLandAction->delay, pp);
                landReadS32(&gLandAction->flags, pp);
            }
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have an ACTION without a PUZZLE\n"));
        }
        return 1;
    }
    return 0;
}

/* Ops LAND_OP_GARIB_GROUP, LAND_OP_GARIB and LAND_OP_PICKUP. Every read is
 * landRead in line, which is what the ROM's case LAND_OP_PICKUP needs
 * (notes/matching/landload.md). */

#ifdef GLOVER_PORT
/* Splat's gGaribGpCount is gGaribGpList.count. */
#define gGaribGpCount gGaribGpList.count
#else
extern s32 gGaribGpCount;
#endif

static s32 landOpGarib(s16 op, u8 **pp) {
    /* Declaration order IS the frame: BLK slots are assigned in declaration
     * order, giving 0x10 / 0x18 / 0x28 / 0x38 exactly as the ROM addresses
     * them (each BLK slot rounded to 8; vars area 0x10..0x40). */
    u16 kindFlags[2];
    Vec3f pos;
    char name[0x10];
    s16 shorts[3];
    Garib *g;

    if (op == LAND_OP_GARIB_GROUP) {
        sprintf(name, "GaribGp%d", gGaribGpCount);
        gLandGaribGp = jalloc(sizeof(GaribGp), 1, name);
        garibGpAdd(gLandGaribGp);
        garibRingInit(&gLandGaribGp->list);
        gLandGaribGp->held = 1;
        landReadS16(&gLandGaribGp->id, pp);
        landReadS16(&shorts[0], pp);
        gLandGaribGp->unkD1 = shorts[0];
        return 1;
    }
    if (op == LAND_OP_GARIB) {
        landReadVec3f(&pos, pp);
        landReadU16s(kindFlags, pp, 2);
        g = jalloc(sizeof(Garib), 1, "Garib");
        garibGpAddGarib(gLandGaribGp, g);
        g->spr.pos = pos;
        g->kind = kindFlags[0];
        g->unk0F = kindFlags[1];
        g->height = -1.0f;
        g->state = gLandGaribGp->unkD1;
        g->sizeTarget = g->size = 1.0f;
        if (g->kind == GARIB_KIND_PLAIN) {
            if (gCheatsOn & CHEAT_BIT(CHEAT_MAD_GARIBS)) {
                sprAnimStart(&g->spr, &gGaribSprites[3], 0);
            } else {
                sprAnimStart(&g->spr, &gGaribSprites[0], 0);
            }
        } else {
            sprAnimStart(&g->spr, &gGaribSprites[g->kind], 0);
        }
        g->spr.r = 0xFF;
        g->spr.g = 0xFF;
        g->spr.b = 0xFF;
        g->spr.offsetX = -g->spr.pic->width / 2;
        g->spr.offsetY = -g->spr.pic->height / 2;
        if (g->state != GARIB_HIDDEN) {
            sprLink(&g->spr, 0);
        }
        if (g->kind != GARIB_KIND_LIFE) {
            gGaribTotal += 1;
        }
        return 1;
    }
    if (op == LAND_OP_PICKUP) {
        landReadS16(&shorts[0], pp);
        landReadS16(&shorts[1], pp);
        landReadS16(&shorts[2], pp);
        /* &pos here reaches $a0 as the helper's substituted EXPAND_SUM
         * argument, so the &pos below is re-materialized, not shared. */
        landReadVec3f(&pos, pp);
        if (shorts[0] != 7 && shorts[0] != 9) {
            collectNew(shorts[0], &pos, shorts[1], shorts[2]);
        }
        return 1;
    }
    return 0;
}

static s32 landOpPlatMvSpn(s16 op, u8 **pp, Plat *plat) {
    f32 offset[2];
    s16 shorts[8];
    Plat *parent;
    s32 i;
    s32 j;
    s32 axis;
    f32 dist;
    f32 ang;

    if (op == LAND_OP_MVSPN_TURN_VEL) {
        if (plat->mvSpn == NULL) {
            plat->mvSpn = jalloc(sizeof(PlatMvSpn), 1, "Plat_MvSpn");
        }
        landReadS16(&plat->mvSpn->turnVelId, pp);
        landReadF32(&plat->mvSpn->turnVelScale, pp);
        return 1;
    }
    if (op == LAND_OP_MVSPN_MOVE_SPIN) {
        if (plat->mvSpn == NULL) {
            plat->mvSpn = jalloc(sizeof(PlatMvSpn), 1, "Plat_MvSpn");
        }
        landReadS16(&plat->mvSpn->moveSpinId, pp);
        landReadF32(&plat->mvSpn->moveSpinScale, pp);
        landReadVec3f(&plat->mvSpn->moveAxis, pp);
        return 1;
    }
    if (op == LAND_OP_MVSPN_TURN_SPIN) {
        if (plat->mvSpn == NULL) {
            plat->mvSpn = jalloc(sizeof(PlatMvSpn), 1, "Plat_MvSpn");
        }
        landReadS16(&plat->mvSpn->turnSpinId, pp);
        landReadF32(&plat->mvSpn->turnSpinScale, pp);
        return 1;
    }
    if (op == LAND_OP_PARENTTAG) {
        landReadS16(&shorts[0], pp);
        if (shorts[0] != 0) {
            if (plat->path == NULL || plat->path->numPoints == 0) {
                plat->parent = platFind(shorts[0]);
                if (plat->parent == NULL) {
                    debugPrint(sprintf(gDebugBuf, "WARNING!! No such parent tag %d for platform %d\n", shorts[0], gPlatList.count));
                }
            } else {
                debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d has parenttag after first point\n", gPlatList.count));
            }
        }
        return 1;
    }
    if (op == LAND_OP_MVSPN_STAND_VEL) {
        if (plat->mvSpn == NULL) {
            plat->mvSpn = jalloc(sizeof(PlatMvSpn), 1, "Plat_MvSpn");
        }
        landReadS16(&plat->mvSpn->standId[0], pp);
        landReadVec3f(&plat->mvSpn->vel, pp);
        return 1;
    }
    if (op == LAND_OP_MVSPN_VEL_BIAS) {
        if (plat->mvSpn == NULL) {
            plat->mvSpn = jalloc(sizeof(PlatMvSpn), 1, "Plat_MvSpn");
        }
        landReadVec3f(&plat->mvSpn->velBias, pp);
        return 1;
    }
    if (op == LAND_OP_SPIN_WITH_PARENT) {
        plat->flags |= PLAT_FLAG_TURNS_WITH_PARENT;
        if (plat->spin == NULL) {
            plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
        }
        parent = plat->parent;
        if (parent == NULL) {
            return 1;
        }
        if (parent->spin == NULL) {
            return 1;
        }
        plat->spin->axes = parent->spin->axes;
        axis = 10;
        j = 0;
        for (i = 0; i < 3; i++) {
            (&plat->spin->angle.x)[i] += (&parent->spin->angle.x)[i];
            (&plat->spin->goal.x)[i] += (&parent->spin->angle.x)[i];
            if (parent->spin->axes.b[i] == 0) {
                offset[j] = (&plat->act.pos.x)[i] - (&parent->act.pos.x)[i];
                j++;
            } else {
                axis = i;
            }
        }
        if (axis == 10) {
            return 1;
        }
        dist = sqrtf(offset[0] * offset[0] + offset[1] * offset[1]);
        ang = atan2Table(offset[1], offset[0]);
        if (axis == 1) {
            ang -= parent->spin->angle.y;
        } else {
            ang += (&parent->spin->angle.x)[axis];
        }
        ang = angleWrap(ang);
        offset[0] = dist * cosf(ang);
        offset[1] = dist * sinf(ang);
        j = 0;
        for (i = 0; i < 3; i++) {
            if (parent->spin->axes.b[i] == 0) {
                (&plat->act.pos.x)[i] = offset[j] + (&parent->act.pos.x)[i];
                j++;
            }
        }
        return 1;
    }
    return 0;
}

/* The smaller of two ints, in the one spelling the ROM has at both uses
 * (notes/matching/landload.md). PR/gbi.h's MIN tests the other way round,
 * which the ROM does not show here. */
#undef MIN
#define MIN(a, b) ((a) > (b) ? (b) : (a))

/* Three script opcodes that each make a row of platforms, one "Plat_Plane"
 * actor apiece: 0x8D a rope bridge (planks that spin about an axis, each
 * plank's sag weighted by its distance from the nearer end, the row recorded
 * in gPlatChains[gLandChainCount]), 0x90 a row of "Sine_Plat" platforms, each
 * with a two-point path, 0x8F a ring of orbiting platforms. Returns 1 when
 * the opcode was one of the three.
 * Matching notes: notes/matching/landload.md. */
static s32 landOpPlatRow(s16 op, u8 **pp) {
    f32 params[10];
    s16 counts[8];
    s16 axis;
    s32 modelKey;
    f32 x0;
    f32 y0;
    f32 z0;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 ox;
    f32 oy;
    f32 oz;
    Plat *plat;
    s32 i;
    s32 j;

    if (op == LAND_OP_ROPE) {
        landReadS16s(counts, pp, 2);
        landReadS16(&axis, pp);
        landReadS32(&modelKey, pp);
        memcpy(gLandModelName, *pp, 8);
        *pp = *pp + 8;
        landReadF32s(params, pp, 7);
        landReadF32(&x0, pp);
        landReadF32(&y0, pp);
        landReadF32(&z0, pp);
        landReadF32(&dx, pp);
        landReadF32(&dy, pp);
        landReadF32(&dz, pp);

        gPlatChains[gLandChainCount].first = gLandRowId;
        gPlatChains[gLandChainCount].stiffness = params[0];
        gPlatChains[gLandChainCount].last = gLandRowId + counts[0] - 1;
        for (i = 0; i < counts[0]; i++) {
            plat = jalloc(sizeof(Plat), 1, "Rope_Plat");
            platAdd(plat);
            plat->act.kind = ACTOR_KIND_PLAT;
            actorAllocParts(&plat->act, 0);
            objFind(&plat->act.model, modelKey, gLandModelName, 1);
            plat->act.planes = jalloc(plat->act.model->root->mesh->count * 0x78, 1, "Plat_Plane");
            plat->act.flags = ACTOR_FLAG_NO_PLANES;
            actorLink(&plat->act);
            plat->act.orient = gQuatIdentity;
            plat->act.damping = 1.0f;
            platAddPathPoint(plat, x0 + i * dx, y0 + i * dy, z0 + i * dz, 0);
            if (plat->spin == NULL) {
                plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
            } else {
                debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
                memZero(plat->spin, sizeof(PlatSpin));
            }
            plat->spin->unk10 |= 3;
            plat->spin->axes.b[axis] = 1;
            (&plat->spin->angle.x)[axis] = plat->spin->unk30 = (&plat->spin->goal.x)[axis] = params[4];
            if (params[2] > 0.0f) {
                if (i == 0 || i == counts[0] - 1) {
                    plat->spin->seek[axis] = 1;
                }
            }
            plat->flags |= PLAT_FLAG_TURN_CAPPED;
            plat->id = gLandRowId;
            plat->spin->damping = params[1];
            gLandRowId = gLandRowId + 1;
            plat->spin->accel = params[2];
            plat->spin->limit = params[3] + MIN(i, gPlatChains[gLandChainCount].last - i - gPlatChains[gLandChainCount].first) * params[6];
            plat->spin->maxTurn = params[5];
            plat->spin->unk70 = (f32)counts[1];
            platSetupPlanes(plat, 0.0f);
        }
        if (params[6] == 0.0f) {
            gPlatChains[gLandChainCount].unk0C = 1;
        }
        gLandChainCount = gLandChainCount + 1;
        return 1;
    }
    if (op == LAND_OP_SINE_ROW) {
        landReadS16s(counts, pp, 2);
        landReadS32(&modelKey, pp);
        memcpy(gLandModelName, *pp, 8);
        *pp = *pp + 8;
        landReadF32(&x0, pp);
        landReadF32(&y0, pp);
        landReadF32(&z0, pp);
        landReadF32(&dx, pp);
        landReadF32(&dy, pp);
        landReadF32(&dz, pp);
        landReadF32(&ox, pp);
        landReadF32(&oy, pp);
        landReadF32(&oz, pp);
        landReadF32(&params[0], pp);
        landReadF32(&params[1], pp);

        for (i = 0; i < counts[0]; i++) {
            plat = jalloc(sizeof(Plat), 1, "Sine_Plat");
            platAdd(plat);
            plat->act.kind = ACTOR_KIND_PLAT;
            actorAllocParts(&plat->act, 0);
            objFind(&plat->act.model, modelKey, gLandModelName, 1);
            plat->act.planes = jalloc(plat->act.model->root->mesh->count * 0x78, 1, "Plat_Plane");
            plat->act.flags = ACTOR_FLAG_NO_PLANES;
            actorLink(&plat->act);
            plat->act.orient = gQuatIdentity;
            plat->act.damping = 1.0f;
            platAddPathPoint(plat, x0 + i * dx, y0 + i * dy, z0 + i * dz, 0);
            platAddPathPoint(plat, x0 + i * dx + ox, y0 + i * dy + oy,
                          z0 + i * dz + oz, 0);
            plat->maxSpeed = params[0];
            plat->path->accel = params[1];
            for (j = 0; j < i * counts[1]; j++) {
                platUpdate(plat);
            }
        }
        return 1;
    }
    if (op == LAND_OP_ORBIT_RING) {
    landReadS16(&axis, pp);
    landReadS16s(counts, pp, 3);
    landReadS32(&modelKey, pp);
    memcpy(gLandModelName, *pp, 8);
    *pp = *pp + 8;
    landReadF32(&x0, pp);
    landReadF32(&y0, pp);
    landReadF32(&z0, pp);
    landReadF32(&dx, pp);
    landReadF32(&dy, pp);
    landReadF32(&dz, pp);
    landReadF32(&ox, pp);
    landReadF32(&oy, pp);
    landReadF32(&oz, pp);
    landReadF32(&params[0], pp);

    for (i = 0; i < counts[0]; i++) {
        plat = jalloc(sizeof(Plat), 1, "Orbit_Plat");
        platAdd(plat);
        plat->act.kind = ACTOR_KIND_PLAT;
        actorAllocParts(&plat->act, 0);
        objFind(&plat->act.model, modelKey, gLandModelName, 1);
        plat->act.planes = jalloc(plat->act.model->root->mesh->count * 0x78, 1, "Plat_Plane");
        plat->act.flags = ACTOR_FLAG_NO_PLANES;
        actorLink(&plat->act);
        plat->act.orient = gQuatIdentity;
        plat->act.damping = 1.0f;
        plat->orbit = jalloc(sizeof(PlatOrbit), 1, "Plat_Orbit");
        plat->orbit->speed = params[0];
        plat->orbit->centre.x = x0 + i * dx;
        plat->orbit->centre.y = y0 + i * dx;
        plat->orbit->centre.z = z0 + i * dx;
        if (counts[2] == -1) {
            plat->act.pos.x = x0 + i * dx + ox;
            plat->act.pos.y = y0 + i * dy + oy;
            plat->act.pos.z = z0 + i * dz + oz;
        } else {
            j = MIN(i, counts[0] - i - 1) + counts[2];
            plat->act.pos.x = x0 + i * dx + j * ox;
            plat->act.pos.y = y0 + i * dy + j * oy;
            plat->act.pos.z = z0 + i * dz + j * oz;
        }
        switch (axis) {
        case 0x58:
            plat->orbit->axes[0] = 1;
            break;
        case 0x59:
            plat->orbit->axes[1] = 1;
            break;
        case 0x5A:
            plat->orbit->axes[2] = 1;
            break;
        }
        for (j = 0; j < i * counts[1]; j++) {
            platUpdate(plat);
        }
    }
    return 1;
    }
    return 0;
}

/* The opcodes that hang blocks and settings off the current platform:
 * "Buzzer", "Plat_Cat", "Plat_Tele", "Plat_Fan", "Plat_Magnet", "Plat_Rest",
 * "Plat_Crumb", "Plat_Push", "Plat_Conf", and flags. The store to
 * gPlayer.restPlat in LAND_OP_REST is a member store, which the ROM needs
 * (MEM_IN_STRUCT_P; the case, from three functions, is in
 * notes/matching/landload.md). */
static s32 landOpPlatAttach(s16 op, u8 **pp, Plat *plat) {
    s16 shorts[8];
    Plat *target;
    Tele *tele;
    s16 *hdr;
    s8 idx;

    if (op == LAND_OP_NOT_STATIC) {
        plat->flags |= PLAT_FLAG_STATIC;
        return 1;
    }
    if (op == 0xB3) {
        if (gLandLastOp == LAND_OP_PLATFORM) {
            plat->act.model->root->flags.h.h32 |= 0x20;
        } else {
            gLandActor->model->root->flags.h.h32 |= 0x20;
        }
        return 1;
    }
    if (op == LAND_OP_PLANE_LIFT) {
        landReadF32(&gLandPlatLift, pp);
        return 1;
    }
    if (op == LAND_OP_BUZZER) {
        gLandBuzzer = jalloc(sizeof(Buzzer), 1, "Buzzer");
        landReadU16(&gLandBuzzer->unk2A, pp);
        hdr = shorts;
        landReadS16s(hdr, pp, 2);
        if (shorts[0] != 0) {
            gLandBuzzer->unk20 = platFind(shorts[0]);
        }
        if (shorts[1] != 0) {
            gLandBuzzer->unk24 = platFind(shorts[1]);
        }
        landReadU16(&gLandBuzzer->unk28, pp);
        landReadS16s(hdr, pp, 4);
        gLandBuzzer->unk2C = shorts[0];
        gLandBuzzer->unk2D = shorts[1];
        gLandBuzzer->unk2E = shorts[2];
        gLandBuzzer->unk2F = shorts[3];
        landReadVec3f(&gLandBuzzer->unk08, pp);
        landReadVec3f(&gLandBuzzer->unk14, pp);
        landReadF32(&gLandBuzzer->unk50, pp);
        landReadF32(&gLandBuzzer->unk54, pp);
        if (!(gLandBuzzer->unk28 & 0x20)) {
            if (gLandBuzzer->unk20 != NULL) {
                gLandBuzzer->unk74.x = gLandBuzzer->unk08.x + gLandBuzzer->unk20->act.pos.x;
                gLandBuzzer->unk74.y = gLandBuzzer->unk08.y + gLandBuzzer->unk20->act.pos.y;
                gLandBuzzer->unk74.z = gLandBuzzer->unk08.z + gLandBuzzer->unk20->act.pos.z;
            } else {
                gLandBuzzer->unk74 = gLandBuzzer->unk08;
            }
            if (gLandBuzzer->unk24 != NULL) {
                gLandBuzzer->unk74.x += gLandBuzzer->unk24->act.pos.x;
                gLandBuzzer->unk74.y += gLandBuzzer->unk24->act.pos.y;
                gLandBuzzer->unk74.z += gLandBuzzer->unk24->act.pos.z;
            }
            gLandBuzzer->unk74.x += gLandBuzzer->unk14.x;
            gLandBuzzer->unk74.y += gLandBuzzer->unk14.y;
            gLandBuzzer->unk74.z += gLandBuzzer->unk14.z;
            gLandBuzzer->unk74.x *= 0.5;
            gLandBuzzer->unk74.y *= 0.5;
            gLandBuzzer->unk74.z *= 0.5;
            sfxSlotStart(&gLandBuzzer->unk58, 0x3C, 0x64, &gLandBuzzer->unk74, 0x80);
            gLandBuzzer->unk30 = 1;
        }
        gLandBuzzer->unk31 = 1;
        buzzerAdd(gLandBuzzer);
        return 1;
    }
    if (op == LAND_OP_BUZZER_SPAN) {
#ifdef GLOVER_PORT
        landRead(&gLandBuzzer->unk34[gLandBuzzer->unk32], pp, 2);
        landRead(&gLandBuzzer->unk40[gLandBuzzer->unk32], pp, 2);
#else
        memcpy((s16 *)(gLandBuzzer->unk32 * 2 + (s32)gLandBuzzer + 0x34), *pp, 2);
        *pp += 2;
        memcpy((s16 *)(gLandBuzzer->unk32 * 2 + (s32)gLandBuzzer + 0x40), *pp, 2);
        *pp += 2;
#endif
        if (gLandBuzzer->unk32 == 0) {
            if (gLandBuzzer->unk40[0] == -1) {
                gLandBuzzer->unk31 = 1;
            } else {
                gLandBuzzer->unk31 = 0;
                sfxSlotStop(&gLandBuzzer->unk58);
            }
            gLandBuzzer->unk4C = gLandBuzzer->unk34[0];
        }
        gLandBuzzer->unk32++;
        return 1;
    }
    if (op == 0xB4) {
        landReadS16(&shorts[0], pp);
        if (gLandLastOp == LAND_OP_LAND_ACTOR) {
            gLandActor->unk23 = shorts[0];
        } else if (gLandLastOp == LAND_OP_PLATFORM) {
            plat->act.unk23 = shorts[0];
        }
        return 1;
    }
    if (op == LAND_OP_CAMERA_PASSES) {
        if (gLandLastOp == LAND_OP_LAND_ACTOR) {
            gLandActor->flags |= ACTOR_FLAG_CAMERA_PASSES;
        } else if (gLandLastOp == LAND_OP_PLATFORM) {
            plat->act.flags |= ACTOR_FLAG_CAMERA_PASSES;
        }
        return 1;
    }
    if (op == LAND_OP_EXIT) {
        landReadS16(&shorts[0], pp);
        landReadS16(&shorts[1], pp);
        plat->exitKind = shorts[0];
        if (shorts[1] == 0) {
            plat->act.alpha = 0;
            plat->flags |= PLAT_FLAG_INTANGIBLE;
            jfree(&plat->act.planes);
        }
        return 1;
    }
    if (op == LAND_OP_CATAPULT) {
        plat->cat = jalloc(sizeof(PlatCat), 1, "Plat_Cat");
        if (plat->spin == NULL) {
            plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
            plat->spin->axes.b[0] = 1;
        } else {
            debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
            memZero(plat->spin, sizeof(PlatSpin));
        }
        plat->spin->damping = 1.0f;
#ifdef GLOVER_PORT
        {
            u16 half;
            u32 bits;
            landRead(&half, pp, 2);
            bits = (u32)half << 16;
            memcpy(&plat->cat->launchDelay, &bits, 4);
        }
#else
        memcpy(&plat->cat->launchDelay, *pp, 2);
        *pp += 2;
#endif
        landReadVec3f(&plat->cat->seat, pp);
        landReadF32(&plat->cat->throwSpeed, pp);
        landReadF32(&plat->cat->throwLift, pp);
        landReadF32(&plat->cat->swing, pp);
        plat->cat->on = 1;
        return 1;
    }
    if (op == LAND_OP_CARRY) {
        plat->flags |= PLAT_FLAG_CARRIES;
        landReadVec3f(&plat->carry, pp);
        return 1;
    }
    if (op == LAND_OP_CARRY_PULL) {
        plat->flags |= PLAT_FLAG_CARRIES;
        landReadVec3f(&plat->carry, pp);
        landReadF32(&plat->pull, pp);
        return 1;
    }
    if (op == LAND_OP_TELEPORT) {
        landReadS16s(shorts, pp, 2);
        target = platFind(shorts[1]);
        if (target != NULL || shorts[1] == 0) {
            tele = jalloc(sizeof(Tele), 1, "Plat_Tele");
            if (shorts[1] != 0) {
                tele->plat = target;
            }
            landReadS16(&tele->shrinkFrames, pp);
            landReadS16(&tele->growFrames, pp);
            landReadVec3f(&tele->pos, pp);
            tele->live = 1;
            tele->flags = shorts[0];
            plat->tele = tele;
        } else {
            debugPrint(sprintf(gDebugBuf,
                "WARNING!! Platform %d cannot TELEPORT - no such target tag %d\n",
                gPlatList.count, shorts[1]));
        }
        return 1;
    }
    if (op == LAND_OP_FAN) {
        plat->fan = jalloc(sizeof(PlatFan), 1, "Plat_Fan");
        landReadS16(&plat->fan->on, pp);
        landReadVec3f(&plat->fan->dir, pp);
        landReadF32(&plat->fan->strength, pp);
        landReadF32(&plat->fan->unk14, pp);
        landReadF32(&plat->fan->unk18, pp);
        landReadF32(&plat->fan->unk1C, pp);
        return 1;
    }
    if (op == LAND_OP_MAGNET) {
        plat->fan = jalloc(sizeof(PlatFan), 1, "Plat_Magnet");
        landReadS16(&plat->fan->on, pp);
        landReadVec3f(&plat->fan->dir, pp);
        landReadF32(&plat->fan->strength, pp);
        landReadF32(&plat->fan->unk14, pp);
        landReadF32(&plat->fan->unk18, pp);
        landReadF32(&plat->fan->unk1C, pp);
        if (plat->fan->on != 0) {
            plat->act.flags |= 0x400;
        }
        return 1;
    }
    if (op == LAND_OP_REST) {
        plat->rest = jalloc(sizeof(ObjRest), 1, "Plat_Rest");
        landReadS16(&shorts[0], pp);
        plat->rest->unk17 = shorts[0];
        landReadF32(&plat->rest->facing, pp);
        if (gLandRestCount == 0 || gSaveSlots[gSaveSlotIndex].difficulty != DIFFICULTY_TIME_TRIAL) {
            plat->rest->armed = 1;
            plat->rest->sizeTarget = 1.0f;
        }
        if (++gLandRestCount == 1) {
            if ((u8)gGameState[0].level < LEVEL_CAVE) {
                idx = gGameState[0].prevWorld - 1;
                switch (idx) {
                case 0:
                    plat->act.pos.x = 0.0f;
                    plat->act.pos.y = 0.0f;
                    plat->act.pos.z = 1253.0f;
                    plat->rest->facing = angleWrap(3.141592741f);
                    break;
                case 1:
                    plat->act.pos.x = -1086.0f;
                    plat->act.pos.y = 0.0f;
                    plat->act.pos.z = 630.0f;
                    plat->rest->facing = angleWrap(8.341592789f);
                    break;
                case 2:
                    plat->act.pos.x = 1117.0f;
                    plat->act.pos.y = 0.0f;
                    plat->act.pos.z = 636.0f;
                    plat->rest->facing = angleWrap(4.271592617f);
                    break;
                case 3:
                    plat->act.pos.x = -1092.0f;
                    plat->act.pos.y = 0.0f;
                    plat->act.pos.z = -623.0f;
                    plat->rest->facing = angleWrap(7.341592789f);
                    break;
                case 4:
                    plat->act.pos.x = 1110.0f;
                    plat->act.pos.y = 0.0f;
                    plat->act.pos.z = -631.0f;
                    plat->rest->facing = angleWrap(5.231592655f);
                    break;
                case 5:
                    plat->act.pos.x = -10.0f;
                    plat->act.pos.y = 0.0f;
                    plat->act.pos.z = -1250.0f;
                    plat->rest->facing = angleWrap(6.301592827f);
                    break;
                }
            }
            /* Store via the /s object.  cc1's .flow order is already the ROM order
             * (sw D, lw unk54, sw unk04.x, lb); what makes sched1 KEEP it is the two
             * memory dependences sw D -> lw 0x54(s1) (needs D /s, see decl) and
             * sw 4(v0) -> lb 0x801E7531 (needs the array read below). With both, the
             * four insns form a dependence chain and sched1 cannot reorder them. */
            gPlayer.restPlat = plat;
            plat->rest->camPos.x = 0.0f;
            if (gGameState[0].level == LEVEL_SPACE_BONUS) {
                plat->rest->camPos.y = 0.0f;
            } else {
                plat->rest->camPos.y = 195.0f;
            }
            plat->rest->camPos.z = 169.0f;
            vec3RotateY(&plat->rest->camPos, &plat->rest->camPos, plat->rest->facing);
            plat->rest->camPos.x += plat->act.pos.x;
            plat->rest->camPos.y += plat->act.pos.y;
            plat->rest->camPos.z += plat->act.pos.z;
            plat->rest->countdown = 0x41;
            gCamEye.pos = plat->rest->camPos;
            plat->rest->armed = 0;
        }
        return 1;
    }
    if (op == LAND_OP_CRUMB) {
        plat->crumb = jalloc(sizeof(PlatCrumb), 1, "Plat_Crumb");
        landReadS16(&plat->crumb->breakAt, pp);
        landReadS16(&plat->crumb->fallAt, pp);
        landReadF32(&plat->crumb->weight, pp);
        plat->crumb->home = *(Vec3f *)&plat->act.pos.x;
        return 1;
    }
    if (op == LAND_OP_CRUMB_SOUND) {
        landReadS16s(shorts, pp, 3);
        plat->crumb->sfx.sound = shorts[0];
        plat->crumb->sfx.level = shorts[1];
        plat->crumb->sfx.baseLevel = shorts[1];
        plat->crumb->sfx.pitch = shorts[2];
        return 1;
    }
    if (op == LAND_OP_BOUNCE) {
        landReadS16(&shorts[0], pp);
        if (shorts[0] & 1) {
            plat->bounceAxes[0] = 1;
        }
        if (shorts[0] & 2) {
            plat->bounceAxes[1] = 1;
        }
        if (shorts[0] & 4) {
            plat->bounceAxes[2] = 1;
        }
        landReadF32(&plat->bounce, pp);
        return 1;
    }
    if (op == LAND_OP_HARMFUL) {
        landReadS16(&shorts[0], pp);
        if (shorts[0] != 0) {
            plat->flags |= PLAT_FLAG_HARMFUL;
        }
        plat->flags |= 8;
        return 1;
    }
    if (op == LAND_OP_PUSH) {
        plat->push = jalloc(sizeof(PlatPush), 1, "Plat_Push");
        landReadS16(&shorts[0], pp);
        if (shorts[0] & 1) {
            plat->push->axes[0] = 1;
        }
        if (shorts[0] & 2) {
            plat->push->axes[1] = 1;
        }
        if (shorts[0] & 4) {
            plat->push->axes[2] = 1;
        }
        landReadF32(&plat->push->unk04, pp);
        landReadF32(&plat->act.damping, pp);
        landReadF32(&plat->maxSpeed, pp);
        return 1;
    }
    if (op == LAND_OP_CONF) {
        plat->conf = jalloc(sizeof(PlatConf), 1, "Plat_Conf");
        landReadF32s(plat->conf->bounds, pp, 3);
        landReadF32s(&plat->conf->bounds[3], pp, 3);
        return 1;
    }
    return 0;
}

static s32 landOpPlatOrbit(s16 op, u8 **pp, Plat *plat) {
    u16 shorts[8];
    f32 offset[2];
    PlatOrbit *orbit;
    s32 i;
    s32 j;
    s32 v;

    if (op == LAND_OP_ORBIT_SOUND) {
        landReadU16s(shorts, pp, 3);
        plat->orbit->sfx.sound = shorts[0];
        plat->orbit->sfx.level = (s16)shorts[1];
        plat->orbit->sfx.baseLevel = (s16)shorts[1];
        plat->orbit->sfx.pitch = shorts[2];
        return 1;
    }
    if (op == LAND_OP_ORBIT_STOP_SOUND) {
        landReadU16s(shorts, pp, 3);
        plat->orbit->stopSfx = shorts[0];
        plat->orbit->unk44 = (s16)shorts[1];
        plat->orbit->unk48 = shorts[2];
        return 1;
    }
    if (op == LAND_OP_ORBIT) {
        plat->orbit = jalloc(sizeof(PlatOrbit), 1, "Plat_Orbit");
        landReadU16(&shorts[0], pp);
        plat->orbit->axes[(s16)shorts[0]] = 1;
        if (plat->path == 0 || plat->path->numPoints < 2) {
            landReadVec3f(&plat->orbit->centre, pp);
            landReadF32(&plat->orbit->speed, pp);
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d cannot orbit - more than one point specified\n", gPlatList.count));
        }
        j = 0;
        for (i = 0; i < 3; i++) {
            if (plat->orbit->axes[i] == 0) {
                offset[j] = (&plat->act.pos.x)[i] - (&plat->orbit->centre.x)[i];
                j++;
            }
        }
        sqrtf(offset[0] * offset[0] + offset[1] * offset[1]);
        plat->orbit->startAngle = plat->orbit->angle = atan2Table(offset[1], offset[0]);
        return 1;
    }
    if (op == LAND_OP_ORBITPAUSE) {
        if (plat->orbit->flip == 0.0f) {
            landReadS16(&plat->orbit->pause, pp);
            landReadU16(&shorts[0], pp);
            plat->orbit->numStops = shorts[0];
            orbit = plat->orbit;
            orbit->nextStop = (orbit->numStops - 1 >= 2) ? 1 : (orbit->numStops - 1);

        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d cannot ORBITPAUSE - ORBITFLIP already specified\n", gPlatList.count));
        }
        return 1;
    }
    if (op == LAND_OP_ORBITFLIP) {
        if (plat->orbit->numStops == 0) {
            landReadS16(&plat->orbit->pause, pp);
            landReadF32(&plat->orbit->flip, pp);
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d cannot ORBITFLIP - ORBITPAUSE already specified\n", gPlatList.count));
        }
        return 1;
    }
    return 0;
}

static s32 landOpPlatSpin(s16 op, u8 **pp, Plat *plat) {
    f32 floats[9];
    u16 shorts[8];
    Vec3f root;
    Vec3f tip;
    f32 accel;
    f32 limit;
    f32 angle;
    f32 maxTurn;
    PlatSpin *spin;
    s32 i;
    s32 j;
    f32 turn;

    if (op == LAND_OP_SPIN_SOUND) {
        landReadU16s(shorts, pp, 3);
        plat->spin->sfx.sound = shorts[0];
        plat->spin->sfx.level = (s16)shorts[1];
        plat->spin->sfx.baseLevel = (s16)shorts[1];
        plat->spin->sfx.pitch = shorts[2];
        return 1;
    }
    if (op == LAND_OP_SPIN_STOP_SOUND) {
        landReadU16s(shorts, pp, 3);
        plat->spin->stopSfx = shorts[0];
        plat->spin->unk90 = (s16)shorts[1];
        plat->spin->unk94 = shorts[2];
        return 1;
    }
    if (op == LAND_OP_SELF_RIGHTING) {
        if (plat->spin == NULL) {
            plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
        } else {
            debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
            memZero(plat->spin, sizeof(PlatSpin));
        }
        landReadF32(&plat->spin->damping, pp);
        landReadF32(&plat->spin->unk70, pp);
        landReadF32(&plat->spin->accel, pp);
        landReadF32(&plat->spin->limit, pp);
        plat->act.flags |= ACTOR_FLAG_SPIN;
        plat->flags |= PLAT_FLAG_SELF_RIGHTING;
        return 1;
    }
    if (op == LAND_OP_SPINPAUSE) {
        landReadU16s(shorts, pp, 2);
        if (plat->spin->flip == 0.0f) {
            plat->spin->numStops = shorts[0];
            plat->spin->pause = shorts[1];
            spin = plat->spin;
            spin->nextStop = (spin->numStops - 1 >= 2) ? 1 : (spin->numStops - 1);
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d cannot SPINPAUSE - SPINFLIP already specified\n", gPlatList.count));
        }
        return 1;
    }
    if (op == LAND_OP_SPINFLIP) {
        if (plat->spin->numStops == 0) {
            landReadS16(&plat->spin->pause, pp);
            landReadF32(&plat->spin->flip, pp);
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d cannot SPINFLIP - SPINPAUSE already specified\n", gPlatList.count));
        }
        return 1;
    }
    if (op == LAND_OP_SPIN_LIMIT) {
        landReadF32(&plat->spin->limit, pp);
        return 1;
    }
    if (op == LAND_OP_SPIN) {
        if (plat->spin == NULL) {
            plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
        } else {
            debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
            memZero(plat->spin, sizeof(PlatSpin));
        }
        landReadU16(&shorts[0], pp);
        plat->spin->axes.b[(s16)shorts[0]] = 1;
#ifdef GLOVER_PORT
        landRead(&(&plat->spin->angle.x)[(s16)shorts[0]], pp, 4);
#else
        memcpy((f32 *)((s16)shorts[0] * 4 + (s32)plat->spin + 0x38), *pp, 4);
        *pp += 4;
#endif
        plat->spin->unk30 = (&plat->spin->angle.x)[(s16)shorts[0]];
        landReadF32(&plat->spin->speed, pp);
        plat->spin->damping = 1.0f;
        return 1;
    }
    if (op == 0x80) {
        if (plat->spin == NULL) {
            plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
        } else {
            debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
            memZero(plat->spin, sizeof(PlatSpin));
        }
        landReadU16(&shorts[0], pp);
        landReadF32(&accel, pp);
        landReadF32(&limit, pp);
        landReadF32(&angle, pp);
        landReadF32(&maxTurn, pp);
        landReadF32(&floats[0], pp);
        landReadU16(&shorts[1], pp);
        plat->spin->axes.b[(s16)shorts[0]] = 1;
        (&plat->spin->angle.x)[(s16)shorts[0]] = plat->spin->unk30 = (&plat->spin->goal.x)[(s16)shorts[0]] = angle;
        if (accel > 0.0f) {
            plat->spin->seek[(s16)shorts[0]] = 1;
        }
        plat->flags |= PLAT_FLAG_TURN_CAPPED;
        plat->spin->damping = floats[0];
        plat->spin->accel = accel;
        plat->spin->limit = limit;
        plat->spin->maxTurn = maxTurn;
        plat->spin->unk70 = (s16)shorts[1];
        plat->spin->unk10 |= 3;
        return 1;
    }
    if (op == 0x81) {
        if (plat->spin == NULL) {
            plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
        } else {
            debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
            memZero(plat->spin, sizeof(PlatSpin));
        }
        landReadU16(&shorts[0], pp);
        landReadF32(&accel, pp);
        landReadF32(&plat->spin->limit, pp);
        landReadF32(&plat->spin->unk24, pp);
        landReadF32(&plat->spin->maxTurn, pp);
        landReadF32(&plat->spin->damping, pp);
        landReadF32(&plat->spin->unk70, pp);
        landReadU16(&plat->spin->unk10, pp);
        plat->spin->axes.b[(s16)shorts[0]] = 1;
        if (accel > 0.0f) {
            plat->spin->seek[(s16)shorts[0]] = 1;
        }
        plat->flags |= PLAT_FLAG_TURN_CAPPED;
        plat->spin->accel = accel;
        return 1;
    }
    if (op == LAND_OP_LOOKATHAND) {
        if (plat != NULL) {
            if (plat->spin == NULL) {
                plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
            } else {
                debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
                memZero(plat->spin, sizeof(PlatSpin));
            }
            plat->spin->axes.b[1] = 1;
            landReadF32(&plat->spin->damping, pp);
            plat->flags |= PLAT_FLAG_LOOK_AT_HAND;
            landReadF32(&plat->spin->accel, pp);
            plat->spin->seek[1] = 1;
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have LOOKATHAND without PLATFORM\n"));
        }
        return 1;
    }
    if (op == LAND_OP_LOOKATBALL) {
        if (plat != NULL) {
            if (plat->spin == NULL) {
                plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
            } else {
                debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
                memZero(plat->spin, sizeof(PlatSpin));
            }
            plat->spin->axes.b[1] = 1;
            landReadF32(&plat->spin->damping, pp);
            plat->flags |= PLAT_FLAG_LOOK_AT_BALL;
            landReadF32(&plat->spin->accel, pp);
            plat->spin->seek[1] = 1;
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have LOOKATBALL without PLATFORM\n"));
        }
        return 1;
    }
    if (op == LAND_OP_SPRING) {
        if (plat->spin == NULL) {
            plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
        } else {
            debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
            memZero(plat->spin, sizeof(PlatSpin));
        }
        landReadU16(&shorts[0], pp);
        plat->spin->axes.b[(s16)shorts[0]] = 1;
#ifdef GLOVER_PORT
        landRead(&(&plat->spin->angle.x)[(s16)shorts[0]], pp, 4);
#else
        memcpy((f32 *)((s16)shorts[0] * 4 + (s32)plat->spin + 0x38), *pp, 4);
        *pp += 4;
#endif
        plat->spin->unk30 = (&plat->spin->angle.x)[(s16)shorts[0]];
        landReadF32(&plat->spin->spring, pp);
        plat->spin->damping = 1.0f;
        landReadF32(&floats[0], pp);
        landReadU16(&shorts[1], pp);
        for (i = 0; i < (s16)shorts[1]; i++) {
            for (j = 0; j < 3; j++) {
                (&plat->spin->turn.x)[j] -= angleDiff((&plat->spin->angle.x)[j], 0.0f) / plat->spin->spring;
                (&plat->spin->angle.x)[j] += (&plat->spin->turn.x)[j];
                (&plat->spin->angle.x)[j] = angleWrap((&plat->spin->angle.x)[j]);
                turn = (&plat->spin->turn.x)[j];
                if (turn > 0.0f) {
                } else {
                    turn = -turn;
                }
                if (turn <= 0.0005) {
                    (&plat->spin->turn.x)[j] = 0.0f;
                }
            }
        }
        root.x = 0.0f;
        root.y = -plat->halfExt.y;
        root.z = 0.0f;
#ifdef GLOVER_PORT
        /* The ROM reads byte 1 of the native big-endian shorts[0] word: the
         * low byte of the axis value. */
        vec3RotateAxis(&root, &root, plat->spin->unk30, (s8)(u8)(shorts[0] & 0xFF));
#else
        vec3RotateAxis(&root, &root, plat->spin->unk30, ((s8 *)shorts)[1]);
#endif
        tip = root;
        tip.x = tip.x * 0.82;
        tip.y = tip.y * 0.82;
        tip.z = tip.z * 0.82;
        root.x += plat->act.pos.x;
        root.y += plat->act.pos.y;
        root.z += plat->act.pos.z;
        tip.x += plat->act.pos.x;
        tip.y += plat->act.pos.y;
        tip.z += plat->act.pos.z;
        if (floats[0] != 0.0f) {
            plat->blur = jalloc(sizeof(Blur), 1, "Blur");
            plat->blur->unk578 = floats[0];
            blurAdd(plat->blur);
            blurStart(plat->blur, &root, &tip, 0xFF, 0, 0x14, 0x14);
#ifdef GLOVER_PORT
            ((BlurTrail *)plat->blur)->idleFrames = 0xFF;
#else
            plat->blur->idleFrames = 0xFF;
#endif
        }
        return 1;
    }
    if (op == LAND_OP_SPIN_SNAPS) {
        memcpy(&plat->spin->snaps, *pp, 2);
        *pp += 2;
        return 1;
    }
    return 0;
}

static s32 landOpPlatPath(s16 op, u8 **ppArg, Plat *platArg) {
    u16 shorts[8];
    f32 point[6];
    u8 **pp = ppArg;
    Plat *plat = platArg;

    if (op == LAND_OP_SOUND) {
        landReadU16s(shorts, pp, 3);
        plat->sfx.sound = shorts[0];
        plat->sfx.level = (s16)shorts[1];
        plat->sfx.baseLevel = (s16)shorts[1];
        plat->sfx.pitch = shorts[2];
        return 1;
    }
    if (op == LAND_OP_POINT_SOUND) {
        landReadU16s(shorts, pp, 3);
        plat->path->stops[plat->path->numPoints - 1]->arriveSfx = shorts[0];
        plat->path->stops[plat->path->numPoints - 1]->unk10 = (s16)shorts[1];
        plat->path->stops[plat->path->numPoints - 1]->unk14 = shorts[2];
        return 1;
    }
    if (op == LAND_OP_LOOKATPOINT) {
        if (plat != NULL) {
            if (plat->spin == NULL) {
                plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
            } else {
                debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
                memZero(plat->spin, sizeof(PlatSpin));
            }
            landReadF32(&plat->spin->damping, pp);
            landReadF32(&plat->spin->accel, pp);
            plat->flags |= PLAT_FLAG_LOOK_AT_POINT;
            plat->spin->seek[1] = 1;
            plat->spin->axes.b[1] = 1;
            plat->spin->goal.y = plat->spin->angle.y =
                angleWrap(atan2Table(plat->path->stops[0]->pos.x - plat->path->stops[1]->pos.x,
                                            plat->path->stops[0]->pos.z - plat->path->stops[1]->pos.z));
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have LOOKATPOINT without PLATFORM\n"));
        }
        return 1;
    }
    if (op == LAND_OP_GOFORWARDS) {
        if (plat != NULL) {
            if (plat->spin == NULL) {
                plat->spin = jalloc(sizeof(PlatSpin), 1, "Plat_Spin");
            } else {
                debugPrint(sprintf(gDebugBuf, "Plat already has spin\n"));
                memZero(plat->spin, sizeof(PlatSpin));
            }
            landReadF32(&plat->spin->damping, pp);
            landReadF32(&plat->spin->accel, pp);
            landReadF32(&plat->act.damping, pp);
            landReadF32(&plat->spin->bank, pp);
            if (plat->spin->bank != 0.0f) {
                plat->spin->seek[2] = 1;
            }
            plat->flags |= PLAT_FLAG_LOOK_AT_POINT | PLAT_FLAG_GO_FORWARDS;
            plat->spin->seek[1] = 1;
            plat->spin->seek[0] = 1;
            plat->spin->axes.b[1] = 1;
            plat->spin->goal.y = plat->spin->angle.y =
                angleWrap(atan2Table(plat->path->stops[0]->pos.x - plat->path->stops[1]->pos.x,
                                            plat->path->stops[0]->pos.z - plat->path->stops[1]->pos.z));
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Cannot have GOFORWARDS without PLATFORM\n"));
        }
        return 1;
    }
    if (op == LAND_OP_POSITION) {
        f32 temp;

        landReadVec3f(&plat->act.pos, pp);
        temp = gLandPlatLift;
        if (plat->parent != NULL) {
            plat->act.pos.x += plat->parent->act.pos.x;
            plat->act.pos.y += plat->parent->act.pos.y;
            plat->act.pos.z += plat->parent->act.pos.z;
        }
        plat->act.prevPos = plat->act.pos;
        platSetupPlanes(plat, temp);
        return 1;
    }
    if (op == LAND_OP_POINT) {
        landReadU16(&shorts[0], pp);
        landReadF32s(point, pp, 3);
        platAddPathPoint(plat, point[0], point[1], point[2], (s16)shorts[0]);
        return 1;
    }
    if (op == LAND_OP_START_STOP) {
        landReadU16(&shorts[0], pp);
        plat->path->reached = shorts[0];
        plat->path->target = shorts[0];
        plat->act.pos = *(Vec3f *)plat->path->stops[(s16)shorts[0]];
        plat->act.prevPos = plat->act.pos;
        plat->path->wait = plat->path->stops[(s16)shorts[0]]->wait;
        return 1;
    }
    if (op == LAND_OP_MAX_SPEED) {
        landReadF32(&plat->maxSpeed, pp);
        return 1;
    }
    if (op == LAND_OP_PATH_ACCEL) {
        if (plat->path == NULL) {
            plat->path = jalloc(sizeof(PlatPath), 1, "Plat_Path");
        }
        landReadF32(&plat->path->accel, pp);
        return 1;
    }
    return 0;
}

static s32 landOpPlatProps(s16 op, u8 **pp, Plat *plat) {
    u16 shorts[8];
    Spike *spike;
    s32 i;
    s32 j;
    u8 surf;

    if (op == LAND_OP_ANIM) {
        if (plat->act.model != NULL) {
            if (plat->act.model->anim != NULL) {
                plat->act.anim = jalloc(sizeof(ActAnim), 1, "PlatAnim");
                animReset(&plat->act);
            }
        }
        animPlay(&plat->act, 0, 1, 0, 0);
    }
    if (op == LAND_OP_FLOATS) {
        plat->act.flags |= 0x200000;
        return 1;
    }
    if (op == LAND_OP_ADVANCE) {
        landReadU16(&shorts[0], pp);
        if (gLandLastOp == LAND_OP_PLATFORM) {
            for (i = 0; i < (s16)shorts[0]; i++) {
                platUpdate(plat);
            }
        } else if (gLandLastOp == LAND_OP_VENT) {
            for (i = 0; i < (s16)shorts[0]; i++) {
                ventUpdate(gLandVent);
            }
        }
        return 1;
    }
    if (op == LAND_OP_INTANGIBLE) {
        plat->flags |= PLAT_FLAG_INTANGIBLE;
        jfree(&plat->act.planes);
        return 1;
    }
    if (op == LAND_OP_DEST) {
        plat->dest = jalloc(sizeof(PlatDest), 1, "Plat_Dest");
        landReadU16(&shorts[0], pp);
        if (shorts[0] & 1) {
            plat->flags |= PLAT_FLAG_BREAKABLE;
        }
        if (shorts[0] & 2) {
            plat->flags |= PLAT_FLAG_BOWLING_BREAKS;
        }
        if (shorts[0] & 4) {
            plat->flags |= PLAT_FLAG_QUIET_DESTROY;
        }
        landReadS32(&plat->dest->pieces, pp);
#ifdef GLOVER_PORT
        {
            s32 modelKey;
            landReadS32(&modelKey, pp);
            memcpy(gLandModelName, *pp, 8);
            *pp += 8;
            objFind(&plat->dest->model, modelKey, gLandModelName, 1);
        }
#else
        memcpy(&plat->dest->model, *pp, 4);
        *pp += 4;
        memcpy(gLandModelName, *pp, 8);
        *pp += 8;
        objFind(&plat->dest->model, (s32)plat->dest->model, (u8 *)&gLandRestCount + 8, 1);
#endif
        return 1;
    }
    if (op == LAND_OP_DEST_SOUND) {
        landReadU16s(shorts, pp, 3);
        plat->dest->burstSfx = shorts[0];
        plat->dest->unk08 = (s16)shorts[1];
        plat->dest->unk0C = shorts[2];
        return 1;
    }
    if (op == LAND_OP_FALLS) {
        plat->act.flags |= ACTOR_FLAG_GRAVITY;
        return 1;
    }
    if (op == LAND_OP_PATH_REVERSES) {
        plat->flags |= PLAT_FLAG_PATH_REVERSES;
        return 1;
    }
    if (op == LAND_OP_SURFACE) {
        landReadU16(&shorts[0], pp);
        if (gLandLastOp == LAND_OP_PLATFORM) {
            surf = shorts[0];
            for (j = 0; j < plat->act.model->root->mesh->count; j++) {
                /* (j << 7) - (j << 3) == j * 0x78.  Written with shifts because
                 * fold() canonicalises PLUS_EXPR(ptr, MULT_EXPR) by swapping the
                 * multiply to the front, which emits "addu $v0,$a0,$v0"; the ROM
                 * has "addu $v0,$v0,$a0". */
                ((PolyInfo *)((u8 *)plat->act.planes + ((j << 7) - (j << 3))))->surf = surf;
            }
        } else {
            gLandActor->timer = shorts[0];
        }
        return 1;
    }
    if (op == LAND_OP_ID) {
        landReadS16(&plat->id, pp);
        return 1;
    }
    if (op == LAND_OP_SPIKE) {
        spike = jalloc(sizeof(Spike), 1, "spike");
        spike->plat = plat;
        plat->flags |= PLAT_FLAG_INTANGIBLE;
        spike->prev = NULL;
        jfree(&plat->act.planes);
        spikeAdd(spike);
    }
    if (op == LAND_OP_SCALE) {
        if (plat->path == NULL || plat->path->numPoints == 0) {
            landReadVec3f(&plat->act.scale, pp);
        } else {
            debugPrint(sprintf(gDebugBuf, "WARNING!! Platform %d has scale after first point\n", gPlatList.count));
        }
        return 1;
    }
    if (op == LAND_OP_STR) {
        plat->str = jalloc(sizeof(PlatStr), 1, "Plat_Str");
        landReadVec3f(&plat->str->b, pp);
        landReadS16(&plat->str->steps, pp);
        landReadS16(&plat->str->hold, pp);
        plat->str->phase = 1;
        return 1;
    }
    return 0;
}


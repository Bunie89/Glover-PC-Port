#ifndef DRAW_H
#define DRAW_H

/*
 * src/game/draw.c (render): actors' sub-records and models, the draw pass
 * (drawScene "NEAR", actorDraw), mesh UV animation.
 */

#include "types.h"
#include "PR/gbi.h"
#include "actor.h"
#include "maths.h"
#include "objbank.h"

/* A shadow's quad: four vertices, as the bytes of its template gShadQuad
 * are (integer positions, texture coordinates and colours, not floats) and
 * as shadow.c draws it (the address handed on as the vertices).
 * Owner ruling 2026-12-09: retyped from MtxF.
 * Each vertex is the SDK's Vtx, whose union with `long long` makes it
 * 8-aligned: draw.c copies the whole quad (actorAllocParts,
 * `actor->unkCC->unk10 = gShadQuad`) with four-word lw/sw steps, which
 * cc1's block move emits only for an object aligned to 4 or more; with a
 * bare 2-aligned Vtx_t the object changes (measured, objcheck). The
 * union's `Vtx_tn n` member is the SDK's; nothing here shows it. A
 * struct because the copy is an assignment. */
struct ShadQuad {
    Vtx v[4];
}; /* 0x40 */

/* Actor.shadow, "Act_Shad". 0x58 bytes by the allocator call; platform.c
 * arrives at the same size independently. */
struct ActShad {
    /* 0x00 */ f32  groundDist;          /* 80165340, 80133E60 (lwc1 0x0($v1) at 0x80138418), 80191120, 801B4010:
                                     * a height, findFloor's result */
    /* 0x04 */ struct ObjPlane *ground; /* 80191120: nmePlace passes its ADDRESS as findFloor's
                                     * second argument, the `plane **` that function returns the
                                     * surface it found through (so no load or store of it here) */
    /* 0x08 */ f32  size;          /* 80179810 (swc1 $f0,0x8($v0) at 0x8017F1C4, platRestSequence),
                                     * 80191120 (lwc1/swc1 0x8($v0) at 0x8019675C/6C, nmeShrinkRibbons) */
    /* 0x0C */ u8   alpha;          /* 801425D0 */
    /* 0x0D */ u8   alphaTo;          /* 801425D0, 801AE510 */
    /* 0x0E */ u8   alphaStep;          /* 801425D0, 801AE510 */
    /* 0x0F */ u8   pad0F;
    /* 0x10 */ ShadQuad quad;      /* 801425D0 */
    /* 0x50 */ u8   sphere;          /* 80191120 (nmeLoadType: sb $zero,0x50($v0) at 0x80191BA0,
                                     * and 1 or 2 by type at 0x801926FC, 0x80192AB0, 0x80192B1C) */
    /* 0x51 */ u8   pad51[0x7];
}; /* 0x58 */

/* ---- an actor's collision spheres ------------------------------------------ */

/* One of the 0x24-byte records in an actor's collision block, at +0x58 of it
 * (struct ActCol, still a tag): a position, two radii and flags. The base,
 * the stride and the Vec3f at +0 are the ROM's: case 40 of playerStateUpdate
 * indexes them with a variable (0x8016FCB4: n * 0x24, then three words
 * copied from +0x58 off the sum). Eight of them end exactly on the next
 * named member of the block, +0x178; that count is the fit, not something
 * the ROM states. Four files had it, with the same members.
 *
 * `flags` IS SIGNED, and the ROM decides it: nmeLoadType (nme.c)
 * clears bit 0x20 in thirteen places, and the cases that do it more than
 * once keep the mask in a register (`addiu $a0,$zero,-0x21` at 0x80191C10,
 * then `and` at 0x80191C14 and 0x80191C34): a short's `&= ~0x20`, widened
 * with the constant -33, which cse shares. As a u16 the tree is already
 * `& 0xFFDF` and every site is an `andi` (1376 words for the ROM's 1380).
 * Three files had it u16; all three are byte-identical with s16 (their
 * loads are `lhu` either way: the value is stored straight back).
 *
 * The camera's collision spheres are the same record: jalloc(10 *
 * 0x24, 1, "CamColSph") (landload.c) for gCamColSphs, gCamColSphEye and
 * gCamColSphLook, and what a model node's hit points to. Two files had them as
 * Joint (Vec3f at +0x0C, an s32 at +0x18 the loader only zeroes, an s16 at
 * +0x22); every object is byte-identical on Hit. */
struct Hit {
    /* 0x00 */ Vec3f pos;          /* swc1 at 0x80191BB4; lwc1 at 0x8019B3F4 ([1]: 0x8019BACC) */
    /* 0x0C */ Vec3f prevPos;          /* a second point: shadow.c passes an actor sphere's;
                                      * game.c subtracts the camera spheres' pos from it;
                                      * draw.c copies pos into a model node's */
    /* 0x18 */ f32   radius;          /* lwc1 at 0x8019AC4C, 0x80166328 */
    /* 0x1C */ f32   targetRadius;          /* lwc1 at 0x80167EB8; swc1 at 0x80191A78 */
    /* 0x20 */ u8    posPlat;          /* sb at 0x801A5138; [1]: sb at 0x80192C30. Stored only, as is */
    /* 0x21 */ u8    rotPlat;          /* this one (sb at 0x801A5134): the sign is the files' */
    /* 0x22 */ s16   flags;          /* sh at 0x80191C18; lhu/sh at 0x8016981C, 0x80130F2C.
                                      * `unk22` in 80165340 (HIT_*) */
}; /* 0x24 */

/* Hit.flags, as collide.c (actorCollideActors, the polygon test) and actor.c read
 * them. */
#define HIT_IGNORE_PLAYER 0x01 /* not tested against gPlayerActor */
#define HIT_IGNORE_BALL   0x02 /* not tested against gBall */
#define HIT_IGNORE_WORLD  0x04 /* skipped by the polygon (world) test */
#define HIT_SOFT          0x08 /* a touch counts (damage, contact bit 8) but
                                * neither pushes apart nor kills */
#define HIT_ABSOLUTE      0x10 /* pos is a world position, not an offset the
                                * actor's orientation rotates */
#define HIT_CENTRED       0x20 /* centred on the actor's position */

/* One key of a model node's animation track: a value (a vector, or a
 * quaternion for the rotation track; player.c's playerRideUpdate
 * samples [1] of the scale and position tracks and the quaternion of the
 * rotation one) and its time. Two files, identical (Key, MdlKey). */
struct MdlKey {
    /* 0x00 */ f32 v[4];
    /* 0x10 */ s32 t;
}; /* 0x14 */

/* One sprite entry of a model node: a node's +0x2C points at its entries and
 * +0x28 counts them. 0x18 bytes; nme.c allocates a copy of one as
 * "UniqSpr" (D_80109D0C), beside the node copy's "UniqAct". The picture
 * (+0x00: the level data's handle until texFind binds it, in
 * objbank.c), the sprite (+0x04, which sprAnimStart is given), an
 * offset from the node (+0x08.., transformed by guMtxXFMF in
 * draw.c) and a size (+0x0E, +0x10). Word-aligned, as
 * nme.c's whole copy needs (lw/sw, not lwl/lwr).
 * Five views: Sub (draw.c), Elem (collide.c,
 * actor.c), S2 (texbank.c, objbank.c), and
 * nme.c's Prim. */
struct MdlSpr {
    /* 0x00 */ Texture  *pic;
    /* 0x04 */ Spr  *spr;
    /* 0x08 */ s16   x;
    /* 0x0A */ s16   y;
    /* 0x0C */ s16   z;
    /* 0x0E */ s16   width;
    /* 0x10 */ s16   height;
    /* 0x12 */ u8    pad12[4];
    /* 0x16 */ u16   flags;
}; /* 0x18 */

/* Uv: one definition for 2 files (8014F400, 80150110). The text is src/game/objbank.c's. */
/* A struct and not a flat u16 array: draw.c's meshScrollUv walks
 * the table (its `wave` pairs, MdlMesh.unk10) with a single giv whose two
 * accesses differ only by the +2 displacement, which is what the struct
 * spelling gives (that file had it as Wave { u16 a, b; }). */
typedef struct { u16 u, v; } Uv;

/* A model node's mesh (node +0x14): the triangle count, a second count, the
 * vertices, the triangles, a colour per vertex, a texture coordinate per
 * triangle corner and a saved copy of them (objbank.c copies count * 12
 * bytes from one to the other; draw.c animates the first from the
 * second, its `wave` and `base`), a second colour set (meshDrawColour2 draws
 * with it where meshDraw uses +0x0C) and a picture per triangle (+0x20:
 * objbank.c binds each with texFind, game.c stores
 * pictures into it).
 * Views: Mesh (draw.c, actor.c, water.c), MeshC
 * (levelcode.c, collide.c, platform.c), GfxC (the old structs.h,
 * four files), MeshInfo (landload.c), Model and Model_80153588
 * (texbank.c, objbank.c, which also relocate it through an
 * all-s32 view, S1, not merged here). Two files write the colours a byte at
 * a time through a u8 or s8 pointer, stepping 4. */
struct MdlMesh {
    /* 0x00 */ s16    count;
    /* 0x02 */ s16    numVerts;
    /* 0x04 */ Vec3f *verts;
    /* 0x08 */ Tri   *tris;
    /* 0x0C */ RGBA  *colours;
    /* 0x10 */ Uv    *uvs;
    /* 0x14 */ Uv    *uvsSaved;
    /* 0x18 */ RGBA  *colours2;
    /* 0x1C */ u8     pad1C[4];
    /* 0x20 */ Texture  **textures;
}; /* 0x24 shown */

/* A node of a model's tree, 0x40 bytes (nme.c allocates and
 * copies 0x40 for one, "UniqAct"): a name of at most nine bytes, an alpha,
 * the key counts and key tracks of its animation (scale, position,
 * rotation), its mesh, its own display list, its sprite entries, flags, its
 * first child and next sibling, and a collision sphere that rides it.
 * Fourteen views in thirteen files under nine names: Mdl (draw.c,
 * whose names these are; player.c; water.c), Mesh
 * (landload.c), MeshB (three files), GfxB (the old structs.h, four files),
 * SceneObj (two files), PathNode (debug.c), MeshNode
 * (nme.c). texbank.c's and objbank.c's Obj is the same
 * node as the relocation code sees it (all s32) and is not merged here.
 * The name is nine bytes: draw.c reads the alpha at +0x0D and the
 * key counts from +0x0E (two files had a 0x10-byte name, used only as a
 * string).
 * The flags word is tested both as a full word (& 0x82) and as its halves
 * (& 8, & 0x80, |= 0x20): the ROM uses lw for one and lhu for the others,
 * which is what the union spells (draw.c). */
/* MdlNode.flags.h.h32 */
#define MDL_FLAG_COLOUR2     0x01 /* drawn with the second colour set */
#define MDL_FLAG_TRANSLUCENT 0x02 /* drawn in the second (alpha) pass */
#define MDL_FLAG_TOGGLE4     0x04 /* toggles gRenderTexEdge while drawn */
#define MDL_FLAG_UNLIT       0x08 /* G_LIGHTING cleared, no lightsEmit */
#define MDL_FLAG_UV_ANIM     0x20 /* its mesh's UVs animate (meshWaveUv) */
#define MDL_FLAG_SPIN        0x40 /* rotation track driven by the frame counter */
#define MDL_FLAG_PASS3       0x80 /* drawn in the third pass, gDrawPass3 set */

struct MdlNode {
    /* 0x00 */ s32      unk00;       /* the frame meshAnimateAll last deformed it on */
    /* 0x04 */ char     name[9];
    /* 0x0D */ u8       alpha;       /* alpha */
    /* 0x0E */ s16      nScale;      /* key counts of the three tracks */
    /* 0x10 */ s16      nPos;
    /* 0x12 */ s16      nRot;
    /* 0x14 */ MdlMesh *mesh;
    /* 0x18 */ Gfx     *dl;       /* the node's own display list, if it has one */
    /* 0x1C */ MdlKey  *scale;
    /* 0x20 */ MdlKey  *pos;
    /* 0x24 */ MdlKey  *rot;
    /* 0x28 */ s32      nSub;
    /* 0x2C */ MdlSpr  *sub;
#ifdef GLOVER_PORT
    /* On the big-endian N64 the first halfword is the high half of w, so
     * h32 is the low half. Match that view on the little-endian host. */
    /* 0x30 */ union { u32 w; struct { u16 h32; u16 h30; } h; } flags;
#else
    /* 0x30 */ union { u32 w; struct { u16 h30; u16 h32; } h; } flags;
#endif
    /* 0x34 */ struct MdlNode *child;  /* first child */
    /* 0x38 */ struct MdlNode *next;  /* next sibling */
    /* 0x3C */ struct Hit *hit;      /* a point that rides the node; posPlat/rotPlat platform
                                        * numbers platFind looks up */
}; /* 0x40 */

/* An actor's model (Actor.model): its node tree at +0x0C and its own
 * animation record at +0x18. 17 files completed the tag, under eight names
 * (GfxA, Skel, MeshA, Holder, UnkC8, ActSkel and three bare); all agree.
 * +0x18 is an ActAnim * by anim.c, which plays it; draw.c
 * only tests it against zero. objFind loads one; actorThrowPieces hands
 * one to each particle it throws; nmeUpdateHubChicken (nmetype.c) hands
 * +0x0C to mdlFindNode to look a bone up by name. Only what the code
 * reaches is shown. */
struct ActSkel {
    /* 0x00 */ u8       pad00[0xC];
    /* 0x0C */ MdlNode *root;
    /* 0x10 */ u8       pad10[8];
    /* 0x18 */ ActAnim *anim;       /* the model's own animation record */
}; /* 0x1C shown */

/* An actor's collision state (Actor.col), 0x18C bytes: jalloc(0x18C,
 * 1, ...) in draw.c. The planes it touches, a point per plane, a
 * counter per plane, its eight collision spheres (Hit), the platforms it is
 * on or against, and four bytes, the last a count. 25 files completed the
 * tag under seven names (Col, Ctl, CamTarget, UnkD8, Spawn, ActCol, bare);
 * every member any of them reaches is here at its offset. Several had the
 * first sphere's or the second's members flattened (+0x70, +0x74, +0x7A,
 * +0x7C, +0x94, +0x9E: unk058[0].unk18/.unk1C/.flags,
 * unk058[1].unk00/.unk18/.flags).
 * Allocated per actor as "ActCol%d" (nmetype.c's note). +0x178 are the
 * objects the actor stands on or touches: platDestroy clears whichever of
 * them names a dying platform. shadowsProbe indexes the spheres 1-based
 * (0x34 + i * 0x24 off the record); bulletFire indexes them with a
 * variable (0x801A9354).
 * Word-aligned, and that is the ROM's: nmeUpdateDennis and nmeUpdateMike
 * (nmeai.c) test unk188 == 1 && unk189 == 0 as one masked word
 * compare (lw 0x188 / and 0xFFFF0000 / == 0x01000000), which fold makes only
 * in a mode the struct's alignment allows. */
struct ActCol {
    /* 0x000 */ struct ObjPlane *planes[4];
    /* 0x010 */ Vec3f  points[4];
    /* 0x040 */ u8     sphereIdx[4];
    /* 0x044 */ s32    contactFrames[4];
    /* 0x054 */ u8     isFloor[4];
    /* 0x058 */ Hit    spheres[8];
    /* 0x178 */ Plat  *plats[4];
    /* 0x188 */ u8     onGround;
    /* 0x189 */ u8     wasOnGround;
    /* 0x18A */ u8     contactFlags;
    /* 0x18B */ u8     sphereCount;
}; /* 0x18C */

/* actorAllocParts's flags (and actorFreeBlocks's, actor.c, which frees the
 * same members by the same bits): the sub-object each bit allocates, named
 * by its jalloc tag ("ActBeh%d", "ActCol%d", "Act_Anim", "Act_Shad",
 * "Act_Stats"). */
#define ACTOR_PART_BEH    0x01
#define ACTOR_PART_COL    0x02
#define ACTOR_PART_ANIM   0x04
#define ACTOR_PART_SHADOW 0x08
#define ACTOR_PART_STATS  0x10

void actorAllocParts(Actor *actor, s32 flags);
void actorLoadModel(Actor *actor, u8 *name, f32 x, f32 y, f32 z, s32 parts);
void loadCommonModels(void);
void buildStatMtx(void);
void drawScene(void);
void actorDraw(Actor *a);
void meshScrollUv(Actor *a, f32 sx, f32 sz);
void meshWaveUv(MdlNode *m);

/* The alpha last sent to the RDP. s16 by the ROM: as u16 mdlDrawNode
 * (draw.c) changes; main.c, which had u16, is identical
 * either way. */
extern s16 gDrawAlpha;
extern s32 D_801EC818;
extern s32 gFgObjCount;
extern s32 gFrameMtxCount;

/* The three lists of actors (ActorList in include/actor.h has the evidence
 * that each is one object with its count): chained through unk10/unk14,
 * unk08/unk0C and unk00/unk04 in that order. They are NOT contiguous: the
 * second ends at 0x8026A140 and the third starts at 0x8026A148, with two
 * symbols of their own, gRelocNode and gDrawUseStatMtx, between. */
extern ActorList gActorSortList;

extern struct ActSkel *gExplosionModel;

#endif /* DRAW_H */

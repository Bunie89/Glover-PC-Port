#ifndef TYPES_H
#define TYPES_H

/* The game's record types, declared ahead of their definitions.
 *
 * Each record is defined once, in the header of the module that owns it
 * (tools/refactor/types.tsv), as `struct Tag { ... };`; the typedef is
 * here. So a header or a file can name any record by pointer without
 * including its owner's header, and a module header includes another only
 * for a record it embeds by value. This cc1 rejects a repeated typedef,
 * which is why the typedefs are here and nowhere else.
 */

#include "common.h"

/* One native-word pointer the object loader records for a material display
 * list (ball / glove texture and palette swaps).  On N64 it points at an
 * s32 address word; on the port the word holds a native u8 pointer. */
#ifdef GLOVER_PORT
typedef u8 *TexWord;
#else
/* Keep the matching compiler's original token stream and symbol table. */
#define TexWord s32
#endif

typedef struct Vec3f Vec3f;
typedef struct Box Box;
typedef struct Quat Quat;
typedef struct MtxF MtxF;
typedef struct ShadQuad ShadQuad;
typedef struct ActShad ActShad;
typedef struct ActBeh ActBeh;
typedef struct ActStats ActStats;
typedef struct ActAnim ActAnim;
typedef struct AnimSeg AnimSeg;
typedef struct Actor Actor;
typedef struct ActorList ActorList;
typedef struct Camera Camera;
typedef struct Pad Pad;
typedef struct SfxSlot SfxSlot;
typedef struct Plat Plat;
typedef struct PlatList PlatList;
typedef struct PlatDest PlatDest;
typedef struct PlatOrbit PlatOrbit;
typedef struct PlatStr PlatStr;
typedef struct PlatMvSpn PlatMvSpn;
typedef struct PlatPush PlatPush;
typedef struct PlatConf PlatConf;
typedef struct PlatCat PlatCat;
typedef union Axes4 Axes4;
typedef struct PlatSpin PlatSpin;
typedef struct PlatCrumb PlatCrumb;
typedef struct Footprint Footprint;
typedef struct FootprintList FootprintList;
typedef struct Hit Hit;
typedef struct Instr Instr;
typedef struct NmeAi NmeAi;
typedef struct Nme Nme;
typedef struct Texture Texture;
typedef struct WidgetSub WidgetSub;
typedef struct WidgetDesc WidgetDesc;
typedef struct WidgetAnim WidgetAnim;
typedef struct Spr Spr;
typedef struct MdlKey MdlKey;
typedef struct MdlSpr MdlSpr;
typedef struct SprList SprList;
typedef struct ScreenSpr ScreenSpr;
typedef struct ListB ListB;
typedef struct ScreenDebris ScreenDebris;
typedef struct Pcl Pcl;
typedef struct Bullet Bullet;
typedef struct BulletList BulletList;
typedef struct TextEntry TextEntry;
typedef struct Meter Meter;
typedef struct Slide Slide;
typedef struct Player Player;
typedef struct BallState BallState;
typedef struct GameState GameState;
typedef struct PtrBank PtrBank;
typedef struct CameoInst CameoInst;
typedef struct Seq Seq;
typedef struct CameoList CameoList;
typedef struct MenuInput MenuInput;
typedef struct SaveSlot SaveSlot;
typedef struct Fog Fog;
typedef struct Quake Quake;
typedef struct SurfType SurfType;
typedef struct LevelBest LevelBest;
typedef struct Water Water;
typedef struct Stop Stop;
typedef struct PlatPath PlatPath;
typedef struct NmeType NmeType;
typedef struct VentNode VentNode;
typedef struct BuzzerNode BuzzerNode;
typedef struct AmbSnd AmbSnd;
typedef struct TipLine TipLine;
typedef struct Tip Tip;
typedef struct Rgb Rgb;
typedef struct Unk801F1B24 Unk801F1B24;
typedef struct Difficulty Difficulty;
typedef struct HiScore HiScore;
typedef struct CheatNote CheatNote;
typedef struct Cheat Cheat;
typedef struct Prim Prim;
typedef struct Backdrop Backdrop;
typedef struct ListC ListC;
typedef struct S1 S1;
typedef struct Song Song;
typedef struct Unk80152220 Unk80152220;
typedef struct CreditLine CreditLine;
typedef struct Tri Tri;
typedef struct MdlMesh MdlMesh;
typedef struct MdlNode MdlNode;
typedef struct ActSkel ActSkel;
typedef struct ActCol ActCol;
typedef struct Ribbon Ribbon;
typedef struct Chain Chain;
typedef struct Cam Cam;
typedef struct Weather Weather;
typedef struct Blur Blur;
typedef struct ObjBankEntry ObjBankEntry;
typedef struct ObjBank ObjBank;
typedef struct KindSpr KindSpr;
typedef struct BulletKind BulletKind;
typedef struct Blk Blk;
typedef struct VentList VentList;
typedef struct BuzzerList BuzzerList;
typedef struct ListJ ListJ;
typedef struct AmbSndList AmbSndList;
typedef struct Garib Garib;
typedef struct GaribRing GaribRing;
typedef struct GaribGp GaribGp;
typedef struct GaribList GaribList;
typedef struct Collect Collect;
typedef struct CollectList CollectList;
typedef struct Spike Spike;
typedef struct SpikeList SpikeList;
typedef struct DLink DLink;
typedef struct Condition Condition;
typedef struct CamAction CamAction;
typedef struct Action Action;
typedef struct CondList CondList;
typedef struct ActionList ActionList;
typedef struct Puzzle Puzzle;
typedef struct PuzzleList PuzzleList;
typedef struct LightNode LightNode;
typedef struct LightList LightList;
typedef struct Lights Lights;
typedef struct Wind Wind;
typedef struct WindList WindList;
typedef struct TipList TipList;
typedef struct BlurSeg BlurSeg;
typedef struct BlurTrail BlurTrail;
typedef struct BlurList BlurList;
typedef struct Level Level;
typedef struct PlatFan PlatFan;
typedef struct PlatTele Tele;
typedef struct PlatRest ObjRest;
typedef struct MenuItem MenuItem;
typedef struct State State;

#endif /* TYPES_H */

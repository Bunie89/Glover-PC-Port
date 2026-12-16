#ifndef PORT_OBJBANK_H
#define PORT_OBJBANK_H

#include "port_asset_catalog.h"
#include "port_rom.h"
#include "port_texture.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Native 16-byte display-list command, matching the port GBI/Fast3D layout
 * on x86-64: w0/w1 are pointer-sized words.  RDP/F3DEX immmediate fields keep
 * their original 32-bit encoding zero-extended in the low half. */
typedef struct gp_gfx {
    uintptr_t w0;
    uintptr_t w1;
} gp_gfx;

#define GP_GFX_VTX               0x04u
#define GP_GFX_TRI2              0xB1u
#define GP_GFX_MODIFYVTX         0xB2u
#define GP_GFX_CLEARGEOMETRYMODE 0xB6u
#define GP_GFX_SETGEOMETRYMODE   0xB7u
#define GP_GFX_ENDDL             0xB8u
#define GP_GFX_SETOTHERMODE_H    0xBAu
#define GP_GFX_CULLDL            0xBEu
#define GP_GFX_TRI1              0xBFu
#define GP_GFX_RDPLOADSYNC       0xE6u
#define GP_GFX_RDPPIPESYNC       0xE7u
#define GP_GFX_RDPTILESYNC       0xE8u
#define GP_GFX_LOADTLUT          0xF0u
#define GP_GFX_SETTILESIZE       0xF2u
#define GP_GFX_LOADBLOCK         0xF3u
#define GP_GFX_SETTILE           0xF5u
#define GP_GFX_SETTIMG           0xFDu

typedef struct gp_vtx {
    int16_t ob[3];
    uint16_t flag;
    int16_t tc[2];
    uint8_t cn[4];
} gp_vtx;

_Static_assert(sizeof(gp_gfx) == 2 * sizeof(uintptr_t), "gp_gfx must be two native words");
_Static_assert(sizeof(gp_vtx) == 16, "native Vtx must be 16 bytes");

typedef struct gp_key {
    float v[4];
    int32_t t;
} gp_key;

typedef struct gp_rgba {
    uint8_t r, g, b, a;
} gp_rgba;

typedef struct gp_tri {
    int16_t v[3];
} gp_tri;

typedef struct gp_uv {
    uint16_t u, v;
} gp_uv;

typedef struct gp_mesh {
    int16_t face_count;
    int16_t vertex_count;
    float *verts;                  /* [vertex_count * 3] */
    gp_tri *tris;                  /* [face_count] */
    gp_rgba *colours;              /* [vertex_count] or NULL */
    gp_uv *uvs;                    /* [face_count * 3] or NULL */
    gp_uv *uvs_saved;              /* native copy of uvs, as mdlRelocate makes */
    gp_rgba *colours2;             /* [vertex_count] or NULL */
    uint8_t *face_flags;           /* [face_count] or NULL */
    const gp_texture **textures;   /* [face_count] or NULL */
    uint32_t *texture_ids;         /* [face_count] or NULL */
} gp_mesh;

typedef struct gp_spr {
    uint32_t texture_id;
    const gp_texture *pic;
    void *spr;                     /* runtime sprite, NULL in the asset store */
    int16_t x, y, z;
    int16_t width, height;
    uint8_t pad12[4];
    uint16_t flags;
} gp_spr;

typedef struct gp_hit {
    float pos[3];
    float prev_pos[3];
    float radius;
    float target_radius;
    uint8_t pos_plat;
    uint8_t rot_plat;
    int16_t flags;
} gp_hit;

typedef struct gp_anim_seg {
    int16_t first;
    int16_t last;
    float speed;
} gp_anim_seg;

/* Native ActAnim ("Act_Anim").  The queue fields start with the file values
 * (animReset resets them when an actor takes the template). */
typedef struct gp_anim {
    int16_t last_seg;
    int16_t seg;
    int32_t ended;
    int32_t loop;
    float speed;
    int16_t q_seg[5];
    int32_t q_loop[5];
    float q_speed[5];
    int16_t q_len;
    gp_anim_seg *segs;             /* [seg_count] or NULL */
    size_t seg_count;
    float frame;
} gp_anim;

struct gp_node;
typedef struct gp_node {
    uint32_t id;                   /* node key (crcString key / mdlFindNode) */
    char name[10];                 /* 9 source bytes + NUL for diagnostics */
    uint8_t alpha;
    int16_t n_scale;
    int16_t n_pos;
    int16_t n_rot;
    gp_mesh *mesh;
    gp_gfx *dl;                    /* native display list, NULL if none */
    size_t dl_count;
    gp_key *scale;
    gp_key *pos;
    gp_key *rot;
    int32_t n_sub;
    gp_spr *sub;
    uint32_t flags;
    struct gp_node *child;
    struct gp_node *next;
    gp_hit *hit;
} gp_node;

typedef struct gp_obj_entry {
    uint32_t id;
    gp_node *root;
    gp_anim *anim;
} gp_obj_entry;

/* Native pointer words that game code mutates when ball/glove textures swap.
 * Each points at the w1 member of the rebuilt native G_SETTIMG command. */
typedef struct gp_obj_special_words {
    uintptr_t *gball_tex;
    uintptr_t *gball_pal;
    uintptr_t *cball_tex;
    uintptr_t *cball_pal;
    uintptr_t *shin_tex[2];
    uintptr_t *shin_pal[2];
    uintptr_t *gbl_bt_tex;
    uintptr_t *gbl_bt_pal;
} gp_obj_special_words;

/* Resolve a texture key from a loaded bank collection.  May return NULL; the
 * object bank then records the reference as unresolved, exactly where texFind
 * would have left the file's texture id in place. */
typedef const gp_texture *(*gp_texture_resolve_fn)(void *ctx, uint32_t texture_id);

struct gp_arena;

typedef struct gp_obj_bank {
    gp_asset_kind kind;            /* GP_ASSET_OBJBANK */
    int32_t bank_id;               /* catalog id (0..71) */
    const char *name;              /* catalog name (static string) */
    uint8_t *data;                 /* unpacked bank bytes (owned; zeroed values
                                    * for lookups that need raw ids) */
    size_t data_size;
    gp_obj_entry *objects;         /* owned array, in directory order */
    size_t count;
    gp_node **nodes;               /* unique nodes in the bank */
    size_t node_count;
    gp_anim **anims;               /* unique anim templates in the bank */
    size_t anim_count;
    gp_obj_special_words special;
    size_t texture_references;     /* every texture key passed to the resolver */
    size_t unresolved_textures;
    uint32_t first_unresolved_texture;
    struct gp_arena *arena;        /* owns records, display lists and keys */
} gp_obj_bank;

/* Parse and relocate an object bank into native records.  `resolve` may be
 * NULL to parse without texture binding. */
int gp_obj_bank_load(const gp_rom *rom, const gp_asset_entry *entry,
                     gp_texture_resolve_fn resolve, void *resolve_ctx,
                     gp_obj_bank *out, gp_error *err);
void gp_obj_bank_free(gp_obj_bank *bank);

/* objFind-style lookup by object key, NULL if absent. */
gp_obj_entry *gp_obj_bank_find(gp_obj_bank *bank, uint32_t object_id);
gp_node *gp_obj_node_find_by_name(gp_node *root, const char *name);

const char *gp_obj_opcode_name(uint8_t opcode);

#ifdef __cplusplus
}
#endif

#endif /* PORT_OBJBANK_H */

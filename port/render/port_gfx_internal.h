#ifndef PORT_GFX_INTERNAL_H
#define PORT_GFX_INTERNAL_H

#include "port_gfx.h"

typedef struct PortGfxVertex {
    float x, y, z;
    float nx, ny, nz;
    float r, g, b, a;
    float u, v;
} PortGfxVertex;

/* Texture wrap modes (PORT_GFX_WRAP_*), resolved per draw. */
#define PORT_GFX_WRAP_DEFAULT 0 /* repeat when the texture masks, else clamp */
#define PORT_GFX_WRAP_REPEAT  1
#define PORT_GFX_WRAP_MIRROR  2
#define PORT_GFX_WRAP_CLAMP   3

/* Cull modes (G_CULL_* >> 12): 0 none, 1 front, 2 back, 3 both. */

typedef struct PortGfxBatch {
    PortGfxVertex *verts;
    size_t vertex_count;
    size_t vertex_capacity;
    Texture *texture;
    const uintptr_t *tex_word;
    const uintptr_t *pal_word;
    int lit;
    int cull;
    int wrapS;
    int wrapT;
    /* OpenGL object names, created lazily on first draw. */
    unsigned vao;
    unsigned vbo;
    int uploaded;
} PortGfxBatch;

struct PortGfxAsset {
    PortGfxBatch *batches;
    size_t batch_count;
};

#endif /* PORT_GFX_INTERNAL_H */

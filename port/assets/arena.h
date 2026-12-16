#ifndef GLOVER_PORT_ASSETS_ARENA_H
#define GLOVER_PORT_ASSETS_ARENA_H

#include <stddef.h>

/* Internal simple arena used to keep native asset records together. */
struct gp_arena;

struct gp_arena *gp_arena_create(void);
void gp_arena_destroy(struct gp_arena *arena);
void *gp_arena_alloc(struct gp_arena *arena, size_t size, size_t align);
void *gp_arena_grow(struct gp_arena *arena, const void *old, size_t old_size,
                    size_t new_size, size_t align);

#endif

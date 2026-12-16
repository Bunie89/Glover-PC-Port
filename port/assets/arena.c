#include "arena.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define GP_ARENA_BLOCK_MIN (64u * 1024u)
#define GP_ARENA_ALIGN 16u

typedef struct gp_arena_block {
    struct gp_arena_block *next;
    uint8_t *base;
    size_t used;
    size_t capacity;
    unsigned alignment;
} gp_arena_block;

struct gp_arena {
    gp_arena_block *head;
};

static void *align_ptr(void *ptr, size_t align) {
    uintptr_t v = (uintptr_t)ptr;
    return (void *)((v + align - 1) & ~(uintptr_t)(align - 1));
}

struct gp_arena *gp_arena_create(void) {
    return (struct gp_arena *)calloc(1, sizeof(struct gp_arena));
}

void gp_arena_destroy(struct gp_arena *arena) {
    gp_arena_block *block;
    if (arena == NULL) {
        return;
    }
    block = arena->head;
    while (block != NULL) {
        gp_arena_block *next = block->next;
        free(block);
        block = next;
    }
    free(arena);
}

static void *block_alloc(gp_arena_block *block, size_t size, size_t align) {
    size_t start;
    if (align > block->alignment) {
        return NULL;
    }
    start = (block->used + align - 1) & ~(align - 1);
    if (start < block->used || start > block->capacity ||
        size > block->capacity - start) {
        return NULL;
    }
    block->used = start + size;
    return block->base + start;
}

static void *arena_new_block(struct gp_arena *arena, size_t size, size_t align) {
    gp_arena_block *block;
    size_t capacity;
    size_t total;
    uint8_t *base;

    if (align < GP_ARENA_ALIGN) {
        align = GP_ARENA_ALIGN;
    }
    capacity = size;
    if (capacity < GP_ARENA_BLOCK_MIN) {
        capacity = GP_ARENA_BLOCK_MIN;
    }
    if (capacity > (size_t)-1 - sizeof(gp_arena_block) - align) {
        return NULL;
    }
    total = sizeof(gp_arena_block) + align + capacity;
    block = (gp_arena_block *)calloc(1, total);
    if (block == NULL) {
        return NULL;
    }
    base = (uint8_t *)align_ptr((void *)(block + 1), align);
    block->base = base;
    block->used = 0;
    block->capacity = capacity;
    block->alignment = (unsigned)align;
    block->next = arena->head;
    arena->head = block;
    return block_alloc(block, size, align);
}

void *gp_arena_alloc(struct gp_arena *arena, size_t size, size_t align) {
    void *result;

    if (arena == NULL) {
        return NULL;
    }
    if (size == 0) {
        size = 1;
    }
    if (align < 1) {
        align = 1;
    }
    if ((align & (align - 1)) != 0) {
        return NULL;
    }
    if (align < GP_ARENA_ALIGN) {
        align = GP_ARENA_ALIGN;
    }
    if (arena->head != NULL) {
        result = block_alloc(arena->head, size, align);
        if (result != NULL) {
            return result;
        }
    }
    return arena_new_block(arena, size, align);
}

void *gp_arena_grow(struct gp_arena *arena, const void *old, size_t old_size,
                    size_t new_size, size_t align) {
    void *fresh;
    if (new_size == 0) {
        new_size = 1;
    }
    fresh = gp_arena_alloc(arena, new_size, align);
    if (fresh == NULL) {
        return NULL;
    }
    if (old != NULL && old_size != 0) {
        if (old_size > new_size) {
            old_size = new_size;
        }
        memcpy(fresh, old, old_size);
    }
    return fresh;
}

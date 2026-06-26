#include <grove/support/arena.h>

#include <stdlib.h>
#include <string.h>

static size_t grove_align_up(size_t value, size_t align) {
    return (value + align - 1) & ~(align - 1);
}

void grove_arena_init(GroveArena *arena) {
    arena->head = NULL;
}

void grove_arena_free(GroveArena *arena) {
    for (GroveArenaBlock *block = arena->head; block;) {
        GroveArenaBlock *next = block->next;
        free(block);
        block = next;
    }
    arena->head = NULL;
}

void *grove_arena_alloc(GroveArena *arena, size_t size, size_t align) {
    if (!align) align = 1;
    GroveArenaBlock *block = arena->head;
    size_t offset = block ? grove_align_up(block->used, align) : 0;
    if (!block || offset + size > block->cap) {
        size_t cap = size + align + 4096;
        GroveArenaBlock *fresh = calloc(1, sizeof(*fresh) + cap);
        if (!fresh) abort();
        fresh->cap = cap;
        fresh->next = block;
        arena->head = fresh;
        block = fresh;
        offset = grove_align_up(0, align);
    }
    void *result = block->data + offset;
    block->used = offset + size;
    return result;
}

char *grove_arena_strndup(GroveArena *arena, const char *text, size_t length) {
    char *copy = grove_arena_alloc(arena, length + 1, 1);
    memcpy(copy, text, length);
    copy[length] = 0;
    return copy;
}

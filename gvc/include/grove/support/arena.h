#ifndef GROVE_SUPPORT_ARENA_H
#define GROVE_SUPPORT_ARENA_H

#include <grove/base/types.h>

typedef struct GroveArenaBlock {
    struct GroveArenaBlock *next;
    size_t cap;
    size_t used;
    unsigned char data[];
} GroveArenaBlock;

typedef struct GroveArena {
    GroveArenaBlock *head;
} GroveArena;

void grove_arena_init(GroveArena *arena);
void grove_arena_free(GroveArena *arena);
void *grove_arena_alloc(GroveArena *arena, size_t size, size_t align);
char *grove_arena_strndup(GroveArena *arena, const char *text, size_t length);

#endif

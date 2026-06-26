#include <grove/source/manager.h>

void grove_source_manager_init(GroveSourceManager *manager, GroveArena *arena) {
    manager->arena = arena;
    manager->files = (GroveVec){0};
}

GroveSource *grove_source_manager_load(GroveSourceManager *manager, const char *path) {
    GroveSource *source = grove_arena_alloc(manager->arena, sizeof(*source), _Alignof(GroveSource));
    if (!grove_source_read(path, source)) return NULL;
    grove_vec_push(&manager->files, source);
    return source;
}

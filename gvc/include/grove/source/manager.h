#ifndef GROVE_SOURCE_MANAGER_H
#define GROVE_SOURCE_MANAGER_H

#include <grove/source/file.h>
#include <grove/source/location.h>
#include <grove/support/arena.h>
#include <grove/support/vec.h>

typedef struct GroveSourceManager {
    GroveArena *arena;
    GroveVec files;
} GroveSourceManager;

void grove_source_manager_init(GroveSourceManager *manager, GroveArena *arena);
GroveSource *grove_source_manager_load(GroveSourceManager *manager, const char *path);
GroveLocation grove_source_location_at(const GroveSource *source, size_t offset);

#endif

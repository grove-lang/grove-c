#ifndef GROVE_SOURCE_FILE_H
#define GROVE_SOURCE_FILE_H

#include <grove/base/types.h>

typedef struct GroveSource {
    char *path;
    char *text;
    size_t len;
} GroveSource;

bool grove_source_read(const char *path, GroveSource *out);
void grove_source_free(GroveSource *source);

#endif

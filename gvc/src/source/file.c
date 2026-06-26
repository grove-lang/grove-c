#include <grove/source/file.h>
#include <grove/support/fs.h>

#include <stdlib.h>
#include <string.h>

bool grove_source_read(const char *path, GroveSource *out) {
    *out = (GroveSource){0};
    if (!grove_fs_read_text(path, &out->text, &out->len)) return false;
    out->path = strdup(path);
    if (!out->path) abort();
    return true;
}

void grove_source_free(GroveSource *source) {
    if (!source) return;
    free(source->path);
    free(source->text);
    *source = (GroveSource){0};
}

#include <grove/source/manager.h>

GroveLocation grove_source_location_at(const GroveSource *source, size_t offset) {
    GroveLocation location = { .line = 1, .column = 1 };
    if (!source) return location;
    if (offset > source->len) offset = source->len;
    for (size_t i = 0; i < offset; ++i) {
        if (source->text[i] == '\n') { location.line++; location.column = 1; }
        else location.column++;
    }
    return location;
}

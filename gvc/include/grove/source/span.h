#ifndef GROVE_SOURCE_SPAN_H
#define GROVE_SOURCE_SPAN_H

#include <grove/base/types.h>

/** Source range together with enough context for diagnostics and dumps. */
typedef struct GroveSpan {
    const char *path;
    const char *src;
    size_t start;
    size_t end;
    unsigned line;
    unsigned col;
    int file_id;
} GroveSpan;

GroveSpan grove_span_make(const char *path, const char *source, size_t start, size_t end, unsigned line, unsigned column);
bool grove_span_is_valid(GroveSpan span);

#endif

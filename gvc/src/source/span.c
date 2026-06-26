#include <grove/source/span.h>

GroveSpan grove_span_make(const char *path, const char *source, size_t start, size_t end, unsigned line, unsigned column) {
    GroveSpan span = { .path = path, .src = source, .start = start, .end = end, .line = line, .col = column, .file_id = -1 };
    return span;
}

bool grove_span_is_valid(GroveSpan span) {
    return span.start <= span.end && span.line > 0 && span.col > 0;
}

#include "fmt_internal.h"

static void grove_fmt_emit_indent(FILE *out, int depth) {
    for (int i = 0; i < depth; ++i) fputs("    ", out);
}

bool grove_fmt_write_line(FILE *out, const char *line, size_t length, int depth) {
    grove_fmt_emit_indent(out, depth);
    return fwrite(line, 1, length, out) == length && fputc('\n', out) != EOF;
}

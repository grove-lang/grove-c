#include <grove/diag/render.h>
#include <grove/diag/diag.h>
#include <grove/driver/session.h>

#include <stdio.h>
#include <string.h>

static const char *grove_diag_level_name(GroveDiagLevel level) {
    switch (level) {
        case GROVE_DIAG_ERROR: return "error";
        case GROVE_DIAG_WARNING: return "warning";
        case GROVE_DIAG_NOTE: return "note";
    }
    return "diagnostic";
}

static const char *grove_diag_level_color(GroveDiagLevel level) {
    switch (level) {
        case GROVE_DIAG_ERROR: return "\033[1;31m";
        case GROVE_DIAG_WARNING: return "\033[1;33m";
        case GROVE_DIAG_NOTE: return "\033[1;36m";
    }
    return "";
}

static void grove_render_line(FILE *out, const GroveDiag *diagnostic) {
    if (!diagnostic->span.src || !diagnostic->span.path) return;
    const char *line_start = diagnostic->span.src + diagnostic->span.start;
    while (line_start > diagnostic->span.src && line_start[-1] != '\n') --line_start;
    const char *line_end = diagnostic->span.src + diagnostic->span.end;
    while (*line_end && *line_end != '\n') ++line_end;
    fprintf(out, "  %u | %.*s\n", diagnostic->span.line, (int)(line_end - line_start), line_start);
    fputs("    | ", out);
    for (unsigned i = 1; i < diagnostic->span.col; ++i) fputc(' ', out);
    fputs("^\n", out);
}

void grove_print_diags(GroveCompiler *compiler) {
    for (size_t i = 0; compiler && i < compiler->diags.len; ++i) {
        GroveDiag *diagnostic = compiler->diags.items[i];
        if (compiler->cfg.color) fputs(grove_diag_level_color(diagnostic->level), stderr);
        fprintf(stderr, "%s[%s]", grove_diag_level_name(diagnostic->level), diagnostic->code);
        if (compiler->cfg.color) fputs("\033[0m", stderr);
        fprintf(stderr, ": %s\n", diagnostic->message);
        if (diagnostic->span.path) fprintf(stderr, "  --> %s:%u:%u\n", diagnostic->span.path, diagnostic->span.line, diagnostic->span.col);
        grove_render_line(stderr, diagnostic);
        if (diagnostic->hint[0]) fprintf(stderr, "  = help: %s\n", diagnostic->hint);
    }
}

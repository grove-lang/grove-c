#include <grove/diag/diag.h>
#include <grove/driver/session.h>
#include <grove/support/vec.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void grove_diag(GroveCompiler *compiler, GroveDiagLevel level, const char *code, GroveSpan span, const char *hint, const char *format, ...) {
    if (!compiler || compiler->suppress_diags) return;
    GroveDiag *diagnostic = grove_arena_alloc(&compiler->arena, sizeof(*diagnostic), _Alignof(GroveDiag));
    diagnostic->level = level;
    snprintf(diagnostic->code, sizeof(diagnostic->code), "%s", code ? code : "");
    diagnostic->span = span;
    snprintf(diagnostic->hint, sizeof(diagnostic->hint), "%s", hint ? hint : "");
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(diagnostic->message, sizeof(diagnostic->message), format, arguments);
    va_end(arguments);
    grove_vec_push(&compiler->diags, diagnostic);
    if (level == GROVE_DIAG_ERROR || (level == GROVE_DIAG_WARNING && compiler->cfg.warnings_as_errors)) {
        compiler->had_error = true;
    }
}

#ifndef GROVE_DIAG_DIAG_H
#define GROVE_DIAG_DIAG_H

#include <grove/source/span.h>

typedef struct GroveCompiler GroveCompiler;

typedef enum GroveDiagLevel {
    GROVE_DIAG_ERROR,
    GROVE_DIAG_WARNING,
    GROVE_DIAG_NOTE,
} GroveDiagLevel;

typedef struct GroveDiag {
    GroveDiagLevel level;
    char code[8];
    GroveSpan span;
    char message[512];
    char hint[512];
} GroveDiag;

void grove_diag(GroveCompiler *compiler, GroveDiagLevel level, const char *code, GroveSpan span, const char *hint, const char *format, ...);

#endif

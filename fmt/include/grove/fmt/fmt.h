#ifndef GROVE_FMT_FMT_H
#define GROVE_FMT_FMT_H

#include <stddef.h>

typedef struct GroveCompiler GroveCompiler;

int grove_format_path(GroveCompiler *compiler, const char *path);

/* Allocation-owning formatter API for editor integrations. */
char *grove_fmt_format_text(const char *text, size_t len, size_t *out_len);

#endif

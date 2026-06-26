#ifndef GROVE_DRIVER_DEPFILE_H
#define GROVE_DRIVER_DEPFILE_H

#include <stdbool.h>

typedef struct GroveCompiler GroveCompiler;

/* Emits the resolved input graph in a stable, line-oriented binary-safe
 * hexadecimal format. The write is atomic: a failed compilation never
 * publishes a partially written dependency graph. */
bool grove_driver_write_depfile(GroveCompiler *compiler);

#endif

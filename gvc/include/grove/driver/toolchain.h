#ifndef GROVE_DRIVER_TOOLCHAIN_H
#define GROVE_DRIVER_TOOLCHAIN_H

#include <stdbool.h>

typedef struct GroveCompiler GroveCompiler;
typedef struct GroveToolchainRequest GroveToolchainRequest;

bool grove_driver_select_toolchain(GroveCompiler *compiler,
                                   const GroveToolchainRequest *request,
                                   const char *argv0);
bool grove_driver_reselect_toolchain(GroveCompiler *compiler);

#endif

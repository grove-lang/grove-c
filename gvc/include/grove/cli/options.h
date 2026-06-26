#ifndef GROVE_CLI_OPTIONS_H
#define GROVE_CLI_OPTIONS_H

#include <grove/driver/session.h>

typedef enum GroveCliAction {
    GROVE_CLI_BUILD,
    GROVE_CLI_RUN,
    GROVE_CLI_CHECK,
    GROVE_CLI_COMPILE,
    GROVE_CLI_TOKENS,
    GROVE_CLI_AST,
    GROVE_CLI_MACROS,
    GROVE_CLI_IR,
    GROVE_CLI_IMPORTS,
    GROVE_CLI_FMT,
    GROVE_CLI_TOOLCHAIN,
    GROVE_CLI_TARGET,
    GROVE_CLI_CACHE,
} GroveCliAction;

bool grove_cli_parse_options(GroveCompiler *compiler, int argc, char **argv, GroveCliAction *out_action);

#endif

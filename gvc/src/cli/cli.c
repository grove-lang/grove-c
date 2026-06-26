#include "cli_internal.h"

int grove_cli_main(int argc, char **argv) {
    GroveCompiler compiler;
    grove_session_init(&compiler);
    GroveCliAction action = GROVE_CLI_BUILD;
    if (!grove_cli_parse_options(&compiler, argc, argv, &action)) {
        grove_session_dispose(&compiler);
        return 2;
    }

    int result = 2;
    switch (action) {
        case GROVE_CLI_BUILD: result = grove_command_build(&compiler); break;
        case GROVE_CLI_RUN: result = grove_command_run(&compiler); break;
        case GROVE_CLI_CHECK: result = grove_command_check(&compiler); break;
        case GROVE_CLI_COMPILE: result = grove_command_compile(&compiler); break;
        case GROVE_CLI_TOKENS:
        case GROVE_CLI_AST:
        case GROVE_CLI_MACROS:
        case GROVE_CLI_IR:
        case GROVE_CLI_IMPORTS: result = grove_command_inspect(&compiler); break;
        case GROVE_CLI_FMT: result = grove_command_fmt(&compiler); break;
        case GROVE_CLI_TOOLCHAIN: result = grove_command_toolchain(&compiler); break;
        case GROVE_CLI_TARGET: result = grove_command_target(&compiler); break;
        case GROVE_CLI_CACHE: result = grove_command_cache(&compiler); break;
    }
    grove_session_dispose(&compiler);
    return result;
}

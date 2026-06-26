#include "cli_internal.h"

static bool grove_command_needs_libraries(GroveOutputKind output) {
    return output != GROVE_OUT_TOKENS && output != GROVE_OUT_AST && output != GROVE_OUT_MACROS;
}

int grove_command_prepare_compilation(GroveCompiler *compiler, GroveCliAction action) {
    (void)action;
    if (grove_command_needs_libraries(compiler->cfg.output) &&
        (!compiler->cfg.toolchain.version || strcmp(compiler->cfg.toolchain.version, GROVE_VERSION) != 0)) {
        fprintf(stderr,
                "grove: core manifest at %s declares version %s, but this compiler is %s\n",
                compiler->cfg.toolchain.manifest_path ? compiler->cfg.toolchain.manifest_path : "<unknown>",
                compiler->cfg.toolchain.version ? compiler->cfg.toolchain.version : "<missing>",
                GROVE_VERSION_TEXT);
        return 2;
    }
    return 0;
}

int grove_command_compile(GroveCompiler *compiler) {
    int status = grove_command_prepare_compilation(compiler, GROVE_CLI_COMPILE);
    return status == 0 ? grove_driver_compile_file(compiler) : status;
}

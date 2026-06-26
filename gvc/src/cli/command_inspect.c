#include "cli_internal.h"

int grove_command_inspect(GroveCompiler *compiler) {
    GroveCliAction action = GROVE_CLI_IMPORTS;
    switch (compiler->cfg.output) {
        case GROVE_OUT_TOKENS: action = GROVE_CLI_TOKENS; break;
        case GROVE_OUT_AST: action = GROVE_CLI_AST; break;
        case GROVE_OUT_MACROS: action = GROVE_CLI_MACROS; break;
        case GROVE_OUT_IR_DUMP: action = GROVE_CLI_IR; break;
        case GROVE_OUT_IMPORTS: action = GROVE_CLI_IMPORTS; break;
        default:
            fprintf(stderr, "grove: internal error: inspect command selected a build output\n");
            return 2;
    }
    int status = grove_command_prepare_compilation(compiler, action);
    return status == 0 ? grove_driver_compile_file(compiler) : status;
}

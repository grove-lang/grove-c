#include "cli_internal.h"

int grove_command_check(GroveCompiler *compiler) {
    if (compiler->cfg.output != GROVE_OUT_CHECK) {
        fprintf(stderr, "grove: internal error: check command selected a non-check output\n");
        return 2;
    }
    int status = grove_command_prepare_compilation(compiler, GROVE_CLI_CHECK);
    return status == 0 ? grove_driver_compile_file(compiler) : status;
}

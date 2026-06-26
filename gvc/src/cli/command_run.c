#include "cli_internal.h"

int grove_command_run(GroveCompiler *compiler) {
    if (compiler->cfg.output != GROVE_OUT_RUN) {
        fprintf(stderr, "grove: internal error: run command selected a non-run output\n");
        return 2;
    }
    int status = grove_command_prepare_compilation(compiler, GROVE_CLI_RUN);
    return status == 0 ? grove_driver_compile_file(compiler) : status;
}

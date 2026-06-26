#include "cli_internal.h"

int grove_command_build(GroveCompiler *compiler) {
    int status = grove_command_prepare_compilation(compiler, GROVE_CLI_BUILD);
    if (status != 0) return status;
    return grove_driver_compile_file(compiler);
}

#include "cli_internal.h"

int grove_command_fmt(GroveCompiler *compiler) {
    return grove_format_path(compiler, compiler->cfg.input_path ? compiler->cfg.input_path : ".");
}

/* Top-level Grove CLI help. */
#include "cli_internal.h"

void print_help(void) {
    cli_color(stdout, "\033[1;95m"); fputs("Grove " GROVE_VERSION, stdout); cli_reset(stdout);
    fputs("\n\nusage:\n  grove <command> <file.gv> [options]\n\ncommands:\n", stdout);
    cli_command(stdout, "build <file.gv>", "compile one source file");
    cli_command(stdout, "compile <file.gv>", "compile and link one source file");
    cli_command(stdout, "run <file.gv>", "compile and run one source file");
    cli_command(stdout, "check <file.gv>", "parse, resolve and type-check one source file");
    cli_command(stdout, "lint <file.gv>", "report diagnostics without producing artifacts");
    cli_command(stdout, "fmt [path]", "format a file or directory");
    cli_command(stdout, "server [--stdio]", "run the Grove Language Server Protocol endpoint");
    cli_command(stdout, "tokens|ast|macros|ir|imports <file.gv>", "inspect compiler stages");
    cli_command(stdout, "toolchain [subcommand]", "inspect the active toolchain");
    cli_command(stdout, "target [subcommand]", "inspect staged target bundles");
    cli_command(stdout, "cache [subcommand]", "inspect or clear runtime cache");
}

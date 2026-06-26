#include "cli_internal.h"

void print_command_help(const char *command) {
    if (!command || !*command) { print_help(); return; }
    if (strcmp(command, "fmt") == 0) { puts("usage: grove fmt [path]"); return; }
    if (strcmp(command, "toolchain") == 0) { puts("usage: grove toolchain [show|list|default|path|manifest|doctor]"); return; }
    if (strcmp(command, "target") == 0) { puts("usage: grove target [show|path|list]"); return; }
    if (strcmp(command, "cache") == 0) { puts("usage: grove cache [path|stats|clean]"); return; }
    if (strcmp(command, "build") == 0 || strcmp(command, "compile") == 0 || strcmp(command, "run") == 0 ||
        strcmp(command, "check") == 0 || strcmp(command, "lint") == 0 || strcmp(command, "tokens") == 0 ||
        strcmp(command, "ast") == 0 || strcmp(command, "macros") == 0 || strcmp(command, "ir") == 0 || strcmp(command, "imports") == 0) {
        printf("usage: grove %s <file.gv> [options]\n", command); return;
    }
    fprintf(stderr, "grove: unknown command '%s'\n", command);
}

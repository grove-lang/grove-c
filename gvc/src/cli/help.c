#include "cli_internal.h"

void grove_cli_color(FILE *out, GroveCompiler *compiler, const char *style) {
    if (compiler->cfg.color) fputs(style, out);
}
void grove_cli_reset_color(FILE *out, GroveCompiler *compiler) {
    if (compiler->cfg.color) fputs("\033[0m", out);
}
void grove_cli_heading(FILE *out, GroveCompiler *compiler, const char *text) {
    grove_cli_color(out, compiler, "\033[1;95m"); fputs(text, out); grove_cli_reset_color(out, compiler);
}

void grove_cli_print_help(GroveCompiler *c, FILE *out) {
    grove_cli_heading(out, c, "Grove"); fprintf(out, " %s\n\n", GROVE_VERSION_TEXT);
    fputs("usage:\n  grove <command> <file.gv> [options]\n\ncommands:\n", out);
    fputs("  build <file.gv>           compile one source file\n", out);
    fputs("  compile <file.gv>         compile and link one source file\n", out);
    fputs("  run <file.gv>             compile and run one source file\n", out);
    fputs("  check <file.gv>           parse, resolve, and type-check one source file\n", out);
    fputs("  fmt [path]                format one file or directory\n", out);
    fputs("  tokens|ast|macros|ir|imports <file.gv>\n", out);
    fputs("  toolchain [show|list|default|path|manifest|doctor]\n", out);
    fputs("  target [show|path|list]\n", out);
    fputs("  cache [path|stats|clean]\n\n", out);
}

void grove_cli_print_command_help(GroveCompiler *c, const char *command, const char *query) {
    (void)query;
    if (!command || !*command) { grove_cli_print_help(c, stdout); return; }
    if (strcmp(command, "fmt") == 0) { fputs("usage: grove fmt [path]\n", stdout); return; }
    if (strcmp(command, "toolchain") == 0) { fputs("usage: grove toolchain [show|list|default|path|manifest|doctor]\n", stdout); return; }
    if (strcmp(command, "target") == 0) { fputs("usage: grove target [show|path|list]\n", stdout); return; }
    if (strcmp(command, "cache") == 0) { fputs("usage: grove cache [path|stats|clean]\n", stdout); return; }
    if (strcmp(command, "build") == 0 || strcmp(command, "compile") == 0 || strcmp(command, "run") == 0 ||
        strcmp(command, "check") == 0 || strcmp(command, "tokens") == 0 || strcmp(command, "ast") == 0 ||
        strcmp(command, "macros") == 0 || strcmp(command, "ir") == 0 || strcmp(command, "imports") == 0) {
        printf("usage: grove %s <file.gv> [options]\n", command);
        fputs("options: --release|--debug, --opt-level <0..3>, --target <triple>, -I <dir>, -o <path>, --depfile <path>, -c, --emit <exe|obj|llvm-ir>\n", stdout);
        return;
    }
    fprintf(stderr, "grove: unknown command '%s'\n", command);
}

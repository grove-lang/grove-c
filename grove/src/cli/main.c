/* Direct Grove command-line frontend. */
#include "cli_internal.h"

bool grove_cli_color_enabled = true;

bool cli_has_no_color(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) if (strcmp(argv[i], "--no-color") == 0) return true;
    return false;
}

void die_usage(const char *message) {
    if (message) fprintf(stderr, "grove: %s\n", message);
    fputs("usage: grove <command> <file.gv> [options]\nuse 'grove --help' for the command list.\n", stderr);
}

int grove_frontend_main(int argc, char **argv) {
    grove_cli_color_enabled = !cli_has_no_color(argc, argv);
    if (argc < 2) { print_help(); return 0; }
    const char *command = argv[1];
    if (strcmp(command, "--version") == 0 || strcmp(command, "-V") == 0) { puts("grove " GROVE_VERSION); return 0; }
    if (strcmp(command, "--help") == 0 || strcmp(command, "-h") == 0) { print_help(); return 0; }
    if (strcmp(command, "help") == 0) { print_command_help(argc > 2 ? argv[2] : NULL); return 0; }
    int subargc = argc - 2;
    char **subargv = argv + 2;
#ifdef GROVE_HAS_SERVER
    if (strcmp(command, "server") == 0) {
        char *runtime = grove_home();
        if (runtime) { (void)setenv("GROVE_HOME", runtime, 1); free(runtime); }
        return grove_server_main(subargc + 1, argv + 1);
    }
#endif
    if (strcmp(command, "fmt") == 0) {
        const char *path = "."; bool path_given = false; bool verbose = false;
        for (int i = 0; i < subargc; ++i) {
            if (strcmp(subargv[i], "--no-color") == 0) continue;
            if (strcmp(subargv[i], "-v") == 0 || strcmp(subargv[i], "--verbose") == 0) { verbose = true; continue; }
            if (subargv[i][0] == '-' || path_given) { die_usage("fmt accepts at most one path"); return 2; }
            path = subargv[i]; path_given = true;
        }
        int rc = grove_frontend_format_path(path, verbose);
        if (rc == 0) puts("fmt completed");
        return rc;
    }
    if (strcmp(command, "toolchain") == 0 || strcmp(command, "target") == 0 || strcmp(command, "cache") == 0)
        return invoke_gvc(command, subargc, subargv, NULL, NULL);
    if (strcmp(command, "compile") == 0 || strcmp(command, "build") == 0)
        return compile_file_mode("compile", subargc, subargv, false);
    if (strcmp(command, "run") == 0)
        return compile_file_mode("compile", subargc, subargv, true);
    if (strcmp(command, "check") == 0 || strcmp(command, "lint") == 0)
        return compile_file_mode("check", subargc, subargv, false);
    if (strcmp(command, "tokens") == 0 || strcmp(command, "ast") == 0 || strcmp(command, "macros") == 0 ||
        strcmp(command, "imports") == 0 || strcmp(command, "ir") == 0)
        return command_inspect_frontend(command, subargc, subargv);
    die_usage("unknown command");
    return 2;
}

int main(int argc, char **argv) { return grove_frontend_main(argc, argv); }

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include "cli_internal.h"

bool grove_cli_ends_with(const char *s, const char *suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcmp(s + a - b, suffix) == 0;
}

static char *default_single_file_executable(const char *input_path) {
    char *base = grove_path_replace_extension(input_path, "");
    if (!base || strchr(base, '/')) return base;
    size_t n = strlen(base);
    char *out = malloc(n + 3);
    if (!out) abort();
    out[0] = '.'; out[1] = '/';
    memcpy(out + 2, base, n + 1);
    free(base);
    return out;
}

bool grove_cli_parse_emit_kind(GroveCompiler *c, const char *kind) {
    if (strcmp(kind, "exe") == 0) c->cfg.output = GROVE_OUT_EXE;
    else if (strcmp(kind, "obj") == 0) c->cfg.output = GROVE_OUT_OBJECT;
    else if (strcmp(kind, "llvm-ir") == 0) c->cfg.output = GROVE_OUT_LLVM_IR;
    else {
        fprintf(stderr, "grove: invalid --emit kind '%s' (expected exe, obj, or llvm-ir)\n", kind);
        return false;
    }
    return true;
}

static bool action_requires_source(GroveCliAction action) {
    return action == GROVE_CLI_BUILD || action == GROVE_CLI_RUN ||
           action == GROVE_CLI_CHECK || action == GROVE_CLI_COMPILE ||
           action == GROVE_CLI_TOKENS || action == GROVE_CLI_AST ||
           action == GROVE_CLI_MACROS || action == GROVE_CLI_IR ||
           action == GROVE_CLI_IMPORTS;
}

bool grove_cli_parse_options(GroveCompiler *c, int argc, char **argv, GroveCliAction *action) {
    c->cfg.output = GROVE_OUT_EXE;
    c->cfg.raw_dump_protocol = getenv("GROVE_RAW_DUMP_PROTOCOL") != NULL &&
                               strcmp(getenv("GROVE_RAW_DUMP_PROTOCOL"), "0") != 0;
    c->cfg.color = !c->cfg.raw_dump_protocol;
    c->cfg.opt_level = -1;
    grove_vec_push(&c->cfg.import_paths, strdup("."));
    *action = GROVE_CLI_BUILD;

    if (argc < 2) { grove_cli_print_help(c, stderr); return false; }
    int i = 1;
    while (i < argc) {
        if (strcmp(argv[i], "--no-color") == 0) { c->cfg.color = false; ++i; continue; }
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) { c->cfg.verbose = true; ++i; continue; }
        break;
    }
    if (i >= argc) { grove_cli_print_help(c, stderr); return false; }
    if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) { grove_cli_print_help(c, stdout); exit(0); }
    if (strcmp(argv[i], "-V") == 0 || strcmp(argv[i], "--version") == 0) { printf("%s\n", GROVE_VERSION_TEXT); exit(0); }
    if (strcmp(argv[i], "help") == 0) {
        grove_cli_print_command_help(c, i + 1 < argc ? argv[i + 1] : NULL, NULL);
        exit(0);
    }

    const char *command = argv[i++];
    if (strcmp(command, "build") == 0) { *action = GROVE_CLI_BUILD; c->cfg.output = GROVE_OUT_EXE; }
    else if (strcmp(command, "compile") == 0) { *action = GROVE_CLI_COMPILE; c->cfg.output = GROVE_OUT_EXE; }
    else if (strcmp(command, "run") == 0) { *action = GROVE_CLI_RUN; c->cfg.output = GROVE_OUT_RUN; }
    else if (strcmp(command, "check") == 0) { *action = GROVE_CLI_CHECK; c->cfg.output = GROVE_OUT_CHECK; }
    else if (strcmp(command, "tokens") == 0) { *action = GROVE_CLI_TOKENS; c->cfg.output = GROVE_OUT_TOKENS; }
    else if (strcmp(command, "ast") == 0) { *action = GROVE_CLI_AST; c->cfg.output = GROVE_OUT_AST; }
    else if (strcmp(command, "macros") == 0) { *action = GROVE_CLI_MACROS; c->cfg.output = GROVE_OUT_MACROS; }
    else if (strcmp(command, "ir") == 0) { *action = GROVE_CLI_IR; c->cfg.output = GROVE_OUT_IR_DUMP; }
    else if (strcmp(command, "imports") == 0) { *action = GROVE_CLI_IMPORTS; c->cfg.output = GROVE_OUT_IMPORTS; }
    else if (strcmp(command, "fmt") == 0) *action = GROVE_CLI_FMT;
    else if (strcmp(command, "toolchain") == 0) *action = GROVE_CLI_TOOLCHAIN;
    else if (strcmp(command, "target") == 0) *action = GROVE_CLI_TARGET;
    else if (strcmp(command, "cache") == 0) *action = GROVE_CLI_CACHE;
    else { fprintf(stderr, "grove: unknown command '%s'; use 'grove --help'\n", command); return false; }

    for (; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) { grove_cli_print_command_help(c, command, NULL); exit(0); }
        if (strcmp(arg, "--no-color") == 0) { c->cfg.color = false; continue; }
        if (strcmp(arg, "-v") == 0 || strcmp(arg, "--verbose") == 0) { c->cfg.verbose = true; continue; }
        if (strcmp(arg, "--Werror") == 0) { c->cfg.warnings_as_errors = true; c->cfg.warnings_as_errors_explicit = true; continue; }
        if (strcmp(arg, "-o") == 0 || strcmp(arg, "--output") == 0) {
            if (++i >= argc) { fprintf(stderr, "grove: %s needs a path\n", arg); return false; }
            c->cfg.output_path = argv[i]; continue;
        }
        if (strcmp(arg, "--depfile") == 0) {
            if (++i >= argc) { fputs("grove: --depfile needs a path\n", stderr); return false; }
            c->cfg.depfile_path = argv[i]; continue;
        }
        if (strcmp(arg, "-c") == 0) { c->cfg.output = GROVE_OUT_OBJECT; continue; }
        if (strcmp(arg, "--emit-llvm") == 0 || strcmp(arg, "-emit-llvm") == 0) { c->cfg.output = GROVE_OUT_LLVM_IR; continue; }
        if (strcmp(arg, "--emit") == 0) { if (++i >= argc || !grove_cli_parse_emit_kind(c, argv[i])) return false; continue; }
        if (strcmp(arg, "--release") == 0) { c->cfg.release = true; continue; }
        if (strcmp(arg, "--debug") == 0) { c->cfg.release = false; continue; }
        if (strcmp(arg, "--profile") == 0) {
            if (++i >= argc) { fputs("grove: --profile needs debug or release\n", stderr); return false; }
            if (strcmp(argv[i], "release") == 0) c->cfg.release = true;
            else if (strcmp(argv[i], "debug") == 0) c->cfg.release = false;
            else { fprintf(stderr, "grove: invalid profile '%s' (expected debug or release)\n", argv[i]); return false; }
            continue;
        }
        if (strcmp(arg, "--opt-level") == 0) {
            if (++i >= argc) { fputs("grove: --opt-level needs a value from 0 to 3\n", stderr); return false; }
            char *end = NULL;
            errno = 0;
            long level = strtol(argv[i], &end, 10);
            if (errno != 0 || !end || *end != '\0' || level < 0 || level > 3) {
                fprintf(stderr, "grove: invalid --opt-level '%s' (expected 0, 1, 2, or 3)\n", argv[i]);
                return false;
            }
            c->cfg.opt_level = (int)level;
            continue;
        }
        if (strcmp(arg, "-I") == 0 || strcmp(arg, "--import") == 0) {
            if (++i >= argc) { fprintf(stderr, "grove: %s needs a directory\n", arg); return false; }
            grove_vec_push(&c->cfg.import_paths, strdup(argv[i])); continue;
        }
        if (strncmp(arg, "-I", 2) == 0 && arg[2]) { grove_vec_push(&c->cfg.import_paths, strdup(arg + 2)); continue; }
        if (strcmp(arg, "--toolchain") == 0) { if (++i >= argc) { fputs("grove: --toolchain needs a directory\n", stderr); return false; } c->cfg.toolchain_path = argv[i]; continue; }
        if (strcmp(arg, "--core-manifest") == 0) { if (++i >= argc) { fputs("grove: --core-manifest needs a path\n", stderr); return false; } c->cfg.core_manifest_path = argv[i]; continue; }
        if (strcmp(arg, "--target") == 0) { if (++i >= argc) { fputs("grove: --target needs a triple\n", stderr); return false; } c->cfg.target_triple = argv[i]; c->cfg.target_explicit = true; continue; }
        if (strcmp(arg, "-shared") == 0) { c->cfg.shared = true; continue; }
        if (strcmp(arg, "--link-arg") == 0 || strcmp(arg, "-cf") == 0) { if (++i >= argc) { fprintf(stderr, "grove: %s needs an ld argument\n", arg); return false; } grove_vec_push(&c->cfg.linker_args, strdup(argv[i])); continue; }
        if (arg[0] == '-' && (strncmp(arg, "-l", 2) == 0 || strncmp(arg, "-L", 2) == 0)) { grove_vec_push(&c->cfg.linker_args, strdup(arg)); continue; }
        if (arg[0] == '-') { fprintf(stderr, "grove: unknown option '%s'\n", arg); return false; }
        if ((*action == GROVE_CLI_TOOLCHAIN || *action == GROVE_CLI_TARGET || *action == GROVE_CLI_CACHE) && !c->cfg.command_arg) { c->cfg.command_arg = arg; continue; }
        if (*action == GROVE_CLI_FMT && !c->cfg.input_path) { c->cfg.input_path = arg; continue; }
        if (!c->cfg.input_path) { c->cfg.input_path = arg; continue; }
        fprintf(stderr, "grove: command accepts one source file\n"); return false;
    }

    if (action_requires_source(*action)) {
        if (!c->cfg.input_path || !grove_cli_ends_with(c->cfg.input_path, ".gv")) {
            fprintf(stderr, "grove: %s requires an explicit .gv source file\n", command);
            return false;
        }
        if (*action == GROVE_CLI_RUN && !c->cfg.output_path) c->cfg.output_path = default_single_file_executable(c->cfg.input_path);
    }
    if (*action == GROVE_CLI_FMT && !c->cfg.input_path) c->cfg.input_path = ".";
    return grove_cli_setup_toolchain(c, argv[0]);
}

#define _POSIX_C_SOURCE 200809L
#include <grove/cli/cli.h>
#include <grove/version.h>

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void gvc_help(FILE *out) {
    fprintf(out,
        "Grove Compiler %s\n\n"
        "usage:\n"
        "  gvc compile <file.gv> [options]\n"
        "  gvc check <file.gv> [options]\n"
        "  gvc tokens <file.gv>\n"
        "  gvc ast <file.gv>\n"
        "  gvc macros <file.gv>\n"
        "  gvc imports <file.gv>\n"
        "  gvc ir <file.gv>\n"
        "  gvc toolchain [show|list|default|path|manifest|doctor]\n"
        "  gvc target [show|path|list]\n"
        "  gvc cache [path|stats|clean]\n\n"
        "commands:\n"
        "  compile   compile and link one Grove source file\n"
        "  check     parse, resolve, and type-check without output\n"
        "  tokens    emit the stable raw token protocol\n"
        "  ast       emit the stable raw source AST protocol\n"
        "  macros    emit the stable raw AST after macro expansion\n"
        "  imports   emit the stable raw import protocol\n"
        "  ir        emit textual LLVM IR\n\n"
        "compile options:\n"
        "  -o, --output PATH        output executable/object/IR path\n"
        "  -c                       emit an object file\n"
        "  --emit exe|obj|llvm-ir   choose compile output\n"
        "  --target TRIPLE          target triple\n"
        "  -I, --import DIR         add an import directory\n"
        "  --toolchain DIR          select toolchain/<name> directory\n"
        "  --core-manifest PATH     select CORE-MANIFEST.conf directly\n"
        "  -lNAME, -LDIR             pass direct ld library inputs\n"
        "  --link-arg ARG            pass one literal argument to target ld\n"
        "  -shared                  build a shared library\n"
        "  --release | --debug      select optimization profile\n"
        "  --no-color               accepted for scripts; gvc is uncolored\n\n"
        "protocol:\n"
        "  gvc tokens/ast/macros/imports are deliberately raw and stable for tools.\n"
        "  Use grove tokens/ast/macros/imports for readable colored presentation.\n"
        "  gvc ir and grove ir both print LLVM textual IR directly.\n"
        "  Toolchain paths are resolved only through CORE-MANIFEST.conf.\n",
        GROVE_VERSION);
}

int grove_gvc_cli_main(int argc, char **argv) {
    if (argc < 2) {
        gvc_help(stderr);
        return 2;
    }
    if (strcmp(argv[1], "-V") == 0 || strcmp(argv[1], "--version") == 0) {
        printf("gvc %s\n", GROVE_VERSION);
        return 0;
    }
    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 ||
        strcmp(argv[1], "help") == 0) {
        gvc_help(stdout);
        return 0;
    }
    if (strcmp(argv[1], "compile") != 0 && strcmp(argv[1], "check") != 0 &&
        strcmp(argv[1], "tokens") != 0 && strcmp(argv[1], "ast") != 0 &&
        strcmp(argv[1], "macros") != 0 && strcmp(argv[1], "imports") != 0 && strcmp(argv[1], "ir") != 0 &&
        strcmp(argv[1], "toolchain") != 0 && strcmp(argv[1], "target") != 0 &&
        strcmp(argv[1], "cache") != 0) {
        fprintf(stderr, "gvc: unknown raw compiler command '%s'; use 'gvc --help'\n", argv[1]);
        return 2;
    }

    /* gvc inspection is a protocol boundary: dumps are always raw, tab-delimited
       and uncolored. Compilation itself remains normal compiler behavior so the
       Grove frontend can retain its established colored diagnostics/UI. */
    bool dump_protocol = strcmp(argv[1], "tokens") == 0 ||
                         strcmp(argv[1], "ast") == 0 ||
                         strcmp(argv[1], "macros") == 0 ||
                         strcmp(argv[1], "imports") == 0;
    if (dump_protocol && setenv("GROVE_RAW_DUMP_PROTOCOL", "1", 1) != 0) {
        fputs("gvc: failed to initialize raw dump mode\n", stderr);
        return 2;
    }
    return grove_cli_main(argc, argv);
}

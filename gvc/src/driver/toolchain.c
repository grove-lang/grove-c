#include <grove/driver/session.h>
#include <grove/driver/toolchain.h>
#include <grove/toolchain/toolchain.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void apply_toolchain(GroveCompiler *compiler, GroveToolchain *toolchain) {
    grove_toolchain_dispose(&compiler->cfg.toolchain);
    compiler->cfg.toolchain = *toolchain;
    *toolchain = (GroveToolchain){0};
    compiler->cfg.core_path = compiler->cfg.toolchain.core_path;
    compiler->cfg.prelude_path = compiler->cfg.toolchain.prelude_path;
    compiler->cfg.std_path = compiler->cfg.toolchain.std_path;
    compiler->cfg.target_root = compiler->cfg.toolchain.target_root;
    compiler->cfg.cache_path = compiler->cfg.toolchain.cache_path;
    if (!compiler->cfg.target_explicit) compiler->cfg.target_triple = compiler->cfg.toolchain.target_triple;
}

bool grove_driver_select_toolchain(GroveCompiler *compiler,
                                   const GroveToolchainRequest *request,
                                   const char *argv0) {
    if (!compiler) return false;
    GroveToolchain selected = {0};
    char *error = NULL;
    if (!grove_toolchain_resolve(&selected, request, argv0, &error)) {
        fprintf(stderr, "grove: toolchain: %s\n", error ? error : "resolution failed");
        free(error);
        return false;
    }
    apply_toolchain(compiler, &selected);
    return true;
}

bool grove_driver_reselect_toolchain(GroveCompiler *compiler) {
    if (!compiler || !compiler->cfg.target_triple) return true;
    if (compiler->cfg.toolchain.target_triple &&
        strcmp(compiler->cfg.toolchain.target_triple, compiler->cfg.target_triple) == 0) {
        return true;
    }
    GroveToolchainRequest request = {
        .runtime_root = compiler->cfg.toolchain.runtime_root,
        .target_triple = compiler->cfg.target_triple,
    };
    return grove_driver_select_toolchain(compiler, &request, NULL);
}

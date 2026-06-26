#include "cli_internal.h"
#include <grove/driver/toolchain.h>

bool grove_cli_setup_toolchain(GroveCompiler *compiler, const char *argv0) {
    GroveToolchainRequest request = {
        .toolchain_path = compiler->cfg.toolchain_path,
        .manifest_path = compiler->cfg.core_manifest_path,
        .target_triple = compiler->cfg.target_explicit ? compiler->cfg.target_triple : NULL,
    };
    return grove_driver_select_toolchain(compiler, &request, argv0);
}

bool grove_cli_reselect_toolchain(GroveCompiler *compiler) {
    return grove_driver_reselect_toolchain(compiler);
}

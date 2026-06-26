#include <grove/driver/session.h>

#include <stdlib.h>

void grove_session_init(GroveCompiler *compiler) {
    *compiler = (GroveCompiler){0};
    grove_arena_init(&compiler->arena);
    compiler->cfg.color = true;
    compiler->cfg.opt_level = -1;
}

void grove_session_dispose(GroveCompiler *compiler) {
    if (!compiler) return;
    free(compiler->cfg.module_root);
    for (size_t i = 0; i < compiler->cfg.import_paths.len; ++i) free(compiler->cfg.import_paths.items[i]);
    for (size_t i = 0; i < compiler->cfg.linker_args.len; ++i) free(compiler->cfg.linker_args.items[i]);
    grove_vec_free(&compiler->cfg.import_paths);
    grove_vec_free(&compiler->cfg.linker_args);
    grove_vec_free(&compiler->diags);
    grove_vec_free(&compiler->sources);
    grove_vec_free(&compiler->modules);
    grove_vec_free(&compiler->macro_exports);
    grove_toolchain_dispose(&compiler->cfg.toolchain);
    grove_arena_free(&compiler->arena);
    *compiler = (GroveCompiler){0};
}

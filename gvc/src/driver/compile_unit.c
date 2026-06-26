#include "driver_internal.h"

#include <grove/ast/dump.h>
#include <grove/lex/lexer.h>
#include <grove/lex/token.h>

static int grove_driver_finish_failure(GroveCompiler *compiler) {
    grove_print_diags(compiler);
    return compiler->had_error ? 1 : 0;
}

int grove_driver_compile_file(GroveCompiler *compiler) {
    if (!compiler->cfg.input_path) {
        fprintf(stderr, "grove: no input source was selected\n");
        return 2;
    }

    GroveSource *source = grove_arena_alloc(&compiler->arena, sizeof(*source), _Alignof(GroveSource));
    if (!grove_source_read(compiler->cfg.input_path, source)) {
        fprintf(stderr, "grove: cannot read %s\n", compiler->cfg.input_path);
        return 1;
    }
    grove_vec_push(&compiler->sources, source);

    /* `root:` is anchored once, at the program entry point. Imports never
       change it while walking the module graph, so `root:shared:config` has
       the same meaning in every nested module. */
    if (!compiler->cfg.module_root) {
        char *canonical = grove_path_canonical_existing(source->path);
        compiler->cfg.module_root = grove_path_parent(canonical ? canonical : source->path);
        free(canonical);
    }

    GroveVec tokens = {0};
    grove_lex(compiler, source, &tokens);
    compiler->tokens = tokens;
    if (compiler->cfg.output == GROVE_OUT_TOKENS) {
        if (compiler->cfg.raw_dump_protocol) grove_dump_tokens_raw(&tokens);
        else grove_dump_tokens(&tokens, compiler->cfg.input_path, compiler->cfg.color);
        return grove_driver_finish_failure(compiler);
    }

    GroveAst *root = grove_parse_module(compiler, source, &tokens);
    grove_vec_push(&compiler->modules, root);
    if (compiler->cfg.output == GROVE_OUT_AST) {
        if (compiler->cfg.raw_dump_protocol) grove_dump_ast_raw(root);
        else grove_dump_ast(root, 0, compiler->cfg.color);
        return grove_driver_finish_failure(compiler);
    }

    grove_load_core(compiler);
    grove_resolve_modules(compiler, root);
    if (compiler->had_error) return grove_driver_finish_failure(compiler);
    /* The dependency graph belongs to the compiler: imports have now been
       resolved canonically, including prelude/core/std and transitive modules. */
    if (!grove_driver_write_depfile(compiler)) return grove_driver_finish_failure(compiler);
    if (compiler->cfg.output == GROVE_OUT_IMPORTS) {
        if (compiler->cfg.raw_dump_protocol) grove_dump_imports_raw(compiler, root);
        else grove_dump_imports(compiler, root);
        return grove_driver_finish_failure(compiler);
    }

    grove_lower_module(compiler, root);
    if (compiler->had_error) return grove_driver_finish_failure(compiler);
    if (compiler->cfg.output == GROVE_OUT_AST) {
        if (compiler->cfg.raw_dump_protocol) grove_dump_ast_raw(root);
        else grove_dump_ast(root, 0, compiler->cfg.color);
        return grove_driver_finish_failure(compiler);
    }
    if (compiler->cfg.output == GROVE_OUT_MACROS) {
        /* Macro lowering owns expansion, lexical scope handling, and removal
           of declarations that exist only at compile time.  Dump exactly that
           post-expansion tree before semantic normalization/code generation. */
        if (compiler->cfg.raw_dump_protocol) grove_dump_ast_raw(root);
        else grove_dump_macro_expansion(root, compiler->cfg.color);
        return grove_driver_finish_failure(compiler);
    }

    for (size_t index = 0; index < compiler->modules.len; ++index) {
        grove_sema_module(compiler, compiler->modules.items[index]);
    }
    if (!compiler->had_error) grove_resolve_all_call_targets(compiler);
    /* Constant folding must run after semantic resolution: AST_NAME then carries
       the declaration identity of a global const, which keeps propagation lexical
       across imports, shadowing, and generic instantiations. */
    if (!compiler->had_error) grove_lower_fold_global_consts(compiler, root);
    if (!compiler->had_error) grove_sema_emit_quality_warnings(compiler);
    if (compiler->had_error || compiler->cfg.output == GROVE_OUT_CHECK) return grove_driver_finish_failure(compiler);

    GroveIrModule ir;
    if (!grove_ir_build(compiler, root, &ir) || !grove_ir_verify(compiler, &ir)) {
        grove_ir_module_free(&ir);
        return grove_driver_finish_failure(compiler);
    }
    /* `ir` is intentionally LLVM textual IR, not Grove's private builder dump.
       Both `gvc ir` and `grove ir` reach the backend below, where LLVM prints
       the exact module that would otherwise be emitted. */

    bool ok = grove_backend_emit(compiler, &ir);
    grove_ir_module_free(&ir);
    grove_print_diags(compiler);
    if (!ok) return 1;
    if (compiler->cfg.output == GROVE_OUT_RUN) return grove_driver_run_artifact(compiler->cfg.output_path);
    return compiler->had_error ? 1 : 0;
}

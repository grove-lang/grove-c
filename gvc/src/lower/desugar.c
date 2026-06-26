#include "lower_internal.h"

/* Declarative macros are source-level templates. Desugaring expands them
   while declarations are visible, removes declarations, then rejects template
   syntax that escaped expansion. */
static void grove_lower_index_public_module_macros(GroveCompiler *compiler, GroveAst *module) {
    if (!compiler || !module || module->kind != AST_MODULE) return;
    for (size_t i = 0; i < module->children.len; ++i) {
        GroveAst *item = module->children.items[i];
        /* Local and associated macros have lexical/type-member lookup only.
           A selected `use` can import only a public module-level macro. */
        if (!item || item->kind != AST_MACRO || item->macro_scope != module) continue;
        bool present = false;
        for (size_t j = 0; j < compiler->macro_exports.len; ++j) {
            if (compiler->macro_exports.items[j] == item) { present = true; break; }
        }
        if (!present) grove_vec_push(&compiler->macro_exports, item);
    }
}

bool grove_lower_desugar(GroveCompiler *compiler, GroveAst *root) {
    (void)root;

    for (size_t index = 0; index < compiler->modules.len; ++index) {
        grove_lower_validate_macro_declarations(compiler, compiler->modules.items[index]);
    }
    /* Invalid macro declarations must not be expanded.  Besides avoiding
       meaningless follow-on errors, this keeps malformed templates out of
       ordinary semantic analysis entirely. */
    if (compiler->had_error) return false;
    for (size_t index = 0; index < compiler->modules.len; ++index) {
        grove_lower_index_public_module_macros(compiler, compiler->modules.items[index]);
        grove_lower_expand_declarations(compiler, compiler->modules.items[index]);
    }
    for (size_t index = 0; index < compiler->modules.len; ++index) {
        grove_lower_strip_macro_declarations(compiler->modules.items[index]);
    }
    for (size_t index = 0; index < compiler->modules.len; ++index) {
        grove_lower_validate_no_macro_placeholders(compiler, compiler->modules.items[index]);
    }
    return !compiler->had_error;
}

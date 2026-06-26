#include "lower_internal.h"

static void grove_lower_expand_node(GroveCompiler *compiler, GroveAst *module,
                                    GroveAst *node, GroveMacroScope *scope) {
    if (!node) return;
    switch (node->kind) {
        case AST_MACRO:
            /* Macro templates are syntax, not runtime AST. Their replacement
               is cloned only at invocation, never lowered in-place. */
            return;
        case AST_FUNCTION:
        case AST_UNIT_FN:
            if (node->a) grove_lower_expand_block_scoped(compiler, module, node->a, scope);
            return;
        case AST_VAR:
            /* Module constants are declarations rather than block statements,
               but their initializer is still an ordinary expression.  Expand
               it in the module macro environment before semantic analysis so
               imports provided by the prelude behave identically in a global
               initializer and inside a function.  This is intentionally not
               tied to any macro name or constant type. */
            node->a = grove_lower_expand_expression_scoped(compiler, module, scope, node->a);
            return;
        case AST_TRAIT_IMPL:
        case AST_STRUCT:
        case AST_DATA:
        case AST_ENUM:
        case AST_TRAIT:
        case AST_MODULE:
            for (size_t i = 0; i < node->children.len; ++i)
                grove_lower_expand_node(compiler, module, node->children.items[i], scope);
            return;
        default:
            /* Nested declarations are only legal inside a block, where the
               block expander owns their macro scope. */
            return;
    }
}

void grove_lower_expand_declarations(GroveCompiler *compiler, GroveAst *module) {
    if (!module || module->kind != AST_MODULE) return;
    grove_lower_expand_node(compiler, module, module, NULL);
}

static void grove_lower_strip_macros_in_node(GroveAst *node) {
    if (!node) return;
    if (node->kind == AST_MACRO) return;
    if (node->kind == AST_BLOCK || node->kind == AST_MODULE || node->kind == AST_STRUCT ||
        node->kind == AST_DATA || node->kind == AST_ENUM || node->kind == AST_TRAIT ||
        node->kind == AST_TRAIT_IMPL) {
        GroveVec kept = {0};
        for (size_t i = 0; i < node->children.len; ++i) {
            GroveAst *child = node->children.items[i];
            if (grove_lower_is_macro_decl(child)) continue;
            grove_lower_strip_macros_in_node(child);
            grove_vec_push(&kept, child);
        }
        node->children = kept;
    }
    if (node->a) grove_lower_strip_macros_in_node(node->a);
    if (node->b) grove_lower_strip_macros_in_node(node->b);
    /* `c` can be a non-owning owner link for methods; it must not be walked. */
}

void grove_lower_strip_macro_declarations(GroveAst *module) {
    grove_lower_strip_macros_in_node(module);
}

static void grove_lower_validate_placeholders_node(GroveCompiler *compiler, GroveAst *node) {
    if (!node || node->kind == AST_MACRO) return;
    if (node->kind == AST_FUNCTION || node->kind == AST_UNIT_FN) {
        if (node->a && grove_lower_contains_macro_placeholder(node->a))
            grove_lower_diagnose_macro_placeholders(compiler, node->a);
        return;
    }
    if (node->kind == AST_BLOCK) {
        if (grove_lower_contains_macro_placeholder(node))
            grove_lower_diagnose_macro_placeholders(compiler, node);
        return;
    }
    for (size_t i = 0; i < node->children.len; ++i)
        grove_lower_validate_placeholders_node(compiler, node->children.items[i]);
}

void grove_lower_validate_no_macro_placeholders(GroveCompiler *compiler, GroveAst *module) {
    grove_lower_validate_placeholders_node(compiler, module);
}

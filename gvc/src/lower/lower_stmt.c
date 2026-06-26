#include "lower_internal.h"

static bool grove_lower_delete_macro_from_current_scope(GroveMacroScope *scope, GroveStr name) {
    if (!scope || !name.data) return false;
    bool removed = false;
    for (size_t i = 0; i < scope->macros.len;) {
        GroveAst *macro = scope->macros.items[i];
        if (macro && grove_str_eq(macro->name, name)) {
            memmove(&scope->macros.items[i], &scope->macros.items[i + 1],
                    (scope->macros.len - i - 1) * sizeof(*scope->macros.items));
            scope->macros.len--;
            removed = true;
            continue;
        }
        i++;
    }
    return removed;
}

static void grove_lower_strip_block_local_macros(GroveAst *block) {
    if (!block || block->kind != AST_BLOCK) return;
    GroveVec kept = {0};
    for (size_t i = 0; i < block->children.len; ++i) {
        GroveAst *statement = block->children.items[i];
        if (!grove_lower_is_macro_decl(statement)) grove_vec_push(&kept, statement);
    }
    block->children = kept;
}

void grove_lower_expand_nested_with_prelude_scoped(GroveCompiler *compiler, GroveAst *module,
                                                    GroveMacroScope *scope, GroveAst *node,
                                                    GroveVec *prelude) {
    if (!node) return;
    if (node->kind == AST_BLOCK) {
        grove_lower_expand_block_scoped(compiler, module, node, scope);
        return;
    }

    /* A prelude belongs to the surrounding statement, never to a nested block.
       Nested blocks recursively own their own temporary storage/lifetime. */
    switch (node->kind) {
        case AST_EXPR_STMT:
        case AST_VAR:
        case AST_RETURN:
            node->a = grove_lower_expand_expression_with_prelude_scoped(compiler, module, scope, node->a, prelude);
            return;
        case AST_DEFER: {
            /* Defer accepts the same statement macros as normal statement
               position. `defer println(...)` must retain println's complete
               statement expansion and execute it later, rather than forcing
               the macro through expression-only expansion. */
            if (node->a && node->a->kind == AST_BLOCK) {
                grove_lower_expand_block_scoped(compiler, module, node->a, scope);
                return;
            }
            if (node->a && node->a->kind == AST_CALL) {
                GroveAst temp = {0};
                temp.kind = AST_EXPR_STMT;
                temp.span = node->a->span;
                temp.a = node->a;
                GroveVec expanded = {0};
                if (grove_lower_expand_statement_macro_scoped(compiler, module, scope, &temp, &expanded)) {
                    GroveAst *block = grove_ast(compiler, AST_BLOCK, node->a->span);
                    block->children = expanded;
                    node->a = block;
                    grove_lower_expand_block_scoped(compiler, module, block, scope);
                    return;
                }
                grove_vec_free(&expanded);
            }
            node->a = grove_lower_expand_expression_with_prelude_scoped(compiler, module, scope, node->a, prelude);
            return;
        }
        case AST_ASSIGN:
            node->a = grove_lower_expand_expression_with_prelude_scoped(compiler, module, scope, node->a, prelude);
            node->b = grove_lower_expand_expression_with_prelude_scoped(compiler, module, scope, node->b, prelude);
            return;
        case AST_IF:
        case AST_COMPTIME_IF:
            node->a = grove_lower_expand_expression_with_prelude_scoped(compiler, module, scope, node->a, prelude);
            grove_lower_expand_nested_scoped(compiler, module, scope, node->b);
            grove_lower_expand_nested_scoped(compiler, module, scope, node->c);
            return;
        case AST_FOR:
            node->a = grove_lower_expand_expression_with_prelude_scoped(compiler, module, scope, node->a, prelude);
            grove_lower_expand_nested_scoped(compiler, module, scope, node->b);
            return;
        case AST_MATCH:
        case AST_WHEN:
            node->a = grove_lower_expand_expression_with_prelude_scoped(compiler, module, scope, node->a, prelude);
            for (size_t i = 0; i < node->children.len; ++i) {
                GroveAst *arm = node->children.items[i];
                /* The direct arm body becomes a block during lowering.  Carry
                   expression-position information so its last expression is
                   retained as a value instead of discarded as a statement. */
                if (arm && arm->kind == AST_MATCH_ARM) arm->flag = node->flag;
                grove_lower_expand_nested_scoped(compiler, module, scope, arm);
            }
            return;
        case AST_MATCH_ARM:
            /* A match arm can have a braced statement block or one direct
               expression (`Pattern => emit(...)`). The latter is normalized
               into a block so it receives the same statement-local prelude. */
            if (node->b && node->b->kind == AST_BLOCK) {
                grove_lower_expand_block_scoped(compiler, module, node->b, scope);
            } else if (node->b) {
                GroveAst *body = grove_ast(compiler, AST_BLOCK, node->b->span);
                GroveAst *statement = grove_ast(compiler, AST_EXPR_STMT, node->b->span);
                statement->a = node->b;
                statement->flag = node->flag;
                grove_vec_push(&body->children, statement);
                node->b = body;
                grove_lower_expand_block_scoped(compiler, module, body, scope);
            }
            return;
        case AST_FUNCTION:
        case AST_UNIT_FN:
            if (node->a) grove_lower_expand_block_scoped(compiler, module, node->a, scope);
            return;
        default:
            return;
    }
}

void grove_lower_expand_nested_scoped(GroveCompiler *compiler, GroveAst *module,
                                      GroveMacroScope *scope, GroveAst *node) {
    grove_lower_expand_nested_with_prelude_scoped(compiler, module, scope, node, NULL);
}

void grove_lower_expand_block_scoped(GroveCompiler *compiler, GroveAst *module,
                                     GroveAst *block, GroveMacroScope *parent_scope) {
    if (!block || block->kind != AST_BLOCK) return;

    /* Macro declarations obey textual order in a lexical block, exactly like
       Rust's macro_rules! items. The declarations stay in `current` across
       fixed-point passes so generated calls can still resolve them, then are
       stripped once no statement macro remains. */
    GroveVec current = block->children;
    for (unsigned pass = 0; pass < 256; ++pass) {
        GroveMacroScope scope = { .block = block, .parent = parent_scope };
        GroveVec next = {0};
        bool changed = false;
        for (size_t i = 0; i < current.len; ++i) {
            GroveAst *statement = current.items[i];
            if (grove_lower_is_macro_decl(statement)) {
                grove_vec_push(&scope.macros, statement);
                grove_vec_push(&next, statement);
                continue;
            }
            if (statement && statement->kind == AST_DELETE && statement->a && statement->a->kind == AST_NAME) {
                /* Macro scopes are compile-time lexical scopes. Deleting a
                   macro affects only later calls in this exact block; parent
                   scopes remain untouched just like runtime name deletion. */
                if (grove_lower_delete_macro_from_current_scope(&scope, statement->a->name))
                    statement->is_capture = true;
            }
            if (grove_lower_expand_statement_macro_scoped(compiler, module, &scope, statement, &next)) {
                changed = true;
                continue;
            }
            GroveVec prelude = {0};
            grove_lower_expand_nested_with_prelude_scoped(compiler, module, &scope, statement, &prelude);
            for (size_t pi = 0; pi < prelude.len; ++pi) grove_vec_push(&next, prelude.items[pi]);
            grove_vec_push(&next, statement);
        }
        current = next;
        if (!changed) {
            block->children = current;
            grove_lower_strip_block_local_macros(block);
            return;
        }
    }
    grove_diag(compiler, GROVE_DIAG_ERROR, "E266", block->span,
               "break the recursive statement-macro expansion", "macro expansion recursion limit reached");
    block->children = current;
    grove_lower_strip_block_local_macros(block);
}

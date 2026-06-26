#include "sema_internal.h"
#include <grove/analysis/directives.h>

/* Warning emission is deliberately a second, read-only pass. Resolution owns
 * use edges; this pass only interprets those edges under lexical policy. */

typedef struct WarningPolicy {
    uint32_t suppressed;
} WarningPolicy;

static bool warning_path_is_inside(const char *path, const char *root) {
    if (!path || !root || !*path || !*root) return false;
    size_t n = strlen(root);
    return strncmp(path, root, n) == 0 && (path[n] == '\0' || path[n] == '/');
}

static bool warning_is_runtime_module(const GroveCompiler *c, const GroveAst *module) {
    if (!c || !module || !module->span.path) return false;
    return warning_path_is_inside(module->span.path, c->cfg.core_path) ||
           warning_path_is_inside(module->span.path, c->cfg.std_path);
}

static bool warning_seen(GroveVec *seen, const GroveAst *node) {
    for (size_t i = 0; seen && i < seen->len; ++i)
        if (seen->items[i] == node) return true;
    if (seen) grove_vec_push(seen, (void *)node);
    return false;
}

static bool warning_name_is_suppressed(GroveStr name) {
    return name.data && name.len && name.data[0] == '_';
}

static bool warning_has_structural_c(const GroveAst *node) {
    return node && (node->kind == AST_IF || node->kind == AST_COMPTIME_IF ||
                    node->kind == AST_RANGE);
}

static bool warning_tracks_decl(const GroveAst *node) {
    if (!node || node->is_generated || node->is_pub || node->is_export ||
        warning_name_is_suppressed(node->name)) return false;
    /* Generic parameters are compile-time binders. They do not introduce a
       runtime value that can be read, so W102 is meaningless for all generic
       forms: type parameters, const generics, and packs. */
    if (node->kind == AST_PARAM && grove_sema_is_scope_generic_param_node((GroveAst *)node))
        return false;
    /* A public or exported binding is part of the module API: use may occur in
       another compilation unit, so local use counting must never diagnose it
       as dead. Only lexical bindings and private declarations participate. */
    return node->kind == AST_VAR || node->kind == AST_PARAM;
}

static WarningPolicy warning_policy_for_node(WarningPolicy inherited, const GroveAst *node) {
    inherited.suppressed |= grove_sema_warning_mask_for_node(node);
    return inherited;
}

static void warning_reset_uses(GroveAst *node, GroveVec *seen) {
    if (!node || warning_seen(seen, node)) return;
    if (warning_tracks_decl(node)) node->use_count = 0;
    warning_reset_uses(node->a, seen);
    warning_reset_uses(node->b, seen);
    if (warning_has_structural_c(node)) warning_reset_uses(node->c, seen);
    for (size_t i = 0; i < node->children.len; ++i)
        warning_reset_uses(node->children.items[i], seen);
}

static void warning_count_uses(GroveAst *node, GroveVec *seen) {
    if (!node || warning_seen(seen, node)) return;
    if (node->kind == AST_NAME && warning_tracks_decl(node->binding_decl))
        node->binding_decl->use_count++;
    warning_count_uses(node->a, seen);
    warning_count_uses(node->b, seen);
    if (warning_has_structural_c(node)) warning_count_uses(node->c, seen);
    for (size_t i = 0; i < node->children.len; ++i)
        warning_count_uses(node->children.items[i], seen);
}

/* Generated nested views can revisit a declaration. Deduplicate using source
 * identity rather than AST pointer identity, which is unstable after lowering. */
static bool warning_diagnostic_already_emitted(const GroveCompiler *c,
                                               const char *code, GroveSpan span) {
    for (size_t i = 0; c && i < c->diags.len; ++i) {
        const GroveDiag *diag = c->diags.items[i];
        if (!diag || diag->level != GROVE_DIAG_WARNING) continue;
        if (strcmp(diag->code, code) != 0) continue;
        if (diag->span.start == span.start && diag->span.end == span.end &&
            diag->span.path == span.path) return true;
    }
    return false;
}

static void warning_emit_unused(GroveCompiler *c, GroveAst *decl, WarningPolicy policy) {
    if ((policy.suppressed & GROVE_WARNING_UNUSED) || !warning_tracks_decl(decl) || decl->use_count) return;
    const char *code = decl->kind == AST_PARAM ? "W102" : "W101";
    if (warning_diagnostic_already_emitted(c, code, decl->span)) return;
    if (decl->kind == AST_PARAM) {
        grove_diag(c, GROVE_DIAG_WARNING, "W102", decl->span,
                   "rename it to begin with '_' when it is intentionally unused",
                   "unused parameter '%.*s'", (int)decl->name.len, decl->name.data);
    } else {
        grove_diag(c, GROVE_DIAG_WARNING, "W101", decl->span,
                   "remove it or rename it to begin with '_' when it is intentionally unused",
                   "unused local binding '%.*s'", (int)decl->name.len, decl->name.data);
    }
}

static void warning_walk_node(GroveCompiler *c, GroveAst *node, GroveVec *seen, WarningPolicy policy);

static void warning_walk_block(GroveCompiler *c, GroveAst *block, GroveVec *seen, WarningPolicy policy) {
    if (!block || warning_seen(seen, block)) return;
    policy = warning_policy_for_node(policy, block);
    bool terminated = false;
    for (size_t i = 0; i < block->children.len; ++i) {
        GroveAst *statement = block->children.items[i];
        if (!statement || statement->kind == AST_ATTR) continue;
        if (terminated && !(policy.suppressed & GROVE_WARNING_UNREACHABLE) &&
            !statement->warning_unreachable_emitted) {
            statement->warning_unreachable_emitted = true;
            if (!warning_diagnostic_already_emitted(c, "W103", statement->span)) {
                grove_diag(c, GROVE_DIAG_WARNING, "W103", statement->span,
                           "remove the statement or restructure control flow",
                           "unreachable statement");
            }
        }
        warning_walk_node(c, statement, seen, policy);
        if (grove_sema_stmt_guarantees_return(statement)) terminated = true;
    }
}

static void warning_walk_function(GroveCompiler *c, GroveAst *function, GroveVec *seen, WarningPolicy policy) {
    if (!function || warning_seen(seen, function)) return;
    policy = warning_policy_for_node(policy, function);
    for (size_t i = 0; i < function->children.len; ++i) {
        GroveAst *item = function->children.items[i];
        if (!item || item->kind == AST_ATTR) continue;
        if (item->kind == AST_PARAM) warning_emit_unused(c, item, policy);
        else warning_walk_node(c, item, seen, policy);
    }
    if (function->a && function->a->kind == AST_BLOCK)
        warning_walk_block(c, function->a, seen, policy);
    else warning_walk_node(c, function->a, seen, policy);
}

static void warning_walk_node(GroveCompiler *c, GroveAst *node, GroveVec *seen, WarningPolicy policy) {
    if (!node) return;
    if (node->kind == AST_FUNCTION || node->kind == AST_UNIT_FN) {
        warning_walk_function(c, node, seen, policy);
        return;
    }
    if (node->kind == AST_BLOCK) {
        warning_walk_block(c, node, seen, policy);
        return;
    }
    if (warning_seen(seen, node)) return;
    policy = warning_policy_for_node(policy, node);
    if (node->kind == AST_VAR) warning_emit_unused(c, node, policy);
    warning_walk_node(c, node->a, seen, policy);
    warning_walk_node(c, node->b, seen, policy);
    if (warning_has_structural_c(node)) warning_walk_node(c, node->c, seen, policy);
    for (size_t i = 0; i < node->children.len; ++i) {
        GroveAst *child = node->children.items[i];
        if (child && child->kind != AST_ATTR) warning_walk_node(c, child, seen, policy);
    }
}

void grove_sema_emit_quality_warnings(GroveCompiler *c) {
    if (!c || c->had_error || c->warnings_emitted) return;
    c->warnings_emitted = true;
    GroveVec seen = {0};
    for (size_t i = 0; i < c->modules.len; ++i) {
        GroveAst *module = c->modules.items[i];
        if (module && !warning_is_runtime_module(c, module)) warning_reset_uses(module, &seen);
    }
    grove_vec_free(&seen);
    seen = (GroveVec){0};
    for (size_t i = 0; i < c->modules.len; ++i) {
        GroveAst *module = c->modules.items[i];
        if (module && !warning_is_runtime_module(c, module)) warning_count_uses(module, &seen);
    }
    grove_vec_free(&seen);
    seen = (GroveVec){0};
    for (size_t i = 0; i < c->modules.len; ++i) {
        GroveAst *module = c->modules.items[i];
        if (!module || warning_is_runtime_module(c, module)) continue;
        warning_walk_node(c, module, &seen, (WarningPolicy){0});
    }
    grove_vec_free(&seen);
}

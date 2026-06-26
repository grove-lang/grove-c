#include "lower_internal.h"

/* Post-sema global constant propagation.  At this point every AST_NAME has a
 * declaration identity, so folding is lexical and module-safe: no lookup by
 * spelling and no special case for a particular module.  The pass replaces
 * only values that are provably pure constant expressions and leaves calls,
 * allocations and mutable/local bindings untouched. */
static bool fold_active(GroveAst *decl, GroveVec *active) {
    for (size_t i = 0; active && i < active->len; ++i)
        if (active->items[i] == decl) return true;
    return false;
}

static GroveAst *clone_expr(GroveCompiler *c, GroveAst *node, GroveVec *active);

/* A global constant is substituted only when its initializer is a pure,
 * compile-time expression. This is deliberately structural: it does not know
 * any library name, intrinsic, or user function, so adding an API cannot turn
 * a side effect into a folded expression by accident. */
static bool foldable_expr(GroveAst *node, GroveVec *active) {
    if (!node) return false;
    GroveAst *decl = node->binding_decl ? node->binding_decl : node->c;
    switch (node->kind) {
        case AST_INT:
        case AST_FLOAT:
        case AST_BOOL:
        case AST_STRING:
        case AST_UNIT:
            return true;
        case AST_NAME:
        case AST_STATIC_ACCESS:
            if (!decl || decl->kind != AST_VAR || !decl->is_const || decl->is_local || !decl->a)
                return false;
            if (fold_active(decl, active)) return false;
            grove_vec_push(active, decl);
            bool ok = foldable_expr(decl->a, active);
            active->len--;
            return ok;
        case AST_UNARY:
        case AST_CAST:
            return foldable_expr(node->a, active);
        case AST_TERNARY:
            return foldable_expr(node->a, active) && foldable_expr(node->b, active) && foldable_expr(node->c, active);
        case AST_BINARY:
            return foldable_expr(node->a, active) && foldable_expr(node->b, active);
        case AST_TUPLE:
        case AST_ARRAY_LITERAL:
            for (size_t i = 0; i < node->children.len; ++i)
                if (!foldable_expr(node->children.items[i], active)) return false;
            return true;
        case AST_REPEATED_ARRAY:
            return foldable_expr(node->a, active) && foldable_expr(node->b, active);
        default:
            return false;
    }
}

static GroveAst *new_int(GroveCompiler *c, GroveAst *from, uint64_t value) {
    GroveAst *out = grove_ast(c, AST_INT, from ? from->span : (GroveSpan){0});
    out->int_value = value; out->type = from ? from->type : NULL; return out;
}
static GroveAst *new_bool(GroveCompiler *c, GroveAst *from, bool value) {
    GroveAst *out = grove_ast(c, AST_BOOL, from ? from->span : (GroveSpan){0});
    out->flag = value; out->type = from ? from->type : NULL; return out;
}

static bool int_binary(GroveAst *node, uint64_t a, uint64_t b, uint64_t *out) {
    if (grove_str_eq_c(node->name, "+")) *out = a + b;
    else if (grove_str_eq_c(node->name, "-")) *out = a - b;
    else if (grove_str_eq_c(node->name, "*")) *out = a * b;
    else if (grove_str_eq_c(node->name, "/")) { if (!b) return false; *out = a / b; }
    else if (grove_str_eq_c(node->name, "%")) { if (!b) return false; *out = a % b; }
    else if (grove_str_eq_c(node->name, "&")) *out = a & b;
    else if (grove_str_eq_c(node->name, "|")) *out = a | b;
    else if (grove_str_eq_c(node->name, "^")) *out = a ^ b;
    else if (grove_str_eq_c(node->name, "<<")) *out = a << b;
    else if (grove_str_eq_c(node->name, ">>")) *out = a >> b;
    else return false;
    return true;
}

static GroveAst *fold_binary(GroveCompiler *c, GroveAst *out) {
    if (!out || !out->a || !out->b) return out;
    if (out->a->kind == AST_INT && out->b->kind == AST_INT) {
        uint64_t value = 0;
        if (int_binary(out, out->a->int_value, out->b->int_value, &value)) return new_int(c, out, value);
        if (grove_str_eq_c(out->name, "==")) return new_bool(c, out, out->a->int_value == out->b->int_value);
        if (grove_str_eq_c(out->name, "!=")) return new_bool(c, out, out->a->int_value != out->b->int_value);
        if (grove_str_eq_c(out->name, "<")) return new_bool(c, out, out->a->int_value < out->b->int_value);
        if (grove_str_eq_c(out->name, "<=")) return new_bool(c, out, out->a->int_value <= out->b->int_value);
        if (grove_str_eq_c(out->name, ">")) return new_bool(c, out, out->a->int_value > out->b->int_value);
        if (grove_str_eq_c(out->name, ">=")) return new_bool(c, out, out->a->int_value >= out->b->int_value);
    }
    if (out->a->kind == AST_BOOL && out->b->kind == AST_BOOL) {
        if (grove_str_eq_c(out->name, "and")) return new_bool(c, out, out->a->flag && out->b->flag);
        if (grove_str_eq_c(out->name, "or")) return new_bool(c, out, out->a->flag || out->b->flag);
        if (grove_str_eq_c(out->name, "==")) return new_bool(c, out, out->a->flag == out->b->flag);
        if (grove_str_eq_c(out->name, "!=")) return new_bool(c, out, out->a->flag != out->b->flag);
    }
    return out;
}

static GroveAst *clone_expr(GroveCompiler *c, GroveAst *node, GroveVec *active) {
    if (!node) return NULL;
    GroveAst *decl = node->binding_decl ? node->binding_decl : node->c;
    if ((node->kind == AST_NAME || node->kind == AST_STATIC_ACCESS) &&
        decl && decl->kind == AST_VAR && decl->is_const && !decl->is_local && decl->a) {
        if (fold_active(decl, active) || !foldable_expr(decl->a, active)) return NULL;
        grove_vec_push(active, decl);
        GroveAst *value = clone_expr(c, decl->a, active);
        active->len--;
        return value;
    }
    GroveAst *out = grove_ast(c, node->kind, node->span);
    *out = *node;
    out->a = clone_expr(c, node->a, active);
    out->b = clone_expr(c, node->b, active);
    /* c can carry declaration/owner metadata for calls; only clone tree c for
     * actual expression nodes where it is not a non-owning resolved link. */
    out->c = node->c;
    out->children = (GroveVec){0};
    for (size_t i = 0; i < node->children.len; ++i) {
        GroveAst *child = node->children.items[i];
        GroveAst *copy = child;
        if (child && (child->kind != AST_ATTR && child->kind != AST_PARAM && child->kind != AST_FIELD && child->kind != AST_VARIANT && child->kind != AST_FUNCTION && child->kind != AST_MACRO))
            copy = clone_expr(c, child, active);
        grove_vec_push(&out->children, copy);
    }
    if (out->kind == AST_TERNARY && out->a && out->a->kind == AST_BOOL)
        return out->a->flag ? out->b : out->c;
    if (out->kind == AST_BINARY) return fold_binary(c, out);
    if (out->kind == AST_UNARY && out->a) {
        if (grove_str_eq_c(out->name, "-") && out->a->kind == AST_INT) { out->a->int_value = (uint64_t)(-(int64_t)out->a->int_value); return out->a; }
        if (grove_str_eq_c(out->name, "not") && out->a->kind == AST_BOOL) return new_bool(c, out, !out->a->flag);
    }
    return out;
}

static void fold_node(GroveCompiler *c, GroveAst *node, GroveVec *active) {
    if (!node) return;
    switch (node->kind) {
        case AST_FUNCTION:
        case AST_UNIT_FN:
        case AST_BLOCK:
        case AST_MATCH_ARM:
            for (size_t i = 0; i < node->children.len; ++i) fold_node(c, node->children.items[i], active);
            break;
        default: break;
    }
    if (node->kind == AST_VAR || node->kind == AST_RETURN || node->kind == AST_EXPR_STMT || node->kind == AST_DEFER) {
        node->a = clone_expr(c, node->a, active);
    } else if (node->kind == AST_ASSIGN) {
        node->a = clone_expr(c, node->a, active); node->b = clone_expr(c, node->b, active);
    } else if (node->kind == AST_IF || node->kind == AST_COMPTIME_IF || node->kind == AST_FOR || node->kind == AST_MATCH || node->kind == AST_WHEN) {
        node->a = clone_expr(c, node->a, active); fold_node(c, node->b, active); fold_node(c, node->c, active);
    }
}

void grove_lower_fold_global_consts(GroveCompiler *compiler, GroveAst *root) {
    GroveVec active = {0};
    for (size_t i = 0; compiler && i < compiler->modules.len; ++i) {
        GroveAst *module = compiler->modules.items[i];
        if (!module) continue;
        for (size_t j = 0; j < module->children.len; ++j) fold_node(compiler, module->children.items[j], &active);
    }
    grove_vec_free(&active);
    (void)root;
}

#include "sema_internal.h"

bool grove_sema_same_module_file(GroveAst *a, GroveAst *b) {
    if (!a || !b) return false;
    if (a == b) return true;
    if (a->name.data && b->name.data && strcmp(a->name.data, b->name.data) == 0) return true;
    return false;
}

/* Walk only structural value-preserving access nodes.  Calls intentionally
   stop the walk: `self.make().private` is not an access to the receiver's
   storage just because its callee happened to be reached through self. */
static GroveAst *grove_sema_access_chain_root(GroveAst *expr) {
    while (expr) {
        switch (expr->kind) {
            case AST_FIELD_ACCESS:
            case AST_NUMERIC_FIELD_ACCESS:
            case AST_INDEX:
            case AST_CAST:
                expr = expr->a;
                continue;
            case AST_UNARY:
                /* Borrow/dereference preserve the receiver chain. Other
                   unary operators do not describe object storage. */
                if (grove_str_eq_c(expr->name, "&") || grove_str_eq_c(expr->name, "*")) {
                    expr = expr->a;
                    continue;
                }
                return NULL;
            default:
                return expr;
        }
    }
    return NULL;
}

static bool grove_sema_access_is_method_self_impl(Scope *scope, GroveAst *access_base,
                                                  unsigned depth) {
    if (!scope || !scope->receiver_name.data || depth > 64) return false;
    GroveAst *root = grove_sema_access_chain_root(access_base);
    if (!root || root->kind != AST_NAME) return false;

    /* Name resolution identifies the declaration. Never trust the spelling:
       a local named `self` must not acquire receiver privileges. */
    GroveAst *binding = root->binding_decl ? root->binding_decl : root->c;
    if (!binding) return false;
    if (binding->kind == AST_PARAM)
        return grove_str_eq_c(binding->name, "self");

    /* A local inherits receiver provenance only while its most recent value
       comes from a structural access rooted in the method receiver. This
       supports `var block = self.blocks.ptr[i]` without treating arbitrary
       locals as privileged. Assignment updates the flag in check_stmt.c. */
    if (binding->kind == AST_VAR && binding->is_receiver_derived && binding->a)
        return grove_sema_access_is_method_self_impl(scope, binding->a, depth + 1);
    return false;
}

bool grove_sema_access_is_method_self(Scope *scope, GroveAst *access_base) {
    return grove_sema_access_is_method_self_impl(scope, access_base, 0);
}

bool grove_sema_private_field_access_allowed(Scope *scope, GroveAst *struct_decl,
                                             GroveAst *field, GroveAst *access_base) {
    if (!field || field->is_pub) return true;
    if (struct_decl && struct_decl->kind == AST_DATA) return true;
    return grove_sema_access_is_method_self(scope, access_base);
}

void grove_sema_check_field_visibility(Scope *scope, GroveType *base, GroveStr field_name,
                                       GroveSpan span, bool literal_init, GroveAst *access_base) {
    if (!base || !(base->kind == TYPE_NAMED || base->kind == TYPE_GENERIC)) return;

    // Visibility protects *use* of a field after a value exists.
    // A trailing typed literal (`{ field: value } Type`) is the language's
    // canonical initializer and must be able to fill the complete object layout,
    // including private fields. Privacy is enforced on reads, writes, borrows,
    // method receiver lowering, and later field access, not on aggregate creation.
    if (literal_init) return;

    GroveAst *st = NULL;
    GroveAst *field = grove_sema_find_struct_field_node(scope->c, base, field_name, &st);
    if (!field || !st) return;
    if (!grove_sema_private_field_access_allowed(scope, st, field, access_base)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E246", span,
                  "mark the field as pub or access it through a public method",
                  "field '%.*s' is private",
                  (int)field_name.len, field_name.data);
    }
}

bool grove_sema_type_same(GroveType *a, GroveType *b) {
    if (!a || !b) return false;
    if (a->kind != b->kind) {
        bool named_like = (a->kind == TYPE_NAMED || a->kind == TYPE_GENERIC) && (b->kind == TYPE_NAMED || b->kind == TYPE_GENERIC);
        if (!named_like) return false;
    }
    switch (a->kind) {
        case TYPE_FUNCTION:
            if (a->args.len != b->args.len) return false;
            for (size_t i = 0; i < a->args.len; ++i) if (!grove_sema_type_same(a->args.items[i], b->args.items[i])) return false;
            return grove_sema_type_same(a->elem, b->elem);
        case TYPE_POINTER:
        case TYPE_SLICE:
            return grove_sema_type_same(a->elem, b->elem);
        case TYPE_ARRAY:
            return a->length == b->length && grove_sema_type_same(a->elem, b->elem);
        case TYPE_TUPLE:
            if (a->args.len != b->args.len) return false;
            for (size_t i = 0; i < a->args.len; ++i)
                if (!grove_sema_type_same(a->args.items[i], b->args.items[i])) return false;
            return true;
        case TYPE_NAMED:
        case TYPE_GENERIC:
            /* A lexical aggregate is nominally identified by its declaration,
               not merely by the spelling used in its surrounding function. */
            if (a->decl && b->decl && a->decl != b->decl) return false;
            if (!grove_str_eq(a->name, b->name)) return false;
            if (a->args.len != b->args.len) {
                if (!a->args.len || !b->args.len) return true;
                return false;
            }
            for (size_t i = 0; i < a->args.len; ++i) if (!grove_sema_type_same(a->args.items[i], b->args.items[i])) return false;
            return true;
        default:
            return true;
    }
}

bool grove_sema_type_is_named(GroveType *t, const char *name) {
    return t && (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) && grove_str_eq_c(t->name, name);
}

GroveType *grove_sema_make_slice_u8_type(GroveCompiler *c, GroveSpan span) {
    GroveType *slice = grove_type(c, TYPE_SLICE, span);
    slice->elem = grove_type(c, TYPE_U8, span);
    return slice;
}

bool grove_sema_type_is_slice_equality_pair(GroveType *a, GroveType *b) {
    return a && b && a->kind == TYPE_SLICE && b->kind == TYPE_SLICE && grove_sema_type_same(a, b);
}

bool grove_sema_type_is_pointer_u8(GroveType *t) {
    return t && t->kind == TYPE_POINTER && t->elem && t->elem->kind == TYPE_U8;
}

bool grove_sema_types_compatible(GroveType *from, GroveAst *from_expr, GroveType *to) {
    if (!to || !from) return true;
    if (grove_sema_type_same(from, to)) return true;
    /* A source string literal is a native immutable []U8 value.  The compiler
       may only adapt it to the ABI-friendly *U8 view; String construction is
       deliberately a normal stdlib call (String:from), never an implicit
       compiler conversion. */
    if (from_expr && from_expr->kind == AST_STRING && grove_sema_type_is_pointer_u8(to)) return true;
    if (from_expr && from_expr->kind == AST_STRING && grove_sema_type_is_named(to, "String")) return true;
    /* Fixed arrays decay only into the language slice abstraction, never raw pointers. */
    if (from->kind == TYPE_ARRAY && to->kind == TYPE_SLICE &&
        grove_sema_type_same(from->elem, to->elem)) return true;
    if (grove_sema_type_is_numeric(from) && grove_sema_type_is_numeric(to)) return true;
    return false;
}

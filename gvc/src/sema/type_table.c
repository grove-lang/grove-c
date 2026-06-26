#include "sema_internal.h"

#include <stdio.h>
#include <string.h>

GroveType *grove_sema_make_type(GroveCompiler *c, GroveTypeKind kind, GroveSpan span) {
    return grove_type(c, kind, span);
}

bool grove_sema_primitive_kind_from_name(GroveStr name, GroveTypeKind *out) {
    if (grove_str_eq_c(name, "Bool")) { *out = TYPE_BOOL; return true; }
    if (grove_str_eq_c(name, "I8")) { *out = TYPE_I8; return true; }
    if (grove_str_eq_c(name, "I16")) { *out = TYPE_I16; return true; }
    if (grove_str_eq_c(name, "I32")) { *out = TYPE_I32; return true; }
    if (grove_str_eq_c(name, "I64")) { *out = TYPE_I64; return true; }
    if (grove_str_eq_c(name, "I128")) { *out = TYPE_I128; return true; }
    if (grove_str_eq_c(name, "U8")) { *out = TYPE_U8; return true; }
    if (grove_str_eq_c(name, "U16")) { *out = TYPE_U16; return true; }
    if (grove_str_eq_c(name, "U32")) { *out = TYPE_U32; return true; }
    if (grove_str_eq_c(name, "U64")) { *out = TYPE_U64; return true; }
    if (grove_str_eq_c(name, "U128")) { *out = TYPE_U128; return true; }
    if (grove_str_eq_c(name, "USize")) { *out = TYPE_USIZE; return true; }
    if (grove_str_eq_c(name, "F8")) { *out = TYPE_F8; return true; }
    if (grove_str_eq_c(name, "F16")) { *out = TYPE_F16; return true; }
    if (grove_str_eq_c(name, "F32")) { *out = TYPE_F32; return true; }
    if (grove_str_eq_c(name, "F64")) { *out = TYPE_F64; return true; }
    if (grove_str_eq_c(name, "F128")) { *out = TYPE_F128; return true; }
    return false;
}

bool grove_sema_type_is_unit(GroveType *t) { return !t || t->kind == TYPE_UNIT; }

bool grove_sema_type_is_numeric(GroveType *t) {
    if (!t) return false;
    switch (t->kind) {
        case TYPE_I8: case TYPE_I16: case TYPE_I32: case TYPE_I64: case TYPE_I128:
        case TYPE_U8: case TYPE_U16: case TYPE_U32: case TYPE_U64: case TYPE_U128:
        case TYPE_USIZE: case TYPE_F16: case TYPE_F32: case TYPE_F64: case TYPE_F128:
            return true;
        default:
            return false;
    }
}

bool grove_sema_type_is_integer(GroveType *t) {
    if (!t) return false;
    switch (t->kind) {
        case TYPE_I8: case TYPE_I16: case TYPE_I32: case TYPE_I64: case TYPE_I128:
        case TYPE_U8: case TYPE_U16: case TYPE_U32: case TYPE_U64: case TYPE_U128:
        case TYPE_USIZE:
            return true;
        default:
            return false;
    }
}

GroveStr grove_sema_type_display_name(GroveCompiler *c, GroveType *t) {
    if (!t) return (GroveStr){0};
    switch (t->kind) {
        case TYPE_UNIT: return grove_str("()");
        case TYPE_BOOL: return grove_str("Bool");
        case TYPE_I8: return grove_str("I8"); case TYPE_I16: return grove_str("I16"); case TYPE_I32: return grove_str("I32"); case TYPE_I64: return grove_str("I64"); case TYPE_I128: return grove_str("I128");
        case TYPE_U8: return grove_str("U8"); case TYPE_U16: return grove_str("U16"); case TYPE_U32: return grove_str("U32"); case TYPE_U64: return grove_str("U64"); case TYPE_U128: return grove_str("U128"); case TYPE_USIZE: return grove_str("USize");
        case TYPE_F8: return grove_str("F8"); case TYPE_F16: return grove_str("F16"); case TYPE_F32: return grove_str("F32"); case TYPE_F64: return grove_str("F64"); case TYPE_F128: return grove_str("F128");
        case TYPE_POINTER: {
            GroveStr inner = grove_sema_type_display_name(c, t->elem);
            char *buf = grove_arena_alloc(&c->arena, inner.len + 2, 1);
            buf[0] = '*'; if (inner.len) memcpy(buf + 1, inner.data, inner.len); buf[inner.len + 1] = 0;
            return (GroveStr){ buf, inner.len + 1 };
        }
        case TYPE_SLICE: {
            GroveStr inner = grove_sema_type_display_name(c, t->elem);
            char *buf = grove_arena_alloc(&c->arena, inner.len + 3, 1);
            buf[0] = '['; buf[1] = ']'; if (inner.len) memcpy(buf + 2, inner.data, inner.len); buf[inner.len + 2] = 0;
            return (GroveStr){ buf, inner.len + 2 };
        }
        case TYPE_ARRAY: {
            GroveStr inner = grove_sema_type_display_name(c, t->elem);
            char suffix[64]; int n = snprintf(suffix, sizeof(suffix), "; %llu]", (unsigned long long)t->length);
            char *buf = grove_arena_alloc(&c->arena, inner.len + (size_t)n + 2, 1);
            size_t at = 0; buf[at++] = '[';
            if (inner.len) { memcpy(buf + at, inner.data, inner.len); at += inner.len; }
            memcpy(buf + at, suffix, (size_t)n); at += (size_t)n; buf[at] = 0;
            return (GroveStr){ buf, at };
        }
        case TYPE_TUPLE: {
            size_t cap = 4;
            for (size_t i = 0; i < t->args.len; ++i)
                cap += grove_sema_type_display_name(c, t->args.items[i]).len + 2;
            char *buf = grove_arena_alloc(&c->arena, cap, 1); size_t at = 0;
            buf[at++] = '(';
            for (size_t i = 0; i < t->args.len; ++i) {
                if (i) { buf[at++] = ','; buf[at++] = ' '; }
                GroveStr x = grove_sema_type_display_name(c, t->args.items[i]);
                if (x.len) { memcpy(buf + at, x.data, x.len); at += x.len; }
            }
            if (t->args.len == 1) buf[at++] = ',';
            buf[at++] = ')'; buf[at] = 0;
            return (GroveStr){ buf, at };
        }
        case TYPE_NAMED: case TYPE_GENERIC: return t->name;
        default: return (GroveStr){0};
    }
}

GroveAst *grove_sema_find_type_signature_decl(Scope *scope, GroveStr name) {
    for (size_t mi = 0; mi < scope->c->modules.len; ++mi) {
        GroveAst *m = scope->c->modules.items[mi];
        for (size_t i = 0; i < m->children.len; ++i) {
            GroveAst *n = m->children.items[i];
            if (n->kind == AST_TYPE_SIGNATURE && grove_str_eq(n->name, name) && grove_sema_decl_visible_from(scope, n)) return n;
        }
    }
    return NULL;
}


/* `type Name = Concrete` is a transparent alias; `type Number = I32 | I64`
 * is a constraint/signature. The distinction is structural (alternative
 * count), so no standard-library spelling receives special treatment. */
static GroveAst *grove_sema_single_signature_alternative(GroveAst *decl) {
    if (!decl || decl->kind != AST_TYPE_SIGNATURE) return NULL;
    GroveAst *only = NULL;
    for (size_t i = 0; i < decl->children.len; ++i) {
        GroveAst *node = decl->children.items[i];
        if (!node || node->kind != AST_PARAM || node->is_const) continue;
        if (!node->type || only) return NULL;
        only = node;
    }
    return only;
}

GroveAst *grove_sema_transparent_alias_decl(Scope *scope, GroveType *type) {
    if (!scope || !type || (type->kind != TYPE_NAMED && type->kind != TYPE_GENERIC)) return NULL;
    GroveAst *decl = type->decl;
    if (!decl || decl->kind != AST_TYPE_SIGNATURE)
        decl = grove_sema_find_type_signature_decl(scope, type->name);
    return grove_sema_single_signature_alternative(decl) ? decl : NULL;
}

GroveType *grove_sema_expand_transparent_alias(Scope *scope, GroveType *type) {
    GroveAst *decl = grove_sema_transparent_alias_decl(scope, type);
    GroveAst *value = grove_sema_single_signature_alternative(decl);
    if (!decl || !value) return type;
    return grove_sema_substitute_type(scope->c, value->type, decl, type);
}

static GroveAst *grove_sema_signature_generic_param(GroveAst *sig, GroveStr name) {
    for (size_t i = 0; sig && i < sig->children.len; ++i) {
        GroveAst *node = sig->children.items[i];
        if (node && node->kind == AST_PARAM && node->is_const && grove_str_eq(node->name, name)) return node;
    }
    return NULL;
}

/* Match a type-signature alternative structurally. Generic parameters that
   belong to the signature are ordinary pattern variables; this is normal
   semantic type matching, independent of any library feature. */
static bool grove_sema_type_matches_signature_pattern(Scope *scope, GroveType *actual,
                                                       GroveType *pattern, GroveAst *sig) {
    if (!actual || !pattern) return false;
    if ((pattern->kind == TYPE_NAMED || pattern->kind == TYPE_GENERIC)) {
        GroveAst *generic = grove_sema_signature_generic_param(sig, pattern->name);
        if (generic) return !generic->type || grove_sema_type_satisfies_signature(scope, actual, generic->type);
    }
    if (grove_sema_type_same(actual, pattern)) return true;
    if ((actual->kind == TYPE_POINTER || actual->kind == TYPE_SLICE) && actual->kind == pattern->kind)
        return grove_sema_type_matches_signature_pattern(scope, actual->elem, pattern->elem, sig);
    if (actual->kind == TYPE_ARRAY && pattern->kind == TYPE_ARRAY)
        return actual->length == pattern->length &&
               grove_sema_type_matches_signature_pattern(scope, actual->elem, pattern->elem, sig);
    if (actual->kind == TYPE_TUPLE && pattern->kind == TYPE_TUPLE) {
        if (actual->args.len != pattern->args.len) return false;
        for (size_t i = 0; i < actual->args.len; ++i)
            if (!grove_sema_type_matches_signature_pattern(scope, actual->args.items[i], pattern->args.items[i], sig)) return false;
        return true;
    }
    if (actual->kind == TYPE_FUNCTION && pattern->kind == TYPE_FUNCTION) {
        if (actual->args.len != pattern->args.len) return false;
        for (size_t i = 0; i < actual->args.len; ++i)
            if (!grove_sema_type_matches_signature_pattern(scope, actual->args.items[i], pattern->args.items[i], sig)) return false;
        return grove_sema_type_matches_signature_pattern(scope, actual->elem, pattern->elem, sig);
    }
    if (pattern->kind == TYPE_NAMED || pattern->kind == TYPE_GENERIC)
        return grove_sema_type_satisfies_signature(scope, actual, pattern);
    return false;
}

bool grove_sema_type_matches_signature_decl(Scope *scope, GroveType *actual, GroveAst *sig) {
    if (!sig || !actual) return false;
    for (size_t i = 0; i < sig->children.len; ++i) {
        GroveAst *alt = sig->children.items[i];
        if (!alt || alt->kind != AST_PARAM || alt->is_const || !alt->type) continue;
        if (grove_sema_type_matches_signature_pattern(scope, actual, alt->type, sig)) return true;
    }
    return false;
}

bool grove_sema_type_satisfies_signature(Scope *scope, GroveType *actual, GroveType *signature_ty) {
    if (!actual || !signature_ty) return true;
    if (grove_sema_type_same(actual, signature_ty)) return true;
    if (signature_ty->kind == TYPE_NAMED || signature_ty->kind == TYPE_GENERIC) {
        GroveAst *sig = grove_sema_find_type_signature_decl(scope, signature_ty->name);
        if (sig) return grove_sema_type_matches_signature_decl(scope, actual, sig);
    }
    return false;
}

static bool grove_sema_one_generic_bound_ok(Scope *scope, GroveType *bound, GroveType *actual) {
    if (!bound || !actual) return true;
    if ((bound->kind == TYPE_NAMED || bound->kind == TYPE_GENERIC) &&
        grove_sema_find_trait_decl_visible(scope, bound->name))
        return grove_sema_type_implements_trait(scope, actual, bound->name);
    return grove_sema_type_satisfies_signature(scope, actual, bound);
}

bool grove_sema_generic_constraint_ok(Scope *scope, GroveAst *generic_param, GroveType *actual) {
    if (!generic_param || !actual) return true;
    if (generic_param->type && !grove_sema_one_generic_bound_ok(scope, generic_param->type, actual)) return false;
    for (size_t i = 0; i < generic_param->children.len; ++i) {
        GroveAst *bound = generic_param->children.items[i];
        if (bound && bound->type && !grove_sema_one_generic_bound_ok(scope, bound->type, actual)) return false;
    }
    return true;
}

GroveAst *grove_sema_generic_param_for_type(Scope *scope, GroveType *t) {
    if (!scope || !t || !(t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC)) return NULL;
    Sym *sym = grove_sema_lookup_type(scope, t->name);
    return (sym && (grove_sema_is_generic_param_node(sym->node) || (sym->node && sym->node->is_type_pack))) ? sym->node : NULL;
}

bool grove_sema_type_is_numeric_semantic(Scope *scope, GroveType *t) {
    if (grove_sema_type_is_numeric(t)) return true;
    GroveAst *gp = grove_sema_generic_param_for_type(scope, t);
    if (!gp) return false;
    if (!gp->type) return false;
    GroveType number = {0}; number.kind = TYPE_NAMED; number.name = grove_str("Number");
    GroveType integer = {0}; integer.kind = TYPE_NAMED; integer.name = grove_str("Integer");
    GroveType signed_ty = {0}; signed_ty.kind = TYPE_NAMED; signed_ty.name = grove_str("Signed");
    GroveType signed_integer = {0}; signed_integer.kind = TYPE_NAMED; signed_integer.name = grove_str("SignedInteger");
    GroveType unsigned_integer = {0}; unsigned_integer.kind = TYPE_NAMED; unsigned_integer.name = grove_str("UnsignedInteger");
    GroveType floating = {0}; floating.kind = TYPE_NAMED; floating.name = grove_str("Float");
    return grove_sema_type_satisfies_signature(scope, gp->type, &number) ||
           grove_sema_type_satisfies_signature(scope, gp->type, &integer) ||
           grove_sema_type_satisfies_signature(scope, gp->type, &signed_ty) ||
           grove_sema_type_satisfies_signature(scope, gp->type, &signed_integer) ||
           grove_sema_type_satisfies_signature(scope, gp->type, &unsigned_integer) ||
           grove_sema_type_satisfies_signature(scope, gp->type, &floating);
}

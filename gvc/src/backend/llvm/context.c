#include "llvm_internal.h"

bool grove_llvm_type_is_numeric(GroveType *t) {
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

bool grove_llvm_type_is_integer(GroveType *t) {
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

bool grove_llvm_type_is_unsigned_integer(GroveType *t) {
    if (!t) return false;
    switch (t->kind) {
        case TYPE_U8: case TYPE_U16: case TYPE_U32: case TYPE_U64: case TYPE_U128:
        case TYPE_USIZE:
            return true;
        default:
            return false;
    }
}

bool grove_llvm_type_is_float(GroveType *t) {
    if (!t) return false;
    switch (t->kind) {
        case TYPE_F8: case TYPE_F16: case TYPE_F32: case TYPE_F64: case TYPE_F128:
            return true;
        default:
            return false;
    }
}

bool grove_llvm_type_is_named(GroveType *t, const char *name) {
    return t && (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) && grove_str_eq_c(t->name, name);
}

bool grove_llvm_type_is_slice_u8(GroveType *t) {
    return t && t->kind == TYPE_SLICE && t->elem && t->elem->kind == TYPE_U8;
}

bool grove_llvm_type_is_pointer_u8(GroveType *t) {
    return t && t->kind == TYPE_POINTER && t->elem && t->elem->kind == TYPE_U8;
}

GroveType *grove_llvm_make_pointer_u8(Gen *g, GroveSpan span) {
    GroveType *p = grove_type(g->c, TYPE_POINTER, span);
    p->elem = grove_type(g->c, TYPE_U8, span);
    return p;
}

GroveType *grove_llvm_make_slice_u8(Gen *g, GroveSpan span) {
    GroveType *slice = grove_type(g->c, TYPE_SLICE, span);
    slice->elem = grove_type(g->c, TYPE_U8, span);
    return slice;
}

bool grove_llvm_type_is_slice_equality_pair(GroveType *a, GroveType *b) {
    return a && b && a->kind == TYPE_SLICE && b->kind == TYPE_SLICE && grove_llvm_type_same(a, b);
}

bool grove_llvm_type_same(GroveType *a, GroveType *b) {
    if (!a || !b) return false;
    if (a->kind != b->kind) {
        bool named_like = (a->kind == TYPE_NAMED || a->kind == TYPE_GENERIC) &&
                          (b->kind == TYPE_NAMED || b->kind == TYPE_GENERIC);
        if (!named_like) return false;
    }
    switch (a->kind) {
        case TYPE_FUNCTION:
            if (a->args.len != b->args.len) return false;
            for (size_t i = 0; i < a->args.len; ++i) if (!grove_llvm_type_same(a->args.items[i], b->args.items[i])) return false;
            return grove_llvm_type_same(a->elem, b->elem);
        case TYPE_POINTER:
        case TYPE_SLICE:
            return grove_llvm_type_same(a->elem, b->elem);
        case TYPE_ARRAY:
            return a->length == b->length && grove_llvm_type_same(a->elem, b->elem);
        case TYPE_TUPLE:
            if (a->args.len != b->args.len) return false;
            for (size_t i = 0; i < a->args.len; ++i)
                if (!grove_llvm_type_same(a->args.items[i], b->args.items[i])) return false;
            return true;
        case TYPE_NAMED:
        case TYPE_GENERIC:
            /* Local aggregate declarations are nominal.  Their spelling may
               repeat in different lexical scopes, so declaration identity is
               part of type equality whenever semantic analysis supplied it. */
            if (a->decl && b->decl && a->decl != b->decl) return false;
            if (!grove_str_eq(a->name, b->name)) return false;
            if (a->args.len != b->args.len) {
                if (!a->args.len || !b->args.len) return true;
                return false;
            }
            for (size_t i = 0; i < a->args.len; ++i) if (!grove_llvm_type_same(a->args.items[i], b->args.items[i])) return false;
            return true;
        default:
            return true;
    }
}

bool grove_llvm_is_generic_param_node_backend(GroveAst *p) {
    /* Keep backend specialization identity aligned with semantic inference.
       Type packs (`T...`) and const length captures (`const N`) are lexical
       structural-pattern bindings, not one runtime type argument each. */
    return p && p->kind == AST_PARAM && p->is_const &&
           !p->is_const_generic && !p->is_type_pack &&
           !p->macro && !grove_str_eq_c(p->name, "self");
}

size_t grove_llvm_generic_param_count_backend(GroveAst *decl) {
    size_t n = 0;
    for (size_t i = 0; decl && i < decl->children.len; ++i)
        if (grove_llvm_is_generic_param_node_backend(decl->children.items[i])) n++;
    return n;
}

GroveAst *grove_llvm_generic_param_at_backend(GroveAst *decl, size_t index) {
    size_t n = 0;
    for (size_t i = 0; decl && i < decl->children.len; ++i) {
        GroveAst *p = decl->children.items[i];
        if (!grove_llvm_is_generic_param_node_backend(p)) continue;
        if (n == index) return p;
        n++;
    }
    return NULL;
}

bool grove_llvm_generic_param_index_backend(GroveAst *decl, GroveStr name, size_t *out) {
    size_t n = 0;
    for (size_t i = 0; decl && i < decl->children.len; ++i) {
        GroveAst *p = decl->children.items[i];
        if (!grove_llvm_is_generic_param_node_backend(p)) continue;
        if (grove_str_eq(p->name, name)) { if (out) *out = n; return true; }
        n++;
    }
    return false;
}

GroveType *grove_llvm_subst_type_for_decl(Gen *g, GroveAst *decl, GroveType *actual, GroveType *t) {
    if (!t) return NULL;
    if (decl && actual && (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC)) {
        if (grove_str_eq_c(t->name, "Self")) return actual;
        size_t idx = 0;
        if (grove_llvm_generic_param_index_backend(decl, t->name, &idx) && idx < actual->args.len)
            return actual->args.items[idx];
    }
    GroveType *out = grove_type(g->c, t->kind, (GroveSpan){0});
    out->name = t->name;
    out->length = t->length;
    out->length_expr = t->length_expr;
    out->is_pack = t->is_pack;
    out->length_is_const_param = t->length_is_const_param;
    out->length_param = t->length_param;
    out->decl = t->decl;
    out->elem = grove_llvm_subst_type_for_decl(g, decl, actual, t->elem);
    for (size_t i = 0; i < t->args.len; ++i)
        grove_vec_push(&out->args, grove_llvm_subst_type_for_decl(g, decl, actual, t->args.items[i]));
    return out;
}

GroveType *grove_llvm_subst_type_current(Gen *g, GroveType *t) {
    return grove_llvm_subst_type_for_decl(g, g->subst_decl, g->subst_actual, t);
}

bool grove_llvm_type_mentions_current_generic(Gen *g, GroveType *t) {
    if (!g || !g->subst_decl || !g->subst_actual || !t) return false;
    if (t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) {
        if (grove_str_eq_c(t->name, "Self")) return true;
        size_t idx = 0;
        if (grove_llvm_generic_param_index_backend(g->subst_decl, t->name, &idx)) return true;
    }
    if (grove_llvm_type_mentions_current_generic(g, t->elem)) return true;
    for (size_t i = 0; i < t->args.len; ++i)
        if (grove_llvm_type_mentions_current_generic(g, t->args.items[i])) return true;
    return false;
}

BackendCtStatus grove_llvm_backend_eval_comptime_sizeof_type(Gen *g, GroveType *t, int64_t *out) {
    if (!t || !out) return BACKEND_CT_INVALID;
    t = grove_llvm_subst_type_current(g, t);
    if (!t || grove_llvm_type_mentions_current_generic(g, t)) return BACKEND_CT_DEFERRED;
    switch (t->kind) {
        case TYPE_UNIT: *out = 0; return BACKEND_CT_OK;
        case TYPE_BOOL: case TYPE_I8: case TYPE_U8: case TYPE_F8: *out = 1; return BACKEND_CT_OK;
        case TYPE_I16: case TYPE_U16: case TYPE_F16: *out = 2; return BACKEND_CT_OK;
        case TYPE_I32: case TYPE_U32: case TYPE_F32: *out = 4; return BACKEND_CT_OK;
        case TYPE_I64: case TYPE_U64: case TYPE_USIZE: case TYPE_F64: *out = 8; return BACKEND_CT_OK;
        case TYPE_I128: case TYPE_U128: case TYPE_F128: *out = 16; return BACKEND_CT_OK;
        case TYPE_POINTER: *out = 8; return BACKEND_CT_OK;
        case TYPE_SLICE: case TYPE_FUNCTION: *out = 16; return BACKEND_CT_OK;
        case TYPE_ARRAY: {
            int64_t elem = 0;
            if (grove_llvm_backend_eval_comptime_sizeof_type(g, t->elem, &elem) != BACKEND_CT_OK) return BACKEND_CT_INVALID;
            *out = elem * (int64_t)t->length;
            return BACKEND_CT_OK;
        }
        case TYPE_TUPLE: {
            int64_t total = 0;
            for (size_t i = 0; i < t->args.len; ++i) {
                int64_t field = 0;
                if (grove_llvm_backend_eval_comptime_sizeof_type(g, t->args.items[i], &field) != BACKEND_CT_OK) return BACKEND_CT_INVALID;
                total += field;
            }
            *out = total;
            return BACKEND_CT_OK;
        }
        default: return BACKEND_CT_INVALID;
    }
}

BackendCtStatus grove_llvm_backend_eval_comptime_cast(Gen *g, GroveAst *e, BackendCtValue in, BackendCtValue *out) {
    if (!e || !e->type || !out) return BACKEND_CT_INVALID;
    GroveType *t = grove_llvm_subst_type_current(g, e->type);
    if (!t || grove_llvm_type_mentions_current_generic(g, t)) return BACKEND_CT_DEFERRED;
    if (t->kind == TYPE_BOOL && in.kind == BACKEND_CT_BOOL) { *out = in; return BACKEND_CT_OK; }
    if (!grove_llvm_type_is_numeric(t) || (in.kind != BACKEND_CT_INT && in.kind != BACKEND_CT_FLOAT)) return BACKEND_CT_INVALID;
    if (grove_llvm_type_is_float(t)) {
        out->kind = BACKEND_CT_FLOAT;
        out->floating = in.kind == BACKEND_CT_FLOAT ? in.floating : (double)in.integer;
    } else {
        out->kind = BACKEND_CT_INT;
        out->integer = in.kind == BACKEND_CT_FLOAT ? (int64_t)in.floating : in.integer;
    }
    return BACKEND_CT_OK;
}

BackendCtStatus grove_llvm_backend_eval_comptime_numeric(GroveAst *e, BackendCtValue a, BackendCtValue b, BackendCtValue *out) {
    bool af = a.kind == BACKEND_CT_FLOAT;
    bool bf = b.kind == BACKEND_CT_FLOAT;
    bool numeric = (a.kind == BACKEND_CT_INT || af) && (b.kind == BACKEND_CT_INT || bf);
    if (!numeric) return BACKEND_CT_INVALID;
    bool cmp = grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=") ||
               grove_str_eq_c(e->name, "<") || grove_str_eq_c(e->name, "<=") ||
               grove_str_eq_c(e->name, ">") || grove_str_eq_c(e->name, ">=");
    double da = af ? a.floating : (double)a.integer;
    double db = bf ? b.floating : (double)b.integer;
    if (cmp) {
        out->kind = BACKEND_CT_BOOL;
        if (grove_str_eq_c(e->name, "==")) out->boolean = da == db;
        else if (grove_str_eq_c(e->name, "!=")) out->boolean = da != db;
        else if (grove_str_eq_c(e->name, "<")) out->boolean = da < db;
        else if (grove_str_eq_c(e->name, "<=")) out->boolean = da <= db;
        else if (grove_str_eq_c(e->name, ">")) out->boolean = da > db;
        else out->boolean = da >= db;
        return BACKEND_CT_OK;
    }
    if (af || bf) {
        out->kind = BACKEND_CT_FLOAT;
        if (grove_str_eq_c(e->name, "+")) out->floating = da + db;
        else if (grove_str_eq_c(e->name, "-")) out->floating = da - db;
        else if (grove_str_eq_c(e->name, "*")) out->floating = da * db;
        else if (grove_str_eq_c(e->name, "/")) {
            if (db == 0.0) return BACKEND_CT_INVALID;
            out->floating = da / db;
        } else return BACKEND_CT_INVALID;
        return BACKEND_CT_OK;
    }
    out->kind = BACKEND_CT_INT;
    if (grove_str_eq_c(e->name, "+")) out->integer = a.integer + b.integer;
    else if (grove_str_eq_c(e->name, "-")) out->integer = a.integer - b.integer;
    else if (grove_str_eq_c(e->name, "*")) out->integer = a.integer * b.integer;
    else if (grove_str_eq_c(e->name, "/")) {
        if (!b.integer) return BACKEND_CT_INVALID;
        out->integer = a.integer / b.integer;
    } else if (grove_str_eq_c(e->name, "%")) {
        if (!b.integer) return BACKEND_CT_INVALID;
        out->integer = a.integer % b.integer;
    } else if (grove_str_eq_c(e->name, "&")) out->integer = a.integer & b.integer;
    else if (grove_str_eq_c(e->name, "|")) out->integer = a.integer | b.integer;
    else if (grove_str_eq_c(e->name, "^")) out->integer = a.integer ^ b.integer;
    else if (grove_str_eq_c(e->name, "<<")) out->integer = a.integer << b.integer;
    else if (grove_str_eq_c(e->name, ">>")) out->integer = a.integer >> b.integer;
    else return BACKEND_CT_INVALID;
    return BACKEND_CT_OK;
}

BackendCtStatus grove_llvm_backend_eval_comptime_value(Gen *g, GroveAst *e, BackendCtValue *out) {
    if (!e || !out) return BACKEND_CT_INVALID;
    memset(out, 0, sizeof(*out));
    switch (e->kind) {
        case AST_BOOL:
            out->kind = BACKEND_CT_BOOL; out->boolean = e->flag; return BACKEND_CT_OK;
        case AST_INT:
            out->kind = BACKEND_CT_INT; out->integer = (int64_t)e->int_value; return BACKEND_CT_OK;
        case AST_FLOAT:
            out->kind = BACKEND_CT_FLOAT; out->floating = e->float_value; return BACKEND_CT_OK;
        case AST_STRING:
            out->kind = BACKEND_CT_STRING; out->string = e->name; return BACKEND_CT_OK;
        case AST_NAME: {
            Local *local = grove_llvm_find_local_for_use(g, e);
            GroveAst *decl = local ? local->decl : NULL;
            if (!decl || decl->kind != AST_VAR || !decl->is_const || !decl->a)
                return BACKEND_CT_INVALID;
            if (decl->comptime_evaluating) return BACKEND_CT_INVALID;
            decl->comptime_evaluating = true;
            BackendCtStatus st = grove_llvm_backend_eval_comptime_value(g, decl->a, out);
            decl->comptime_evaluating = false;
            return st;
        }
        case AST_CAST: {
            BackendCtValue v = {0};
            BackendCtStatus st = grove_llvm_backend_eval_comptime_value(g, e->a, &v);
            if (st != BACKEND_CT_OK) return st;
            return grove_llvm_backend_eval_comptime_cast(g, e, v, out);
        }
        case AST_UNARY: {
            BackendCtValue v = {0};
            BackendCtStatus st = grove_llvm_backend_eval_comptime_value(g, e->a, &v);
            if (st != BACKEND_CT_OK) return st;
            if (grove_str_eq_c(e->name, "not") && v.kind == BACKEND_CT_BOOL) {
                out->kind = BACKEND_CT_BOOL; out->boolean = !v.boolean; return BACKEND_CT_OK;
            }
            if (grove_str_eq_c(e->name, "-") && v.kind == BACKEND_CT_INT) {
                out->kind = BACKEND_CT_INT; out->integer = -v.integer; return BACKEND_CT_OK;
            }
            if (grove_str_eq_c(e->name, "-") && v.kind == BACKEND_CT_FLOAT) {
                out->kind = BACKEND_CT_FLOAT; out->floating = -v.floating; return BACKEND_CT_OK;
            }
            return BACKEND_CT_INVALID;
        }
        case AST_BINARY: {
            BackendCtValue a = {0}, b = {0};
            BackendCtStatus sa = grove_llvm_backend_eval_comptime_value(g, e->a, &a);
            if (grove_str_eq_c(e->name, "and") || grove_str_eq_c(e->name, "or")) {
                if (sa == BACKEND_CT_OK && a.kind == BACKEND_CT_BOOL) {
                    if (grove_str_eq_c(e->name, "and") && !a.boolean) { out->kind = BACKEND_CT_BOOL; out->boolean = false; return BACKEND_CT_OK; }
                    if (grove_str_eq_c(e->name, "or") && a.boolean) { out->kind = BACKEND_CT_BOOL; out->boolean = true; return BACKEND_CT_OK; }
                }
                BackendCtStatus sb = grove_llvm_backend_eval_comptime_value(g, e->b, &b);
                if (sa == BACKEND_CT_INVALID || sb == BACKEND_CT_INVALID) return BACKEND_CT_INVALID;
                if (sa == BACKEND_CT_DEFERRED || sb == BACKEND_CT_DEFERRED) return BACKEND_CT_DEFERRED;
                if (a.kind != BACKEND_CT_BOOL || b.kind != BACKEND_CT_BOOL) return BACKEND_CT_INVALID;
                out->kind = BACKEND_CT_BOOL;
                out->boolean = grove_str_eq_c(e->name, "and") ? (a.boolean && b.boolean) : (a.boolean || b.boolean);
                return BACKEND_CT_OK;
            }
            BackendCtStatus sb = grove_llvm_backend_eval_comptime_value(g, e->b, &b);
            if (sa == BACKEND_CT_INVALID || sb == BACKEND_CT_INVALID) return BACKEND_CT_INVALID;
            if (sa == BACKEND_CT_DEFERRED || sb == BACKEND_CT_DEFERRED) return BACKEND_CT_DEFERRED;
            if ((grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=")) &&
                a.kind == BACKEND_CT_BOOL && b.kind == BACKEND_CT_BOOL) {
                out->kind = BACKEND_CT_BOOL;
                out->boolean = grove_str_eq_c(e->name, "==") ? (a.boolean == b.boolean) : (a.boolean != b.boolean);
                return BACKEND_CT_OK;
            }
            if ((grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=")) &&
                a.kind == BACKEND_CT_STRING && b.kind == BACKEND_CT_STRING) {
                out->kind = BACKEND_CT_BOOL;
                bool same = grove_str_eq(a.string, b.string);
                out->boolean = grove_str_eq_c(e->name, "==") ? same : !same;
                return BACKEND_CT_OK;
            }
            return grove_llvm_backend_eval_comptime_numeric(e, a, b, out);
        }
        default:
            return BACKEND_CT_INVALID;
    }
}

bool grove_llvm_backend_eval_comptime_bool(Gen *g, GroveAst *e, bool *out) {
    BackendCtValue value = {0};
    BackendCtStatus st = grove_llvm_backend_eval_comptime_value(g, e, &value);
    if (st == BACKEND_CT_OK && value.kind == BACKEND_CT_BOOL) {
        if (out) *out = value.boolean;
        return true;
    }
    grove_diag(g->c, GROVE_DIAG_ERROR, "E535", e ? e->span : (GroveSpan){0},
              "make the condition a compiler-known Bool; generic conditions resolve after specialization",
              st == BACKEND_CT_DEFERRED ? "if! reached code generation before its generic condition was specialized" : "if! condition is not a compile-time Bool");
    return false;
}

GroveAst *grove_llvm_backend_select_comptime_branch(Gen *g, GroveAst *e) {
    bool take_then = false;
    if (!grove_llvm_backend_eval_comptime_bool(g, e ? e->a : NULL, &take_then)) return NULL;
    return take_then ? e->b : e->c;
}

GroveType *grove_llvm_make_actual_from_bindings(Gen *g, GroveAst *decl, GroveType **binds, bool *bound, size_t n, GroveSpan span) {
    if (!decl || !grove_llvm_generic_param_count_backend(decl)) return NULL;
    GroveType *actual = grove_type(g->c, TYPE_GENERIC, span);
    /* A specialization is an instance of this declaration, not an instance of
       its receiver spelling.  For `impl Display for T`, `extra == "T"`;
       using it here makes a fully-bound `fmt<U64>` look unresolved merely
       because the identity label happens to equal its generic parameter. */
    actual->name = decl->name;
    actual->decl = decl;
    for (size_t i = 0; i < n; ++i) {
        if (!bound[i] || !binds[i]) return NULL;
        grove_vec_push(&actual->args, binds[i]);
    }
    return actual;
}

bool grove_llvm_bind_type_backend(GroveType **binds, bool *bound, size_t n, size_t idx, GroveType *actual) {
    if (idx >= n || !actual) return false;
    if (bound[idx]) return grove_llvm_type_same_exact(binds[idx], actual);
    binds[idx] = actual;
    bound[idx] = true;
    return true;
}

bool grove_llvm_unify_type_backend(Gen *g, GroveAst *decl, GroveType **binds, bool *bound, size_t n, GroveType *pattern, GroveType *actual) {
    (void)g;
    if (!pattern || !actual) return false;
    if (pattern->kind == TYPE_NAMED || pattern->kind == TYPE_GENERIC) {
        size_t idx = 0;
        if (grove_llvm_generic_param_index_backend(decl, pattern->name, &idx))
            return grove_llvm_bind_type_backend(binds, bound, n, idx, actual);
    }
    if (pattern->kind == TYPE_FUNCTION) {
        if (actual->kind != TYPE_FUNCTION || pattern->args.len != actual->args.len) return false;
        for (size_t i = 0; i < pattern->args.len; ++i)
            if (!grove_llvm_unify_type_backend(g, decl, binds, bound, n, pattern->args.items[i], actual->args.items[i])) return false;
        return grove_llvm_unify_type_backend(g, decl, binds, bound, n, pattern->elem, actual->elem);
    }
    if (pattern->kind == TYPE_POINTER) {
        if (actual->kind != TYPE_POINTER) return false;
        return grove_llvm_unify_type_backend(g, decl, binds, bound, n, pattern->elem, actual->elem);
    }
    if (pattern->kind == TYPE_SLICE) {
        /* Preserve the semantic [T; N] -> []T coercion while specializing a
           generic call. The ABI argument itself is still lowered as a slice. */
        if (actual->kind != TYPE_SLICE && actual->kind != TYPE_ARRAY) return false;
        return grove_llvm_unify_type_backend(g, decl, binds, bound, n, pattern->elem, actual->elem);
    }
    if (pattern->kind == TYPE_ARRAY) {
        return actual->kind == TYPE_ARRAY && pattern->length == actual->length &&
               grove_llvm_unify_type_backend(g, decl, binds, bound, n, pattern->elem, actual->elem);
    }
    if (pattern->kind == TYPE_TUPLE) {
        if (actual->kind != TYPE_TUPLE || pattern->args.len != actual->args.len) return false;
        for (size_t i = 0; i < pattern->args.len; ++i)
            if (!grove_llvm_unify_type_backend(g, decl, binds, bound, n, pattern->args.items[i], actual->args.items[i])) return false;
        return true;
    }
    if (pattern->kind == TYPE_NAMED || pattern->kind == TYPE_GENERIC) {
        if (!(actual->kind == TYPE_NAMED || actual->kind == TYPE_GENERIC)) return false;
        if (!grove_str_eq(pattern->name, actual->name)) return false;
        if (pattern->args.len != actual->args.len) return false;
        for (size_t i = 0; i < pattern->args.len; ++i)
            if (!grove_llvm_unify_type_backend(g, decl, binds, bound, n, pattern->args.items[i], actual->args.items[i])) return false;
        return true;
    }
    return grove_llvm_type_same(pattern, actual) || (grove_llvm_type_is_numeric(pattern) && grove_llvm_type_is_numeric(actual));
}

bool grove_llvm_seed_from_actual_type_backend(Gen *g, GroveAst *decl, GroveType **binds, bool *bound, size_t n, GroveType *actual) {
    (void)g;
    if (!actual || !decl) return true;
    size_t count = actual->args.len < n ? actual->args.len : n;
    for (size_t i = 0; i < count; ++i)
        if (!grove_llvm_bind_type_backend(binds, bound, n, i, actual->args.items[i])) return false;
    return true;
}

bool grove_llvm_seed_unbound_from_actual_type_backend(Gen *g, GroveAst *decl, GroveType **binds, bool *bound, size_t n, GroveType *actual) {
    (void)g;
    (void)decl;
    if (!actual) return true;
    size_t next = 0;
    for (size_t ai = 0; ai < actual->args.len; ++ai) {
        while (next < n && bound[next]) next++;
        if (next >= n) return false;
        if (!grove_llvm_bind_type_backend(binds, bound, n, next, actual->args.items[ai])) return false;
        next++;
    }
    return true;
}

bool grove_llvm_setup_target(Gen *g, char **triple_out) {
    LLVMInitializeNativeTarget();
    LLVMInitializeNativeAsmPrinter();
    LLVMInitializeNativeAsmParser();

    /* The manifest supplies the selected triple (for example `x86_64-unknown-linux-gnu`);
       LLVM may print an equivalent canonical spelling. Normalize once and keep that exact
       value in the target machine and module IR. Assembly and linking remain
       target-pack operations; no host tool invocation participates here. */
    char *requested = g->c->cfg.target_triple ? strdup(g->c->cfg.target_triple) : LLVMGetDefaultTargetTriple();
    bool requested_is_heap = g->c->cfg.target_triple != NULL;
    char *triple = LLVMNormalizeTargetTriple(requested);
    if (requested_is_heap) free(requested); else LLVMDisposeMessage(requested);
    if (!triple || !*triple) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E509", (GroveSpan){0}, "use a target triple accepted by LLVM", "cannot normalize Grove target triple");
        if (triple) LLVMDisposeMessage(triple);
        return false;
    }
    g->triple_needs_free = false;

    char *err = NULL;
    LLVMTargetRef target = NULL;
    if (LLVMGetTargetFromTriple(triple, &target, &err)) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E509", (GroveSpan){0}, err ? err : "invalid target triple", "cannot initialize target '%s'", triple);
        if (err) LLVMDisposeMessage(err);
        LLVMDisposeMessage(triple);
        return false;
    }
    int requested_opt = g->c->cfg.opt_level;
    if (requested_opt < 0) requested_opt = g->c->cfg.release ? 3 : 0;
    LLVMCodeGenOptLevel opt_level = LLVMCodeGenLevelNone;
    if (requested_opt == 1) opt_level = LLVMCodeGenLevelLess;
    else if (requested_opt == 2) opt_level = LLVMCodeGenLevelDefault;
    else if (requested_opt >= 3) opt_level = LLVMCodeGenLevelAggressive;
    g->tm = LLVMCreateTargetMachine(target, triple, "generic", "", opt_level, LLVMRelocPIC, LLVMCodeModelDefault);
    if (!g->tm) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E521", (GroveSpan){0}, "check that LLVM native target support is installed", "cannot create LLVM target machine");
        LLVMDisposeMessage(triple);
        return false;
    }
    char *target_error = NULL;
    if (!grove_target_spec_load(&g->target, g->c->cfg.target_root,
                                g->c->cfg.toolchain.target_triple, &target_error)) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E509", (GroveSpan){0},
                   "install or select a target pack whose TARGET.conf matches the core manifest",
                   "%s", target_error ? target_error : "cannot load target manifest");
        free(target_error);
        LLVMDisposeTargetMachine(g->tm);
        g->tm = NULL;
        LLVMDisposeMessage(triple);
        return false;
    }
    g->target_triple = triple;
    LLVMSetTarget(g->mod, triple);
    LLVMTargetDataRef td = LLVMCreateTargetDataLayout(g->tm);
    char *layout = LLVMCopyStringRepOfTargetData(td);
    LLVMSetDataLayout(g->mod, layout);
    LLVMDisposeMessage(layout);
    LLVMDisposeTargetData(td);
    *triple_out = triple;
    return true;
}

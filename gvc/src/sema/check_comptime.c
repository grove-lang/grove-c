#include "sema_internal.h"

CtEvalStatus grove_sema_sema_eval_comptime_sizeof_type(Scope *scope, GroveType *t, int64_t *out) {
    if (!t || !out) return CT_EVAL_INVALID;
    if ((t->kind == TYPE_NAMED || t->kind == TYPE_GENERIC) && grove_sema_generic_param_for_type(scope, t))
        return CT_EVAL_DEFERRED;
    switch (t->kind) {
        case TYPE_UNIT: *out = 0; return CT_EVAL_OK;
        case TYPE_BOOL: case TYPE_I8: case TYPE_U8: case TYPE_F8: *out = 1; return CT_EVAL_OK;
        case TYPE_I16: case TYPE_U16: case TYPE_F16: *out = 2; return CT_EVAL_OK;
        case TYPE_I32: case TYPE_U32: case TYPE_F32: *out = 4; return CT_EVAL_OK;
        case TYPE_I64: case TYPE_U64: case TYPE_USIZE: case TYPE_F64: *out = 8; return CT_EVAL_OK;
        case TYPE_I128: case TYPE_U128: case TYPE_F128: *out = 16; return CT_EVAL_OK;
        case TYPE_POINTER: *out = 8; return CT_EVAL_OK;
        case TYPE_SLICE: case TYPE_FUNCTION: *out = 16; return CT_EVAL_OK;
        default: return CT_EVAL_INVALID;
    }
}

CtEvalStatus grove_sema_sema_eval_comptime_cast(Scope *scope, GroveAst *e, CtValue in, CtValue *out) {
    if (!e || !e->type || !out) return CT_EVAL_INVALID;
    if ((e->type->kind == TYPE_NAMED || e->type->kind == TYPE_GENERIC) && grove_sema_generic_param_for_type(scope, e->type))
        return CT_EVAL_DEFERRED;
    if (e->type->kind == TYPE_BOOL && in.kind == CT_VALUE_BOOL) { *out = in; return CT_EVAL_OK; }
    if (!grove_sema_type_is_numeric(e->type)) return CT_EVAL_INVALID;
    if (in.kind != CT_VALUE_INT && in.kind != CT_VALUE_FLOAT) return CT_EVAL_INVALID;
    if (e->type->kind == TYPE_F8 || e->type->kind == TYPE_F16 || e->type->kind == TYPE_F32 ||
        e->type->kind == TYPE_F64 || e->type->kind == TYPE_F128) {
        out->kind = CT_VALUE_FLOAT;
        out->floating = in.kind == CT_VALUE_FLOAT ? in.floating : (double)in.integer;
    } else {
        out->kind = CT_VALUE_INT;
        out->integer = in.kind == CT_VALUE_FLOAT ? (int64_t)in.floating : in.integer;
    }
    return CT_EVAL_OK;
}

CtEvalStatus grove_sema_sema_eval_comptime_binary_numeric(GroveAst *e, CtValue a, CtValue b, CtValue *out) {
    bool af = a.kind == CT_VALUE_FLOAT;
    bool bf = b.kind == CT_VALUE_FLOAT;
    bool numeric = (a.kind == CT_VALUE_INT || af) && (b.kind == CT_VALUE_INT || bf);
    if (!numeric) return CT_EVAL_INVALID;

    bool cmp = grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=") ||
               grove_str_eq_c(e->name, "<") || grove_str_eq_c(e->name, "<=") ||
               grove_str_eq_c(e->name, ">") || grove_str_eq_c(e->name, ">=");
    double da = af ? a.floating : (double)a.integer;
    double db = bf ? b.floating : (double)b.integer;
    if (cmp) {
        out->kind = CT_VALUE_BOOL;
        if (grove_str_eq_c(e->name, "==")) out->boolean = da == db;
        else if (grove_str_eq_c(e->name, "!=")) out->boolean = da != db;
        else if (grove_str_eq_c(e->name, "<")) out->boolean = da < db;
        else if (grove_str_eq_c(e->name, "<=")) out->boolean = da <= db;
        else if (grove_str_eq_c(e->name, ">")) out->boolean = da > db;
        else out->boolean = da >= db;
        return CT_EVAL_OK;
    }

    if (af || bf) {
        out->kind = CT_VALUE_FLOAT;
        if (grove_str_eq_c(e->name, "+")) out->floating = da + db;
        else if (grove_str_eq_c(e->name, "-")) out->floating = da - db;
        else if (grove_str_eq_c(e->name, "*")) out->floating = da * db;
        else if (grove_str_eq_c(e->name, "/")) {
            if (db == 0.0) return CT_EVAL_INVALID;
            out->floating = da / db;
        } else return CT_EVAL_INVALID;
        return CT_EVAL_OK;
    }

    out->kind = CT_VALUE_INT;
    if (grove_str_eq_c(e->name, "+")) out->integer = a.integer + b.integer;
    else if (grove_str_eq_c(e->name, "-")) out->integer = a.integer - b.integer;
    else if (grove_str_eq_c(e->name, "*")) out->integer = a.integer * b.integer;
    else if (grove_str_eq_c(e->name, "/")) {
        if (!b.integer) return CT_EVAL_INVALID;
        out->integer = a.integer / b.integer;
    } else if (grove_str_eq_c(e->name, "%")) {
        if (!b.integer) return CT_EVAL_INVALID;
        out->integer = a.integer % b.integer;
    } else if (grove_str_eq_c(e->name, "&")) out->integer = a.integer & b.integer;
    else if (grove_str_eq_c(e->name, "|")) out->integer = a.integer | b.integer;
    else if (grove_str_eq_c(e->name, "^")) out->integer = a.integer ^ b.integer;
    else if (grove_str_eq_c(e->name, "<<")) out->integer = a.integer << b.integer;
    else if (grove_str_eq_c(e->name, ">>")) out->integer = a.integer >> b.integer;
    else return CT_EVAL_INVALID;
    return CT_EVAL_OK;
}

CtEvalStatus grove_sema_sema_eval_comptime_value(Scope *scope, GroveAst *e, CtValue *out) {
    if (!e || !out) return CT_EVAL_INVALID;
    memset(out, 0, sizeof(*out));
    switch (e->kind) {
        case AST_BOOL:
            out->kind = CT_VALUE_BOOL; out->boolean = e->flag; return CT_EVAL_OK;
        case AST_INT:
            out->kind = CT_VALUE_INT; out->integer = (int64_t)e->int_value; return CT_EVAL_OK;
        case AST_FLOAT:
            out->kind = CT_VALUE_FLOAT; out->floating = e->float_value; return CT_EVAL_OK;
        case AST_STRING:
            out->kind = CT_VALUE_STRING; out->string = e->name; return CT_EVAL_OK;
        case AST_NAME: {
            Sym *sym = grove_sema_lookup_value(scope, e->name);
            GroveAst *decl = sym ? sym->node : NULL;
            /* `const` remains an immutable binding generally.  In a compile-
               time expression it is usable exactly when its initializer is
               itself compiler-evaluable.  This preserves normal const
               semantics while letting `if! val == 10` fold naturally. */
            if (!decl || decl->kind != AST_VAR || !decl->is_const || !decl->a)
                return CT_EVAL_INVALID;
            if (decl->comptime_evaluating) return CT_EVAL_INVALID;
            decl->comptime_evaluating = true;
            CtEvalStatus st = grove_sema_sema_eval_comptime_value(scope, decl->a, out);
            decl->comptime_evaluating = false;
            return st;
        }
        case AST_CAST: {
            CtValue v = {0};
            CtEvalStatus st = grove_sema_sema_eval_comptime_value(scope, e->a, &v);
            if (st != CT_EVAL_OK) return st;
            return grove_sema_sema_eval_comptime_cast(scope, e, v, out);
        }
        case AST_UNARY: {
            CtValue v = {0};
            CtEvalStatus st = grove_sema_sema_eval_comptime_value(scope, e->a, &v);
            if (st != CT_EVAL_OK) return st;
            if (grove_str_eq_c(e->name, "not") && v.kind == CT_VALUE_BOOL) {
                out->kind = CT_VALUE_BOOL; out->boolean = !v.boolean; return CT_EVAL_OK;
            }
            if (grove_str_eq_c(e->name, "-") && v.kind == CT_VALUE_INT) {
                out->kind = CT_VALUE_INT; out->integer = -v.integer; return CT_EVAL_OK;
            }
            if (grove_str_eq_c(e->name, "-") && v.kind == CT_VALUE_FLOAT) {
                out->kind = CT_VALUE_FLOAT; out->floating = -v.floating; return CT_EVAL_OK;
            }
            return CT_EVAL_INVALID;
        }
        case AST_BINARY: {
            CtValue a = {0}, b = {0};
            CtEvalStatus sa = grove_sema_sema_eval_comptime_value(scope, e->a, &a);
            if (grove_str_eq_c(e->name, "and") || grove_str_eq_c(e->name, "or")) {
                if (sa == CT_EVAL_OK && a.kind == CT_VALUE_BOOL) {
                    if (grove_str_eq_c(e->name, "and") && !a.boolean) { out->kind = CT_VALUE_BOOL; out->boolean = false; return CT_EVAL_OK; }
                    if (grove_str_eq_c(e->name, "or") && a.boolean) { out->kind = CT_VALUE_BOOL; out->boolean = true; return CT_EVAL_OK; }
                }
                CtEvalStatus sb = grove_sema_sema_eval_comptime_value(scope, e->b, &b);
                if (sa == CT_EVAL_INVALID || sb == CT_EVAL_INVALID) return CT_EVAL_INVALID;
                if (sa == CT_EVAL_DEFERRED || sb == CT_EVAL_DEFERRED) return CT_EVAL_DEFERRED;
                if (a.kind != CT_VALUE_BOOL || b.kind != CT_VALUE_BOOL) return CT_EVAL_INVALID;
                out->kind = CT_VALUE_BOOL;
                out->boolean = grove_str_eq_c(e->name, "and") ? (a.boolean && b.boolean) : (a.boolean || b.boolean);
                return CT_EVAL_OK;
            }
            CtEvalStatus sb = grove_sema_sema_eval_comptime_value(scope, e->b, &b);
            if (sa == CT_EVAL_INVALID || sb == CT_EVAL_INVALID) return CT_EVAL_INVALID;
            if (sa == CT_EVAL_DEFERRED || sb == CT_EVAL_DEFERRED) return CT_EVAL_DEFERRED;
            if ((grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=")) &&
                a.kind == CT_VALUE_BOOL && b.kind == CT_VALUE_BOOL) {
                out->kind = CT_VALUE_BOOL;
                out->boolean = grove_str_eq_c(e->name, "==") ? (a.boolean == b.boolean) : (a.boolean != b.boolean);
                return CT_EVAL_OK;
            }
            if ((grove_str_eq_c(e->name, "==") || grove_str_eq_c(e->name, "!=")) &&
                a.kind == CT_VALUE_STRING && b.kind == CT_VALUE_STRING) {
                out->kind = CT_VALUE_BOOL;
                bool same = grove_str_eq(a.string, b.string);
                out->boolean = grove_str_eq_c(e->name, "==") ? same : !same;
                return CT_EVAL_OK;
            }
            return grove_sema_sema_eval_comptime_binary_numeric(e, a, b, out);
        }
        default:
            return CT_EVAL_INVALID;
    }
}

CtEvalStatus grove_sema_sema_eval_comptime_bool(Scope *scope, GroveAst *e, bool *out) {
    CtValue value = {0};
    CtEvalStatus st = grove_sema_sema_eval_comptime_value(scope, e, &value);
    if (st != CT_EVAL_OK) return st;
    if (value.kind != CT_VALUE_BOOL) return CT_EVAL_INVALID;
    if (out) *out = value.boolean;
    return CT_EVAL_OK;
}

void grove_sema_sema_comptime_if(Scope *scope, GroveAst *e, bool expression_context) {
    bool selected_true = false;
    CtEvalStatus st = grove_sema_sema_eval_comptime_bool(scope, e ? e->a : NULL, &selected_true);
    if (st == CT_EVAL_INVALID) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E270", e ? e->span : (GroveSpan){0},
                  "use a Bool known at compile time, including const expressions and # builtins",
                  "if! condition is not a compile-time Bool");
        return;
    }
    if (st == CT_EVAL_DEFERRED) {
        /* A normal semantic pass must not type-check both paths: `if!` is
           selected only after generic substitution, and the paths may use
           APIs that exist for different concrete T values.

           The imported-body binding pass has a narrower job.  It records
           syntactic call targets before LLVM lowering, so it walks both
           branches in isolated child scopes while diagnostics are suppressed.
           This does not select, validate, or emit either branch; concrete
           specialization still decides the branch later. */
        if (scope->c->resolve_all_function_bodies) {
            GroveAst *branches[2] = { e->b, e->c };
            for (size_t i = 0; i < 2; ++i) {
                if (!branches[i]) continue;
                Scope speculative = {
                    scope->c, {0}, scope, scope->return_type,
                    scope->function_name, scope->receiver_name,
                    scope->strict, scope->module, scope->warning_suppression
                };
                grove_sema_sema_stmt(&speculative, branches[i]);
                grove_vec_free(&speculative.syms);
            }
        }
        if (expression_context && !e->c)
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E127", e->span,
                      "provide an else! branch for every possible specialization",
                      "if! expression requires else! branch");
        return;
    }
    GroveAst *selected = selected_true ? e->b : e->c;
    if (selected) grove_sema_sema_stmt(scope, selected);
    else if (expression_context)
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E127", e->span,
                  "provide an else! branch for every selected expression path",
                  "if! expression requires else! branch");
}

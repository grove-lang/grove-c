#include "sema_internal.h"

#include <stdio.h>
#include <string.h>

/* Structural aggregates use the same semantic ownership model as ordinary
   values.  This file owns tuple/array-specific checks rather than spreading
   token or demo-shaped branches through calls, expressions and lowering. */

static bool grove_sema_eval_nonnegative_length(Scope *scope, GroveAst *expr,
                                                uint64_t *out, const char *kind) {
    if (!expr) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E334", (GroveSpan){0},
                   "write a compile-time integer length", "%s length is missing", kind);
        return false;
    }
    grove_sema_sema_expr(scope, expr);
    CtValue value = {0};
    CtEvalStatus status = grove_sema_sema_eval_comptime_value(scope, expr, &value);
    if (status != CT_EVAL_OK || value.kind != CT_VALUE_INT || value.integer < 0) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E334", expr->span,
                   "array lengths must be non-negative compile-time integer expressions",
                   "%s length is not a compile-time non-negative integer", kind);
        return false;
    }
    *out = (uint64_t)value.integer;
    return true;
}

bool grove_sema_validate_aggregate_type(Scope *scope, GroveType *type) {
    if (!type) return true;
    switch (type->kind) {
        case TYPE_TUPLE:
            for (size_t i = 0; i < type->args.len; ++i)
                if (!grove_sema_type_exists(scope, type->args.items[i])) return false;
            return true;
        case TYPE_ARRAY:
            if (!grove_sema_type_exists(scope, type->elem)) return false;
            /* `N` in `[T; N]` may be a lexical const-pattern parameter while
               validating an aggregate trait implementation. It binds to the
               concrete array length during structural matching, so there is
               no numeric expression to evaluate at declaration time. */
            if (type->length_is_const_param) return true;
            if (!grove_sema_eval_nonnegative_length(scope, type->length_expr,
                                                    &type->length, "fixed array type"))
                return false;
            return true;
        default:
            return true;
    }
}

static bool grove_sema_name_seen(GroveVec *names, GroveStr name) {
    for (size_t i = 0; i < names->len; ++i) {
        GroveAst *prior = names->items[i];
        if (prior && grove_str_eq(prior->name, name)) return true;
    }
    return false;
}

static bool grove_sema_bind_tuple_pattern_rec(Scope *scope, GroveAst *pattern,
                                              GroveType *tuple, GroveVec *names,
                                              bool immutable) {
    if (!pattern || pattern->kind != AST_TUPLE_PATTERN) return false;
    if (!tuple || tuple->kind != TYPE_TUPLE) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E335", pattern->span,
                   "tuple destructuring requires a tuple value",
                   "destructuring pattern was used with a non-tuple type");
        return false;
    }
    if (pattern->children.len != tuple->args.len) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E336", pattern->span,
                   "make the number of bindings match the tuple type",
                   "tuple pattern has %zu fields but its type has %zu fields",
                   pattern->children.len, tuple->args.len);
        return false;
    }
    bool ok = true;
    for (size_t i = 0; i < pattern->children.len; ++i) {
        GroveAst *part = pattern->children.items[i];
        GroveType *field = tuple->args.items[i];
        if (!part || part->kind == AST_PATTERN_WILDCARD) continue;
        if (part->kind == AST_TUPLE_PATTERN) {
            if (!grove_sema_bind_tuple_pattern_rec(scope, part, field, names, immutable)) ok = false;
            continue;
        }
        if (part->kind != AST_PATTERN_BIND) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E335", part->span,
                       "use a binding, _, or a nested tuple pattern",
                       "invalid tuple destructuring pattern");
            ok = false;
            continue;
        }
        if (grove_sema_name_seen(names, part->name)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E337", part->span,
                       "choose a different binding name",
                       "duplicate binding '%.*s' in tuple pattern",
                       (int)part->name.len, part->name.data);
            ok = false;
            continue;
        }
        part->type = field;
        grove_vec_push(names, part);
        grove_sema_define(scope, part, immutable);
    }
    return ok;
}

bool grove_sema_bind_tuple_pattern(Scope *scope, GroveAst *pattern,
                                   GroveType *tuple, bool immutable) {
    GroveVec names = {0};
    bool ok = grove_sema_bind_tuple_pattern_rec(scope, pattern, tuple, &names, immutable);
    grove_vec_free(&names);
    return ok;
}

GroveType *grove_sema_tuple_field_type(Scope *scope, GroveAst *access,
                                       GroveType *base) {
    if (!base || base->kind != TYPE_TUPLE) {
        GroveAst *inner = access ? access->a : NULL;
        if (inner && inner->kind != AST_TUPLE && inner->kind != AST_UNIT) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E338", access->span,
                       "numeric fields are available only on tuple values",
                       "field `.%llu` can only be used on tuple values",
                       (unsigned long long)access->int_value);
        } else {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E338", access->span,
                       "write `(value,)` for a one-element tuple",
                       "field `.0` can only be used on tuple values; `(value)` is a parenthesized expression");
        }
        return NULL;
    }
    if (access->int_value >= base->args.len) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E339", access->span,
                   "use a tuple field index in range",
                   "tuple field index %llu is out of bounds; tuple has %zu fields, valid indexes are 0..%zu",
                   (unsigned long long)access->int_value, base->args.len,
                   base->args.len ? base->args.len - 1 : 0);
        return NULL;
    }
    return base->args.items[access->int_value];
}

bool grove_sema_check_array_index(Scope *scope, GroveAst *index, GroveType *base) {
    GroveType *idx = grove_sema_infer_expr_type(scope, index ? index->b : NULL);
    if (!grove_sema_type_is_integer(idx)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E340", index ? index->span : (GroveSpan){0},
                   "use an integer index", "array index type is not an integer");
        return false;
    }
    if (base && base->kind == TYPE_ARRAY && index && index->b &&
        index->b->kind == AST_INT && index->b->int_value >= base->length) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E341", index->b->span,
                   "use an index in the array's bounds",
                   "array index %llu is out of bounds for an array of length %llu; valid indexes are 0..%llu",
                   (unsigned long long)index->b->int_value,
                   (unsigned long long)base->length,
                   (unsigned long long)(base->length ? base->length - 1 : 0));
        return false;
    }
    return true;
}

GroveType *grove_sema_infer_array_literal_type(Scope *scope, GroveAst *expr,
                                               GroveType *expected) {
    /* In a slice-typed context, literals are first real fixed arrays and are
       then coerced through the normal [T; N] -> []T rule. */
    GroveType *expected_elem = expected && (expected->kind == TYPE_ARRAY || expected->kind == TYPE_SLICE)
        ? expected->elem : NULL;
    uint64_t expected_len = expected && expected->kind == TYPE_ARRAY ? expected->length : 0;

    if (expr->kind == AST_REPEATED_ARRAY) {
        uint64_t length = 0;
        if (!grove_sema_eval_nonnegative_length(scope, expr->b, &length,
                                                "repeated array literal"))
            return NULL;
        GroveType *elem = grove_sema_infer_expr_type_expected(scope, expr->a, expected_elem);
        if (!elem) return NULL;
        if (expected_elem && !grove_sema_types_compatible(elem, expr->a, expected_elem)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E342", expr->a->span,
                       "use a value compatible with the annotated array element type",
                       "repeated array value has incompatible element type");
        }
        if (expected && expected->kind == TYPE_ARRAY && expected_len != length) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E343", expr->span,
                       "make the repeated length match the annotated fixed array type",
                       "repeated array has length %llu but expected length is %llu",
                       (unsigned long long)length, (unsigned long long)expected_len);
        }
        GroveType *out = grove_type(scope->c, TYPE_ARRAY, expr->span);
        out->elem = expected_elem ? expected_elem : elem;
        out->length = length;
        expr->type = out;
        return out;
    }

    if (expr->children.len == 0) {
        if (!expected_elem) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E344", expr->span,
                       "add a type annotation, for example `var xs: [I32; 0] = []`",
                       "cannot infer element type of empty array");
            return NULL;
        }
        GroveType *out = grove_type(scope->c, TYPE_ARRAY, expr->span);
        out->elem = expected_elem;
        out->length = 0;
        if (expected && expected->kind == TYPE_ARRAY && expected_len != 0)
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E343", expr->span,
                       "make the literal length match the annotated fixed array type",
                       "array literal has length 0 but expected length is %llu",
                       (unsigned long long)expected_len);
        expr->type = out;
        return out;
    }

    GroveType *elem = grove_sema_infer_expr_type_expected(scope, expr->children.items[0], expected_elem);
    if (!elem) return NULL;
    for (size_t i = 1; i < expr->children.len; ++i) {
        GroveAst *item = expr->children.items[i];
        GroveType *item_ty = grove_sema_infer_expr_type_expected(scope, item, elem);
        if (!grove_sema_types_compatible(item_ty, item, elem) ||
            !grove_sema_types_compatible(elem, expr->children.items[0], item_ty)) {
            grove_diag(scope->c, GROVE_DIAG_ERROR, "E345", item->span,
                       "all array elements must have one compatible element type",
                       "array literal element %zu has a type incompatible with element 0", i);
        }
    }
    if (expected_elem && !grove_sema_types_compatible(elem, expr->children.items[0], expected_elem)) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E342", expr->span,
                   "use elements compatible with the annotated array element type",
                   "array literal element type is incompatible with the annotation");
    }
    if (expected && expected->kind == TYPE_ARRAY && expected_len != expr->children.len) {
        grove_diag(scope->c, GROVE_DIAG_ERROR, "E343", expr->span,
                   "make the literal length match the annotated fixed array type",
                   "array literal has length %zu but expected length is %llu",
                   expr->children.len, (unsigned long long)expected_len);
    }
    GroveType *out = grove_type(scope->c, TYPE_ARRAY, expr->span);
    out->elem = expected_elem ? expected_elem : elem;
    out->length = expr->children.len;
    expr->type = out;
    return out;
}

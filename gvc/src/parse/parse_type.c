#include "parse_internal.h"

GroveType *grove_parse_primitive_or_named(Parser *p, GroveToken *name) {
    GroveTypeKind k = TYPE_NAMED;
    if (grove_str_eq_c(name->text, "I8")) k = TYPE_I8;
    else if (grove_str_eq_c(name->text, "I16")) k = TYPE_I16;
    else if (grove_str_eq_c(name->text, "I32")) k = TYPE_I32;
    else if (grove_str_eq_c(name->text, "I64")) k = TYPE_I64;
    else if (grove_str_eq_c(name->text, "I128")) k = TYPE_I128;
    else if (grove_str_eq_c(name->text, "U8")) k = TYPE_U8;
    else if (grove_str_eq_c(name->text, "U16")) k = TYPE_U16;
    else if (grove_str_eq_c(name->text, "U32")) k = TYPE_U32;
    else if (grove_str_eq_c(name->text, "U64")) k = TYPE_U64;
    else if (grove_str_eq_c(name->text, "U128")) k = TYPE_U128;
    else if (grove_str_eq_c(name->text, "USize")) k = TYPE_USIZE;
    else if (grove_str_eq_c(name->text, "F8")) k = TYPE_F8;
    else if (grove_str_eq_c(name->text, "F16")) k = TYPE_F16;
    else if (grove_str_eq_c(name->text, "F32")) k = TYPE_F32;
    else if (grove_str_eq_c(name->text, "F64")) k = TYPE_F64;
    else if (grove_str_eq_c(name->text, "F128")) k = TYPE_F128;
    else if (grove_str_eq_c(name->text, "Bool")) k = TYPE_BOOL;
    GroveType *t = grove_type(p->c, k, name->span);
    t->name = name->text;
    if (grove_parse_eat(p, TOK_LT)) {
        t->kind = TYPE_GENERIC;
        while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_GT)) {
            grove_vec_push(&t->args, grove_parse_parse_type(p));
            if (!grove_parse_eat(p, TOK_COMMA)) break;
        }
        grove_parse_expect_type_gt(p, "generic type argument list must end with '>'");
    }
    return t;
}

GroveType *grove_parse_parse_type(Parser *p) {
    if (grove_parse_eat(p, TOK_LBRACKET)) {
        GroveSpan sp = grove_parse_prev(p)->span;
        if (grove_parse_eat(p, TOK_RBRACKET)) {
            GroveType *t = grove_type(p->c, TYPE_SLICE, sp);
            t->elem = grove_parse_parse_type(p);
            return t;
        }

        /* Type context owns [T; N]. It is deliberately parsed here rather
           than accepting an expression and repairing it later. */
        GroveType *elem = grove_parse_parse_type(p);
        GroveType *t = grove_type(p->c, TYPE_ARRAY, sp);
        t->elem = elem;
        grove_parse_expect(p, TOK_SEMI, "fixed array type uses [Element; Length]");
        t->length_expr = grove_parse_parse_expr(p, 0);
        grove_parse_expect(p, TOK_RBRACKET, "fixed array type ends with ']'");
        return t;
    }
    if (grove_parse_eat(p, TOK_LPAREN)) {
        GroveSpan sp = grove_parse_prev(p)->span;
        GroveVec fields = {0};
        bool comma = false;
        if (!grove_parse_is(p, TOK_RPAREN)) {
            grove_vec_push(&fields, grove_parse_parse_type(p));
            while (grove_parse_eat(p, TOK_COMMA)) {
                comma = true;
                if (grove_parse_is(p, TOK_RPAREN)) break;
                grove_vec_push(&fields, grove_parse_parse_type(p));
            }
        }
        grove_parse_expect(p, TOK_RPAREN, "parenthesized or tuple type ends with ')'");
        if (grove_parse_eat(p, TOK_FATARROW)) {
            GroveType *fn = grove_type(p->c, TYPE_FUNCTION, sp);
            fn->args = fields;
            fn->elem = grove_parse_parse_type(p);
            return fn;
        }
        if (fields.len == 0) return grove_type(p->c, TYPE_UNIT, sp);

        /* Parentheses preserve a single ordinary type (`(T)`), but a pack is
           meaningful only as a tuple-pattern field.  Therefore `(T...)` is a
           tuple pattern with one variadic field, not a parenthesized `T...`. */
        GroveType *only = fields.len == 1 ? fields.items[0] : NULL;
        if (fields.len == 1 && !comma && (!only || !only->is_pack)) return only;

        GroveType *tuple = grove_type(p->c, TYPE_TUPLE, sp);
        tuple->args = fields;
        return tuple;
    }
    if (grove_parse_eat(p, TOK_STAR)) {
        GroveType *t = grove_type(p->c, TYPE_POINTER, grove_parse_prev(p)->span);
        t->elem = grove_parse_parse_type(p);
        return t;
    }
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "type name expected");
    GroveType *out = grove_parse_primitive_or_named(p, name);

    /* Type paths use the same namespace separator as values: `time:Duration`
       and `mod1:Strooct`.  Keep the full path until semantic resolution binds
       it to the imported declaration; then canonicalize it to the owner name
       while retaining `decl` identity. */
    if (grove_parse_is(p, TOK_COLON)) {
        char buf[512];
        size_t n = 0;
        n += snprintf(buf + n, sizeof(buf) - n, "%.*s", (int)name->text.len, name->text.data);
        while (grove_parse_eat(p, TOK_COLON)) {
            GroveToken *part = grove_parse_expect(p, TOK_IDENT, "type path component expected after ':'");
            n += snprintf(buf + n, sizeof(buf) - n, ":%.*s", (int)part->text.len, part->text.data);
        }
        out->kind = TYPE_NAMED;
        out->name.data = grove_arena_strndup(&p->c->arena, buf, n);
        out->name.len = n;
        if (grove_parse_eat(p, TOK_LT)) {
            out->kind = TYPE_GENERIC;
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_GT)) {
                grove_vec_push(&out->args, grove_parse_parse_type(p));
                if (!grove_parse_eat(p, TOK_COMMA)) break;
            }
            grove_parse_expect_type_gt(p, "generic type argument list must end with '>'");
        }
    }
    if (grove_parse_eat(p, TOK_ELLIPSIS)) out->is_pack = true;
    return out;
}

GroveVec grove_parse_parse_generic_params(Parser *p) {
    GroveVec params = {0};
    if (!grove_parse_eat(p, TOK_LT)) return params;
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_GT)) {
        bool const_generic = grove_parse_eat(p, TOK_KW_CONST);
        GroveToken *g = grove_parse_expect(p, TOK_IDENT, "generic parameter name expected");
        GroveAst *pn = grove_parse_new_ast(p, AST_PARAM, g->span);
        pn->name = g->text;
        pn->is_const = true;
        pn->is_const_generic = const_generic;
        pn->is_type_pack = !const_generic && grove_parse_eat(p, TOK_ELLIPSIS);
        /* Generic constraints are ordinary type/trait bounds.  Additional
           bounds use `+` and are stored as AST_PARAM children so the semantic
           layer can validate them uniformly without trait-name special cases. */
        if (grove_parse_eat(p, TOK_COLON)) {
            pn->type = grove_parse_parse_type(p);
            while (grove_parse_eat(p, TOK_PLUS)) {
                GroveAst *bound = grove_parse_new_ast(p, AST_PARAM, grove_parse_prev(p)->span);
                bound->type = grove_parse_parse_type(p);
                grove_vec_push(&pn->children, bound);
            }
        }
        grove_vec_push(&params, pn);
        if (!grove_parse_eat(p, TOK_COMMA)) break;
    }
    grove_parse_expect_type_gt(p, "generic parameter list ends with '>'");
    return params;
}

GroveType *grove_parse_parse_explicit_generic_type(Parser *p, GroveToken *name) {
    GroveType *t = grove_type(p->c, TYPE_GENERIC, name->span);
    t->name = name->text;
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_GT)) {
        grove_vec_push(&t->args, grove_parse_parse_type(p));
        if (!grove_parse_eat(p, TOK_COMMA)) break;
    }
    grove_parse_expect_type_gt(p, "generic type argument list must end with '>'");
    return t;
}

GroveAst *grove_parse_parse_tuple_pattern(Parser *p) {
    GroveToken *open = grove_parse_expect(p, TOK_LPAREN, "tuple pattern starts with '('");
    GroveAst *pattern = grove_parse_new_ast(p, AST_TUPLE_PATTERN, open->span);
    if (grove_parse_is(p, TOK_RPAREN)) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E330", open->span,
                   "tuple destructuring needs at least one field", "empty tuple pattern is not a binding pattern");
        grove_parse_expect(p, TOK_RPAREN, "tuple pattern ends with ')'");
        return pattern;
    }
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
        GroveAst *field = NULL;
        if (grove_parse_is(p, TOK_LPAREN)) field = grove_parse_parse_tuple_pattern(p);
        else if (grove_parse_eat(p, TOK_UNDERSCORE)) field = grove_parse_new_ast(p, AST_PATTERN_WILDCARD, grove_parse_prev(p)->span);
        else {
            GroveToken *name = grove_parse_expect(p, TOK_IDENT, "tuple binding name or '_' expected");
            field = grove_parse_new_ast(p, AST_PATTERN_BIND, name->span);
            field->name = name->text;
        }
        grove_vec_push(&pattern->children, field);
        if (!grove_parse_eat(p, TOK_COMMA)) break;
        if (grove_parse_is(p, TOK_RPAREN)) break;
    }
    grove_parse_expect(p, TOK_RPAREN, "tuple pattern ends with ')'");
    return pattern;
}

GroveAst *grove_parse_parse_param(Parser *p) {
    bool is_const_param = grove_parse_eat(p, TOK_KW_CONST);
    bool is_macro = grove_parse_eat(p, TOK_HASH);
    if (is_macro) grove_diag(p->c, GROVE_DIAG_ERROR, "E263", grove_parse_prev(p)->span, "type parameters use identifiers, bounds, and commas", "unexpected `#` in type parameter list");
    bool by_ref_self = grove_parse_eat(p, TOK_AMP);

    if (grove_parse_is(p, TOK_LPAREN)) {
        GroveAst *pattern = grove_parse_parse_tuple_pattern(p);
        GroveAst *param = grove_parse_new_ast(p, AST_PARAM, pattern->span);
        param->a = pattern;
        param->flag = by_ref_self;
        param->is_mut_ref = by_ref_self;
        param->macro = is_macro;
        param->is_const_param = is_const_param;
        if (!grove_parse_eat(p, TOK_COLON)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E331", pattern->span,
                       "write `(name, ...): (T1, ...)`", "destructured tuple parameter requires an explicit tuple type");
            param->type = grove_type(p->c, TYPE_INVALID, pattern->span);
        } else {
            param->type = grove_parse_parse_type(p);
        }
        return param;
    }

    GroveToken *name = NULL;
    if (grove_parse_is(p, TOK_KW_SELF)) name = grove_parse_expect(p, TOK_KW_SELF, "self expected");
    else name = grove_parse_expect(p, TOK_IDENT, "parameter name expected");
    GroveAst *param = grove_parse_new_ast(p, AST_PARAM, name->span);
    param->name = name->text;
    param->flag = by_ref_self || grove_str_eq_c(name->text, "self");
    param->is_mut_ref = by_ref_self;
    param->macro = is_macro;
    param->is_const_param = is_const_param;
    bool slice = false;
    if (grove_parse_eat(p, TOK_LBRACKET)) { grove_parse_expect(p, TOK_RBRACKET, "slice parameter uses []"); slice = true; }
    if (grove_parse_eat(p, TOK_COLON)) {
        param->type = grove_parse_parse_type(p);
        if (slice) {
            GroveType *sl = grove_type(p->c, TYPE_SLICE, name->span);
            sl->elem = param->type;
            param->type = sl;
        }
    } else if (!grove_str_eq_c(name->text, "self") && !(p->in_operator_method_params && grove_str_eq_c(name->text, "rhs"))) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E102", name->span, "write name: Type", "parameter requires a type");
    }
    return param;
}

GroveVec grove_parse_parse_param_list(Parser *p) {
    GroveVec params = {0};
    grove_parse_expect(p, TOK_LPAREN, "parameter list starts with '('");
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
        if (grove_parse_is(p, TOK_ELLIPSIS)) {
            GroveToken *dots = grove_parse_expect(p, TOK_ELLIPSIS, "variadic marker expected");
            GroveAst *param = grove_parse_new_ast(p, AST_PARAM, dots->span);
            param->name = dots->text;
            grove_vec_push(&params, param);
            if (!grove_parse_is(p, TOK_RPAREN)) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E124", dots->span, "place ... as the last parameter", "variadic marker must end the parameter list");
                while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) p->pos++;
            }
            break;
        }
        grove_vec_push(&params, grove_parse_parse_param(p));
        if (!grove_parse_eat(p, TOK_COMMA)) break;
    }
    grove_parse_expect(p, TOK_RPAREN, "parameter list ends with ')'");
    return params;
}

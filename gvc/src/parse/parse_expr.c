#include "parse_internal.h"

static bool grove_parse_struct_literal_separator(Parser *p);

void grove_parse_append_utf8(char *out, size_t *w, unsigned long cp) {
    if (cp <= 0x7f) out[(*w)++] = (char)cp;
    else if (cp <= 0x7ff) {
        out[(*w)++] = (char)(0xc0 | (cp >> 6));
        out[(*w)++] = (char)(0x80 | (cp & 0x3f));
    } else if (cp <= 0xffff) {
        out[(*w)++] = (char)(0xe0 | (cp >> 12));
        out[(*w)++] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[(*w)++] = (char)(0x80 | (cp & 0x3f));
    } else {
        out[(*w)++] = (char)(0xf0 | (cp >> 18));
        out[(*w)++] = (char)(0x80 | ((cp >> 12) & 0x3f));
        out[(*w)++] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[(*w)++] = (char)(0x80 | (cp & 0x3f));
    }
}

int grove_parse_hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return -1;
}

GroveStr grove_parse_decode_string_token(Parser *p, GroveToken *tok) {
    GroveStr out = {0};
    if (!tok || tok->text.len < 2) return out;
    const char *raw = tok->text.data + 1;
    size_t raw_len = tok->text.len - 2;
    char *buf = grove_arena_alloc(&p->c->arena, raw_len * 4 + 1, 1);
    size_t w = 0;
    for (size_t i = 0; i < raw_len; ++i) {
        unsigned char ch = (unsigned char)raw[i];
        if (ch != '\\') { buf[w++] = (char)ch; continue; }
        if (++i >= raw_len) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E107", tok->span, "escape sequences need a character after '\\'", "unfinished escape sequence");
            break;
        }
        char e = raw[i];
        switch (e) {
            case '0': buf[w++] = '\0'; break;
            case 'n': buf[w++] = '\n'; break;
            case 'r': buf[w++] = '\r'; break;
            case 't': buf[w++] = '\t'; break;
            case 'b': buf[w++] = '\b'; break;
            case 'f': buf[w++] = '\f'; break;
            case 'v': buf[w++] = '\v'; break;
            case 'a': buf[w++] = '\a'; break;
            case '\\': buf[w++] = '\\'; break;
            case '"': buf[w++] = '"'; break;
            case '\'': buf[w++] = '\''; break;
            case 'x': {
                if (i + 2 >= raw_len || grove_parse_hex_value(raw[i + 1]) < 0 || grove_parse_hex_value(raw[i + 2]) < 0) {
                    grove_diag(p->c, GROVE_DIAG_ERROR, "E108", tok->span, "use exactly two hex digits, for example \\x0a", "invalid hex escape");
                    break;
                }
                int hi = grove_parse_hex_value(raw[++i]);
                int lo = grove_parse_hex_value(raw[++i]);
                buf[w++] = (char)((hi << 4) | lo);
                break;
            }
            case 'u': {
                if (i + 1 >= raw_len || raw[i + 1] != '{') {
                    grove_diag(p->c, GROVE_DIAG_ERROR, "E109", tok->span, "unicode escapes use \\u{...}", "invalid unicode escape");
                    break;
                }
                i += 2;
                unsigned long cp = 0;
                size_t digits = 0;
                while (i < raw_len && raw[i] != '}') {
                    int hv = grove_parse_hex_value(raw[i]);
                    if (hv < 0) {
                        grove_diag(p->c, GROVE_DIAG_ERROR, "E110", tok->span, "unicode codepoints are hexadecimal", "invalid unicode escape digit");
                        break;
                    }
                    cp = (cp << 4) | (unsigned long)hv;
                    digits++;
                    i++;
                }
                if (i >= raw_len || raw[i] != '}' || digits == 0 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) {
                    grove_diag(p->c, GROVE_DIAG_ERROR, "E111", tok->span, "use a valid scalar value like \\u{1f600}", "invalid unicode scalar value");
                    break;
                }
                grove_parse_append_utf8(buf, &w, cp);
                break;
            }
            default:
                grove_diag(p->c, GROVE_DIAG_ERROR, "E112", tok->span, "valid escapes include \\n, \\0, \\t, \\, \\\", \\xHH and \\u{HHHH}", "unknown escape sequence '\\%c'", e);
                buf[w++] = e;
                break;
        }
    }
    buf[w] = 0;
    out.data = buf;
    out.len = w;
    return out;
}

static bool grove_parse_generic_expr_suffix(Parser *p) {
    if (grove_parse_is(p, TOK_LPAREN) || grove_parse_is(p, TOK_DOT) || grove_parse_is(p, TOK_LBRACE)) return true;
    if (!grove_parse_is(p, TOK_COLON) || p->pos + 1 >= p->len) return false;
    GroveTokenKind next = p->tokens[p->pos + 1]->kind;
    return next == TOK_IDENT || grove_parse_is_operator_method_token(next);
}

bool grove_parse_looks_like_generic_expr(Parser *p) {
    if (!p || !grove_parse_is(p, TOK_LT)) return false;

    /* `<` belongs to either a comparison or an explicit generic argument list.
       Do not decide from a token allow-list: generic arguments are ordinary
       Grove types and therefore may contain module paths, nested generics,
       tuples, slices, pointers, arrays, and function types.  Probe them with
       the same type parser used by declarations, then retain the result only
       when a normal generic-expression suffix follows the closing `>`. */
    GroveCompiler probe = *p->c;
    grove_arena_init(&probe.arena);
    probe.diags = (GroveVec){0};
    probe.had_error = false;
    probe.suppress_diags = true;

    Parser look = *p;
    look.c = &probe;
    look.probing = true;
    look.probe_failed = false;

    (void)grove_parse_eat(&look, TOK_LT);
    while (!grove_parse_is(&look, TOK_EOF) && !grove_parse_is(&look, TOK_GT)) {
        if (!grove_parse_starts_type(&look)) {
            look.probe_failed = true;
            break;
        }
        (void)grove_parse_parse_type(&look);
        if (look.probe_failed || !grove_parse_eat(&look, TOK_COMMA)) break;
    }
    (void)grove_parse_expect_type_gt(&look, "generic type argument list must end with '>'");

    bool result = !look.probe_failed && grove_parse_generic_expr_suffix(&look);
    grove_arena_free(&probe.arena);
    return result;
}

bool grove_parse_token_is_primitive_type_name(GroveToken *t) {
    if (!t || t->kind != TOK_IDENT) return false;
    const char *names[] = {"I8","I16","I32","I64","I128","U8","U16","U32","U64","U128","USize","F8","F16","F32","F64","F128","Bool",NULL};
    for (int i = 0; names[i]; ++i) if (grove_str_eq_c(t->text, names[i])) return true;
    return false;
}

GroveAst *grove_parse_parse_lambda_param(Parser *p) {
    /* Keep lambda parameters inference-friendly for ordinary bindings, while
       applying the exact same explicit-annotation rule as named functions to
       tuple patterns. */
    if (grove_parse_is(p, TOK_LPAREN)) {
        GroveAst *pattern = grove_parse_parse_tuple_pattern(p);
        GroveAst *param = grove_parse_new_ast(p, AST_PARAM, pattern->span);
        param->a = pattern;
        if (!grove_parse_eat(p, TOK_COLON)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E331", pattern->span,
                       "write `(name, ...): (T1, ...)`", "destructured tuple parameter requires an explicit tuple type");
            param->type = grove_type(p->c, TYPE_INVALID, pattern->span);
        } else {
            param->type = grove_parse_parse_type(p);
        }
        return param;
    }
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "unit parameter name expected");
    GroveAst *param = grove_parse_new_ast(p, AST_PARAM, name->span);
    param->name = name->text;
    if (grove_parse_eat(p, TOK_COLON)) param->type = grove_parse_parse_type(p);
    return param;
}

void grove_parse_parse_lambda_param_list_into(Parser *p, GroveAst *u) {
    grove_parse_expect(p, TOK_LPAREN, "unit parameter list starts with '('");
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
        grove_vec_push(&u->children, grove_parse_parse_lambda_param(p));
        if (!grove_parse_eat(p, TOK_COMMA)) break;
    }
    grove_parse_expect(p, TOK_RPAREN, "unit parameter list ends with ')'");
}

GroveAst *grove_parse_parse_lambda_expr_after_captures(Parser *p, GroveAst *u) {
    grove_parse_parse_lambda_param_list_into(p, u);
    if (grove_parse_eat(p, TOK_COLON)) u->type = grove_parse_parse_type(p);
    grove_parse_expect(p, TOK_FATARROW, "unit expression uses '=>'");
    u->a = grove_parse_parse_block(p);
    return u;
}

GroveAst *grove_parse_parse_lambda_expr(Parser *p) {
    GroveAst *u = grove_parse_new_ast(p, AST_UNIT_FN, grove_parse_at(p)->span);
    if (grove_parse_eat(p, TOK_LBRACKET)) {
        while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACKET)) {
            bool by_ref = grove_parse_eat(p, TOK_AMP);
            GroveToken *cap = grove_parse_expect(p, TOK_IDENT, "captured binding name expected");
            GroveAst *c = grove_parse_new_ast(p, AST_PARAM, cap->span);
            c->name = cap->text;
            c->flag = by_ref;
            c->is_capture = true;
            /* Captures are closure-environment bindings, never ABI params.
               `macro` is reserved for declarative macro parameters. */
            grove_vec_push(&u->children, c);
            u->int_value++;
            if (!grove_parse_eat(p, TOK_COMMA)) break;
        }
        grove_parse_expect(p, TOK_RBRACKET, "capture list ends with ']'");
    }
    return grove_parse_parse_lambda_expr_after_captures(p, u);
}

bool grove_parse_paren_starts_lambda(Parser *p) {
    if (!grove_parse_is(p, TOK_LPAREN)) return false;
    size_t i = p->pos + 1;
    int depth = 1;
    while (i < p->len && depth > 0) {
        GroveTokenKind k = p->tokens[i]->kind;
        if (k == TOK_LPAREN) depth++;
        else if (k == TOK_RPAREN) depth--;
        i++;
    }
    if (depth != 0 || i >= p->len) return false;
    if (p->tokens[i]->kind == TOK_FATARROW) return true;
    if (p->tokens[i]->kind == TOK_COLON) {
        int nested = 0;
        i++;
        while (i < p->len) {
            GroveTokenKind k = p->tokens[i]->kind;
            if (k == TOK_LPAREN || k == TOK_LT || k == TOK_LBRACKET) nested++;
            else if ((k == TOK_RPAREN || k == TOK_GT || k == TOK_RBRACKET) && nested > 0) nested--;
            else if (k == TOK_FATARROW && nested == 0) return true;
            else if ((k == TOK_LBRACE || k == TOK_SEMI || k == TOK_COMMA) && nested == 0) return false;
            i++;
        }
    }
    return false;
}

bool grove_parse_bracket_starts_lambda(Parser *p) {
    if (!grove_parse_is(p, TOK_LBRACKET)) return false;
    size_t i = p->pos + 1;
    while (i < p->len && p->tokens[i]->kind != TOK_RBRACKET && p->tokens[i]->kind != TOK_EOF) i++;
    return i + 1 < p->len && p->tokens[i]->kind == TOK_RBRACKET && p->tokens[i + 1]->kind == TOK_LPAREN;
}

GroveAst *grove_parse_parse_primary(Parser *p) {
    GroveToken *t = grove_parse_at(p);
    if (grove_parse_is(p, TOK_KW_IF)) return grove_parse_parse_if(p, true);
    if (grove_parse_is(p, TOK_KW_WHEN)) return grove_parse_parse_when(p, true);
    if (grove_parse_bracket_starts_lambda(p)) return grove_parse_parse_lambda_expr(p);
    if (grove_parse_paren_starts_lambda(p)) return grove_parse_parse_lambda_expr(p);
    if (grove_parse_is(p, TOK_ATTR)) {
        GroveVec attrs = {0};
        grove_parse_parse_attrs(p, &attrs);
        GroveSpan span = attrs.len ? ((GroveAst *)attrs.items[0])->span : t->span;
        grove_diag(p->c, GROVE_DIAG_ERROR, "E117", span,
                  "place annotations before a declaration, statement, or block",
                  "@ is reserved for annotations");
        return grove_parse_new_ast(p, AST_UNIT, span);
    }
    if (grove_parse_eat(p, TOK_INT)) { GroveAst *n = grove_parse_new_ast(p, AST_INT, t->span); n->int_value = t->int_value; return n; }
    if (grove_parse_eat(p, TOK_FLOAT)) { GroveAst *n = grove_parse_new_ast(p, AST_FLOAT, t->span); n->float_value = t->float_value; return n; }
    if (grove_parse_eat(p, TOK_KW_TRUE) || grove_parse_eat(p, TOK_KW_FALSE)) { GroveAst *n = grove_parse_new_ast(p, AST_BOOL, t->span); n->flag = t->kind == TOK_KW_TRUE; return n; }
    if (grove_parse_eat(p, TOK_STRING)) {
        GroveAst *n = grove_parse_new_ast(p, AST_STRING, t->span);
        n->name = grove_parse_decode_string_token(p, t);
        return n;
    }
    if (grove_parse_eat(p, TOK_IDENT) || grove_parse_eat(p, TOK_KW_SELF)) {
        GroveAst *n = grove_parse_new_ast(p, AST_NAME, t->span);
        n->name = t->text;
        if (t->kind == TOK_IDENT && grove_parse_looks_like_generic_expr(p) && grove_parse_eat(p, TOK_LT)) n->type = grove_parse_parse_explicit_generic_type(p, t);
        return n;
    }
    if (grove_parse_eat(p, TOK_UNDERSCORE)) { GroveAst *n = grove_parse_new_ast(p, AST_PATTERN_WILDCARD, t->span); return n; }
    if (grove_parse_eat(p, TOK_LPAREN)) {
        if (grove_parse_eat(p, TOK_RPAREN)) return grove_parse_new_ast(p, AST_UNIT, t->span);
        GroveAst *first = grove_parse_parse_expr(p, 0);
        if (!grove_parse_eat(p, TOK_COMMA)) {
            grove_parse_expect(p, TOK_RPAREN, "parenthesized expression ends with ')'");
            return first;
        }
        GroveAst *tuple = grove_parse_new_ast(p, AST_TUPLE, t->span);
        grove_vec_push(&tuple->children, first);
        while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
            grove_vec_push(&tuple->children, grove_parse_parse_expr(p, 0));
            if (!grove_parse_eat(p, TOK_COMMA)) break;
        }
        grove_parse_expect(p, TOK_RPAREN, "tuple expression ends with ')'");
        return tuple;
    }
    /* A slice literal is a typed aggregate literal too: `[]U8 { ptr: p,
       len: n }`. Parse this before ordinary array-expression handling. The
       bounded lookahead deliberately covers the simple `[]Name {` form used
       by core; named/generic aggregate literals remain handled by postfix
       `Type { ... }` below. */
    if (grove_parse_is(p, TOK_LBRACKET) && p->pos + 3 < p->len &&
        p->tokens[p->pos + 1]->kind == TOK_RBRACKET &&
        p->tokens[p->pos + 2]->kind == TOK_IDENT &&
        p->tokens[p->pos + 3]->kind == TOK_LBRACE) {
        GroveType *slice_type = grove_parse_parse_type(p);
        GroveToken *lb = grove_parse_expect(p, TOK_LBRACE, "slice literal starts with '{'");
        GroveAst *lit = grove_parse_new_ast(p, AST_STRUCT_LITERAL, lb->span);
        lit->type = slice_type;
        while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
            GroveToken *fname = grove_parse_expect(p, TOK_IDENT, "slice literal field name expected");
            grove_parse_expect(p, TOK_COLON, "slice literal field uses ':'");
            GroveAst *f = grove_parse_new_ast(p, AST_FIELD, fname->span);
            f->name = fname->text;
            f->a = grove_parse_parse_expr(p, 0);
            grove_vec_push(&lit->children, f);
            if (!grove_parse_struct_literal_separator(p)) break;
        }
        grove_parse_expect(p, TOK_RBRACE, "slice literal ends with '}'");
        return lit;
    }
    if (grove_parse_eat(p, TOK_LBRACKET)) {
        GroveAst *lit = grove_parse_new_ast(p, AST_ARRAY_LITERAL, t->span);
        if (grove_parse_eat(p, TOK_RBRACKET)) return lit;
        GroveAst *first = grove_parse_parse_expr(p, 0);
        if (grove_parse_eat(p, TOK_SEMI)) {
            GroveAst *rep = grove_parse_new_ast(p, AST_REPEATED_ARRAY, t->span);
            rep->a = first;
            rep->b = grove_parse_parse_expr(p, 0);
            grove_parse_expect(p, TOK_RBRACKET, "repeated array literal ends with ']'");
            return rep;
        }
        grove_vec_push(&lit->children, first);
        while (grove_parse_eat(p, TOK_COMMA)) {
            if (grove_parse_is(p, TOK_RBRACKET)) break;
            grove_vec_push(&lit->children, grove_parse_parse_expr(p, 0));
        }
        grove_parse_expect(p, TOK_RBRACKET, "array literal ends with ']'");
        return lit;
    }
    if (grove_parse_eat(p, TOK_LBRACE)) {
        /* A struct literal begins with its concrete type. Do not reinterpret
           this token sequence as a block or defer the error to sema. */
        grove_diag(p->c, GROVE_DIAG_ERROR, "E332", t->span,
                   "start a struct literal with its concrete type, for example `Point { x: 1, y: 2 }`",
                   "struct literals use `Type { field: value }`");
        int depth = 1;
        while (!grove_parse_is(p, TOK_EOF) && depth > 0) {
            if (grove_parse_eat(p, TOK_LBRACE)) { depth++; continue; }
            if (grove_parse_eat(p, TOK_RBRACE)) { depth--; continue; }
            p->pos++;
        }
        return grove_parse_new_ast(p, AST_UNIT, t->span);
    }
    grove_diag(p->c, GROVE_DIAG_ERROR, "E103", grove_parse_at(p)->span, "expression expected here", "unexpected %s in expression", grove_token_name(grove_parse_at(p)->kind));
    p->pos++;
    return grove_parse_new_ast(p, AST_UNIT, t->span);
}

int grove_parse_prefix_bp(GroveTokenKind k) {
    switch (k) {
        case TOK_MINUS: case TOK_BANG: case TOK_KW_NOT: case TOK_STAR: case TOK_AMP: case TOK_DOLLAR: return 21;
        default: return 0;
    }
}


static bool grove_parse_append_literal_type_path(GroveAst *head, char *buf, size_t cap,
                                                 size_t *len, GroveType **generic) {
    if (!head || !buf || !len) return false;
    if (head->kind == AST_NAME) {
        if (*len + head->name.len >= cap) return false;
        memcpy(buf + *len, head->name.data, head->name.len);
        *len += head->name.len;
        if (head->type && head->type->kind == TYPE_GENERIC) *generic = head->type;
        return true;
    }
    if (head->kind == AST_STATIC_ACCESS) {
        if (!grove_parse_append_literal_type_path(head->a, buf, cap, len, generic)) return false;
        if (*len + 1 + head->name.len >= cap) return false;
        buf[(*len)++] = ':';
        memcpy(buf + *len, head->name.data, head->name.len);
        *len += head->name.len;
        if (head->type && head->type->kind == TYPE_GENERIC) *generic = head->type;
        return true;
    }
    return false;
}

static GroveType *grove_parse_literal_head_type(Parser *p, GroveAst *head) {
    char path[1024];
    size_t len = 0;
    GroveType *generic = NULL;
    if (!grove_parse_append_literal_type_path(head, path, sizeof(path), &len, &generic) || len == 0) return NULL;
    GroveType *out = grove_type(p->c, generic ? TYPE_GENERIC : TYPE_NAMED, head->span);
    out->name.data = grove_arena_strndup(&p->c->arena, path, len);
    out->name.len = len;
    if (generic) out->args = generic->args;
    return out;
}

static bool grove_parse_struct_literal_separator(Parser *p) {
    if (grove_parse_eat(p, TOK_COMMA)) return true;
    if (!grove_parse_eat(p, TOK_SEMI)) return false;
    while (grove_parse_eat(p, TOK_SEMI)) {}
    return true;
}

static bool grove_parse_starts_type_literal(Parser *p, GroveAst *head) {
    if (!head || !grove_parse_is(p, TOK_LBRACE)) return false;
    if (!grove_parse_literal_head_type(p, head)) return false;
    if (grove_parse_is(p, TOK_RBRACE)) return true;
    return p->pos + 2 < p->len && p->tokens[p->pos + 1]->kind == TOK_IDENT &&
           p->tokens[p->pos + 2]->kind == TOK_COLON &&
           !grove_parse_postfix_brace_starts_match_arm(p);
}

static GroveAst *grove_parse_struct_literal_after_type(Parser *p, GroveAst *head) {
    GroveToken *lb = grove_parse_expect(p, TOK_LBRACE, "struct literal starts with '{'");
    GroveAst *lit = grove_parse_new_ast(p, AST_STRUCT_LITERAL, lb->span);
    lit->type = grove_parse_literal_head_type(p, head);
    if (!lit->type) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E332", head ? head->span : lb->span,
                   "write a concrete type before `{`", "invalid struct literal type head");
        lit->type = grove_type(p->c, TYPE_INVALID, lb->span);
    }
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        GroveToken *fname = grove_parse_expect(p, TOK_IDENT, "struct literal field name expected");
        grove_parse_expect(p, TOK_COLON, "struct literal field uses ':'");
        GroveAst *f = grove_parse_new_ast(p, AST_FIELD, fname->span);
        f->name = fname->text;
        f->a = grove_parse_parse_expr(p, 0);
        grove_vec_push(&lit->children, f);
        if (!grove_parse_struct_literal_separator(p)) break;
    }
    grove_parse_expect(p, TOK_RBRACE, "struct literal ends with '}'");
    return lit;
}

int grove_parse_infix_bp(GroveTokenKind k, int *rbp) {
    switch (k) {
        case TOK_DOTDOT: case TOK_DOTDOTEQ: *rbp = 2; return 1;
        case TOK_KW_AS: *rbp = 4; return 3;
        case TOK_OROR: case TOK_KW_OR: *rbp = 6; return 5;
        case TOK_ANDAND: case TOK_KW_AND: *rbp = 8; return 7;
        case TOK_EQEQ: case TOK_NE: case TOK_LT: case TOK_LE: case TOK_GT: case TOK_GE: *rbp = 10; return 9;
        case TOK_PIPE: *rbp = 10; return 9;
        case TOK_CARET: *rbp = 12; return 11;
        case TOK_AMP: *rbp = 14; return 13;
        case TOK_SHL: case TOK_SHR: *rbp = 16; return 15;
        case TOK_PLUS: case TOK_MINUS: *rbp = 18; return 17;
        case TOK_STAR: case TOK_SLASH: case TOK_PERCENT: *rbp = 20; return 19;
        default: return 0;
    }
}

/* `?` is both postfix try propagation and the leading delimiter of the
   conditional operator. A postfix try ends an expression; ternary begins its
   then-expression. The distinction is grammatical rather than type-based, so
   parsing never knows Result/Option or any standard-library variant. */
static bool grove_parse_question_is_postfix_try(Parser *p) {
    if (!p || !grove_parse_is(p, TOK_QUESTION)) return false;
    GroveToken *question = grove_parse_at(p);
    GroveToken *next = p->pos + 1 < p->len ? p->tokens[p->pos + 1] : NULL;
    if (!next) return true;
    switch (next->kind) {
        case TOK_EOF: case TOK_SEMI: case TOK_COMMA: case TOK_RPAREN:
        case TOK_RBRACKET: case TOK_RBRACE: case TOK_FATARROW:
            return true;
        default:
            break;
    }
    /* Grove is newline-sensitive at statement level. A line break after the
       postfix operator closes the expression unless the caller explicitly
       disabled newline boundaries (for example within parens). */
    return next->span.line > question->span.line;
}

GroveAst *grove_parse_parse_expr(Parser *p, int min_bp) {
    p->expression_depth++;
    GroveAst *lhs;
    /* `$capture` and `$capture...` exist only in declarative macro replacement
       syntax.  They are AST nodes, never runtime unary operators. */
    if (p->in_macro_template && grove_parse_is(p, TOK_DOLLAR)) {
        GroveToken *dollar = grove_parse_expect(p, TOK_DOLLAR, "macro replacement capture starts with '$'");
        GroveToken *name = grove_parse_expect(p, TOK_IDENT, "macro capture name expected after '$'");
        lhs = grove_parse_new_ast(p, grove_parse_eat(p, TOK_ELLIPSIS) ? AST_MACRO_SPREAD : AST_MACRO_CAPTURE, dollar->span);
        lhs->name = name->text;
    } else if (!p->in_macro_template && grove_parse_is(p, TOK_DOLLAR)) {
        GroveToken *dollar = grove_parse_expect(p, TOK_DOLLAR, "'$' is only valid in a macro replacement");
        grove_diag(p->c, GROVE_DIAG_ERROR, "E263", dollar->span,
                   "use `$name` only inside a declarative macro replacement", "macro capture escaped into runtime code");
        if (grove_parse_is(p, TOK_IDENT)) p->pos++;
        lhs = grove_parse_new_ast(p, AST_UNIT, dollar->span);
    } else {
        int pbp = grove_parse_prefix_bp(grove_parse_at(p)->kind);
        if (pbp) {
            GroveToken *op = grove_parse_at(p); p->pos++;
            lhs = grove_parse_new_ast(p, AST_UNARY, op->span);
            lhs->name = grove_parse_canonical_operator_name(op);
            lhs->a = grove_parse_parse_expr(p, pbp);
        } else {
            lhs = grove_parse_parse_primary(p);
        }
    }
    for (;;) {
        if (p->stop_expr_at_newline && grove_parse_at_statement_boundary(p)) break;
        if (p->stop_ternary_colon_at_depth == p->expression_depth && grove_parse_is(p, TOK_COLON)) break;
        /* A postfix `Type { field: value }` literal must not consume the
           brace that begins a match body such as `match value { Enum:Case()
           => ... }`.  The first match arm grove_parse_is static-access shaped, while a
           literal entry grove_parse_is a field initializer. */
        /* A control-flow header is syntactically followed by a block. At its
           outer expression depth, prefer that block over `Name { ... }`; this
           makes `if enabled { ... }` and `for item in items { ... }` parse as
           control flow even when their first body statement begins `io:write`.
           Parenthesized headers have a deeper expression depth and therefore
           retain explicit type literals: `if (Point { x: 1 }) { ... }`. */
        if (p->control_header_expr_depth != p->expression_depth &&
            grove_parse_starts_type_literal(p, lhs)) {
            lhs = grove_parse_struct_literal_after_type(p, lhs);
            continue;
        }
        /* Postfix propagation binds tighter than all infix operators. */
        if (grove_parse_question_is_postfix_try(p)) {
            GroveToken *question = grove_parse_expect(p, TOK_QUESTION, "try propagation uses '?' after an expression");
            GroveAst *try_expr = grove_parse_new_ast(p, AST_TRY, question->span);
            try_expr->a = lhs;
            lhs = try_expr;
            continue;
        }
        /* `condition ? then_value : else_value` is right associative and has
           lower precedence than logical-or. Its ':' is parsed with a direct
           frame marker so normal Type:member and start:end:step syntax remain
           valid inside nested expressions. */
        if (grove_parse_is(p, TOK_QUESTION) && min_bp <= 2) {
            GroveToken *question = grove_parse_expect(p, TOK_QUESTION, "conditional expression starts with '?'");
            unsigned previous_stop = p->stop_ternary_colon_at_depth;
            p->stop_ternary_colon_at_depth = p->expression_depth + 1;
            GroveAst *then_value = grove_parse_parse_expr(p, 0);
            p->stop_ternary_colon_at_depth = previous_stop;
            grove_parse_expect(p, TOK_COLON, "conditional expression needs ':' before the else value");
            GroveAst *otherwise = grove_parse_parse_expr(p, 2);
            GroveAst *conditional = grove_parse_new_ast(p, AST_TERNARY, question->span);
            conditional->a = lhs;
            conditional->b = then_value;
            conditional->c = otherwise;
            lhs = conditional;
            continue;
        }
        if (grove_parse_eat(p, TOK_LPAREN)) {
            GroveAst *call = grove_parse_new_ast(p, AST_CALL, lhs->span);
            call->a = lhs;
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
                /* A braced argument is unambiguously a block in call position.
                   This is needed by declarative macros such as
                   `repeat(10, { ... })`: parsing it as an expression used to
                   treat it as a type literal before macro matching
                   and emit E332 before macro matching ever ran.  Ordinary
                   calls may carry the AST_BLOCK too; semantic analysis will
                   still reject it when a runtime function has no compatible
                   block-valued parameter. */
                GroveAst *argument = grove_parse_is(p, TOK_LBRACE)
                    ? grove_parse_parse_block(p)
                    : grove_parse_parse_expr(p, 0);
                grove_vec_push(&call->children, argument);
                if (!grove_parse_eat(p, TOK_COMMA)) break;
            }
            grove_parse_expect(p, TOK_RPAREN, "call ends with ')'");
            lhs = call;
            continue;
        }
        if (grove_parse_eat(p, TOK_LBRACKET)) {
            GroveAst *idx = grove_parse_new_ast(p, AST_INDEX, lhs->span);
            idx->a = lhs;
            idx->b = grove_parse_parse_expr(p, 0);
            grove_parse_expect(p, TOK_RBRACKET, "index expression ends with ']'");
            lhs = idx;
            continue;
        }
        if (grove_parse_is(p, TOK_DOT) && p->tokens[p->pos + 1]->kind == TOK_INT) {
            GroveToken *dot = grove_parse_expect(p, TOK_DOT, "tuple field access uses '.'");
            GroveToken *index = grove_parse_expect(p, TOK_INT, "tuple field index expected after '.'");
            GroveAst *acc = grove_parse_new_ast(p, AST_NUMERIC_FIELD_ACCESS, dot->span);
            acc->a = lhs;
            acc->int_value = index->int_value;
            lhs = acc;
            continue;
        }
        if (grove_parse_is(p, TOK_DOT) || (grove_parse_is(p, TOK_COLON) && (p->tokens[p->pos + 1]->kind == TOK_IDENT || grove_parse_is_operator_method_token(p->tokens[p->pos + 1]->kind)))) {
            GroveToken *op = grove_parse_at(p); p->pos++;
            GroveToken *member = grove_parse_expect_ident_or_operator_method(p, "member name expected");
            GroveAst *acc = grove_parse_new_ast(p, op->kind == TOK_DOT ? AST_FIELD_ACCESS : AST_STATIC_ACCESS, op->span);
            acc->a = lhs;
            acc->name = grove_parse_canonical_operator_name(member);
            /* Method/static calls can carry explicit method generic arguments:
               value.parse<I32>() or Type.make<T>().  Store them on the
               access node itself, separate from generic arguments on the
               receiver/base like Vec<String>:new(). */
            if (grove_parse_looks_like_generic_expr(p) && grove_parse_eat(p, TOK_LT)) {
                acc->type = grove_parse_parse_explicit_generic_type(p, member);
            }
            lhs = acc;
            continue;
        }
        /* Editors routinely ask the compiler to analyze a buffer while the
           user has typed `Type:` but not its member yet. Do not reinterpret
           that incomplete static path as a three-part range (`a:b:c`): range
           recovery would consume the closing brace and run past the token
           stream. Preserve a recoverable static-access AST instead. */
        if (grove_parse_is(p, TOK_COLON) &&
            (p->tokens[p->pos + 1]->kind == TOK_RBRACE || p->tokens[p->pos + 1]->kind == TOK_RPAREN ||
             p->tokens[p->pos + 1]->kind == TOK_RBRACKET || p->tokens[p->pos + 1]->kind == TOK_COMMA ||
             p->tokens[p->pos + 1]->kind == TOK_SEMI || p->tokens[p->pos + 1]->kind == TOK_EOF)) {
            GroveToken *op = grove_parse_at(p); p->pos++;
            grove_diag(p->c, GROVE_DIAG_ERROR, "E101", op->span,
                       "write a member name after ':'", "member name expected after ':'");
            GroveAst *acc = grove_parse_new_ast(p, AST_STATIC_ACCESS, op->span);
            acc->a = lhs;
            acc->is_invalid = true;
            lhs = acc;
            break;
        }
        if (grove_parse_is(p, TOK_COLON) && min_bp <= 1) {
            GroveToken *op = grove_parse_at(p); p->pos++;
            GroveAst *range = grove_parse_new_ast(p, AST_RANGE, op->span);
            range->name = op->text;
            range->a = lhs;
            range->b = grove_parse_parse_expr(p, 2);
            grove_parse_expect(p, TOK_COLON, "step range uses start:end:step");
            range->c = grove_parse_parse_expr(p, 2);
            lhs = range;
            continue;
        }
        int rbp = 0;
        int lbp = grove_parse_infix_bp(grove_parse_at(p)->kind, &rbp);
        if (!lbp || lbp < min_bp) break;
        GroveToken *op = grove_parse_at(p); p->pos++;
        if (op->kind == TOK_KW_AS) {
            GroveAst *cast = grove_parse_new_ast(p, AST_CAST, op->span);
            cast->a = lhs;
            cast->type = grove_parse_parse_type(p);
            lhs = cast;
            continue;
        }
        GroveAst *bin = grove_parse_new_ast(p, (op->kind == TOK_DOTDOT || op->kind == TOK_DOTDOTEQ) ? AST_RANGE : AST_BINARY, op->span);
        bin->name = grove_parse_canonical_operator_name(op);
        bin->flag = op->kind == TOK_DOTDOTEQ;
        bin->a = lhs;
        /* `for i in 0.. { ... }` grove_parse_is an intentionally open-ended range.
           Do not consume the block's `{` as an expression; leave b == NULL
           so semantic analysis/codegen can treat it as an infinite loop. */
        if (op->kind == TOK_DOTDOT && grove_parse_is(p, TOK_LBRACE)) {
            bin->b = NULL;
        } else {
            bin->b = grove_parse_parse_expr(p, rbp);
        }
        lhs = bin;
    }
    p->expression_depth--;
    return lhs;
}

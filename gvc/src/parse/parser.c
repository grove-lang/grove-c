#include "parse_internal.h"

GroveToken *grove_parse_at(Parser *p) {
    if (p->pending_type_gt > 0) return &p->synthetic_gt;
    return p->tokens[p->pos];
}

GroveToken *grove_parse_prev(Parser *p) { return p->tokens[p->pos ? p->pos - 1 : 0]; }

bool grove_parse_is(Parser *p, GroveTokenKind k) { return grove_parse_at(p)->kind == k; }

bool grove_parse_eat(Parser *p, GroveTokenKind k) {
    if (p->pending_type_gt > 0) {
        if (k == TOK_GT) { p->pending_type_gt--; return true; }
        return false;
    }
    if (grove_parse_is(p, k)) { p->pos++; return true; }
    return false;
}

GroveToken *grove_parse_expect(Parser *p, GroveTokenKind k, const char *msg) {
    if (p->pending_type_gt > 0) {
        GroveToken *tok = &p->synthetic_gt;
        if (k == TOK_GT) { p->pending_type_gt--; return tok; }
        if (p->probing) p->probe_failed = true;
        else grove_diag(p->c, GROVE_DIAG_ERROR, "E101", tok->span, msg, "expected %s, got %s", grove_token_name(k), grove_token_name(tok->kind));
        return tok;
    }
    if (grove_parse_is(p, k)) return p->tokens[p->pos++];
    GroveToken *bad = grove_parse_at(p);
    if (p->probing) p->probe_failed = true;
    else grove_diag(p->c, GROVE_DIAG_ERROR, "E101", bad->span, msg, "expected %s, got %s", grove_token_name(k), grove_token_name(bad->kind));
    if (bad->kind != TOK_EOF) p->pos++;
    return bad;
}

bool grove_parse_at_statement_boundary(Parser *p) {
    if (!p || p->pending_type_gt > 0) return false;
    if (grove_parse_is(p, TOK_EOF) || grove_parse_is(p, TOK_RBRACE)) return true;
    if (p->pos == 0 || p->pos >= p->len) return false;
    GroveToken *last = grove_parse_prev(p);
    GroveToken *next = grove_parse_at(p);
    return last && next && next->span.line > last->span.line;
}

size_t grove_parse_consume_explicit_statement_separators(Parser *p) {
    size_t count = 0;
    while (grove_parse_eat(p, TOK_SEMI)) count++;
    return count;
}

void grove_parse_skip_empty_statements(Parser *p) {
    (void)grove_parse_consume_explicit_statement_separators(p);
}

bool grove_parse_consume_statement_end(Parser *p, const char *msg) {
    if (grove_parse_consume_explicit_statement_separators(p)) return true;
    if (grove_parse_at_statement_boundary(p)) return true;
    GroveToken *bad = grove_parse_at(p);
    grove_diag(p->c, GROVE_DIAG_ERROR, "E101", bad->span,
              "end the statement with a newline or ';'",
              "%s", msg);
    if (bad->kind != TOK_EOF) p->pos++;
    return false;
}

bool grove_parse_consume_braced_statement_end(Parser *p, const char *msg) {
    if (grove_parse_consume_explicit_statement_separators(p)) return true;
    if (grove_parse_at_statement_boundary(p)) return true;
    if (p && p->pos > 0 && grove_parse_prev(p)->kind == TOK_RBRACE) return true;
    GroveToken *bad = grove_parse_at(p);
    grove_diag(p->c, GROVE_DIAG_ERROR, "E101", bad->span,
              "end the statement with a newline or ';'",
              "%s", msg);
    if (bad->kind != TOK_EOF) p->pos++;
    return false;
}

GroveStr grove_parse_canonical_operator_name(GroveToken *tok) {
    if (!tok) return (GroveStr){0};
    switch (tok->kind) {
        case TOK_BANG:
        case TOK_KW_NOT: return grove_str("not");
        case TOK_ANDAND:
        case TOK_KW_AND: return grove_str("and");
        case TOK_OROR:
        case TOK_KW_OR: return grove_str("or");
        default: return tok->text;
    }
}

GroveToken *grove_parse_expect_type_gt(Parser *p, const char *msg) {
    if (p->pending_type_gt > 0) return grove_parse_expect(p, TOK_GT, msg);
    if (grove_parse_is(p, TOK_GT)) return grove_parse_expect(p, TOK_GT, msg);
    if (grove_parse_is(p, TOK_SHR)) {
        GroveToken *tok = grove_parse_at(p);
        p->pos++;
        p->synthetic_gt = *tok;
        p->synthetic_gt.kind = TOK_GT;
        if (tok->text.len > 1) {
            p->synthetic_gt.text.data = tok->text.data + 1;
            p->synthetic_gt.text.len = 1;
        }
        p->pending_type_gt = 1;
        return tok;
    }
    return grove_parse_expect(p, TOK_GT, msg);
}

bool grove_parse_is_operator_method_token(GroveTokenKind k) {
    switch (k) {
        case TOK_PLUS: case TOK_MINUS: case TOK_STAR: case TOK_SLASH: case TOK_PERCENT:
        case TOK_CARET: case TOK_SHL: case TOK_SHR: case TOK_AMP: case TOK_PIPE:
        case TOK_EQEQ: case TOK_NE: case TOK_LT: case TOK_LE: case TOK_GT: case TOK_GE:
        case TOK_ANDAND: case TOK_OROR:
        case TOK_KW_NOT: case TOK_KW_AND: case TOK_KW_OR:
            return true;
        default:
            return false;
    }
}

GroveToken *grove_parse_expect_ident_or_operator_method(Parser *p, const char *msg) {
    if (grove_parse_is(p, TOK_IDENT) || grove_parse_is_operator_method_token(grove_parse_at(p)->kind)) return p->tokens[p->pos++];
    GroveToken *bad = grove_parse_at(p);
    grove_diag(p->c, GROVE_DIAG_ERROR, "E101", bad->span, msg, "expected method name or operator, got %s", grove_token_name(bad->kind));
    if (bad->kind != TOK_EOF) p->pos++;
    return bad;
}

bool grove_parse_starts_type(Parser *p) {
    return grove_parse_is(p, TOK_IDENT) || grove_parse_is(p, TOK_LPAREN) || grove_parse_is(p, TOK_STAR) || grove_parse_is(p, TOK_LBRACKET);
}

bool grove_parse_literal_entry_starts_static_access(Parser *p) {
    if (!grove_parse_is(p, TOK_IDENT) || p->pos + 2 >= p->len) return false;
    if (p->tokens[p->pos + 1]->kind != TOK_COLON) return false;
    GroveTokenKind member = p->tokens[p->pos + 2]->kind;
    if (member != TOK_IDENT && !grove_parse_is_operator_method_token(member)) return false;

    int parens = 0, brackets = 0, braces = 0;
    for (size_t i = p->pos + 3; i < p->len; ++i) {
        GroveTokenKind k = p->tokens[i]->kind;
        if (k == TOK_LPAREN) parens++;
        else if (k == TOK_RPAREN && parens > 0) parens--;
        else if (k == TOK_LBRACKET) brackets++;
        else if (k == TOK_RBRACKET && brackets > 0) brackets--;
        else if (k == TOK_LBRACE) braces++;
        else if (k == TOK_RBRACE) {
            if (braces > 0) braces--;
            else if (parens == 0 && brackets == 0) return false;
        }
        if (parens == 0 && brackets == 0 && braces == 0) {
            if (k == TOK_FATARROW) return true;
            if (k == TOK_COMMA || k == TOK_SEMI) return false;
        }
    }
    return false;
}

bool grove_parse_postfix_brace_starts_match_arm(Parser *p) {
    if (!grove_parse_is(p, TOK_LBRACE)) return false;
    Parser body = *p;
    body.pos++;
    return grove_parse_literal_entry_starts_static_access(&body);
}

GroveAst *grove_parse_new_ast(Parser *p, GroveAstKind k, GroveSpan span) { return grove_ast(p->c, k, span); }

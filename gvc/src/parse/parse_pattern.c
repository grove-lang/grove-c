#include "parse_internal.h"

GroveAst *grove_parse_parse_match(Parser *p) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_MATCH, "match expected");
    GroveAst *m = grove_parse_new_ast(p, AST_MATCH, kw->span);
    m->a = grove_parse_parse_expr(p, 0);
    grove_parse_expect(p, TOK_LBRACE, "match body starts with '{'");
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        GroveAst *arm = grove_parse_new_ast(p, AST_MATCH_ARM, grove_parse_at(p)->span);
        arm->a = grove_parse_parse_expr(p, 0);
        grove_parse_expect(p, TOK_FATARROW, "match arm uses '=>'");
        if (grove_parse_is(p, TOK_LBRACE)) arm->b = grove_parse_parse_block(p);
        else arm->b = grove_parse_parse_expr(p, 0);
        grove_vec_push(&m->children, arm);
        /* Arms may be comma-separated as before, or statement-separated with
           explicit semicolons.  Newlines remain ghost separators because the
           next arm begins grove_parse_at a fresh parser iteration. */
        while (grove_parse_eat(p, TOK_COMMA) || grove_parse_eat(p, TOK_SEMI)) { }

    }
    grove_parse_expect(p, TOK_RBRACE, "match body ends with '}'");
    return m;
}

static bool grove_parse_when_relative_operator(GroveTokenKind kind) {
    return kind == TOK_LT || kind == TOK_LE || kind == TOK_GT || kind == TOK_GE ||
           kind == TOK_EQEQ || kind == TOK_NE;
}

GroveAst *grove_parse_parse_when(Parser *p, bool as_expr) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_WHEN, "when expected");
    GroveAst *w = grove_parse_new_ast(p, AST_WHEN, kw->span);
    w->flag = as_expr;
    w->when_has_subject = !grove_parse_is(p, TOK_LBRACE);
    if (w->when_has_subject) w->a = grove_parse_parse_expr(p, 0);
    grove_parse_expect(p, TOK_LBRACE, "when body starts with '{'");

    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        GroveAst *arm = grove_parse_new_ast(p, AST_MATCH_ARM, grove_parse_at(p)->span);
        if (grove_parse_eat(p, TOK_KW_ELSE)) {
            arm->a = grove_parse_new_ast(p, AST_PATTERN_WILDCARD, grove_parse_prev(p)->span);
        } else if (w->when_has_subject && grove_parse_when_relative_operator(grove_parse_at(p)->kind)) {
            GroveToken *op = grove_parse_at(p); p->pos++;
            GroveAst *relative = grove_parse_new_ast(p, AST_BINARY, op->span);
            relative->name = grove_parse_canonical_operator_name(op);
            relative->b = grove_parse_parse_expr(p, 0);
            arm->a = relative;
            arm->when_relative = true;
        } else {
            arm->a = grove_parse_parse_expr(p, 0);
        }
        grove_parse_expect(p, TOK_FATARROW, "when arm uses '=>'");
        if (grove_parse_is(p, TOK_LBRACE)) arm->b = grove_parse_parse_block(p);
        else {
            bool saved = p->stop_expr_at_newline;
            p->stop_expr_at_newline = true;
            arm->b = grove_parse_parse_expr(p, 0);
            p->stop_expr_at_newline = saved;
        }
        grove_vec_push(&w->children, arm);
        while (grove_parse_eat(p, TOK_COMMA) || grove_parse_eat(p, TOK_SEMI)) {}
    }
    grove_parse_expect(p, TOK_RBRACE, "when body ends with '}'");
    return w;
}

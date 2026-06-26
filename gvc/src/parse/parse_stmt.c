#include "parse_internal.h"

GroveAst *grove_parse_parse_var(Parser *p, bool is_const_binding) {
    GroveToken *kw = grove_parse_at(p); p->pos++;
    GroveAst *v = grove_parse_new_ast(p, AST_VAR, kw->span);
    v->flag = is_const_binding;
    v->is_const = kw->kind == TOK_KW_CONST;

    if (grove_parse_is(p, TOK_LPAREN)) {
        v->b = grove_parse_parse_tuple_pattern(p);
        if (grove_parse_eat(p, TOK_COLON)) v->type = grove_parse_parse_type(p);
        grove_parse_expect(p, TOK_EQ, "tuple variable declaration requires '='");
        v->a = grove_parse_parse_expr(p, 0);
        grove_parse_consume_statement_end(p, "variable declaration must end with a newline or ';'");
        return v;
    }

    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "binding name expected");
    v->name = name->text;
    bool slice = false;
    if (grove_parse_eat(p, TOK_LBRACKET)) { grove_parse_expect(p, TOK_RBRACKET, "slice variable uses [] before ':'"); slice = true; }
    if (grove_parse_eat(p, TOK_COLON)) {
        v->type = grove_parse_parse_type(p);
        if (slice) {
            GroveType *sl = grove_type(p->c, TYPE_SLICE, name->span);
            sl->elem = v->type;
            v->type = sl;
        }
    } else if (slice) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E106", name->span, "write name[]: Type", "slice binding requires an explicit element type");
    }
    grove_parse_expect(p, TOK_EQ, "variable declaration requires '='");
    v->a = grove_parse_parse_expr(p, 0);
    grove_parse_consume_statement_end(p, "variable declaration must end with a newline or ';'");
    return v;
}

bool grove_parse_bang_is_attached_to(GroveToken *left, GroveToken *bang) {
    return left && bang && bang->kind == TOK_BANG && left->span.end == bang->span.start;
}

GroveAst *grove_parse_parse_if(Parser *p, bool as_expr) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_IF, "if expected");
    bool comptime = grove_parse_bang_is_attached_to(kw, grove_parse_at(p));
    if (comptime) p->pos++;

    GroveAst *n = grove_parse_new_ast(p, comptime ? AST_COMPTIME_IF : AST_IF, kw->span);
    n->flag = as_expr;
    unsigned saved_control_depth = p->control_header_expr_depth;
    p->control_header_expr_depth = p->expression_depth + 1;
    n->a = grove_parse_parse_expr(p, 0);
    p->control_header_expr_depth = saved_control_depth;
    n->b = grove_parse_parse_block(p);

    if (grove_parse_eat(p, TOK_KW_ELSE)) {
        GroveToken *else_kw = grove_parse_prev(p);
        bool comptime_else = grove_parse_bang_is_attached_to(else_kw, grove_parse_at(p));
        if (comptime_else) p->pos++;

        if (grove_parse_is(p, TOK_KW_IF)) {
            if (comptime_else) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E126", else_kw->span,
                          "write `else if! condition { ... }`; `else!` must introduce a block",
                          "`else! if` grove_parse_is not valid compile-time flow syntax");
            }
            GroveAst *nested = grove_parse_parse_if(p, as_expr);
            bool nested_comptime = nested && nested->kind == AST_COMPTIME_IF;
            if (comptime != nested_comptime) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E128", nested ? nested->span : else_kw->span,
                          comptime ? "use `else if!` inside an `if!` chain" : "use either an all-runtime `if` chain or begin it with `if!`",
                          "cannot mix runtime and compile-time branches in one conditional chain");
            }
            GroveAst *else_block = grove_parse_new_ast(p, AST_BLOCK, nested ? nested->span : else_kw->span);
            grove_vec_push(&else_block->children, nested);
            n->c = else_block;
        } else {
            if (comptime && !comptime_else) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E129", else_kw->span,
                          "write `else! { ... }` for the fallback of an `if!` chain",
                          "compile-time conditional chains require `else!`");
            }
            if (!comptime && comptime_else) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E130", else_kw->span,
                          "start the chain with `if!` when its branches are compile-time selected",
                          "`else!` cannot follow a runtime `if`");
            }
            n->c = grove_parse_parse_block(p);
        }
    } else if (as_expr) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E127", kw->span,
                  comptime ? "compile-time if expressions must produce a value on every selected path" : "if expressions must produce a value on every path",
                  comptime ? "if! expression requires else! branch" : "if expression requires else branch");
    }
    return n;
}

GroveAst *grove_parse_parse_for(Parser *p) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_FOR, "for expected");
    GroveToken *name = grove_parse_expect(p, grove_parse_is(p, TOK_UNDERSCORE) ? TOK_UNDERSCORE : TOK_IDENT, "loop binding expected");
    GroveAst *n = grove_parse_new_ast(p, AST_FOR, kw->span);
    n->name = name->text;
    grove_parse_expect(p, TOK_KW_IN, "for loop uses 'in'");
    unsigned saved_control_depth = p->control_header_expr_depth;
    p->control_header_expr_depth = p->expression_depth + 1;
    n->a = grove_parse_parse_expr(p, 0);
    p->control_header_expr_depth = saved_control_depth;
    n->b = grove_parse_parse_block(p);
    return n;
}

static GroveAst *grove_parse_parse_delete(Parser *p) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_DELETE, "delete expected");
    GroveAst *node = grove_parse_new_ast(p, AST_DELETE, kw->span);
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "delete requires a name from the current scope");
    GroveAst *target = grove_parse_new_ast(p, AST_NAME, name->span);
    target->name = name->text;
    node->a = target;
    /* `delete name()` deliberately means delete the callable binding, not
       invoke it. Empty parentheses make deleting a local function explicit. */
    if (grove_parse_eat(p, TOK_LPAREN)) {
        if (!grove_parse_is(p, TOK_RPAREN)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E280", grove_parse_at(p)->span,
                       "delete a declaration by name; callable deletion uses delete name() with no arguments",
                       "delete target cannot have call arguments");
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) p->pos++;
        }
        grove_parse_expect(p, TOK_RPAREN, "delete callable target ends with ')'");
        node->flag = true;
    }
    grove_parse_consume_statement_end(p, "delete statement must end with a newline or ';'");
    return node;
}

static GroveAst *grove_parse_parse_defer(Parser *p) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_DEFER, "defer expected");
    GroveAst *node = grove_parse_new_ast(p, AST_DEFER, kw->span);
    node->a = grove_parse_is(p, TOK_LBRACE) ? grove_parse_parse_block(p) : grove_parse_parse_expr(p, 0);
    grove_parse_consume_braced_statement_end(p, "defer statement must end with a newline or ';'");
    return node;
}

static GroveAst *grove_parse_parse_stmt_bare(Parser *p) {
    /* Replacement-side repetition is parsed as a statement item while a
       declarative macro body is active: `$( emit($value) )*`. It never enters
       runtime parsing; lower_expr expands it before semantic analysis. */
    if (p->in_macro_template && grove_parse_is(p, TOK_DOLLAR) &&
        p->pos + 1 < p->len && p->tokens[p->pos + 1]->kind == TOK_LPAREN) {
        return grove_parse_parse_macro_template_repeat(p);
    }
    if (grove_parse_is(p, TOK_KW_MACRO)) {
        GroveAst *macro = grove_parse_parse_macro(p, (GroveVec){0}, false);
        macro->is_local = true;
        grove_parse_consume_braced_statement_end(p, "macro declaration must end with a newline or ';'");
        return macro;
    }
    bool inline_local = grove_parse_eat(p, TOK_KW_INLINE);
    if (inline_local && !grove_parse_is(p, TOK_KW_FUN)) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E281", grove_parse_prev(p)->span,
                   "write `inline fun name(...)`", "inline only modifies a function declaration");
    }
    if (grove_parse_is(p, TOK_KW_FUN)) {
        GroveAst *fn = grove_parse_parse_function(p, (GroveVec){0}, false, false, false, inline_local, (GroveStr){0});
        fn->is_local = p->function_depth != 0;
        if (fn->a) grove_parse_consume_braced_statement_end(p, "function declaration must end with a newline or ';'");
        return fn;
    }
    if (grove_parse_is(p, TOK_KW_STRUCT)) {
        GroveAst *st = grove_parse_parse_struct(p, false);
        st->is_local = p->function_depth != 0;
        grove_parse_consume_braced_statement_end(p, "struct declaration must end with a newline or ';'");
        return st;
    }
    if (grove_parse_is(p, TOK_KW_DATA)) {
        GroveAst *dt = grove_parse_parse_data(p, false);
        dt->is_local = p->function_depth != 0;
        grove_parse_consume_braced_statement_end(p, "data declaration must end with a newline or ';'");
        return dt;
    }
    if (grove_parse_is(p, TOK_KW_ENUM)) {
        GroveAst *en = grove_parse_parse_enum(p, false);
        en->is_local = p->function_depth != 0;
        grove_parse_consume_braced_statement_end(p, "enum declaration must end with a newline or ';'");
        return en;
    }
    if (grove_parse_is(p, TOK_KW_VAR)) return grove_parse_parse_var(p, false);
    if (grove_parse_is(p, TOK_KW_CONST)) return grove_parse_parse_var(p, true);
    if (grove_parse_is(p, TOK_KW_DELETE)) return grove_parse_parse_delete(p);
    if (grove_parse_is(p, TOK_KW_DEFER)) return grove_parse_parse_defer(p);
    if (grove_parse_is(p, TOK_KW_RETURN)) {
        GroveToken *kw = grove_parse_at(p); p->pos++;
        GroveAst *r = grove_parse_new_ast(p, AST_RETURN, kw->span);
        if (!grove_parse_is(p, TOK_SEMI) && !grove_parse_at_statement_boundary(p)) r->a = grove_parse_parse_expr(p, 0);
        grove_parse_consume_statement_end(p, "return statement must end with a newline or ';'");
        return r;
    }
    if (grove_parse_is(p, TOK_KW_BREAK) || grove_parse_is(p, TOK_KW_CONTINUE)) {
        GroveToken *kw = grove_parse_at(p); p->pos++;
        GroveAst *flow = grove_parse_new_ast(p, kw->kind == TOK_KW_BREAK ? AST_BREAK : AST_CONTINUE, kw->span);
        grove_parse_consume_statement_end(p, "loop control statement must end with a newline or ';'");
        return flow;
    }
    if (grove_parse_is(p, TOK_KW_IF)) {
        GroveAst *n = grove_parse_parse_if(p, false);
        grove_parse_consume_braced_statement_end(p, "if statement must end with a newline or ';'");
        return n;
    }
    if (grove_parse_is(p, TOK_KW_FOR)) {
        GroveAst *n = grove_parse_parse_for(p);
        grove_parse_consume_braced_statement_end(p, "for statement must end with a newline or ';'");
        return n;
    }
    if (grove_parse_is(p, TOK_KW_WHEN)) {
        GroveAst *w = grove_parse_parse_when(p, false);
        grove_parse_consume_braced_statement_end(p, "when statement must end with a newline or ';'");
        return w;
    }
    if (grove_parse_is(p, TOK_KW_MATCH)) {
        GroveAst *m = grove_parse_parse_match(p);
        grove_parse_consume_braced_statement_end(p, "match statement must end with a newline or ';'");
        return m;
    }
    GroveAst *e = grove_parse_parse_expr(p, 0);
    if (grove_parse_eat(p, TOK_EQ) || grove_parse_eat(p, TOK_PLUSEQ) || grove_parse_eat(p, TOK_MINUSEQ) || grove_parse_eat(p, TOK_STAREQ) || grove_parse_eat(p, TOK_SLASHEQ) || grove_parse_eat(p, TOK_PERCENTEQ)) {
        GroveToken *op = grove_parse_prev(p);
        GroveAst *a = grove_parse_new_ast(p, AST_ASSIGN, e->span);
        a->a = e;
        a->name = op->text;
        a->b = grove_parse_parse_expr(p, 0);
        grove_parse_consume_statement_end(p, "assignment must end with a newline or ';'");
        return a;
    }
    GroveAst *s = grove_parse_new_ast(p, AST_EXPR_STMT, e->span);
    s->a = e;
    if (grove_parse_is(p, TOK_RBRACE)) {
        s->flag = true; /* trailing block value */
        return s;
    }
    grove_parse_consume_statement_end(p, "expression statement must end with a newline or ';'");
    return s;
}

/* Statement annotations have lexical ownership. Unlike declaration attributes,
 * they are stored outside `children`, which contains executable statements and
 * participates in macro expansion/lowering. */
static void grove_parse_attach_statement_annotations(GroveAst *node, GroveVec *attrs) {
    if (!node || !attrs || !attrs->len) return;
    node->annotations = *attrs;
    *attrs = (GroveVec){0};
}

GroveAst *grove_parse_parse_stmt(Parser *p) {
    GroveVec attrs = {0};
    while (grove_parse_is(p, TOK_ATTR))
        grove_parse_parse_attrs(p, &attrs);

    /* A naked annotated block is a first-class lexical warning scope:
       @[warn(unused)] { var probe = 1 } */
    if (attrs.len && grove_parse_is(p, TOK_LBRACE)) {
        GroveAst *block = grove_parse_parse_block(p);
        grove_parse_attach_statement_annotations(block, &attrs);
        return block;
    }

    GroveAst *statement = grove_parse_parse_stmt_bare(p);
    grove_parse_attach_statement_annotations(statement, &attrs);
    return statement;
}

GroveAst *grove_parse_parse_block(Parser *p) {
    GroveToken *lb = grove_parse_expect(p, TOK_LBRACE, "block starts with '{'");
    GroveAst *b = grove_parse_new_ast(p, AST_BLOCK, lb->span);
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        GroveAst *statement = grove_parse_parse_stmt(p);
        if (statement && statement->kind == AST_MACRO) statement->macro_scope = b;
        grove_vec_push(&b->children, statement);
    }
    grove_parse_expect(p, TOK_RBRACE, "block ends with '}'");
    return b;
}

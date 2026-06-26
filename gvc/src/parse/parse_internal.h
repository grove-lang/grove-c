#ifndef GROVE_PARSE_INTERNAL_H
#define GROVE_PARSE_INTERNAL_H

#include <grove/analysis/directives.h>
#include <grove/ast/ast.h>
#include <grove/diag/diag.h>
#include <grove/driver/session.h>
#include <grove/lex/token.h>
#include <grove/parse/parser.h>
#include <grove/support/arena.h>
#include <grove/support/str.h>
#include <grove/support/vec.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Parser {
    GroveCompiler *c;
    GroveSource *src;
    GroveToken **tokens;
    size_t pos;
    size_t len;
    bool in_operator_method_params;
    /* Non-zero while parsing a function body.  Declarations parsed there are
       lexical items instead of module exports. */
    unsigned function_depth;
    int pending_type_gt;
    bool in_macro_template;
    /* Used only while parsing newline-separated `when` arm bodies. */
    bool stop_expr_at_newline;
    /* The conditional operator shares ':' with static access and stepped
       ranges. This records the direct Pratt frame that owns `? ... : ...`,
       so nested calls/ranges/static paths retain their ordinary grammar. */
    unsigned expression_depth;
    unsigned stop_ternary_colon_at_depth;
    /* While parsing a control-flow header (`if`/`for`), the brace that begins
       its body must not be greedily interpreted as a postfix struct literal
       after a bare value such as `if enabled { ... }`. Struct literals remain
       available inside explicit parentheses in the header. */
    unsigned control_header_expr_depth;
    /* Parser probes validate ambiguous generic-expression syntax against the
       same type grammar without publishing diagnostics or allocating in the
       active compilation arena. */
    bool probing;
    bool probe_failed;
    GroveToken synthetic_gt;
} Parser;

GroveToken *grove_parse_at(Parser *p);
GroveToken *grove_parse_prev(Parser *p);
bool grove_parse_is(Parser *p, GroveTokenKind k);
bool grove_parse_eat(Parser *p, GroveTokenKind k);
GroveToken *grove_parse_expect(Parser *p, GroveTokenKind k, const char *msg);
bool grove_parse_at_statement_boundary(Parser *p);
size_t grove_parse_consume_explicit_statement_separators(Parser *p);
void grove_parse_skip_empty_statements(Parser *p);
bool grove_parse_consume_statement_end(Parser *p, const char *msg);
bool grove_parse_consume_braced_statement_end(Parser *p, const char *msg);
GroveStr grove_parse_canonical_operator_name(GroveToken *tok);
GroveToken *grove_parse_expect_type_gt(Parser *p, const char *msg);
bool grove_parse_is_operator_method_token(GroveTokenKind k);
GroveToken *grove_parse_expect_ident_or_operator_method(Parser *p, const char *msg);
void grove_parse_append_utf8(char *out, size_t *w, unsigned long cp);
int grove_parse_hex_value(char c);
GroveStr grove_parse_decode_string_token(Parser *p, GroveToken *tok);
bool grove_parse_starts_type(Parser *p);
bool grove_parse_literal_entry_starts_static_access(Parser *p);
bool grove_parse_postfix_brace_starts_match_arm(Parser *p);
GroveAst *grove_parse_new_ast(Parser *p, GroveAstKind k, GroveSpan span);
GroveType *grove_parse_primitive_or_named(Parser *p, GroveToken *name);
GroveType *grove_parse_parse_type(Parser *p);
GroveVec grove_parse_parse_generic_params(Parser *p);
GroveType *grove_parse_parse_explicit_generic_type(Parser *p, GroveToken *name);
GroveAst *grove_parse_parse_tuple_pattern(Parser *p);
GroveAst *grove_parse_parse_param(Parser *p);
GroveVec grove_parse_parse_param_list(Parser *p);
void grove_parse_parse_attrs(Parser *p, GroveVec *out);
void grove_parse_append_attrs_to_decl(GroveAst *decl, GroveVec *attrs);
GroveAst *grove_parse_parse_use(Parser *p);
GroveAst *grove_parse_parse_struct(Parser *p, bool is_pub);
GroveAst *grove_parse_parse_data(Parser *p, bool is_pub);
GroveAst *grove_parse_parse_type_signature(Parser *p, bool is_pub);
GroveAst *grove_parse_parse_trait(Parser *p, bool is_pub);
GroveAst *grove_parse_parse_trait_impl(Parser *p, bool is_pub);
GroveAst *grove_parse_parse_enum(Parser *p, bool is_pub);
void grove_parse_mark_macro_template_tree(GroveAst *n);
GroveAst *grove_parse_parse_macro(Parser *p, GroveVec attrs, bool is_pub);
GroveAst *grove_parse_parse_macro_template_repeat(Parser *p);
GroveAst *grove_parse_parse_function(Parser *p, GroveVec attrs, bool is_pub, bool is_export, bool is_extern, bool is_inline, GroveStr abi);
void grove_parse_parse_extern_block(Parser *p, GroveAst *module, GroveStr abi, GroveVec *block_attrs);
bool grove_parse_looks_like_generic_expr(Parser *p);
bool grove_parse_token_is_primitive_type_name(GroveToken *t);
bool grove_parse_starts_sizeof_type_operand(Parser *p);
GroveAst *grove_parse_parse_lambda_param(Parser *p);
void grove_parse_parse_lambda_param_list_into(Parser *p, GroveAst *u);
GroveAst *grove_parse_parse_lambda_expr_after_captures(Parser *p, GroveAst *u);
GroveAst *grove_parse_parse_lambda_expr(Parser *p);
bool grove_parse_paren_starts_lambda(Parser *p);
bool grove_parse_bracket_starts_lambda(Parser *p);
GroveAst *grove_parse_parse_primary(Parser *p);
int grove_parse_prefix_bp(GroveTokenKind k);
int grove_parse_infix_bp(GroveTokenKind k, int *rbp);
GroveAst *grove_parse_parse_expr(Parser *p, int min_bp);
GroveAst *grove_parse_parse_var(Parser *p, bool is_const_binding);
bool grove_parse_bang_is_attached_to(GroveToken *left, GroveToken *bang);
GroveAst *grove_parse_parse_if(Parser *p, bool as_expr);
GroveAst *grove_parse_parse_for(Parser *p);
GroveAst *grove_parse_parse_match(Parser *p);
GroveAst *grove_parse_parse_when(Parser *p, bool as_expr);
GroveAst *grove_parse_parse_stmt(Parser *p);
GroveAst *grove_parse_parse_block(Parser *p);
GroveAst *grove_parse_module(GroveCompiler *c, GroveSource *src, GroveVec *tokens);

#endif

#include "parse_internal.h"

static GroveStr grove_parse_extern_block_abi(Parser *p, GroveVec *attrs,
                                            GroveVec *block_attrs) {
    GroveStr abi = {0};
    for (size_t i = 0; attrs && i < attrs->len; ++i) {
        GroveAst *attr = attrs->items[i];
        if (attr && attr->kind == AST_ATTR && attr->is_compiler_attr &&
            grove_str_eq_c(attr->name, "abi") && attr->extra.data && !abi.data) {
            abi = attr->extra;
            continue;
        }
        /* Diagnostic policy is the only non-ABI block directive. It is
           inherited by each declaration parsed in this extern block. */
        if (attr && attr->kind == AST_ATTR && attr->is_compiler_attr &&
            grove_str_eq_c(attr->name, "warn")) {
            if (block_attrs) grove_vec_push(block_attrs, attr);
            continue;
        }
        if (attr) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E271", attr->span,
                       "extern blocks accept @[abi(\"C\")] and diagnostic policy directives",
                       "extern block cannot carry annotation '%s%.*s'",
                       attr->is_compiler_attr ? "@[" : "@",
                       (int)attr->name.len, attr->name.data);
        }
    }
    if (!abi.data || !grove_str_eq_c(abi, "C")) {
        GroveToken *at = grove_parse_at(p);
        grove_diag(p->c, GROVE_DIAG_ERROR, "E271", at->span,
                   "write @[abi(\"C\")] extern { ... }",
                   "extern declaration blocks currently require @[abi(\"C\")]" );
    }
    *attrs = (GroveVec){0};
    return abi;
}

GroveAst *grove_parse_module(GroveCompiler *c, GroveSource *src, GroveVec *tokens) {
    Parser p = { .c = c, .src = src, .tokens = (GroveToken **)tokens->items, .pos = 0, .len = tokens->len };
    GroveAst *m = grove_ast(c, AST_MODULE, tokens->len ? ((GroveToken *)tokens->items[0])->span : (GroveSpan){0});
    m->name.data = src->path;
    m->name.len = strlen(src->path);
    GroveVec attrs = {0};
    while (!grove_parse_is(&p, TOK_EOF)) {
        grove_parse_skip_empty_statements(&p);
        if (grove_parse_is(&p, TOK_EOF)) break;
        if (grove_parse_is(&p, TOK_ATTR)) { grove_parse_parse_attrs(&p, &attrs); continue; }
        if (grove_parse_is(&p, TOK_KW_USE)) { grove_vec_push(&m->children, grove_parse_parse_use(&p)); continue; }
        bool is_pub = false, is_export = false, is_extern = false, is_inline = false;
        GroveStr abi = {0};
        bool reading_mods = true;
        while (reading_mods) {
            if (grove_parse_eat(&p, TOK_KW_PUB)) { is_pub = true; continue; }
            if (grove_parse_eat(&p, TOK_KW_EXPORT)) {
                is_export = true;
                if (grove_parse_is(&p, TOK_STRING)) {
                    GroveToken *abi_string = grove_parse_expect(&p, TOK_STRING, "ABI string");
                    grove_diag(c, GROVE_DIAG_ERROR, "E271", abi_string->span,
                               "ABI selection is written as an @[abi(...)] directive on the declaration",
                               "unexpected string literal after export");
                }
                continue;
            }
            if (grove_parse_eat(&p, TOK_KW_EXTERN)) {
                is_extern = true;
                if (grove_parse_is(&p, TOK_STRING)) {
                    GroveToken *abi_string = grove_parse_expect(&p, TOK_STRING, "ABI string");
                    grove_diag(c, GROVE_DIAG_ERROR, "E271", abi_string->span,
                               "ABI selection is written as an @[abi(...)] directive on the declaration",
                               "unexpected string literal after extern");
                }
                continue;
            }
            if (grove_parse_eat(&p, TOK_KW_INLINE)) { is_inline = true; continue; }
            reading_mods = false;
        }
        if (is_extern && grove_parse_is(&p, TOK_LBRACE)) {
            if (is_pub || is_export) {
                grove_diag(c, GROVE_DIAG_ERROR, "E271", grove_parse_at(&p)->span,
                          "place pub/export on declarations inside the extern block",
                          "extern block cannot carry pub or export modifiers");
            }
            GroveVec block_attrs = {0};
            abi = grove_parse_extern_block_abi(&p, &attrs, &block_attrs);
            grove_parse_parse_extern_block(&p, m, abi, &block_attrs);
            continue;
        }
        if (grove_parse_is(&p, TOK_KW_DATA)) {
            if (is_export || is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E118", grove_parse_at(&p)->span, "export/extern apply to functions and constants", "invalid modifier on data");
            GroveAst *n = grove_parse_parse_data(&p, is_pub); grove_parse_append_attrs_to_decl(n, &attrs); grove_vec_push(&m->children, n); grove_parse_consume_braced_statement_end(&p, "data declaration must end with a newline or ';'"); continue;
        }
        if (grove_parse_is(&p, TOK_KW_TYPE)) {
            if (is_export || is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E118", grove_parse_at(&p)->span, "export/extern apply to functions and constants", "invalid modifier on type signature");
            GroveAst *n = grove_parse_parse_type_signature(&p, is_pub); grove_parse_append_attrs_to_decl(n, &attrs); grove_vec_push(&m->children, n); continue;
        }
        if (grove_parse_is(&p, TOK_KW_TRAIT)) {
            if (is_export || is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E118", grove_parse_at(&p)->span, "export/extern apply to functions and constants", "invalid modifier on trait");
            GroveAst *trait = grove_parse_parse_trait(&p, is_pub); grove_parse_append_attrs_to_decl(trait, &attrs); grove_vec_push(&m->children, trait); grove_parse_consume_braced_statement_end(&p, "trait declaration must end with a newline or ';'"); continue;
        }
        if (grove_parse_is(&p, TOK_KW_IMPL)) {
            if (is_export || is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E118", grove_parse_at(&p)->span, "export/extern apply to functions and constants", "invalid modifier on trait implementation");
            GroveAst *impl = grove_parse_parse_trait_impl(&p, is_pub); grove_parse_append_attrs_to_decl(impl, &attrs); grove_vec_push(&m->children, impl); grove_parse_consume_braced_statement_end(&p, "trait implementation must end with a newline or ';'");
            /* Bodies remain ordinary functions for lowering/code generation,
               but their AST owner keeps them out of inherent-method lookup. */
            for (size_t mi = 0; mi < impl->children.len; ++mi) { GroveAst *method = impl->children.items[mi]; if (method && method->kind == AST_FUNCTION) grove_vec_push(&m->children, method); }
            continue;
        }
        if (grove_parse_is(&p, TOK_KW_STRUCT)) {
            if (is_export || is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E118", grove_parse_at(&p)->span, "export/extern apply to functions and constants", "invalid modifier on struct");
            GroveAst *n = grove_parse_parse_struct(&p, is_pub); grove_parse_append_attrs_to_decl(n, &attrs); grove_vec_push(&m->children, n); for (size_t mi = 0; mi < n->children.len; ++mi) { GroveAst *member = n->children.items[mi]; if (member && member->kind == AST_FUNCTION) grove_vec_push(&m->children, member); } grove_parse_consume_braced_statement_end(&p, "struct declaration must end with a newline or ';'"); continue;
        }
        if (grove_parse_is(&p, TOK_KW_ENUM)) {
            if (is_export || is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E118", grove_parse_at(&p)->span, "export/extern apply to functions and constants", "invalid modifier on enum");
            GroveAst *n = grove_parse_parse_enum(&p, is_pub); grove_parse_append_attrs_to_decl(n, &attrs); grove_vec_push(&m->children, n); for (size_t mi = 0; mi < n->children.len; ++mi) { GroveAst *member = n->children.items[mi]; if (member && member->kind == AST_FUNCTION) grove_vec_push(&m->children, member); } grove_parse_consume_braced_statement_end(&p, "enum declaration must end with a newline or ';'"); continue;
        }
        if (grove_parse_is(&p, TOK_KW_MACRO)) {
            if (is_export || is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E264", grove_parse_at(&p)->span,
                "macros are source declarations and cannot be exported as runtime symbols", "invalid modifier on macro");
            GroveAst *macro = grove_parse_parse_macro(&p, attrs, is_pub);
            macro->macro_scope = m;
            grove_vec_push(&m->children, macro);
            grove_parse_consume_braced_statement_end(&p, "macro declaration must end with a newline or ';'");
            attrs = (GroveVec){0};
            continue;
        }
        if (grove_parse_is(&p, TOK_KW_FUN)) {
            GroveAst *fn = grove_parse_parse_function(&p, attrs, is_pub, is_export, is_extern, is_inline, abi);
            grove_vec_push(&m->children, fn);
            if (fn->a) grove_parse_consume_braced_statement_end(&p, "function declaration must end with a newline or ';'");
            attrs = (GroveVec){0};
            continue;
        }
        if (grove_parse_is(&p, TOK_KW_CONST)) {
            if (is_extern) grove_diag(c, GROVE_DIAG_ERROR, "E119", grove_parse_at(&p)->span, "extern constants should be declared through extern functions or future extern const syntax", "extern const grove_parse_is not supported yet");
            GroveAst *cv = grove_parse_parse_var(&p, true); cv->is_pub = is_pub; cv->is_export = is_export; cv->abi = abi; cv->is_const = true; grove_parse_append_attrs_to_decl(cv, &attrs); grove_vec_push(&m->children, cv); continue;
        }
        if (is_inline) {
            grove_diag(c, GROVE_DIAG_ERROR, "E281", grove_parse_at(&p)->span,
                       "write `inline fun name(...)`", "inline only modifies a function declaration");
        }
        if (is_pub || is_export || is_extern || is_inline) { grove_diag(c, GROVE_DIAG_ERROR, "E113", grove_parse_at(&p)->span, "modifiers can only appear before const, fun, macro, trait, struct, or enum", "invalid item modifier"); p.pos++; continue; }
        grove_diag(c, GROVE_DIAG_ERROR, "E104", grove_parse_at(&p)->span, "top-level item expected", "unexpected %s grove_parse_at top level", grove_token_name(grove_parse_at(&p)->kind));
        p.pos++;
    }
    if (attrs.len) {
        GroveAst *a = attrs.items[0];
        grove_diag(c, GROVE_DIAG_ERROR, "E105", a->span, "place the attribute immediately before a declaration", "attribute has no declaration");
    }
    return m;
}

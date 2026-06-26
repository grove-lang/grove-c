#include "parse_internal.h"

static bool grove_parse_attr_value(Parser *p, GroveStr *out) {
    GroveToken *arg = grove_parse_at(p);
    if (arg->kind == TOK_STRING) {
        *out = grove_parse_decode_string_token(p, arg);
        p->pos++;
        return true;
    }
    if (arg->kind == TOK_IDENT || arg->kind == TOK_INT) {
        *out = arg->text;
        p->pos++;
        return true;
    }
    grove_diag(p->c, GROVE_DIAG_ERROR, "E106", arg->span,
               "attribute values must be strings, identifiers, or integers",
               "unsupported attribute value for @%.*s", 0, "");
    if (!grove_parse_is(p, TOK_EOF)) p->pos++;
    return false;
}

/* Attribute grammar has two forms:

       @metadata("message")
       @[directive("value")]
       @[abi("C"), warn(unused)]

   The bracketed form is a compiler-directive group. Each item uses the same
   directive grammar, and commas inside an item's argument list remain owned
   by that item. This makes annotation grouping a parser-level construct rather
   than a list of hand-written special cases for individual directives. */
static GroveAst *grove_parse_parse_attr_item(Parser *p, GroveToken *at_tok,
                                             bool compiler_attr) {
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "attribute name expected");
    GroveAst *attr = grove_parse_new_ast(p, AST_ATTR, at_tok->span);
    attr->name = name->text;
    attr->is_compiler_attr = compiler_attr;
    const GroveCompilerDirective *directive = compiler_attr
        ? grove_analysis_find_compiler_directive(name->text.data, name->text.len) : NULL;
    bool allow_multiple_positional = directive && directive->allow_multiple_positional;

    if (grove_parse_eat(p, TOK_LPAREN)) {
        bool first = true;
        while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
            if (!first) {
                if (!grove_parse_eat(p, TOK_COMMA)) {
                    GroveToken *bad = grove_parse_at(p);
                    grove_diag(p->c, GROVE_DIAG_ERROR, "E106", bad->span,
                               "separate attribute arguments with commas",
                               "expected ',' in @%.*s argument list", (int)name->text.len, name->text.data);
                    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) p->pos++;
                    break;
                }
                if (grove_parse_is(p, TOK_RPAREN)) break;
            }
            first = false;

            bool named = false;
            GroveToken *key = grove_parse_at(p);
            if (key->kind == TOK_IDENT && p->pos + 1 < p->len && p->tokens[p->pos + 1]->kind == TOK_EQ) {
                named = true;
                p->pos += 2;
                GroveStr value = {0};
                grove_parse_attr_value(p, &value);
                GroveAst *arg = grove_parse_new_ast(p, AST_NAME, key->span);
                arg->name = key->text;
                arg->extra = value;
                grove_vec_push(&attr->children, arg);
            }
            if (!named) {
                GroveStr value = {0};
                grove_parse_attr_value(p, &value);
                if (!attr->extra.data) {
                    attr->extra = value;
                } else if (allow_multiple_positional) {
                    GroveAst *arg = grove_parse_new_ast(p, AST_NAME, key->span);
                    arg->extra = value;
                    grove_vec_push(&attr->children, arg);
                } else {
                    grove_diag(p->c, GROVE_DIAG_ERROR, "E106", key->span,
                               "this compiler directive accepts one positional argument; name additional arguments",
                               "multiple positional arguments for @%.*s", (int)name->text.len, name->text.data);
                }
            }
        }
        grove_parse_expect(p, TOK_RPAREN, "attribute argument list ends with ')'");
    }
    return attr;
}

void grove_parse_parse_attrs(Parser *p, GroveVec *out) {
    if (!p || !out) return;
    GroveToken *at_tok = grove_parse_expect(p, TOK_ATTR, "attribute starts with @");
    size_t initial_len = out->len;

    if (!grove_parse_eat(p, TOK_LBRACKET)) {
        grove_vec_push(out, grove_parse_parse_attr_item(p, at_tok, false));
        return;
    }

    bool need_item = true;
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACKET)) {
        if (!need_item) {
            GroveToken *bad = grove_parse_at(p);
            grove_diag(p->c, GROVE_DIAG_ERROR, "E106", bad->span,
                       "separate compiler directives with commas",
                       "expected ',' or ']' in compiler attribute group");
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_COMMA) && !grove_parse_is(p, TOK_RBRACKET)) p->pos++;
            if (!grove_parse_eat(p, TOK_COMMA)) break;
        }

        if (grove_parse_is(p, TOK_COMMA)) {
            GroveToken *bad = grove_parse_at(p);
            grove_diag(p->c, GROVE_DIAG_ERROR, "E106", bad->span,
                       "write a compiler directive after ','",
                       "compiler attribute group has an empty entry");
            p->pos++;
            need_item = true;
            continue;
        }

        grove_vec_push(out, grove_parse_parse_attr_item(p, at_tok, true));
        need_item = false;
        if (grove_parse_eat(p, TOK_COMMA)) {
            need_item = true;
            if (grove_parse_is(p, TOK_RBRACKET)) {
                GroveToken *bad = grove_parse_at(p);
                grove_diag(p->c, GROVE_DIAG_ERROR, "E106", bad->span,
                           "do not end a compiler attribute group with ','",
                           "compiler attribute group has a trailing comma");
            }
        }
    }

    if (out->len == initial_len) {
        GroveToken *bad = grove_parse_at(p);
        grove_diag(p->c, GROVE_DIAG_ERROR, "E106", bad->span,
                   "place at least one directive inside `@[...]`",
                   "compiler attribute group cannot be empty");
    }
    grove_parse_expect(p, TOK_RBRACKET, "compiler attribute group ends with ']'");
}

void grove_parse_append_attrs_to_decl(GroveAst *decl, GroveVec *attrs) {
    if (!decl || !attrs) return;
    for (size_t i = 0; i < attrs->len; ++i) grove_vec_push(&decl->children, attrs->items[i]);
    *attrs = (GroveVec){0};
}

GroveAst *grove_parse_parse_use(Parser *p) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_USE, "use statement expected");
    GroveAst *u = grove_parse_new_ast(p, AST_USE, kw->span);
    char buf[512];
    size_t n = 0;

    GroveToken *first = grove_parse_expect(p, TOK_IDENT, "use path must start with an identifier");
    n += snprintf(buf + n, sizeof(buf) - n, "%.*s", (int)first->text.len, first->text.data);

    /* Module paths use ':' exclusively. A final '.' starts an import selector:

           use std:fs.File
           use std:fs.*
           use std:fs.{File, read_to_string}

       Keeping path and selector separators distinct makes nested modules
       unambiguous and prevents a selected item from being interpreted as one
       more module component. The selected declarations are retained as
       AST_USE children so import resolution remains declaration-kind neutral. */
    while (grove_parse_eat(p, TOK_COLON)) {
        if (grove_parse_is(p, TOK_STAR) || grove_parse_is(p, TOK_LBRACE)) {
            GroveToken *bad = grove_parse_at(p);
            grove_diag(p->c, GROVE_DIAG_ERROR, "E306", bad->span,
                       "select imports with '.', for example `use std:fs.*`",
                       "':' continues a module path; it cannot start an import selector");
            u->is_invalid = true;
            break;
        }
        GroveToken *part = grove_parse_expect(p, TOK_IDENT, "use path component expected after ':'");
        n += snprintf(buf + n, sizeof(buf) - n, ":%.*s", (int)part->text.len, part->text.data);
    }

    if (grove_parse_eat(p, TOK_DOT)) {
        if (grove_parse_eat(p, TOK_STAR)) {
            u->macro = true;
        } else if (grove_parse_eat(p, TOK_LBRACE)) {
            bool need_item = true;
            if (grove_parse_is(p, TOK_RBRACE)) {
                GroveToken *bad = grove_parse_at(p);
                grove_diag(p->c, GROVE_DIAG_ERROR, "E306", bad->span,
                           "select at least one public symbol, for example `use core:string.{String, str}`",
                           "selective import list cannot be empty");
                u->is_invalid = true;
            }
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
                GroveToken *symbol = grove_parse_expect(p, TOK_IDENT,
                    "imported symbol name expected inside '{...}'");
                GroveAst *sn = grove_parse_new_ast(p, AST_NAME, symbol->span);
                sn->name = symbol->text;
                grove_vec_push(&u->children, sn);
                need_item = false;
                if (grove_parse_eat(p, TOK_COMMA)) {
                    need_item = true;
                    continue;
                }
                if (!grove_parse_is(p, TOK_RBRACE)) {
                    GroveToken *bad = grove_parse_at(p);
                    grove_diag(p->c, GROVE_DIAG_ERROR, "E306", bad->span,
                               "separate selected imports with commas",
                               "expected ',' or '}' in selective import");
                    u->is_invalid = true;
                    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) p->pos++;
                }
            }
            if (need_item && !grove_parse_is(p, TOK_RBRACE)) u->is_invalid = true;
            grove_parse_expect(p, TOK_RBRACE, "selective import list ends with '}'");
            u->flag = true;
        } else {
            GroveToken *symbol = grove_parse_expect(p, TOK_IDENT, "imported symbol name expected after '.'");
            GroveAst *sn = grove_parse_new_ast(p, AST_NAME, symbol->span);
            sn->name = symbol->text;
            grove_vec_push(&u->children, sn);
            u->flag = true;
        }
    }

    if (grove_parse_eat(p, TOK_KW_AS)) {
        if (u->flag || u->macro) {
            GroveToken *bad = grove_parse_at(p);
            grove_diag(p->c, GROVE_DIAG_ERROR, "E306", bad->span,
                       "alias a module import instead of a selected symbol list",
                       "`as` is only valid for a module import such as `use std:task as tsk`");
            u->is_invalid = true;
        }
        GroveToken *alias = grove_parse_expect(p, TOK_IDENT, "namespace alias expected after `as`");
        u->alias = alias->text;
    }

    u->name.data = grove_arena_strndup(&p->c->arena, buf, n);
    u->name.len = n;
    grove_parse_consume_statement_end(p, "use statement must end with a newline or ';'");
    return u;
}

static bool grove_parse_is_operator_method_name(GroveStr name) {
    static const char *const names[] = {
        "+", "-", "*", "/", "%", "==", "!=", "<", "<=", ">", ">=",
        "&", "|", "^", "<<", ">>", NULL
    };
    for (size_t i = 0; names[i]; ++i) if (grove_str_eq_c(name, names[i])) return true;
    return false;
}

static void grove_parse_bind_member_function(Parser *p, GroveAst *owner, GroveAst *fn) {
    if (!owner || !fn) return;
    if (fn->extra.data) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E126", fn->span,
                   "declare the method directly as `fun name(...)` inside its type body",
                   "member method '%.*s' must not repeat a receiver type", (int)fn->name.len, fn->name.data);
        fn->is_invalid = true;
    }

    bool saw_value = false;
    bool has_self = false;
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *item = fn->children.items[i];
        if (!item || item->kind != AST_PARAM || item->is_const || item->macro || item->is_capture) continue;
        if (grove_str_eq_c(item->name, "self")) {
            if (saw_value) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E126", item->span,
                           "place self or &self as the first parameter of an instance method",
                           "receiver parameter must be first");
                fn->is_invalid = true;
            }
            has_self = true;
        }
        saw_value = true;
    }

    fn->extra = owner->name;
    /* The declaration stays flattened in the module registry so lowering and
       LLVM can discover it, but it is not a module item.  Keep its concrete
       owner on both ownership links: `receiver_decl` is the receiver type
       metadata and `c` is the generic AST owner relation already used by
       trait implementation methods.  Resolver code can now reject member
       declarations from value/module namespaces without relying on spelling
       or a generated symbol name. */
    fn->c = owner;
    fn->receiver_decl = owner;
    fn->flag = has_self;
    if (grove_parse_is_operator_method_name(fn->name) && !has_self) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E126", fn->span,
                   "operator methods are instance methods and require self or &self",
                   "operator member '%.*s' has no receiver", (int)fn->name.len, fn->name.data);
        fn->is_invalid = true;
    }

    /* A member inherits the generic parameters of its owner before any method
       generics.  The semantic/generic pipeline therefore sees exactly the
       same ordered receiver+method parameter list as it did for the former
       `fun Vec<T>.map<U>` spelling, without preserving that syntax. */
    GroveVec ordered = {0};
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *item = fn->children.items[i];
        if (item && item->kind == AST_ATTR) grove_vec_push(&ordered, item);
    }
    for (size_t i = 0; i < owner->children.len; ++i) {
        GroveAst *item = owner->children.items[i];
        if (item && item->kind == AST_PARAM && item->is_const &&
            (item->is_const_generic || item->is_type_pack || !item->macro))
            grove_vec_push(&ordered, item);
    }
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *item = fn->children.items[i];
        if (item && item->kind == AST_PARAM && item->is_const) grove_vec_push(&ordered, item);
    }
    for (size_t i = 0; i < fn->children.len; ++i) {
        GroveAst *item = fn->children.items[i];
        if (!item || item->kind == AST_ATTR || (item->kind == AST_PARAM && item->is_const)) continue;
        grove_vec_push(&ordered, item);
    }
    fn->children = ordered;
}

static GroveAst *grove_parse_parse_member_function(Parser *p, GroveAst *owner, GroveVec attrs, bool is_pub, bool is_inline) {
    GroveAst *fn = grove_parse_parse_function(p, attrs, is_pub, false, false, is_inline, (GroveStr){0});
    grove_parse_bind_member_function(p, owner, fn);
    return fn;
}

static GroveAst *grove_parse_parse_member_macro(Parser *p, GroveAst *owner, GroveVec attrs, bool is_pub) {
    GroveAst *macro = grove_parse_parse_macro(p, attrs, is_pub);
    /* Struct macros are associated compile-time members. They deliberately
       share neither the runtime method namespace nor the module namespace:
       the only invocation form is Type:macro(...). */
    macro->c = owner;
    macro->receiver_decl = owner;
    macro->macro_scope = owner;
    if (macro->flag) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E264", macro->span,
                   "compiler macro intrinsics are reserved for core module declarations",
                   "associated macro '%.*s' cannot be a macro intrinsic",
                   (int)macro->name.len, macro->name.data);
        macro->is_invalid = true;
    }
    return macro;
}

GroveAst *grove_parse_parse_struct(Parser *p, bool is_pub) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_STRUCT, "struct expected");
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "struct name expected");
    GroveAst *st = grove_parse_new_ast(p, AST_STRUCT, kw->span);
    st->name = name->text;
    st->is_pub = is_pub;
    GroveVec generics = grove_parse_parse_generic_params(p);
    for (size_t i = 0; i < generics.len; ++i) grove_vec_push(&st->children, generics.items[i]);
    grove_parse_expect(p, TOK_LBRACE, "struct body starts with '{'");
    GroveVec attrs = {0};
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        if (grove_parse_is(p, TOK_ATTR)) { grove_parse_parse_attrs(p, &attrs); continue; }
        bool member_pub = grove_parse_eat(p, TOK_KW_PUB);
        bool member_inline = grove_parse_eat(p, TOK_KW_INLINE);
        if (member_inline && !grove_parse_is(p, TOK_KW_FUN)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E281", grove_parse_prev(p)->span,
                       "write `inline fun name(...)`", "inline only modifies a struct method");
        }
        if (grove_parse_is(p, TOK_KW_FUN)) {
            GroveAst *fn = grove_parse_parse_member_function(p, st, attrs, member_pub, member_inline);
            attrs = (GroveVec){0};
            grove_vec_push(&st->children, fn);
            if (fn->a) grove_parse_consume_braced_statement_end(p, "struct method must end with a newline or ';'");
            continue;
        }
        if (grove_parse_is(p, TOK_KW_MACRO)) {
            GroveAst *macro = grove_parse_parse_member_macro(p, st, attrs, member_pub);
            attrs = (GroveVec){0};
            grove_vec_push(&st->children, macro);
            grove_parse_consume_braced_statement_end(p, "struct macro must end with a newline or ';'");
            continue;
        }
        if (attrs.len) {
            GroveAst *attr = attrs.items[0];
            grove_diag(p->c, GROVE_DIAG_ERROR, "E105", attr->span,
                       "place attributes immediately before a method", "attribute cannot decorate a struct field");
            attrs = (GroveVec){0};
        }
        GroveToken *field = grove_parse_expect(p, TOK_IDENT, "field name expected");
        GroveAst *f = grove_parse_new_ast(p, AST_FIELD, field->span);
        f->is_pub = member_pub;
        f->name = field->text;
        grove_parse_expect(p, TOK_COLON, "field declaration uses ':'");
        f->type = grove_parse_parse_type(p);
        grove_vec_push(&st->children, f);
        if (!grove_parse_eat(p, TOK_COMMA)) (void)grove_parse_consume_explicit_statement_separators(p);
    }
    if (attrs.len) grove_diag(p->c, GROVE_DIAG_ERROR, "E105", ((GroveAst *)attrs.items[0])->span,
                              "place the attribute immediately before a declaration", "attribute has no declaration");
    grove_parse_expect(p, TOK_RBRACE, "struct body ends with '}'");
    return st;
}

GroveAst *grove_parse_parse_data(Parser *p, bool is_pub) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_DATA, "data expected");
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "data name expected");
    GroveAst *dt = grove_parse_new_ast(p, AST_DATA, kw->span);
    dt->name = name->text;
    dt->is_pub = is_pub;
    GroveVec generics = grove_parse_parse_generic_params(p);
    for (size_t i = 0; i < generics.len; ++i) grove_vec_push(&dt->children, generics.items[i]);
    grove_parse_expect(p, TOK_LBRACE, "data body starts with '{'");
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        if (grove_parse_is(p, TOK_KW_FUN) || grove_parse_is(p, TOK_KW_CONST) || grove_parse_is(p, TOK_KW_VAR)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E120", grove_parse_at(p)->span, "data contains fields only; add behavior to a struct/enum declaration or use `impl Trait for Type`", "data cannot contain behavior or static fields");
            p->pos++;
            continue;
        }
        grove_parse_eat(p, TOK_KW_PUB); /* accepted but redundant: data fields are always public */
        GroveToken *field = grove_parse_expect(p, TOK_IDENT, "data field name expected");
        GroveAst *f = grove_parse_new_ast(p, AST_FIELD, field->span);
        f->is_pub = true;
        f->name = field->text;
        grove_parse_expect(p, TOK_COLON, "data field declaration uses ':'");
        f->type = grove_parse_parse_type(p);
        grove_vec_push(&dt->children, f);
        if (!grove_parse_eat(p, TOK_COMMA)) (void)grove_parse_consume_explicit_statement_separators(p);
    }
    grove_parse_expect(p, TOK_RBRACE, "data body ends with '}'");
    return dt;
}

GroveAst *grove_parse_parse_type_signature(Parser *p, bool is_pub) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_TYPE, "type expected");
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "type signature name expected");
    GroveAst *ts = grove_parse_new_ast(p, AST_TYPE_SIGNATURE, kw->span);
    ts->name = name->text;
    ts->is_pub = is_pub;
    GroveVec generics = grove_parse_parse_generic_params(p);
    for (size_t i = 0; i < generics.len; ++i) grove_vec_push(&ts->children, generics.items[i]);
    grove_parse_expect(p, TOK_EQ, "type signature uses '='");
    bool saw_type_alt = false;
    bool type_alt_continues = false;
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_SEMI)) {
        /* A declaration may begin its alternatives on the next line.  A
           newline ends it only after a complete alternative; a preceding `|`
           explicitly carries the type expression onto the following line. */
        if (saw_type_alt && !type_alt_continues && grove_parse_at_statement_boundary(p) && !grove_parse_is(p, TOK_PIPE)) break;
        GroveAst *alt = grove_parse_new_ast(p, AST_PARAM, grove_parse_at(p)->span);
        alt->type = grove_parse_parse_type(p);
        grove_vec_push(&ts->children, alt);
        saw_type_alt = true;
        type_alt_continues = grove_parse_eat(p, TOK_PIPE);
        if (!type_alt_continues) {
            if (grove_parse_at_statement_boundary(p)) break;
            if (grove_parse_is(p, TOK_IDENT) || grove_parse_is(p, TOK_LPAREN) || grove_parse_is(p, TOK_STAR) || grove_parse_is(p, TOK_LBRACKET)) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E121", grove_parse_at(p)->span, "separate type alternatives with '|'", "expected '|' between type alternatives");
            }
            break;
        }
    }
    grove_parse_consume_statement_end(p, "type signature must end with a newline or ';'");
    return ts;
}

static GroveAst *grove_parse_clone_impl_generic_param(Parser *p, GroveAst *source) {
    if (!source) return NULL;
    GroveAst *copy = grove_parse_new_ast(p, AST_PARAM, source->span);
    copy->name = source->name;
    copy->is_const = true;
    copy->is_type_pack = source->is_type_pack;
    copy->is_const_generic = source->is_const_generic;
    copy->type = source->type;
    for (size_t i = 0; i < source->children.len; ++i) {
        GroveAst *bound = source->children.items[i];
        GroveAst *bound_copy = grove_parse_new_ast(p, AST_PARAM, bound ? bound->span : source->span);
        if (bound) bound_copy->type = bound->type;
        grove_vec_push(&copy->children, bound_copy);
    }
    return copy;
}

GroveAst *grove_parse_parse_trait(Parser *p, bool is_pub) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_TRAIT, "trait expected");
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "trait name expected");
    GroveAst *trait = grove_parse_new_ast(p, AST_TRAIT, kw->span);
    trait->name = name->text;
    trait->is_pub = is_pub;
    GroveVec trait_generics = grove_parse_parse_generic_params(p);
    for (size_t i = 0; i < trait_generics.len; ++i) grove_vec_push(&trait->children, trait_generics.items[i]);
    grove_parse_expect(p, TOK_LBRACE, "trait body starts with '{'");
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        if (grove_parse_is(p, TOK_KW_PUB)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E276", grove_parse_at(p)->span,
                       "trait methods inherit the visibility of their trait", "trait methods cannot declare pub individually");
            p->pos++;
        }
        if (grove_parse_eat(p, TOK_KW_INLINE)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E281", grove_parse_prev(p)->span,
                       "put `inline` on a concrete implementation, not a trait signature", "trait method signatures cannot be inline");
        }
        if (grove_parse_is(p, TOK_KW_TYPE)) {
            GroveToken *type_kw = grove_parse_expect(p, TOK_KW_TYPE, "associated type expected");
            GroveToken *assoc_name = grove_parse_expect(p, TOK_IDENT, "associated type name expected");
            GroveAst *assoc = grove_parse_new_ast(p, AST_TYPE_SIGNATURE, type_kw->span);
            assoc->name = assoc_name->text;
            assoc->is_associated_type = true;
            if (grove_parse_eat(p, TOK_EQ)) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E276", type_kw->span,
                           "declare the associated type in a trait and assign it in an implementation",
                           "trait associated type '%.*s' must not have a default value", (int)assoc->name.len, assoc->name.data);
                (void)grove_parse_parse_type(p);
            }
            grove_parse_consume_statement_end(p, "trait associated type must end with a newline or ';'");
            grove_vec_push(&trait->children, assoc);
            continue;
        }
        if (!grove_parse_is(p, TOK_KW_FUN)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E276", grove_parse_at(p)->span,
                       "write a method signature beginning with fun or an associated `type Name`", "trait contains method signatures and associated types only");
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE) && !grove_parse_at_statement_boundary(p)) p->pos++;
            grove_parse_consume_statement_end(p, "trait member must end with a newline or ';'");
            continue;
        }
        GroveVec attrs = {0};
        GroveAst *method = grove_parse_parse_function(p, attrs, false, false, false, false, (GroveStr){0});
        method->kind = AST_TRAIT_METHOD;
        method->c = trait;
        if (method->a) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E276", method->span,
                       "implement the method with `impl Trait for Type`", "trait methods cannot have bodies");
            method->a = NULL;
        }
        grove_vec_push(&trait->children, method);
        grove_parse_consume_statement_end(p, "trait method must end with a newline or ';'");
    }
    grove_parse_expect(p, TOK_RBRACE, "trait body ends with '}'");
    return trait;
}

GroveAst *grove_parse_parse_trait_impl(Parser *p, bool is_pub) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_IMPL, "impl expected");
    GroveVec impl_generics = grove_parse_parse_generic_params(p);
    GroveToken *trait_name = grove_parse_expect(p, TOK_IDENT, "trait name expected after impl");

    GroveAst *impl = grove_parse_new_ast(p, AST_TRAIT_IMPL, kw->span);
    /* Keep the declared generic count on the implementation so matching can
       distinguish implementation parameters from the receiver target. */
    impl->int_value = (uint64_t)impl_generics.len;
    impl->name = trait_name->text;
    impl->is_pub = is_pub;
    impl->trait_type = grove_type(p->c, TYPE_NAMED, trait_name->span);
    impl->trait_type->name = trait_name->text;
    if (grove_parse_eat(p, TOK_LT)) {
        impl->trait_type->kind = TYPE_GENERIC;
        while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_GT)) {
            grove_vec_push(&impl->trait_type->args, grove_parse_parse_type(p));
            if (!grove_parse_eat(p, TOK_COMMA)) break;
        }
        grove_parse_expect_type_gt(p, "trait implementation generic arguments end with '>'");
    }
    for (size_t i = 0; i < impl_generics.len; ++i) grove_vec_push(&impl->children, impl_generics.items[i]);

    /* Recover one malformed implementation declaration rather than parsing
       its body as a target type and producing unrelated follow-up errors. */
    if (!grove_parse_eat(p, TOK_KW_FOR)) {
        GroveToken *got = grove_parse_at(p);
        grove_diag(p->c, GROVE_DIAG_ERROR, "E101", got->span,
                   "expected `for` between the trait and implementation target", "expected for, got %.*s",
                   (int)got->text.len, got->text.data);
        impl->is_invalid = true;
        if (grove_parse_eat(p, TOK_LBRACE)) {
            int depth = 1;
            while (!grove_parse_is(p, TOK_EOF) && depth > 0) {
                if (grove_parse_eat(p, TOK_LBRACE)) { depth++; continue; }
                if (grove_parse_eat(p, TOK_RBRACE)) { depth--; continue; }
                p->pos++;
            }
        }
        return impl;
    }

    impl->type = grove_parse_parse_type(p);

    /* Structural targets introduce their pattern variables into the impl
       scope. `T...` is a heterogeneous tuple pack; `const N` captures a
       fixed-array length without becoming a runtime generic argument. */
    GroveAst *target_generic = NULL;
    GroveAst *const_length = NULL;
    if (impl->type && impl->type->kind == TYPE_TUPLE && impl->type->args.len) {
        GroveType *last = impl->type->args.items[impl->type->args.len - 1];
        if (last && last->is_pack) {
            target_generic = grove_parse_new_ast(p, AST_PARAM, impl->span);
            target_generic->name = last->name;
            target_generic->is_const = true;
            target_generic->is_type_pack = true;
        }
    } else if (impl->type && impl->type->kind == TYPE_ARRAY) {
        GroveType *elem = impl->type->elem;
        if (elem && (elem->kind == TYPE_NAMED || elem->kind == TYPE_GENERIC)) {
            target_generic = grove_parse_new_ast(p, AST_PARAM, impl->span);
            target_generic->name = elem->name;
            target_generic->is_const = true;
        }
        if (impl->type->length_expr && impl->type->length_expr->kind == AST_NAME) {
            const_length = grove_parse_new_ast(p, AST_PARAM, impl->type->length_expr->span);
            const_length->name = impl->type->length_expr->name;
            const_length->is_const = true;
            const_length->is_const_generic = true;
            const_length->type = grove_type(p->c, TYPE_USIZE, impl->type->length_expr->span);
            impl->type->length_is_const_param = true;
            impl->type->length_param = const_length->name;
        }
    }

    /* `for T: Bound` and structural target packs are implementation-level
       generic parameters. They are copied into generated method metadata so
       the normal trait registry owns matching rather than formatting code. */
    if (grove_parse_eat(p, TOK_COLON)) {
        if (!target_generic) {
            target_generic = grove_parse_new_ast(p, AST_PARAM, impl->span);
            target_generic->name = impl->type ? impl->type->name : (GroveStr){0};
            target_generic->is_const = true;
        }
        target_generic->type = grove_parse_parse_type(p);
        while (grove_parse_eat(p, TOK_PLUS)) {
            GroveAst *bound = grove_parse_new_ast(p, AST_PARAM, grove_parse_prev(p)->span);
            bound->type = grove_parse_parse_type(p);
            grove_vec_push(&target_generic->children, bound);
        }
        impl->b = target_generic;
    }
    if (target_generic) {
        grove_vec_push(&impl->children, target_generic);
        impl->b = target_generic;
    }
    if (const_length) grove_vec_push(&impl->children, const_length);

    grove_parse_expect(p, TOK_LBRACE, "trait implementation body starts with '{'");
    GroveVec attrs = {0};
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        if (grove_parse_is(p, TOK_ATTR)) { grove_parse_parse_attrs(p, &attrs); continue; }
        if (grove_parse_is(p, TOK_KW_TYPE)) {
            if (attrs.len) {
                GroveAst *attr = attrs.items[0];
                grove_diag(p->c, GROVE_DIAG_ERROR, "E105", attr->span,
                           "place protocol and codegen annotations on the trait or method", "associated type cannot carry an attribute here");
                attrs = (GroveVec){0};
            }
            GroveAst *assoc = grove_parse_parse_type_signature(p, false);
            assoc->is_associated_type = true;
            grove_vec_push(&impl->children, assoc);
            continue;
        }
        bool method_pub = impl->is_pub || grove_parse_eat(p, TOK_KW_PUB);
        bool method_inline = grove_parse_eat(p, TOK_KW_INLINE);
        if (method_inline && !grove_parse_is(p, TOK_KW_FUN)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E281", grove_parse_prev(p)->span,
                       "write `inline fun name(...)`", "inline only modifies an implementation method");
        }
        if (!grove_parse_is(p, TOK_KW_FUN)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E277", grove_parse_at(p)->span,
                       "trait implementations contain ordinary method bodies", "expected fun in trait implementation");
            attrs = (GroveVec){0};
            if (!grove_parse_is(p, TOK_EOF)) p->pos++;
            continue;
        }
        GroveAst *fn = grove_parse_parse_function(p, attrs, method_pub, false, false, method_inline, (GroveStr){0});
        attrs = (GroveVec){0};
        bool intrinsic_method = false;
        for (size_t ai = 0; ai < fn->children.len; ++ai) {
            GroveAst *attr = fn->children.items[ai];
            if (attr && attr->kind == AST_ATTR && attr->is_compiler_attr && grove_str_eq_c(attr->name, "intrinsic")) intrinsic_method = true;
        }
        if (!fn->a && !intrinsic_method) grove_diag(p->c, GROVE_DIAG_ERROR, "E277", fn->span,
                               "provide a body for every trait implementation method", "trait implementation method requires a body");
        fn->extra = impl->type ? impl->type->name : (GroveStr){0};
        /* An implementation method is instance-dispatched only when it
           actually declares `self`. Static trait requirements (for example
           protocol constructors) must not manufacture a fake receiver. */
        fn->flag = false;
        for (size_t pi = 0; pi < fn->children.len; ++pi) {
            GroveAst *param = fn->children.items[pi];
            if (param && param->kind == AST_PARAM && grove_str_eq_c(param->name, "self")) {
                fn->flag = true;
                break;
            }
        }
        fn->c = impl;
        /* Every explicit `impl<T, ...>` parameter is in scope for method
           signatures and bodies. The parser clones it onto the function so
           ordinary monomorphization owns the specialization contract. */
        for (size_t gi = 0; gi < impl_generics.len; ++gi) {
            GroveAst *generic = impl_generics.items[gi];
            if (generic) grove_vec_push(&fn->children, grove_parse_clone_impl_generic_param(p, generic));
        }
        if (target_generic) {
            bool already = false;
            for (size_t gi = 0; gi < impl_generics.len; ++gi)
                if (impl_generics.items[gi] == target_generic) already = true;
            if (!already) grove_vec_push(&fn->children, grove_parse_clone_impl_generic_param(p, target_generic));
        }
        if (const_length)
            grove_vec_push(&fn->children, grove_parse_clone_impl_generic_param(p, const_length));
        grove_vec_push(&impl->children, fn);
        if (fn->a) grove_parse_consume_braced_statement_end(p, "trait implementation method must end with a newline or ';'");
    }
    if (attrs.len) grove_diag(p->c, GROVE_DIAG_ERROR, "E105", ((GroveAst *)attrs.items[0])->span,
                               "place the attribute immediately before a declaration", "attribute has no declaration");
    grove_parse_expect(p, TOK_RBRACE, "trait implementation body ends with '}'");
    return impl;
}

GroveAst *grove_parse_parse_enum(Parser *p, bool is_pub) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_ENUM, "enum expected");
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "enum name expected");
    GroveAst *en = grove_parse_new_ast(p, AST_ENUM, kw->span);
    en->name = name->text;
    en->is_pub = is_pub;
    GroveVec generics = grove_parse_parse_generic_params(p);
    for (size_t i = 0; i < generics.len; ++i) grove_vec_push(&en->children, generics.items[i]);
    grove_parse_expect(p, TOK_LBRACE, "enum body starts with '{'");
    GroveVec attrs = {0};
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        if (grove_parse_is(p, TOK_ATTR)) { grove_parse_parse_attrs(p, &attrs); continue; }
        bool member_pub = grove_parse_eat(p, TOK_KW_PUB);
        bool member_inline = grove_parse_eat(p, TOK_KW_INLINE);
        if (member_inline && !grove_parse_is(p, TOK_KW_FUN)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E281", grove_parse_prev(p)->span,
                       "write `inline fun name(...)`", "inline only modifies an enum method");
        }
        if (grove_parse_is(p, TOK_KW_FUN)) {
            GroveAst *fn = grove_parse_parse_member_function(p, en, attrs, member_pub, member_inline);
            attrs = (GroveVec){0};
            grove_vec_push(&en->children, fn);
            if (fn->a) grove_parse_consume_braced_statement_end(p, "enum method must end with a newline or ';'");
            continue;
        }
        GroveToken *v = grove_parse_expect(p, TOK_IDENT, "enum variant name expected");
        GroveAst *va = grove_parse_new_ast(p, AST_VARIANT, v->span);
        va->name = v->text;
        grove_parse_append_attrs_to_decl(va, &attrs);
        va->is_pub = true;
        if (grove_parse_eat(p, TOK_LPAREN)) {
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
                GroveAst *param = grove_parse_new_ast(p, AST_PARAM, grove_parse_at(p)->span);
                param->type = grove_parse_parse_type(p);
                grove_vec_push(&va->children, param);
                if (!grove_parse_eat(p, TOK_COMMA)) break;
            }
            grove_parse_expect(p, TOK_RPAREN, "variant payload ends with ')'");
        }
        grove_vec_push(&en->children, va);
        if (!grove_parse_eat(p, TOK_COMMA)) (void)grove_parse_consume_explicit_statement_separators(p);
    }
    if (attrs.len) grove_diag(p->c, GROVE_DIAG_ERROR, "E105", ((GroveAst *)attrs.items[0])->span,
                              "place the attribute immediately before a declaration", "attribute has no declaration");
    grove_parse_expect(p, TOK_RBRACE, "enum body ends with '}'");
    return en;
}

void grove_parse_mark_macro_template_tree(GroveAst *n) {
    if (!n) return;
    n->macro = true;
    grove_parse_mark_macro_template_tree(n->a);
    grove_parse_mark_macro_template_tree(n->b);
    grove_parse_mark_macro_template_tree(n->c);
    for (size_t i = 0; i < n->children.len; ++i) grove_parse_mark_macro_template_tree(n->children.items[i]);
}


/* Declarative macros deliberately parse their pattern as macro syntax rather
   than as a function signature.  This keeps captures out of the type system
   and keeps captures outside the runtime type system. */
static GroveAst *grove_parse_macro_pattern_token(Parser *p, bool stop_at_rparen) {
    GroveToken *t = grove_parse_at(p);
    if (stop_at_rparen && t->kind == TOK_RPAREN) return NULL;
    if (t->kind == TOK_DOLLAR) {
        GroveToken *dollar = grove_parse_expect(p, TOK_DOLLAR, "macro capture starts with '$'");
        if (grove_parse_eat(p, TOK_LPAREN)) {
            GroveAst *repeat = grove_parse_new_ast(p, AST_MACRO_REPEAT, dollar->span);
            GroveAst *group = grove_parse_new_ast(p, AST_BLOCK, dollar->span);
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
                GroveAst *part = grove_parse_macro_pattern_token(p, true);
                if (part) grove_vec_push(&group->children, part);
            }
            grove_parse_expect(p, TOK_RPAREN, "macro repetition group ends with ')'");
            GroveToken *quant = grove_parse_at(p);
            if (!(grove_parse_eat(p, TOK_STAR) || grove_parse_eat(p, TOK_PLUS) || grove_parse_eat(p, TOK_QUESTION))) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E263", quant->span,
                           "end a macro repetition with *, +, or ?", "macro repetition needs a quantifier");
            }
            repeat->name = quant->kind == TOK_QUESTION ? grove_str("?") : quant->text;
            repeat->a = group;
            return repeat;
        }
        GroveToken *name = grove_parse_expect(p, TOK_IDENT, "macro capture name expected after '$'");
        grove_parse_expect(p, TOK_COLON, "macro capture uses '$name:fragment'");
        /* `type` is a language keyword, but it is also a documented macro
           fragment name in `$name:type`.  Macro-pattern mode accepts it as a
           fragment token rather than treating it as a declaration keyword. */
        GroveToken *kind = grove_parse_at(p);
        if (kind->kind == TOK_IDENT || kind->kind == TOK_KW_TYPE) p->pos++;
        else {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E101", kind->span,
                       "write a macro fragment after ':'", "macro fragment kind expected");
        }
        GroveAst *capture = grove_parse_new_ast(p, AST_MACRO_CAPTURE, dollar->span);
        capture->name = name->text;
        capture->extra = kind->text;
        return capture;
    }
    p->pos++;
    GroveAst *tok = grove_parse_new_ast(p, AST_MACRO_TOKEN, t->span);
    tok->name = t->text;
    tok->int_value = (uint64_t)t->kind;
    return tok;
}

/* Replacement-side macro repetition is intentionally parsed through the
   normal statement grammar. The AST group is still marked as AST_MACRO_REPEAT
   and disappears during lowering, so `$($value)*` has no runtime meaning. */
GroveAst *grove_parse_parse_macro_template_repeat(Parser *p) {
    GroveToken *dollar = grove_parse_expect(p, TOK_DOLLAR, "macro repetition starts with '$'");
    grove_parse_expect(p, TOK_LPAREN, "macro repetition group starts with '('");
    GroveAst *repeat = grove_parse_new_ast(p, AST_MACRO_REPEAT, dollar->span);
    GroveAst *group = grove_parse_new_ast(p, AST_BLOCK, dollar->span);
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RPAREN)) break;
        GroveAst *statement = grove_parse_parse_stmt(p);
        if (statement) grove_vec_push(&group->children, statement);
    }
    grove_parse_expect(p, TOK_RPAREN, "macro repetition group ends with ')'");
    GroveToken *quant = grove_parse_at(p);
    if (!(grove_parse_eat(p, TOK_STAR) || grove_parse_eat(p, TOK_PLUS) || grove_parse_eat(p, TOK_QUESTION))) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E263", quant->span,
                   "end a macro repetition with *, +, or ?", "macro repetition needs a quantifier");
    }
    repeat->name = quant->kind == TOK_QUESTION ? grove_str("?") : quant->text;
    repeat->a = group;
    return repeat;
}

static GroveAst *grove_parse_macro_rule(Parser *p) {
    GroveToken *start = grove_parse_expect(p, TOK_LPAREN, "macro rule pattern starts with '('");
    GroveAst *rule = grove_parse_new_ast(p, AST_MACRO_RULE, start->span);
    GroveAst *pattern = grove_parse_new_ast(p, AST_BLOCK, start->span);
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RPAREN)) {
        GroveAst *part = grove_parse_macro_pattern_token(p, true);
        if (part) grove_vec_push(&pattern->children, part);
    }
    grove_parse_expect(p, TOK_RPAREN, "macro rule pattern ends with ')'");
    grove_parse_expect(p, TOK_FATARROW, "macro rule uses '=>'");
    bool prior_template = p->in_macro_template;
    p->in_macro_template = true;
    p->function_depth++;
    GroveAst *body = grove_parse_parse_block(p);
    p->function_depth--;
    p->in_macro_template = prior_template;
    rule->a = pattern;
    rule->b = body;
    return rule;
}

GroveAst *grove_parse_parse_macro(Parser *p, GroveVec attrs, bool is_pub) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_MACRO, "macro expected");
    GroveToken *name = grove_parse_expect(p, TOK_IDENT, "macro name expected");
    GroveAst *macro = grove_parse_new_ast(p, AST_MACRO, kw->span);
    macro->name = name->text;
    macro->is_pub = is_pub;

    for (size_t i = 0; i < attrs.len; ++i) {
        GroveAst *attr = attrs.items[i];
        if (attr->is_compiler_attr && grove_str_eq_c(attr->name, "macro_intrinsic")) {
            if (!attr->extra.data) {
                grove_diag(p->c, GROVE_DIAG_ERROR, "E264", attr->span,
                           "write @[macro_intrinsic(\"name\")] with a compiler intrinsic name", "@[macro_intrinsic(...)] requires one argument");
            } else {
                macro->extra = attr->extra;
                macro->flag = true;
            }
        } else {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E264", attr->span,
                       "use metadata @name(...) or the compiler directive @[macro_intrinsic(\"name\")]", "unsupported macro annotation '%s%.*s'", attr->is_compiler_attr ? "@[" : "@", (int)attr->name.len, attr->name.data);
        }
    }

    if (grove_parse_eat(p, TOK_SEMI)) {
        if (!macro->flag) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E264", macro->span,
                       "a bodyless macro must declare a compiler macro intrinsic", "macro '%.*s' has no rules", (int)macro->name.len, macro->name.data);
        }
        return macro;
    }
    if (macro->flag) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E264", macro->span,
                   "a macro intrinsic declaration has no replacement body", "@[macro_intrinsic(...)] macro '%.*s' must end with ';'", (int)macro->name.len, macro->name.data);
    }
    grove_parse_expect(p, TOK_LBRACE, "macro body starts with '{'");
    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        if (!grove_parse_is(p, TOK_LPAREN)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E263", grove_parse_at(p)->span,
                       "a macro contains rules of the form (pattern) => { replacement }", "macro rule expected");
            p->pos++;
            continue;
        }
        grove_vec_push(&macro->children, grove_parse_macro_rule(p));
        grove_parse_consume_braced_statement_end(p, "macro rule must end with a newline or ';'");
    }
    grove_parse_expect(p, TOK_RBRACE, "macro body ends with '}'");
    return macro;
}

GroveAst *grove_parse_parse_function(Parser *p, GroveVec attrs, bool is_pub, bool is_export, bool is_extern, bool is_inline, GroveStr abi) {
    GroveToken *kw = grove_parse_expect(p, TOK_KW_FUN, "function expected");
    GroveAst *fn = grove_parse_new_ast(p, AST_FUNCTION, kw->span);
    fn->is_pub = is_pub;
    fn->is_export = is_export;
    fn->is_extern = is_extern;
    fn->is_inline = is_inline;
    fn->abi = abi;
    for (size_t i = 0; i < attrs.len; ++i) grove_vec_push(&fn->children, attrs.items[i]);
    GroveToken *first = grove_parse_expect_ident_or_operator_method(p, "function name expected");
    GroveVec generics = grove_parse_parse_generic_params(p);
    bool operator_method_decl = grove_parse_is_operator_method_token(first->kind);
    fn->name = grove_parse_canonical_operator_name(first);
    if (grove_parse_is(p, TOK_DOT) || grove_parse_is(p, TOK_COLON)) {
        bool instance = grove_parse_eat(p, TOK_DOT);
        if (!instance) grove_parse_expect(p, TOK_COLON, "static receiver separator");
        GroveToken *method = grove_parse_expect_ident_or_operator_method(p, "method name expected");
        /* The receiver separator determines instance (`.`) versus static
           (`:`) lookup.  Keeping the receiver separately lets methods live
           in any module while preserving ordinary declaration ownership. */
        fn->extra = first->text;
        fn->name = grove_parse_canonical_operator_name(method);
        fn->flag = instance;
        GroveVec method_generics = grove_parse_parse_generic_params(p);
        for (size_t i = 0; i < method_generics.len; ++i)
            grove_vec_push(&generics, method_generics.items[i]);
        /* External inherent methods are deliberately supported.  They keep
           implementations split across modules without changing method
           lookup, generic substitution, visibility, or LLVM mangling: those
           stages already use `extra` as the declared receiver name. */
    }
    for (size_t i = 0; i < generics.len; ++i) grove_vec_push(&fn->children, generics.items[i]);
    bool old_operator_params = p->in_operator_method_params;
    p->in_operator_method_params = operator_method_decl;
    GroveVec params = grove_parse_parse_param_list(p);
    p->in_operator_method_params = old_operator_params;
    for (size_t i = 0; i < params.len; ++i) {
        GroveAst *param = params.items[i];
        if (param && param->kind == AST_PARAM && param->macro) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E263", param->span, "parameters use `name: Type` declarations", "unexpected `#` in parameter list");
        }
        if (param && param->kind == AST_PARAM && grove_str_eq_c(param->name, "...")) fn->is_variadic = true;
        grove_vec_push(&fn->children, param);
    }
    if (grove_parse_eat(p, TOK_ARROW)) {
        fn->type = grove_parse_parse_type(p);
    } else if (grove_parse_is(p, TOK_COLON)) {
        /* Consume the annotation for recovery, but report the current grammar.
         * The colon remains available to parameters, fields, paths, and patterns. */
        GroveToken *annotation = grove_parse_at(p);
        grove_diag(p->c, GROVE_DIAG_ERROR, "E274", annotation->span,
                   "expected `-> ReturnType` or a function body after the parameter list",
                   "unexpected `:` after function parameters");
        p->pos++;
        fn->type = grove_parse_parse_type(p);
    } else {
        fn->type = grove_type(p->c, TYPE_UNIT, kw->span);
    }
    if (grove_parse_eat(p, TOK_SEMI)) return fn;
    /* A body may start on the following line.  Only a non-brace token after
       a newline ends a declaration, which keeps both brace styles valid. */
    if (!grove_parse_is(p, TOK_LBRACE) && grove_parse_at_statement_boundary(p)) return fn;
    if (is_extern) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E117", fn->span, "extern functions are declarations; end them with a newline or ';'", "extern function cannot have a body");
        return fn;
    }
    p->function_depth++;
    fn->a = grove_parse_parse_block(p);
    p->function_depth--;
    return fn;
}

void grove_parse_parse_extern_block(Parser *p, GroveAst *module, GroveStr abi, GroveVec *block_attrs) {
    GroveToken *open = grove_parse_expect(p, TOK_LBRACE, "extern block starts with '{'");
    if (!abi.data || !grove_str_eq_c(abi, "C")) {
        grove_diag(p->c, GROVE_DIAG_ERROR, "E271", open->span,
                  "write @[abi(\"C\")] extern { ... } for a C declaration block",
                  "extern declaration blocks currently require @[abi(\"C\")]");
    }

    while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_RBRACE)) {
        grove_parse_skip_empty_statements(p);
        if (grove_parse_is(p, TOK_RBRACE)) break;
        GroveVec attrs = {0};
        while (grove_parse_is(p, TOK_ATTR)) grove_parse_parse_attrs(p, &attrs);

        bool is_pub = grove_parse_eat(p, TOK_KW_PUB);
        if (!grove_parse_is(p, TOK_KW_FUN)) {
            grove_diag(p->c, GROVE_DIAG_ERROR, "E271", grove_parse_at(p)->span,
                      "extern blocks contain function declarations such as pub fun nanosleep(...) -> I32;",
                      "extern declaration block expects a function declaration");
            while (!grove_parse_is(p, TOK_EOF) && !grove_parse_is(p, TOK_SEMI) && !grove_parse_is(p, TOK_RBRACE) && !grove_parse_at_statement_boundary(p)) p->pos++;
            grove_parse_eat(p, TOK_SEMI);
            continue;
        }

        GroveAst *fn = grove_parse_parse_function(p, attrs, is_pub, false, true, false, abi);
        for (size_t i = 0; fn && block_attrs && i < block_attrs->len; ++i)
            grove_vec_push(&fn->children, block_attrs->items[i]);
        grove_vec_push(&module->children, fn);
    }
    grove_parse_expect(p, TOK_RBRACE, "extern block ends with '}'");
}

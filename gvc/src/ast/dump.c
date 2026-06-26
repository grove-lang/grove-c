#include <grove/ast/dump.h>

#include <stdio.h>

static void dump_indent(int indent) {
    for (int i = 0; i < indent; ++i) fputs("  ", stdout);
}

static void dump_style(bool color, const char *style) {
    if (color) fputs(style, stdout);
}

static void dump_reset(bool color) {
    if (color) fputs("\033[0m", stdout);
}

static void dump_type(GroveType *type) {
    if (!type) { fputs("?", stdout); return; }
    switch (type->kind) {
        case TYPE_UNIT: fputs("()", stdout); return;
        case TYPE_POINTER: fputc('*', stdout); dump_type(type->elem); return;
        case TYPE_SLICE: fputs("[]", stdout); dump_type(type->elem); return;
        case TYPE_ARRAY: fputc('[', stdout); dump_type(type->elem); printf("; %llu]", (unsigned long long)type->length); return;
        case TYPE_TUPLE:
            fputc('(', stdout);
            for (size_t i = 0; i < type->args.len; ++i) { if (i) fputs(", ", stdout); dump_type(type->args.items[i]); }
            if (type->args.len == 1) fputc(',', stdout);
            fputc(')', stdout); return;
        case TYPE_FUNCTION: fputs("fun", stdout); return;
        default: break;
    }
    if (type->name.data && type->name.len) printf("%.*s", (int)type->name.len, type->name.data);
    else fputs("?", stdout);
    if (type->args.len) {
        fputc('<', stdout);
        for (size_t i = 0; i < type->args.len; ++i) {
            if (i) fputs(", ", stdout);
            dump_type(type->args.items[i]);
        }
        fputc('>', stdout);
    }
}

static void dump_node_label(bool color, int indent, const char *label) {
    dump_indent(indent);
    dump_style(color, "\033[1;36m");
    fputs(label, stdout);
    dump_reset(color);
}

static void dump_ast_node(bool color, GroveAst *ast, int indent);

static void dump_ast_children(bool color, GroveAst *ast, int indent) {
    for (size_t i = 0; i < ast->children.len; ++i) dump_ast_node(color, ast->children.items[i], indent);
}

static void dump_ast_function(bool color, GroveAst *ast, int indent) {
    dump_node_label(color, indent, ast->kind == AST_MACRO ? "macro" : "fun");
    fputc(' ', stdout);
    dump_style(color, "\033[1;32m");
    if (ast->extra.data && ast->extra.len) printf("%.*s:", (int)ast->extra.len, ast->extra.data);
    printf("%.*s", (int)ast->name.len, ast->name.data);
    dump_reset(color);
    fputc('(', stdout);
    bool first = true;
    for (size_t i = 0; i < ast->children.len; ++i) {
        GroveAst *child = ast->children.items[i];
        if (!child || child->kind != AST_PARAM || child->is_const) continue;
        if (!first) fputs(", ", stdout);
        first = false;
        printf("%.*s", (int)child->name.len, child->name.data);
        if (child->type) { fputs(": ", stdout); dump_type(child->type); }
    }
    fputs(") -> ", stdout);
    dump_type(ast->type);
    fputc('\n', stdout);
    for (size_t i = 0; i < ast->children.len; ++i) {
        GroveAst *child = ast->children.items[i];
        if (child && child->kind == AST_PARAM && child->is_const) {
            dump_node_label(color, indent + 1, "generic");
            printf(" %.*s\n", (int)child->name.len, child->name.data);
        }
    }
    if (ast->a) dump_ast_node(color, ast->a, indent + 1);
}

static void dump_ast_macro(bool color, GroveAst *ast, int indent) {
    dump_node_label(color, indent, "macro");
    printf(" %.*s", (int)ast->name.len, ast->name.data);
    if (ast->flag && ast->extra.data) printf(" @macro_intrinsic(\"%.*s\")", (int)ast->extra.len, ast->extra.data);
    fputc('\n', stdout);
    dump_ast_children(color, ast, indent + 1);
}

static void dump_ast_node(bool color, GroveAst *ast, int indent) {
    if (!ast) return;
    switch (ast->kind) {
        case AST_MODULE:
            dump_node_label(color, indent, "module");
            fputs(" main\n", stdout);
            dump_ast_children(color, ast, indent + 1);
            return;
        case AST_USE:
            dump_node_label(color, indent, "use");
            printf(" %.*s\n", (int)ast->name.len, ast->name.data);
            return;
        case AST_ATTR:
            dump_node_label(color, indent, "attr");
            printf(" @%.*s\n", (int)ast->name.len, ast->name.data);
            return;
        case AST_PARAM:
            dump_node_label(color, indent, "param");
            printf(" %.*s", (int)ast->name.len, ast->name.data);
            if (ast->type) { fputs(": ", stdout); dump_type(ast->type); }
            fputc('\n', stdout);
            return;
        case AST_TYPE_SIGNATURE:
            dump_node_label(color, indent, "type");
            printf(" %.*s\n", (int)ast->name.len, ast->name.data);
            dump_ast_children(color, ast, indent + 1);
            return;
        case AST_TRAIT:
            dump_node_label(color, indent, "trait");
            printf(" %.*s\n", (int)ast->name.len, ast->name.data);
            dump_ast_children(color, ast, indent + 1);
            return;
        case AST_TRAIT_METHOD:
            dump_ast_function(color, ast, indent);
            return;
        case AST_TRY:
            dump_node_label(color, indent, "try"); fputc('\n', stdout);
            if (ast->a) dump_ast_node(color, ast->a, indent + 1);
            return;
        case AST_TRAIT_IMPL:
            dump_node_label(color, indent, "trait_impl");
            printf(" %.*s for ", (int)ast->name.len, ast->name.data);
            if (ast->type) dump_type(ast->type);
            fputc('\n', stdout);
            dump_ast_children(color, ast, indent + 1);
            return;
        case AST_FUNCTION:
            dump_ast_function(color, ast, indent);
            return;
        case AST_MACRO:
            dump_ast_macro(color, ast, indent);
            return;
        case AST_MACRO_RULE:
            dump_node_label(color, indent, "macro_rule"); fputc('\n', stdout);
            if (ast->a) { dump_node_label(color, indent + 1, "pattern"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 2); }
            if (ast->b) { dump_node_label(color, indent + 1, "replacement"); fputc('\n', stdout); dump_ast_node(color, ast->b, indent + 2); }
            return;
        case AST_MACRO_CAPTURE:
            dump_node_label(color, indent, "capture");
            printf(" $%.*s:%.*s\n", (int)ast->name.len, ast->name.data, (int)ast->extra.len, ast->extra.data);
            return;
        case AST_MACRO_REPEAT:
            dump_node_label(color, indent, "repeat"); printf(" %.*s\n", (int)ast->name.len, ast->name.data);
            if (ast->a) dump_ast_node(color, ast->a, indent + 1);
            return;
        case AST_MACRO_SPREAD:
            dump_node_label(color, indent, "spread"); printf(" $%.*s...\n", (int)ast->name.len, ast->name.data);
            return;
        case AST_MACRO_TOKEN:
            dump_node_label(color, indent, "macro_token"); printf(" %.*s\n", (int)ast->name.len, ast->name.data);
            return;
        case AST_BLOCK:
            dump_node_label(color, indent, "block"); fputc('\n', stdout);
            dump_ast_children(color, ast, indent + 1);
            return;
        case AST_EXPR_STMT:
            dump_node_label(color, indent, "expr_stmt"); fputc('\n', stdout);
            dump_ast_node(color, ast->a, indent + 1);
            return;
        case AST_CALL:
            dump_node_label(color, indent, "call"); fputc('\n', stdout);
            dump_node_label(color, indent + 1, "callee"); fputc('\n', stdout);
            dump_ast_node(color, ast->a, indent + 2);
            if (ast->children.len) {
                dump_node_label(color, indent + 1, "args"); fputc('\n', stdout);
                dump_ast_children(color, ast, indent + 2);
            }
            return;
        case AST_TUPLE:
            dump_node_label(color, indent, "tuple"); fputc('\n', stdout); dump_ast_children(color, ast, indent + 1); return;
        case AST_ARRAY_LITERAL:
            dump_node_label(color, indent, "array"); fputc('\n', stdout); dump_ast_children(color, ast, indent + 1); return;
        case AST_REPEATED_ARRAY:
            dump_node_label(color, indent, "array_repeat"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 1); dump_ast_node(color, ast->b, indent + 1); return;
        case AST_NUMERIC_FIELD_ACCESS:
            dump_node_label(color, indent, "tuple_field"); printf(" .%llu\n", (unsigned long long)ast->int_value); dump_ast_node(color, ast->a, indent + 1); return;
        case AST_TUPLE_PATTERN:
            dump_node_label(color, indent, "tuple_pattern"); fputc('\n', stdout); dump_ast_children(color, ast, indent + 1); return;
        case AST_PATTERN_BIND:
            dump_node_label(color, indent, "bind"); printf(" %.*s\n", (int)ast->name.len, ast->name.data); return;
        case AST_FIELD_ACCESS:
            dump_node_label(color, indent, "field"); fputc('\n', stdout);
            dump_indent(indent + 1); dump_style(color, "\033[1;36m"); fputs("base: ", stdout); dump_reset(color);
            dump_ast_node(color, ast->a, 0);
            dump_indent(indent + 1); dump_style(color, "\033[1;36m"); fputs("name: ", stdout); dump_reset(color);
            dump_style(color, "\033[1;32m"); printf("%.*s", (int)ast->name.len, ast->name.data); dump_reset(color); fputc('\n', stdout);
            return;
        case AST_STATIC_ACCESS:
            dump_node_label(color, indent, "static_access"); fputc('\n', stdout);
            dump_ast_node(color, ast->a, indent + 1);
            dump_indent(indent + 1); dump_style(color, "\033[1;36m"); fputs("name: ", stdout); dump_reset(color);
            dump_style(color, "\033[1;32m"); printf("%.*s", (int)ast->name.len, ast->name.data); dump_reset(color); fputc('\n', stdout);
            return;
        case AST_NAME:
            dump_node_label(color, indent, "ident"); fputc(' ', stdout);
            dump_style(color, "\033[1;32m"); printf("%.*s", (int)ast->name.len, ast->name.data); dump_reset(color); fputc('\n', stdout);
            return;
        case AST_STRING:
            dump_node_label(color, indent, "string"); fputc(' ', stdout);
            dump_style(color, "\033[1;32m");
            if (ast->span.src && ast->span.end > ast->span.start) printf("%.*s", (int)(ast->span.end - ast->span.start), ast->span.src + ast->span.start);
            else printf("\"%.*s\"", (int)ast->name.len, ast->name.data);
            dump_reset(color); fputc('\n', stdout);
            return;
        case AST_INT:
            dump_node_label(color, indent, "number"); printf(" %llu\n", (unsigned long long)ast->int_value); return;
        case AST_FLOAT:
            dump_node_label(color, indent, "number"); printf(" %g\n", ast->float_value); return;
        case AST_BOOL:
            dump_node_label(color, indent, "bool"); printf(" %s\n", ast->flag ? "true" : "false"); return;
        case AST_UNIT:
            dump_node_label(color, indent, "unit"); fputc('\n', stdout); return;
        case AST_UNIT_FN:
            dump_node_label(color, indent, "unit_fn"); fputc('\n', stdout);
            dump_ast_children(color, ast, indent + 1);
            if (ast->a) dump_ast_node(color, ast->a, indent + 1);
            return;
        case AST_VAR:
            dump_node_label(color, indent, ast->is_const ? "const" : "var");
            if (ast->b) fputs(" (pattern)", stdout); else printf(" %.*s", (int)ast->name.len, ast->name.data);
            if (ast->type) { fputs(": ", stdout); dump_type(ast->type); }
            fputc('\n', stdout); if (ast->b) dump_ast_node(color, ast->b, indent + 1); if (ast->a) dump_ast_node(color, ast->a, indent + 1); return;
        case AST_RETURN:
            dump_node_label(color, indent, "return"); fputc('\n', stdout); if (ast->a) dump_ast_node(color, ast->a, indent + 1); return;
        case AST_DELETE:
            dump_node_label(color, indent, "delete");
            if (ast->a) dump_ast_node(color, ast->a, indent + 1);
            else { printf(" %.*s\n", (int)ast->name.len, ast->name.data); }
            return;
        case AST_DEFER:
            dump_node_label(color, indent, "defer"); fputc('\n', stdout);
            if (ast->a) dump_ast_node(color, ast->a, indent + 1);
            return;
        case AST_ASSIGN:
            dump_node_label(color, indent, "assign");
            if (ast->name.data) printf(" %.*s", (int)ast->name.len, ast->name.data);
            fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 1); dump_ast_node(color, ast->b, indent + 1); return;
        case AST_TERNARY:
            dump_node_label(color, indent, "ternary"); fputc('\n', stdout);
            dump_node_label(color, indent + 1, "condition"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 2);
            dump_node_label(color, indent + 1, "then"); fputc('\n', stdout); dump_ast_node(color, ast->b, indent + 2);
            dump_node_label(color, indent + 1, "else"); fputc('\n', stdout); dump_ast_node(color, ast->c, indent + 2); return;
        case AST_BINARY:
            dump_node_label(color, indent, "binary"); printf(" %.*s\n", (int)ast->name.len, ast->name.data);
            dump_ast_node(color, ast->a, indent + 1); dump_ast_node(color, ast->b, indent + 1); return;
        case AST_UNARY:
            dump_node_label(color, indent, "unary"); printf(" %.*s\n", (int)ast->name.len, ast->name.data); dump_ast_node(color, ast->a, indent + 1); return;
        case AST_IF:
        case AST_COMPTIME_IF:
            dump_node_label(color, indent, ast->kind == AST_COMPTIME_IF ? "if!" : "if"); fputc('\n', stdout);
            dump_node_label(color, indent + 1, "condition"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 2);
            dump_node_label(color, indent + 1, "then"); fputc('\n', stdout); dump_ast_node(color, ast->b, indent + 2);
            if (ast->c) { dump_node_label(color, indent + 1, "else"); fputc('\n', stdout); dump_ast_node(color, ast->c, indent + 2); }
            return;
        case AST_FOR:
            dump_node_label(color, indent, "for"); fputc('\n', stdout); dump_ast_children(color, ast, indent + 1); if (ast->a) dump_ast_node(color, ast->a, indent + 1); return;
        case AST_MATCH:
            dump_node_label(color, indent, "match"); fputc('\n', stdout); dump_node_label(color, indent + 1, "value"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 2); dump_ast_children(color, ast, indent + 1); return;
        case AST_MATCH_ARM:
            dump_node_label(color, indent, "arm"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 1); dump_ast_node(color, ast->b, indent + 1); return;
        case AST_WHEN:
            dump_node_label(color, indent, "when"); fputc('\n', stdout);
            if (ast->when_has_subject) { dump_node_label(color, indent + 1, "subject"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 2); }
            dump_ast_children(color, ast, indent + 1);
            return;
        case AST_STRUCT:
        case AST_DATA:
        case AST_ENUM:
            dump_node_label(color, indent, ast->kind == AST_STRUCT ? "struct" : ast->kind == AST_DATA ? "data" : "enum");
            printf(" %.*s\n", (int)ast->name.len, ast->name.data); dump_ast_children(color, ast, indent + 1); return;
        case AST_FIELD:
            dump_node_label(color, indent, "field"); printf(" %.*s", (int)ast->name.len, ast->name.data); if (ast->type) { fputs(": ", stdout); dump_type(ast->type); } fputc('\n', stdout); if (ast->a) dump_ast_node(color, ast->a, indent + 1); return;
        case AST_VARIANT:
            dump_node_label(color, indent, "variant"); printf(" %.*s\n", (int)ast->name.len, ast->name.data); dump_ast_children(color, ast, indent + 1); return;
        case AST_INDEX:
            dump_node_label(color, indent, "index"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 1); dump_ast_node(color, ast->b, indent + 1); return;
        case AST_CAST:
            dump_node_label(color, indent, "cast"); fputs(" -> ", stdout); dump_type(ast->type); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 1); return;
        case AST_STRUCT_LITERAL:
            dump_node_label(color, indent, "struct_literal"); if (ast->type) { fputc(' ', stdout); dump_type(ast->type); } fputc('\n', stdout); dump_ast_children(color, ast, indent + 1); return;
        case AST_RANGE:
            dump_node_label(color, indent, "range"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 1); dump_ast_node(color, ast->b, indent + 1); dump_ast_node(color, ast->c, indent + 1); return;
        case AST_PATTERN_WILDCARD:
            dump_node_label(color, indent, "wildcard"); fputc('\n', stdout); return;
        case AST_PATTERN_ENUM:
            dump_node_label(color, indent, "enum_pattern"); printf(" %.*s\n", (int)ast->name.len, ast->name.data); dump_ast_children(color, ast, indent + 1); return;
        case AST_PATTERN_RANGE:
            dump_node_label(color, indent, "range_pattern"); fputc('\n', stdout); dump_ast_node(color, ast->a, indent + 1); dump_ast_node(color, ast->b, indent + 1); return;
        default:
            dump_node_label(color, indent, "node"); fputc('\n', stdout); return;
    }
}

static void grove_dump_tree(GroveAst *ast, const char *title, int indent, bool color) {
    if (!ast) return;
    if (indent == 0) {
        const char *path = ast->span.path ? ast->span.path : "<input>";
        if (color) printf("\033[1;95m%s\033[0m \033[1;37m%s\033[0m\n\n", title, path);
        else printf("%s %s\n\n", title, path);
    }
    dump_ast_node(color, ast, indent);
}

void grove_dump_ast(GroveAst *ast, int indent, bool color) {
    grove_dump_tree(ast, "ast", indent, color);
}

void grove_dump_macro_expansion(GroveAst *ast, bool color) {
    grove_dump_tree(ast, "macros", 0, color);
}


static const char *grove_ast_raw_kind_name(GroveAstKind kind) {
    switch (kind) {
        case AST_MODULE: return "module";
        case AST_USE: return "use";
        case AST_ATTR: return "attr";
        case AST_STRUCT: return "struct";
        case AST_DATA: return "data";
        case AST_TYPE_SIGNATURE: return "type_signature";
        case AST_TRAIT: return "trait";
        case AST_TRAIT_METHOD: return "trait_method";
        case AST_TRAIT_IMPL: return "trait_impl";
        case AST_ENUM: return "enum";
        case AST_FIELD: return "field";
        case AST_VARIANT: return "variant";
        case AST_FUNCTION: return "function";
        case AST_MACRO: return "macro";
        case AST_MACRO_RULE: return "macro_rule";
        case AST_MACRO_CAPTURE: return "macro_capture";
        case AST_MACRO_REPEAT: return "macro_repeat";
        case AST_MACRO_SPREAD: return "macro_spread";
        case AST_MACRO_TOKEN: return "macro_token";
        case AST_PARAM: return "param";
        case AST_BLOCK: return "block";
        case AST_VAR: return "var";
        case AST_RETURN: return "return";
        case AST_BREAK: return "break";
        case AST_CONTINUE: return "continue";
        case AST_DELETE: return "delete";
        case AST_DEFER: return "defer";
        case AST_IF: return "if";
        case AST_COMPTIME_IF: return "comptime_if";
        case AST_FOR: return "for";
        case AST_MATCH: return "match";
        case AST_MATCH_ARM: return "match_arm";
        case AST_WHEN: return "when";
        case AST_EXPR_STMT: return "expr_stmt";
        case AST_ASSIGN: return "assign";
        case AST_NAME: return "name";
        case AST_INT: return "int";
        case AST_FLOAT: return "float";
        case AST_BOOL: return "bool";
        case AST_STRING: return "string";
        case AST_UNIT: return "unit";
        case AST_UNIT_FN: return "unit_fn";
        case AST_TRY: return "try";
        case AST_TERNARY: return "ternary";
        case AST_BINARY: return "binary";
        case AST_UNARY: return "unary";
        case AST_CALL: return "call";
        case AST_FIELD_ACCESS: return "field_access";
        case AST_STATIC_ACCESS: return "static_access";
        case AST_INDEX: return "index";
        case AST_CAST: return "cast";
        case AST_ARRAY_LITERAL: return "array";
        case AST_REPEATED_ARRAY: return "array_repeat";
        case AST_TUPLE: return "tuple";
        case AST_NUMERIC_FIELD_ACCESS: return "tuple_field";
        case AST_STRUCT_LITERAL: return "struct_literal";
        case AST_RANGE: return "range";
        case AST_PATTERN_WILDCARD: return "wildcard_pattern";
        case AST_PATTERN_BIND: return "bind_pattern";
        case AST_TUPLE_PATTERN: return "tuple_pattern";
        case AST_PATTERN_ENUM: return "enum_pattern";
        case AST_PATTERN_RANGE: return "range_pattern";
    }
    return "unknown";
}

static void grove_ast_raw_text(GroveStr text) {
    for (size_t i = 0; i < text.len; ++i) {
        unsigned char ch = (unsigned char)text.data[i];
        switch (ch) {
            case '\\': fputs("\\\\", stdout); break;
            case '\t': fputs("\\t", stdout); break;
            case '\n': fputs("\\n", stdout); break;
            case '\r': fputs("\\r", stdout); break;
            default:
                if (ch < 0x20 || ch == 0x7f) printf("\\x%02X", (unsigned)ch);
                else fputc((int)ch, stdout);
                break;
        }
    }
}

static void grove_dump_ast_raw_node(GroveAst *ast, int depth) {
    if (!ast) return;
    printf("node\t%d\t%s\t", depth, grove_ast_raw_kind_name(ast->kind));
    bool wrote = false;
    if (ast->name.data && ast->name.len) {
        fputs("name=", stdout);
        grove_ast_raw_text(ast->name);
        wrote = true;
    }
    if (ast->extra.data && ast->extra.len) {
        if (wrote) fputs(" ", stdout);
        fputs("extra=", stdout);
        grove_ast_raw_text(ast->extra);
        wrote = true;
    }
    if (ast->kind == AST_INT || ast->kind == AST_NUMERIC_FIELD_ACCESS) {
        if (wrote) fputs(" ", stdout);
        printf("value=%llu", (unsigned long long)ast->int_value);
        wrote = true;
    } else if (ast->kind == AST_FLOAT) {
        if (wrote) fputs(" ", stdout);
        printf("value=%g", ast->float_value);
        wrote = true;
    } else if (ast->kind == AST_BOOL) {
        if (wrote) fputs(" ", stdout);
        fputs(ast->flag ? "value=true" : "value=false", stdout);
        wrote = true;
    }
    if (ast->type) {
        if (wrote) fputs(" ", stdout);
        fputs("type=", stdout);
        dump_type(ast->type);
    }
    fputc('\n', stdout);

    /* `a`/`b`/`c` are not a uniform child array. Several semantic phases use
       `c` for owner and resolved-target links (for example a trait method
       points back to its trait). A raw AST dump must walk syntax edges only;
       following every pointer turns those metadata links into cycles. */
    for (size_t i = 0; i < ast->children.len; ++i)
        grove_dump_ast_raw_node(ast->children.items[i], depth + 1);

    switch (ast->kind) {
        case AST_EXPR_STMT:
        case AST_TRY:
        case AST_UNARY:
        case AST_RETURN:
        case AST_DELETE:
        case AST_DEFER:
        case AST_CAST:
        case AST_NUMERIC_FIELD_ACCESS:
        case AST_FIELD_ACCESS:
        case AST_STATIC_ACCESS:
        case AST_FOR:
        case AST_MATCH:
        case AST_FIELD:
        case AST_FUNCTION:
        case AST_TRAIT_METHOD:
        case AST_UNIT_FN:
        case AST_MACRO_REPEAT:
            grove_dump_ast_raw_node(ast->a, depth + 1);
            break;
        case AST_REPEATED_ARRAY:
        case AST_ASSIGN:
        case AST_BINARY:
        case AST_INDEX:
        case AST_MATCH_ARM:
        case AST_PATTERN_RANGE:
        case AST_MACRO_RULE:
            grove_dump_ast_raw_node(ast->a, depth + 1);
            grove_dump_ast_raw_node(ast->b, depth + 1);
            break;
        case AST_VAR:
            grove_dump_ast_raw_node(ast->b, depth + 1);
            grove_dump_ast_raw_node(ast->a, depth + 1);
            break;
        case AST_TERNARY:
        case AST_IF:
        case AST_COMPTIME_IF:
        case AST_RANGE:
            grove_dump_ast_raw_node(ast->a, depth + 1);
            grove_dump_ast_raw_node(ast->b, depth + 1);
            grove_dump_ast_raw_node(ast->c, depth + 1);
            break;
        case AST_CALL:
            grove_dump_ast_raw_node(ast->a, depth + 1);
            break;
        case AST_WHEN:
            if (ast->when_has_subject) grove_dump_ast_raw_node(ast->a, depth + 1);
            break;
        default:
            break;
    }
}

void grove_dump_ast_raw(GroveAst *ast) {
    grove_dump_ast_raw_node(ast, 0);
}

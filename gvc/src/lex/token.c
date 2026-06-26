#include <grove/lex/token.h>

#include <string.h>

const char *grove_token_name(GroveTokenKind k) {
    switch (k) {
        case TOK_EOF: return "eof";
        case TOK_IDENT: return "identifier";
        case TOK_INT: return "integer";
        case TOK_FLOAT: return "float";
        case TOK_STRING: return "string";
        case TOK_KW_USE: return "use";
        case TOK_KW_FUN: return "fun";
        case TOK_KW_INLINE: return "inline";
        case TOK_KW_MACRO: return "macro";
        case TOK_KW_STRUCT: return "struct";
        case TOK_KW_DATA: return "data";
        case TOK_KW_TYPE: return "type";
        case TOK_KW_TRAIT: return "trait";
        case TOK_KW_IMPL: return "impl";
        case TOK_KW_ENUM: return "enum";
        case TOK_KW_VAR: return "var";
        case TOK_KW_CONST: return "const";
        case TOK_KW_PUB: return "pub";
        case TOK_KW_EXPORT: return "export";
        case TOK_KW_EXTERN: return "extern";
        case TOK_KW_RETURN: return "return";
        case TOK_KW_BREAK: return "break";
        case TOK_KW_CONTINUE: return "continue";
        case TOK_KW_IF: return "if";
        case TOK_KW_ELSE: return "else";
        case TOK_KW_FOR: return "for";
        case TOK_KW_IN: return "in";
        case TOK_KW_MATCH: return "match";
        case TOK_KW_WHEN: return "when";
        case TOK_KW_DELETE: return "delete";
        case TOK_KW_DEFER: return "defer";
        case TOK_KW_TRUE: return "true";
        case TOK_KW_FALSE: return "false";
        case TOK_KW_AS: return "as";
        case TOK_KW_SELF: return "self";
        case TOK_KW_NOT: return "not";
        case TOK_KW_AND: return "and";
        case TOK_KW_OR: return "or";
        case TOK_ATTR: return "@";
        case TOK_HASH: return "#";
        case TOK_DOLLAR: return "$";
        case TOK_LPAREN: return "(";
        case TOK_RPAREN: return ")";
        case TOK_LBRACE: return "{";
        case TOK_RBRACE: return "}";
        case TOK_LBRACKET: return "[";
        case TOK_RBRACKET: return "]";
        case TOK_COMMA: return ",";
        case TOK_SEMI: return ";";
        case TOK_DOT: return ".";
        case TOK_DOTDOT: return "..";
        case TOK_DOTDOTEQ: return "..=";
        case TOK_ELLIPSIS: return "...";
        case TOK_COLON: return ":";
        case TOK_ARROW: return "->";
        case TOK_FATARROW: return "=>";
        case TOK_PLUS: return "+";
        case TOK_MINUS: return "-";
        case TOK_STAR: return "*";
        case TOK_SLASH: return "/";
        case TOK_PERCENT: return "%";
        case TOK_CARET: return "^";
        case TOK_SHL: return "<<";
        case TOK_SHR: return ">>";
        case TOK_AMP: return "&";
        case TOK_BANG: return "!";
        case TOK_QUESTION: return "?";
        case TOK_EQ: return "=";
        case TOK_PLUSEQ: return "+=";
        case TOK_MINUSEQ: return "-=";
        case TOK_STAREQ: return "*=";
        case TOK_SLASHEQ: return "/=";
        case TOK_PERCENTEQ: return "%=";
        case TOK_EQEQ: return "==";
        case TOK_NE: return "!=";
        case TOK_LT: return "<";
        case TOK_LE: return "<=";
        case TOK_GT: return ">";
        case TOK_GE: return ">=";
        case TOK_ANDAND: return "&&";
        case TOK_OROR: return "||";
        case TOK_PIPE: return "|";
        case TOK_UNDERSCORE: return "_";
    }
    return "token";
}

const char *grove_token_dump_class(GroveTokenKind kind) {
    switch (kind) {
        case TOK_EOF: return "eof";
        case TOK_IDENT: return "ident";
        case TOK_INT:
        case TOK_FLOAT: return "number";
        case TOK_STRING: return "string";
        case TOK_KW_USE: case TOK_KW_FUN: case TOK_KW_INLINE: case TOK_KW_MACRO: case TOK_KW_STRUCT: case TOK_KW_DATA:
        case TOK_KW_TYPE: case TOK_KW_TRAIT: case TOK_KW_IMPL: case TOK_KW_ENUM: case TOK_KW_VAR:
        case TOK_KW_CONST: case TOK_KW_PUB: case TOK_KW_EXPORT: case TOK_KW_EXTERN:
        case TOK_KW_RETURN: case TOK_KW_BREAK: case TOK_KW_CONTINUE: case TOK_KW_IF: case TOK_KW_ELSE: case TOK_KW_FOR:
        case TOK_KW_IN: case TOK_KW_MATCH: case TOK_KW_WHEN: case TOK_KW_DELETE: case TOK_KW_DEFER: case TOK_KW_TRUE: case TOK_KW_FALSE:
        case TOK_KW_AS: case TOK_KW_SELF: case TOK_KW_NOT: case TOK_KW_AND:
        case TOK_KW_OR:
            return "keyword";
        case TOK_PLUS: case TOK_MINUS: case TOK_STAR: case TOK_SLASH: case TOK_PERCENT:
        case TOK_CARET: case TOK_SHL: case TOK_SHR: case TOK_AMP: case TOK_BANG:
        case TOK_EQ: case TOK_PLUSEQ: case TOK_MINUSEQ: case TOK_STAREQ:
        case TOK_SLASHEQ: case TOK_PERCENTEQ: case TOK_EQEQ: case TOK_NE:
        case TOK_LT: case TOK_LE: case TOK_GT: case TOK_GE: case TOK_ANDAND:
        case TOK_OROR: case TOK_PIPE:
            return "operator";
        default:
            return "punct";
    }
}

#include <stdio.h>

static const char *grove_token_dump_color(GroveTokenKind kind) {
    switch (kind) {
        case TOK_EOF: return "\033[2;37m";
        case TOK_IDENT: return "\033[1;36m";
        case TOK_INT: case TOK_FLOAT: return "\033[1;35m";
        case TOK_STRING: return "\033[1;32m";
        case TOK_KW_USE: case TOK_KW_FUN: case TOK_KW_INLINE: case TOK_KW_MACRO: case TOK_KW_STRUCT: case TOK_KW_DATA:
        case TOK_KW_TYPE: case TOK_KW_TRAIT: case TOK_KW_IMPL: case TOK_KW_ENUM: case TOK_KW_VAR:
        case TOK_KW_CONST: case TOK_KW_PUB: case TOK_KW_EXPORT: case TOK_KW_EXTERN:
        case TOK_KW_RETURN: case TOK_KW_BREAK: case TOK_KW_CONTINUE: case TOK_KW_IF: case TOK_KW_ELSE: case TOK_KW_FOR:
        case TOK_KW_IN: case TOK_KW_MATCH: case TOK_KW_WHEN: case TOK_KW_DELETE: case TOK_KW_DEFER: case TOK_KW_TRUE: case TOK_KW_FALSE:
        case TOK_KW_AS: case TOK_KW_SELF: case TOK_KW_NOT: case TOK_KW_AND: case TOK_KW_OR:
            return "\033[1;33m";
        case TOK_PLUS: case TOK_MINUS: case TOK_STAR: case TOK_SLASH: case TOK_PERCENT:
        case TOK_CARET: case TOK_SHL: case TOK_SHR: case TOK_AMP: case TOK_BANG:
        case TOK_EQ: case TOK_PLUSEQ: case TOK_MINUSEQ: case TOK_STAREQ:
        case TOK_SLASHEQ: case TOK_PERCENTEQ: case TOK_EQEQ: case TOK_NE:
        case TOK_LT: case TOK_LE: case TOK_GT: case TOK_GE: case TOK_ANDAND: case TOK_OROR: case TOK_PIPE:
            return "\033[1;31m";
        default: return "\033[1;34m";
    }
}

void grove_dump_tokens(const GroveVec *tokens, const char *path, bool color) {
    if (color) printf("\033[1;95mtokens\033[0m \033[1;37m%s\033[0m\n\n", path ? path : "<input>");
    else printf("tokens %s\n\n", path ? path : "<input>");
    for (size_t i = 0; i < tokens->len; ++i) {
        GroveToken *token = tokens->items[i];
        const char *klass = grove_token_dump_class(token->kind);
        if (color) printf("\033[2;37m%4u:%-3u\033[0m  ", token->span.line, token->span.col);
        else printf("%4u:%-3u  ", token->span.line, token->span.col);
        if (color) printf("%s%-10s\033[0m  ", grove_token_dump_color(token->kind), klass);
        else printf("%-10s  ", klass);
        if (token->kind == TOK_EOF) {
            if (color) puts("\033[2;37m<eof>\033[0m"); else puts("<eof>");
        } else if (color) {
            printf("\033[1;37m%.*s\033[0m\n", (int)token->text.len, token->text.data);
        } else {
            printf("%.*s\n", (int)token->text.len, token->text.data);
        }
    }
}


static void grove_raw_write_escaped(GroveStr text) {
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

void grove_dump_tokens_raw(const GroveVec *tokens) {
    if (!tokens) return;
    for (size_t i = 0; i < tokens->len; ++i) {
        GroveToken *token = tokens->items[i];
        if (!token) continue;
        /* token<TAB>line<TAB>column<TAB>class<TAB>kind<TAB>escaped text */
        printf("token\t%u\t%u\t%s\t%s\t", token->span.line, token->span.col,
               grove_token_dump_class(token->kind), grove_token_name(token->kind));
        if (token->kind == TOK_EOF) fputs("<eof>", stdout);
        else grove_raw_write_escaped(token->text);
        fputc('\n', stdout);
    }
}

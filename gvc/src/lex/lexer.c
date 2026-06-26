#include <grove/lex/lexer.h>
#include <grove/diag/diag.h>
#include <grove/driver/session.h>
#include <grove/support/arena.h>

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct LexState {
    GroveCompiler *c;
    GroveSource *src;
    const char *p;
    size_t off;
    unsigned line;
    unsigned col;
    GroveVec *out;
} LexState;

static GroveSpan span_at(LexState *l, size_t start, size_t end, unsigned line, unsigned col) {
    GroveSpan s = {
        .path = l->src->path,
        .src = l->src->text,
        .start = start,
        .end = end,
        .line = line,
        .col = col,
        .file_id = 0,
    };
    return s;
}

static char peek(LexState *l) { return l->src->text[l->off]; }
static char peek2(LexState *l) { return l->src->text[l->off + 1]; }

static char bump(LexState *l) {
    char c = l->src->text[l->off++];
    if (c == '\n') { l->line++; l->col = 1; }
    else l->col++;
    return c;
}

static void add_tok(LexState *l, GroveTokenKind kind, size_t start, size_t end, unsigned line, unsigned col) {
    GroveToken *t = grove_arena_alloc(&l->c->arena, sizeof(GroveToken), _Alignof(GroveToken));
    t->kind = kind;
    t->text.data = l->src->text + start;
    t->text.len = end - start;
    t->span = span_at(l, start, end, line, col);
    grove_vec_push(l->out, t);
}

static bool is_ident_start(int c) { return isalpha(c) || c == '_'; }
static bool is_ident_continue(int c) { return isalnum(c) || c == '_'; }

static GroveTokenKind keyword(const char *s, size_t n) {
    if (n == 1 && s[0] == '_') return TOK_UNDERSCORE;
    if (n == 2 && memcmp(s, "as", 2) == 0) return TOK_KW_AS;
    if (n == 2 && memcmp(s, "in", 2) == 0) return TOK_KW_IN;
    if (n == 2 && memcmp(s, "if", 2) == 0) return TOK_KW_IF;
    if (n == 2 && memcmp(s, "or", 2) == 0) return TOK_KW_OR;
    if (n == 3 && memcmp(s, "not", 3) == 0) return TOK_KW_NOT;
    if (n == 3 && memcmp(s, "and", 3) == 0) return TOK_KW_AND;
    if (n == 3 && memcmp(s, "use", 3) == 0) return TOK_KW_USE;
    if (n == 3 && memcmp(s, "fun", 3) == 0) return TOK_KW_FUN;
    if (n == 6 && memcmp(s, "inline", 6) == 0) return TOK_KW_INLINE;
    if (n == 5 && memcmp(s, "macro", 5) == 0) return TOK_KW_MACRO;
    if (n == 5 && memcmp(s, "trait", 5) == 0) return TOK_KW_TRAIT;
    if (n == 3 && memcmp(s, "for", 3) == 0) return TOK_KW_FOR;
    if (n == 3 && memcmp(s, "var", 3) == 0) return TOK_KW_VAR;
    if (n == 3 && memcmp(s, "pub", 3) == 0) return TOK_KW_PUB;
    if (n == 4 && memcmp(s, "data", 4) == 0) return TOK_KW_DATA;
    if (n == 4 && memcmp(s, "enum", 4) == 0) return TOK_KW_ENUM;
    if (n == 4 && memcmp(s, "type", 4) == 0) return TOK_KW_TYPE;
    if (n == 4 && memcmp(s, "else", 4) == 0) return TOK_KW_ELSE;
    if (n == 4 && memcmp(s, "true", 4) == 0) return TOK_KW_TRUE;
    if (n == 4 && memcmp(s, "self", 4) == 0) return TOK_KW_SELF;
    if (n == 5 && memcmp(s, "const", 5) == 0) return TOK_KW_CONST;
    if (n == 5 && memcmp(s, "false", 5) == 0) return TOK_KW_FALSE;
    if (n == 5 && memcmp(s, "match", 5) == 0) return TOK_KW_MATCH;
    if (n == 4 && memcmp(s, "when", 4) == 0) return TOK_KW_WHEN;
    if (n == 5 && memcmp(s, "defer", 5) == 0) return TOK_KW_DEFER;
    if (n == 6 && memcmp(s, "delete", 6) == 0) return TOK_KW_DELETE;
    if (n == 4 && memcmp(s, "impl", 4) == 0) return TOK_KW_IMPL;
    if (n == 6 && memcmp(s, "export", 6) == 0) return TOK_KW_EXPORT;
    if (n == 6 && memcmp(s, "extern", 6) == 0) return TOK_KW_EXTERN;
    if (n == 5 && memcmp(s, "break", 5) == 0) return TOK_KW_BREAK;
    if (n == 8 && memcmp(s, "continue", 8) == 0) return TOK_KW_CONTINUE;
    if (n == 6 && memcmp(s, "return", 6) == 0) return TOK_KW_RETURN;
    if (n == 6 && memcmp(s, "struct", 6) == 0) return TOK_KW_STRUCT;
    return TOK_IDENT;
}

static void lex_number(LexState *l) {
    size_t start = l->off;
    unsigned line = l->line, col = l->col;
    bool is_float = false;
    /* A digit immediately following a member-access dot is a tuple field
       token, not the integer part of a second decimal literal.  This keeps
       `pair.0.1` lexed as `pair . 0 . 1` while ordinary `0.1` remains a
       floating literal. */
    bool after_member_dot = start != 0 && l->src->text[start - 1] == '.';
    while (isdigit((unsigned char)peek(l)) || peek(l) == '_') bump(l);
    if (!after_member_dot && peek(l) == '.' && peek2(l) != '.') {
        is_float = true;
        bump(l);
        while (isdigit((unsigned char)peek(l)) || peek(l) == '_') bump(l);
    }
    if (peek(l) == 'f') { is_float = true; bump(l); }
    GroveToken *t = grove_arena_alloc(&l->c->arena, sizeof(GroveToken), _Alignof(GroveToken));
    t->kind = is_float ? TOK_FLOAT : TOK_INT;
    t->text.data = l->src->text + start;
    t->text.len = l->off - start;
    t->span = span_at(l, start, l->off, line, col);
    char *tmp = grove_arena_strndup(&l->c->arena, t->text.data, t->text.len);
    char *w = tmp;
    for (char *r = tmp; *r; ++r) if (*r != '_') *w++ = *r;
    *w = 0;
    if (is_float) t->float_value = strtod(tmp, NULL);
    else t->int_value = strtoull(tmp, NULL, 0);
    grove_vec_push(l->out, t);
}

static void lex_string(LexState *l) {
    size_t start = l->off;
    unsigned line = l->line, col = l->col;
    bump(l);
    while (peek(l) && peek(l) != '"') {
        if (peek(l) == '\\') {
            bump(l);
            if (peek(l)) bump(l);
        } else {
            bump(l);
        }
    }
    if (!peek(l)) {
        grove_diag(l->c, GROVE_DIAG_ERROR, "E001", span_at(l, start, l->off, line, col), "string literal opened here", "unterminated string literal");
        add_tok(l, TOK_STRING, start, l->off, line, col);
        return;
    }
    bump(l);
    add_tok(l, TOK_STRING, start, l->off, line, col);
}


void grove_lex(GroveCompiler *c, GroveSource *src, GroveVec *out_tokens) {
    LexState l = { c, src, src->text, 0, 1, 1, out_tokens };
    while (peek(&l)) {
        char ch = peek(&l);
        if (isspace((unsigned char)ch)) { bump(&l); continue; }
        if (ch == '/' && peek2(&l) == '/') {
            while (peek(&l) && peek(&l) != '\n') bump(&l);
            continue;
        }
        if (ch == '/' && peek2(&l) == '*') {
            size_t start = l.off;
            unsigned line = l.line, col = l.col;
            bump(&l); bump(&l);
            int depth = 1;
            while (peek(&l) && depth > 0) {
                if (peek(&l) == '/' && peek2(&l) == '*') { bump(&l); bump(&l); depth++; }
                else if (peek(&l) == '*' && peek2(&l) == '/') { bump(&l); bump(&l); depth--; }
                else bump(&l);
            }
            if (depth) grove_diag(c, GROVE_DIAG_ERROR, "E002", span_at(&l, start, l.off, line, col), "block comment opened here", "unterminated block comment");
            continue;
        }
        if (is_ident_start((unsigned char)ch)) {
            size_t start = l.off;
            unsigned line = l.line, col = l.col;
            while (is_ident_continue((unsigned char)peek(&l))) bump(&l);
            GroveTokenKind k = keyword(src->text + start, l.off - start);
            add_tok(&l, k, start, l.off, line, col);
            continue;
        }
        if (isdigit((unsigned char)ch)) { lex_number(&l); continue; }
        if (ch == '"') { lex_string(&l); continue; }
        size_t start = l.off;
        unsigned line = l.line, col = l.col;
        switch (ch) {
            case '@': bump(&l); add_tok(&l, TOK_ATTR, start, l.off, line, col); break;
            case '#': bump(&l); add_tok(&l, TOK_HASH, start, l.off, line, col); break;
            case '$': bump(&l); add_tok(&l, TOK_DOLLAR, start, l.off, line, col); break;
            case '?': bump(&l); add_tok(&l, TOK_QUESTION, start, l.off, line, col); break;
            case '(': bump(&l); add_tok(&l, TOK_LPAREN, start, l.off, line, col); break;
            case ')': bump(&l); add_tok(&l, TOK_RPAREN, start, l.off, line, col); break;
            case '{': bump(&l); add_tok(&l, TOK_LBRACE, start, l.off, line, col); break;
            case '}': bump(&l); add_tok(&l, TOK_RBRACE, start, l.off, line, col); break;
            case '[': bump(&l); add_tok(&l, TOK_LBRACKET, start, l.off, line, col); break;
            case ']': bump(&l); add_tok(&l, TOK_RBRACKET, start, l.off, line, col); break;
            case ',': bump(&l); add_tok(&l, TOK_COMMA, start, l.off, line, col); break;
            case ';': bump(&l); add_tok(&l, TOK_SEMI, start, l.off, line, col); break;
            case '.':
                bump(&l);
                if (peek(&l)=='.') {
                    bump(&l);
                    if (peek(&l)=='.') { bump(&l); add_tok(&l,TOK_ELLIPSIS,start,l.off,line,col); }
                    else if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_DOTDOTEQ,start,l.off,line,col); }
                    else add_tok(&l,TOK_DOTDOT,start,l.off,line,col);
                } else add_tok(&l,TOK_DOT,start,l.off,line,col);
                break;
            case ':': bump(&l); add_tok(&l, TOK_COLON, start, l.off, line, col); break;
            case '+': bump(&l); if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_PLUSEQ,start,l.off,line,col); } else add_tok(&l, TOK_PLUS, start, l.off, line, col); break;
            case '-': bump(&l); if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_MINUSEQ,start,l.off,line,col); } else if (peek(&l)=='>') { bump(&l); add_tok(&l,TOK_ARROW,start,l.off,line,col);} else add_tok(&l,TOK_MINUS,start,l.off,line,col); break;
            case '*': bump(&l); if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_STAREQ,start,l.off,line,col); } else add_tok(&l, TOK_STAR, start, l.off, line, col); break;
            case '/': bump(&l); if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_SLASHEQ,start,l.off,line,col); } else add_tok(&l, TOK_SLASH, start, l.off, line, col); break;
            case '%': bump(&l); if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_PERCENTEQ,start,l.off,line,col); } else add_tok(&l, TOK_PERCENT, start, l.off, line, col); break;
            case '^': bump(&l); add_tok(&l, TOK_CARET, start, l.off, line, col); break;
            case '&': bump(&l); if (peek(&l)=='&') { bump(&l); add_tok(&l,TOK_ANDAND,start,l.off,line,col); } else add_tok(&l,TOK_AMP,start,l.off,line,col); break;
            case '|': bump(&l); if (peek(&l)=='|') { bump(&l); add_tok(&l,TOK_OROR,start,l.off,line,col); } else add_tok(&l,TOK_PIPE,start,l.off,line,col); break;
            case '!': bump(&l); if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_NE,start,l.off,line,col); } else add_tok(&l,TOK_BANG,start,l.off,line,col); break;
            case '=': bump(&l); if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_EQEQ,start,l.off,line,col);} else if (peek(&l)=='>') { bump(&l); add_tok(&l,TOK_FATARROW,start,l.off,line,col);} else add_tok(&l,TOK_EQ,start,l.off,line,col); break;
            case '<': bump(&l); if (peek(&l)=='<') { bump(&l); add_tok(&l,TOK_SHL,start,l.off,line,col); } else if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_LE,start,l.off,line,col);} else add_tok(&l,TOK_LT,start,l.off,line,col); break;
            case '>': bump(&l); if (peek(&l)=='>') { bump(&l); add_tok(&l,TOK_SHR,start,l.off,line,col); } else if (peek(&l)=='=') { bump(&l); add_tok(&l,TOK_GE,start,l.off,line,col);} else add_tok(&l,TOK_GT,start,l.off,line,col); break;
            default:
                bump(&l);
                grove_diag(c, GROVE_DIAG_ERROR, "E004", span_at(&l, start, l.off, line, col), "remove this byte or escape it inside a string", "unexpected character '%c'", ch);
                break;
        }
    }
    add_tok(&l, TOK_EOF, l.off, l.off, l.line, l.col);
}

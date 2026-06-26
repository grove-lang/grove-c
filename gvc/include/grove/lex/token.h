#ifndef GROVE_LEX_TOKEN_H
#define GROVE_LEX_TOKEN_H

#include <grove/source/span.h>
#include <grove/support/str.h>
#include <grove/support/vec.h>

typedef enum GroveTokenKind {
    TOK_EOF = 0,
    TOK_IDENT,
    TOK_INT,
    TOK_FLOAT,
    TOK_STRING,
    TOK_KW_USE,
    TOK_KW_FUN,
    TOK_KW_INLINE,
    TOK_KW_MACRO,
    TOK_KW_STRUCT,
    TOK_KW_DATA,
    TOK_KW_TYPE,
    TOK_KW_TRAIT,
    TOK_KW_IMPL,
    TOK_KW_ENUM,
    TOK_KW_VAR,
    TOK_KW_CONST,
    TOK_KW_PUB,
    TOK_KW_EXPORT,
    TOK_KW_EXTERN,
    TOK_KW_RETURN,
    TOK_KW_BREAK,
    TOK_KW_CONTINUE,
    TOK_KW_IF,
    TOK_KW_ELSE,
    TOK_KW_FOR,
    TOK_KW_IN,
    TOK_KW_MATCH,
    TOK_KW_WHEN,
    TOK_KW_DELETE,
    TOK_KW_DEFER,
    TOK_KW_TRUE,
    TOK_KW_FALSE,
    TOK_KW_AS,
    TOK_KW_SELF,
    TOK_KW_NOT,
    TOK_KW_AND,
    TOK_KW_OR,
    TOK_ATTR,
    TOK_HASH,
    TOK_DOLLAR,
    TOK_LPAREN, TOK_RPAREN,
    TOK_LBRACE, TOK_RBRACE,
    TOK_LBRACKET, TOK_RBRACKET,
    TOK_COMMA, TOK_SEMI,
    TOK_DOT, TOK_DOTDOT, TOK_DOTDOTEQ, TOK_ELLIPSIS,
    TOK_COLON,
    TOK_ARROW,
    TOK_FATARROW,
    TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH, TOK_PERCENT,
    TOK_CARET, TOK_SHL, TOK_SHR,
    TOK_AMP,
    TOK_BANG, TOK_QUESTION,
    TOK_EQ, TOK_PLUSEQ, TOK_MINUSEQ, TOK_STAREQ, TOK_SLASHEQ, TOK_PERCENTEQ, TOK_EQEQ,
    TOK_NE,
    TOK_LT, TOK_LE,
    TOK_GT, TOK_GE,
    TOK_ANDAND, TOK_OROR, TOK_PIPE,
    TOK_UNDERSCORE,
} GroveTokenKind;

typedef struct GroveToken {
    GroveTokenKind kind;
    GroveStr text;
    GroveSpan span;
    uint64_t int_value;
    double float_value;
} GroveToken;

const char *grove_token_name(GroveTokenKind kind);
const char *grove_token_dump_class(GroveTokenKind kind);
void grove_dump_tokens(const GroveVec *tokens, const char *path, bool color);
/* Stable, tab-delimited protocol used by `gvc tokens`. No headings, colors,
   terminal formatting, or source-path-dependent decoration. */
void grove_dump_tokens_raw(const GroveVec *tokens);

#endif

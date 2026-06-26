#ifndef GROVE_FMT_INTERNAL_H
#define GROVE_FMT_INTERNAL_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L

#include <grove/driver/session.h>
#include <grove/fmt/fmt.h>
#include <grove/source/file.h>
#include <grove/support/path.h>
#include <grove/support/fs.h>
#include <grove/support/vec.h>

#include <ctype.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef enum GroveFmtTokenKind {
    GROVE_FMT_WORD,
    GROVE_FMT_NUMBER,
    GROVE_FMT_STRING,
    GROVE_FMT_LINE_COMMENT,
    GROVE_FMT_BLOCK_COMMENT,
    GROVE_FMT_OPERATOR,
    GROVE_FMT_PUNCT,
} GroveFmtTokenKind;

typedef struct GroveFmtToken {
    const char *text;
    size_t len;
    GroveFmtTokenKind kind;
    bool space_before;
    unsigned newlines_before;
    size_t matching;
} GroveFmtToken;

typedef struct GroveFmtTokens {
    GroveFmtToken *items;
    size_t len;
    size_t cap;
} GroveFmtTokens;

typedef struct GroveFmtWriter {
    char *data;
    size_t len;
    size_t cap;
    int indent;
    bool line_start;
} GroveFmtWriter;

typedef struct GroveFmtBrace {
    bool inline_layout;
    bool declaration_body;
    bool import_selector;
} GroveFmtBrace;

void tokens_dispose(GroveFmtTokens *tokens);
void tokens_push(GroveFmtTokens *tokens, GroveFmtToken token);
bool fmt_ident_start(unsigned char ch);
bool fmt_ident_continue(unsigned char ch);
bool fmt_is_punct(char ch);
bool fmt_is_op_char(char ch);
void tokenize(const char *input, size_t input_len, GroveFmtTokens *tokens);
bool tok_eq(const GroveFmtToken *token, const char *text);
bool is_wordlike(const GroveFmtToken *token);
bool is_opening(const GroveFmtToken *token);
void find_brace_pairs(GroveFmtTokens *tokens);

bool word_is_control(const GroveFmtToken *token);
bool use_path_context(const GroveFmtTokens *tokens, size_t index);
bool brace_follows_control(const GroveFmtTokens *tokens, size_t open);
bool brace_is_declaration_body(const GroveFmtTokens *tokens, size_t open);
bool brace_is_import_selector(const GroveFmtTokens *tokens, size_t open);
bool brace_is_inline(const GroveFmtTokens *tokens, size_t open);
bool angle_is_generic_open(const GroveFmtTokens *tokens, size_t open);
unsigned generic_close_token_count(const GroveFmtToken *token);
bool angle_is_generic_close(const GroveFmtTokens *tokens, size_t close);
bool question_is_postfix(const GroveFmtTokens *tokens, size_t index);
bool token_is_binary_operator(const GroveFmtToken *token);
bool operator_is_unary(const GroveFmtToken *previous, const GroveFmtToken *token);
bool colon_is_path(const GroveFmtTokens *tokens, size_t index, unsigned ternary_pending);
bool brace_stack_inline(const GroveFmtBrace *stack, size_t depth);
bool next_is_else_like(const GroveFmtTokens *tokens, size_t index);
bool can_keep_source_newline(const GroveFmtToken *current, const GroveFmtToken *previous, bool inline_layout, unsigned parens, unsigned brackets);

void writer_init(GroveFmtWriter *writer, size_t capacity);
void writer_dispose(GroveFmtWriter *writer);
void writer_reserve(GroveFmtWriter *writer, size_t additional);
void writer_indent(GroveFmtWriter *writer);
void writer_text(GroveFmtWriter *writer, const char *text, size_t len);
void writer_char(GroveFmtWriter *writer, char ch);
void writer_trim_space(GroveFmtWriter *writer);
void writer_space(GroveFmtWriter *writer);
void writer_newline(GroveFmtWriter *writer);

bool grove_fmt_scan_line_braces(const char *line, size_t length, bool *block_comment, int *depth);
int grove_fmt_leading_close_braces(const char *line, size_t length);
bool grove_fmt_format_source_file(GroveCompiler *compiler, const char *path);
bool grove_fmt_write_line(FILE *out, const char *line, size_t length, int depth);

#endif

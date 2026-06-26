/* Formatter implementation module. */
#include "fmt_internal.h"

void tokens_dispose(GroveFmtTokens *tokens) {
    free(tokens->items);
    *tokens = (GroveFmtTokens){0};
}

void tokens_push(GroveFmtTokens *tokens, GroveFmtToken token) {
    if (tokens->len == tokens->cap) {
        size_t cap = tokens->cap ? tokens->cap * 2 : 128;
        GroveFmtToken *next = realloc(tokens->items, cap * sizeof(*next));
        if (!next) abort();
        tokens->items = next;
        tokens->cap = cap;
    }
    tokens->items[tokens->len++] = token;
}

bool fmt_ident_start(unsigned char ch) { return isalpha(ch) || ch == '_'; }

bool fmt_ident_continue(unsigned char ch) { return isalnum(ch) || ch == '_'; }

bool fmt_is_punct(char ch) { return strchr("(){}[],:;.", ch) != NULL; }

bool fmt_is_op_char(char ch) { return strchr("+-*/%=!<>&|?~^", ch) != NULL; }

void tokenize(const char *input, size_t input_len, GroveFmtTokens *tokens) {
    size_t at = 0;
    bool saw_space = false;
    unsigned newlines = 0;
    while (at < input_len) {
        unsigned char ch = (unsigned char)input[at];
        if (ch == ' ' || ch == '\t' || ch == '\v' || ch == '\f') { saw_space = true; ++at; continue; }
        if (ch == '\r' || ch == '\n') {
            ++newlines;
            saw_space = true;
            if (ch == '\r' && at + 1 < input_len && input[at + 1] == '\n') ++at;
            ++at;
            continue;
        }

        size_t start = at;
        GroveFmtTokenKind kind = GROVE_FMT_OPERATOR;
        if (ch == '/' && at + 1 < input_len && input[at + 1] == '/') {
            kind = GROVE_FMT_LINE_COMMENT;
            at += 2;
            while (at < input_len && input[at] != '\r' && input[at] != '\n') ++at;
        } else if (ch == '/' && at + 1 < input_len && input[at + 1] == '*') {
            kind = GROVE_FMT_BLOCK_COMMENT;
            at += 2;
            while (at < input_len) {
                if (input[at] == '*' && at + 1 < input_len && input[at + 1] == '/') { at += 2; break; }
                ++at;
            }
        } else if (ch == '"') {
            kind = GROVE_FMT_STRING;
            ++at;
            bool escaped = false;
            while (at < input_len) {
                char current = input[at++];
                if (!escaped && current == '"') break;
                if (!escaped && current == '\\') escaped = true;
                else escaped = false;
            }
        } else if (fmt_ident_start(ch)) {
            kind = GROVE_FMT_WORD;
            ++at;
            while (at < input_len && fmt_ident_continue((unsigned char)input[at])) ++at;
        } else if (isdigit(ch)) {
            kind = GROVE_FMT_NUMBER;
            ++at;
            while (at < input_len && (isalnum((unsigned char)input[at]) || input[at] == '_')) ++at;
        } else if (fmt_is_punct((char)ch)) {
            kind = GROVE_FMT_PUNCT;
            ++at;
        } else if (fmt_is_op_char((char)ch)) {
            kind = GROVE_FMT_OPERATOR;
            ++at;
            while (at < input_len && fmt_is_op_char(input[at]) && at - start < 3) ++at;
        } else {
            kind = GROVE_FMT_PUNCT;
            ++at;
        }
        tokens_push(tokens, (GroveFmtToken){
            .text = input + start,
            .len = at - start,
            .kind = kind,
            .space_before = saw_space,
            .newlines_before = newlines,
            .matching = SIZE_MAX,
        });
        saw_space = false;
        newlines = 0;
    }
}

bool tok_eq(const GroveFmtToken *token, const char *text) {
    size_t len = strlen(text);
    return token && token->len == len && memcmp(token->text, text, len) == 0;
}

bool is_wordlike(const GroveFmtToken *token) {
    return token && (token->kind == GROVE_FMT_WORD || token->kind == GROVE_FMT_NUMBER || token->kind == GROVE_FMT_STRING);
}

bool is_opening(const GroveFmtToken *token) {
    return tok_eq(token, "(") || tok_eq(token, "[") || tok_eq(token, "{");
}

void find_brace_pairs(GroveFmtTokens *tokens) {
    size_t stack[1024];
    size_t depth = 0;
    for (size_t i = 0; i < tokens->len; ++i) {
        GroveFmtToken *token = &tokens->items[i];
        if (tok_eq(token, "{")) {
            if (depth < sizeof(stack) / sizeof(stack[0])) stack[depth++] = i;
        } else if (tok_eq(token, "}") && depth) {
            size_t open = stack[--depth];
            tokens->items[open].matching = i;
            token->matching = open;
        }
    }
}

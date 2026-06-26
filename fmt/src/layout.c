#include "fmt_internal.h"

static bool token_starts_upper(const GroveFmtToken *token) {
    return token && token->len && isupper((unsigned char)token->text[0]);
}

bool use_path_context(const GroveFmtTokens *tokens, size_t index) {
    if (!tokens || index == 0 || index >= tokens->len) return false;
    size_t begin = index;
    while (begin > 0) {
        const GroveFmtToken *before = &tokens->items[begin - 1];
        if (tokens->items[begin].newlines_before || tok_eq(before, ";") ||
            tok_eq(before, "{") || tok_eq(before, "}")) {
            break;
        }
        --begin;
    }
    return begin < tokens->len && tok_eq(&tokens->items[begin], "use");
}

unsigned generic_close_token_count(const GroveFmtToken *token) {
    if (!token || token->kind != GROVE_FMT_OPERATOR) return 0;
    if (tok_eq(token, ">")) return 1;
    if (tok_eq(token, ">>")) return 2;
    if (tok_eq(token, ">>>")) return 3;
    return 0;
}

static bool generic_close_after(const GroveFmtTokens *tokens, size_t open, size_t *out_close) {
    if (!tokens || open >= tokens->len || !tok_eq(&tokens->items[open], "<")) return false;
    unsigned depth = 0;
    bool saw_payload = false;

    for (size_t i = open; i < tokens->len; ++i) {
        const GroveFmtToken *token = &tokens->items[i];
        if (tok_eq(token, "<")) {
            ++depth;
            continue;
        }
        unsigned closes = generic_close_token_count(token);
        if (closes) {
            if (!depth) return false;
            /* A lexer token such as `>>` can close this generic and one of
               its ancestors at once. For this opener, consuming its own
               closing angle is sufficient; the remaining angle belongs to
               the surrounding type. */
            depth = closes >= depth ? 0 : depth - closes;
            if (!depth) {
                if (out_close) *out_close = i;
                return saw_payload;
            }
            continue;
        }
        if (!depth) return false;
        if (tok_eq(token, "{") || tok_eq(token, "}") || tok_eq(token, ";") ||
            tok_eq(token, "=") || tok_eq(token, "?") || tok_eq(token, "=>")) {
            return false;
        }
        if (is_wordlike(token)) saw_payload = true;
    }
    return false;
}

bool word_is_control(const GroveFmtToken *token) {
    return tok_eq(token, "fun") || tok_eq(token, "if") || tok_eq(token, "else") ||
           tok_eq(token, "for") || tok_eq(token, "match") || tok_eq(token, "struct") ||
           tok_eq(token, "data") || tok_eq(token, "enum") || tok_eq(token, "trait") ||
           tok_eq(token, "impl") || tok_eq(token, "while") || tok_eq(token, "loop");
}

bool brace_follows_control(const GroveFmtTokens *tokens, size_t open) {
    if (!tokens || open == 0) return false;
    for (size_t i = open; i-- > 0;) {
        const GroveFmtToken *token = &tokens->items[i];
        if (i + 1 < open && tokens->items[i + 1].newlines_before) break;
        if (tok_eq(token, ";") || tok_eq(token, "{") || tok_eq(token, "}")) break;
        if (word_is_control(token)) return true;
    }
    return false;
}

bool brace_is_declaration_body(const GroveFmtTokens *tokens, size_t open) {
    if (!tokens || open == 0) return false;
    for (size_t i = open; i-- > 0;) {
        const GroveFmtToken *token = &tokens->items[i];
        if (i + 1 < open && tokens->items[i + 1].newlines_before) break;
        if (tok_eq(token, ";") || tok_eq(token, "{") || tok_eq(token, "}")) break;
        if (tok_eq(token, "struct") || tok_eq(token, "data") || tok_eq(token, "enum") ||
            tok_eq(token, "trait") || tok_eq(token, "impl")) {
            return true;
        }
    }
    return false;
}

bool brace_is_import_selector(const GroveFmtTokens *tokens, size_t open) {
    if (!tokens || open == 0 || open >= tokens->len) return false;
    if (!tok_eq(&tokens->items[open - 1], ".")) return false;
    if (!use_path_context(tokens, open)) return false;

    size_t close = tokens->items[open].matching;
    if (close == SIZE_MAX || close <= open || close - open > 64) return false;
    for (size_t i = open + 1; i < close; ++i) {
        const GroveFmtToken *token = &tokens->items[i];
        if (token->newlines_before || tok_eq(token, "{") || tok_eq(token, "}") || tok_eq(token, ";")) {
            return false;
        }
    }
    return true;
}

bool brace_is_inline(const GroveFmtTokens *tokens, size_t open) {
    if (!tokens || open >= tokens->len) return false;
    if (brace_is_import_selector(tokens, open)) return true;

    const GroveFmtToken *opening = &tokens->items[open];
    size_t close = opening->matching;
    if (close == SIZE_MAX || close <= open + 1 || close - open > 48) return false;
    if (open == 0 || !is_wordlike(&tokens->items[open - 1])) return false;
    if (word_is_control(&tokens->items[open - 1]) || brace_follows_control(tokens, open)) return false;
    for (size_t i = open + 1; i < close; ++i) {
        const GroveFmtToken *token = &tokens->items[i];
        if (token->newlines_before || tok_eq(token, ";") || tok_eq(token, "{") || tok_eq(token, "}")) return false;
        if (tok_eq(token, "return") || tok_eq(token, "var") || tok_eq(token, "const") ||
            tok_eq(token, "if") || tok_eq(token, "for") || tok_eq(token, "match") || tok_eq(token, "fun")) return false;
    }
    return true;
}

bool angle_is_generic_open(const GroveFmtTokens *tokens, size_t open) {
    if (!tokens || open == 0 || open >= tokens->len || !tok_eq(&tokens->items[open], "<")) return false;
    const GroveFmtToken *previous = &tokens->items[open - 1];
    if (!(is_wordlike(previous) || tok_eq(previous, ">"))) return false;
    if (tok_eq(previous, "if") || tok_eq(previous, "while") || tok_eq(previous, "for") ||
        tok_eq(previous, "match") || tok_eq(previous, "return")) {
        return false;
    }

    size_t close = SIZE_MAX;
    if (!generic_close_after(tokens, open, &close)) return false;
    const GroveFmtToken *next = close + 1 < tokens->len ? &tokens->items[close + 1] : NULL;
    if (!next || next->newlines_before) return true;
    if (tok_eq(next, "(") || tok_eq(next, ")") || tok_eq(next, "]") || tok_eq(next, ",") ||
        tok_eq(next, "{") || tok_eq(next, "}") || tok_eq(next, ";") || tok_eq(next, ":") ||
        tok_eq(next, ".") || tok_eq(next, "=>") || tok_eq(next, "->") || tok_eq(next, "=") ||
        tok_eq(next, "for")) {
        return true;
    }
    /* `impl<T> Trait for Type` is the one generic form followed by a word. */
    return tok_eq(previous, "impl") && is_wordlike(next);
}

bool angle_is_generic_close(const GroveFmtTokens *tokens, size_t close) {
    if (!tokens || close == 0 || close >= tokens->len || !generic_close_token_count(&tokens->items[close])) return false;
    for (size_t open = close; open-- > 0;) {
        if (!tok_eq(&tokens->items[open], "<") || !angle_is_generic_open(tokens, open)) continue;
        size_t matched = SIZE_MAX;
        if (generic_close_after(tokens, open, &matched) && matched == close) return true;
    }
    return false;
}

bool question_is_postfix(const GroveFmtTokens *tokens, size_t index) {
    if (!tokens || index >= tokens->len || !tok_eq(&tokens->items[index], "?")) return false;
    const GroveFmtToken *next = index + 1 < tokens->len ? &tokens->items[index + 1] : NULL;
    if (!next || next->newlines_before) return true;
    return tok_eq(next, ";") || tok_eq(next, ",") || tok_eq(next, ")") || tok_eq(next, "]") ||
           tok_eq(next, "}") || tok_eq(next, "=>");
}

bool token_is_binary_operator(const GroveFmtToken *token) {
    if (!token || token->kind != GROVE_FMT_OPERATOR) return false;
    return !tok_eq(token, "!") && !tok_eq(token, "~") && !tok_eq(token, "&") && !tok_eq(token, "*") &&
           !tok_eq(token, "+") && !tok_eq(token, "-");
}

bool operator_is_unary(const GroveFmtToken *previous, const GroveFmtToken *token) {
    if (!token || token->kind != GROVE_FMT_OPERATOR) return false;
    if (!(tok_eq(token, "!") || tok_eq(token, "~") || tok_eq(token, "&") || tok_eq(token, "*") || tok_eq(token, "+") || tok_eq(token, "-"))) return false;
    return !previous || previous->kind == GROVE_FMT_OPERATOR || is_opening(previous) || tok_eq(previous, ",") || tok_eq(previous, ":") || tok_eq(previous, "=") || tok_eq(previous, "return");
}

bool colon_is_path(const GroveFmtTokens *tokens, size_t index, unsigned ternary_pending) {
    if (!tokens || index == 0 || index + 1 >= tokens->len || ternary_pending) return false;
    const GroveFmtToken *previous = &tokens->items[index - 1];
    const GroveFmtToken *next = &tokens->items[index + 1];
    if (!is_wordlike(previous) || !is_wordlike(next)) return false;
    if (next->kind == GROVE_FMT_NUMBER || next->kind == GROVE_FMT_STRING) return false;
    if (use_path_context(tokens, index)) return true;
    if (token_starts_upper(previous)) return true;
    /* `binding: Type` is an annotation even when the original source omitted
       its optional whitespace. Static paths have an upper-case receiver. */
    if (token_starts_upper(next)) return false;
    /* A lowercase namespace path has no type information at formatting time.
       Preserve the deliberate compact spelling without depending on names. */
    if (!next->space_before) return true;
    return false;
}

bool brace_stack_inline(const GroveFmtBrace *stack, size_t depth) {
    return depth && stack[depth - 1].inline_layout;
}

bool next_is_else_like(const GroveFmtTokens *tokens, size_t index) {
    if (!tokens || index + 1 >= tokens->len) return false;
    const GroveFmtToken *next = &tokens->items[index + 1];
    return tok_eq(next, "else") || tok_eq(next, "catch") || tok_eq(next, "finally");
}

bool can_keep_source_newline(const GroveFmtToken *current, const GroveFmtToken *previous,
                             bool inline_layout, unsigned parens, unsigned brackets) {
    if (!current || !current->newlines_before || inline_layout || parens || brackets) return false;
    if (!previous || is_opening(previous) || tok_eq(previous, ",") || tok_eq(previous, ";")) return false;
    if (tok_eq(current, "else") && tok_eq(previous, "}")) return false;
    return true;
}

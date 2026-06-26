#include "fmt_internal.h"

/* writer_newline intentionally coalesces repeated calls. Preserve an explicit
   source blank line through this separate operation instead of changing the
   writer's invariant for every caller. */
static void writer_blank_line(GroveFmtWriter *writer) {
    writer_newline(writer);
    if (!writer->len || writer->data[writer->len - 1] != '\n') return;
    writer_reserve(writer, 1);
    writer->data[writer->len++] = '\n';
    writer->line_start = true;
}

char *grove_fmt_format_text(const char *input, size_t input_len, size_t *out_len) {
    if (!input) return NULL;
    GroveFmtTokens tokens = {0};
    tokenize(input, input_len, &tokens);
    find_brace_pairs(&tokens);

    GroveFmtWriter writer;
    writer_init(&writer, input_len * 2 + 128);
    GroveFmtBrace braces[512] = {0};
    size_t brace_depth = 0;
    unsigned parens = 0, attribute_parens = 0, brackets = 0, generics = 0, ternary_pending = 0;
    const GroveFmtToken *previous = NULL;

    for (size_t i = 0; i < tokens.len; ++i) {
        const GroveFmtToken *token = &tokens.items[i];
        const GroveFmtToken *next = i + 1 < tokens.len ? &tokens.items[i + 1] : NULL;
        bool inline_layout = brace_stack_inline(braces, brace_depth);

        if (can_keep_source_newline(token, previous, inline_layout, parens, brackets)) {
            writer_newline(&writer);
            if (token->newlines_before > 1) writer_blank_line(&writer);
        }

        if (token->kind == GROVE_FMT_LINE_COMMENT) {
            if (!writer.line_start) writer_space(&writer);
            writer_text(&writer, token->text, token->len);
            writer_newline(&writer);
            previous = token;
            continue;
        }
        if (token->kind == GROVE_FMT_BLOCK_COMMENT) {
            if (!writer.line_start) writer_space(&writer);
            writer_text(&writer, token->text, token->len);
            if (memchr(token->text, '\n', token->len)) writer_newline(&writer);
            previous = token;
            continue;
        }

        if (tok_eq(token, "{")) {
            bool import_selector = brace_is_import_selector(&tokens, i);
            bool inline_brace = import_selector || brace_is_inline(&tokens, i);
            if (!import_selector && previous && (is_wordlike(previous) || tok_eq(previous, ")") ||
                tok_eq(previous, "]") || (generic_close_token_count(previous) && angle_is_generic_close(&tokens, i - 1))) ) {
                writer_space(&writer);
            }
            writer_char(&writer, '{');
            if (brace_depth < sizeof(braces) / sizeof(braces[0])) {
                braces[brace_depth++] = (GroveFmtBrace){
                    .inline_layout = inline_brace,
                    .declaration_body = brace_is_declaration_body(&tokens, i),
                    .import_selector = import_selector,
                };
            }
            if (inline_brace && !import_selector) writer_space(&writer);
            else if (!inline_brace) { ++writer.indent; writer_newline(&writer); }
            previous = token;
            continue;
        }

        if (tok_eq(token, "}")) {
            bool inline_brace = brace_depth ? braces[brace_depth - 1].inline_layout : false;
            bool import_selector = brace_depth ? braces[brace_depth - 1].import_selector : false;
            if (brace_depth) --brace_depth;
            if (inline_brace) {
                writer_trim_space(&writer);
                if (!import_selector) writer_space(&writer);
                writer_char(&writer, '}');
                if (next_is_else_like(&tokens, i)) writer_space(&writer);
            } else {
                if (!writer.line_start) writer_newline(&writer);
                if (writer.indent > 0) --writer.indent;
                writer_char(&writer, '}');
                if (next_is_else_like(&tokens, i)) writer_space(&writer);
                else if (!next || (!tok_eq(next, ",") && !tok_eq(next, ";") && !tok_eq(next, ")") && !tok_eq(next, "]") && !tok_eq(next, "}"))) writer_newline(&writer);
            }
            previous = token;
            continue;
        }

        if (tok_eq(token, "(")) {
            if (previous && (tok_eq(previous, "if") || tok_eq(previous, "for") || tok_eq(previous, "match"))) writer_space(&writer);
            writer_char(&writer, '(');
            ++parens;
            /* `@[name(...)]` is compiler contract syntax, not an array
               expression. Keep its named argument list compact and remove a
               source trailing comma before ')', which has no layout value. */
            if (i >= 3 && tok_eq(&tokens.items[i - 1], "protocol") &&
                tok_eq(&tokens.items[i - 2], "[") && tok_eq(&tokens.items[i - 3], "@")) ++attribute_parens;
            previous = token;
            continue;
        }
        if (tok_eq(token, ")")) {
            writer_trim_space(&writer);
            writer_char(&writer, ')');
            if (attribute_parens) --attribute_parens;
            if (parens) --parens;
            previous = token;
            continue;
        }
        if (tok_eq(token, "[")) {
            writer_char(&writer, '[');
            ++brackets;
            previous = token;
            continue;
        }
        if (tok_eq(token, "]")) {
            writer_trim_space(&writer);
            writer_char(&writer, ']');
            if (brackets) --brackets;
            previous = token;
            continue;
        }
        if (tok_eq(token, ".")) {
            writer_trim_space(&writer);
            writer_char(&writer, '.');
            previous = token;
            continue;
        }
        if (tok_eq(token, "<") && angle_is_generic_open(&tokens, i)) {
            writer_trim_space(&writer);
            writer_char(&writer, '<');
            ++generics;
            previous = token;
            continue;
        }
        if (generic_close_token_count(token) && angle_is_generic_close(&tokens, i)) {
            writer_trim_space(&writer);
            writer_text(&writer, token->text, token->len);
            unsigned closes = generic_close_token_count(token);
            generics = closes >= generics ? 0 : generics - closes;
            previous = token;
            continue;
        }
        if (tok_eq(token, ":")) {
            if (ternary_pending) {
                writer_space(&writer);
                writer_char(&writer, ':');
                writer_space(&writer);
                --ternary_pending;
            } else {
                writer_trim_space(&writer);
                writer_char(&writer, ':');
                if (!colon_is_path(&tokens, i, 0)) writer_space(&writer);
            }
            previous = token;
            continue;
        }
        if (tok_eq(token, ",")) {
            /* Canonical compiler-contract spelling has no trailing comma:
               @[protocol("try", branch = branch)].  Do not apply this to
               ordinary tuples, where a trailing comma can be meaningful. */
            if (attribute_parens && next && tok_eq(next, ")")) {
                previous = token;
                continue;
            }
            writer_trim_space(&writer);
            writer_char(&writer, ',');
            if (!inline_layout && !parens && !brackets && !generics) writer_newline(&writer);
            else writer_space(&writer);
            previous = token;
            continue;
        }
        if (tok_eq(token, ";")) {
            writer_trim_space(&writer);
            writer_char(&writer, ';');
            if (brackets) writer_space(&writer);
            else writer_newline(&writer);
            previous = token;
            continue;
        }

        if (token->kind == GROVE_FMT_OPERATOR) {
            if (tok_eq(token, "*") && previous && tok_eq(previous, ".") && use_path_context(&tokens, i)) {
                writer_trim_space(&writer);
                writer_char(&writer, '*');
            } else if (tok_eq(token, "?") && question_is_postfix(&tokens, i)) {
                writer_trim_space(&writer);
                writer_char(&writer, '?');
            } else if (tok_eq(token, "?")) {
                writer_space(&writer);
                writer_char(&writer, '?');
                writer_space(&writer);
                ++ternary_pending;
            } else if (tok_eq(token, "..") || tok_eq(token, "..=")) {
                writer_trim_space(&writer);
                writer_text(&writer, token->text, token->len);
            } else if (operator_is_unary(previous, token)) {
                writer_trim_space(&writer);
                writer_text(&writer, token->text, token->len);
            } else if (token_is_binary_operator(token) || tok_eq(token, "&") || tok_eq(token, "*") || tok_eq(token, "+") || tok_eq(token, "-")) {
                writer_space(&writer);
                writer_text(&writer, token->text, token->len);
                writer_space(&writer);
            } else {
                writer_text(&writer, token->text, token->len);
            }
            previous = token;
            continue;
        }

        if (previous && (is_wordlike(previous) || tok_eq(previous, ")") || tok_eq(previous, "]") ||
            (generic_close_token_count(previous) && angle_is_generic_close(&tokens, i - 1)))) writer_space(&writer);
        writer_text(&writer, token->text, token->len);
        previous = token;
    }

    writer_trim_space(&writer);
    if (!writer.line_start) writer_newline(&writer);
    writer.data[writer.len] = '\0';
    if (out_len) *out_len = writer.len;
    char *result = writer.data;
    writer.data = NULL;
    writer_dispose(&writer);
    tokens_dispose(&tokens);
    return result;
}

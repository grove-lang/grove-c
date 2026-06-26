#define _POSIX_C_SOURCE 200809L
#include "../server_internal.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static bool lsp_ident_start(unsigned char ch) { return ch == '_' || isalpha(ch) || ch >= 0x80; }
static bool lsp_ident_continue(unsigned char ch) { return ch == '_' || isalnum(ch) || ch >= 0x80; }

static bool lsp_keyword(const char *text, size_t len) {
    static const char *const words[] = {
        "as", "and", "const", "data", "defer", "delete", "else", "enum", "impl", "extern", "false", "for", "fun", "if", "in", "inline", "macro", "match", "not", "or", "pub", "return", "self", "struct", "super", "trait", "true", "type", "use", "var", "when"
    };
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i) if (strlen(words[i]) == len && memcmp(text, words[i], len) == 0) return true;
    return false;
}

static bool token_text(const GroveLspDocument *document, const GroveLspToken *token, const char *text) {
    size_t n = strlen(text);
    return token && token->end - token->start == n && memcmp(document->text + token->start, text, n) == 0;
}

/* `super` remains a language keyword outside imports, but it is a namespace
 * component after `use`. Keep the LSP's tolerant import reader aligned with
 * the compiler without turning `root` into a global reserved word. */
static bool lsp_module_component(const GroveLspDocument *document, const GroveLspToken *token) {
    return token && (token->is_identifier || token_text(document, token, "super"));
}

static void lsp_token_push(GroveLspDocument *document, GroveLspToken token) {
    if (document->tokens_len == document->tokens_cap) {
        size_t cap = document->tokens_cap ? document->tokens_cap * 2 : 128;
        GroveLspToken *next = realloc(document->tokens, cap * sizeof(*next));
        if (!next) abort();
        document->tokens = next;
        document->tokens_cap = cap;
    }
    document->tokens[document->tokens_len++] = token;
}

static uint32_t utf8_width(const unsigned char *p, size_t remain) {
    if (!remain || p[0] < 0x80) return 1;
    if (p[0] >= 0xf0 && remain >= 4) return 2;
    return 1;
}

static size_t utf8_bytes(const unsigned char *p, size_t remain) {
    if (!remain || p[0] < 0x80) return 1;
    if ((p[0] & 0xe0) == 0xc0 && remain >= 2) return 2;
    if ((p[0] & 0xf0) == 0xe0 && remain >= 3) return 3;
    if ((p[0] & 0xf8) == 0xf0 && remain >= 4) return 4;
    return 1;
}

static bool lsp_declaration_is_public(const GroveLspDocument *document, size_t at) {
    if (!document || at >= document->tokens_len) return false;
    const GroveLspToken *decl = &document->tokens[at];
    for (size_t i = at; i > 0; --i) {
        const GroveLspToken *previous = &document->tokens[i - 1];
        if (previous->lex_kind == GROVE_LSP_LEX_COMMENT) continue;
        if (previous->line != decl->line) return false;
        return token_text(document, previous, "pub");
    }
    return false;
}

/* `use std:fmt` and `use std:math as math` are namespace syntax, not
 * ordinary variables.  Mark the path and alias directly in the lexer so
 * semantic highlighting remains instant even before the full analyzer runs. */
/* Enum variants are declarations too: they participate in `Result:Ok`,
 * completion, Ctrl+Click and semantic tokens just like inherent methods. */
static void lsp_mark_enum_variants(GroveLspDocument *document) {
    if (!document) return;
    const GroveLspToken *pending_enum = NULL;
    unsigned depth = 0, enum_depth = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (token_text(document, token, "enum")) {
            for (size_t next = i + 1; next < document->tokens_len; ++next) {
                if (document->tokens[next].lex_kind == GROVE_LSP_LEX_COMMENT) continue;
                pending_enum = document->tokens[next].is_identifier ? &document->tokens[next] : NULL;
                break;
            }
            continue;
        }
        if (token_text(document, token, "{")) {
            ++depth;
            if (pending_enum) enum_depth = depth;
            pending_enum = NULL;
            continue;
        }
        if (token_text(document, token, "}")) {
            if (depth == enum_depth) enum_depth = 0;
            if (depth) --depth;
            continue;
        }
        if (!enum_depth || depth != enum_depth || !token->is_identifier || token->declaration) continue;
        bool start = false;
        if (i == 0) start = true;
        else {
            for (size_t back = i; back > 0; --back) {
                GroveLspToken *previous = &document->tokens[back - 1];
                if (previous->lex_kind == GROVE_LSP_LEX_COMMENT) continue;
                start = previous->line < token->line || token_text(document, previous, "{") ||
                        token_text(document, previous, ",") || token_text(document, previous, ";");
                break;
            }
        }
        if (!start || token_text(document, token, "pub")) continue;
        size_t next = i + 1;
        while (next < document->tokens_len && document->tokens[next].lex_kind == GROVE_LSP_LEX_COMMENT) ++next;
        if (next >= document->tokens_len) continue;
        GroveLspToken *after = &document->tokens[next];
        if (token_text(document, after, "(") || token_text(document, after, ",") ||
            token_text(document, after, ";") || token_text(document, after, "}")) {
            token->declaration = true;
            token->is_public = true;
            token->symbol_kind = GROVE_LSP_SYMBOL_ENUM_MEMBER;
        }
    }
}


static void lsp_mark_aggregate_fields(GroveLspDocument *document) {
    if (!document) return;
    int aggregate_open[128];
    int aggregate_depth[128];
    int stack_len = 0;
    int depth = 0;
    bool pending = false;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (token_text(document, token, "struct") || token_text(document, token, "data")) {
            pending = true;
            continue;
        }
        if (token_text(document, token, "{")) {
            ++depth;
            if (pending && stack_len < 128) {
                aggregate_open[stack_len] = (int)i;
                aggregate_depth[stack_len++] = depth;
            }
            pending = false;
            continue;
        }
        if (token_text(document, token, "}")) {
            if (stack_len && aggregate_depth[stack_len - 1] == depth) --stack_len;
            if (depth) --depth;
            continue;
        }
        if (!stack_len || depth != aggregate_depth[stack_len - 1] || !token->is_identifier) continue;
        int next = -1;
        for (size_t j = i + 1; j < document->tokens_len; ++j) {
            if (document->tokens[j].lex_kind != GROVE_LSP_LEX_COMMENT) { next = (int)j; break; }
        }
        if (next < 0 || !token_text(document, &document->tokens[next], ":")) continue;
        int previous = -1;
        for (int j = (int)i - 1; j >= 0; --j) {
            if (document->tokens[j].lex_kind != GROVE_LSP_LEX_COMMENT) { previous = j; break; }
        }
        if (previous >= 0 && token_text(document, &document->tokens[previous], "pub")) {
            for (int j = previous - 1; j >= 0; --j) {
                if (document->tokens[j].lex_kind != GROVE_LSP_LEX_COMMENT) { previous = j; break; }
            }
        }
        if (previous == aggregate_open[stack_len - 1] ||
            (previous >= 0 && (token_text(document, &document->tokens[previous], ",") || token_text(document, &document->tokens[previous], ";")))) {
            token->declaration = true;
            token->is_public = true;
            token->symbol_kind = GROVE_LSP_SYMBOL_PROPERTY;
        }
    }
}

static bool lsp_token_same(const GroveLspDocument *document,
                           const GroveLspToken *left,
                           const GroveLspToken *right) {
    if (!document || !left || !right || !lsp_module_component(document, left) || !lsp_module_component(document, right)) return false;
    size_t n = left->end - left->start;
    return n == right->end - right->start &&
           memcmp(document->text + left->start, document->text + right->start, n) == 0;
}

static int lsp_next_code_token(const GroveLspDocument *document, size_t at) {
    if (!document) return -1;
    for (size_t i = at + 1; i < document->tokens_len; ++i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return (int)i;
    return -1;
}

/* Return true only when `needle` is the namespace actually introduced by a
 * module import. `use std:math.abs` imports a symbol, so it does not turn
 * `math:` into a usable namespace; `use std:math` and `use std:math as m`
 * do. Keeping this distinction in the lexer prevents false semantic colors. */
static bool lsp_use_line_introduces_namespace(const GroveLspDocument *document,
                                              uint32_t line,
                                              const GroveLspToken *needle) {
    if (!document || !needle) return false;
    bool in_use = false, selected = false, want_alias = false;
    const GroveLspToken *last_module_part = NULL;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        const GroveLspToken *token = &document->tokens[i];
        if (token->line != line) continue;
        if (!in_use) {
            if (token_text(document, token, "use")) in_use = true;
            continue;
        }
        if (token->lex_kind == GROVE_LSP_LEX_COMMENT) continue;
        if (token_text(document, token, "as")) { want_alias = true; continue; }
        if (token_text(document, token, ".")) { selected = true; continue; }
        if (!lsp_module_component(document, token)) continue;
        if (want_alias) return !selected && lsp_token_same(document, token, needle);
        if (!selected) last_module_part = token;
    }
    return !selected && lsp_token_same(document, last_module_part, needle);
}

static void lsp_mark_use_namespaces(GroveLspDocument *document) {
    if (!document) return;
    uint32_t line = UINT32_MAX;
    bool in_use = false, selected = false, want_alias = false;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (token->line != line) {
            line = token->line;
            in_use = token_text(document, token, "use");
            selected = false;
            want_alias = false;
            continue;
        }
        if (!in_use || token->lex_kind == GROVE_LSP_LEX_COMMENT) continue;
        if (token_text(document, token, "as")) { want_alias = true; continue; }
        if (token_text(document, token, ".")) { selected = true; continue; }
        if (!lsp_module_component(document, token)) continue;
        if (want_alias || !selected) token->symbol_kind = GROVE_LSP_SYMBOL_NAMESPACE;
        if (want_alias) want_alias = false;
    }

    /* The initial import line is not enough: IntelliSense must recognize
       `mod1:Strooct` as a namespace path at the use site as well. */
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (!token->is_identifier || token_text(document, token, "use")) continue;
        int next = lsp_next_code_token(document, i);
        if (next < 0 || !token_text(document, &document->tokens[next], ":")) continue;
        for (size_t u = 0; u < document->tokens_len; ++u) {
            GroveLspToken *use = &document->tokens[u];
            if (!token_text(document, use, "use")) continue;
            if (lsp_use_line_introduces_namespace(document, use->line, token)) {
                token->symbol_kind = GROVE_LSP_SYMBOL_NAMESPACE;
                break;
            }
        }
    }
}

static void lsp_add(GroveLspDocument *document, size_t start, size_t end, uint32_t line, uint32_t character, GroveLspLexKind kind, bool identifier) {
    lsp_token_push(document, (GroveLspToken){
        .start = start, .end = end, .line = line, .character = character,
        .lex_kind = kind, .symbol_kind = GROVE_LSP_SYMBOL_VARIABLE, .is_identifier = identifier,
    });
}


typedef struct GroveLspScopeBuild {
    size_t start;
    size_t end;
} GroveLspScopeBuild;

/* Scope intervals are intentionally a lightweight lexical model. They do not
 * replace compiler name resolution; they give editor-time requests enough
 * structure to distinguish `var value` in one nested block from another
 * while the buffer is incomplete. */
static void lsp_assign_lexical_scopes(GroveLspDocument *document) {
    if (!document) return;
    size_t cap = 16, len = 1;
    GroveLspScopeBuild *scopes = calloc(cap, sizeof(*scopes));
    size_t *stack = calloc(cap, sizeof(*stack));
    if (!scopes || !stack) abort();
    scopes[0] = (GroveLspScopeBuild){ .start = 0, .end = document->len };
    size_t depth = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        size_t current = stack[depth];
        token->scope_start = scopes[current].start;
        token->scope_end = document->len;
        if (token_text(document, token, "{")) {
            if (len == cap) {
                size_t next = cap * 2;
                GroveLspScopeBuild *grown_scopes = realloc(scopes, next * sizeof(*grown_scopes));
                size_t *grown_stack = realloc(stack, next * sizeof(*grown_stack));
                if (!grown_scopes || !grown_stack) abort();
                scopes = grown_scopes; stack = grown_stack; cap = next;
            }
            scopes[len] = (GroveLspScopeBuild){ .start = token->end, .end = document->len };
            stack[++depth] = len++;
        } else if (token_text(document, token, "}") && depth) {
            scopes[stack[depth]].end = token->start;
            --depth;
        }
    }
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        /* Resolve the innermost interval containing the token.  The number of
         * blocks in an editing buffer is small and this keeps document tokens
         * self-contained after the temporary scope table is released. */
        size_t best = 0;
        for (size_t s = 1; s < len; ++s) {
            if (scopes[s].start <= token->start && token->end <= scopes[s].end &&
                scopes[s].start >= scopes[best].start && scopes[s].end <= scopes[best].end)
                best = s;
        }
        token->scope_start = scopes[best].start;
        token->scope_end = scopes[best].end;
    }
    free(stack);
    free(scopes);
}

static int lsp_matching_paren(const GroveLspDocument *document, int open_at) {
    if (!document || open_at < 0) return -1;
    int depth = 0;
    for (size_t i = (size_t)open_at; i < document->tokens_len; ++i) {
        if (token_text(document, &document->tokens[i], "(")) ++depth;
        else if (token_text(document, &document->tokens[i], ")") && --depth == 0) return (int)i;
    }
    return -1;
}

static int lsp_matching_brace(const GroveLspDocument *document, int open_at) {
    if (!document || open_at < 0) return -1;
    int depth = 0;
    for (size_t i = (size_t)open_at; i < document->tokens_len; ++i) {
        if (token_text(document, &document->tokens[i], "{")) ++depth;
        else if (token_text(document, &document->tokens[i], "}") && --depth == 0) return (int)i;
    }
    return -1;
}

static int lsp_next_code_at(const GroveLspDocument *document, int at) {
    for (size_t i = (size_t)at + 1; document && i < document->tokens_len; ++i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return (int)i;
    return -1;
}

/* Parameters and range-loop bindings are declarations even though the parser
 * sees them inside a larger declaration header. Marking them here lets the
 * lexical resolver power completion, definition, references and rename before
 * full semantic analysis can recover a half-written function. */
static void lsp_mark_local_bindings(GroveLspDocument *document) {
    if (!document) return;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (token_text(document, token, "fun")) {
            int open = -1;
            for (size_t p = i + 1; p < document->tokens_len; ++p) {
                if (token_text(document, &document->tokens[p], "(")) { open = (int)p; break; }
                if (token_text(document, &document->tokens[p], "{") || token_text(document, &document->tokens[p], ";")) break;
            }
            int close = lsp_matching_paren(document, open);
            if (open < 0 || close < 0) continue;
            int body_open = -1;
            for (int p = close + 1; p >= 0 && p < (int)document->tokens_len; p = lsp_next_code_at(document, p)) {
                if (token_text(document, &document->tokens[p], "{")) { body_open = p; break; }
                if (token_text(document, &document->tokens[p], ";")) break;
            }
            int body_close = lsp_matching_brace(document, body_open);
            bool expect_name = true;
            int paren_depth = 0;
            for (int p = open + 1; p < close; ++p) {
                GroveLspToken *part = &document->tokens[p];
                if (part->lex_kind == GROVE_LSP_LEX_COMMENT) continue;
                if (token_text(document, part, "(") || token_text(document, part, "[")) { ++paren_depth; continue; }
                if (token_text(document, part, ")") || token_text(document, part, "]")) { if (paren_depth) --paren_depth; continue; }
                if (paren_depth == 0 && token_text(document, part, ",")) { expect_name = true; continue; }
                if (paren_depth == 0 && token_text(document, part, ":")) { expect_name = false; continue; }
                if (!expect_name || !part->is_identifier) continue;
                part->declaration = true;
                part->readonly = false;
                part->is_public = false;
                part->symbol_kind = GROVE_LSP_SYMBOL_VARIABLE;
                if (body_open >= 0) {
                    part->scope_start = document->tokens[body_open].end;
                    part->scope_end = body_close >= 0 ? document->tokens[body_close].start : document->len;
                }
                expect_name = false;
            }
            continue;
        }
        if (token_text(document, token, "for")) {
            int binding = lsp_next_code_at(document, (int)i);
            int in = binding >= 0 ? lsp_next_code_at(document, binding) : -1;
            if (binding < 0 || in < 0 || !document->tokens[binding].is_identifier ||
                !token_text(document, &document->tokens[in], "in")) continue;
            int body_open = -1;
            for (int p = in + 1; p >= 0 && p < (int)document->tokens_len; p = lsp_next_code_at(document, p)) {
                if (token_text(document, &document->tokens[p], "{")) { body_open = p; break; }
                if (token_text(document, &document->tokens[p], ";")) break;
            }
            int body_close = lsp_matching_brace(document, body_open);
            GroveLspToken *name = &document->tokens[binding];
            name->declaration = true;
            name->readonly = true;
            name->is_public = false;
            name->symbol_kind = GROVE_LSP_SYMBOL_VARIABLE;
            if (body_open >= 0) {
                name->scope_start = document->tokens[body_open].end;
                name->scope_end = body_close >= 0 ? document->tokens[body_close].start : document->len;
            }
        }
    }
}

void grove_lsp_document_scan(GroveLspDocument *document) {
    if (!document) return;
    free(document->tokens);
    document->tokens = NULL;
    document->tokens_len = 0;
    document->tokens_cap = 0;
    const char *text = document->text ? document->text : "";
    size_t len = document->len;
    size_t i = 0;
    uint32_t line = 0, character = 0;
    while (i < len) {
        unsigned char ch = (unsigned char)text[i];
        if (ch == '\n') { ++i; ++line; character = 0; continue; }
        if (ch == '\r') { ++i; if (i < len && text[i] == '\n') ++i; ++line; character = 0; continue; }
        if (isspace(ch)) { ++i; ++character; continue; }
        size_t start = i;
        uint32_t start_line = line, start_character = character;
        if (ch == '/' && i + 1 < len && text[i + 1] == '/') {
            i += 2; character += 2;
            while (i < len && text[i] != '\n' && text[i] != '\r') { size_t b = utf8_bytes((const unsigned char *)text + i, len - i); character += utf8_width((const unsigned char *)text + i, len - i); i += b; }
            lsp_add(document, start, i, start_line, start_character, GROVE_LSP_LEX_COMMENT, false);
            continue;
        }
        if (ch == '/' && i + 1 < len && text[i + 1] == '*') {
            int depth = 1; i += 2; character += 2;
            while (i < len && depth) {
                if (i + 1 < len && text[i] == '/' && text[i + 1] == '*') { ++depth; i += 2; character += 2; continue; }
                if (i + 1 < len && text[i] == '*' && text[i + 1] == '/') { --depth; i += 2; character += 2; continue; }
                if (text[i] == '\n') { ++i; ++line; character = 0; continue; }
                if (text[i] == '\r') { ++i; if (i < len && text[i] == '\n') ++i; ++line; character = 0; continue; }
                size_t b = utf8_bytes((const unsigned char *)text + i, len - i); character += utf8_width((const unsigned char *)text + i, len - i); i += b;
            }
            lsp_add(document, start, i, start_line, start_character, GROVE_LSP_LEX_COMMENT, false);
            continue;
        }
        if (ch == '"') {
            ++i; ++character;
            while (i < len) {
                if (text[i] == '\\' && i + 1 < len) { i += 2; character += 2; continue; }
                if (text[i] == '"') { ++i; ++character; break; }
                if (text[i] == '\n' || text[i] == '\r') break;
                size_t b = utf8_bytes((const unsigned char *)text + i, len - i); character += utf8_width((const unsigned char *)text + i, len - i); i += b;
            }
            lsp_add(document, start, i, start_line, start_character, GROVE_LSP_LEX_STRING, false);
            continue;
        }
        if (lsp_ident_start(ch)) {
            ++i; ++character;
            while (i < len && lsp_ident_continue((unsigned char)text[i])) { size_t b = utf8_bytes((const unsigned char *)text + i, len - i); character += utf8_width((const unsigned char *)text + i, len - i); i += b; }
            GroveLspLexKind kind = lsp_keyword(text + start, i - start) ? GROVE_LSP_LEX_KEYWORD : GROVE_LSP_LEX_IDENTIFIER;
            lsp_add(document, start, i, start_line, start_character, kind, kind == GROVE_LSP_LEX_IDENTIFIER);
            continue;
        }
        if (isdigit(ch)) {
            ++i; ++character;
            while (i < len && (isalnum((unsigned char)text[i]) || text[i] == '_' || text[i] == '.')) { ++i; ++character; }
            lsp_add(document, start, i, start_line, start_character, GROVE_LSP_LEX_NUMBER, false);
            continue;
        }
        /* The compiler owns `->` as one return-type delimiter. Keep it one
         * LSP token too, otherwise inference sees `-` then `>` and silently
         * loses function result types in chained completion. */
        if (ch == '-' && i + 1 < len && text[i + 1] == '>') {
            i += 2; character += 2;
            lsp_add(document, start, i, start_line, start_character, GROVE_LSP_LEX_OPERATOR, false);
            continue;
        }
        ++i; ++character;
        lsp_add(document, start, i, start_line, start_character,
                strchr("+-*/%=!<>|&^~", (int)ch) ? GROVE_LSP_LEX_OPERATOR : GROVE_LSP_LEX_PUNCT, false);
    }

    int aggregate_depth = -1;
    int depth = 0;
    bool aggregate_pending = false;
    for (size_t at = 0; at < document->tokens_len; ++at) {
        GroveLspToken *token = &document->tokens[at];
        if (token_text(document, token, "{")) {
            ++depth;
            if (aggregate_pending) { aggregate_depth = depth; aggregate_pending = false; }
            continue;
        }
        if (token_text(document, token, "}")) { if (depth == aggregate_depth) aggregate_depth = -1; if (depth > 0) --depth; continue; }
        if (token->lex_kind != GROVE_LSP_LEX_KEYWORD) continue;
        GroveLspSymbolKind kind = GROVE_LSP_SYMBOL_VARIABLE;
        bool declaration_next = false;
        bool readonly = false;
        if (token_text(document, token, "struct") || token_text(document, token, "data")) { kind = GROVE_LSP_SYMBOL_STRUCT; declaration_next = true; aggregate_pending = true; }
        else if (token_text(document, token, "enum")) { kind = GROVE_LSP_SYMBOL_ENUM; declaration_next = true; aggregate_pending = true; }
        else if (token_text(document, token, "trait")) { kind = GROVE_LSP_SYMBOL_INTERFACE; declaration_next = true; aggregate_pending = true; }
        else if (token_text(document, token, "type")) { kind = GROVE_LSP_SYMBOL_TYPE_PARAMETER; declaration_next = true; }
        else if (token_text(document, token, "fun")) { kind = aggregate_depth >= 0 ? GROVE_LSP_SYMBOL_METHOD : GROVE_LSP_SYMBOL_FUNCTION; declaration_next = true; }
        else if (token_text(document, token, "macro")) { kind = GROVE_LSP_SYMBOL_MACRO; declaration_next = true; }
        else if (token_text(document, token, "var")) { kind = GROVE_LSP_SYMBOL_VARIABLE; declaration_next = true; }
        else if (token_text(document, token, "const")) { kind = GROVE_LSP_SYMBOL_CONSTANT; declaration_next = true; readonly = true; }
        if (!declaration_next) continue;
        int declaration_at = -1;
        for (size_t next = at + 1; next < document->tokens_len; ++next) {
            GroveLspToken *candidate = &document->tokens[next];
            if (candidate->lex_kind == GROVE_LSP_LEX_COMMENT) continue;
            if (candidate->is_identifier) { declaration_at = (int)next; break; }
            if (candidate->lex_kind == GROVE_LSP_LEX_KEYWORD || token_text(document, candidate, "{") || token_text(document, candidate, ";")) break;
        }
        /* External associated functions have the actual declaration after
         * `Type:` or `Type.`.  Index the member, not the receiver type:
         * `fun Counter:new` must complete and navigate as `new`. */
        if (declaration_at >= 0 && token_text(document, token, "fun")) {
            int separator = lsp_next_code_token(document, (size_t)declaration_at);
            int member = separator >= 0 && (token_text(document, &document->tokens[separator], ":") ||
                                             token_text(document, &document->tokens[separator], "."))
                             ? lsp_next_code_token(document, (size_t)separator) : -1;
            if (member >= 0 && document->tokens[member].is_identifier) {
                declaration_at = member;
                kind = GROVE_LSP_SYMBOL_METHOD;
            }
        }
        if (declaration_at >= 0) {
            GroveLspToken *candidate = &document->tokens[declaration_at];
            candidate->declaration = true;
            candidate->readonly = readonly;
            candidate->is_public = lsp_declaration_is_public(document, at);
            candidate->symbol_kind = kind;
        }
    }
    lsp_mark_enum_variants(document);
    lsp_mark_aggregate_fields(document);
    lsp_mark_use_namespaces(document);
    lsp_assign_lexical_scopes(document);
    lsp_mark_local_bindings(document);
}

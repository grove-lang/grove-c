#define _POSIX_C_SOURCE 200809L
#include "../server_internal.h"
#include <grove/analysis/directives.h>

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/*
 * Completion deliberately does not ask the compiler to type-check a half-written
 * document.  Instead it builds a tiny, lossless syntax view from the server
 * lexer and combines that with the indexed public API.  This makes completion
 * responsive while a user is in the middle of a literal, generic type, import,
 * method call, or declaration.
 */

typedef enum GroveCompletionContext {
    GROVE_COMPLETION_VISIBLE,
    GROVE_COMPLETION_USE_MODULE,
    GROVE_COMPLETION_USE_SYMBOL,
    GROVE_COMPLETION_QUALIFIED,
    GROVE_COMPLETION_MEMBER,
    GROVE_COMPLETION_COMPILER_DIRECTIVE,
} GroveCompletionContext;

typedef struct GroveCompletionRequest {
    GroveCompletionContext kind;
    char *module_path;
    char *qualifier;
    char *prefix;
    size_t offset;
} GroveCompletionRequest;

/* Completion is an interactive protocol response. Keep a semantic result set
 * bounded independently of how many files or folders exist on disk. */
enum { GROVE_LSP_COMPLETION_ITEM_LIMIT = 256 };

static bool token_text(const GroveLspDocument *document, const GroveLspToken *token, const char *text) {
    size_t n = strlen(text);
    return token && token->end >= token->start && token->end - token->start == n &&
           memcmp(document->text + token->start, text, n) == 0;
}

static bool token_name_eq(const GroveLspDocument *document, const GroveLspToken *token, const char *name) {
    size_t n = name ? strlen(name) : 0;
    return name && token && token->is_identifier && token->end >= token->start &&
           token->end - token->start == n && memcmp(document->text + token->start, name, n) == 0;
}

static char *dup_n(const char *text, size_t n) {
    char *out = malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, text, n);
    out[n] = '\0';
    return out;
}

static char *trim_dup(const char *text, size_t n) {
    while (n && isspace((unsigned char)*text)) { ++text; --n; }
    while (n && isspace((unsigned char)text[n - 1])) --n;
    return dup_n(text, n);
}

static bool path_prefix(const char *path, const char *root, const char **relative) {
    if (!path || !root || !*root) return false;
    size_t n = strlen(root);
    if (strncmp(path, root, n) != 0 || (path[n] && path[n] != '/')) return false;
    if (relative) *relative = path + n + (path[n] == '/' ? 1 : 0);
    return true;
}

static char *document_module_path(const GroveLspWorkspace *workspace,
                                  const GroveLspDocument *context,
                                  const GroveLspDocument *document) {
    if (!workspace || !document || !document->path) return NULL;
    const char *relative = NULL;
    const char *prefix = NULL;
    /* std may be nested inside the core tree. It must win this test so a
       document located by the active toolchain is exposed as std:. */
    if (path_prefix(document->path, workspace->std_path, &relative)) {
        prefix = "std";
    } else if (path_prefix(document->path, workspace->core_path, &relative)) {
        prefix = "core";
    } else if (context && context->path) {
        const char *slash = strrchr(context->path, '/');
        if (slash) {
            size_t base = (size_t)(slash - context->path + 1);
            if (strncmp(document->path, context->path, base) == 0) {
                relative = document->path + base;
                prefix = "super";
            }
        }
    }
    if (!prefix && path_prefix(document->path, workspace->root_path, &relative)) {
        prefix = "root";
    }
    if (!prefix || !relative || !*relative) return NULL;
    size_t n = strlen(relative);
    if (n < 4 || strcmp(relative + n - 3, ".gv") != 0) return NULL;
    char *out = malloc(strlen(prefix) + 1 + n - 3);
    if (!out) return NULL;
    size_t at = 0;
    memcpy(out + at, prefix, strlen(prefix)); at += strlen(prefix);
    out[at++] = ':';
    for (size_t i = 0; i < n - 3; ++i) out[at++] = relative[i] == '/' ? ':' : relative[i];
    out[at] = '\0';
    return out;
}

/* Produce an explicit `root:` path even when the document also has a
 * shorter `super:` spelling. Completion for a requested root subtree must not
 * hide siblings merely because the current file happens to share a directory. */
static char *document_root_module_path(const GroveLspWorkspace *workspace,
                                       const GroveLspDocument *document) {
    if (!workspace || !document || !document->path) return NULL;
    const char *relative = NULL;
    if (!path_prefix(document->path, workspace->root_path, &relative) || !relative || !*relative) return NULL;
    size_t n = strlen(relative);
    if (n < 4 || strcmp(relative + n - 3, ".gv") != 0) return NULL;
    char *out = malloc(5 + n - 3);
    if (!out) return NULL;
    memcpy(out, "root:", 5);
    for (size_t i = 0; i < n - 3; ++i) out[5 + i] = relative[i] == '/' ? ':' : relative[i];
    out[5 + n - 3] = '\0';
    return out;
}

static bool fuzzy_prefix(const char *label, const char *prefix) {
    if (!prefix || !*prefix) return true;
    if (!label) return false;
    size_t li = 0, pi = 0;
    while (label[li] && prefix[pi]) {
        if (tolower((unsigned char)label[li]) == tolower((unsigned char)prefix[pi])) ++pi;
        ++li;
    }
    return prefix[pi] == '\0';
}

static const char *kind_name(GroveLspSymbolKind kind) {
    switch (kind) {
        case GROVE_LSP_SYMBOL_NAMESPACE: return "module";
        case GROVE_LSP_SYMBOL_STRUCT: return "struct";
        case GROVE_LSP_SYMBOL_ENUM: return "enum";
        case GROVE_LSP_SYMBOL_INTERFACE: return "trait";
        case GROVE_LSP_SYMBOL_FUNCTION: return "function";
        case GROVE_LSP_SYMBOL_METHOD: return "method";
        case GROVE_LSP_SYMBOL_PROPERTY: return "field";
        case GROVE_LSP_SYMBOL_CONSTANT: return "const";
        case GROVE_LSP_SYMBOL_MACRO: return "macro";
        case GROVE_LSP_SYMBOL_ENUM_MEMBER: return "variant";
        default: return "value";
    }
}

static bool completion_exists(const GroveLspCompletionItem *items, size_t len, const char *label, GroveLspSymbolKind kind) {
    for (size_t i = 0; i < len; ++i)
        if (items[i].kind == kind && items[i].label && strcmp(items[i].label, label) == 0) return true;
    return false;
}

static void append_completion_ex(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                 const char *label, GroveLspSymbolKind kind,
                                 const char *detail, const char *documentation,
                                 const char *prefix, unsigned rank,
                                 const char *insert_text, bool snippet) {
    if (!items || !len || !cap || !label || !*label || *len >= GROVE_LSP_COMPLETION_ITEM_LIMIT ||
        !fuzzy_prefix(label, prefix) || completion_exists(*items, *len, label, kind)) return;
    if (*len == *cap) {
        size_t next = *cap ? *cap * 2 : 32;
        GroveLspCompletionItem *grown = realloc(*items, next * sizeof(*grown));
        if (!grown) abort();
        *items = grown;
        *cap = next;
    }
    GroveLspCompletionItem *item = &(*items)[(*len)++];
    *item = (GroveLspCompletionItem){0};
    item->label = strdup(label);
    item->insert_text = strdup(insert_text ? insert_text : label);
    item->detail = detail ? strdup(detail) : NULL;
    item->documentation = documentation ? strdup(documentation) : NULL;
    item->kind = kind;
    item->snippet = snippet;
    char sort[512];
    snprintf(sort, sizeof(sort), "%02u_%s", rank, label);
    item->sort_text = strdup(sort);
}

static void append_completion(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                              const char *label, GroveLspSymbolKind kind,
                              const char *detail, const char *documentation,
                              const char *prefix, unsigned rank) {
    append_completion_ex(items, len, cap, label, kind, detail, documentation, prefix, rank, label, false);
}

static void append_snippet(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                           const char *label, GroveLspSymbolKind kind,
                           const char *detail, const char *documentation,
                           const char *prefix, unsigned rank, const char *snippet) {
    append_completion_ex(items, len, cap, label, kind, detail, documentation, prefix, rank, snippet, true);
}

void grove_lsp_completion_items_dispose(GroveLspCompletionItem *items, size_t len) {
    if (!items) return;
    for (size_t i = 0; i < len; ++i) {
        free(items[i].label);
        free(items[i].detail);
        free(items[i].documentation);
        free(items[i].insert_text);
        free(items[i].sort_text);
    }
    free(items);
}

static int prev_code_token(const GroveLspDocument *document, int at) {
    for (int i = at - 1; i >= 0; --i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return i;
    return -1;
}

static int next_code_token(const GroveLspDocument *document, int at) {
    for (size_t i = (size_t)at + 1; i < document->tokens_len; ++i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return (int)i;
    return -1;
}

static int token_index_before_offset(const GroveLspDocument *document, size_t offset) {
    if (!document) return -1;
    int found = -1;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (document->tokens[i].start >= offset) break;
        found = (int)i;
    }
    return found;
}

static size_t line_start(const GroveLspDocument *document, size_t offset) {
    while (offset && document->text[offset - 1] != '\n' && document->text[offset - 1] != '\r') --offset;
    return offset;
}

static size_t line_end(const GroveLspDocument *document, size_t offset) {
    while (offset < document->len && document->text[offset] != '\n' && document->text[offset] != '\r') ++offset;
    return offset;
}

static bool line_is_use(const GroveLspDocument *document, uint32_t line, size_t *use_end) {
    if (!document) return false;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        const GroveLspToken *token = &document->tokens[i];
        if (token->line != line) continue;
        if (token_text(document, token, "use")) {
            if (use_end) *use_end = token->end;
            return true;
        }
        if (token->lex_kind != GROVE_LSP_LEX_COMMENT) return false;
    }
    return false;
}

static char *string_before_cursor(const GroveLspDocument *document, size_t offset) {
    if (!document || offset > document->len) return NULL;
    /* Completion is requested after `.` and `:` while an expression is often
       incomplete.  Keep calls, indexing, generic arguments and postfix `?`
       intact; the type-flow layer will decide whether the receiver is valid. */
    size_t start = offset;
    int paren = 0, bracket = 0, brace = 0, angle = 0;
    while (start > 0) {
        unsigned char ch = (unsigned char)document->text[start - 1];
        if (ch == ')') { ++paren; --start; continue; }
        if (ch == ']') { ++bracket; --start; continue; }
        if (ch == '}') { ++brace; --start; continue; }
        if (ch == '>') { ++angle; --start; continue; }
        if (ch == '(' && paren) { --paren; --start; continue; }
        if (ch == '[' && bracket) { --bracket; --start; continue; }
        if (ch == '{' && brace) { --brace; --start; continue; }
        if (ch == '<' && angle) { --angle; --start; continue; }
        if (paren || bracket || brace || angle) { --start; continue; }
        if (isalnum(ch) || ch == '_' || ch == ':' || ch == '.' || ch == '?' || ch == '!' ||
            ch == '&' || ch == '*' || ch == ')' || ch == ']' || ch == '>' || ch == '"') { --start; continue; }
        /* Operators and expression delimiters are hard boundaries. Whitespace
           is also a boundary unless it occurs within a nested call above. */
        break;
    }
    return trim_dup(document->text + start, offset - start);
}

static bool cursor_is_type_annotation(const GroveLspDocument *document, size_t offset) {
    size_t begin = line_start(document, offset);
    char *line = dup_n(document->text + begin, offset - begin);
    if (!line) return false;
    char *colon = strrchr(line, ':');
    bool result = false;
    if (colon && !strstr(line, "use ")) {
        char *equals = strchr(line, '=');
        if ((strstr(line, "var ") || strstr(line, "const ")) && !equals) result = true;
        if (strstr(line, "fun ") && !equals && strrchr(line, ')') && strrchr(line, ')') < colon) result = true;
    }
    free(line);
    return result;
}

static void request_dispose(GroveCompletionRequest *request) {
    if (!request) return;
    free(request->module_path);
    free(request->qualifier);
    free(request->prefix);
    *request = (GroveCompletionRequest){0};
}

static char *compiler_directive_prefix(const GroveLspDocument *document, size_t offset) {
    if (!document || offset > document->len) return NULL;
    size_t begin = line_start(document, offset);
    size_t opening = SIZE_MAX;
    size_t item_start = SIZE_MAX;
    unsigned parens = 0;
    char quote = 0;
    bool escaped = false;

    for (size_t i = begin; i < offset; ++i) {
        char ch = document->text[i];
        if (quote) {
            if (escaped) { escaped = false; continue; }
            if (ch == '\\') { escaped = true; continue; }
            if (ch == quote) quote = 0;
            continue;
        }
        if (ch == '\"' || ch == '\'') { quote = ch; continue; }
        if (ch == '@' && i + 1 < offset && document->text[i + 1] == '[') {
            opening = i + 2;
            item_start = opening;
            parens = 0;
            ++i;
            continue;
        }
        if (opening == SIZE_MAX) continue;
        if (ch == '(') { ++parens; continue; }
        if (ch == ')' && parens) { --parens; continue; }
        if (ch == ']' && !parens) {
            opening = SIZE_MAX;
            item_start = SIZE_MAX;
            continue;
        }
        if (ch == ',' && !parens) item_start = i + 1;
    }

    if (opening == SIZE_MAX || item_start == SIZE_MAX) return NULL;
    size_t prefix = offset;
    while (prefix > item_start) {
        unsigned char ch = (unsigned char)document->text[prefix - 1];
        if (!(isalnum(ch) || ch == '_')) break;
        --prefix;
    }
    for (size_t i = item_start; i < prefix; ++i)
        if (!isspace((unsigned char)document->text[i])) return NULL;
    return dup_n(document->text + prefix, offset - prefix);
}

static GroveCompletionRequest completion_request(const GroveLspDocument *document, GroveLspPosition position) {
    GroveCompletionRequest request = { .kind = GROVE_COMPLETION_VISIBLE };
    if (!document) return request;
    request.offset = grove_lsp_position_to_offset(document, position);
    request.prefix = compiler_directive_prefix(document, request.offset);
    if (request.prefix) {
        request.kind = GROVE_COMPLETION_COMPILER_DIRECTIVE;
        return request;
    }
    uint32_t line = position.line;
    size_t use_end = 0;
    if (line_is_use(document, line, &use_end) && request.offset >= use_end) {
        char *fragment = trim_dup(document->text + use_end, request.offset - use_end);
        if (!fragment) return request;
        char *semicolon = strchr(fragment, ';'); if (semicolon) *semicolon = '\0';
        char *as = strstr(fragment, " as "); if (as) *as = '\0';
        char *dot = strrchr(fragment, '.');
        if (dot) {
            *dot = '\0';
            request.kind = GROVE_COMPLETION_USE_SYMBOL;
            request.module_path = trim_dup(fragment, strlen(fragment));
            request.prefix = trim_dup(dot + 1, strlen(dot + 1));
        } else {
            char *colon = strrchr(fragment, ':');
            request.kind = GROVE_COMPLETION_USE_MODULE;
            if (colon) {
                *colon = '\0';
                request.module_path = trim_dup(fragment, strlen(fragment));
                request.prefix = trim_dup(colon + 1, strlen(colon + 1));
            } else {
                request.module_path = strdup("");
                request.prefix = trim_dup(fragment, strlen(fragment));
            }
        }
        free(fragment);
        return request;
    }

    char *chain = string_before_cursor(document, request.offset);
    if (chain && strchr(chain, '.')) {
        char *dot = strrchr(chain, '.');
        *dot = '\0';
        if (*chain) {
            request.kind = GROVE_COMPLETION_MEMBER;
            request.qualifier = strdup(chain);
            request.prefix = strdup(dot + 1);
            free(chain);
            return request;
        }
    }
    if (chain && strchr(chain, ':')) {
        char *colon = strrchr(chain, ':');
        if (cursor_is_type_annotation(document, request.offset)) {
            request.kind = GROVE_COMPLETION_VISIBLE;
            request.prefix = strdup(colon + 1);
            free(chain);
            return request;
        }
        *colon = '\0';
        request.kind = GROVE_COMPLETION_QUALIFIED;
        request.qualifier = strdup(chain);
        request.prefix = strdup(colon + 1);
        free(chain);
        return request;
    }
    request.prefix = chain;
    return request;
}

static char *owner_base_copy(const char *owner) {
    if (!owner) return NULL;
    while (*owner == '&' || *owner == '*') ++owner;
    const char *last = strrchr(owner, ':');
    if (last && last[1]) owner = last + 1;
    size_t n = 0;
    while (owner[n] && owner[n] != '<' && !isspace((unsigned char)owner[n])) ++n;
    return dup_n(owner, n);
}

static bool owner_text_matches(const char *text, const char *owner) {
    char *left = owner_base_copy(text);
    char *right = owner_base_copy(owner);
    bool result = left && right && strcmp(left, right) == 0;
    free(left); free(right);
    return result;
}

static char *external_method_owner(const GroveLspDocument *document, const GroveLspToken *needle) {
    if (!document || !needle) return NULL;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (!token_text(document, &document->tokens[i], "fun")) continue;
        int receiver = next_code_token(document, (int)i);
        int separator = receiver >= 0 ? next_code_token(document, receiver) : -1;
        int member = separator >= 0 ? next_code_token(document, separator) : -1;
        if (receiver < 0 || separator < 0 || member < 0 || &document->tokens[member] != needle ||
            !(token_text(document, &document->tokens[separator], ":") || token_text(document, &document->tokens[separator], "."))) continue;
        return trim_dup(document->text + document->tokens[receiver].start,
                        document->tokens[separator].start - document->tokens[receiver].start);
    }
    return NULL;
}

static char *impl_owner_for_token(const GroveLspDocument *document, const GroveLspToken *needle) {
    if (!document || !needle) return NULL;
    int opens[128]; int depth = 0;
    for (size_t i = 0; i < document->tokens_len && &document->tokens[i] != needle; ++i) {
        if (token_text(document, &document->tokens[i], "{")) { if (depth < 128) opens[depth++] = (int)i; }
        else if (token_text(document, &document->tokens[i], "}") && depth) --depth;
    }
    for (int d = depth - 1; d >= 0; --d) {
        int open = opens[d], impl = -1;
        for (int p = open - 1; p >= 0; --p) {
            if (token_text(document, &document->tokens[p], "impl")) { impl = p; break; }
            if (token_text(document, &document->tokens[p], "}") || token_text(document, &document->tokens[p], ";")) break;
        }
        if (impl < 0) continue;
        int for_at = -1;
        for (int p = impl + 1; p < open; p = next_code_token(document, p))
            if (token_text(document, &document->tokens[p], "for")) { for_at = p; break; }
        int first = for_at >= 0 ? next_code_token(document, for_at) : -1;
        int last = prev_code_token(document, open);
        if (first >= 0 && last >= first)
            return trim_dup(document->text + document->tokens[first].start,
                            document->tokens[last].end - document->tokens[first].start);
    }
    return NULL;
}

static bool declaration_has_owner(const GroveLspDocument *document, const GroveLspToken *needle, const char *owner) {
    if (!document || !needle || !owner) return false;
    char *external = external_method_owner(document, needle);
    bool external_match = external && owner_text_matches(external, owner);
    free(external);
    if (external_match) return true;
    char *impl_owner = impl_owner_for_token(document, needle);
    bool impl_match = impl_owner && owner_text_matches(impl_owner, owner);
    free(impl_owner);
    if (impl_match) return true;

    const GroveLspToken *owners[128] = {0};
    const GroveLspToken *pending = NULL;
    unsigned depth = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        const GroveLspToken *token = &document->tokens[i];
        if (token == needle) {
            for (int at = (int)depth; at >= 0; --at)
                if (owners[at] && token_name_eq(document, owners[at], owner)) return true;
            return false;
        }
        if (token_text(document, token, "struct") || token_text(document, token, "data") || token_text(document, token, "enum") || token_text(document, token, "trait")) {
            for (size_t next = i + 1; next < document->tokens_len; ++next) {
                if (document->tokens[next].lex_kind == GROVE_LSP_LEX_COMMENT) continue;
                pending = document->tokens[next].is_identifier ? &document->tokens[next] : NULL;
                break;
            }
            continue;
        }
        if (token_text(document, token, "{")) {
            if (depth + 1 < sizeof(owners) / sizeof(owners[0])) owners[++depth] = pending;
            pending = NULL;
            continue;
        }
        if (token_text(document, token, "}")) {
            if (depth) owners[depth--] = NULL;
            continue;
        }
    }
    return false;
}

static char *call_insert_text(const GroveLspDocument *document, const GroveLspToken *token,
                              const char *name, bool *snippet_out) {
    if (snippet_out) *snippet_out = false;
    if (!document || !token || !name ||
        (token->symbol_kind != GROVE_LSP_SYMBOL_FUNCTION && token->symbol_kind != GROVE_LSP_SYMBOL_METHOD)) return NULL;
    int fun = -1;
    for (int i = (int)(token - document->tokens); i >= 0; --i) {
        if (document->tokens[i].line != token->line) break;
        if (token_text(document, &document->tokens[i], "fun")) { fun = i; break; }
    }
    if (fun < 0) return NULL;
    int open = -1;
    for (int i = fun + 1; i >= 0 && i < (int)document->tokens_len; i = next_code_token(document, i)) {
        if (token_text(document, &document->tokens[i], "(")) { open = i; break; }
        if (token_text(document, &document->tokens[i], "{") || token_text(document, &document->tokens[i], ";")) return NULL;
    }
    if (open < 0) return NULL;
    int close = open, depth = 0;
    for (int i = open; i >= 0 && i < (int)document->tokens_len; i = next_code_token(document, i)) {
        if (token_text(document, &document->tokens[i], "(")) ++depth;
        else if (token_text(document, &document->tokens[i], ")") && --depth == 0) { close = i; break; }
    }
    if (close <= open) return NULL;

    char **parameters = NULL;
    size_t parameters_len = 0, parameters_cap = 0;
    bool expect_name = true;
    int nested = 0;
    for (int i = open + 1; i < close; ++i) {
        GroveLspToken *part = &document->tokens[i];
        if (part->lex_kind == GROVE_LSP_LEX_COMMENT) continue;
        if (token_text(document, part, "(") || token_text(document, part, "[") || token_text(document, part, "<")) { ++nested; continue; }
        if ((token_text(document, part, ")") || token_text(document, part, "]") || token_text(document, part, ">")) && nested) { --nested; continue; }
        if (nested == 0 && token_text(document, part, ",")) { expect_name = true; continue; }
        if (!expect_name || !part->is_identifier) continue;
        char *parameter = grove_lsp_token_name(document, part);
        expect_name = false;
        if (!parameter || strcmp(parameter, "self") == 0) { free(parameter); continue; }
        if (parameters_len == parameters_cap) {
            size_t next = parameters_cap ? parameters_cap * 2 : 4;
            char **grown = realloc(parameters, next * sizeof(*grown));
            if (!grown) abort();
            parameters = grown; parameters_cap = next;
        }
        parameters[parameters_len++] = parameter;
    }
    size_t capacity = strlen(name) + 4;
    for (size_t i = 0; i < parameters_len; ++i) capacity += strlen(parameters[i]) + 16;
    char *out = malloc(capacity);
    if (!out) abort();
    size_t at = (size_t)snprintf(out, capacity, "%s(", name);
    for (size_t i = 0; i < parameters_len; ++i) {
        if (i) out[at++] = ',' , out[at++] = ' ';
        at += (size_t)snprintf(out + at, capacity - at, "${%zu:%s}", i + 1, parameters[i]);
        free(parameters[i]);
    }
    free(parameters);
    out[at++] = ')'; out[at] = '\0';
    if (snippet_out) *snippet_out = parameters_len != 0;
    return out;
}

static void append_declaration_item(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                    GroveLspDocument *document, GroveLspToken *token,
                                    const char *prefix, unsigned rank, bool invocation) {
    if (!document || !token) return;
    char *name = grove_lsp_token_name(document, token);
    if (!name) return;
    char fallback_detail[1024];
    snprintf(fallback_detail, sizeof(fallback_detail), "%s — %s", kind_name(token->symbol_kind), document->path ? document->path : "Grove source");
    char *signature = grove_lsp_symbol_signature(document, token);
    char *documentation = grove_lsp_symbol_documentation(document, token);
    bool snippet = false;
    char *insert = invocation ? call_insert_text(document, token, name, &snippet) : NULL;
    append_completion_ex(items, len, cap, name, token->symbol_kind,
                         signature && *signature ? signature : fallback_detail,
                         documentation && *documentation ? documentation : (document->path ? document->path : NULL),
                         prefix, rank, insert ? insert : name, snippet);
    free(insert);
    free(signature);
    free(documentation);
    free(name);
}

static void append_declarations(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                GroveLspDocument *document, const char *owner,
                                bool public_only, const char *prefix, unsigned rank,
                                bool invocation) {
    if (!document) return;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (!token->declaration) continue;
        if (public_only && !token->is_public && token->symbol_kind != GROVE_LSP_SYMBOL_ENUM_MEMBER) continue;
        if (owner && !declaration_has_owner(document, token, owner)) continue;
        if (!owner && (token->symbol_kind == GROVE_LSP_SYMBOL_METHOD || token->symbol_kind == GROVE_LSP_SYMBOL_PROPERTY)) continue;
        append_declaration_item(items, len, cap, document, token, prefix, rank, invocation);
    }
}

static bool local_declaration_visible(const GroveLspToken *token, size_t offset) {
    if (!token) return false;
    if (token->symbol_kind != GROVE_LSP_SYMBOL_VARIABLE && token->symbol_kind != GROVE_LSP_SYMBOL_CONSTANT) return true;
    return token->start < offset && token->scope_start <= offset && offset <= token->scope_end;
}

static void append_visible_declarations(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                        GroveLspDocument *document, size_t offset,
                                        const char *prefix, unsigned rank) {
    if (!document) return;
    /* Walk locals backwards: the nearest valid binding wins, so shadowed
       names never surface as the outer value. Top-level declarations are then
       appended normally and remain usable before their textual declaration. */
    for (int i = token_index_before_offset(document, offset); i >= 0; --i) {
        GroveLspToken *token = &document->tokens[i];
        if (!token->declaration ||
            (token->symbol_kind != GROVE_LSP_SYMBOL_VARIABLE && token->symbol_kind != GROVE_LSP_SYMBOL_CONSTANT) ||
            !local_declaration_visible(token, offset)) continue;
        append_declaration_item(items, len, cap, document, token, prefix, rank, true);
    }
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (!token->declaration || token->symbol_kind == GROVE_LSP_SYMBOL_VARIABLE ||
            token->symbol_kind == GROVE_LSP_SYMBOL_CONSTANT || token->symbol_kind == GROVE_LSP_SYMBOL_METHOD ||
            token->symbol_kind == GROVE_LSP_SYMBOL_PROPERTY) continue;
        append_declaration_item(items, len, cap, document, token, prefix, rank, true);
    }
}

static bool module_path_is_child(const char *candidate, const char *parent, const char **child_out) {
    if (!candidate || !parent || !*parent) return false;
    size_t n = strlen(parent);
    if (strncmp(candidate, parent, n) != 0 || candidate[n] != ':') return false;
    const char *child = candidate + n + 1;
    if (!*child) return false;
    if (child_out) *child_out = child;
    return true;
}

static void append_module_children(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                   GroveLspWorkspace *workspace, GroveLspDocument *context,
                                   const char *parent, const char *prefix) {
    if (!parent || !*parent) {
        append_completion(items, len, cap, "std", GROVE_LSP_SYMBOL_NAMESPACE, "Grove standard library", "SDK namespace", prefix, 0);
        append_completion(items, len, cap, "core", GROVE_LSP_SYMBOL_NAMESPACE, "Grove core library", "SDK namespace", prefix, 0);
        append_completion(items, len, cap, "super", GROVE_LSP_SYMBOL_NAMESPACE, "Current module directory", "Local module namespace", prefix, 0);
        append_completion(items, len, cap, "root", GROVE_LSP_SYMBOL_NAMESPACE, "Workspace root", "Editor-selected module namespace", prefix, 0);
        return;
    }

    /* Enumerate only the namespace being completed. This is intentionally not
       an index refresh: a `root:` completion may inspect one directory but it
       never walks sibling trees, follows symlinks, or loads every .gv file. */
    GroveLspModuleChild *children = NULL;
    size_t child_limit = *len < GROVE_LSP_COMPLETION_ITEM_LIMIT
        ? GROVE_LSP_COMPLETION_ITEM_LIMIT - *len : 0;
    size_t child_count = grove_lsp_workspace_list_module_children(workspace, context, parent,
                                                                    child_limit, &children);
    for (size_t i = 0; i < child_count; ++i) {
        char detail[1024];
        snprintf(detail, sizeof(detail), "%s %s:%s",
                 children[i].is_namespace ? "namespace" : "module", parent, children[i].name);
        append_completion(items, len, cap, children[i].name, GROVE_LSP_SYMBOL_NAMESPACE,
                          detail, children[i].is_namespace ? "module namespace" : "Grove source module",
                          prefix, 0);
    }
    grove_lsp_workspace_module_children_dispose(children, child_count);

    /* Already-loaded source graph entries may include an overlay or an exact
       import whose file disappeared from disk while it remains open. Keep
       those completions visible, but never trigger a workspace scan here. */
    bool root_subtree = strcmp(parent, "root") == 0 || strncmp(parent, "root:", 5) == 0;
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *doc = workspace->documents[d];
        char *path = root_subtree ? document_root_module_path(workspace, doc)
                                  : document_module_path(workspace, context, doc);
        const char *child = NULL;
        if (!path || !module_path_is_child(path, parent, &child)) { free(path); continue; }
        const char *colon = strchr(child, ':');
        size_t n = colon ? (size_t)(colon - child) : strlen(child);
        char *label = dup_n(child, n);
        char detail[1024]; snprintf(detail, sizeof(detail), "module %s:%s", parent, label);
        append_completion(items, len, cap, label, GROVE_LSP_SYMBOL_NAMESPACE, detail, doc->path, prefix, 0);
        free(label);
        free(path);
    }
}

static bool type_document_contains(GroveLspDocument *document, const char *name) {
    if (!document || !name) return false;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (!token->declaration || !token_name_eq(document, token, name)) continue;
        if (token->symbol_kind == GROVE_LSP_SYMBOL_STRUCT || token->symbol_kind == GROVE_LSP_SYMBOL_ENUM ||
            token->symbol_kind == GROVE_LSP_SYMBOL_INTERFACE) return true;
    }
    return false;
}

static GroveLspDocument *find_type_document(GroveLspWorkspace *workspace, const char *type) {
    if (!workspace || !type) return NULL;
    for (size_t i = 0; i < workspace->documents_len; ++i)
        if (type_document_contains(workspace->documents[i], type)) return workspace->documents[i];
    return NULL;
}

static char *strip_generic_and_space(const char *text) {
    if (!text) return NULL;
    char *out = strdup(text);
    if (!out) return NULL;
    unsigned depth = 0;
    size_t write = 0;
    for (size_t read = 0; out[read]; ++read) {
        char ch = out[read];
        if (ch == '<') { ++depth; continue; }
        if (ch == '>') { if (depth) --depth; continue; }
        if (!depth && !isspace((unsigned char)ch)) out[write++] = ch;
    }
    out[write] = '\0';
    return out;
}

static GroveLspDocument *resolve_type_document(GroveLspWorkspace *workspace,
                                                GroveLspDocument *context,
                                                const char *type_expr,
                                                char **owner_out) {
    if (owner_out) *owner_out = NULL;
    char *clean = strip_generic_and_space(type_expr);
    if (!clean || !*clean) { free(clean); return NULL; }
    char *last = strrchr(clean, ':');
    char *owner = last ? last + 1 : clean;
    GroveLspDocument *doc = NULL;
    if (last) {
        *last = '\0';
        char *alias_path = grove_lsp_document_module_for_alias(context, clean);
        if (alias_path) {
            doc = grove_lsp_workspace_find_module(workspace, context, alias_path);
            free(alias_path);
        }
        if (!doc) doc = grove_lsp_workspace_find_module(workspace, context, clean);
        *last = ':';
    }
    /* A same-file type wins over an equally named declaration loaded from a
       sibling/test/SDK document. This keeps completion aligned with lexical
       source resolution in ordinary projects. */
    if (!doc && context && type_document_contains(context, owner)) doc = context;
    if (!doc) doc = find_type_document(workspace, owner);
    if (doc && !type_document_contains(doc, owner)) doc = find_type_document(workspace, owner);
    if (doc && owner_out) *owner_out = strdup(owner);
    free(clean);
    return doc;
}

static int find_type_declaration(const GroveLspDocument *document, const char *owner) {
    if (!document || !owner) return -1;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        const GroveLspToken *tok = &document->tokens[i];
        if (tok->declaration && token_name_eq(document, tok, owner) &&
            (tok->symbol_kind == GROVE_LSP_SYMBOL_STRUCT || tok->symbol_kind == GROVE_LSP_SYMBOL_ENUM || tok->symbol_kind == GROVE_LSP_SYMBOL_INTERFACE)) return (int)i;
    }
    return -1;
}

static int find_body_open(const GroveLspDocument *document, int decl_at) {
    if (!document || decl_at < 0) return -1;
    for (size_t i = (size_t)decl_at + 1; i < document->tokens_len; ++i) {
        if (token_text(document, &document->tokens[i], "{")) return (int)i;
        if (token_text(document, &document->tokens[i], ";")) break;
    }
    return -1;
}

static int find_matching_close(const GroveLspDocument *document, int open_at) {
    if (!document || open_at < 0) return -1;
    int depth = 0;
    for (size_t i = (size_t)open_at; i < document->tokens_len; ++i) {
        if (token_text(document, &document->tokens[i], "{")) ++depth;
        else if (token_text(document, &document->tokens[i], "}") && --depth == 0) return (int)i;
    }
    return -1;
}

static bool is_field_at(const GroveLspDocument *document, int at, int body_open, int body_close) {
    if (!document || at <= body_open || at >= body_close || !document->tokens[at].is_identifier) return false;
    int next = next_code_token(document, at);
    if (next < 0 || !token_text(document, &document->tokens[next], ":")) return false;
    int previous = prev_code_token(document, at);
    if (previous < body_open) return false;
    if (token_text(document, &document->tokens[previous], "pub")) previous = prev_code_token(document, previous);
    if (previous == body_open || token_text(document, &document->tokens[previous], ",") || token_text(document, &document->tokens[previous], ";")) return true;
    return false;
}

static bool literal_has_field(const GroveLspDocument *literal, int open_at, size_t offset, const char *name) {
    if (!literal || !name) return false;
    int depth = 0;
    for (size_t i = (size_t)open_at + 1; i < literal->tokens_len; ++i) {
        const GroveLspToken *token = &literal->tokens[i];
        if (token->start >= offset) break;
        if (token_text(literal, token, "{")) { ++depth; continue; }
        if (token_text(literal, token, "}")) { if (depth == 0) break; --depth; continue; }
        if (depth == 0 && token_name_eq(literal, token, name)) {
            int next = next_code_token(literal, (int)i);
            if (next >= 0 && token_text(literal, &literal->tokens[next], ":")) return true;
        }
    }
    return false;
}

static char *field_type_text(const GroveLspDocument *document, int field_at, int body_close) {
    int colon = next_code_token(document, field_at);
    if (colon < 0) return NULL;
    int end = colon;
    for (int i = colon + 1; i < body_close; ++i) {
        if (token_text(document, &document->tokens[i], ",") || token_text(document, &document->tokens[i], ";") ||
            document->tokens[i].line != document->tokens[colon].line) { end = i - 1; break; }
        end = i;
    }
    if (end <= colon) return NULL;
    return trim_dup(document->text + document->tokens[colon + 1].start,
                    document->tokens[end].end - document->tokens[colon + 1].start);
}

static void append_type_fields(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                               GroveLspDocument *type_doc, const char *owner,
                               const GroveLspDocument *literal, int literal_open, size_t offset,
                               const char *prefix, unsigned rank) {
    int decl = find_type_declaration(type_doc, owner);
    int open = find_body_open(type_doc, decl);
    int close = find_matching_close(type_doc, open);
    if (open < 0 || close < 0) return;
    int nesting = 0;
    int parameters = 0;
    for (int i = open + 1; i < close; ++i) {
        if (token_text(type_doc, &type_doc->tokens[i], "(")) { ++parameters; continue; }
        if (token_text(type_doc, &type_doc->tokens[i], ")") && parameters) { --parameters; continue; }
        if (token_text(type_doc, &type_doc->tokens[i], "{")) { ++nesting; continue; }
        if (token_text(type_doc, &type_doc->tokens[i], "}") && nesting) { --nesting; continue; }
        /* Only direct aggregate members are fields.  Parameter declarations,
           locals and nested expressions inside method bodies are not members
           of the receiver and must never leak into `value.` completion. */
        if (nesting != 0 || parameters != 0 || !is_field_at(type_doc, i, open, close)) continue;
        char *name = grove_lsp_token_name(type_doc, &type_doc->tokens[i]);
        if (!name) continue;
        if (literal && literal_has_field(literal, literal_open, offset, name)) { free(name); continue; }
        char *type = field_type_text(type_doc, i, close);
        char detail[1024];
        snprintf(detail, sizeof(detail), "field %s: %s", owner, type && *type ? type : "_");
        if (literal) {
            char snippet[1024];
            snprintf(snippet, sizeof(snippet), "%s: ${1:%s},", name, type && *type ? type : "value");
            append_snippet(items, len, cap, name, GROVE_LSP_SYMBOL_PROPERTY, detail,
                           type_doc->path, prefix, rank, snippet);
        } else {
            append_completion(items, len, cap, name, GROVE_LSP_SYMBOL_PROPERTY, detail,
                              type_doc->path, prefix, rank);
        }
        free(name); free(type);
    }
}

static void append_module_exports(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                  GroveLspWorkspace *workspace, GroveLspDocument *context,
                                  const char *path, const char *prefix, unsigned rank) {
    GroveLspDocument *module = grove_lsp_workspace_find_module(workspace, context, path);
    if (module) append_declarations(items, len, cap, module, NULL, true, prefix, rank, false);
}

typedef struct GroveCompletionImport {
    char *path;
    char *alias;
    char **selected;
    size_t selected_len;
    bool wildcard;
} GroveCompletionImport;

static void completion_import_dispose(GroveCompletionImport *spec) {
    if (!spec) return;
    free(spec->path);
    free(spec->alias);
    for (size_t i = 0; i < spec->selected_len; ++i) free(spec->selected[i]);
    free(spec->selected);
    *spec = (GroveCompletionImport){0};
}

static void completion_import_add_selected(GroveCompletionImport *spec, const char *text, size_t len) {
    char *name = trim_dup(text, len);
    if (!name || !*name) { free(name); return; }
    char **grown = realloc(spec->selected, (spec->selected_len + 1) * sizeof(*grown));
    if (!grown) abort();
    spec->selected = grown;
    spec->selected[spec->selected_len++] = name;
}

static GroveCompletionImport parse_import_line(const GroveLspDocument *document, uint32_t line) {
    GroveCompletionImport spec = {0};
    size_t use_end = 0;
    if (!line_is_use(document, line, &use_end)) return spec;
    size_t end = line_end(document, use_end);
    char *fragment = trim_dup(document->text + use_end, end - use_end);
    if (!fragment) return spec;
    char *comment = strstr(fragment, "//"); if (comment) *comment = '\0';
    size_t n = strlen(fragment);
    while (n && (isspace((unsigned char)fragment[n - 1]) || fragment[n - 1] == ';')) fragment[--n] = '\0';
    char *as = strstr(fragment, " as ");
    if (as) { *as = '\0'; spec.alias = trim_dup(as + 4, strlen(as + 4)); }
    n = strlen(fragment);
    if (n >= 2 && (strcmp(fragment + n - 2, ":*") == 0 || strcmp(fragment + n - 2, ".*") == 0)) {
        /* Both `module:*` and `module.*` occur in Grove sources.  Treat the
           wildcard as import syntax, never as a fictitious symbol named `*`. */
        fragment[n - 2] = '\0';
        spec.wildcard = true;
    } else {
        char *brace_open = strstr(fragment, ".{");
        char *brace_close = brace_open ? strrchr(brace_open + 2, '}') : NULL;
        if (brace_open && brace_close && brace_close[1] == '\0') {
            *brace_open = '\0';
            const char *part = brace_open + 2;
            int depth = 0;
            for (const char *at = part; at <= brace_close; ++at) {
                char ch = at < brace_close ? *at : ',';
                if (ch == '<' || ch == '(' || ch == '[') ++depth;
                else if ((ch == '>' || ch == ')' || ch == ']') && depth) --depth;
                if (ch == ',' && depth == 0) { completion_import_add_selected(&spec, part, (size_t)(at - part)); part = at + 1; }
            }
        } else {
            char *dot = strrchr(fragment, '.');
            if (dot) { *dot = '\0'; completion_import_add_selected(&spec, dot + 1, strlen(dot + 1)); }
        }
    }
    spec.path = trim_dup(fragment, strlen(fragment));
    free(fragment);
    return spec;
}

static void append_imported_visibility(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                       GroveLspWorkspace *workspace, GroveLspDocument *context,
                                       GroveLspDocument *source, const char *prefix,
                                       bool include_namespaces, unsigned rank) {
    if (!source) return;
    uint32_t last = UINT32_MAX;
    for (size_t i = 0; i < source->tokens_len; ++i) {
        GroveLspToken *token = &source->tokens[i];
        if (token->line == last || !token_text(source, token, "use")) continue;
        last = token->line;
        GroveCompletionImport imported = parse_import_line(source, token->line);
        if (!imported.path || !*imported.path) { completion_import_dispose(&imported); continue; }
        GroveLspDocument *module = grove_lsp_workspace_find_module(workspace, context, imported.path);
        if (include_namespaces && !imported.selected_len && !imported.wildcard) {
            const char *implicit = strrchr(imported.path, ':');
            implicit = implicit ? implicit + 1 : imported.path;
            const char *label = imported.alias && *imported.alias ? imported.alias : implicit;
            char detail[1024]; snprintf(detail, sizeof(detail), "module %s", imported.path);
            append_completion(items, len, cap, label, GROVE_LSP_SYMBOL_NAMESPACE, detail,
                              module && module->path ? module->path : NULL, prefix, rank);
        }
        if (module) {
            for (size_t selected = 0; selected < imported.selected_len; ++selected) {
                for (size_t t = 0; t < module->tokens_len; ++t) {
                    GroveLspToken *decl = &module->tokens[t];
                    if (!decl->declaration || !decl->is_public || !token_name_eq(module, decl, imported.selected[selected])) continue;
                    append_declaration_item(items, len, cap, module, decl, prefix, rank, true);
                }
            }
            if (imported.wildcard) append_declarations(items, len, cap, module, NULL, true, prefix, rank, true);
        }
        completion_import_dispose(&imported);
    }
}

static void append_primitive_types(GroveLspCompletionItem **items, size_t *len, size_t *cap, const char *prefix, unsigned rank) {
    size_t count = 0;
    const char *const *types = grove_analysis_builtin_type_names(&count);
    for (size_t i = 0; i < count; ++i)
        append_completion(items, len, cap, types[i], GROVE_LSP_SYMBOL_STRUCT,
                          "compiler primitive type", "Defined by the Grove compiler", prefix, rank);
}

static void append_compiler_directives(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                       const char *prefix) {
    size_t count = 0;
    const GroveCompilerDirective *directives = grove_analysis_compiler_directives(&count);
    for (size_t i = 0; i < count; ++i)
        append_snippet(items, len, cap, directives[i].name, GROVE_LSP_SYMBOL_MACRO,
                       directives[i].detail, directives[i].documentation, prefix, 0,
                       directives[i].snippet);
}

static void append_indexed_types(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                 GroveLspWorkspace *workspace, const char *prefix, unsigned rank) {
    if (!workspace) return;
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *doc = workspace->documents[d];
        for (size_t t = 0; t < doc->tokens_len; ++t) {
            GroveLspToken *tok = &doc->tokens[t];
            if (!tok->declaration || (tok->symbol_kind != GROVE_LSP_SYMBOL_STRUCT &&
                                      tok->symbol_kind != GROVE_LSP_SYMBOL_ENUM &&
                                      tok->symbol_kind != GROVE_LSP_SYMBOL_INTERFACE)) continue;
            if (doc->is_sdk && !tok->is_public) continue;
            char *name = grove_lsp_token_name(doc, tok);
            if (!name) continue;
            char detail[1024];
            snprintf(detail, sizeof(detail), "%s — %s", kind_name(tok->symbol_kind), doc->path ? doc->path : "Grove source");
            append_completion(items, len, cap, name, tok->symbol_kind, detail, doc->path, prefix, rank);
            free(name);
        }
    }
}

static void append_traits(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                          GroveLspWorkspace *workspace, const char *prefix, unsigned rank) {
    for (size_t d = 0; d < workspace->documents_len; ++d)
        for (size_t t = 0; t < workspace->documents[d]->tokens_len; ++t) {
            GroveLspToken *tok = &workspace->documents[d]->tokens[t];
            if (!tok->declaration || tok->symbol_kind != GROVE_LSP_SYMBOL_INTERFACE) continue;
            char *name = grove_lsp_token_name(workspace->documents[d], tok);
            if (!name) continue;
            append_completion(items, len, cap, name, GROVE_LSP_SYMBOL_INTERFACE, "trait", workspace->documents[d]->path, prefix, rank);
            free(name);
        }
}

static bool cursor_inside_struct_literal(GroveLspWorkspace *workspace, GroveLspDocument *document,
                                         size_t offset, GroveLspDocument **type_doc_out,
                                         char **owner_out, int *open_out) {
    if (type_doc_out) *type_doc_out = NULL;
    if (owner_out) *owner_out = NULL;
    if (open_out) *open_out = -1;
    int stack[256]; int depth = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (document->tokens[i].start >= offset) break;
        if (token_text(document, &document->tokens[i], "{")) {
            if (depth < (int)(sizeof(stack) / sizeof(stack[0]))) stack[depth++] = (int)i;
        } else if (token_text(document, &document->tokens[i], "}") && depth) {
            --depth;
        }
    }
    if (!depth) return false;
    int open = stack[depth - 1];
    int before = prev_code_token(document, open);
    if (before < 0 || !document->tokens[before].is_identifier) return false;
    int start = before;
    for (;;) {
        int prev = prev_code_token(document, start);
        if (prev < 0 || !(document->tokens[prev].is_identifier || token_text(document, &document->tokens[prev], ":") ||
                          token_text(document, &document->tokens[prev], ">") || token_text(document, &document->tokens[prev], "<") ||
                          token_text(document, &document->tokens[prev], ","))) break;
        start = prev;
    }
    int declaration_keyword = prev_code_token(document, start);
    if (declaration_keyword >= 0 &&
        (token_text(document, &document->tokens[declaration_keyword], "struct") ||
         token_text(document, &document->tokens[declaration_keyword], "data") ||
         token_text(document, &document->tokens[declaration_keyword], "enum") ||
         token_text(document, &document->tokens[declaration_keyword], "trait") ||
         token_text(document, &document->tokens[declaration_keyword], "impl") ||
         token_text(document, &document->tokens[declaration_keyword], "fun") ||
         token_text(document, &document->tokens[declaration_keyword], "if") ||
         token_text(document, &document->tokens[declaration_keyword], "match") ||
         token_text(document, &document->tokens[declaration_keyword], "for"))) return false;
    char *expr = trim_dup(document->text + document->tokens[start].start,
                          document->tokens[before].end - document->tokens[start].start);
    char *owner = NULL;
    GroveLspDocument *type_doc = resolve_type_document(workspace, document, expr, &owner);
    free(expr);
    if (!type_doc || !owner) { free(owner); return false; }
    if (type_doc_out) *type_doc_out = type_doc;
    if (owner_out) *owner_out = owner; else free(owner);
    if (open_out) *open_out = open;
    return true;
}

static char *type_for_local(GroveLspWorkspace *workspace, GroveLspDocument *document, size_t offset, const char *name) {
    if (!workspace || !document || !name) return NULL;
    int end = token_index_before_offset(document, offset);
    for (int i = end; i >= 0; --i) {
        if (!token_text(document, &document->tokens[i], "var")) continue;
        int variable = next_code_token(document, i);
        if (variable < 0 || !token_name_eq(document, &document->tokens[variable], name)) continue;
        int next = next_code_token(document, variable);
        if (next < 0) continue;
        if (token_text(document, &document->tokens[next], ":")) {
            int type_start = next_code_token(document, next);
            int type_end = type_start;
            while (type_end >= 0 && type_end < (int)document->tokens_len && !token_text(document, &document->tokens[type_end], "=") &&
                   !token_text(document, &document->tokens[type_end], ";") && document->tokens[type_end].line == document->tokens[variable].line) {
                type_end = next_code_token(document, type_end);
            }
            int last = type_end >= 0 ? prev_code_token(document, type_end) : (int)document->tokens_len - 1;
            if (type_start >= 0 && last >= type_start) return trim_dup(document->text + document->tokens[type_start].start,
                document->tokens[last].end - document->tokens[type_start].start);
        }
        if (token_text(document, &document->tokens[next], "=")) {
            int expr = next_code_token(document, next);
            if (expr < 0) continue;
            int first_colon = -1, second_colon = -1, brace = -1;
            for (int p = expr; p >= 0 && p < (int)document->tokens_len && document->tokens[p].line == document->tokens[variable].line; p = next_code_token(document, p)) {
                if (token_text(document, &document->tokens[p], ":")) { if (first_colon < 0) first_colon = p; else { second_colon = p; break; } }
                if (token_text(document, &document->tokens[p], "{")) { brace = p; break; }
                if (token_text(document, &document->tokens[p], ";")) break;
            }
            int type_end = second_colon >= 0 ? prev_code_token(document, second_colon) : (brace >= 0 ? prev_code_token(document, brace) : -1);
            if (type_end >= expr && (first_colon >= 0 || document->tokens[expr].is_identifier))
                return trim_dup(document->text + document->tokens[expr].start,
                    document->tokens[type_end].end - document->tokens[expr].start);
        }
    }
    return NULL;
}

static char *enclosing_owner_type(GroveLspWorkspace *workspace, GroveLspDocument *document, size_t offset) {
    GroveLspDocument *owner_doc = NULL; char *owner = NULL; int open = -1;
    if (cursor_inside_struct_literal(workspace, document, offset, &owner_doc, &owner, &open)) return owner;
    (void)owner_doc;
    int stack[128]; int depth = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (document->tokens[i].start >= offset) break;
        if (token_text(document, &document->tokens[i], "{")) { if (depth < 128) stack[depth++] = (int)i; }
        else if (token_text(document, &document->tokens[i], "}") && depth) --depth;
    }
    for (int d = depth - 1; d >= 0; --d) {
        int open_at = stack[d];
        for (int p = open_at - 1; p >= 0; --p) {
            if (token_text(document, &document->tokens[p], "struct") || token_text(document, &document->tokens[p], "data") || token_text(document, &document->tokens[p], "enum")) {
                int name = next_code_token(document, p);
                if (name >= 0 && document->tokens[name].is_identifier) return grove_lsp_token_name(document, &document->tokens[name]);
            }
            if (token_text(document, &document->tokens[p], "}") || token_text(document, &document->tokens[p], ";")) break;
        }
    }
    return NULL;
}

static void append_member_completion(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                     GroveLspWorkspace *workspace, GroveLspDocument *document,
                                     size_t offset, const char *receiver, const char *prefix) {
    char *type_expr = grove_lsp_infer_expression_type(workspace, document, offset, receiver);
    /* Keep the older narrow binding path as a recovery fallback for an
       incomplete declaration that has not yet produced an inferable RHS. */
    if (!type_expr && strcmp(receiver, "self") == 0)
        type_expr = enclosing_owner_type(workspace, document, offset);
    if (!type_expr) type_expr = type_for_local(workspace, document, offset, receiver);
    if (!type_expr) return;
    char *owner = NULL;
    GroveLspDocument *type_doc = resolve_type_document(workspace, document, type_expr, &owner);
    free(type_expr);
    if (!type_doc || !owner) { free(owner); return; }
    /* Methods/constructors are ranked ahead of fields.  This gives `value.`
       a useful action-oriented list while retaining direct field access after
       the associated API surface. */
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *candidate = workspace->documents[d];
        append_declarations(items, len, cap, candidate, owner,
                            candidate != document, prefix, candidate == type_doc ? 0 : 1, true);
    }
    append_type_fields(items, len, cap, type_doc, owner, NULL, -1, offset, prefix, 2);
    free(owner);
}

typedef enum GroveAggregateBodyKind {
    GROVE_AGGREGATE_NONE,
    GROVE_AGGREGATE_STRUCT,
    GROVE_AGGREGATE_TRAIT,
    GROVE_AGGREGATE_ENUM,
    GROVE_AGGREGATE_IMPL,
} GroveAggregateBodyKind;

static GroveAggregateBodyKind enclosing_aggregate_body(const GroveLspDocument *document, size_t offset) {
    int stack[128]; int depth = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (document->tokens[i].start >= offset) break;
        if (token_text(document, &document->tokens[i], "{")) { if (depth < 128) stack[depth++] = (int)i; }
        else if (token_text(document, &document->tokens[i], "}") && depth) --depth;
    }
    for (int d = depth - 1; d >= 0; --d) {
        int open = stack[d];
        int stop = prev_code_token(document, open);
        for (int p = stop; p >= 0; --p) {
            if (token_text(document, &document->tokens[p], "struct") || token_text(document, &document->tokens[p], "data")) return GROVE_AGGREGATE_STRUCT;
            if (token_text(document, &document->tokens[p], "trait")) return GROVE_AGGREGATE_TRAIT;
            if (token_text(document, &document->tokens[p], "enum")) return GROVE_AGGREGATE_ENUM;
            if (token_text(document, &document->tokens[p], "impl")) return GROVE_AGGREGATE_IMPL;
            if (token_text(document, &document->tokens[p], "{") || token_text(document, &document->tokens[p], "}") || token_text(document, &document->tokens[p], ";")) break;
        }
    }
    return GROVE_AGGREGATE_NONE;
}

static bool line_contains_before(const GroveLspDocument *document, size_t offset, const char *needle) {
    size_t begin = line_start(document, offset);
    size_t n = offset - begin;
    char *line = dup_n(document->text + begin, n);
    bool found = line && strstr(line, needle);
    free(line);
    return found;
}

static void append_keyword_context(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                                   GroveLspWorkspace *workspace, GroveLspDocument *document,
                                   size_t offset, const char *prefix) {
    bool wants_impl = line_contains_before(document, offset, "impl ");
    bool wants_for = line_contains_before(document, offset, " for ");
    if (wants_impl && !wants_for) {
        append_traits(items, len, cap, workspace, prefix, 0);
        append_snippet(items, len, cap, "impl", GROVE_LSP_SYMBOL_MACRO, "trait implementation", "Implement a trait for a type", prefix, 1,
                       "impl ${1:Trait} for ${2:Type} {\n    ${0}\n}");
        return;
    }
    if (wants_impl && wants_for) {
        append_primitive_types(items, len, cap, prefix, 0);
        append_indexed_types(items, len, cap, workspace, prefix, 1);
        return;
    }

    int brace_depth = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (document->tokens[i].start >= offset) break;
        if (token_text(document, &document->tokens[i], "{")) ++brace_depth;
        else if (token_text(document, &document->tokens[i], "}") && brace_depth) --brace_depth;
    }
    GroveLspDocument *literal_doc = NULL; char *literal_owner = NULL; int literal_open = -1;
    if (cursor_inside_struct_literal(workspace, document, offset, &literal_doc, &literal_owner, &literal_open)) {
        append_type_fields(items, len, cap, literal_doc, literal_owner, document, literal_open, offset, prefix, 0);
        free(literal_owner);
        return;
    }

    bool type_position = line_contains_before(document, offset, ": ") || line_contains_before(document, offset, "-> ") ||
                         line_contains_before(document, offset, " for ") ||
                         (offset > 0 && document->text[offset - 1] == ':' && !line_contains_before(document, offset, "use "));
    if (type_position) {
        append_primitive_types(items, len, cap, prefix, 0);
        append_indexed_types(items, len, cap, workspace, prefix, 1);
        append_traits(items, len, cap, workspace, prefix, 2);
        return;
    }

    GroveAggregateBodyKind aggregate = enclosing_aggregate_body(document, offset);
    if (aggregate == GROVE_AGGREGATE_STRUCT || aggregate == GROVE_AGGREGATE_TRAIT || aggregate == GROVE_AGGREGATE_IMPL) {
        append_snippet(items, len, cap, "pub", GROVE_LSP_SYMBOL_MACRO, "public member", "Make the following member public", prefix, 0, "pub ${0}");
        append_snippet(items, len, cap, "fun", GROVE_LSP_SYMBOL_METHOD, "method declaration", "Declare an inherent or trait method", prefix, 0, "fun ${1:name}(self) -> ${2:()} {\n    ${0}\n}");
        append_snippet(items, len, cap, "inline", GROVE_LSP_SYMBOL_METHOD, "inline method declaration", "Declare a method that is always inlined at its call sites", prefix, 0, "inline fun ${1:name}(self) -> ${2:()} {\n    ${0}\n}");
        if (aggregate == GROVE_AGGREGATE_STRUCT)
            append_snippet(items, len, cap, "macro", GROVE_LSP_SYMBOL_MACRO, "associated macro", "Declare a type-associated declarative macro", prefix, 0,
                           "macro ${1:name} {\n    (${2:$value:expr}) => {\n        ${0}$value\n    }\n}");
        append_snippet(items, len, cap, "const", GROVE_LSP_SYMBOL_CONSTANT, "associated constant", "Declare a type-level constant", prefix, 0, "const ${1:NAME}: ${2:Type} = ${0}");
        if (aggregate == GROVE_AGGREGATE_TRAIT)
            append_snippet(items, len, cap, "type", GROVE_LSP_SYMBOL_TYPE_PARAMETER, "associated type", "Declare an associated type", prefix, 0, "type ${1:Name}");
        return;
    }
    if (aggregate == GROVE_AGGREGATE_ENUM) {
        append_snippet(items, len, cap, "Variant", GROVE_LSP_SYMBOL_ENUM_MEMBER, "enum variant", "Declare an enum variant", prefix, 0, "${1:Variant}");
        return;
    }

    if (brace_depth == 0) {
        append_snippet(items, len, cap, "use", GROVE_LSP_SYMBOL_NAMESPACE, "import module", "Import a module or public symbol", prefix, 0, "use ${1:std}:${2:module}");
        append_snippet(items, len, cap, "struct", GROVE_LSP_SYMBOL_STRUCT, "struct declaration", "Declare a struct", prefix, 0, "struct ${1:Name} {\n    ${2:field}: ${3:Type},\n}");
        append_snippet(items, len, cap, "data", GROVE_LSP_SYMBOL_STRUCT, "data declaration", "Declare a data type", prefix, 0, "data ${1:Name} {\n    ${0}\n}");
        append_snippet(items, len, cap, "enum", GROVE_LSP_SYMBOL_ENUM, "enum declaration", "Declare an enum", prefix, 0, "enum ${1:Name} {\n    ${2:Variant},\n}");
        append_snippet(items, len, cap, "trait", GROVE_LSP_SYMBOL_INTERFACE, "trait declaration", "Declare a trait", prefix, 0, "trait ${1:Name} {\n    ${0}\n}");
        append_snippet(items, len, cap, "impl", GROVE_LSP_SYMBOL_INTERFACE, "trait implementation", "Implement a trait", prefix, 0, "impl ${1:Trait} for ${2:Type} {\n    ${0}\n}");
        append_snippet(items, len, cap, "fun", GROVE_LSP_SYMBOL_FUNCTION, "function declaration", "Declare a function", prefix, 0, "fun ${1:name}(${2}) -> ${3:()} {\n    ${0}\n}");
        append_snippet(items, len, cap, "inline", GROVE_LSP_SYMBOL_FUNCTION, "inline function declaration", "Declare a typed function that is always inlined at call sites", prefix, 0, "inline fun ${1:name}(${2}) -> ${3:()} {\n    ${0}\n}");
        append_snippet(items, len, cap, "macro", GROVE_LSP_SYMBOL_MACRO, "declarative macro", "Declare a source-level macro", prefix, 0,
                       "macro ${1:name} {\n    (${2:$value:expr}) => {\n        ${0}$value\n    }\n}");
        append_snippet(items, len, cap, "const", GROVE_LSP_SYMBOL_CONSTANT, "constant declaration", "Declare a constant", prefix, 0, "const ${1:NAME}: ${2:Type} = ${0}");
        append_snippet(items, len, cap, "extern", GROVE_LSP_SYMBOL_FUNCTION, "foreign function", "Declare an external function", prefix, 0, "extern \"C\" fun ${1:name}(${2}) -> ${3:()} ");
        return;
    }

    append_snippet(items, len, cap, "var", GROVE_LSP_SYMBOL_VARIABLE, "mutable binding", "Declare a mutable binding", prefix, 0, "var ${1:name} = ${0}");
    append_snippet(items, len, cap, "const", GROVE_LSP_SYMBOL_CONSTANT, "constant binding", "Declare a constant binding", prefix, 0, "const ${1:name} = ${0}");
    append_snippet(items, len, cap, "inline", GROVE_LSP_SYMBOL_FUNCTION, "local inline function", "Declare a typed local function that is always inlined at call sites", prefix, 0, "inline fun ${1:name}(${2}) -> ${3:()} {\n    ${0}\n}");
    append_snippet(items, len, cap, "if", GROVE_LSP_SYMBOL_MACRO, "conditional", "Conditional branch", prefix, 0, "if ${1:condition} {\n    ${0}\n}");
    append_snippet(items, len, cap, "match", GROVE_LSP_SYMBOL_MACRO, "pattern match", "Match a value", prefix, 0, "match ${1:value} {\n    ${2:Pattern} => {\n        ${0}\n    },\n}");
    append_snippet(items, len, cap, "when", GROVE_LSP_SYMBOL_MACRO, "conditional selection", "Select an arm from a value or boolean conditions", prefix, 0, "when ${1:value} {\n    ${2:< condition} => ${0},\n    else => ${3:value},\n}");
    append_snippet(items, len, cap, "for", GROVE_LSP_SYMBOL_MACRO, "loop", "Iterate a range or iterable", prefix, 0, "for ${1:item} in ${2:iterable} {\n    ${0}\n}");
    append_snippet(items, len, cap, "defer", GROVE_LSP_SYMBOL_MACRO, "deferred cleanup", "Run an expression or block when the current scope exits", prefix, 0, "defer ${0}");
    append_snippet(items, len, cap, "delete", GROVE_LSP_SYMBOL_MACRO, "remove binding", "Remove a name or local function from the current lexical scope", prefix, 0, "delete ${0}");
    append_snippet(items, len, cap, "return", GROVE_LSP_SYMBOL_MACRO, "return", "Return from this function", prefix, 0, "return ${0}");
}

static void append_visible(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                           GroveLspWorkspace *workspace, GroveLspDocument *document,
                           size_t offset, const char *prefix) {
    /* A literal is intentionally exclusive: offering unrelated declarations
       while a field is expected makes the useful completion impossible to see. */
    GroveLspDocument *literal_doc = NULL; char *literal_owner = NULL; int literal_open = -1;
    if (cursor_inside_struct_literal(workspace, document, offset, &literal_doc, &literal_owner, &literal_open)) {
        append_type_fields(items, len, cap, literal_doc, literal_owner, document, literal_open, offset, prefix, 0);
        free(literal_owner);
        return;
    }
    bool impl_position = line_contains_before(document, offset, "impl ");
    bool type_position = line_contains_before(document, offset, ": ") ||
                         line_contains_before(document, offset, "-> ") ||
                         line_contains_before(document, offset, " for ") ||
                         (offset > 0 && document->text[offset - 1] == ':' && !line_contains_before(document, offset, "use "));
    append_keyword_context(items, len, cap, workspace, document, offset, prefix);
    if (impl_position || type_position) return;
    append_visible_declarations(items, len, cap, document, offset, prefix, 1);
    append_imported_visibility(items, len, cap, workspace, document, document, prefix, true, 2);
    GroveLspDocument *prelude = grove_lsp_workspace_prelude(workspace);
    append_imported_visibility(items, len, cap, workspace, document, prelude, prefix, true, 3);
}

static void append_qualified(GroveLspCompletionItem **items, size_t *len, size_t *cap,
                             GroveLspWorkspace *workspace, GroveLspDocument *document,
                             const char *qualifier, const char *prefix) {
    if (!qualifier || !*qualifier) return;
    GroveLspDocument *module = grove_lsp_workspace_find_module(workspace, document, qualifier);
    if (module) { append_declarations(items, len, cap, module, NULL, true, prefix, 0, true); return; }

    char *alias_path = grove_lsp_document_module_for_alias(document, qualifier);
    if (alias_path) {
        GroveLspDocument *alias_module = grove_lsp_workspace_find_module(workspace, document, alias_path);
        if (alias_module) append_declarations(items, len, cap, alias_module, NULL, true, prefix, 0, true);
        free(alias_path);
        return;
    }

    char *owner = NULL;
    GroveLspDocument *type = resolve_type_document(workspace, document, qualifier, &owner);
    if (!type) {
        /* Type-associated completion must work before a user has explicitly
           opened the SDK file that owns the type. Indexing is one-shot and
           cached by the workspace, so this discovers arbitrary core
           associated APIs without hardcoding names such as Vec or from. */
        free(owner);
        owner = NULL;
        grove_lsp_workspace_index_sdk(workspace);
        type = resolve_type_document(workspace, document, qualifier, &owner);
    }
    if (type && owner) {
        append_declarations(items, len, cap, type, owner, type != document, prefix, 0, true);
        free(owner);
        return;
    }
    free(owner);
}

size_t grove_lsp_collect_completions(GroveLspWorkspace *workspace,
                                     GroveLspDocument *document,
                                     GroveLspPosition position,
                                     GroveLspCompletionItem **out) {
    if (out) *out = NULL;
    if (!workspace || !document || !out) return 0;
    /* Normal expression completion must see the same implicit surface as the
       compiler, including wildcard imports in the configured prelude.  SDK
       indexing can grow the workspace, so reacquire the open snapshot by URI
       before reading its tokens. */
    char *document_uri = document->uri ? strdup(document->uri) : NULL;
    grove_lsp_workspace_index_sdk(workspace);
    if (document_uri) {
        GroveLspDocument *current = grove_lsp_workspace_find(workspace, document_uri);
        free(document_uri);
        if (!current) return 0;
        document = current;
    }
    GroveCompletionRequest request = completion_request(document, position);

    /* Source namespaces are listed directly by append_module_children. Only
     * the compiler-owned SDK is recursively indexed, and it can grow the
     * document array, so reacquire the active document after that operation. */
    bool refresh_sdk = request.kind == GROVE_COMPLETION_USE_MODULE && request.module_path &&
                       (strcmp(request.module_path, "std") == 0 || strcmp(request.module_path, "core") == 0);
    if (refresh_sdk) {
        char *uri = document->uri ? strdup(document->uri) : NULL;
        grove_lsp_workspace_index_sdk(workspace);
        document = uri ? grove_lsp_workspace_find(workspace, uri) : NULL;
        free(uri);
        if (!document) {
            request_dispose(&request);
            return 0;
        }
    }
    GroveLspCompletionItem *items = NULL;
    size_t len = 0, cap = 0;
    switch (request.kind) {
        case GROVE_COMPLETION_USE_MODULE:
            append_module_children(&items, &len, &cap, workspace, document,
                                   request.module_path ? request.module_path : "", request.prefix);
            break;
        case GROVE_COMPLETION_USE_SYMBOL:
            append_module_exports(&items, &len, &cap, workspace, document,
                                  request.module_path ? request.module_path : "", request.prefix, 0);
            break;
        case GROVE_COMPLETION_QUALIFIED:
            append_qualified(&items, &len, &cap, workspace, document, request.qualifier, request.prefix);
            break;
        case GROVE_COMPLETION_MEMBER:
            append_member_completion(&items, &len, &cap, workspace, document, request.offset,
                                     request.qualifier ? request.qualifier : "", request.prefix);
            break;
        case GROVE_COMPLETION_COMPILER_DIRECTIVE:
            append_compiler_directives(&items, &len, &cap, request.prefix);
            break;
        case GROVE_COMPLETION_VISIBLE:
        default:
            append_visible(&items, &len, &cap, workspace, document, request.offset, request.prefix);
            break;
    }
    request_dispose(&request);
    *out = items;
    return len;
}

#define _POSIX_C_SOURCE 200809L
#include "../server_internal.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define GROVE_LSP_INFER_DEPTH_LIMIT 24
#define GROVE_LSP_TYPE_BINDINGS_MAX 24

typedef struct GroveLspTypeBinding {
    char *parameter;
    char *argument;
} GroveLspTypeBinding;

typedef struct GroveLspTypeBindings {
    GroveLspTypeBinding items[GROVE_LSP_TYPE_BINDINGS_MAX];
    size_t len;
} GroveLspTypeBindings;

static bool token_text(const GroveLspDocument *document, const GroveLspToken *token, const char *text) {
    size_t n = strlen(text);
    return document && token && token->end >= token->start && token->end - token->start == n &&
           memcmp(document->text + token->start, text, n) == 0;
}

static bool token_name_eq(const GroveLspDocument *document, const GroveLspToken *token, const char *name) {
    size_t n = name ? strlen(name) : 0;
    return document && token && name && token->is_identifier && token->end >= token->start &&
           token->end - token->start == n && memcmp(document->text + token->start, name, n) == 0;
}

static char *dup_n(const char *text, size_t n) {
    char *out = malloc(n + 1);
    if (!out) return NULL;
    if (n) memcpy(out, text, n);
    out[n] = '\0';
    return out;
}

static char *trim_dup(const char *text, size_t n) {
    if (!text) return NULL;
    while (n && isspace((unsigned char)*text)) { ++text; --n; }
    while (n && isspace((unsigned char)text[n - 1])) --n;
    return dup_n(text, n);
}

static int previous_code_token(const GroveLspDocument *document, int at) {
    for (int i = at - 1; i >= 0; --i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return i;
    return -1;
}

static int next_code_token(const GroveLspDocument *document, int at) {
    for (size_t i = (size_t)at + 1; document && i < document->tokens_len; ++i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return (int)i;
    return -1;
}

static int token_index_before_offset(const GroveLspDocument *document, size_t offset) {
    if (!document) return -1;
    int result = -1;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (document->tokens[i].start >= offset) break;
        result = (int)i;
    }
    return result;
}

static int matching_token(const GroveLspDocument *document, int open_at, const char *open, const char *close) {
    if (!document || open_at < 0 || !token_text(document, &document->tokens[open_at], open)) return -1;
    int depth = 0;
    for (size_t i = (size_t)open_at; i < document->tokens_len; ++i) {
        if (token_text(document, &document->tokens[i], open)) ++depth;
        else if (token_text(document, &document->tokens[i], close) && --depth == 0) return (int)i;
    }
    return -1;
}

static bool is_type_declaration(const GroveLspToken *token) {
    return token && token->declaration && (token->symbol_kind == GROVE_LSP_SYMBOL_STRUCT ||
           token->symbol_kind == GROVE_LSP_SYMBOL_ENUM || token->symbol_kind == GROVE_LSP_SYMBOL_INTERFACE);
}

static char *without_space(const char *text) {
    if (!text) return NULL;
    size_t n = strlen(text), at = 0;
    char *out = malloc(n + 1);
    if (!out) return NULL;
    for (size_t i = 0; i < n; ++i)
        if (!isspace((unsigned char)text[i])) out[at++] = text[i];
    out[at] = '\0';
    return out;
}

static char *type_base(const char *type) {
    char *compact = without_space(type);
    if (!compact) return NULL;
    char *at = compact;
    while (*at == '&' || *at == '*') ++at;
    char *last_namespace = strrchr(at, ':');
    if (last_namespace && last_namespace[1]) at = last_namespace + 1;
    size_t len = 0;
    while (at[len] && at[len] != '<' && at[len] != '[' && at[len] != '(' && at[len] != '?' && at[len] != '!') ++len;
    char *out = dup_n(at, len);
    free(compact);
    return out;
}

static bool same_type_base(const char *left, const char *right) {
    char *a = type_base(left), *b = type_base(right);
    bool same = a && b && strcmp(a, b) == 0;
    free(a); free(b);
    return same;
}

static bool type_args(const char *type, char ***out, size_t *out_len) {
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (!type || !out || !out_len) return false;
    const char *open = strchr(type, '<');
    if (!open) return true;
    const char *close = strrchr(open + 1, '>');
    if (!close || close <= open) return false;
    char **items = NULL;
    size_t len = 0, cap = 0;
    unsigned depth = 0;
    const char *part = open + 1;
    for (const char *at = open + 1; at <= close; ++at) {
        char ch = at < close ? *at : ',';
        if (ch == '<' || ch == '(' || ch == '[') ++depth;
        else if ((ch == '>' || ch == ')' || ch == ']') && depth) --depth;
        if (ch == ',' && depth == 0) {
            char *value = trim_dup(part, (size_t)(at - part));
            if (value && *value) {
                if (len == cap) {
                    size_t next = cap ? cap * 2 : 4;
                    char **grown = realloc(items, next * sizeof(*grown));
                    if (!grown) abort();
                    items = grown; cap = next;
                }
                items[len++] = value;
            } else free(value);
            part = at + 1;
        }
    }
    *out = items;
    *out_len = len;
    return true;
}

static void type_args_dispose(char **items, size_t len) {
    for (size_t i = 0; i < len; ++i) free(items[i]);
    free(items);
}

static void type_bindings_dispose(GroveLspTypeBindings *bindings) {
    if (!bindings) return;
    for (size_t i = 0; i < bindings->len; ++i) {
        free(bindings->items[i].parameter);
        free(bindings->items[i].argument);
    }
    *bindings = (GroveLspTypeBindings){0};
}

static void type_bindings_add(GroveLspTypeBindings *bindings, const char *parameter, const char *argument) {
    if (!bindings || !parameter || !*parameter || !argument || !*argument) return;
    for (size_t i = 0; i < bindings->len; ++i) {
        if (strcmp(bindings->items[i].parameter, parameter) == 0) {
            free(bindings->items[i].argument);
            bindings->items[i].argument = strdup(argument);
            return;
        }
    }
    if (bindings->len >= GROVE_LSP_TYPE_BINDINGS_MAX) return;
    bindings->items[bindings->len++] = (GroveLspTypeBinding){ strdup(parameter), strdup(argument) };
}

static char *substitute_type(const char *type, const GroveLspTypeBindings *bindings) {
    if (!type) return NULL;
    if (!bindings || !bindings->len) return strdup(type);
    size_t cap = strlen(type) + 32, len = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    for (size_t i = 0; type[i];) {
        if (isalpha((unsigned char)type[i]) || type[i] == '_') {
            size_t start = i++;
            while (isalnum((unsigned char)type[i]) || type[i] == '_') ++i;
            size_t word_len = i - start;
            const char *replacement = NULL;
            for (size_t b = 0; b < bindings->len; ++b)
                if (strlen(bindings->items[b].parameter) == word_len &&
                    memcmp(type + start, bindings->items[b].parameter, word_len) == 0) {
                    replacement = bindings->items[b].argument;
                    break;
                }
            size_t append = replacement ? strlen(replacement) : word_len;
            if (len + append + 1 > cap) {
                while (len + append + 1 > cap) cap *= 2;
                char *grown = realloc(out, cap);
                if (!grown) abort();
                out = grown;
            }
            if (replacement) memcpy(out + len, replacement, append);
            else memcpy(out + len, type + start, append);
            len += append;
            continue;
        }
        if (len + 2 > cap) { cap *= 2; char *grown = realloc(out, cap); if (!grown) abort(); out = grown; }
        out[len++] = type[i++];
    }
    out[len] = '\0';
    return out;
}

static GroveLspDocument *find_type_document(GroveLspWorkspace *workspace, const char *type, int *decl_out) {
    if (decl_out) *decl_out = -1;
    if (!workspace || !type) return NULL;
    char *base = type_base(type);
    if (!base || !*base) { free(base); return NULL; }
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *doc = workspace->documents[d];
        for (size_t t = 0; t < doc->tokens_len; ++t) {
            if (is_type_declaration(&doc->tokens[t]) && token_name_eq(doc, &doc->tokens[t], base)) {
                if (decl_out) *decl_out = (int)t;
                free(base);
                return doc;
            }
        }
    }
    free(base);
    return NULL;
}

static char *type_declaration_expression(const GroveLspDocument *document, int decl_at) {
    if (!document || decl_at < 0 || (size_t)decl_at >= document->tokens_len) return NULL;
    const GroveLspToken *decl = &document->tokens[decl_at];
    int end = decl_at;
    int next = next_code_token(document, decl_at);
    if (next >= 0 && token_text(document, &document->tokens[next], "<")) {
        int close = matching_token(document, next, "<", ">");
        if (close >= 0) end = close;
    }
    return trim_dup(document->text + decl->start, document->tokens[end].end - decl->start);
}

static void bindings_for_receiver(GroveLspWorkspace *workspace, const char *declared_owner,
                                  const char *actual_owner, GroveLspTypeBindings *bindings) {
    (void)workspace;
    if (!bindings || !declared_owner || !actual_owner || !same_type_base(declared_owner, actual_owner)) return;
    char **parameters = NULL, **arguments = NULL;
    size_t param_len = 0, arg_len = 0;
    if (!type_args(declared_owner, &parameters, &param_len) || !type_args(actual_owner, &arguments, &arg_len)) {
        type_args_dispose(parameters, param_len); type_args_dispose(arguments, arg_len); return;
    }
    size_t count = param_len < arg_len ? param_len : arg_len;
    for (size_t i = 0; i < count; ++i) type_bindings_add(bindings, parameters[i], arguments[i]);
    type_args_dispose(parameters, param_len);
    type_args_dispose(arguments, arg_len);
}

static char *range_text(const GroveLspDocument *document, int first, int last) {
    if (!document || first < 0 || last < first || (size_t)last >= document->tokens_len) return NULL;
    return trim_dup(document->text + document->tokens[first].start,
                    document->tokens[last].end - document->tokens[first].start);
}

static int function_keyword_for_decl(const GroveLspDocument *document, int decl_at) {
    if (!document || decl_at < 0) return -1;
    uint32_t line = document->tokens[decl_at].line;
    for (int i = decl_at; i >= 0; --i) {
        if (document->tokens[i].line != line) break;
        if (token_text(document, &document->tokens[i], "fun")) return i;
        if (token_text(document, &document->tokens[i], ";") || token_text(document, &document->tokens[i], "{")) break;
    }
    return -1;
}

static char *function_return_type(const GroveLspDocument *document, int decl_at) {
    int fun = function_keyword_for_decl(document, decl_at);
    if (fun < 0) return NULL;
    int open = -1;
    for (int i = fun + 1; i >= 0 && i < (int)document->tokens_len; i = next_code_token(document, i)) {
        if (token_text(document, &document->tokens[i], "(")) { open = i; break; }
        if (token_text(document, &document->tokens[i], "{") || token_text(document, &document->tokens[i], ";")) return NULL;
    }
    int close = matching_token(document, open, "(", ")");
    if (close < 0) return NULL;
    int arrow = next_code_token(document, close);
    if (arrow < 0 || !token_text(document, &document->tokens[arrow], "->")) return NULL;
    int first = next_code_token(document, arrow);
    if (first < 0) return NULL;
    int last = first;
    unsigned angle = 0, paren = 0, bracket = 0;
    for (int i = first; i >= 0 && i < (int)document->tokens_len; i = next_code_token(document, i)) {
        if (token_text(document, &document->tokens[i], "<")) ++angle;
        else if (token_text(document, &document->tokens[i], ">") && angle) --angle;
        else if (token_text(document, &document->tokens[i], "(")) ++paren;
        else if (token_text(document, &document->tokens[i], ")") && paren) --paren;
        else if (token_text(document, &document->tokens[i], "[")) ++bracket;
        else if (token_text(document, &document->tokens[i], "]") && bracket) --bracket;
        if (angle == 0 && paren == 0 && bracket == 0 &&
            (token_text(document, &document->tokens[i], "{") || token_text(document, &document->tokens[i], ";") ||
             document->tokens[i].line > document->tokens[arrow].line)) {
            last = previous_code_token(document, i);
            break;
        }
        last = i;
    }
    return range_text(document, first, last);
}

static char *external_method_owner(const GroveLspDocument *document, int decl_at) {
    int fun = function_keyword_for_decl(document, decl_at);
    if (fun < 0) return NULL;
    int receiver = next_code_token(document, fun);
    int separator = receiver >= 0 ? next_code_token(document, receiver) : -1;
    int member = separator >= 0 ? next_code_token(document, separator) : -1;
    if (receiver < 0 || separator < 0 || member != decl_at ||
        !(token_text(document, &document->tokens[separator], ":") || token_text(document, &document->tokens[separator], "."))) return NULL;
    return range_text(document, receiver, previous_code_token(document, separator));
}

static char *aggregate_owner(const GroveLspDocument *document, int decl_at) {
    if (!document || decl_at < 0) return NULL;
    int opens[128]; int depth = 0;
    for (int i = 0; i < decl_at; ++i) {
        if (token_text(document, &document->tokens[i], "{")) {
            if (depth < (int)(sizeof(opens) / sizeof(opens[0]))) opens[depth++] = i;
        } else if (token_text(document, &document->tokens[i], "}") && depth) --depth;
    }
    for (int d = depth - 1; d >= 0; --d) {
        int open = opens[d];
        int header = previous_code_token(document, open);
        for (int p = header; p >= 0; --p) {
            if (token_text(document, &document->tokens[p], "struct") || token_text(document, &document->tokens[p], "data") ||
                token_text(document, &document->tokens[p], "enum") || token_text(document, &document->tokens[p], "trait")) {
                int name = next_code_token(document, p);
                if (name >= 0 && document->tokens[name].is_identifier) {
                    int end = name;
                    int next = next_code_token(document, name);
                    if (next >= 0 && token_text(document, &document->tokens[next], "<")) {
                        int close = matching_token(document, next, "<", ">");
                        if (close >= 0) end = close;
                    }
                    return range_text(document, name, end);
                }
            }
            if (token_text(document, &document->tokens[p], "{") || token_text(document, &document->tokens[p], "}") || token_text(document, &document->tokens[p], ";")) break;
        }
    }
    return NULL;
}

static char *impl_owner(const GroveLspDocument *document, int decl_at) {
    if (!document || decl_at < 0) return NULL;
    int opens[128]; int depth = 0;
    for (int i = 0; i < decl_at; ++i) {
        if (token_text(document, &document->tokens[i], "{")) { if (depth < 128) opens[depth++] = i; }
        else if (token_text(document, &document->tokens[i], "}") && depth) --depth;
    }
    for (int d = depth - 1; d >= 0; --d) {
        int open = opens[d];
        int impl = -1;
        for (int p = open - 1; p >= 0; --p) {
            if (token_text(document, &document->tokens[p], "impl")) { impl = p; break; }
            if (token_text(document, &document->tokens[p], "}") || token_text(document, &document->tokens[p], ";")) break;
        }
        if (impl < 0) continue;
        int for_at = -1;
        for (int p = impl + 1; p < open; p = next_code_token(document, p))
            if (token_text(document, &document->tokens[p], "for")) { for_at = p; break; }
        if (for_at < 0) continue;
        int first = next_code_token(document, for_at);
        if (first < 0) continue;
        int last = previous_code_token(document, open);
        if (last >= first) return range_text(document, first, last);
    }
    return NULL;
}

static char *declaration_owner(const GroveLspDocument *document, int decl_at) {
    char *owner = external_method_owner(document, decl_at);
    if (owner) return owner;
    owner = aggregate_owner(document, decl_at);
    if (owner) return owner;
    return impl_owner(document, decl_at);
}

/* Resolve `self` from the callable currently containing the cursor.  This
 * covers inherent methods declared outside their aggregate (`fun Type.method`)
 * as well as methods in a struct or an impl block; it is derived from the
 * method header rather than a privileged list of receiver types. */
static char *enclosing_callable_owner(const GroveLspDocument *document, size_t offset) {
    if (!document) return NULL;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (!token_text(document, &document->tokens[i], "fun")) continue;
        int open = -1;
        for (int p = (int)i + 1; p >= 0 && p < (int)document->tokens_len; p = next_code_token(document, p)) {
            if (token_text(document, &document->tokens[p], "{")) { open = p; break; }
            if (token_text(document, &document->tokens[p], ";")) break;
        }
        int close = matching_token(document, open, "{", "}");
        if (open < 0 || close < 0 || offset < document->tokens[open].end || offset > document->tokens[close].start) continue;
        int first = next_code_token(document, (int)i);
        int separator = first >= 0 ? next_code_token(document, first) : -1;
        int declaration = (separator >= 0 &&
                           (token_text(document, &document->tokens[separator], ":") || token_text(document, &document->tokens[separator], ".")))
                              ? next_code_token(document, separator)
                              : first;
        if (declaration >= 0 && document->tokens[declaration].is_identifier) {
            char *owner = declaration_owner(document, declaration);
            if (owner) return owner;
        }
    }
    return NULL;
}

static bool declaration_matches_member(const GroveLspDocument *document, int decl_at,
                                       const char *receiver_type, const char *member) {
    if (!document || decl_at < 0 || !receiver_type || !member ||
        !token_name_eq(document, &document->tokens[decl_at], member)) return false;
    char *owner = declaration_owner(document, decl_at);
    bool match = owner && same_type_base(owner, receiver_type);
    free(owner);
    return match;
}

static bool declaration_is_accessible(const GroveLspDocument *document, int decl_at,
                                      const GroveLspDocument *context) {
    if (!document || decl_at < 0) return false;
    return document == context || !document->is_sdk || document->tokens[decl_at].is_public;
}

static bool find_member_declaration(GroveLspWorkspace *workspace, GroveLspDocument *context,
                                    const char *receiver_type, const char *member,
                                    GroveLspDocument **doc_out, int *decl_out) {
    if (doc_out) *doc_out = NULL;
    if (decl_out) *decl_out = -1;
    if (!workspace || !receiver_type || !member) return false;
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *doc = workspace->documents[d];
        for (size_t t = 0; t < doc->tokens_len; ++t) {
            GroveLspToken *tok = &doc->tokens[t];
            if (!tok->declaration || !declaration_is_accessible(doc, (int)t, context)) continue;
            if (!declaration_matches_member(doc, (int)t, receiver_type, member)) continue;
            if (doc_out) *doc_out = doc;
            if (decl_out) *decl_out = (int)t;
            return true;
        }
    }
    return false;
}

static char *field_type(GroveLspWorkspace *workspace, GroveLspDocument *context,
                        const char *receiver_type, const char *member) {
    int type_decl = -1;
    GroveLspDocument *doc = find_type_document(workspace, receiver_type, &type_decl);
    if (!doc || type_decl < 0 || !member) return NULL;
    int open = -1;
    for (int i = type_decl + 1; i >= 0 && i < (int)doc->tokens_len; i = next_code_token(doc, i)) {
        if (token_text(doc, &doc->tokens[i], "{")) { open = i; break; }
        if (token_text(doc, &doc->tokens[i], ";")) return NULL;
    }
    int close = matching_token(doc, open, "{", "}");
    if (open < 0 || close < 0) return NULL;
    int nesting = 0;
    int parameters = 0;
    for (int i = open + 1; i < close; ++i) {
        if (token_text(doc, &doc->tokens[i], "(")) { ++parameters; continue; }
        if (token_text(doc, &doc->tokens[i], ")") && parameters) { --parameters; continue; }
        if (token_text(doc, &doc->tokens[i], "{")) { ++nesting; continue; }
        if (token_text(doc, &doc->tokens[i], "}") && nesting) { --nesting; continue; }
        if (nesting != 0 || parameters != 0 || !token_name_eq(doc, &doc->tokens[i], member)) continue;
        int colon = next_code_token(doc, i);
        if (colon < 0 || !token_text(doc, &doc->tokens[colon], ":")) continue;
        int previous = previous_code_token(doc, i);
        if (!(previous == open || token_text(doc, &doc->tokens[previous], ",") || token_text(doc, &doc->tokens[previous], ";") ||
              token_text(doc, &doc->tokens[previous], "pub"))) continue;
        int first = next_code_token(doc, colon), last = first;
        for (int p = first; p >= 0 && p < close; p = next_code_token(doc, p)) {
            if (token_text(doc, &doc->tokens[p], ",") || token_text(doc, &doc->tokens[p], ";") ||
                doc->tokens[p].line > doc->tokens[colon].line) { last = previous_code_token(doc, p); break; }
            last = p;
        }
        char *result = range_text(doc, first, last);
        char *owner = type_declaration_expression(doc, type_decl);
        GroveLspTypeBindings bindings = {0};
        bindings_for_receiver(workspace, owner, receiver_type, &bindings);
        char *substituted = substitute_type(result, &bindings);
        type_bindings_dispose(&bindings);
        free(owner); free(result);
        return substituted;
    }
    (void)context;
    return NULL;
}

static char *parameter_type(const GroveLspDocument *document, int declaration_at) {
    if (!document || declaration_at < 0) return NULL;
    int colon = next_code_token(document, declaration_at);
    if (colon < 0 || !token_text(document, &document->tokens[colon], ":")) return NULL;
    int first = next_code_token(document, colon);
    if (first < 0) return NULL;
    int last = first;
    unsigned angle = 0, paren = 0, bracket = 0;
    for (int i = first; i >= 0 && i < (int)document->tokens_len; i = next_code_token(document, i)) {
        if (token_text(document, &document->tokens[i], "<")) ++angle;
        else if (token_text(document, &document->tokens[i], ">") && angle) --angle;
        else if (token_text(document, &document->tokens[i], "(")) ++paren;
        else if (token_text(document, &document->tokens[i], ")")) {
            if (!paren && angle == 0 && bracket == 0) { last = previous_code_token(document, i); break; }
            if (paren) --paren;
        } else if (token_text(document, &document->tokens[i], "[")) ++bracket;
        else if (token_text(document, &document->tokens[i], "]") && bracket) --bracket;
        if (angle == 0 && paren == 0 && bracket == 0 && token_text(document, &document->tokens[i], ",")) {
            last = previous_code_token(document, i); break;
        }
        last = i;
    }
    return range_text(document, first, last);
}

static char *initializer_type(GroveLspWorkspace *workspace, GroveLspDocument *document,
                              int declaration_at, size_t cursor_offset, unsigned depth);

static GroveLspToken *nearest_binding(GroveLspDocument *document, const char *name, size_t offset) {
    if (!document || !name) return NULL;
    for (int i = token_index_before_offset(document, offset); i >= 0; --i) {
        GroveLspToken *tok = &document->tokens[i];
        if (!tok->declaration || !token_name_eq(document, tok, name)) continue;
        if (tok->symbol_kind != GROVE_LSP_SYMBOL_VARIABLE && tok->symbol_kind != GROVE_LSP_SYMBOL_CONSTANT) continue;
        if (tok->start > offset || !(tok->scope_start <= offset && offset <= tok->scope_end)) continue;
        return tok;
    }
    return NULL;
}

static char *infer_type_internal(GroveLspWorkspace *workspace, GroveLspDocument *document,
                                 size_t cursor_offset, const char *expression, unsigned depth);

static char *type_for_binding(GroveLspWorkspace *workspace, GroveLspDocument *document,
                              GroveLspToken *binding, size_t cursor_offset, unsigned depth) {
    if (!binding) return NULL;
    int at = (int)(binding - document->tokens);
    char *annotated = parameter_type(document, at);
    if (annotated) return annotated;
    return initializer_type(workspace, document, at, cursor_offset, depth + 1);
}

static char *initializer_type(GroveLspWorkspace *workspace, GroveLspDocument *document,
                              int declaration_at, size_t cursor_offset, unsigned depth) {
    if (!document || declaration_at < 0 || depth >= GROVE_LSP_INFER_DEPTH_LIMIT) return NULL;
    int equals = -1;
    for (int i = declaration_at + 1; i >= 0 && i < (int)document->tokens_len; i = next_code_token(document, i)) {
        if (token_text(document, &document->tokens[i], "=")) { equals = i; break; }
        if (document->tokens[i].line > document->tokens[declaration_at].line || token_text(document, &document->tokens[i], ";")) break;
    }
    if (equals < 0) return NULL;
    int first = next_code_token(document, equals);
    if (first < 0) return NULL;
    int last = first;
    int paren = 0, brace = 0, bracket = 0;
    for (int i = first; i >= 0 && i < (int)document->tokens_len; i = next_code_token(document, i)) {
        if (token_text(document, &document->tokens[i], "(")) ++paren;
        else if (token_text(document, &document->tokens[i], ")") && paren) --paren;
        else if (token_text(document, &document->tokens[i], "{")) ++brace;
        else if (token_text(document, &document->tokens[i], "}") && brace) --brace;
        else if (token_text(document, &document->tokens[i], "[")) ++bracket;
        else if (token_text(document, &document->tokens[i], "]") && bracket) --bracket;
        if (paren == 0 && brace == 0 && bracket == 0 &&
            (token_text(document, &document->tokens[i], ";") || document->tokens[i].line > document->tokens[equals].line)) {
            last = previous_code_token(document, i); break;
        }
        last = i;
    }
    char *initializer = range_text(document, first, last);
    char *result = infer_type_internal(workspace, document, cursor_offset, initializer, depth + 1);
    free(initializer);
    return result;
}

static bool scan_top_level_separator(const char *text, char wanted, size_t *position_out) {
    if (position_out) *position_out = SIZE_MAX;
    if (!text) return false;
    int paren = 0, bracket = 0, brace = 0, angle = 0;
    bool found = false;
    for (size_t i = 0; text[i]; ++i) {
        char ch = text[i];
        if (ch == '(') ++paren;
        else if (ch == ')' && paren) --paren;
        else if (ch == '[') ++bracket;
        else if (ch == ']' && bracket) --bracket;
        else if (ch == '{') ++brace;
        else if (ch == '}' && brace) --brace;
        else if (ch == '<') ++angle;
        else if (ch == '>' && angle) --angle;
        else if (ch == wanted && paren == 0 && bracket == 0 && brace == 0 && angle == 0) {
            if (position_out) *position_out = i;
            found = true;
        }
    }
    return found;
}

static bool outer_parenthesized(const char *text) {
    if (!text || text[0] != '(') return false;
    int depth = 0;
    for (size_t i = 0; text[i]; ++i) {
        if (text[i] == '(') ++depth;
        else if (text[i] == ')' && --depth == 0) return text[i + 1] == '\0';
    }
    return false;
}

static bool call_split(const char *text, char **callee_out, char ***args_out, size_t *args_len_out) {
    if (callee_out) *callee_out = NULL;
    if (args_out) *args_out = NULL;
    if (args_len_out) *args_len_out = 0;
    if (!text || !*text || text[strlen(text) - 1] != ')') return false;
    size_t n = strlen(text);
    int depth = 0;
    size_t open = SIZE_MAX;
    for (size_t i = n; i-- > 0;) {
        if (text[i] == ')') ++depth;
        else if (text[i] == '(' && --depth == 0) { open = i; break; }
    }
    if (open == SIZE_MAX || open == 0) return false;
    char *callee = trim_dup(text, open);
    if (!callee || !*callee) { free(callee); return false; }
    char **args = NULL; size_t len = 0, cap = 0;
    int paren = 0, bracket = 0, brace = 0, angle = 0;
    const char *part = text + open + 1;
    const char *end = text + n - 1;
    for (const char *at = part; at <= end; ++at) {
        char ch = at < end ? *at : ',';
        if (ch == '(') ++paren;
        else if (ch == ')' && paren) --paren;
        else if (ch == '[') ++bracket;
        else if (ch == ']' && bracket) --bracket;
        else if (ch == '{') ++brace;
        else if (ch == '}' && brace) --brace;
        else if (ch == '<') ++angle;
        else if (ch == '>' && angle) --angle;
        if (ch == ',' && paren == 0 && bracket == 0 && brace == 0 && angle == 0) {
            char *arg = trim_dup(part, (size_t)(at - part));
            if (arg && *arg) {
                if (len == cap) { size_t next = cap ? cap * 2 : 4; char **grown = realloc(args, next * sizeof(*grown)); if (!grown) abort(); args = grown; cap = next; }
                args[len++] = arg;
            } else free(arg);
            part = at + 1;
        }
    }
    if (callee_out) *callee_out = callee; else free(callee);
    if (args_out) *args_out = args; else type_args_dispose(args, len);
    if (args_len_out) *args_len_out = len;
    return true;
}

static char *try_output_type(GroveLspWorkspace *workspace, GroveLspDocument *context,
                             const char *input_type) {
    if (!workspace || !input_type) return NULL;
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *doc = workspace->documents[d];
        for (size_t i = 0; i < doc->tokens_len; ++i) {
            if (!token_text(doc, &doc->tokens[i], "impl")) continue;
            int open = -1;
            for (int p = (int)i + 1; p >= 0 && p < (int)doc->tokens_len; p = next_code_token(doc, p)) {
                if (token_text(doc, &doc->tokens[p], "{")) { open = p; break; }
                if (token_text(doc, &doc->tokens[p], ";")) break;
            }
            int close = matching_token(doc, open, "{", "}");
            if (open < 0 || close < 0) continue;
            bool is_try = false; int for_at = -1;
            for (int p = (int)i + 1; p < open; p = next_code_token(doc, p)) {
                if (token_name_eq(doc, &doc->tokens[p], "Try")) is_try = true;
                if (token_text(doc, &doc->tokens[p], "for")) { for_at = p; break; }
            }
            if (!is_try || for_at < 0) continue;
            int receiver_first = next_code_token(doc, for_at);
            int receiver_last = previous_code_token(doc, open);
            char *receiver = range_text(doc, receiver_first, receiver_last);
            bool matches = receiver && same_type_base(receiver, input_type);
            if (!matches) { free(receiver); continue; }
            for (int p = open + 1; p < close; ++p) {
                if (!token_text(doc, &doc->tokens[p], "type")) continue;
                int output = next_code_token(doc, p);
                int equals = output >= 0 ? next_code_token(doc, output) : -1;
                if (output < 0 || equals < 0 || !token_name_eq(doc, &doc->tokens[output], "Output") || !token_text(doc, &doc->tokens[equals], "=")) continue;
                int first = next_code_token(doc, equals);
                int last = first;
                for (int q = first; q >= 0 && q < close; q = next_code_token(doc, q)) {
                    if (token_text(doc, &doc->tokens[q], ";") || doc->tokens[q].line > doc->tokens[equals].line) { last = previous_code_token(doc, q); break; }
                    last = q;
                }
                char *raw = range_text(doc, first, last);
                GroveLspTypeBindings bindings = {0};
                bindings_for_receiver(workspace, receiver, input_type, &bindings);
                char *result = substitute_type(raw, &bindings);
                type_bindings_dispose(&bindings); free(raw); free(receiver);
                (void)context;
                return result;
            }
            free(receiver);
        }
    }
    return NULL;
}

static char *declared_function_return(GroveLspWorkspace *workspace, GroveLspDocument *context,
                                      GroveLspDocument *owner_doc, int decl_at,
                                      const char *receiver_type, char **args, size_t args_len,
                                      unsigned depth) {
    char *raw = function_return_type(owner_doc, decl_at);
    if (!raw) return NULL;
    GroveLspTypeBindings bindings = {0};
    char *declared_owner = declaration_owner(owner_doc, decl_at);
    bindings_for_receiver(workspace, declared_owner, receiver_type, &bindings);
    free(declared_owner);

    /* Infer method generic parameters from the declaration's parameter types
       and actual arguments.  This makes source-defined factories such as
       `Vec:one(value)` retain their element type without a Vec-specific rule. */
    int fun = function_keyword_for_decl(owner_doc, decl_at);
    int open = -1, close = -1;
    for (int p = fun + 1; p >= 0 && p < (int)owner_doc->tokens_len; p = next_code_token(owner_doc, p))
        if (token_text(owner_doc, &owner_doc->tokens[p], "(")) { open = p; break; }
    close = matching_token(owner_doc, open, "(", ")");
    if (open >= 0 && close >= 0) {
        size_t arg_at = 0;
        bool expect_name = true;
        for (int p = open + 1; p < close && arg_at < args_len; p = next_code_token(owner_doc, p)) {
            if (token_text(owner_doc, &owner_doc->tokens[p], ",")) { expect_name = true; ++arg_at; continue; }
            if (!expect_name || !owner_doc->tokens[p].is_identifier) continue;
            int colon = next_code_token(owner_doc, p);
            if (colon >= 0 && token_text(owner_doc, &owner_doc->tokens[colon], ":")) {
                char *param = parameter_type(owner_doc, p);
                char *arg_type = infer_type_internal(workspace, context, 0, args[arg_at], depth + 1);
                if (param && arg_type) {
                    char *base = type_base(param);
                    if (base && strcmp(base, param) == 0) type_bindings_add(&bindings, param, arg_type);
                    free(base);
                }
                free(param); free(arg_type);
                expect_name = false;
            }
        }
    }
    char *result = substitute_type(raw, &bindings);
    type_bindings_dispose(&bindings);
    free(raw);
    return result;
}

static bool find_function_declaration(GroveLspWorkspace *workspace, GroveLspDocument *context,
                                      const char *name, GroveLspDocument **doc_out, int *decl_out) {
    if (doc_out) *doc_out = NULL;
    if (decl_out) *decl_out = -1;
    if (!workspace || !name) return false;
    for (size_t pass = 0; pass < 3; ++pass) {
        for (size_t d = 0; d < workspace->documents_len; ++d) {
            GroveLspDocument *doc = workspace->documents[d];
            if (pass == 0 && doc != context) continue;
            if (pass == 1 && (doc == context || doc->is_sdk)) continue;
            if (pass == 2 && !doc->is_sdk) continue;
            for (size_t t = 0; t < doc->tokens_len; ++t) {
                GroveLspToken *tok = &doc->tokens[t];
                if (!tok->declaration || !token_name_eq(doc, tok, name)) continue;
                if (tok->symbol_kind != GROVE_LSP_SYMBOL_FUNCTION && tok->symbol_kind != GROVE_LSP_SYMBOL_MACRO) continue;
                char *owner = declaration_owner(doc, (int)t);
                bool free_function = !owner;
                free(owner);
                if (!free_function) continue;
                if (!declaration_is_accessible(doc, (int)t, context)) continue;
                if (doc_out) *doc_out = doc;
                if (decl_out) *decl_out = (int)t;
                return true;
            }
        }
    }
    return false;
}

static char *macro_value_type(GroveLspWorkspace *workspace, GroveLspDocument *context,
                              GroveLspDocument *macro_doc, int macro_decl,
                              char **args, size_t args_len, unsigned depth) {
    if (!macro_doc || macro_decl < 0 || !args_len) return NULL;
    int open = -1;
    for (int p = macro_decl + 1; p >= 0 && p < (int)macro_doc->tokens_len; p = next_code_token(macro_doc, p)) {
        if (token_text(macro_doc, &macro_doc->tokens[p], "{")) { open = p; break; }
    }
    int close = matching_token(macro_doc, open, "{", "}");
    if (open < 0 || close < 0) return NULL;
    /* Source-derived macro inference: use the first emitted local binding.
       Macros such as `vec` construct a normal value there; the same rule also
       works for user macros that build a typed temporary before yielding it. */
    for (int p = open + 1; p < close; ++p) {
        if (!token_text(macro_doc, &macro_doc->tokens[p], "var") && !token_text(macro_doc, &macro_doc->tokens[p], "const")) continue;
        int equals = -1;
        for (int q = p + 1; q < close; q = next_code_token(macro_doc, q)) {
            if (token_text(macro_doc, &macro_doc->tokens[q], "=")) { equals = q; break; }
            if (macro_doc->tokens[q].line > macro_doc->tokens[p].line) break;
        }
        int first = next_code_token(macro_doc, equals);
        if (equals < 0 || first < 0) continue;
        int last = first;
        for (int q = first; q < close; q = next_code_token(macro_doc, q)) {
            if (macro_doc->tokens[q].line > macro_doc->tokens[equals].line || token_text(macro_doc, &macro_doc->tokens[q], ";")) { last = previous_code_token(macro_doc, q); break; }
            last = q;
        }
        char *body = range_text(macro_doc, first, last);
        if (!body) continue;
        /* `$first`/`$value` identifiers are source syntax.  Substitute the
           first call argument for the first placeholder encountered; this is
           intentionally generic and does not name a particular macro. */
        const char *marker = strchr(body, '$');
        if (marker && args[0]) {
            size_t head = (size_t)(marker - body);
            size_t tail = head + 1;
            while (isalnum((unsigned char)body[tail]) || body[tail] == '_') ++tail;
            size_t n = head + strlen(args[0]) + strlen(body + tail) + 1;
            char *expanded = malloc(n);
            if (!expanded) abort();
            memcpy(expanded, body, head);
            strcpy(expanded + head, args[0]);
            strcat(expanded, body + tail);
            free(body);
            body = expanded;
        }
        char *result = infer_type_internal(workspace, context, 0, body, depth + 1);
        free(body);
        if (result) return result;
    }
    return NULL;
}

static char *infer_call_type(GroveLspWorkspace *workspace, GroveLspDocument *document,
                             size_t cursor_offset, const char *expression, unsigned depth) {
    char *callee = NULL, **args = NULL;
    size_t args_len = 0;
    if (!call_split(expression, &callee, &args, &args_len)) return NULL;
    char *result = NULL;
    size_t separator = SIZE_MAX;
    if (scan_top_level_separator(callee, '.', &separator) || scan_top_level_separator(callee, ':', &separator)) {
        char sep = callee[separator];
        char *receiver = trim_dup(callee, separator);
        char *member = trim_dup(callee + separator + 1, strlen(callee + separator + 1));
        char *receiver_type = NULL;
        if (sep == ':') receiver_type = strdup(receiver);
        else receiver_type = infer_type_internal(workspace, document, cursor_offset, receiver, depth + 1);
        GroveLspDocument *member_doc = NULL; int declaration = -1;
        if (receiver_type && member && find_member_declaration(workspace, document, receiver_type, member, &member_doc, &declaration))
            result = declared_function_return(workspace, document, member_doc, declaration, receiver_type, args, args_len, depth + 1);
        if (!result && receiver_type && member) {
            /* Enum/data constructors are declarations rather than functions,
               but their value type is still the receiver type. */
            int type_decl = -1;
            GroveLspDocument *type_doc = find_type_document(workspace, receiver_type, &type_decl);
            if (type_doc) {
                for (size_t i = 0; i < type_doc->tokens_len; ++i)
                    if (type_doc->tokens[i].declaration && type_doc->tokens[i].symbol_kind == GROVE_LSP_SYMBOL_ENUM_MEMBER &&
                        token_name_eq(type_doc, &type_doc->tokens[i], member)) { result = strdup(receiver_type); break; }
            }
        }
        free(receiver_type); free(receiver); free(member);
    } else {
        GroveLspDocument *decl_doc = NULL; int declaration = -1;
        if (find_function_declaration(workspace, document, callee, &decl_doc, &declaration)) {
            if (decl_doc->tokens[declaration].symbol_kind == GROVE_LSP_SYMBOL_MACRO)
                result = macro_value_type(workspace, document, decl_doc, declaration, args, args_len, depth + 1);
            else result = declared_function_return(workspace, document, decl_doc, declaration, NULL, args, args_len, depth + 1);
        }
    }
    free(callee);
    type_args_dispose(args, args_len);
    return result;
}

static char *infer_type_internal(GroveLspWorkspace *workspace, GroveLspDocument *document,
                                 size_t cursor_offset, const char *expression, unsigned depth) {
    if (!workspace || !document || !expression || depth >= GROVE_LSP_INFER_DEPTH_LIMIT) return NULL;
    char *text = trim_dup(expression, strlen(expression));
    if (!text || !*text) { free(text); return NULL; }
    size_t n = strlen(text);
    bool applied_try = false;
    while (n && text[n - 1] == '?') {
        text[--n] = '\0';
        char *inner = infer_type_internal(workspace, document, cursor_offset, text, depth + 1);
        char *output = try_output_type(workspace, document, inner);
        free(inner);
        if (!output) { free(text); return NULL; }
        free(text);
        text = output;
        n = strlen(text);
        applied_try = true;
    }
    /* A postfix `?` has already produced a concrete value type.  Do not feed
       that type name back through expression resolution: `String` here is a
       type, not a lexical variable named String.  Repeating the loop still
       supports carrier types whose output is itself another Try value. */
    if (applied_try) return text;
    if (outer_parenthesized(text)) {
        char *inner = trim_dup(text + 1, n - 2);
        char *result = infer_type_internal(workspace, document, cursor_offset, inner, depth + 1);
        free(inner); free(text); return result;
    }
    if (text[0] == '"') { free(text); return strdup("String"); }
    if (isdigit((unsigned char)text[0]) || (text[0] == '-' && isdigit((unsigned char)text[1]))) {
        /* Numeric literal types are compiler defaults; an unknown numeric
           receiver is deliberately not completed as an arbitrary primitive. */
        free(text); return NULL;
    }
    char *call = infer_call_type(workspace, document, cursor_offset, text, depth + 1);
    if (call) { free(text); return call; }

    /* Struct/data literal: `Type { ... }` has the exact source type before
       the outer literal body. */
    if (n && text[n - 1] == '}') {
        int brace = 0;
        size_t open = SIZE_MAX;
        for (size_t i = n; i-- > 0;) {
            if (text[i] == '}') ++brace;
            else if (text[i] == '{' && --brace == 0) { open = i; break; }
        }
        if (open != SIZE_MAX) {
            char *candidate = trim_dup(text, open);
            int unused = -1;
            if (candidate && find_type_document(workspace, candidate, &unused)) { free(text); return candidate; }
            free(candidate);
        }
    }

    size_t dot = SIZE_MAX;
    if (scan_top_level_separator(text, '.', &dot)) {
        char *receiver = trim_dup(text, dot);
        char *member = trim_dup(text + dot + 1, strlen(text + dot + 1));
        char *receiver_type = infer_type_internal(workspace, document, cursor_offset, receiver, depth + 1);
        char *result = receiver_type ? field_type(workspace, document, receiver_type, member) : NULL;
        free(receiver); free(member); free(receiver_type); free(text);
        return result;
    }

    /* `Type:Variant` without a call is still a value-producing enum path. */
    size_t colon = SIZE_MAX;
    if (scan_top_level_separator(text, ':', &colon)) {
        char *owner = trim_dup(text, colon);
        char *member = trim_dup(text + colon + 1, strlen(text + colon + 1));
        int type_decl = -1;
        GroveLspDocument *type_doc = find_type_document(workspace, owner, &type_decl);
        if (type_doc) {
            for (size_t i = 0; i < type_doc->tokens_len; ++i)
                if (type_doc->tokens[i].declaration && type_doc->tokens[i].symbol_kind == GROVE_LSP_SYMBOL_ENUM_MEMBER &&
                    token_name_eq(type_doc, &type_doc->tokens[i], member)) { free(member); free(text); return owner; }
        }
        free(owner); free(member);
    }

    if (strcmp(text, "self") == 0) {
        char *owner = enclosing_callable_owner(document, cursor_offset);
        if (!owner) {
            int at = token_index_before_offset(document, cursor_offset);
            owner = at >= 0 ? aggregate_owner(document, at) : NULL;
        }
        free(text);
        return owner;
    }
    GroveLspToken *binding = nearest_binding(document, text, cursor_offset ? cursor_offset : document->len);
    if (binding) {
        char *result = type_for_binding(workspace, document, binding, cursor_offset, depth + 1);
        free(text);
        return result;
    }
    free(text);
    return NULL;
}

char *grove_lsp_infer_expression_type(GroveLspWorkspace *workspace, GroveLspDocument *document,
                                      size_t cursor_offset, const char *expression) {
    if (!workspace || !document || !expression) return NULL;
    /* The SDK is the authoritative source for implicit prelude types, generic
       method returns and Try impl output.  This is cached by the workspace. */
    grove_lsp_workspace_index_sdk(workspace);
    return infer_type_internal(workspace, document, cursor_offset, expression, 0);
}

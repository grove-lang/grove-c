#define _POSIX_C_SOURCE 200809L
#include "../server_internal.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool token_name_eq(const GroveLspDocument *document, const GroveLspToken *token, const char *name) {
    size_t n = strlen(name);
    return token && token->is_identifier && token->end - token->start == n &&
           memcmp(document->text + token->start, name, n) == 0;
}

static bool token_text(const GroveLspDocument *document, const GroveLspToken *token, const char *text) {
    size_t n = strlen(text);
    return token && token->end - token->start == n &&
           memcmp(document->text + token->start, text, n) == 0;
}

static bool token_is_module_component(const GroveLspDocument *document, const GroveLspToken *token) {
    return token && (token->is_identifier || token_text(document, token, "super"));
}

static void append(GroveLspSymbolRef **items, size_t *len, size_t *cap,
                   GroveLspDocument *document, GroveLspToken *token) {
    if (*len == *cap) {
        size_t next_cap = *cap ? *cap * 2 : 16;
        GroveLspSymbolRef *next = realloc(*items, next_cap * sizeof(*next));
        if (!next) abort();
        *items = next;
        *cap = next_cap;
    }
    (*items)[(*len)++] = (GroveLspSymbolRef){ document, token };
}

static char *join_path(const char *left, const char *right) {
    if (!left || !right) return NULL;
    size_t a = strlen(left), b = strlen(right);
    char *out = malloc(a + b + 2);
    if (!out) return NULL;
    memcpy(out, left, a);
    out[a] = '/';
    memcpy(out + a + 1, right, b + 1);
    return out;
}

static char *dirname_dup(const char *path) {
    if (!path || !*path) return NULL;
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') --n;
    while (n > 1 && path[n - 1] != '/') --n;
    if (n <= 1) return strdup("/");
    char *out = malloc(n);
    if (!out) return NULL;
    memcpy(out, path, n - 1);
    out[n - 1] = '\0';
    return out;
}

static char *path_component_file(const char *module_path) {
    if (!module_path || !*module_path) return NULL;
    size_t len = strlen(module_path);
    char *out = malloc(len + 4);
    if (!out) return NULL;
    for (size_t i = 0; i < len; ++i) out[i] = module_path[i] == ':' ? '/' : module_path[i];
    memcpy(out + len, ".gv", 4);
    return out;
}

static GroveLspDocument *find_document_path(GroveLspWorkspace *workspace, const char *path) {
    if (!workspace || !path) return NULL;
    char *canon = realpath(path, NULL);
    const char *wanted = canon ? canon : path;
    GroveLspDocument *result = NULL;
    for (size_t i = 0; i < workspace->documents_len; ++i) {
        GroveLspDocument *doc = workspace->documents[i];
        if (doc->path && strcmp(doc->path, wanted) == 0) { result = doc; break; }
    }
    free(canon);
    return result;
}

/* Convert a Grove module path back into its exact source file. The workspace
 * index contains the SDK, so this returns an already-tokenized document rather
 * than spawning the compiler or reparsing a second copy. */
GroveLspDocument *grove_lsp_workspace_find_module(GroveLspWorkspace *workspace,
                                                  GroveLspDocument *context,
                                                  const char *module_path) {
    if (!workspace || !module_path || !*module_path) return NULL;
    const char *relative = module_path;
    const char *base = NULL;
    char *owned_base = NULL;

    if (strncmp(module_path, "std:", 4) == 0) {
        base = workspace->std_path;
        relative += 4;
    } else if (strncmp(module_path, "core:", 5) == 0) {
        base = workspace->core_path;
        relative += 5;
    } else if (strncmp(module_path, "super:", 6) == 0) {
        owned_base = context ? dirname_dup(context->path) : NULL;
        base = owned_base;
        relative += 6;
    } else if (strncmp(module_path, "root:", 5) == 0) {
        /* `root:` always means the indexed editor workspace, matching the
           direct compiler's entry-source root without any manifest layout. */
        base = workspace->root_path;
        relative += 5;
    } else {
        /* Unqualified modules are rooted directly at the workspace selected
           by the editor. The language server owns no package layout. */
        base = workspace->root_path;
    }

    if (!base) return NULL;
    char *file = path_component_file(relative);
    char *candidate = file ? join_path(base, file) : NULL;
    GroveLspDocument *result = candidate ? find_document_path(workspace, candidate) : NULL;
    /* Indexing must not depend on VS Code having opened the sibling source.
       This is the critical path for `use super:mod1` in loose-file sessions. */
    if (!result && candidate) result = grove_lsp_workspace_load_disk_document(workspace, candidate);
    if (result && (strncmp(module_path, "std:", 4) == 0 || strncmp(module_path, "core:", 5) == 0)) {
        result->is_sdk = true;
        result->is_core = strncmp(module_path, "core:", 5) == 0;
    }
    free(owned_base);
    free(file);
    free(candidate);
    return result;
}

static int token_index(const GroveLspDocument *document, const GroveLspToken *token) {
    if (!document || !token || token < document->tokens || token >= document->tokens + document->tokens_len) return -1;
    return (int)(token - document->tokens);
}

static int prev_code_token(const GroveLspDocument *document, int at) {
    for (int i = at - 1; i >= 0; --i) if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return i;
    return -1;
}

static int next_code_token(const GroveLspDocument *document, int at) {
    for (size_t i = (size_t)at + 1; i < document->tokens_len; ++i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return (int)i;
    return -1;
}

static bool token_line_is_use(const GroveLspDocument *document, const GroveLspToken *token) {
    if (!document || !token) return false;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        const GroveLspToken *candidate = &document->tokens[i];
        if (candidate->line != token->line) continue;
        if (token_text(document, candidate, "use")) return true;
        if (candidate->start >= token->start) break;
    }
    return false;
}

static bool module_path_append(char **out, size_t *len, size_t *cap, const char *text, size_t n) {
    if (*len + n + 1 > *cap) {
        size_t next = *cap ? *cap * 2 : 32;
        while (*len + n + 1 > next) next *= 2;
        char *grown = realloc(*out, next);
        if (!grown) return false;
        *out = grown;
        *cap = next;
    }
    memcpy(*out + *len, text, n);
    *len += n;
    (*out)[*len] = '\0';
    return true;
}

/* Extract the module part of a single-line use declaration. It deliberately
 * mirrors the grammar: `:` remains a module separator and `.` selects one
 * exported symbol. */
static char *use_line_module_path(const GroveLspDocument *document, uint32_t line,
                                  const char **selected_symbol, const char **alias) {
    if (selected_symbol) *selected_symbol = NULL;
    if (alias) *alias = NULL;
    int use_at = -1;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (document->tokens[i].line != line) continue;
        if (token_text(document, &document->tokens[i], "use")) { use_at = (int)i; break; }
    }
    if (use_at < 0) return NULL;

    char *path = NULL;
    size_t len = 0, cap = 0;
    bool expect_ident = true;
    bool selected = false;
    for (size_t i = (size_t)use_at + 1; i < document->tokens_len; ++i) {
        GroveLspToken *tok = &document->tokens[i];
        if (tok->line != line) break;
        if (token_text(document, tok, "as")) {
            int next = next_code_token(document, (int)i);
            if (next >= 0 && document->tokens[next].line == line && document->tokens[next].is_identifier && alias)
                *alias = document->text + document->tokens[next].start;
            break;
        }
        if (token_text(document, tok, ".")) { selected = true; expect_ident = true; continue; }
        if (token_text(document, tok, ":")) {
            if (!selected && !module_path_append(&path, &len, &cap, ":", 1)) { free(path); return NULL; }
            expect_ident = true;
            continue;
        }
        if (token_is_module_component(document, tok) && expect_ident) {
            if (selected) {
                if (selected_symbol) *selected_symbol = document->text + tok->start;
                break;
            }
            if (!module_path_append(&path, &len, &cap, document->text + tok->start, tok->end - tok->start)) { free(path); return NULL; }
            expect_ident = false;
            continue;
        }
        if (token_text(document, tok, "*")) break;
    }
    return path;
}

/* Workspace indexing follows declared source edges. A document can introduce
 * only exact module paths; there is no fallback that discovers files by
 * recursively walking the editor root. This keeps a huge unrelated directory
 * tree from becoming LSP state merely because it shares a workspace folder. */
void grove_lsp_workspace_index_document_imports(GroveLspWorkspace *workspace,
                                                GroveLspDocument *document) {
    if (!workspace || !document) return;
    uint32_t previous_line = UINT32_MAX;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (token->line == previous_line || !token_text(document, token, "use")) continue;
        previous_line = token->line;
        char *module_path = use_line_module_path(document, token->line, NULL, NULL);
        if (!module_path || !*module_path) { free(module_path); continue; }
        (void)grove_lsp_workspace_find_module(workspace, document, module_path);
        free(module_path);
    }
}

static bool span_name_eq(const char *start, const GroveLspDocument *document, const GroveLspToken *token, const char *name) {
    if (!start || !document || !token || !name) return false;
    size_t n = token->end - token->start;
    return strlen(name) == n && memcmp(start, name, n) == 0;
}

char *grove_lsp_document_module_for_alias(const GroveLspDocument *document, const char *alias) {
    if (!document || !alias) return NULL;
    uint32_t previous_line = UINT32_MAX;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *tok = &document->tokens[i];
        if (tok->line == previous_line || !token_text(document, tok, "use")) continue;
        previous_line = tok->line;
        const char *selected = NULL;
        const char *declared_alias = NULL;
        char *path = use_line_module_path(document, tok->line, &selected, &declared_alias);
        if (!path || selected) { free(path); continue; }
        const char *last = strrchr(path, ':');
        const char *implicit = last ? last + 1 : path;
        bool aliases_match = false;
        if (declared_alias) {
            size_t alias_offset = (size_t)(declared_alias - document->text);
            for (size_t ti = 0; ti < document->tokens_len; ++ti) {
                GroveLspToken *candidate = &document->tokens[ti];
                if (candidate->start == alias_offset && token_name_eq(document, candidate, alias)) {
                    aliases_match = true;
                    break;
                }
            }
        }
        if (aliases_match || (!declared_alias && strcmp(implicit, alias) == 0)) return path;
        free(path);
    }
    return NULL;
}

/* Resolve direct imports without loading or indexing anything.  Diagnostic
 * invalidation calls this while the user types, so it must be cheap and have no
 * side effects. */
static bool same_canonical_path(const char *left, const char *right) {
    if (!left || !right) return false;
    if (strcmp(left, right) == 0) return true;
    char *a = realpath(left, NULL);
    char *b = realpath(right, NULL);
    bool same = a && b && strcmp(a, b) == 0;
    free(a); free(b);
    return same;
}

static char *module_candidate_path(const GroveLspWorkspace *workspace,
                                   const GroveLspDocument *document,
                                   const char *module_path) {
    if (!workspace || !document || !document->path || !module_path || !*module_path) return NULL;
    const char *relative = module_path;
    const char *base = NULL;
    char *owned_base = NULL;
    if (strncmp(module_path, "super:", 6) == 0) {
        owned_base = dirname_dup(document->path);
        base = owned_base;
        relative += 6;
    } else if (strncmp(module_path, "root:", 5) == 0) {
        base = workspace->root_path;
        relative += 5;
    } else if (strncmp(module_path, "std:", 4) == 0) {
        base = workspace->std_path;
        relative += 4;
    } else if (strncmp(module_path, "core:", 5) == 0) {
        base = workspace->core_path;
        relative += 5;
    } else if (workspace->root_path) {
        base = workspace->root_path;
    }
    char *file = base ? path_component_file(relative) : NULL;
    char *candidate = file ? join_path(base, file) : NULL;
    free(file);
    free(owned_base);
    return candidate;
}

bool grove_lsp_workspace_document_imports_path(const GroveLspWorkspace *workspace,
                                               const GroveLspDocument *document,
                                               const char *target_path) {
    if (!workspace || !document || !target_path) return false;
    uint32_t previous_line = UINT32_MAX;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        const GroveLspToken *token = &document->tokens[i];
        if (token->line == previous_line || !token_text(document, token, "use")) continue;
        previous_line = token->line;
        char *module_path = use_line_module_path(document, token->line, NULL, NULL);
        char *candidate = module_candidate_path(workspace, document, module_path);
        bool matches = candidate && same_canonical_path(candidate, target_path);
        free(candidate);
        free(module_path);
        if (matches) return true;
    }
    return false;
}

/* A member declaration owns the nearest enclosing struct/data/enum body.
 * Lexer tokens are retained incrementally, so this avoids duplicating the AST
 * merely to answer a navigation request. */
static bool declaration_has_owner(const GroveLspDocument *document, const GroveLspToken *needle, const char *owner) {
    if (!document || !needle || !owner) return false;

    /* `fun Type:member` and `fun Type.member` are associated declarations
     * even though their body is not nested in the type source.  Resolve this
     * spelling first so external methods participate in the same completion,
     * navigation and implementation model as in-body methods. */
    for (size_t i = 0; i < document->tokens_len; ++i) {
        if (!token_text(document, &document->tokens[i], "fun")) continue;
        int type_at = next_code_token(document, (int)i);
        int separator = type_at >= 0 ? next_code_token(document, type_at) : -1;
        int member_at = separator >= 0 && (token_text(document, &document->tokens[separator], ":") ||
                                             token_text(document, &document->tokens[separator], "."))
                            ? next_code_token(document, separator) : -1;
        if (type_at >= 0 && member_at >= 0 && &document->tokens[member_at] == needle &&
            token_name_eq(document, &document->tokens[type_at], owner))
            return true;
    }

    const GroveLspToken *owners[128] = {0};
    const GroveLspToken *pending = NULL;
    unsigned depth = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        const GroveLspToken *tok = &document->tokens[i];
        if (tok == needle) {
            for (int d = (int)depth; d >= 0; --d)
                if (owners[d] && token_name_eq(document, owners[d], owner)) return true;
            return false;
        }
        if (token_text(document, tok, "struct") || token_text(document, tok, "data") ||
            token_text(document, tok, "enum") || token_text(document, tok, "trait")) {
            int next = next_code_token(document, (int)i);
            pending = next >= 0 && document->tokens[next].is_identifier ? &document->tokens[next] : NULL;
            continue;
        }
        if (token_text(document, tok, "{")) {
            if (depth + 1 < sizeof(owners) / sizeof(owners[0])) owners[++depth] = pending;
            pending = NULL;
            continue;
        }
        if (token_text(document, tok, "}") && depth) owners[depth--] = NULL;
    }
    return false;
}

static bool is_type_decl(const GroveLspToken *token) {
    return token && token->declaration &&
           (token->symbol_kind == GROVE_LSP_SYMBOL_STRUCT || token->symbol_kind == GROVE_LSP_SYMBOL_ENUM ||
            token->symbol_kind == GROVE_LSP_SYMBOL_INTERFACE || token->symbol_kind == GROVE_LSP_SYMBOL_TYPE_PARAMETER);
}

static size_t append_document_declarations(GroveLspDocument *document, const char *name,
                                           const char *owner, bool types_only,
                                           GroveLspSymbolRef **items, size_t *len, size_t *cap) {
    size_t before = *len;
    if (!document) return 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *tok = &document->tokens[i];
        if (!tok->declaration || !token_name_eq(document, tok, name)) continue;
        if (types_only && !is_type_decl(tok)) continue;
        if (owner && !declaration_has_owner(document, tok, owner)) continue;
        append(items, len, cap, document, tok);
    }
    return *len - before;
}

static GroveLspDocument *find_type_document(GroveLspWorkspace *workspace,
                                             GroveLspDocument *context,
                                             const char *type_name) {
    if (!workspace || !type_name) return NULL;
    GroveLspSymbolRef *items = NULL;
    size_t len = 0, cap = 0;
    append_document_declarations(context, type_name, NULL, true, &items, &len, &cap);
    if (len) { GroveLspDocument *result = items[0].document; free(items); return result; }

    /* SDK and workspace modules are indexed from their selected roots. Looking
     * up declarations by source avoids a parallel list of privileged core
     * types and also works for user-defined prelude exports. */
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *doc = workspace->documents[d];
        len = 0;
        append_document_declarations(doc, type_name, NULL, true, &items, &len, &cap);
        if (len) { GroveLspDocument *result = items[0].document; free(items); return result; }
    }
    free(items);
    return NULL;
}

static size_t resolve_use_target(GroveLspWorkspace *workspace, GroveLspDocument *document,
                                 GroveLspToken *token, GroveLspSymbolRef **items,
                                 size_t *len, size_t *cap) {
    if (!token_line_is_use(document, token)) return 0;
    const char *selected = NULL;
    const char *alias = NULL;
    char *path = use_line_module_path(document, token->line, &selected, &alias);
    if (!path) return 0;
    GroveLspDocument *module = grove_lsp_workspace_find_module(workspace, document, path);
    char *name = grove_lsp_token_name(document, token);
    size_t before = *len;
    if (module && selected && span_name_eq(selected, document, token, name)) {
        append_document_declarations(module, name, NULL, false, items, len, cap);
    } else if (module && ((alias && span_name_eq(alias, document, token, name)) ||
                          (!selected && strrchr(path, ':') && strcmp(strrchr(path, ':') + 1, name) == 0))) {
        /* A namespace has no declaration node; put Ctrl+click at its first
           public declaration, which opens the authoritative module source. */
        for (size_t i = 0; i < module->tokens_len; ++i) {
            if (module->tokens[i].declaration) { append(items, len, cap, module, &module->tokens[i]); break; }
        }
    }
    free(name);
    free(path);
    return *len - before;
}

size_t grove_lsp_collect_definitions(GroveLspWorkspace *workspace, const char *name, GroveLspSymbolRef **out) {
    if (out) *out = NULL;
    if (!workspace || !name || !out) return 0;
    GroveLspSymbolRef *items = NULL; size_t len = 0, cap = 0;
    for (size_t d = 0; d < workspace->documents_len; ++d)
        append_document_declarations(workspace->documents[d], name, NULL, false, &items, &len, &cap);
    *out = items;
    return len;
}

/* Pick the innermost declaration that is visible at `use`. This is a lexical
 * editor model rather than a replacement for the compiler resolver; it is used
 * only to avoid name-only collisions while source is still incomplete. */
static GroveLspToken *nearest_visible_declaration(GroveLspDocument *document,
                                                   GroveLspToken *use,
                                                   const char *name) {
    if (!document || !use || !name) return NULL;
    GroveLspToken *best = NULL;
    size_t best_width = SIZE_MAX;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *candidate = &document->tokens[i];
        if (!candidate->declaration || !token_name_eq(document, candidate, name)) continue;
        if (candidate != use && candidate->start > use->start) continue;
        if (candidate->scope_start > use->start || candidate->scope_end < use->end) continue;
        size_t width = candidate->scope_end >= candidate->scope_start
                       ? candidate->scope_end - candidate->scope_start : SIZE_MAX;
        if (!best || width < best_width || (width == best_width && candidate->start > best->start)) {
            best = candidate;
            best_width = width;
        }
    }
    return best;
}

size_t grove_lsp_resolve_definition(GroveLspWorkspace *workspace, GroveLspDocument *document,
                                    GroveLspToken *token, GroveLspSymbolRef **out) {
    if (out) *out = NULL;
    if (!workspace || !document || !token || !token->is_identifier || !out) return 0;
    GroveLspSymbolRef *items = NULL;
    size_t len = 0, cap = 0;
    char *name = grove_lsp_token_name(document, token);
    if (!name) return 0;

    /* Imports are navigation targets in their own right. */
    (void)resolve_use_target(workspace, document, token, &items, &len, &cap);
    if (len) { free(name); *out = items; return len; }

    int at = token_index(document, token);
    int previous = prev_code_token(document, at);
    int before_previous = previous >= 0 ? prev_code_token(document, previous) : -1;
    int following = next_code_token(document, at);

    /* `alias:Item` resolves Item inside the imported module, while clicking
       alias itself opens that module. */
    if (previous >= 0 && token_text(document, &document->tokens[previous], ":") && before_previous >= 0) {
        char *prefix = grove_lsp_token_name(document, &document->tokens[before_previous]);
        char *module_path = prefix ? grove_lsp_document_module_for_alias(document, prefix) : NULL;
        if (module_path) {
            GroveLspDocument *module = grove_lsp_workspace_find_module(workspace, document, module_path);
            append_document_declarations(module, name, NULL, false, &items, &len, &cap);
            free(module_path);
        } else if (prefix) {
            /* `Type:method` is an inherent member lookup. A chain such as
               process:Command:new first resolves Command in process. */
            GroveLspDocument *type_doc = NULL;
            int colon_before_type = prev_code_token(document, before_previous);
            int module_alias_at = colon_before_type >= 0 && token_text(document, &document->tokens[colon_before_type], ":")
                                  ? prev_code_token(document, colon_before_type) : -1;
            if (module_alias_at >= 0) {
                char *alias = grove_lsp_token_name(document, &document->tokens[module_alias_at]);
                char *path = alias ? grove_lsp_document_module_for_alias(document, alias) : NULL;
                type_doc = path ? grove_lsp_workspace_find_module(workspace, document, path) : NULL;
                free(alias); free(path);
            }
            if (!type_doc) type_doc = find_type_document(workspace, document, prefix);
            append_document_declarations(type_doc, name, prefix, false, &items, &len, &cap);
            /* Associated methods can live outside their receiver declaration
             * (`fun Counter:new`). Search the indexed workspace instead of
             * assuming the type's file owns every member. */
            for (size_t d = 0; d < workspace->documents_len; ++d) {
                GroveLspDocument *candidate = workspace->documents[d];
                if (candidate != type_doc)
                    append_document_declarations(candidate, name, prefix, false, &items, &len, &cap);
            }
        }
        free(prefix);
        if (len) { free(name); *out = items; return len; }
    }
    if (following >= 0 && token_text(document, &document->tokens[following], ":")) {
        char *module_path = grove_lsp_document_module_for_alias(document, name);
        if (module_path) {
            GroveLspDocument *module = grove_lsp_workspace_find_module(workspace, document, module_path);
            if (module) {
                for (size_t i = 0; i < module->tokens_len; ++i) {
                    if (module->tokens[i].declaration) { append(&items, &len, &cap, module, &module->tokens[i]); break; }
                }
            }
            free(module_path);
        }
        if (len) { free(name); *out = items; return len; }
    }

    /* Local declarations obey lexical scope and shadowing.  This must happen
     * after `Type:member` / imported-module handling so qualified paths retain
     * their explicit semantic meaning. */
    GroveLspToken *local = nearest_visible_declaration(document, token, name);
    if (local) {
        append(&items, &len, &cap, document, local);
        free(name);
        *out = items;
        return len;
    }

    /* Same-file declarations beat broad workspace matches. */
    append_document_declarations(document, name, NULL, false, &items, &len, &cap);
    if (!len) {
        GroveLspDocument *type_doc = find_type_document(workspace, document, name);
        if (type_doc) append_document_declarations(type_doc, name, NULL, false, &items, &len, &cap);
    }
    if (!len) {
        for (size_t d = 0; d < workspace->documents_len; ++d)
            append_document_declarations(workspace->documents[d], name, NULL, false, &items, &len, &cap);
    }

    free(name);
    *out = items;
    return len;
}

size_t grove_lsp_collect_references(GroveLspWorkspace *workspace, const char *name, GroveLspSymbolRef **out) {
    if (out) *out = NULL;
    if (!workspace || !name || !out) return 0;
    GroveLspSymbolRef *items = NULL; size_t len = 0, cap = 0;
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *document = workspace->documents[d];
        for (size_t t = 0; t < document->tokens_len; ++t)
            if (token_name_eq(document, &document->tokens[t], name)) append(&items, &len, &cap, document, &document->tokens[t]);
    }
    *out = items;
    return len;
}


static bool same_symbol(GroveLspSymbolRef left, GroveLspSymbolRef right) {
    return left.document == right.document && left.token == right.token;
}

size_t grove_lsp_collect_symbol_references(GroveLspWorkspace *workspace,
                                           GroveLspDocument *document,
                                           GroveLspToken *token,
                                           GroveLspSymbolRef **out) {
    if (out) *out = NULL;
    if (!workspace || !document || !token || !token->is_identifier || !out) return 0;
    GroveLspSymbolRef *definitions = NULL;
    size_t definitions_len = grove_lsp_resolve_definition(workspace, document, token, &definitions);
    if (!definitions_len) { free(definitions); return 0; }
    GroveLspSymbolRef target = definitions[0];
    char *name = grove_lsp_token_name(document, token);
    if (!name) { free(definitions); return 0; }

    GroveLspSymbolRef *items = NULL;
    size_t len = 0, cap = 0;
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *candidate_document = workspace->documents[d];
        for (size_t t = 0; t < candidate_document->tokens_len; ++t) {
            GroveLspToken *candidate = &candidate_document->tokens[t];
            if (!token_name_eq(candidate_document, candidate, name)) continue;
            GroveLspSymbolRef *resolved = NULL;
            size_t resolved_len = grove_lsp_resolve_definition(workspace, candidate_document, candidate, &resolved);
            bool matches = false;
            for (size_t r = 0; r < resolved_len; ++r)
                if (same_symbol(resolved[r], target)) { matches = true; break; }
            free(resolved);
            if (matches) append(&items, &len, &cap, candidate_document, candidate);
        }
    }
    free(name);
    free(definitions);
    *out = items;
    return len;
}

static size_t raw_line_start(const GroveLspDocument *document, size_t offset) {
    while (offset && document->text[offset - 1] != '\n' && document->text[offset - 1] != '\r') --offset;
    return offset;
}

static size_t raw_line_end(const GroveLspDocument *document, size_t offset) {
    while (offset < document->len && document->text[offset] != '\n' && document->text[offset] != '\r') ++offset;
    return offset;
}

static char *trimmed_copy(const char *text, size_t len) {
    while (len && isspace((unsigned char)*text)) { ++text; --len; }
    while (len && isspace((unsigned char)text[len - 1])) --len;
    char *copy = malloc(len + 1);
    if (!copy) return NULL;
    memcpy(copy, text, len);
    copy[len] = '\0';
    return copy;
}

char *grove_lsp_symbol_signature(const GroveLspDocument *document, const GroveLspToken *token) {
    if (!document || !token || token->start > document->len) return NULL;
    size_t begin = raw_line_start(document, token->start);
    size_t end = raw_line_end(document, token->end);
    int paren_depth = 0;
    size_t token_index = (size_t)(token - document->tokens);
    for (size_t i = token_index; i < document->tokens_len; ++i) {
        const GroveLspToken *part = &document->tokens[i];
        if (part->start >= end) break;
        if (token_text(document, part, "(")) ++paren_depth;
        else if (token_text(document, part, ")") && paren_depth) --paren_depth;
        else if (!paren_depth && (token_text(document, part, "{") || token_text(document, part, ";") ||
                                  token_text(document, part, "="))) {
            end = part->start;
            break;
        }
    }
    return trimmed_copy(document->text + begin, end - begin);
}

char *grove_lsp_symbol_documentation(const GroveLspDocument *document, const GroveLspToken *token) {
    if (!document || !token || token->start > document->len) return NULL;
    size_t declaration_line = raw_line_start(document, token->start);
    size_t starts[128];
    size_t count = 0;
    size_t cursor = declaration_line;
    while (cursor && count < sizeof(starts) / sizeof(starts[0])) {
        size_t previous_end = cursor;
        while (previous_end && (document->text[previous_end - 1] == '\n' || document->text[previous_end - 1] == '\r')) --previous_end;
        size_t previous_start = raw_line_start(document, previous_end);
        const char *line = document->text + previous_start;
        size_t len = previous_end - previous_start;
        while (len && isspace((unsigned char)*line)) { ++line; --len; }
        if (len < 3 || memcmp(line, "///", 3) != 0) break;
        starts[count++] = previous_start;
        cursor = previous_start;
    }
    if (!count) return NULL;

    size_t out_len = 0, out_cap = 0;
    char *out = NULL;
    for (size_t at = count; at > 0; --at) {
        size_t begin = starts[at - 1];
        size_t end = raw_line_end(document, begin);
        const char *line = document->text + begin;
        while (line < document->text + end && isspace((unsigned char)*line)) ++line;
        if ((size_t)(document->text + end - line) >= 3 && memcmp(line, "///", 3) == 0) {
            line += 3;
            if (line < document->text + end && *line == ' ') ++line;
        }
        size_t len = (size_t)(document->text + end - line);
        if (out_len + len + 2 > out_cap) {
            size_t next = out_cap ? out_cap * 2 : 128;
            while (out_len + len + 2 > next) next *= 2;
            char *grown = realloc(out, next);
            if (!grown) { free(out); return NULL; }
            out = grown; out_cap = next;
        }
        if (out_len) out[out_len++] = '\n';
        memcpy(out + out_len, line, len);
        out_len += len;
        out[out_len] = '\0';
    }
    return out;
}

bool grove_lsp_is_valid_identifier(const char *text) {
    if (!text || !*text) return false;
    if (!(text[0] == '_' || isalpha((unsigned char)text[0]))) return false;
    for (size_t i = 1; text[i]; ++i)
        if (!(text[i] == '_' || isalnum((unsigned char)text[i]))) return false;
    static const char *const keywords[] = {
        "as", "and", "const", "data", "defer", "delete", "else", "enum", "extern",
        "false", "for", "fun", "if", "impl", "in", "inline", "macro", "match",
        "not", "or", "pub", "return", "self", "struct", "super", "trait", "true",
        "type", "use", "var", "when"
    };
    for (size_t i = 0; i < sizeof(keywords) / sizeof(keywords[0]); ++i)
        if (strcmp(text, keywords[i]) == 0) return false;
    return true;
}

static int matching_block_close(const GroveLspDocument *document, int open_at);

static const GroveLspToken *enclosing_trait(const GroveLspDocument *document,
                                            const GroveLspToken *token) {
    if (!document || !token) return NULL;
    const GroveLspToken *result = NULL;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        const GroveLspToken *candidate = &document->tokens[i];
        if (!candidate->declaration || candidate->symbol_kind != GROVE_LSP_SYMBOL_INTERFACE) continue;
        int open = -1;
        for (size_t p = i + 1; p < document->tokens_len; ++p) {
            if (token_text(document, &document->tokens[p], "{")) { open = (int)p; break; }
            if (token_text(document, &document->tokens[p], ";")) break;
        }
        int close = matching_block_close(document, open);
        if (open >= 0 && close >= 0 && document->tokens[open].end <= token->start &&
            token->end <= document->tokens[close].start) {
            result = candidate;
        }
    }
    return result;
}

static int matching_block_close(const GroveLspDocument *document, int open_at) {
    int depth = 0;
    for (size_t i = (size_t)open_at; document && i < document->tokens_len; ++i) {
        if (token_text(document, &document->tokens[i], "{")) ++depth;
        else if (token_text(document, &document->tokens[i], "}") && --depth == 0) return (int)i;
    }
    return -1;
}

size_t grove_lsp_collect_implementations(GroveLspWorkspace *workspace,
                                         GroveLspDocument *document,
                                         GroveLspToken *token,
                                         GroveLspSymbolRef **out) {
    if (out) *out = NULL;
    if (!workspace || !document || !token || !out) return 0;
    GroveLspSymbolRef *defs = NULL;
    size_t defs_len = grove_lsp_resolve_definition(workspace, document, token, &defs);
    if (!defs_len) { free(defs); return 0; }
    GroveLspSymbolRef definition = defs[0];
    const GroveLspToken *trait = definition.token->symbol_kind == GROVE_LSP_SYMBOL_INTERFACE
                               ? definition.token : enclosing_trait(definition.document, definition.token);
    if (!trait) { free(defs); return 0; }
    char *trait_name = grove_lsp_token_name(definition.document, trait);
    char *member_name = definition.token == trait ? NULL : grove_lsp_token_name(definition.document, definition.token);
    if (!trait_name) { free(member_name); free(defs); return 0; }

    GroveLspSymbolRef *items = NULL;
    size_t len = 0, cap = 0;
    for (size_t d = 0; d < workspace->documents_len; ++d) {
        GroveLspDocument *candidate_document = workspace->documents[d];
        for (size_t i = 0; i < candidate_document->tokens_len; ++i) {
            GroveLspToken *impl = &candidate_document->tokens[i];
            if (!token_text(candidate_document, impl, "impl")) continue;
            int trait_at = next_code_token(candidate_document, (int)i);
            if (trait_at < 0 || !token_name_eq(candidate_document, &candidate_document->tokens[trait_at], trait_name)) continue;
            int body_open = -1;
            for (int p = trait_at; p >= 0 && p < (int)candidate_document->tokens_len; p = next_code_token(candidate_document, p)) {
                if (token_text(candidate_document, &candidate_document->tokens[p], "{")) { body_open = p; break; }
                if (token_text(candidate_document, &candidate_document->tokens[p], ";")) break;
            }
            int body_close = matching_block_close(candidate_document, body_open);
            if (!member_name) {
                append(&items, &len, &cap, candidate_document, &candidate_document->tokens[trait_at]);
                continue;
            }
            for (int p = body_open + 1; body_open >= 0 && p >= 0 && p < body_close; ++p) {
                GroveLspToken *member = &candidate_document->tokens[p];
                if (member->declaration && token_name_eq(candidate_document, member, member_name))
                    append(&items, &len, &cap, candidate_document, member);
            }
        }
    }
    free(member_name);
    free(trait_name);
    free(defs);
    *out = items;
    return len;
}

size_t grove_lsp_collect_document_symbols(GroveLspDocument *document, GroveLspSymbolRef **out) {
    if (out) *out = NULL;
    if (!document || !out) return 0;
    GroveLspSymbolRef *items = NULL; size_t len = 0, cap = 0;
    for (size_t t = 0; t < document->tokens_len; ++t)
        if (document->tokens[t].declaration) append(&items, &len, &cap, document, &document->tokens[t]);
    *out = items;
    return len;
}

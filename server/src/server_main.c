#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include "server_internal.h"
#include "protocol/json.h"

#include <grove/fmt/fmt.h>

#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef GROVE_VERSION
#define GROVE_VERSION "1.0.0 Beta"
#endif

static char *read_frame(FILE *in, size_t *length_out) {
    char header[4096];
    size_t length = 0;
    bool has_length = false;
    while (fgets(header, sizeof(header), in)) {
        if (strcmp(header, "\n") == 0 || strcmp(header, "\r\n") == 0) break;
        if (strncasecmp(header, "Content-Length:", 15) == 0) {
            char *end = NULL;
            unsigned long n = strtoul(header + 15, &end, 10);
            if (end == header + 15 || n > 64UL * 1024UL * 1024UL) return NULL;
            length = (size_t)n;
            has_length = true;
        }
    }
    if (!has_length) return NULL;
    char *payload = malloc(length + 1);
    if (!payload) return NULL;
    size_t used = 0;
    while (used < length) {
        size_t got = fread(payload + used, 1, length - used, in);
        if (!got) { free(payload); return NULL; }
        used += got;
    }
    payload[length] = 0;
    *length_out = length;
    return payload;
}

static void out_pos(GroveJsonOut *out, GroveLspPosition p) {
    grove_json_out_printf(out, "{\"line\":%u,\"character\":%u}", p.line, p.character);
}
static void out_range(GroveJsonOut *out, GroveLspRange r) {
    grove_json_out_puts(out, "{\"start\":"); out_pos(out, r.start); grove_json_out_puts(out, ",\"end\":"); out_pos(out, r.end); grove_json_out_putc(out, '}');
}
static GroveLspRange token_range(const GroveLspDocument *doc, const GroveLspToken *tok) {
    return (GroveLspRange){ grove_lsp_offset_to_position(doc, tok->start), grove_lsp_offset_to_position(doc, tok->end) };
}
static void out_location(GroveJsonOut *out, const GroveLspDocument *doc, const GroveLspToken *tok) {
    grove_json_out_puts(out, "{\"uri\":"); grove_json_out_string(out, doc->uri); grove_json_out_puts(out, ",\"range\":"); out_range(out, token_range(doc, tok)); grove_json_out_putc(out, '}');
}

static bool in_pos(const GroveJsonDoc *doc, int obj, GroveLspPosition *out) {
    int line = grove_json_object_get(doc, obj, "line");
    int character = grove_json_object_get(doc, obj, "character");
    int64_t a, b;
    if (line < 0 || character < 0 || !grove_json_i64(doc, line, &a) || !grove_json_i64(doc, character, &b) || a < 0 || b < 0) return false;
    *out = (GroveLspPosition){ .line = (uint32_t)a, .character = (uint32_t)b };
    return true;
}
static bool in_range(const GroveJsonDoc *doc, int obj, GroveLspRange *out) {
    int start = grove_json_object_get(doc, obj, "start");
    int end = grove_json_object_get(doc, obj, "end");
    return start >= 0 && end >= 0 && in_pos(doc, start, &out->start) && in_pos(doc, end, &out->end);
}
static GroveLspDocument *request_document(GroveLspWorkspace *ws, const GroveJsonDoc *doc, int params, GroveLspPosition *position) {
    int td = params >= 0 ? grove_json_object_get(doc, params, "textDocument") : -1;
    int uri = td >= 0 ? grove_json_object_get(doc, td, "uri") : -1;
    char *u = grove_json_string_dup(doc, uri);
    GroveLspDocument *result = u ? grove_lsp_workspace_find(ws, u) : NULL;
    free(u);
    if (!result) return NULL;
    if (position) {
        int p = grove_json_object_get(doc, params, "position");
        if (p < 0 || !in_pos(doc, p, position)) return NULL;
    }
    return result;
}

static void reply_result(FILE *out, const char *id, const GroveJsonOut *result) {
    GroveJsonOut message; grove_json_out_init(&message);
    grove_json_out_puts(&message, "{\"jsonrpc\":\"2.0\",\"id\":"); grove_json_out_puts(&message, id ? id : "null"); grove_json_out_puts(&message, ",\"result\":");
    if (result && result->data) grove_json_out_putn(&message, result->data, result->len); else grove_json_out_puts(&message, "null");
    grove_json_out_putc(&message, '}');
    grove_json_out_send(out, &message); grove_json_out_dispose(&message);
}
static void reply_error(FILE *out, const char *id, int code, const char *message) {
    GroveJsonOut result; grove_json_out_init(&result);
    grove_json_out_puts(&result, "{\"jsonrpc\":\"2.0\",\"id\":"); grove_json_out_puts(&result, id ? id : "null"); grove_json_out_printf(&result, ",\"error\":{\"code\":%d,\"message\":", code); grove_json_out_string(&result, message); grove_json_out_puts(&result, "}}");
    grove_json_out_send(out, &result); grove_json_out_dispose(&result);
}
static void notify(FILE *out, const char *method, const GroveJsonOut *params) {
    GroveJsonOut message; grove_json_out_init(&message);
    grove_json_out_puts(&message, "{\"jsonrpc\":\"2.0\",\"method\":"); grove_json_out_string(&message, method); grove_json_out_puts(&message, ",\"params\":");
    if (params && params->data) grove_json_out_putn(&message, params->data, params->len); else grove_json_out_puts(&message, "null");
    grove_json_out_putc(&message, '}'); grove_json_out_send(out, &message); grove_json_out_dispose(&message);
}

static int semantic_type(const GroveLspToken *tok) {
    if (tok->lex_kind == GROVE_LSP_LEX_KEYWORD) return 9;
    if (tok->lex_kind == GROVE_LSP_LEX_COMMENT) return 10;
    if (tok->lex_kind == GROVE_LSP_LEX_STRING) return 11;
    if (tok->lex_kind == GROVE_LSP_LEX_NUMBER) return 12;
    if (tok->lex_kind == GROVE_LSP_LEX_OPERATOR) return 13;
    if (!tok->is_identifier) return -1;
    switch (tok->symbol_kind) {
        case GROVE_LSP_SYMBOL_NAMESPACE: return 0;
        case GROVE_LSP_SYMBOL_STRUCT: return 3;
        case GROVE_LSP_SYMBOL_ENUM: return 2;
        case GROVE_LSP_SYMBOL_INTERFACE: return 2;
        case GROVE_LSP_SYMBOL_FUNCTION: return 7;
        case GROVE_LSP_SYMBOL_METHOD: return 8;
        case GROVE_LSP_SYMBOL_MACRO: return 15;
        case GROVE_LSP_SYMBOL_ENUM_MEMBER: return 14;
        case GROVE_LSP_SYMBOL_PROPERTY: return 6;
        default: return 5;
    }
}

static bool diagnostic_belongs_to_document(const GroveAnalysisDiagnostic *diag, const GroveLspDocument *doc) {
    /* LSP diagnostics are tied to a single URI. Never attach a diagnostic
       whose source path is unknown (or belongs to an imported module) to the
       current editor document: doing so creates false errors while opening
       core files and makes the range meaningless to the client. */
    if (!diag || !doc || !doc->path || !diag->path || !*diag->path) return false;
    if (strcmp(diag->path, doc->path) == 0) return true;
    char *left = realpath(diag->path, NULL);
    char *right = realpath(doc->path, NULL);
    bool same = left && right && strcmp(left, right) == 0;
    free(left);
    free(right);
    return same;
}

/* Diagnostics are always owned by the real frontend.  Completion has its own
 * tolerant syntax view, but it must never suppress semantic diagnostics for
 * the entire document just because one import is still being typed. */

/* A parser cannot recover an unfinished import by itself: `use std:`
 * consumes the declaration boundary and can hide every semantic diagnostic
 * below it.  The LSP masks only that unfinished line in a private, same-size
 * analysis snapshot and emits one precise E101 at the cursor.  Every offset in
 * the real frontend result remains valid for the editor buffer. */
typedef struct GroveLspRecoveredUse {
    size_t start;
    size_t end;
} GroveLspRecoveredUse;

typedef struct GroveLspAnalysisSnapshot {
    char *text;
    GroveLspRecoveredUse *incomplete_uses;
    size_t incomplete_uses_len;
    size_t incomplete_uses_cap;
} GroveLspAnalysisSnapshot;

static void snapshot_add_incomplete_use(GroveLspAnalysisSnapshot *snapshot, size_t start, size_t end) {
    if (snapshot->incomplete_uses_len == snapshot->incomplete_uses_cap) {
        size_t cap = snapshot->incomplete_uses_cap ? snapshot->incomplete_uses_cap * 2 : 4;
        GroveLspRecoveredUse *next = realloc(snapshot->incomplete_uses, cap * sizeof(*next));
        if (!next) abort();
        snapshot->incomplete_uses = next;
        snapshot->incomplete_uses_cap = cap;
    }
    snapshot->incomplete_uses[snapshot->incomplete_uses_len++] = (GroveLspRecoveredUse){ start, end };
}

static GroveLspAnalysisSnapshot analysis_snapshot_text(const GroveLspDocument *document) {
    GroveLspAnalysisSnapshot snapshot = {0};
    if (!document || !document->text) { snapshot.text = strdup(""); return snapshot; }
    snapshot.text = strdup(document->text);
    if (!snapshot.text) return snapshot;
    size_t at = 0;
    while (at < document->len) {
        size_t end = at;
        while (end < document->len && snapshot.text[end] != '\n' && snapshot.text[end] != '\r') ++end;
        size_t begin = at;
        while (begin < end && isspace((unsigned char)snapshot.text[begin])) ++begin;
        bool use_line = end - begin >= 3 && memcmp(snapshot.text + begin, "use", 3) == 0 &&
                        (begin + 3 == end || isspace((unsigned char)snapshot.text[begin + 3]));
        if (use_line) {
            size_t tail = end;
            while (tail > begin && isspace((unsigned char)snapshot.text[tail - 1])) --tail;
            if (tail > begin && snapshot.text[tail - 1] == ';') {
                --tail;
                while (tail > begin && isspace((unsigned char)snapshot.text[tail - 1])) --tail;
            }
            if (tail > begin && (snapshot.text[tail - 1] == ':' || snapshot.text[tail - 1] == '.')) {
                /* `//e ...` is a comment of the exact same width as `use ...`. */
                snapshot.text[begin] = '/';
                snapshot.text[begin + 1] = '/';
                snapshot_add_incomplete_use(&snapshot, tail - 1, tail);
            }
        }
        at = end;
        while (at < document->len && (snapshot.text[at] == '\n' || snapshot.text[at] == '\r')) ++at;
    }
    return snapshot;
}

static void analysis_snapshot_dispose(GroveLspAnalysisSnapshot *snapshot) {
    if (!snapshot) return;
    free(snapshot->text);
    free(snapshot->incomplete_uses);
    *snapshot = (GroveLspAnalysisSnapshot){0};
}

/* Keep the compiler's import graph in lock-step with the editor.  The
 * workspace index has always known about open buffers for completion and
 * navigation; diagnostics must use the same snapshots instead of reading an
 * older sibling module from disk. */
static GroveAnalysisOverlay *workspace_analysis_overlays(const GroveLspWorkspace *workspace,
                                                         size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!workspace) return NULL;
    size_t count = 0;
    for (size_t i = 0; i < workspace->documents_len; ++i) {
        const GroveLspDocument *candidate = workspace->documents[i];
        if (candidate->open && candidate->path && candidate->text) ++count;
    }
    if (!count) return NULL;
    GroveAnalysisOverlay *overlays = calloc(count, sizeof(*overlays));
    if (!overlays) abort();
    size_t at = 0;
    for (size_t i = 0; i < workspace->documents_len; ++i) {
        const GroveLspDocument *candidate = workspace->documents[i];
        if (!candidate->open || !candidate->path || !candidate->text) continue;
        overlays[at++] = (GroveAnalysisOverlay){
            .path = candidate->path,
            .text = candidate->text,
            .text_len = candidate->len,
        };
    }
    if (out_len) *out_len = at;
    return overlays;
}

static void publish_diagnostics(FILE *out, GroveLspWorkspace *ws, GroveLspDocument *doc) {
    GroveJsonOut params; grove_json_out_init(&params);
    grove_json_out_puts(&params, "{\"uri\":"); grove_json_out_string(&params, doc->uri); grove_json_out_printf(&params, ",\"version\":%" PRId64 ",\"diagnostics\":[", doc->version);
    GroveAnalysisResult result = {0};
    /* Keep diagnostics and navigation on the exact same SDK.  This is the
       backend-free, full gvc frontend pipeline: lexer, parser, module graph,
       resolver, type checker, trait checks and lowering validation. */
    GroveLspAnalysisSnapshot snapshot = analysis_snapshot_text(doc);
    size_t overlays_len = 0;
    GroveAnalysisOverlay *overlays = workspace_analysis_overlays(ws, &overlays_len);
    (void)grove_analysis_check_source_with_root_and_overlays(
        doc->path ? doc->path : doc->uri,
        snapshot.text ? snapshot.text : (doc->text ? doc->text : ""), doc->len,
        ws ? ws->core_path : NULL, ws ? ws->root_path : NULL,
        overlays, overlays_len, &result);
    free(overlays);
    bool first = true;
    for (size_t i = 0; i < result.diagnostics_len; ++i) {
        const GroveAnalysisDiagnostic *diag = &result.diagnostics[i];
        if (!diagnostic_belongs_to_document(diag, doc)) continue;
        if (!first) grove_json_out_putc(&params, ',');
        first = false;
        size_t start = diag->start > doc->len ? doc->len : diag->start;
        size_t end = diag->end > doc->len ? doc->len : diag->end;
        if (end < start) end = start;
        GroveLspRange range = { grove_lsp_offset_to_position(doc, start), grove_lsp_offset_to_position(doc, end) };
        grove_json_out_puts(&params, "{\"range\":"); out_range(&params, range);
        grove_json_out_printf(&params, ",\"severity\":%d,\"code\":", (int)diag->severity);
        grove_json_out_string(&params, diag->code);
        grove_json_out_puts(&params, ",\"source\":\"grove\",\"message\":");
        if (diag->hint && *diag->hint) {
            GroveJsonOut text; grove_json_out_init(&text);
            grove_json_out_puts(&text, diag->message ? diag->message : "diagnostic");
            grove_json_out_puts(&text, "\n\nhelp: "); grove_json_out_puts(&text, diag->hint);
            grove_json_out_string(&params, text.data); grove_json_out_dispose(&text);
        } else grove_json_out_string(&params, diag->message ? diag->message : "diagnostic");
        grove_json_out_putc(&params, '}');
    }
    for (size_t i = 0; i < snapshot.incomplete_uses_len; ++i) {
        const GroveLspRecoveredUse recovered = snapshot.incomplete_uses[i];
        if (!first) grove_json_out_putc(&params, ',');
        first = false;
        GroveLspRange range = {
            grove_lsp_offset_to_position(doc, recovered.start),
            grove_lsp_offset_to_position(doc, recovered.end),
        };
        grove_json_out_puts(&params, "{\"range\":"); out_range(&params, range);
        grove_json_out_puts(&params, ",\"severity\":1,\"code\":\"E101\",\"source\":\"grove\",\"message\":");
        grove_json_out_string(&params, "incomplete use path\n\nhelp: add a module component after ':' or a public symbol after '.'");
        grove_json_out_putc(&params, '}');
    }
    grove_analysis_result_dispose(&result);
    analysis_snapshot_dispose(&snapshot);
    grove_json_out_puts(&params, "]}");
    notify(out, "textDocument/publishDiagnostics", &params);
    grove_json_out_dispose(&params);
}

/* A changed module can invalidate an importer, but recompiling every open
 * buffer on every keystroke is quadratic and starves the JSON-RPC loop. Walk
 * only the reverse import closure. The predicate is side-effect-free, so this
 * pass never causes a workspace rescan while publishing diagnostics. */
static void publish_affected_diagnostics(FILE *out, GroveLspWorkspace *ws,
                                         GroveLspDocument *changed) {
    if (!ws || !changed || !ws->documents_len) return;
    bool *affected = calloc(ws->documents_len, sizeof(*affected));
    if (!affected) abort();
    size_t changed_index = ws->documents_len;
    for (size_t i = 0; i < ws->documents_len; ++i)
        if (ws->documents[i] == changed) { changed_index = i; break; }
    if (changed_index == ws->documents_len) { free(affected); return; }
    affected[changed_index] = true;
    bool grew = true;
    while (grew) {
        grew = false;
        for (size_t importer = 0; importer < ws->documents_len; ++importer) {
            GroveLspDocument *document = ws->documents[importer];
            if (affected[importer] || !document->open) continue;
            for (size_t dependency = 0; dependency < ws->documents_len; ++dependency) {
                GroveLspDocument *source = ws->documents[dependency];
                if (!affected[dependency] || !source->path) continue;
                if (grove_lsp_workspace_document_imports_path(ws, document, source->path)) {
                    affected[importer] = true;
                    grew = true;
                    break;
                }
            }
        }
    }
    for (size_t i = 0; i < ws->documents_len; ++i)
        if (affected[i] && ws->documents[i]->open) publish_diagnostics(out, ws, ws->documents[i]);
    free(affected);
}

static void result_initialize(GroveJsonOut *out) {
    grove_json_out_puts(out,
        "{\"capabilities\":{"
        "\"positionEncoding\":\"utf-16\",\"textDocumentSync\":2,"
        "\"completionProvider\":{\"triggerCharacters\":[\".\",\":\",\"@\",\"[\",\" \"]},"
        "\"hoverProvider\":true,\"definitionProvider\":true,\"declarationProvider\":true,\"typeDefinitionProvider\":true,\"implementationProvider\":true,\"referencesProvider\":true,"
        "\"documentHighlightProvider\":true,\"documentSymbolProvider\":true,\"workspaceSymbolProvider\":true,"
        "\"renameProvider\":{\"prepareProvider\":true},\"documentFormattingProvider\":true,\"documentRangeFormattingProvider\":true,"
        "\"foldingRangeProvider\":true,\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]},"
        "\"semanticTokensProvider\":{\"legend\":{\"tokenTypes\":[\"namespace\",\"type\",\"class\",\"struct\",\"parameter\",\"variable\",\"property\",\"function\",\"method\",\"keyword\",\"comment\",\"string\",\"number\",\"operator\",\"enumMember\",\"macro\"],\"tokenModifiers\":[\"declaration\",\"readonly\"]},\"full\":true,\"range\":true},"
        "\"codeActionProvider\":{\"codeActionKinds\":[\"quickfix\",\"source.format\"]}},\"serverInfo\":{\"name\":\"grove\",\"version\":\"" GROVE_VERSION "\"}}");
}

static void result_semantic(GroveJsonOut *out, GroveLspDocument *doc) {
    grove_json_out_puts(out, "{\"data\":[");
    uint32_t last_line = 0, last_char = 0; bool first = true;
    for (size_t i = 0; doc && i < doc->tokens_len; ++i) {
        GroveLspToken *tok = &doc->tokens[i]; int type = semantic_type(tok); if (type < 0) continue;
        GroveLspPosition end = grove_lsp_offset_to_position(doc, tok->end);
        uint32_t length = end.line == tok->line ? end.character - tok->character : (uint32_t)(tok->end - tok->start);
        if (!length) continue;
        uint32_t dline = tok->line - last_line;
        uint32_t dchar = dline ? tok->character : tok->character - last_char;
        if (!first) grove_json_out_putc(out, ',');
        first = false;
        grove_json_out_printf(out, "%u,%u,%u,%d,%d", dline, dchar, length, type, (tok->declaration ? 1 : 0) | (tok->readonly ? 2 : 0));
        last_line = tok->line; last_char = tok->character;
    }
    grove_json_out_puts(out, "]}");
}

static void result_completion(GroveJsonOut *out, GroveLspWorkspace *ws,
                              GroveLspDocument *document, GroveLspPosition position) {
    GroveLspCompletionItem *items = NULL;
    size_t count = grove_lsp_collect_completions(ws, document, position, &items);
    grove_json_out_puts(out, "{\"isIncomplete\":false,\"items\":[");
    for (size_t i = 0; i < count; ++i) {
        GroveLspCompletionItem *item = &items[i];
        if (i) grove_json_out_putc(out, ',');
        grove_json_out_puts(out, "{\"label\":"); grove_json_out_string(out, item->label ? item->label : "");
        grove_json_out_printf(out, ",\"kind\":%d", item->kind);
        if (item->detail) { grove_json_out_puts(out, ",\"detail\":"); grove_json_out_string(out, item->detail); }
        if (item->documentation) {
            grove_json_out_puts(out, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
            grove_json_out_string(out, item->documentation);
            grove_json_out_putc(out, '}');
        }
        if (item->insert_text) { grove_json_out_puts(out, ",\"insertText\":"); grove_json_out_string(out, item->insert_text); }
        if (item->snippet) grove_json_out_puts(out, ",\"insertTextFormat\":2");
        if (item->sort_text) { grove_json_out_puts(out, ",\"sortText\":"); grove_json_out_string(out, item->sort_text); }
        grove_json_out_putc(out, '}');
    }
    grove_json_out_puts(out, "]}");
    grove_lsp_completion_items_dispose(items, count);
}

static void result_locations(GroveJsonOut *out, GroveLspSymbolRef *refs, size_t count) {
    grove_json_out_putc(out, '[');
    for (size_t i = 0; i < count; ++i) { if (i) grove_json_out_putc(out, ','); out_location(out, refs[i].document, refs[i].token); }
    grove_json_out_putc(out, ']');
}

static void result_hover(GroveJsonOut *out, GroveLspWorkspace *ws, GroveLspDocument *doc, GroveLspPosition pos) {
    GroveLspToken *tok = grove_lsp_token_at(doc, pos);
    if (!tok || !tok->is_identifier) { grove_json_out_puts(out, "null"); return; }
    GroveLspSymbolRef *defs = NULL;
    size_t count = grove_lsp_resolve_definition(ws, doc, tok, &defs);
    GroveLspSymbolRef ref = count ? defs[0] : (GroveLspSymbolRef){ doc, tok };
    char *signature = grove_lsp_symbol_signature(ref.document, ref.token);
    char *documentation = grove_lsp_symbol_documentation(ref.document, ref.token);
    char *name = grove_lsp_token_name(ref.document, ref.token);
    GroveJsonOut markdown; grove_json_out_init(&markdown);
    grove_json_out_puts(&markdown, "```grove\n");
    grove_json_out_puts(&markdown, signature && *signature ? signature : (name ? name : "symbol"));
    grove_json_out_puts(&markdown, "\n```");
    if (documentation && *documentation) {
        grove_json_out_puts(&markdown, "\n\n");
        grove_json_out_puts(&markdown, documentation);
    }
    grove_json_out_puts(&markdown, "\n\n---\n\nDefined in `");
    grove_json_out_puts(&markdown, ref.document->path ? ref.document->path : ref.document->uri);
    grove_json_out_putc(&markdown, '`');
    grove_json_out_puts(out, "{\"contents\":{\"kind\":\"markdown\",\"value\":");
    grove_json_out_string(out, markdown.data ? markdown.data : "");
    grove_json_out_puts(out, "},\"range\":");
    out_range(out, token_range(doc, tok));
    grove_json_out_putc(out, '}');
    grove_json_out_dispose(&markdown);
    free(name);
    free(signature);
    free(documentation);
    free(defs);
}

static void result_doc_symbols(GroveJsonOut *out, GroveLspDocument *doc) {
    GroveLspSymbolRef *symbols = NULL; size_t count = grove_lsp_collect_document_symbols(doc, &symbols);
    grove_json_out_putc(out, '[');
    for (size_t i = 0; i < count; ++i) {
        if (i) grove_json_out_putc(out, ',');
        char *name = grove_lsp_token_name(symbols[i].document, symbols[i].token);
        GroveLspRange range = token_range(symbols[i].document, symbols[i].token);
        char *signature = grove_lsp_symbol_signature(symbols[i].document, symbols[i].token);
        grove_json_out_puts(out, "{\"name\":"); grove_json_out_string(out, name ? name : "symbol");
        if (signature && *signature) { grove_json_out_puts(out, ",\"detail\":"); grove_json_out_string(out, signature); }
        grove_json_out_printf(out, ",\"kind\":%d,\"range\":", symbols[i].token->symbol_kind); out_range(out, range); grove_json_out_puts(out, ",\"selectionRange\":"); out_range(out, range); grove_json_out_putc(out, '}');
        free(signature);
        free(name);
    }
    grove_json_out_putc(out, ']'); free(symbols);
}

static void result_workspace_symbols(GroveJsonOut *out, GroveLspWorkspace *ws, const char *query) {
    grove_json_out_putc(out, '['); bool first = true; size_t emitted = 0;
    for (size_t d = 0; ws && d < ws->documents_len && emitted < 256; ++d) for (size_t t = 0; t < ws->documents[d]->tokens_len && emitted < 256; ++t) {
        GroveLspToken *tok = &ws->documents[d]->tokens[t]; if (!tok->declaration) continue;
        char *name = grove_lsp_token_name(ws->documents[d], tok); if (!name) continue;
        bool matches = !query || !*query || strcasestr(name, query);
        if (!matches) { free(name); continue; }
        if (!first) grove_json_out_putc(out, ',');
        first = false; ++emitted;
        grove_json_out_puts(out, "{\"name\":"); grove_json_out_string(out, name); grove_json_out_printf(out, ",\"kind\":%d,\"location\":", tok->symbol_kind); out_location(out, ws->documents[d], tok); grove_json_out_putc(out, '}');
        free(name);
    }
    grove_json_out_putc(out, ']');
}

static void result_format(GroveJsonOut *out, GroveLspDocument *doc) {
    if (!doc) { grove_json_out_puts(out, "[]"); return; }
    size_t len = 0; char *formatted = grove_fmt_format_text(doc->text, doc->len, &len);
    if (!formatted) { grove_json_out_puts(out, "[]"); return; }
    GroveLspRange all = { {0, 0}, grove_lsp_offset_to_position(doc, doc->len) };
    grove_json_out_puts(out, "[{\"range\":"); out_range(out, all); grove_json_out_puts(out, ",\"newText\":"); grove_json_out_string(out, formatted); grove_json_out_puts(out, "}]");
    free(formatted);
}

static void result_folding(GroveJsonOut *out, GroveLspDocument *doc) {
    grove_json_out_putc(out, '['); uint32_t stack[256]; size_t top = 0; bool first = true;
    for (size_t i = 0; doc && i < doc->tokens_len; ++i) {
        GroveLspToken *tok = &doc->tokens[i];
        if (tok->end - tok->start == 1 && doc->text[tok->start] == '{' && top < 256) stack[top++] = tok->line;
        if (tok->end - tok->start == 1 && doc->text[tok->start] == '}' && top) {
            uint32_t begin = stack[--top];
            if (tok->line > begin) { if (!first) grove_json_out_putc(out, ',');
        first = false; grove_json_out_printf(out, "{\"startLine\":%u,\"endLine\":%u,\"kind\":\"region\"}", begin, tok->line); }
        }
    }
    grove_json_out_putc(out, ']');
}

static void result_rename(GroveJsonOut *out, GroveLspWorkspace *ws, GroveLspDocument *doc, GroveLspPosition pos, const char *replacement) {
    GroveLspToken *tok = grove_lsp_token_at(doc, pos); char *name = grove_lsp_token_name(doc, tok);
    if (!name || !replacement || !grove_lsp_is_valid_identifier(replacement)) { grove_json_out_puts(out, "null"); free(name); return; }
    GroveLspSymbolRef *refs = NULL; size_t count = grove_lsp_collect_symbol_references(ws, doc, tok, &refs);
    grove_json_out_puts(out, "{\"changes\":{"); bool first_doc = true;
    for (size_t d = 0; d < ws->documents_len; ++d) {
        GroveLspDocument *item = ws->documents[d]; bool has = false;
        for (size_t i = 0; i < count; ++i) if (refs[i].document == item) { has = true; break; }
        if (!has) continue;
        if (!first_doc) grove_json_out_putc(out, ',');
        first_doc = false;
        grove_json_out_string(out, item->uri); grove_json_out_puts(out, ":["); bool first_edit = true;
        for (size_t i = 0; i < count; ++i) if (refs[i].document == item) {
            if (!first_edit) grove_json_out_putc(out, ',');
            first_edit = false;
            grove_json_out_puts(out, "{\"range\":"); out_range(out, token_range(item, refs[i].token)); grove_json_out_puts(out, ",\"newText\":"); grove_json_out_string(out, replacement); grove_json_out_putc(out, '}');
        }
        grove_json_out_putc(out, ']');
    }
    grove_json_out_puts(out, "}}"); free(refs); free(name);
}


static int previous_code_token(const GroveLspDocument *document, int at) {
    for (int i = at - 1; document && i >= 0; --i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return i;
    return -1;
}

static int next_code_token_server(const GroveLspDocument *document, int at) {
    for (size_t i = (size_t)at + 1; document && i < document->tokens_len; ++i)
        if (document->tokens[i].lex_kind != GROVE_LSP_LEX_COMMENT) return (int)i;
    return -1;
}

static int token_index_server(const GroveLspDocument *document, const GroveLspToken *token) {
    if (!document || !token || token < document->tokens || token >= document->tokens + document->tokens_len) return -1;
    return (int)(token - document->tokens);
}

static GroveLspToken *type_annotation_token(const GroveLspDocument *document,
                                             const GroveLspToken *declaration) {
    int at = token_index_server(document, declaration);
    if (at < 0) return NULL;
    int paren_depth = 0;
    bool after_decl = false;
    for (int i = at; i >= 0 && i < (int)document->tokens_len; i = next_code_token_server(document, i)) {
        const GroveLspToken *part = &document->tokens[i];
        if (i == at) { after_decl = true; continue; }
        if (part->line > declaration->line + 1 && paren_depth == 0) break;
        if (part->end - part->start == 1 && document->text[part->start] == '(') { ++paren_depth; continue; }
        if (part->end - part->start == 1 && document->text[part->start] == ')' && paren_depth) { --paren_depth; continue; }
        bool is_function = declaration->symbol_kind == GROVE_LSP_SYMBOL_FUNCTION ||
                           declaration->symbol_kind == GROVE_LSP_SYMBOL_METHOD;
        bool is_arrow = part->end - part->start == 2 &&
                        document->text[part->start] == '-' && document->text[part->start + 1] == '>';
        bool is_annotation = part->end - part->start == 1 && document->text[part->start] == ':';
        if ((is_function && paren_depth == 0 && is_arrow) || (!is_function && is_annotation)) {
            int type = next_code_token_server(document, i);
            return type >= 0 && document->tokens[type].is_identifier ? &document->tokens[type] : NULL;
        }
        if (after_decl && (part->end - part->start == 1 &&
                           (document->text[part->start] == '=' || document->text[part->start] == '{' ||
                            document->text[part->start] == ';'))) break;
    }
    return NULL;
}

static void result_type_definition(GroveJsonOut *out, GroveLspWorkspace *ws,
                                   GroveLspDocument *document, GroveLspPosition pos) {
    GroveLspToken *token = grove_lsp_token_at(document, pos);
    GroveLspSymbolRef *defs = NULL;
    size_t defs_len = grove_lsp_resolve_definition(ws, document, token, &defs);
    if (!defs_len) { grove_json_out_puts(out, "[]"); free(defs); return; }
    GroveLspToken *type = type_annotation_token(defs[0].document, defs[0].token);
    if (!type && (defs[0].token->symbol_kind == GROVE_LSP_SYMBOL_STRUCT ||
                  defs[0].token->symbol_kind == GROVE_LSP_SYMBOL_ENUM ||
                  defs[0].token->symbol_kind == GROVE_LSP_SYMBOL_INTERFACE)) {
        result_locations(out, defs, defs_len);
        free(defs);
        return;
    }
    GroveLspSymbolRef *type_defs = NULL;
    size_t type_defs_len = type ? grove_lsp_resolve_definition(ws, defs[0].document, type, &type_defs) : 0;
    result_locations(out, type_defs, type_defs_len);
    free(type_defs);
    free(defs);
}

static void result_signature_help(GroveJsonOut *out, GroveLspWorkspace *ws,
                                  GroveLspDocument *document, GroveLspPosition position) {
    if (!document) { grove_json_out_puts(out, "null"); return; }
    size_t offset = grove_lsp_position_to_offset(document, position);
    int stack[128];
    int depth = 0;
    int active_parameter = 0;
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        if (token->start >= offset) break;
        if (token->end - token->start == 1 && document->text[token->start] == '(') {
            if (depth < (int)(sizeof(stack) / sizeof(stack[0]))) stack[depth++] = (int)i;
            active_parameter = 0;
        } else if (token->end - token->start == 1 && document->text[token->start] == ')' && depth) {
            --depth;
        } else if (depth && token->end - token->start == 1 && document->text[token->start] == ',') {
            ++active_parameter;
        }
    }
    if (!depth) { grove_json_out_puts(out, "null"); return; }
    int open = stack[depth - 1];
    int callee_at = previous_code_token(document, open);
    if (callee_at < 0 || !document->tokens[callee_at].is_identifier) { grove_json_out_puts(out, "null"); return; }
    GroveLspSymbolRef *defs = NULL;
    size_t defs_len = grove_lsp_resolve_definition(ws, document, &document->tokens[callee_at], &defs);
    if (!defs_len) { grove_json_out_puts(out, "null"); free(defs); return; }
    char *signature = grove_lsp_symbol_signature(defs[0].document, defs[0].token);
    char *documentation = grove_lsp_symbol_documentation(defs[0].document, defs[0].token);
    grove_json_out_puts(out, "{\"signatures\":[{\"label\":");
    grove_json_out_string(out, signature && *signature ? signature : "call");
    if (documentation && *documentation) {
        grove_json_out_puts(out, ",\"documentation\":{\"kind\":\"markdown\",\"value\":");
        grove_json_out_string(out, documentation);
        grove_json_out_putc(out, '}');
    }
    grove_json_out_puts(out, "}],\"activeSignature\":0,\"activeParameter\":");
    grove_json_out_printf(out, "%d}", active_parameter);
    free(signature);
    free(documentation);
    free(defs);
}

static void result_implementations(GroveJsonOut *out, GroveLspWorkspace *ws,
                                   GroveLspDocument *document, GroveLspPosition position) {
    GroveLspToken *token = grove_lsp_token_at(document, position);
    GroveLspSymbolRef *items = NULL;
    size_t len = grove_lsp_collect_implementations(ws, document, token, &items);
    result_locations(out, items, len);
    free(items);
}

static void result_code_actions(GroveJsonOut *out, GroveLspDocument *document) {
    if (!document) { grove_json_out_puts(out, "[]"); return; }
    size_t length = 0;
    char *formatted = grove_fmt_format_text(document->text, document->len, &length);
    GroveLspRange all = { {0, 0}, grove_lsp_offset_to_position(document, document->len) };
    grove_json_out_puts(out, "[");
    if (formatted && strcmp(formatted, document->text) != 0) {
        grove_json_out_puts(out, "{\"title\":\"Grove: Format document\",\"kind\":\"source.format\",\"edit\":{\"changes\":{");
        grove_json_out_string(out, document->uri);
        grove_json_out_puts(out, ":[{\"range\":");
        out_range(out, all);
        grove_json_out_puts(out, ",\"newText\":");
        grove_json_out_string(out, formatted);
        grove_json_out_puts(out, "}]}}}");
    }
    grove_json_out_puts(out, "]");
    free(formatted);
}

static void on_open(GroveLspWorkspace *ws, FILE *out, const GroveJsonDoc *doc, int params) {
    int td = grove_json_object_get(doc, params, "textDocument");
    int uri = td >= 0 ? grove_json_object_get(doc, td, "uri") : -1;
    int text = td >= 0 ? grove_json_object_get(doc, td, "text") : -1;
    int version = td >= 0 ? grove_json_object_get(doc, td, "version") : -1;
    char *u = grove_json_string_dup(doc, uri); char *source = grove_json_string_dup(doc, text); int64_t v = 0; (void)grove_json_i64(doc, version, &v);
    if (u && source) {
        GroveLspDocument *document = grove_lsp_workspace_open(ws, u, source, v);
        /* Project indexing can discover additional source files. Documents have
           stable allocations, and the URI lookup keeps this path explicit. */
        char *document_path = document && document->path ? strdup(document->path) : NULL;
        /* Folder workspaces are optional in VS Code. Index the current file's
           project/sibling context before diagnostics so `use super:mod1` is
           resolved even when the editor was launched on one .gv file. */
        grove_lsp_workspace_index_document_context(ws, document_path);
        (void)grove_lsp_workspace_discover_sdk(ws, document_path);
        grove_lsp_workspace_index_sdk(ws);
        /* Add only the document's declared module edges. This is intentionally
           after SDK discovery so `std:` and `core:` use their manifest paths. */
        grove_lsp_workspace_index_document_imports(ws, document);
        document = grove_lsp_workspace_find(ws, u);
        if (document) publish_affected_diagnostics(out, ws, document);
        free(document_path);
    }
    free(u); free(source);
}
static void on_change(GroveLspWorkspace *ws, FILE *out, const GroveJsonDoc *doc, int params) {
    int td = grove_json_object_get(doc, params, "textDocument"); int uri = td >= 0 ? grove_json_object_get(doc, td, "uri") : -1;
    int version = td >= 0 ? grove_json_object_get(doc, td, "version") : -1; int changes = grove_json_object_get(doc, params, "contentChanges");
    char *u = grove_json_string_dup(doc, uri); GroveLspDocument *document = u ? grove_lsp_workspace_find(ws, u) : NULL; int64_t v = 0; (void)grove_json_i64(doc, version, &v);
    if (document && changes >= 0) for (size_t i = 0; i < grove_json_array_len(doc, changes); ++i) {
        int change = grove_json_array_get(doc, changes, i); int text = grove_json_object_get(doc, change, "text"); int range = grove_json_object_get(doc, change, "range");
        char *replacement = grove_json_string_dup(doc, text); GroveLspRange r; bool has_range = range >= 0 && in_range(doc, range, &r);
        if (replacement) { (void)grove_lsp_document_apply_change(document, has_range ? &r : NULL, replacement); free(replacement); }
    }
    if (document) {
        document->version = v;
        /* A changed `use` line can add an exact dependency, but never causes
           discovery of unrelated workspace files. */
        grove_lsp_workspace_index_document_imports(ws, document);
        publish_affected_diagnostics(out, ws, document);
    }
    free(u);
}
static void on_close(GroveLspWorkspace *ws, FILE *out, const GroveJsonDoc *doc, int params) {
    int td = grove_json_object_get(doc, params, "textDocument"); int uri = td >= 0 ? grove_json_object_get(doc, td, "uri") : -1; char *u = grove_json_string_dup(doc, uri);
    if (u) {
        grove_lsp_workspace_close(ws, u);
        GroveJsonOut params_out; grove_json_out_init(&params_out);
        grove_json_out_puts(&params_out, "{\"uri\":"); grove_json_out_string(&params_out, u);
        grove_json_out_puts(&params_out, ",\"diagnostics\":[]}");
        notify(out, "textDocument/publishDiagnostics", &params_out);
        grove_json_out_dispose(&params_out);
        GroveLspDocument *closed = grove_lsp_workspace_find(ws, u);
        if (closed) publish_affected_diagnostics(out, ws, closed);
        free(u);
    }
}

static void handle_notification(GroveLspWorkspace *ws, FILE *out, const GroveJsonDoc *doc, const char *method, int params) {
    if (strcmp(method, "initialized") == 0) {
        ws->initialized = true;
        (void)grove_lsp_workspace_discover_sdk(ws, ws->root_path);
        grove_lsp_workspace_index_sdk(ws);
        return;
    }
    if (params < 0) return;
    if (strcmp(method, "textDocument/didOpen") == 0) on_open(ws, out, doc, params);
    else if (strcmp(method, "textDocument/didChange") == 0) on_change(ws, out, doc, params);
    else if (strcmp(method, "textDocument/didSave") == 0) {
        GroveLspDocument *item = request_document(ws, doc, params, NULL);
        if (item) publish_affected_diagnostics(out, ws, item);
    }
    else if (strcmp(method, "textDocument/didClose") == 0) on_close(ws, out, doc, params);
}

static void handle_request(GroveLspWorkspace *ws, FILE *out, const GroveJsonDoc *doc, const char *id, const char *method, int params) {
    GroveJsonOut result; grove_json_out_init(&result);
    if (strcmp(method, "initialize") == 0) {
        /* A workspace folder is the editor-selected root. rootUri is retained
           only for single-root clients that do not send workspaceFolders. */
        char *uri = NULL;
        if (params >= 0) {
            int folders = grove_json_object_get(doc, params, "workspaceFolders");
            int first = grove_json_array_get(doc, folders, 0);
            int folder_uri = first >= 0 ? grove_json_object_get(doc, first, "uri") : -1;
            uri = grove_json_string_dup(doc, folder_uri);
        }
        if (!uri && params >= 0) {
            int root = grove_json_object_get(doc, params, "rootUri");
            uri = grove_json_string_dup(doc, root);
        }
        if (uri) { grove_lsp_workspace_set_root(ws, uri); free(uri); }
        (void)grove_lsp_workspace_discover_sdk(ws, ws->root_path);
        result_initialize(&result); reply_result(out, id, &result);
    } else if (strcmp(method, "shutdown") == 0) {
        ws->shutdown_requested = true; grove_json_out_puts(&result, "null"); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/semanticTokens/full") == 0 || strcmp(method, "textDocument/semanticTokens/range") == 0) {
        result_semantic(&result, request_document(ws, doc, params, NULL)); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/completion") == 0) {
        GroveLspPosition pos;
        GroveLspDocument *item = request_document(ws, doc, params, &pos);
        result_completion(&result, ws, item, pos); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/hover") == 0) {
        GroveLspPosition pos; result_hover(&result, ws, request_document(ws, doc, params, &pos), pos); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/definition") == 0 || strcmp(method, "textDocument/declaration") == 0) {
        GroveLspPosition pos;
        GroveLspDocument *item = request_document(ws, doc, params, &pos);
        GroveLspToken *tok = grove_lsp_token_at(item, pos);
        GroveLspSymbolRef *refs = NULL;
        size_t count = grove_lsp_resolve_definition(ws, item, tok, &refs);
        result_locations(&result, refs, count);
        free(refs);
        reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/references") == 0) {
        GroveLspPosition pos; GroveLspDocument *item = request_document(ws, doc, params, &pos); GroveLspToken *tok = grove_lsp_token_at(item, pos); GroveLspSymbolRef *refs = NULL; size_t count = grove_lsp_collect_symbol_references(ws, item, tok, &refs); result_locations(&result, refs, count); free(refs); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/documentHighlight") == 0) {
        GroveLspPosition pos; GroveLspDocument *item = request_document(ws, doc, params, &pos); GroveLspToken *tok = grove_lsp_token_at(item, pos); GroveLspSymbolRef *refs = NULL; size_t count = grove_lsp_collect_symbol_references(ws, item, tok, &refs); grove_json_out_putc(&result, '['); bool first = true; for (size_t i = 0; i < count; ++i) if (refs[i].document == item) { if (!first) grove_json_out_putc(&result, ','); first = false; grove_json_out_puts(&result, "{\"range\":"); out_range(&result, token_range(item, refs[i].token)); grove_json_out_puts(&result, ",\"kind\":1}"); } grove_json_out_putc(&result, ']'); free(refs); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/documentSymbol") == 0) {
        result_doc_symbols(&result, request_document(ws, doc, params, NULL)); reply_result(out, id, &result);
    } else if (strcmp(method, "workspace/symbol") == 0) {
        int query = params >= 0 ? grove_json_object_get(doc, params, "query") : -1; char *q = grove_json_string_dup(doc, query); result_workspace_symbols(&result, ws, q); free(q); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/formatting") == 0 || strcmp(method, "textDocument/rangeFormatting") == 0) {
        result_format(&result, request_document(ws, doc, params, NULL)); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/foldingRange") == 0) {
        result_folding(&result, request_document(ws, doc, params, NULL)); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/prepareRename") == 0) {
        GroveLspPosition pos; GroveLspDocument *item = request_document(ws, doc, params, &pos); GroveLspToken *tok = grove_lsp_token_at(item, pos);
        if (!tok || !tok->is_identifier) grove_json_out_puts(&result, "null"); else { char *name = grove_lsp_token_name(item, tok); grove_json_out_puts(&result, "{\"range\":"); out_range(&result, token_range(item, tok)); grove_json_out_puts(&result, ",\"placeholder\":"); grove_json_out_string(&result, name ? name : ""); grove_json_out_putc(&result, '}'); free(name); }
        reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/rename") == 0) {
        GroveLspPosition pos; GroveLspDocument *item = request_document(ws, doc, params, &pos); int new_name = params >= 0 ? grove_json_object_get(doc, params, "newName") : -1; char *replacement = grove_json_string_dup(doc, new_name); result_rename(&result, ws, item, pos, replacement); free(replacement); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/signatureHelp") == 0) {
        GroveLspPosition pos; result_signature_help(&result, ws, request_document(ws, doc, params, &pos), pos); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/typeDefinition") == 0) {
        GroveLspPosition pos; result_type_definition(&result, ws, request_document(ws, doc, params, &pos), pos); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/implementation") == 0) {
        GroveLspPosition pos; result_implementations(&result, ws, request_document(ws, doc, params, &pos), pos); reply_result(out, id, &result);
    } else if (strcmp(method, "textDocument/codeAction") == 0) {
        result_code_actions(&result, request_document(ws, doc, params, NULL)); reply_result(out, id, &result);
    } else reply_error(out, id, -32601, "Method not found");
    grove_json_out_dispose(&result);
}

int grove_server_main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--stdio") == 0) continue;
        if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-V") == 0) { printf("grove server %s\n", GROVE_VERSION); return 0; }
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) { fputs("usage: grove server [--stdio]\n", stdout); return 0; }
        fprintf(stderr, "grove server: unknown option '%s'\n", argv[i]); return 2;
    }
    GroveLspWorkspace ws; grove_lsp_workspace_init(&ws);
    int status = 0;
    for (;;) {
        size_t len = 0; char *text = read_frame(stdin, &len); if (!text) break;
        GroveJsonDoc doc = {0};
        if (!grove_json_parse(&doc, text, len)) { free(text); continue; }
        int root = grove_json_root(&doc); int method_token = grove_json_object_get(&doc, root, "method"); int id_token = grove_json_object_get(&doc, root, "id"); int params = grove_json_object_get(&doc, root, "params");
        char *method = grove_json_string_dup(&doc, method_token); char *id = grove_json_raw_dup(&doc, id_token);
        if (method) { if (id) handle_request(&ws, stdout, &doc, id, method, params); else handle_notification(&ws, stdout, &doc, method, params); }
        bool exit_now = method && strcmp(method, "exit") == 0;
        free(method); free(id); grove_json_dispose(&doc); free(text);
        if (exit_now) { status = ws.shutdown_requested ? 0 : 1; break; }
    }
    grove_lsp_workspace_dispose(&ws);
    return status;
}

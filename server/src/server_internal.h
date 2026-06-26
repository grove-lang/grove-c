#ifndef GROVE_SERVER_INTERNAL_H
#define GROVE_SERVER_INTERNAL_H

#include <grove/analysis/analysis.h>
#include <grove/server/server.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum GroveLspLexKind {
    GROVE_LSP_LEX_IDENTIFIER,
    GROVE_LSP_LEX_KEYWORD,
    GROVE_LSP_LEX_STRING,
    GROVE_LSP_LEX_NUMBER,
    GROVE_LSP_LEX_COMMENT,
    GROVE_LSP_LEX_OPERATOR,
    GROVE_LSP_LEX_PUNCT,
} GroveLspLexKind;

typedef enum GroveLspSymbolKind {
    GROVE_LSP_SYMBOL_VARIABLE = 13,
    GROVE_LSP_SYMBOL_FUNCTION = 12,
    GROVE_LSP_SYMBOL_METHOD = 6,
    GROVE_LSP_SYMBOL_STRUCT = 23,
    GROVE_LSP_SYMBOL_ENUM = 10,
    GROVE_LSP_SYMBOL_INTERFACE = 11,
    GROVE_LSP_SYMBOL_TYPE_PARAMETER = 26,
    GROVE_LSP_SYMBOL_NAMESPACE = 3,
    GROVE_LSP_SYMBOL_PROPERTY = 7,
    GROVE_LSP_SYMBOL_CONSTANT = 14,
    GROVE_LSP_SYMBOL_MACRO = 25,
    GROVE_LSP_SYMBOL_ENUM_MEMBER = 20,
} GroveLspSymbolKind;

typedef struct GroveLspToken {
    size_t start;
    size_t end;
    uint32_t line;
    uint32_t character;
    GroveLspLexKind lex_kind;
    GroveLspSymbolKind symbol_kind;
    bool declaration;
    bool readonly;
    /* Public declarations are the only declarations surfaced through an imported module. */
    bool is_public;
    bool is_identifier;
    /* Lexical interval of the innermost block that owns this token.  The
       interval is computed from the actual token stream, so local resolution
       and rename can respect shadowing without a name-only global table. */
    size_t scope_start;
    size_t scope_end;
} GroveLspToken;

typedef struct GroveLspDocument {
    char *uri;
    char *path;
    char *text;
    size_t len;
    int64_t version;
    bool open;
    /* SDK documents are indexed read-only alongside the user workspace. They
       remain ordinary LSP documents so locations can point to the real source
       files that ship with Grove. */
    bool is_sdk;
    bool is_core;
    GroveLspToken *tokens;
    size_t tokens_len;
    size_t tokens_cap;
} GroveLspDocument;

typedef struct GroveLspWorkspace {
    /* Documents are individually allocated so pointers handed to completion,
       navigation and the import resolver stay valid while the index grows. */
    GroveLspDocument **documents;
    size_t documents_len;
    size_t documents_cap;
    char *root_uri;
    char *root_path;
    char *sdk_root;
    /* Every SDK path comes from CORE-MANIFEST.conf through GroveToolchain.
       The LSP must never reconstruct these paths from an installation prefix
       or assume that the prelude is named prelude.gv. */
    char *core_path;
    char *prelude_path;
    char *std_path;
    /* The workspace root is an import anchor, not a filesystem crawl target.
       User source enters this index through opened documents and exact `use`
       edges; the server never recursively walks arbitrary workspace folders. */
    bool sdk_indexed;
    bool shutdown_requested;
    bool initialized;
} GroveLspWorkspace;

typedef struct GroveLspPosition { uint32_t line; uint32_t character; } GroveLspPosition;
typedef struct GroveLspRange { GroveLspPosition start; GroveLspPosition end; } GroveLspRange;

typedef struct GroveLspSymbolRef {
    GroveLspDocument *document;
    GroveLspToken *token;
} GroveLspSymbolRef;

typedef struct GroveLspCompletionItem {
    char *label;
    char *detail;
    char *documentation;
    char *insert_text;
    char *sort_text;
    GroveLspSymbolKind kind;
    /* LSP insertTextFormat=2 when the completion carries tab stops. */
    bool snippet;
} GroveLspCompletionItem;

void grove_lsp_workspace_init(GroveLspWorkspace *workspace);
void grove_lsp_workspace_dispose(GroveLspWorkspace *workspace);
void grove_lsp_workspace_set_root(GroveLspWorkspace *workspace, const char *uri);
/* SDK roots are compiler-owned, finite source trees. This recursive indexer is
   intentionally private to the toolchain surface; it must never receive a user
   workspace root. */
void grove_lsp_workspace_index_sdk_path(GroveLspWorkspace *workspace, const char *directory);

typedef struct GroveLspModuleChild {
    char *name;
    bool is_namespace;
} GroveLspModuleChild;

/* Enumerate one requested module directory only. It neither follows symlinks
   nor descends into child folders, so completion is bounded by its response
   budget rather than by the size of a workspace. */
size_t grove_lsp_workspace_list_module_children(GroveLspWorkspace *workspace,
                                                 GroveLspDocument *context,
                                                 const char *module_path,
                                                 size_t limit,
                                                 GroveLspModuleChild **out);
void grove_lsp_workspace_module_children_dispose(GroveLspModuleChild *items, size_t len);
/* Load one on-disk module into the logical workspace on demand. This is used
   for `super:` imports when an editor opened a loose file or when a sibling
   module has not been opened yet. The returned document remains owned by the
   workspace. */
GroveLspDocument *grove_lsp_workspace_load_disk_document(GroveLspWorkspace *workspace, const char *path);
/* Establish the editor-selected workspace root for an opened document. For a
   loose file, its sibling directory becomes the temporary root. This function
   deliberately performs no directory traversal. */
void grove_lsp_workspace_index_document_context(GroveLspWorkspace *workspace, const char *path);
/* Load exact direct imports of a document into the semantic workspace. It
   follows source edges only; it never discovers modules by walking the root. */
void grove_lsp_workspace_index_document_imports(GroveLspWorkspace *workspace,
                                                GroveLspDocument *document);
/* Resolve the active toolchain from a source-tree/workspace ancestor,
   environment selection, or the executable runtime. Its manifest, prelude
   and explicit std root are verified before analysis or indexing. */
bool grove_lsp_workspace_discover_sdk(GroveLspWorkspace *workspace, const char *hint_path);
void grove_lsp_workspace_index_sdk(GroveLspWorkspace *workspace);
/* Returns the exact prelude source declared by CORE-MANIFEST.conf. The
   document is loaded into the SDK index on demand and remains workspace-owned. */
GroveLspDocument *grove_lsp_workspace_prelude(GroveLspWorkspace *workspace);
GroveLspDocument *grove_lsp_workspace_open(GroveLspWorkspace *workspace, const char *uri, const char *text, int64_t version);
GroveLspDocument *grove_lsp_workspace_find(GroveLspWorkspace *workspace, const char *uri);
void grove_lsp_workspace_close(GroveLspWorkspace *workspace, const char *uri);
bool grove_lsp_document_apply_change(GroveLspDocument *document, const GroveLspRange *range, const char *text);
void grove_lsp_document_scan(GroveLspDocument *document);
size_t grove_lsp_position_to_offset(const GroveLspDocument *document, GroveLspPosition position);
GroveLspPosition grove_lsp_offset_to_position(const GroveLspDocument *document, size_t offset);
GroveLspToken *grove_lsp_token_at(GroveLspDocument *document, GroveLspPosition position);
char *grove_lsp_token_name(const GroveLspDocument *document, const GroveLspToken *token);

size_t grove_lsp_collect_definitions(GroveLspWorkspace *workspace, const char *name, GroveLspSymbolRef **out);
/* Context-aware lookup is used for navigation. It understands `use`, module
   aliases, qualified `module:Type` paths and inherent members before falling
   back to the workspace symbol index. */
size_t grove_lsp_resolve_definition(GroveLspWorkspace *workspace, GroveLspDocument *document,
                                    GroveLspToken *token, GroveLspSymbolRef **out);
size_t grove_lsp_collect_references(GroveLspWorkspace *workspace, const char *name, GroveLspSymbolRef **out);
/* Identity-aware references resolve each candidate before including it. This
 * keeps shadowed locals and same-spelling declarations out of highlights and
 * rename edits. */
size_t grove_lsp_collect_symbol_references(GroveLspWorkspace *workspace,
                                           GroveLspDocument *document,
                                           GroveLspToken *token,
                                           GroveLspSymbolRef **out);
size_t grove_lsp_collect_document_symbols(GroveLspDocument *document, GroveLspSymbolRef **out);

/* Source-derived presentation helpers. Completion, hover and signature help
 * share the declaration text and preceding documentation rather than owning
 * parallel hand-written API descriptions. */
char *grove_lsp_symbol_signature(const GroveLspDocument *document, const GroveLspToken *token);
char *grove_lsp_symbol_documentation(const GroveLspDocument *document, const GroveLspToken *token);
bool grove_lsp_is_valid_identifier(const char *text);
/* Tolerant expression type-flow, sourced from indexed declarations and generic
 * signatures. It is used only for editor completion, never as compiler truth.
 * The returned type text is caller-owned. */
char *grove_lsp_infer_expression_type(GroveLspWorkspace *workspace, GroveLspDocument *document,
                                      size_t cursor_offset, const char *expression);
size_t grove_lsp_collect_implementations(GroveLspWorkspace *workspace,
                                         GroveLspDocument *document,
                                         GroveLspToken *token,
                                         GroveLspSymbolRef **out);

/* Indexed module lookup is shared by navigation and completion.  The caller
 * never owns the returned document. */
GroveLspDocument *grove_lsp_workspace_find_module(GroveLspWorkspace *workspace,
                                                  GroveLspDocument *context,
                                                  const char *module_path);
char *grove_lsp_document_module_for_alias(const GroveLspDocument *document, const char *alias);
/* Side-effect-free direct-import predicate used to invalidate only actual
   dependents after an editor buffer changes. */
bool grove_lsp_workspace_document_imports_path(const GroveLspWorkspace *workspace,
                                               const GroveLspDocument *document,
                                               const char *target_path);

/* Completion is context-aware: it returns import roots/modules while writing
 * `use`, public exports after `module:`, members after `Type:`, and only
 * visible workspace/prelude names in ordinary expression positions. */
size_t grove_lsp_collect_completions(GroveLspWorkspace *workspace,
                                     GroveLspDocument *document,
                                     GroveLspPosition position,
                                     GroveLspCompletionItem **out);
void grove_lsp_completion_items_dispose(GroveLspCompletionItem *items, size_t len);

#endif

#define _POSIX_C_SOURCE 200809L
#include "../server_internal.h"

#include <ctype.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>


static int hex_value(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static char *uri_to_path(const char *uri) {
    if (!uri) return NULL;
    const char *p = uri;
    if (strncmp(p, "file://", 7) == 0) {
        p += 7;
        if (strncmp(p, "localhost/", 10) == 0) p += 9;
    }
    size_t n = strlen(p);
    char *out = malloc(n + 1);
    if (!out) return NULL;
    char *w = out;
    for (size_t i = 0; i < n; ++i) {
        if (p[i] == '%' && i + 2 < n) {
            int hi = hex_value(p[i + 1]), lo = hex_value(p[i + 2]);
            if (hi >= 0 && lo >= 0) { *w++ = (char)((hi << 4) | lo); i += 2; continue; }
        }
        *w++ = p[i];
    }
    *w = 0;
    return out;
}

static bool uri_needs_escape(unsigned char ch) {
    return !(isalnum(ch) || ch == '/' || ch == '-' || ch == '_' || ch == '.' || ch == '~' || ch == ':');
}

static char *path_to_uri(const char *path) {
    if (!path) return NULL;
    size_t n = strlen(path);
    char *out = malloc(8 + n * 3 + 1);
    if (!out) return NULL;
    char *w = out;
    memcpy(w, "file://", 7); w += 7;
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)path; *p; ++p) {
        if (uri_needs_escape(*p)) { *w++ = '%'; *w++ = hex[*p >> 4]; *w++ = hex[*p & 15]; }
        else *w++ = (char)*p;
    }
    *w = 0;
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

static char *read_text(const char *path, size_t *out_len) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return NULL; }
    long end = ftell(file);
    if (end < 0 || fseek(file, 0, SEEK_SET) != 0) { fclose(file); return NULL; }
    char *text = malloc((size_t)end + 1);
    if (!text) { fclose(file); return NULL; }
    size_t read = fread(text, 1, (size_t)end, file);
    fclose(file);
    if (read != (size_t)end) { free(text); return NULL; }
    text[read] = 0;
    if (out_len) *out_len = read;
    return text;
}

static void document_dispose(GroveLspDocument *document) {
    if (!document) return;
    free(document->uri); free(document->path); free(document->text); free(document->tokens);
    *document = (GroveLspDocument){0};
}

void grove_lsp_workspace_init(GroveLspWorkspace *workspace) { if (workspace) *workspace = (GroveLspWorkspace){0}; }
void grove_lsp_workspace_dispose(GroveLspWorkspace *workspace) {
    if (!workspace) return;
    for (size_t i = 0; i < workspace->documents_len; ++i) { document_dispose(workspace->documents[i]); free(workspace->documents[i]); }
    free(workspace->documents);
    free(workspace->root_uri);
    free(workspace->root_path);
    free(workspace->sdk_root);
    free(workspace->core_path);
    free(workspace->prelude_path);
    free(workspace->std_path);
    *workspace = (GroveLspWorkspace){0};
}

GroveLspDocument *grove_lsp_workspace_find(GroveLspWorkspace *workspace, const char *uri) {
    if (!workspace || !uri) return NULL;
    for (size_t i = 0; i < workspace->documents_len; ++i) if (workspace->documents[i]->uri && strcmp(workspace->documents[i]->uri, uri) == 0) return workspace->documents[i];
    return NULL;
}

static GroveLspDocument *workspace_add(GroveLspWorkspace *workspace, const char *uri) {
    if (workspace->documents_len == workspace->documents_cap) {
        size_t cap = workspace->documents_cap ? workspace->documents_cap * 2 : 64;
        GroveLspDocument **next = realloc(workspace->documents, cap * sizeof(*next));
        if (!next) abort();
        workspace->documents = next; workspace->documents_cap = cap;
    }
    GroveLspDocument *document = calloc(1, sizeof(*document));
    if (!document) abort();
    document->uri = strdup(uri);
    document->path = uri_to_path(uri);
    workspace->documents[workspace->documents_len++] = document;
    return document;
}

static void document_set_text(GroveLspDocument *document, const char *text, size_t len) {
    char *copy = malloc(len + 1);
    if (!copy) abort();
    memcpy(copy, text, len); copy[len] = 0;
    free(document->text);
    document->text = copy; document->len = len;
    grove_lsp_document_scan(document);
}

GroveLspDocument *grove_lsp_workspace_open(GroveLspWorkspace *workspace, const char *uri, const char *text, int64_t version) {
    GroveLspDocument *document = grove_lsp_workspace_find(workspace, uri);
    if (!document) document = workspace_add(workspace, uri);
    if (!document->path) document->path = uri_to_path(uri);
    document_set_text(document, text ? text : "", text ? strlen(text) : 0);
    document->version = version;
    document->open = true;
    return document;
}

void grove_lsp_workspace_close(GroveLspWorkspace *workspace, const char *uri) {
    GroveLspDocument *document = grove_lsp_workspace_find(workspace, uri);
    if (!document) return;
    document->open = false;
    size_t len = 0;
    char *disk = read_text(document->path, &len);
    if (disk) { document_set_text(document, disk, len); free(disk); }
}

void grove_lsp_workspace_set_root(GroveLspWorkspace *workspace, const char *uri) {
    if (!workspace) return;
    char *decoded = uri ? uri_to_path(uri) : NULL;
    char *canonical = decoded ? realpath(decoded, NULL) : NULL;
    free(workspace->root_uri); free(workspace->root_path);
    workspace->root_uri = uri ? strdup(uri) : NULL;
    workspace->root_path = canonical ? canonical : decoded;
    if (canonical) free(decoded);
    /* `root:` is the editor-selected workspace root. Canonicalizing it keeps
       import resolution, disk indexing, overlays, and definitions on one
       stable path identity instead of accidentally deriving a package root. */
    (void)grove_lsp_workspace_discover_sdk(workspace, workspace->root_path);
}

static bool has_gv_suffix(const char *name) {
    size_t n = name ? strlen(name) : 0;
    return n > 3 && strcmp(name + n - 3, ".gv") == 0;
}

static char *join_path(const char *left, const char *right) {
    if (!left || !right || !*left || !*right) return NULL;
    size_t a = strlen(left), b = strlen(right);
    char *out = malloc(a + b + 2);
    if (!out) return NULL;
    memcpy(out, left, a);
    out[a] = '/';
    memcpy(out + a + 1, right, b + 1);
    return out;
}

/* This traversal is reserved for the selected SDK. It uses lstat so a broken
 * or cyclic symlink cannot make the server recurse outside the toolchain. User
 * workspaces never enter here: their source graph is loaded through exact
 * imports instead. */
static void workspace_index_sdk_tree(GroveLspWorkspace *workspace, const char *directory) {
    if (!workspace || !directory) return;
    DIR *dir = opendir(directory);
    if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char *path = join_path(directory, entry->d_name);
        if (!path) continue;
        struct stat st;
        if (lstat(path, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                workspace_index_sdk_tree(workspace, path);
            } else if (S_ISREG(st.st_mode) && has_gv_suffix(entry->d_name)) {
                (void)grove_lsp_workspace_load_disk_document(workspace, path);
            }
        }
        free(path);
    }
    closedir(dir);
}

void grove_lsp_workspace_index_sdk_path(GroveLspWorkspace *workspace, const char *directory) {
    if (!workspace || !directory || !*directory) return;
    workspace_index_sdk_tree(workspace, directory);
}

static bool module_component_valid(const char *text, size_t len) {
    if (!text || !len) return false;
    char *component = malloc(len + 1);
    if (!component) return false;
    memcpy(component, text, len);
    component[len] = '\0';
    bool valid = grove_lsp_is_valid_identifier(component);
    free(component);
    return valid;
}

/* Resolve only a syntactically representable module namespace to a directory.
 * A module path is made exclusively from identifiers and ':' separators, so it
 * cannot smuggle '..', separators, or a filesystem-specific escape into the
 * workspace root. */
static char *module_directory_path(const GroveLspWorkspace *workspace,
                                   const GroveLspDocument *context,
                                   const char *module_path) {
    if (!workspace || !module_path || !*module_path) return NULL;
    const char *base = NULL;
    const char *tail = NULL;
    char *owned_base = NULL;
    if (strcmp(module_path, "root") == 0) {
        base = workspace->root_path;
        tail = "";
    } else if (strncmp(module_path, "root:", 5) == 0) {
        base = workspace->root_path;
        tail = module_path + 5;
    } else if (strcmp(module_path, "super") == 0) {
        owned_base = context && context->path ? dirname_dup(context->path) : NULL;
        base = owned_base;
        tail = "";
    } else if (strncmp(module_path, "super:", 6) == 0) {
        owned_base = context && context->path ? dirname_dup(context->path) : NULL;
        base = owned_base;
        tail = module_path + 6;
    } else if (strcmp(module_path, "std") == 0) {
        base = workspace->std_path;
        tail = "";
    } else if (strncmp(module_path, "std:", 4) == 0) {
        base = workspace->std_path;
        tail = module_path + 4;
    } else if (strcmp(module_path, "core") == 0) {
        base = workspace->core_path;
        tail = "";
    } else if (strncmp(module_path, "core:", 5) == 0) {
        base = workspace->core_path;
        tail = module_path + 5;
    }
    if (!base || !*base || !tail) { free(owned_base); return NULL; }
    char *out = strdup(base);
    if (!out) { free(owned_base); return NULL; }
    const char *at = tail;
    while (*at) {
        const char *colon = strchr(at, ':');
        size_t n = colon ? (size_t)(colon - at) : strlen(at);
        if (!module_component_valid(at, n)) { free(out); free(owned_base); return NULL; }
        /* Grow explicitly for a module component to keep this parser
           independent from path normalization. */
        size_t old = strlen(out);
        char *grown = realloc(out, old + n + 2);
        if (!grown) { free(out); free(owned_base); return NULL; }
        out = grown;
        out[old] = '/';
        memcpy(out + old + 1, at, n);
        out[old + n + 1] = '\0';
        if (!colon) break;
        at = colon + 1;
        if (!*at) { free(out); free(owned_base); return NULL; }
    }
    free(owned_base);
    return out;
}

static bool module_child_exists(const GroveLspModuleChild *items, size_t len, const char *name) {
    for (size_t i = 0; i < len; ++i)
        if (items[i].name && strcmp(items[i].name, name) == 0) return true;
    return false;
}

static int module_child_compare(const void *left, const void *right) {
    const GroveLspModuleChild *a = left;
    const GroveLspModuleChild *b = right;
    return strcmp(a->name, b->name);
}

size_t grove_lsp_workspace_list_module_children(GroveLspWorkspace *workspace,
                                                 GroveLspDocument *context,
                                                 const char *module_path,
                                                 size_t limit,
                                                 GroveLspModuleChild **out) {
    if (out) *out = NULL;
    if (!workspace || !module_path || !*module_path || !out || !limit) return 0;
    char *directory = module_directory_path(workspace, context, module_path);
    if (!directory) return 0;
    DIR *dir = opendir(directory);
    if (!dir) { free(directory); return 0; }
    GroveLspModuleChild *items = NULL;
    size_t len = 0, cap = 0;
    struct dirent *entry;
    while (len < limit && (entry = readdir(dir))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char *candidate = join_path(directory, entry->d_name);
        if (!candidate) continue;
        struct stat st;
        bool namespace = false;
        const char *label = NULL;
        char *owned_label = NULL;
        if (lstat(candidate, &st) == 0 && S_ISDIR(st.st_mode) && module_component_valid(entry->d_name, strlen(entry->d_name))) {
            namespace = true;
            label = entry->d_name;
        } else if (S_ISREG(st.st_mode) && has_gv_suffix(entry->d_name)) {
            size_t name_len = strlen(entry->d_name) - 3;
            if (module_component_valid(entry->d_name, name_len)) {
                owned_label = malloc(name_len + 1);
                if (owned_label) {
                    memcpy(owned_label, entry->d_name, name_len);
                    owned_label[name_len] = '\0';
                    label = owned_label;
                }
            }
        }
        if (label && !module_child_exists(items, len, label)) {
            if (len == cap) {
                size_t next = cap ? cap * 2 : 16;
                if (next > limit) next = limit;
                GroveLspModuleChild *grown = realloc(items, next * sizeof(*grown));
                if (!grown) { free(owned_label); free(candidate); break; }
                items = grown;
                cap = next;
            }
            char *name = strdup(label);
            if (name) items[len++] = (GroveLspModuleChild){ .name = name, .is_namespace = namespace };
        }
        free(owned_label);
        free(candidate);
    }
    closedir(dir);
    free(directory);
    if (len > 1) qsort(items, len, sizeof(*items), module_child_compare);
    *out = items;
    return len;
}

void grove_lsp_workspace_module_children_dispose(GroveLspModuleChild *items, size_t len) {
    if (!items) return;
    for (size_t i = 0; i < len; ++i) free(items[i].name);
    free(items);
}

GroveLspDocument *grove_lsp_workspace_load_disk_document(GroveLspWorkspace *workspace, const char *path) {
    if (!workspace || !path || !*path) return NULL;
    char *canonical = realpath(path, NULL);
    const char *actual = canonical ? canonical : path;
    char *uri = path_to_uri(actual);
    if (!uri) { free(canonical); return NULL; }
    GroveLspDocument *document = grove_lsp_workspace_find(workspace, uri);
    if (!document) {
        size_t len = 0;
        char *text = read_text(actual, &len);
        if (text) {
            document = workspace_add(workspace, uri);
            document_set_text(document, text, len);
            free(text);
        }
    }
    free(uri);
    free(canonical);
    return document;
}

void grove_lsp_workspace_index_document_context(GroveLspWorkspace *workspace, const char *path) {
    if (!workspace || !path || !*path) return;
    /* The editor workspace is authoritative. A loose file only establishes an
       import anchor; it never triggers a project-wide filesystem walk. */
    if (!workspace->root_path) {
        char *directory = dirname_dup(path);
        if (!directory) return;
        workspace->root_path = directory;
        workspace->root_uri = path_to_uri(directory);
    }
}

static size_t utf8_bytes(const unsigned char *p, size_t remain) {
    if (!remain || p[0] < 0x80) return 1;
    if ((p[0] & 0xe0) == 0xc0 && remain >= 2) return 2;
    if ((p[0] & 0xf0) == 0xe0 && remain >= 3) return 3;
    if ((p[0] & 0xf8) == 0xf0 && remain >= 4) return 4;
    return 1;
}
static uint32_t utf16_units(const unsigned char *p, size_t remain) { return remain && p[0] >= 0xf0 ? 2 : 1; }

size_t grove_lsp_position_to_offset(const GroveLspDocument *document, GroveLspPosition position) {
    if (!document || !document->text) return 0;
    size_t offset = 0; uint32_t line = 0;
    while (offset < document->len && line < position.line) {
        if (document->text[offset++] == '\n') ++line;
        else if (offset < document->len && document->text[offset - 1] == '\r') { if (document->text[offset] == '\n') ++offset; ++line; }
    }
    uint32_t character = 0;
    while (offset < document->len && document->text[offset] != '\n' && document->text[offset] != '\r' && character < position.character) {
        size_t width = utf8_bytes((const unsigned char *)document->text + offset, document->len - offset);
        uint32_t units = utf16_units((const unsigned char *)document->text + offset, document->len - offset);
        if (character + units > position.character) break;
        offset += width; character += units;
    }
    return offset;
}

GroveLspPosition grove_lsp_offset_to_position(const GroveLspDocument *document, size_t offset) {
    GroveLspPosition position = {0};
    if (!document || !document->text) return position;
    if (offset > document->len) offset = document->len;
    size_t at = 0;
    while (at < offset) {
        if (document->text[at] == '\n') { ++at; ++position.line; position.character = 0; continue; }
        if (document->text[at] == '\r') { ++at; if (at < offset && document->text[at] == '\n') ++at; ++position.line; position.character = 0; continue; }
        position.character += utf16_units((const unsigned char *)document->text + at, offset - at);
        at += utf8_bytes((const unsigned char *)document->text + at, offset - at);
    }
    return position;
}

bool grove_lsp_document_apply_change(GroveLspDocument *document, const GroveLspRange *range, const char *text) {
    if (!document || !text) return false;
    if (!range) { document_set_text(document, text, strlen(text)); return true; }
    size_t start = grove_lsp_position_to_offset(document, range->start);
    size_t end = grove_lsp_position_to_offset(document, range->end);
    if (end < start || end > document->len) return false;
    size_t replacement = strlen(text);
    char *next = malloc(start + replacement + (document->len - end) + 1);
    if (!next) return false;
    memcpy(next, document->text, start);
    memcpy(next + start, text, replacement);
    memcpy(next + start + replacement, document->text + end, document->len - end);
    document->len = start + replacement + (document->len - end);
    next[document->len] = 0;
    free(document->text); document->text = next;
    grove_lsp_document_scan(document);
    return true;
}

GroveLspToken *grove_lsp_token_at(GroveLspDocument *document, GroveLspPosition position) {
    if (!document) return NULL;
    size_t offset = grove_lsp_position_to_offset(document, position);
    for (size_t i = 0; i < document->tokens_len; ++i) {
        GroveLspToken *token = &document->tokens[i];
        /* Token ends are exclusive byte offsets.  Treating `end` as inclusive
           made Ctrl+Click at the start of `Command` after `proc:` select the
           colon token instead of the identifier. */
        if (token->start <= offset && offset < token->end) return token;
    }
    return NULL;
}

char *grove_lsp_token_name(const GroveLspDocument *document, const GroveLspToken *token) {
    if (!document || !token || !token->is_identifier || token->end < token->start || token->end > document->len) return NULL;
    size_t n = token->end - token->start;
    char *name = malloc(n + 1);
    if (!name) return NULL;
    memcpy(name, document->text + token->start, n); name[n] = 0;
    return name;
}

#define _POSIX_C_SOURCE 200809L
#include "../server_internal.h"

#include <grove/toolchain/toolchain.h>
#include <grove/support/path.h>

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *sdk_parent(const char *path) {
    if (!path || !*path) return NULL;
    char *out = strdup(path);
    if (!out) abort();
    size_t length = strlen(out);
    while (length > 1 && out[length - 1] == '/') out[--length] = '\0';
    char *slash = strrchr(out, '/');
    if (!slash) { free(out); return strdup("."); }
    if (slash == out) { out[1] = '\0'; return out; }
    *slash = '\0';
    return out;
}

static char *sdk_manifest_from_ancestor(const char *hint) {
    if (!hint || !*hint) return NULL;
    char *current = realpath(hint, NULL);
    if (!current) current = strdup(hint);
    if (!current) return NULL;
    struct stat status = {0};
    if (stat(current, &status) == 0 && !S_ISDIR(status.st_mode)) {
        char *parent = sdk_parent(current);
        free(current);
        current = parent;
    }
    for (unsigned depth = 0; current && depth < 32; ++depth) {
        char *manifest = grove_path_join2(current, "CORE-MANIFEST.conf");
        if (access(manifest, R_OK) == 0) { free(current); return manifest; }
        free(manifest);
        char *parent = sdk_parent(current);
        if (!parent || strcmp(parent, current) == 0) { free(parent); break; }
        free(current);
        current = parent;
    }
    free(current);
    return NULL;
}

static bool sdk_path_is_inside(const char *path, const char *root) {
    if (!path || !root) return false;
    size_t root_len = strlen(root);
    return strncmp(path, root, root_len) == 0 &&
           (path[root_len] == '/' || path[root_len] == '\0');
}

static bool sdk_same_path(const char *left, const char *right) {
    if (!left || !right) return left == right;
    return strcmp(left, right) == 0;
}

static void sdk_set_toolchain(GroveLspWorkspace *workspace, const GroveToolchain *toolchain) {
    if (!workspace || !toolchain || !toolchain->core_path || !toolchain->prelude_path || !toolchain->std_path) return;
    if (sdk_same_path(workspace->core_path, toolchain->core_path) &&
        sdk_same_path(workspace->prelude_path, toolchain->prelude_path) &&
        sdk_same_path(workspace->std_path, toolchain->std_path)) return;
    free(workspace->sdk_root);
    free(workspace->core_path);
    free(workspace->prelude_path);
    free(workspace->std_path);
    workspace->sdk_root = toolchain->runtime_root ? strdup(toolchain->runtime_root) : NULL;
    workspace->core_path = strdup(toolchain->core_path);
    workspace->prelude_path = strdup(toolchain->prelude_path);
    workspace->std_path = strdup(toolchain->std_path);
    workspace->sdk_indexed = false;
}

bool grove_lsp_workspace_discover_sdk(GroveLspWorkspace *workspace, const char *hint_path) {
    if (!workspace) return false;
    char *manifest = sdk_manifest_from_ancestor(hint_path);
    if (!manifest && workspace->root_path) manifest = sdk_manifest_from_ancestor(workspace->root_path);
    GroveToolchainRequest request = { .manifest_path = manifest };
    GroveToolchain toolchain = {0};
    char *error = NULL;
    bool ok = grove_toolchain_resolve(&toolchain, &request, NULL, &error);
    free(manifest);
    free(error);
    if (!ok) { grove_toolchain_dispose(&toolchain); return false; }
    sdk_set_toolchain(workspace, &toolchain);
    grove_toolchain_dispose(&toolchain);
    return workspace->core_path != NULL;
}

void grove_lsp_workspace_index_sdk(GroveLspWorkspace *workspace) {
    if (!workspace) return;
    if (!workspace->core_path && !grove_lsp_workspace_discover_sdk(workspace, workspace->root_path)) return;
    if (workspace->sdk_indexed) return;
    grove_lsp_workspace_index_sdk_path(workspace, workspace->core_path);
    grove_lsp_workspace_index_sdk_path(workspace, workspace->std_path);
    for (size_t i = 0; i < workspace->documents_len; ++i) {
        GroveLspDocument *document = workspace->documents[i];
        if (!document->path) continue;
        /* std commonly lives below core. Match it first so its semantic
           namespace remains std: rather than accidentally becoming core:std:. */
        if (sdk_path_is_inside(document->path, workspace->std_path)) {
            document->is_sdk = true;
            document->is_core = false;
        } else if (sdk_path_is_inside(document->path, workspace->core_path)) {
            document->is_sdk = true;
            document->is_core = true;
        }
    }
    workspace->sdk_indexed = true;
}

/* The compiler decides the implicit prelude through CORE-MANIFEST.conf.  Keep
 * the LSP on that same path rather than assuming core:prelude or prelude.gv. */
GroveLspDocument *grove_lsp_workspace_prelude(GroveLspWorkspace *workspace) {
    if (!workspace) return NULL;
    if (!workspace->prelude_path && !grove_lsp_workspace_discover_sdk(workspace, workspace->root_path)) return NULL;
    if (!workspace->prelude_path) return NULL;
    GroveLspDocument *document = grove_lsp_workspace_load_disk_document(workspace, workspace->prelude_path);
    if (document) {
        document->is_sdk = true;
        document->is_core = true;
    }
    return document;
}

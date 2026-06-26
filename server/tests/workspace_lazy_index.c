#define _POSIX_C_SOURCE 200809L
#include "../src/server_internal.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* This is a focused filesystem-boundary test for document.c. The production
 * lexer/discovery implementations are not needed to prove that workspace root
 * completion stays one-directory deep. */
void grove_lsp_document_scan(GroveLspDocument *document) { (void)document; }
bool grove_lsp_workspace_discover_sdk(GroveLspWorkspace *workspace, const char *hint_path) {
    (void)workspace;
    (void)hint_path;
    return false;
}
bool grove_lsp_is_valid_identifier(const char *text) {
    if (!text || !*text) return false;
    unsigned char first = (unsigned char)text[0];
    if (!(first == '_' || (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z'))) return false;
    for (const unsigned char *at = (const unsigned char *)text + 1; *at; ++at)
        if (!(*at == '_' || (*at >= 'a' && *at <= 'z') || (*at >= 'A' && *at <= 'Z') || (*at >= '0' && *at <= '9')))
            return false;
    return true;
}

static void mkdir_or_die(const char *path) {
    if (mkdir(path, 0700) != 0) { perror(path); abort(); }
}

static void write_or_die(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    if (!file) { perror(path); abort(); }
    fputs(text, file);
    if (fclose(file) != 0) { perror(path); abort(); }
}

static bool contains(const GroveLspModuleChild *items, size_t len, const char *name, bool namespace) {
    for (size_t i = 0; i < len; ++i)
        if (strcmp(items[i].name, name) == 0 && items[i].is_namespace == namespace) return true;
    return false;
}

int main(void) {
    char template[] = "/tmp/grove-lsp-index-XXXXXX";
    char *root = mkdtemp(template);
    assert(root);
    char path[4096];

    snprintf(path, sizeof(path), "%s/main.gv", root);
    write_or_die(path, "fun main() {}\n");
    snprintf(path, sizeof(path), "%s/game", root);
    mkdir_or_die(path);
    snprintf(path, sizeof(path), "%s/game/entry.gv", root);
    write_or_die(path, "pub fun start() {}\n");

    /* This tree represents arbitrary non-Grove workspace content. The test
       intentionally gives it a Grove-looking leaf: list(root) must never walk
       into it or load it merely because it lives next to main.gv. */
    snprintf(path, sizeof(path), "%s/external_assets", root);
    mkdir_or_die(path);
    snprintf(path, sizeof(path), "%s/external_assets/deep", root);
    mkdir_or_die(path);
    snprintf(path, sizeof(path), "%s/external_assets/deep/hidden.gv", root);
    write_or_die(path, "pub fun invisible() {}\n");

    GroveLspWorkspace workspace;
    grove_lsp_workspace_init(&workspace);
    workspace.root_path = strdup(root);
    assert(workspace.root_path);

    GroveLspModuleChild *children = NULL;
    size_t len = grove_lsp_workspace_list_module_children(&workspace, NULL, "root", 64, &children);
    assert(contains(children, len, "main", false));
    assert(contains(children, len, "game", true));
    assert(contains(children, len, "external_assets", true));
    assert(!contains(children, len, "hidden", false));
    assert(workspace.documents_len == 0);
    grove_lsp_workspace_module_children_dispose(children, len);

    children = NULL;
    len = grove_lsp_workspace_list_module_children(&workspace, NULL, "root:game", 64, &children);
    assert(contains(children, len, "entry", false));
    assert(workspace.documents_len == 0);
    grove_lsp_workspace_module_children_dispose(children, len);

    grove_lsp_workspace_dispose(&workspace);
    snprintf(path, sizeof(path), "%s/external_assets/deep/hidden.gv", root); unlink(path);
    snprintf(path, sizeof(path), "%s/external_assets/deep", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/external_assets", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/game/entry.gv", root); unlink(path);
    snprintf(path, sizeof(path), "%s/game", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/main.gv", root); unlink(path);
    rmdir(root);
    return 0;
}

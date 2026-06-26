#include "module_internal.h"

bool grove_module_starts_with(const char *s, const char *prefix) {
    size_t n = strlen(prefix);
    return strncmp(s, prefix, n) == 0;
}

bool grove_module_push_candidate(GroveCompiler *c, GroveVec *candidates, const char *path, bool is_core, bool symbol_import) {
    (void)c;
    if (!path) return false;
    char *canon = grove_module_canonical_existing(path);
    if (!canon) return false;
    for (size_t i = 0; i < candidates->len; ++i) {
        GroveModuleCandidate *old = candidates->items[i];
        if (strcmp(old->path, canon) == 0) {
            old->is_core = old->is_core || is_core;
            old->symbol_import = old->symbol_import && symbol_import;
            free(canon);
            return true;
        }
    }
    GroveModuleCandidate *cand = grove_arena_alloc(&c->arena, sizeof(GroveModuleCandidate), _Alignof(GroveModuleCandidate));
    cand->path = canon;
    cand->is_core = is_core;
    cand->symbol_import = symbol_import;
    grove_vec_push(candidates, cand);
    return true;
}

void grove_module_free_candidates(GroveVec *candidates) {
    for (size_t i = 0; i < candidates->len; ++i) {
        GroveModuleCandidate *cand = candidates->items[i];
        free(cand->path);
    }
    grove_vec_free(candidates);
}

char *grove_module_dirname_dup(const char *path) {
    if (!path || !*path) return strdup(".");
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') n--;
    while (n > 0 && path[n - 1] != '/') n--;
    if (n == 0) return strdup(".");
    if (n == 1) return strdup("/");
    while (n > 1 && path[n - 1] == '/') n--;
    char *out = malloc(n + 1);
    if (!out) abort();
    memcpy(out, path, n);
    out[n] = 0;
    return out;
}

GroveStr grove_module_str_prefix(GroveStr s, size_t n) {
    if (n > s.len) n = s.len;
    return (GroveStr){ s.data, n };
}

bool grove_module_grove_str_starts_with_c(GroveStr s, const char *prefix) {
    size_t n = strlen(prefix);
    return s.len >= n && memcmp(s.data, prefix, n) == 0;
}

size_t grove_module_last_colon(GroveStr s) {
    for (size_t i = s.len; i > 0; --i) if (s.data[i - 1] == ':') return i - 1;
    return (size_t)-1;
}

void grove_module_push_use_candidates(GroveCompiler *c, GroveVec *candidates, GroveAst *u, GroveStr use_path, bool symbol_import) {
    if (grove_module_grove_str_starts_with_c(use_path, "super:")) {
        /* `super:` is deliberately local to the source that wrote the use. */
        GroveStr local = { use_path.data + 6, use_path.len - 6 };
        char *rel = grove_module_use_to_rel(local);
        char *dir = grove_module_dirname_dup(u->span.path);
        char *path = grove_path_join2(dir, rel);
        grove_module_push_candidate(c, candidates, path, false, symbol_import);
        free(path);
        free(dir);
        free(rel);
        return;
    }

    if (grove_module_grove_str_starts_with_c(use_path, "root:")) {
        /* `root:` is anchored at the entry source directory (or the editor
           workspace passed to analysis), never at the importing module. */
        GroveStr local = { use_path.data + 5, use_path.len - 5 };
        char *rel = grove_module_use_to_rel(local);
        if (c->cfg.module_root) {
            char *path = grove_path_join2(c->cfg.module_root, rel);
            grove_module_push_candidate(c, candidates, path, false, symbol_import);
            free(path);
        }
        free(rel);
        return;
    }

    char *rel = grove_module_use_to_rel(use_path);

    /* Installed namespaces never fall through to project import paths.
       CORE-MANIFEST.conf supplies both roots: `core:` resolves the implicit
       foundation and `std:` resolves only explicitly requested modules. */
    if (grove_module_starts_with(rel, "core/")) {
        if (c->cfg.core_path) {
            char *path = grove_path_join2(c->cfg.core_path, rel + 5);
            grove_module_push_candidate(c, candidates, path, true, symbol_import);
            free(path);
        }
        free(rel);
        return;
    }
    if (grove_module_starts_with(rel, "std/")) {
        if (c->cfg.std_path) {
            char *path = grove_path_join2(c->cfg.std_path, rel + 4);
            grove_module_push_candidate(c, candidates, path, true, symbol_import);
            free(path);
        }
        free(rel);
        return;
    }

    for (size_t i = 0; i < c->cfg.import_paths.len; ++i) {
        char *base = c->cfg.import_paths.items[i];
        char *path = grove_path_join2(base, rel);
        grove_module_push_candidate(c, candidates, path, false, symbol_import);
        free(path);
    }
    grove_module_push_candidate(c, candidates, rel, false, symbol_import);
    free(rel);
}

bool grove_module_resolve_one(GroveCompiler *c, GroveAst *u) {
    GroveVec candidates = {0};

    /* A use path is always a module path.  Selected symbols are represented
       structurally in AST_USE.children by `use module.Item`, not inferred by
       peeling a final colon segment.  This keeps nested modules unambiguous
       and keeps selected imports distinct from module traversal. */
    grove_module_push_use_candidates(c, &candidates, u, u->name, false);

    for (size_t i = 0; i < candidates.len; ++i) {
        GroveModuleCandidate *cand = candidates.items[i];
        if (grove_module_load_module_path(c, cand->path, cand->is_core, false)) {
            char *canon = grove_module_canonical_existing(cand->path);
            const char *stored = canon ? canon : cand->path;
            u->extra.data = grove_arena_strndup(&c->arena, stored, strlen(stored));
            u->extra.len = strlen(stored);
            free(canon);
            u->flag = u->children.len != 0;
            grove_module_free_candidates(&candidates);
            return true;
        }

        /* Candidates are admitted only after grove_module_canonical_existing() succeeds.
           A failure here therefore means the module was found, but parsing or
           one of its own imports failed. Keep that original diagnostic. */
        grove_module_free_candidates(&candidates);
        return false;
    }

    grove_diag(c, GROVE_DIAG_ERROR, "E301", u->span,
               "use super:<file> for a sibling, root:<file> from the entry root, or pass -I for an explicit import directory",
               "cannot resolve import '%.*s'", (int)u->name.len, u->name.data);
    grove_module_free_candidates(&candidates);
    return false;
}

bool grove_resolve_modules(GroveCompiler *c, GroveAst *root) {
    bool ok = true;
    for (size_t i = 0; i < root->children.len; ++i) {
        GroveAst *n = root->children.items[i];
        if (n->kind == AST_USE) ok &= grove_module_resolve_one(c, n);
    }
    return ok;
}

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "module_internal.h"
#include <grove/analysis/analysis.h>

static const GroveAnalysisOverlay *grove_module_overlay_for_path(const GroveCompiler *compiler,
                                                                  const char *canonical_path) {
    if (!compiler || !canonical_path) return NULL;
    for (size_t i = 0; i < compiler->analysis_overlays_len; ++i) {
        const GroveAnalysisOverlay *overlay = &compiler->analysis_overlays[i];
        if (!overlay->path || !overlay->text) continue;
        if (strcmp(overlay->path, canonical_path) == 0) return overlay;
        char *canonical_overlay = realpath(overlay->path, NULL);
        bool matches = canonical_overlay && strcmp(canonical_overlay, canonical_path) == 0;
        free(canonical_overlay);
        if (matches) return overlay;
    }
    return NULL;
}

static bool grove_module_read_source(GroveCompiler *compiler, const char *canonical_path,
                                     GroveSource *out) {
    const GroveAnalysisOverlay *overlay = grove_module_overlay_for_path(compiler, canonical_path);
    if (!overlay) return grove_source_read(canonical_path, out);

    *out = (GroveSource){0};
    out->path = strdup(canonical_path);
    out->text = malloc(overlay->text_len + 1);
    if (!out->path || !out->text) abort();
    memcpy(out->text, overlay->text, overlay->text_len);
    out->text[overlay->text_len] = '\0';
    out->len = overlay->text_len;
    return true;
}

char *grove_module_canonical_existing(const char *path) {
    return realpath(path, NULL);
}

char *grove_module_use_to_rel(GroveStr use) {
    char *out = malloc(use.len + 4);
    if (!out) abort();
    for (size_t i = 0; i < use.len; ++i) out[i] = use.data[i] == ':' ? '/' : use.data[i];
    memcpy(out + use.len, ".gv", 4);
    return out;
}

bool grove_module_load_module_path(GroveCompiler *c, const char *path, bool is_core, bool is_prelude) {
    char *canon = grove_module_canonical_existing(path);
    if (!canon) return false;

    GroveAst *seen = grove_module_find_module(c, canon);
    if (seen) {
        seen->flag = seen->flag || is_core;
        if (is_prelude) c->core_prelude = seen;
        free(canon);
        return true;
    }

    GroveSource *src = grove_arena_alloc(&c->arena, sizeof(GroveSource), _Alignof(GroveSource));
    if (!grove_module_read_source(c, canon, src)) { free(canon); return false; }
    free(src->path);
    src->path = strdup(canon);
    grove_vec_push(&c->sources, src);

    GroveVec toks = {0};
    grove_lex(c, src, &toks);
    GroveAst *mod = grove_parse_module(c, src, &toks);
    mod->flag = is_core;
    if (is_prelude) c->core_prelude = mod;
    grove_vec_push(&c->modules, mod);
    if (!grove_module_graph_contains(c, mod)) { free(canon); return false; }
    free(canon);
    return grove_resolve_modules(c, mod);
}

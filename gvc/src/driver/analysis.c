#define _POSIX_C_SOURCE 200809L
#include <grove/analysis/analysis.h>
#include <grove/driver/session.h>
#include <grove/lex/lexer.h>
#include <grove/lower/lower.h>
#include <grove/module/module.h>
#include <grove/parse/parser.h>
#include <grove/resolve/resolve.h>
#include <grove/sema/sema.h>
#include <grove/source/file.h>
#include <grove/support/vec.h>
#include <grove/support/path.h>
#include <grove/toolchain/toolchain.h>

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool analysis_path_is_inside(const char *path, const char *root) {
    if (!path || !root || !*path || !*root) return false;
    char *canon_path = realpath(path, NULL);
    char *canon_root = realpath(root, NULL);
    const char *candidate = canon_path ? canon_path : path;
    const char *base = canon_root ? canon_root : root;
    size_t n = strlen(base);
    bool inside = strncmp(candidate, base, n) == 0 &&
                  (candidate[n] == '\0' || candidate[n] == '/');
    free(canon_path);
    free(canon_root);
    return inside;
}

static GroveAnalysisSeverity analysis_severity(GroveDiagLevel level) {
    switch (level) {
        case GROVE_DIAG_WARNING: return GROVE_ANALYSIS_WARNING;
        case GROVE_DIAG_NOTE: return GROVE_ANALYSIS_INFORMATION;
        case GROVE_DIAG_ERROR:
        default: return GROVE_ANALYSIS_ERROR;
    }
}

void grove_analysis_result_dispose(GroveAnalysisResult *result) {
    if (!result) return;
    for (size_t i = 0; i < result->diagnostics_len; ++i) {
        free(result->diagnostics[i].path);
        free(result->diagnostics[i].message);
        free(result->diagnostics[i].hint);
    }
    free(result->diagnostics);
    *result = (GroveAnalysisResult){0};
}

static void analysis_copy_diags(const GroveCompiler *compiler, GroveAnalysisResult *out) {
    if (!compiler->diags.len) return;
    out->diagnostics = calloc(compiler->diags.len, sizeof(*out->diagnostics));
    if (!out->diagnostics) abort();
    out->diagnostics_len = compiler->diags.len;
    for (size_t i = 0; i < compiler->diags.len; ++i) {
        const GroveDiag *source = compiler->diags.items[i];
        GroveAnalysisDiagnostic *dest = &out->diagnostics[i];
        dest->severity = analysis_severity(source->level);
        dest->line = source->span.line;
        dest->column = source->span.col;
        dest->start = source->span.start;
        dest->end = source->span.end;
        memcpy(dest->code, source->code, sizeof(dest->code));
        dest->path = source->span.path ? strdup(source->span.path) : NULL;
        dest->message = strdup(source->message);
        dest->hint = strdup(source->hint);
    }
    out->had_error = compiler->had_error;
}

bool grove_analysis_check_source_with_root_and_overlays(const char *path, const char *text, size_t text_len,
                                                        const char *core_path, const char *module_root,
                                                        const GroveAnalysisOverlay *overlays, size_t overlays_len,
                                                        GroveAnalysisResult *out) {
    if (!out || !path || !text) return false;
    *out = (GroveAnalysisResult){0};

    GroveCompiler compiler;
    grove_session_init(&compiler);
    compiler.cfg.color = false;
    compiler.cfg.input_path = path;
    compiler.cfg.output = GROVE_OUT_CHECK;
    /* Keep `root:` independent from the importing document. Workspace callers
       pass the editor-selected root; direct analysis anchors it at `path`. */
    if (module_root && *module_root) {
        compiler.cfg.module_root = realpath(module_root, NULL);
        if (!compiler.cfg.module_root) compiler.cfg.module_root = strdup(module_root);
    } else {
        char *canonical = realpath(path, NULL);
        compiler.cfg.module_root = grove_path_parent(canonical ? canonical : path);
        free(canonical);
    }
    compiler.analysis_overlays = overlays;
    compiler.analysis_overlays_len = overlays_len;

    char *manifest = core_path ? grove_path_join2(core_path, "CORE-MANIFEST.conf") : NULL;
    GroveToolchainRequest request = { .manifest_path = manifest };
    char *toolchain_error = NULL;
    if (!grove_toolchain_resolve(&compiler.cfg.toolchain, &request, NULL, &toolchain_error)) {
        out->had_error = true;
        out->diagnostics = calloc(1, sizeof(*out->diagnostics));
        if (!out->diagnostics) abort();
        out->diagnostics_len = 1;
        out->diagnostics[0].severity = GROVE_ANALYSIS_ERROR;
        memcpy(out->diagnostics[0].code, "E302", 5);
        out->diagnostics[0].path = strdup(path);
        out->diagnostics[0].message = toolchain_error ? toolchain_error : strdup("cannot resolve Grove toolchain");
        out->diagnostics[0].hint = strdup("configure GROVE_HOME or select a core manifest");
        free(manifest);
        grove_session_dispose(&compiler);
        return false;
    }
    free(manifest);
    compiler.cfg.core_path = compiler.cfg.toolchain.core_path;
    compiler.cfg.prelude_path = compiler.cfg.toolchain.prelude_path;
    compiler.cfg.std_path = compiler.cfg.toolchain.std_path;
    compiler.cfg.target_root = compiler.cfg.toolchain.target_root;
    compiler.cfg.cache_path = compiler.cfg.toolchain.cache_path;
    compiler.cfg.target_triple = compiler.cfg.toolchain.target_triple;

    GroveSource *source = grove_arena_alloc(&compiler.arena, sizeof(*source), _Alignof(GroveSource));
    source->path = grove_arena_strndup(&compiler.arena, path, strlen(path));
    source->text = grove_arena_alloc(&compiler.arena, text_len + 1, _Alignof(char));
    memcpy(source->text, text, text_len);
    source->text[text_len] = '\0';
    source->len = text_len;
    grove_vec_push(&compiler.sources, source);

    GroveVec tokens = {0};
    grove_lex(&compiler, source, &tokens);
    compiler.tokens = tokens;
    GroveAst *root = grove_parse_module(&compiler, source, &tokens);
    /* A core module already imports precisely the pieces it needs. Seeding the
       public prelude into it makes declarations such as core:String collide
       with their own defining source when an editor opens the SDK file. */
    root->flag = analysis_path_is_inside(path, compiler.cfg.core_path);
    grove_vec_push(&compiler.modules, root);

    if (!compiler.had_error && grove_load_core(&compiler)) {
        grove_resolve_modules(&compiler, root);
    }
    if (!compiler.had_error) grove_lower_module(&compiler, root);
    if (!compiler.had_error) {
        for (size_t i = 0; i < compiler.modules.len; ++i) {
            grove_sema_module(&compiler, compiler.modules.items[i]);
        }
        if (!compiler.had_error) grove_resolve_all_call_targets(&compiler);
        /* Keep overlay/LSP analysis structurally aligned with the compiler.
           This is also required for semantic tokens and hover to observe the
           same constant expressions that code generation sees. */
        if (!compiler.had_error) grove_lower_fold_global_consts(&compiler, root);
        if (!compiler.had_error) grove_sema_emit_quality_warnings(&compiler);
    }

    analysis_copy_diags(&compiler, out);
    bool ok = !compiler.had_error;
    grove_session_dispose(&compiler);
    return ok;
}

bool grove_analysis_check_source_with_overlays(const char *path, const char *text, size_t text_len,
                                               const char *core_path,
                                               const GroveAnalysisOverlay *overlays, size_t overlays_len,
                                               GroveAnalysisResult *out) {
    return grove_analysis_check_source_with_root_and_overlays(path, text, text_len,
                                                               core_path, NULL,
                                                               overlays, overlays_len, out);
}

bool grove_analysis_check_source(const char *path, const char *text, size_t text_len,
                                 const char *core_path,
                                 GroveAnalysisResult *out) {
    return grove_analysis_check_source_with_root_and_overlays(path, text, text_len,
                                                               core_path, NULL,
                                                               NULL, 0, out);
}

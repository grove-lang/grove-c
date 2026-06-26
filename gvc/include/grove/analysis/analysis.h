#ifndef GROVE_ANALYSIS_ANALYSIS_H
#define GROVE_ANALYSIS_ANALYSIS_H

#include <stdbool.h>
#include <stddef.h>

/* A small, allocation-owning facade over Grove's real frontend pipeline.
 * It is intentionally backend-free: editor tooling never initializes LLVM. */
typedef enum GroveAnalysisSeverity {
    GROVE_ANALYSIS_ERROR = 1,
    GROVE_ANALYSIS_WARNING = 2,
    GROVE_ANALYSIS_INFORMATION = 3,
    GROVE_ANALYSIS_HINT = 4,
} GroveAnalysisSeverity;

typedef struct GroveAnalysisDiagnostic {
    GroveAnalysisSeverity severity;
    unsigned line;
    unsigned column;
    size_t start;
    size_t end;
    char code[8];
    /* Canonical source path of the originating diagnostic. A single analysis
       may load imports, so editor clients must never apply a dependency span
       to the currently edited buffer. */
    char *path;
    char *message;
    char *hint;
} GroveAnalysisDiagnostic;

typedef struct GroveAnalysisResult {
    GroveAnalysisDiagnostic *diagnostics;
    size_t diagnostics_len;
    bool had_error;
} GroveAnalysisResult;

/* An editor commonly has more than one unsaved Grove source open.  Analysis
 * accepts these immutable snapshots so import resolution sees exactly the
 * workspace the user is editing, rather than silently falling back to stale
 * on-disk siblings.  Paths should be real workspace paths whenever possible. */
typedef struct GroveAnalysisOverlay {
    const char *path;
    const char *text;
    size_t text_len;
} GroveAnalysisOverlay;

/* Analyze an in-memory document at its real workspace path. `path` is used to
 * resolve `super:` imports and diagnostics; the filesystem is never mutated.
 * `core_path`, when provided, must be a core directory containing
 * CORE-MANIFEST.conf; the manifest selects prelude and explicit std roots. */
bool grove_analysis_check_source(const char *path, const char *text, size_t text_len,
                                 const char *core_path,
                                 GroveAnalysisResult *out);
/* Same frontend pipeline as grove_analysis_check_source, with optional
 * in-memory source snapshots used while resolving imported modules. */
bool grove_analysis_check_source_with_overlays(const char *path, const char *text, size_t text_len,
                                               const char *core_path,
                                               const GroveAnalysisOverlay *overlays, size_t overlays_len,
                                               GroveAnalysisResult *out);

/* Analyze with an explicit `root:` import base. The direct compiler derives
 * this base from the main input source; the language server passes the indexed
 * workspace root. Passing NULL preserves direct-file behavior by using the
 * analyzed source directory. */
bool grove_analysis_check_source_with_root_and_overlays(const char *path, const char *text, size_t text_len,
                                                        const char *core_path, const char *module_root,
                                                        const GroveAnalysisOverlay *overlays, size_t overlays_len,
                                                        GroveAnalysisResult *out);
void grove_analysis_result_dispose(GroveAnalysisResult *result);

#endif

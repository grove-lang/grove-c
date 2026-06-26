#ifndef GROVE_DRIVER_SESSION_H
#define GROVE_DRIVER_SESSION_H

#include <grove/ast/ast.h>
#include <grove/diag/diag.h>
#include <grove/source/manager.h>
#include <grove/support/arena.h>
#include <grove/support/vec.h>
#include <grove/toolchain/toolchain.h>

typedef struct GroveAnalysisOverlay GroveAnalysisOverlay;

typedef enum GroveOutputKind {
    GROVE_OUT_EXE,
    GROVE_OUT_OBJECT,
    GROVE_OUT_LLVM_IR,
    GROVE_OUT_CHECK,
    GROVE_OUT_TOKENS,
    GROVE_OUT_AST,
    /* Parsed modules after declarative macro expansion and macro-declaration stripping. */
    GROVE_OUT_MACROS,
    GROVE_OUT_IMPORTS,
    GROVE_OUT_IR_DUMP,
    GROVE_OUT_RUN,
} GroveOutputKind;

typedef struct GroveConfig {
    GroveOutputKind output;
    const char *input_path;
    const char *output_path;
    /* Optional resolved-input graph written after successful module loading. */
    const char *depfile_path;
    /* Owned import root for `use root:<...>`. The direct compiler derives it
       from the selected main source; editor analysis supplies the workspace root. */
    char *module_root;
    const char *target_triple;
    /* Selected by the toolchain manifest; aliases point into `toolchain`. */
    const char *core_path;
    const char *prelude_path;
    const char *std_path;
    const char *target_root;
    const char *cache_path;
    const char *toolchain_path;
    const char *core_manifest_path;
    bool color;
    bool warnings_as_errors;
    bool verbose;
    bool shared;
    bool release;
    int opt_level;
    bool target_explicit;
    bool warnings_as_errors_explicit;
    /* gvc exposes stable machine-readable dump records; Grove consumes and
       presents them as readable, colored views. */
    bool raw_dump_protocol;
    const char *command_arg;
    GroveToolchain toolchain;
    GroveVec import_paths;
    GroveVec linker_args;
} GroveConfig;

typedef struct GroveCompiler {
    GroveArena arena;
    GroveConfig cfg;
    GroveVec diags;
    GroveVec sources;
    GroveVec modules;
    GroveVec tokens;
    /* Top-level declarative macros are stripped before runtime semantic
       analysis, but selected imports still need their public export metadata.
       Entries borrow AST nodes from the arena and are never separately freed. */
    GroveVec macro_exports;
    GroveAst *core_prelude;
    bool had_error;
    bool suppress_diags;
    bool resolve_all_function_bodies;
    bool trait_impl_targets_prepared;
    bool traits_validated;
    /* The quality pass may run from normal compilation or editor analysis;
       retain one result set per compiler session instead of duplicating notes. */
    bool warnings_emitted;
    uint64_t next_local_decl_id;
    /* Frontend-only virtual file system supplied by editor analysis.  The
       compiler never owns this memory; the caller keeps snapshots alive for
       the synchronous analysis invocation. */
    const GroveAnalysisOverlay *analysis_overlays;
    size_t analysis_overlays_len;
} GroveCompiler;

void grove_session_init(GroveCompiler *compiler);
void grove_session_dispose(GroveCompiler *compiler);

#endif

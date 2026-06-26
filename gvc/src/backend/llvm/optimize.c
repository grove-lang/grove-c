#include "llvm_internal.h"

/*
 * Optimization is selected only by the effective numeric level.  `--release`
 * is an alias for the default release level; it is never a second pipeline.
 *
 * We intentionally use LLVM's canonical default pipelines.  Adding an
 * AlwaysInliner before `default<O3>`, overriding its inliner threshold, then
 * running another DCE pass changes the fixed-point schedule that LLVM itself
 * tunes as one unit.  On large, highly-generic modules that can cause compile
 * time blow-ups.  The default O1/O2/O3 pipelines already honor alwaysinline
 * attributes and include their appropriate inlining/DCE/vectorization passes.
 */
bool grove_llvm_optimize_module(Gen *g) {
    if (!g || !g->mod || !g->tm) return false;

    int level = g->c->cfg.opt_level;
    if (level < 0) level = g->c->cfg.release ? 3 : 0;
    if (level < 0) level = 0;
    if (level > 3) level = 3;

    const char *pipeline = level == 0
        ? "always-inline,simplifycfg,globaldce"
        : level == 1
            ? "default<O1>"
            : level == 2
                ? "default<O2>"
                : "default<O3>";

    LLVMPassBuilderOptionsRef options = LLVMCreatePassBuilderOptions();
    if (!options) {
        grove_diag(g->c, GROVE_DIAG_ERROR, "E541", (GroveSpan){0},
                   "LLVM could not create an optimization pipeline", "cannot allocate LLVM pass builder options");
        return false;
    }

    /* Verification remains mandatory at the pipeline boundary. Verifying after
       every individual pass is a debugging mode that distorts O3 compile time
       and is not part of an optimizer's semantics. */
    LLVMPassBuilderOptionsSetVerifyEach(options, 0);
    LLVMPassBuilderOptionsSetLoopVectorization(options, level >= 2);
    LLVMPassBuilderOptionsSetSLPVectorization(options, level >= 2);
    LLVMPassBuilderOptionsSetLoopUnrolling(options, level >= 2);

    LLVMErrorRef error = LLVMRunPasses(g->mod, pipeline, g->tm, options);
    LLVMDisposePassBuilderOptions(options);
    if (error) {
        char *message = LLVMGetErrorMessage(error);
        grove_diag(g->c, GROVE_DIAG_ERROR, "E541", (GroveSpan){0},
                   "LLVM optimization failed", "%s", message ? message : "LLVMRunPasses failed");
        if (message) LLVMDisposeErrorMessage(message);
        return false;
    }
    return true;
}

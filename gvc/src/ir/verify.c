#include "ir_internal.h"

bool grove_ir_verify(GroveCompiler *compiler, const GroveIrModule *module) {
    if (!module || !module->source_module) {
        grove_diag(compiler, GROVE_DIAG_ERROR, "E520", (GroveSpan){0}, "lower the semantic root before backend emission", "cannot emit an empty Grove IR module");
        return false;
    }
    for (size_t i = 0; i < module->functions.len; ++i) {
        GroveIrFunction *function = module->functions.items[i];
        if (!function || !function->source_decl || !function->symbol.data) {
            grove_diag(compiler, GROVE_DIAG_ERROR, "E520", (GroveSpan){0}, "this indicates an internal lowering error", "invalid Grove IR function record");
            return false;
        }
    }
    return true;
}

#include "ir_internal.h"

void grove_ir_module_init(GroveIrModule *module, GroveAst *source_module) {
    *module = (GroveIrModule){ .source_module = source_module };
}

void grove_ir_module_free(GroveIrModule *module) {
    grove_vec_free(&module->functions);
    grove_vec_free(&module->globals);
    *module = (GroveIrModule){0};
}

#ifndef GROVE_IR_IR_H
#define GROVE_IR_IR_H

#include <grove/ast/ast.h>
#include <grove/support/vec.h>

typedef struct GroveCompiler GroveCompiler;

typedef struct GroveIrFunction {
    GroveStr symbol;
    GroveAst *source_decl;
    GroveAst *body;
    GroveType *return_type;
    bool is_entry;
    bool is_export;
} GroveIrFunction;

typedef struct GroveIrModule {
    GroveAst *source_module;
    GroveVec functions;
    GroveVec globals;
} GroveIrModule;

void grove_ir_module_init(GroveIrModule *module, GroveAst *source_module);
void grove_ir_module_free(GroveIrModule *module);

#endif

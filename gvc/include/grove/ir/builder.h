#ifndef GROVE_IR_BUILDER_H
#define GROVE_IR_BUILDER_H

#include <grove/ir/ir.h>

typedef struct GroveCompiler GroveCompiler;

bool grove_ir_build(GroveCompiler *compiler, GroveAst *root, GroveIrModule *out_module);

#endif

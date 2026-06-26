#ifndef GROVE_IR_DUMP_H
#define GROVE_IR_DUMP_H

#include <grove/ir/ir.h>

typedef struct GroveCompiler GroveCompiler;

void grove_ir_dump(GroveCompiler *compiler, const GroveIrModule *module, const char *path);
bool grove_ir_verify(GroveCompiler *compiler, const GroveIrModule *module);

#endif

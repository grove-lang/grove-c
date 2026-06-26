#ifndef GROVE_MODULE_MODULE_H
#define GROVE_MODULE_MODULE_H

#include <grove/ast/ast.h>

typedef struct GroveCompiler GroveCompiler;

bool grove_load_core(GroveCompiler *compiler);
bool grove_resolve_modules(GroveCompiler *compiler, GroveAst *root);

#endif

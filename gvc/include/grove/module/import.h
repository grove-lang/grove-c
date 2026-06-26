#ifndef GROVE_MODULE_IMPORT_H
#define GROVE_MODULE_IMPORT_H

#include <grove/ast/ast.h>

typedef struct GroveCompiler GroveCompiler;

bool grove_module_resolve_imports(GroveCompiler *compiler, GroveAst *root);

#endif

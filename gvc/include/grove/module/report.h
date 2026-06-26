#ifndef GROVE_MODULE_REPORT_H
#define GROVE_MODULE_REPORT_H

#include <grove/ast/ast.h>

typedef struct GroveCompiler GroveCompiler;

void grove_dump_imports(GroveCompiler *compiler, GroveAst *root);
void grove_dump_imports_raw(GroveCompiler *compiler, GroveAst *root);

#endif

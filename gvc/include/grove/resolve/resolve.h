#ifndef GROVE_RESOLVE_RESOLVE_H
#define GROVE_RESOLVE_RESOLVE_H

#include <grove/ast/ast.h>

typedef struct GroveCompiler GroveCompiler;

bool grove_resolve_module(GroveCompiler *compiler, GroveAst *root);

#endif

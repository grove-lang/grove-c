#ifndef GROVE_RESOLVE_INTERNAL_H
#define GROVE_RESOLVE_INTERNAL_H

#include <grove/resolve/resolve.h>
#include <grove/resolve/scope.h>
#include <grove/resolve/symbol.h>
#include <grove/sema/type.h>

typedef struct GroveCompiler GroveCompiler;
typedef struct GroveAst GroveAst;

/* Resolution internals are scoped to this subsystem. Semantic checking sees
   resolved AST bindings through public AST/type data rather than this header. */
bool grove_resolve_module_bindings(GroveCompiler *compiler, GroveAst *module);

#endif

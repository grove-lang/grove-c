#ifndef GROVE_SEMA_SEMA_H
#define GROVE_SEMA_SEMA_H

#include <grove/ast/ast.h>

typedef struct GroveCompiler GroveCompiler;

bool grove_sema_module(GroveCompiler *compiler, GroveAst *root);
bool grove_resolve_all_call_targets(GroveCompiler *compiler);
/* Post-resolution diagnostics shared by the CLI compiler and LSP analysis. */
void grove_sema_emit_quality_warnings(GroveCompiler *compiler);

#endif

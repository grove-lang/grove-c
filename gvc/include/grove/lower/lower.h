#ifndef GROVE_LOWER_LOWER_H
#define GROVE_LOWER_LOWER_H

#include <grove/ast/ast.h>

typedef struct GroveCompiler GroveCompiler;

/* Lowers resolved source constructs into the compiler IR preparation stage. */
bool grove_lower_module(GroveCompiler *compiler, GroveAst *root);

/* Propagates global `const` values after name and call resolution.  The pass
   works from resolved declaration identities, so imported constants and local
   shadowing remain lexical rather than name-based. */
void grove_lower_fold_global_consts(GroveCompiler *compiler, GroveAst *root);

#endif

#ifndef GROVE_AST_DUMP_H
#define GROVE_AST_DUMP_H

#include <grove/ast/ast.h>

void grove_dump_ast(GroveAst *ast, int indent, bool color);
/* Displays the normalized tree immediately after declarative macro expansion. */
void grove_dump_macro_expansion(GroveAst *ast, bool color);
/* Stable pre-order protocol used by `gvc ast` and `gvc macros`:
   node<TAB>depth<TAB>kind<TAB>detail. */
void grove_dump_ast_raw(GroveAst *ast);

#endif

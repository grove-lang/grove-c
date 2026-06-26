#ifndef GROVE_LOWER_INTERNAL_H
#define GROVE_LOWER_INTERNAL_H

#include <grove/ast/ast.h>
#include <grove/diag/diag.h>
#include <grove/driver/session.h>
#include <grove/lower/lower.h>
#include <grove/support/arena.h>
#include <grove/support/str.h>
#include <grove/support/vec.h>

#include <stdlib.h>
#include <string.h>

/* A macro scope is compile-time-only state while lowering one block. It is
   intentionally separate from semantic Scope: macro declarations disappear
   before name/type resolution and can shadow only other macro declarations. */
typedef struct GroveMacroScope {
    GroveAst *block;
    struct GroveMacroScope *parent;
    GroveVec macros; /* GroveAst* declarations visible so far in this block */
} GroveMacroScope;

bool grove_lower_module(GroveCompiler *compiler, GroveAst *root);
bool grove_lower_desugar(GroveCompiler *compiler, GroveAst *root);
void grove_lower_fold_global_consts(GroveCompiler *compiler, GroveAst *root);

bool grove_lower_is_macro_decl(const GroveAst *node);
void grove_lower_validate_macro_declarations(GroveCompiler *compiler, GroveAst *module);
void grove_lower_expand_declarations(GroveCompiler *compiler, GroveAst *module);
void grove_lower_strip_macro_declarations(GroveAst *module);
void grove_lower_validate_no_macro_placeholders(GroveCompiler *compiler, GroveAst *module);

bool grove_lower_expand_statement_macro_scoped(GroveCompiler *compiler, GroveAst *module,
                                                GroveMacroScope *scope, GroveAst *statement,
                                                GroveVec *out_statements);
GroveAst *grove_lower_expand_format_args_intrinsic(GroveCompiler *compiler, GroveAst *call, GroveVec *prelude);
GroveAst *grove_lower_expand_macro_call_to_block_scoped(GroveCompiler *compiler, GroveAst *module,
                                                         GroveMacroScope *scope, GroveAst *expression);
/* `format_args` may need statement-local temporaries to preserve source-order,
   exactly-once argument evaluation. The caller owns `prelude` and inserts it
   immediately before the statement that consumes the expanded expression. */
GroveAst *grove_lower_expand_expression_with_prelude_scoped(GroveCompiler *compiler, GroveAst *module,
                                                             GroveMacroScope *scope, GroveAst *expression,
                                                             GroveVec *prelude);
GroveAst *grove_lower_expand_expression_scoped(GroveCompiler *compiler, GroveAst *module,
                                                GroveMacroScope *scope, GroveAst *expression);
void grove_lower_expand_block_scoped(GroveCompiler *compiler, GroveAst *module,
                                     GroveAst *block, GroveMacroScope *parent_scope);
void grove_lower_expand_nested_with_prelude_scoped(GroveCompiler *compiler, GroveAst *module,
                                                    GroveMacroScope *scope, GroveAst *node,
                                                    GroveVec *prelude);
void grove_lower_expand_nested_scoped(GroveCompiler *compiler, GroveAst *module,
                                      GroveMacroScope *scope, GroveAst *node);

bool grove_lower_contains_macro_placeholder(const GroveAst *node);
void grove_lower_diagnose_macro_placeholders(GroveCompiler *compiler, GroveAst *node);

#endif

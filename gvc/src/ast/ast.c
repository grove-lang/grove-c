#include <grove/ast/ast.h>
#include <grove/driver/session.h>
#include <grove/support/arena.h>

GroveAst *grove_ast(GroveCompiler *compiler, GroveAstKind kind, GroveSpan span) {
    GroveAst *node = grove_arena_alloc(&compiler->arena, sizeof(*node), _Alignof(GroveAst));
    *node = (GroveAst){ .kind = kind, .span = span };
    return node;
}

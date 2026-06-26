#ifndef GROVE_RESOLVE_SYMBOL_H
#define GROVE_RESOLVE_SYMBOL_H

#include <grove/ast/ast.h>

typedef struct GroveSymbol {
    uint64_t id;
    GroveStr name;
    GroveAst *declaration;
    bool immutable;
} GroveSymbol;

GroveSymbol grove_symbol_from_decl(const GroveAst *declaration);

#endif

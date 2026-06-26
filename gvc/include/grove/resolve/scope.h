#ifndef GROVE_RESOLVE_SCOPE_H
#define GROVE_RESOLVE_SCOPE_H

#include <grove/resolve/symbol.h>
#include <grove/support/vec.h>

typedef struct GroveScope {
    struct GroveScope *parent;
    GroveVec symbols;
} GroveScope;

#endif

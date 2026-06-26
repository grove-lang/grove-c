#include <grove/resolve/symbol.h>
#include "../sema/sema_internal.h"

/* Symbol identity is the declaration pointer plus its stable local id.  This
   small owner keeps lookup metadata out of CLI and backend code. */
GroveSymbol grove_symbol_from_decl(const GroveAst *declaration) {
    GroveSymbol symbol = {0};
    if (!declaration) return symbol;
    symbol.declaration = (GroveAst *)declaration;
    symbol.id = declaration->local_id;
    symbol.name = declaration->name;
    return symbol;
}

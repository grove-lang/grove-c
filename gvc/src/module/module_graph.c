#include "module_internal.h"

/* The module vector is the canonical graph node store. Keeping this query in
   the graph owner prevents import lookup from reimplementing graph traversal. */
bool grove_module_graph_contains(const GroveCompiler *compiler, const GroveAst *module) {
    if (!compiler || !module) return false;
    for (size_t index = 0; index < compiler->modules.len; ++index) {
        if (compiler->modules.items[index] == module) return true;
    }
    return false;
}

#include "module_internal.h"

GroveAst *grove_module_find_module(GroveCompiler *c, const char *canon) {
    for (size_t i = 0; i < c->modules.len; ++i) {
        GroveAst *m = c->modules.items[i];
        if (m->name.data && strcmp(m->name.data, canon) == 0) return m;
    }
    return NULL;
}

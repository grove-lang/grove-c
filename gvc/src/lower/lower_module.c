#include "lower_internal.h"

/* The driver enters lowering once, at the loaded root module. Individual
   transformations remain in their concrete owners rather than accumulating in
   the driver or in a generic expansion file. */
bool grove_lower_module(GroveCompiler *compiler, GroveAst *root) {
    return grove_lower_desugar(compiler, root);
}

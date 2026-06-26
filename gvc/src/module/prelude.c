#include "module_internal.h"

bool grove_load_core(GroveCompiler *c) {
    if (!c->cfg.prelude_path) return true;
    if (access(c->cfg.prelude_path, R_OK) == 0) {
        return grove_module_load_module_path(c, c->cfg.prelude_path, true, true);
    }
    GroveSpan span = { .path = c->cfg.input_path ? c->cfg.input_path : "<command line>" };
    grove_diag(c, GROVE_DIAG_ERROR, "E302", span,
               "select a valid toolchain with --toolchain or --core-manifest",
               "cannot load Grove prelude declared by CORE-MANIFEST.conf: '%s'",
               c->cfg.prelude_path);
    return false;
}

#include "llvm_internal.h"

/* Final linkage is target-pack controlled.  `ld` receives every ABI input
 * directly: target emulation, CRT, entry, dynamic loader and libraries all
 * come from TARGET.conf, never from an implicit host tool. */
bool grove_llvm_link_output(Gen *generator, const char *object_path, const char *output_path) {
    int result = grove_process_link(&generator->target, object_path, output_path,
                                    generator->c->cfg.shared,
                                    (char *const *)generator->c->cfg.linker_args.items,
                                    generator->c->cfg.linker_args.len);
    if (result == 0) return true;
    grove_diag(generator->c, GROVE_DIAG_ERROR, "E513", (GroveSpan){0},
               "inspect the selected target pack and direct linker inputs",
               "target linker '%s' failed",
               generator->target.linker ? generator->target.linker : "<missing>");
    return false;
}

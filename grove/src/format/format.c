/* Bridge from the project CLI to the shared formatter library. */
#include <grove/driver/session.h>
#include <grove/fmt/fmt.h>
#include <grove/frontend/frontend.h>

int grove_frontend_format_path(const char *path, bool verbose) {
    GroveCompiler compiler;
    grove_session_init(&compiler);
    compiler.cfg.color = true;
    compiler.cfg.verbose = verbose;
    int result = grove_format_path(&compiler, path);
    grove_session_dispose(&compiler);
    return result;
}

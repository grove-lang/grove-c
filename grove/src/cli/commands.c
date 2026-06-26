/* Direct-file command forwarding. */
#include "cli_internal.h"

int compile_file_mode(const char *mode, int argc, char **argv, bool run_after) {
    if (!argc || !ends_with(argv[0], ".gv")) { die_usage("an explicit .gv source file is required"); return 2; }
    const char *out = option_value(argc, argv, "-o", "--output");
    char *default_out = NULL;
    if (run_after && !out) { default_out = source_output_default(argv[0]); out = default_out; }
    int rc = invoke_gvc(mode, argc - 1, argv + 1, argv[0], out);
    if (rc == 0 && run_after) { char *const run[] = { (char *)out, NULL }; rc = run_argv(run, false); }
    free(default_out);
    return rc;
}

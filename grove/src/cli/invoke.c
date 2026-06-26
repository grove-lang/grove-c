/* Internal Grove CLI module. See grove/src/cli/README.md. */
#include "cli_internal.h"

bool has_option(int argc, char **argv, const char *short_name, const char *long_name) {
    for (int i = 0; i < argc; ++i) {
        if ((short_name && strcmp(argv[i], short_name) == 0) ||
            (long_name && strcmp(argv[i], long_name) == 0)) return true;
    }
    return false;
}

const char *option_value(int argc, char **argv, const char *short_name, const char *long_name) {
    for (int i = 0; i + 1 < argc; ++i) {
        if ((short_name && strcmp(argv[i], short_name) == 0) ||
            (long_name && strcmp(argv[i], long_name) == 0)) return argv[i + 1];
    }
    return NULL;
}

bool profile_release(int argc, char **argv) {
    if (has_option(argc, argv, NULL, "--release")) return true;
    const char *profile = option_value(argc, argv, NULL, "--profile");
    return profile && strcmp(profile, "release") == 0;
}

char *source_output_default(const char *file) {
    size_t n = strlen(file);
    char *out = strdup(file);
    if (!out) abort();
    if (n >= 3 && strcmp(out + n - 3, ".gv") == 0) out[n - 3] = 0;
    if (!strchr(out, '/')) {
        char *prefixed = malloc(strlen(out) + 3);
        if (!prefixed) abort();
        sprintf(prefixed, "./%s", out);
        free(out);
        out = prefixed;
    }
    return out;
}

int invoke_gvc(const char *mode, int argc, char **argv, const char *input, const char *forced_output) {
    char *gvc = find_gvc();
    if (!gvc) {
        fputs("grove: gvc was not found; install the matching runtime or set GROVE_GVC\n", stderr);
        return 2;
    }

    /* gvc resolves CORE-MANIFEST.conf itself. Do not pass a reconstructed
       library path or target directory from the frontend. */
    size_t cap = (size_t)argc + 8;
    char **call = calloc(cap, sizeof(*call));
    if (!call) abort();
    size_t at = 0;
    call[at++] = gvc;
    call[at++] = (char *)mode;
    if (input) call[at++] = (char *)input;
    for (int i = 0; i < argc; ++i) call[at++] = argv[i];
    if (forced_output && !has_option(argc, argv, "-o", "--output")) {
        call[at++] = "-o";
        call[at++] = (char *)forced_output;
    }
    call[at] = NULL;

    int result = run_argv(call, false);
    free(call);
    free(gvc);
    return result;
}

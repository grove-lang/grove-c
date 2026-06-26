#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include "driver_internal.h"

/* Execute the executable we just linked without invoking a shell.  A bare
   -o name is made explicit as ./name because POSIX exec does not search the
   current directory, and Grove never hides this program in a cache directory. */
int grove_driver_run_artifact(const char *path) {
    if (!path || !*path) return 1;
    char *owned = NULL;
    const char *program = path;
    if (!strchr(path, '/')) {
        size_t n = strlen(path);
        owned = malloc(n + 3);
        if (!owned) abort();
        owned[0] = '.';
        owned[1] = '/';
        memcpy(owned + 2, path, n + 1);
        program = owned;
    }
    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "grove: cannot start %s: %s\n", program, strerror(errno));
        free(owned);
        return 1;
    }
    if (pid == 0) {
        char *const child_argv[] = { (char *)program, NULL };
        execv(program, child_argv);
        fprintf(stderr, "grove: cannot run %s: %s\n", program, strerror(errno));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno == EINTR) continue;
        fprintf(stderr, "grove: cannot wait for %s: %s\n", program, strerror(errno));
        free(owned);
        return 1;
    }
    free(owned);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
}

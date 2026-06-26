#define _POSIX_C_SOURCE 200809L
#include <grove/support/process.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int grove_process_wait(pid_t child, const char *program) {
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno == EINTR) continue;
        fprintf(stderr, "grove: cannot wait for %s: %s\n", program, strerror(errno));
        return 1;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
}

int grove_process_exec(char *const argv[]) {
    if (!argv || !argv[0] || !*argv[0]) return 1;
    pid_t child = fork();
    if (child < 0) return 1;
    if (child == 0) {
        execvp(argv[0], argv);
        fprintf(stderr, "grove: cannot run %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    return grove_process_wait(child, argv[0]);
}

int grove_process_run(const char *program) {
    pid_t child = fork();
    if (child < 0) return 1;
    if (child == 0) {
        char *const argv[] = { (char *)program, NULL };
        execv(program, argv);
        fprintf(stderr, "grove: cannot run %s: %s\n", program, strerror(errno));
        _exit(127);
    }
    return grove_process_wait(child, program);
}

/*
 * Target-pack controlled process boundaries. The raw compiler emits assembly
 * through LLVM, invokes the declared assembler, then calls the declared linker
 * with an explicit CRT and entry point. No external compiler-driver stage participates in
 * either operation.
 */
static int grove_process_execute_owned(char **argv) {
    int result = grove_process_exec(argv);
    free(argv);
    return result;
}

int grove_process_assemble(const GroveTargetSpec *target,
                           const char *assembly_path,
                           const char *object_path) {
    if (!target || !target->assembler || !*target->assembler ||
        !assembly_path || !*assembly_path || !object_path || !*object_path) return 1;
    size_t argc = 1 + target->assembler_args.len + 3;
    char **argv = calloc(argc + 1, sizeof(*argv));
    if (!argv) abort();
    size_t index = 0;
    argv[index++] = target->assembler;
    for (size_t i = 0; i < target->assembler_args.len; ++i) argv[index++] = target->assembler_args.items[i];
    argv[index++] = "-o";
    argv[index++] = (char *)object_path;
    argv[index++] = (char *)assembly_path;
    argv[index] = NULL;
    return grove_process_execute_owned(argv);
}

static char *grove_process_library_flag(const char *library) {
    size_t length = strlen(library);
    char *flag = malloc(length + 3);
    if (!flag) abort();
    flag[0] = '-';
    flag[1] = 'l';
    memcpy(flag + 2, library, length + 1);
    return flag;
}

int grove_process_link(const GroveTargetSpec *target,
                       const char *object_path,
                       const char *output_path,
                       bool shared,
                       char *const *arguments,
                       size_t argument_count) {
    if (!target || !target->linker || !*target->linker ||
        !object_path || !*object_path || !output_path || !*output_path) return 1;
    if (!shared && (!target->crt_start || !*target->crt_start || !target->entry || !*target->entry)) return 1;

    size_t argc = 1 + target->linker_args.len + 3 + argument_count + target->runtime_inputs.len + target->libraries.len;
    if (shared) argc += 1;
    else {
        argc += 3; /* --entry NAME CRT */
        if (target->dynamic_linker && *target->dynamic_linker) argc += 2;
    }
    char **argv = calloc(argc + 1, sizeof(*argv));
    char **library_flags = target->libraries.len ? calloc(target->libraries.len, sizeof(*library_flags)) : NULL;
    if (!argv || (target->libraries.len && !library_flags)) abort();

    size_t index = 0;
    argv[index++] = target->linker;
    for (size_t i = 0; i < target->linker_args.len; ++i) argv[index++] = target->linker_args.items[i];
    if (shared) {
        argv[index++] = "--shared";
    } else {
        if (target->dynamic_linker && *target->dynamic_linker) {
            argv[index++] = "--dynamic-linker";
            argv[index++] = target->dynamic_linker;
        }
        argv[index++] = "--entry";
        argv[index++] = target->entry;
    }
    argv[index++] = "-o";
    argv[index++] = (char *)output_path;
    if (!shared) argv[index++] = target->crt_start;
    argv[index++] = (char *)object_path;
    for (size_t i = 0; i < argument_count; ++i) argv[index++] = arguments[i];
    for (size_t i = 0; i < target->runtime_inputs.len; ++i) argv[index++] = target->runtime_inputs.items[i];
    for (size_t i = 0; i < target->libraries.len; ++i) {
        library_flags[i] = grove_process_library_flag(target->libraries.items[i]);
        argv[index++] = library_flags[i];
    }
    argv[index] = NULL;

    int result = grove_process_execute_owned(argv);
    for (size_t i = 0; i < target->libraries.len; ++i) free(library_flags[i]);
    free(library_flags);
    return result;
}

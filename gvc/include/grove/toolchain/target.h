#ifndef GROVE_TOOLCHAIN_TARGET_H
#define GROVE_TOOLCHAIN_TARGET_H

#include <grove/support/vec.h>

#include <stdbool.h>

typedef struct GroveTargetSpec {
    bool format_seen;
    char *root;
    char *manifest_path;
    char *triple;
    char *assembler;
    char *linker;
    char *crt_start;
    char *entry;
    char *dynamic_linker;
    GroveVec assembler_args;
    GroveVec linker_args;
    /* Relative values are resolved against the target root and linked after
       user objects, before logical system libraries. */
    GroveVec runtime_inputs;
    GroveVec libraries;
} GroveTargetSpec;

void grove_target_spec_init(GroveTargetSpec *spec);
void grove_target_spec_dispose(GroveTargetSpec *spec);

/* Reads <target-root>/TARGET.conf. All ABI choices are declarative in that
   file. Relative CRT paths are resolved against target-root; tool program
   names remain program names so a pack can choose an absolute path or PATH. */
bool grove_target_spec_load(GroveTargetSpec *spec,
                            const char *target_root,
                            const char *expected_triple,
                            char **error_message);

#endif

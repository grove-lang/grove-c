#ifndef GROVE_TOOLCHAIN_TOOLCHAIN_H
#define GROVE_TOOLCHAIN_TOOLCHAIN_H

#include <stdbool.h>
#include <stdio.h>

/*
 * A resolved toolchain is owned by the compiler session. The resolver only
 * accepts paths declared by CORE-MANIFEST.conf; callers do not reconstruct
 * prelude/std paths themselves.
 */
typedef struct GroveToolchain {
    char *runtime_root;
    char *toolchain_root;
    char *manifest_path;
    char *core_path;
    char *prelude_path;
    char *std_path;
    char *targets_path;
    char *target_root;
    char *cache_path;
    char *name;
    char *target_triple;
    char *version;
} GroveToolchain;

typedef struct GroveToolchainRequest {
    const char *toolchain_path;
    const char *manifest_path;
    const char *runtime_root;
    const char *target_triple;
} GroveToolchainRequest;

void grove_toolchain_init(GroveToolchain *toolchain);
void grove_toolchain_dispose(GroveToolchain *toolchain);

/* Read one manifest or the runtime registry without selecting a compiler
   session. These are inspection APIs used by toolchain management commands. */
bool grove_toolchain_read_manifest(GroveToolchain *out,
                                   const char *manifest_path,
                                   char **error_message);
bool grove_toolchain_read_default_name(const char *runtime_root,
                                       char **out_name,
                                       char **error_message);

/*
 * Resolve an installed or source-tree toolchain. Precedence is explicit
 * manifest, explicit toolchain, environment, then discovered runtime/default.
 * `error_message` receives a heap string on failure and must be freed by the
 * caller. `argv0` is optional; Linux /proc/self/exe remains the primary
 * executable discovery source.
 */
bool grove_toolchain_resolve(GroveToolchain *out,
                             const GroveToolchainRequest *request,
                             const char *argv0,
                             char **error_message);

bool grove_toolchain_is_valid(const GroveToolchain *toolchain, char **error_message);
void grove_toolchain_print(const GroveToolchain *toolchain, FILE *out, bool verbose);

#endif

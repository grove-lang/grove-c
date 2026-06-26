#define _POSIX_C_SOURCE 200809L
#include "toolchain_internal.h"

#include <dirent.h>
#include <limits.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static bool runtime_valid(const char *root) {
    if (!root || !*root) return false;
    char *registry = grove_path_join2(root, "toolchain/DEFAULT.conf");
    bool ok = grove_toolchain_file_readable(registry);
    free(registry);
    return ok;
}

static char *canonical_runtime(const char *root) {
    if (!runtime_valid(root)) return NULL;
    char *canonical = realpath(root, NULL);
    return canonical ? canonical : strdup(root);
}

char *grove_toolchain_find_runtime_from_ancestor(const char *hint) {
    if (!hint || !*hint) return NULL;
    char *current = realpath(hint, NULL);
    if (!current) current = strdup(hint);
    if (!current) return NULL;
    struct stat status = {0};
    if (stat(current, &status) == 0 && !S_ISDIR(status.st_mode)) {
        char *parent = grove_toolchain_parent(current);
        free(current);
        current = parent;
    }
    for (unsigned depth = 0; current && depth < 32; ++depth) {
        char *root = canonical_runtime(current);
        if (root) { free(current); return root; }
        char *parent = grove_toolchain_parent(current);
        if (!parent || strcmp(parent, current) == 0) { free(parent); break; }
        free(current);
        current = parent;
    }
    free(current);
    return NULL;
}

/*
 * A normal system installation puts the launchers in <prefix>/bin and the
 * movable runtime below <prefix>/lib/grove.  That runtime is a sibling of the
 * launcher directory, not an ancestor of it, so the ancestor walk used for an
 * in-tree gvc cannot find it.  Keep this logic in discovery instead of the
 * frontend/LSP: gvc, `grove server`, and an editor-launched process must all
 * resolve the same runtime with no environment variable.
 *
 * This is not a fixed /usr/lib path.  The candidate is derived from the actual
 * executable prefix: /usr/bin/grove -> /usr/lib/grove, while a staged
 * /tmp/pkg/usr/bin/grove -> /tmp/pkg/usr/lib/grove works unchanged.
 */
static char *runtime_from_executable_prefix(const char *executable_path) {
    if (!executable_path || !*executable_path) return NULL;
    char *resolved = realpath(executable_path, NULL);
    if (!resolved) resolved = strdup(executable_path);
    if (!resolved) return NULL;

    char *bin = grove_toolchain_parent(resolved);
    char *prefix = bin ? grove_toolchain_parent(bin) : NULL;
    char *candidate = prefix ? grove_path_join2(prefix, "lib/grove") : NULL;
    char *runtime = candidate ? canonical_runtime(candidate) : NULL;
    free(candidate);
    free(prefix);
    free(bin);
    free(resolved);
    return runtime;
}

/*
 * Resolve the FHS sibling runtime for a launcher in <prefix>/bin.  It is a
 * fallback after the stronger ancestor lookup: a gvc already running from
 * <runtime>/targets/<triple>/bin finds its runtime by ancestry, while a copied
 * /usr/bin/gvc or the high-level /usr/bin/grove needs this prefix rule.
 */
char *grove_toolchain_find_runtime_from_prefix(const char *argv0) {
#if defined(__linux__)
    char executable[PATH_MAX + 1];
    ssize_t length = readlink("/proc/self/exe", executable, PATH_MAX);
    if (length > 0 && length <= PATH_MAX) {
        executable[length] = '\0';
        char *runtime = runtime_from_executable_prefix(executable);
        if (runtime) return runtime;
    }
#endif
    return runtime_from_executable_prefix(argv0);
}

char *grove_toolchain_find_runtime_from_executable(const char *argv0) {
#if defined(__linux__)
    char executable[PATH_MAX + 1];
    ssize_t length = readlink("/proc/self/exe", executable, PATH_MAX);
    if (length > 0 && length <= PATH_MAX) {
        executable[length] = '\0';
        char *runtime = grove_toolchain_find_runtime_from_ancestor(executable);
        if (runtime) return runtime;
        runtime = runtime_from_executable_prefix(executable);
        if (runtime) return runtime;
    }
#endif
    if (argv0 && *argv0) {
        char *runtime = grove_toolchain_find_runtime_from_ancestor(argv0);
        if (runtime) return runtime;
        return runtime_from_executable_prefix(argv0);
    }
    return NULL;
}

static bool default_assignment(char *line, char **name) {
    char *trimmed = grove_toolchain_trim(line);
    if (!*trimmed || *trimmed == '#') return true;
    char *comment = strchr(trimmed, '#');
    if (comment) *comment = '\0';
    char *equals = strchr(trimmed, '=');
    if (!equals) return false;
    *equals = '\0';
    char *key = grove_toolchain_trim(trimmed);
    char *value = grove_toolchain_unquote(equals + 1);
    if (strcmp(key, "default") == 0) {
        free(*name);
        *name = strdup(value);
        if (!*name) abort();
    }
    return true;
}

bool grove_toolchain_read_default_name(const char *runtime_root, char **out_name, char **error_message) {
    if (out_name) *out_name = NULL;
    if (error_message) *error_message = NULL;
    char *registry = grove_path_join2(runtime_root, "toolchain/DEFAULT.conf");
    FILE *file = fopen(registry, "rb");
    if (!file) {
        if (error_message) *error_message = grove_toolchain_errorf("cannot read toolchain registry: %s", registry);
        free(registry);
        return false;
    }
    char *name = NULL;
    bool ok = true;
    char line[1024];
    while (fgets(line, sizeof(line), file)) {
        if (!default_assignment(line, &name)) { ok = false; break; }
    }
    fclose(file);
    free(registry);
    if (!ok || !name || !*name) {
        free(name);
        if (error_message) *error_message = strdup("toolchain registry must declare default = \"<name>\"");
        return false;
    }
    *out_name = name;
    return true;
}

static char *manifest_from_toolchain_root(const char *toolchain_root) {
    char *core = grove_path_join2(toolchain_root, "core");
    char *manifest = grove_path_join2(core, "CORE-MANIFEST.conf");
    free(core);
    return manifest;
}

char *grove_toolchain_find_toolchain_for_target(const char *runtime_root, const char *target, char **error_message) {
    if (error_message) *error_message = NULL;
    char *root = grove_path_join2(runtime_root, "toolchain");
    DIR *directory = opendir(root);
    if (!directory) {
        if (error_message) *error_message = grove_toolchain_errorf("cannot open toolchain directory: %s", root);
        free(root);
        return NULL;
    }
    char *found = NULL;
    struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;
        char *profile = grove_path_join2(root, entry->d_name);
        char *manifest = manifest_from_toolchain_root(profile);
        GroveToolchain candidate = {0};
        char *ignored = NULL;
        bool loaded = grove_toolchain_read_manifest(&candidate, manifest, &ignored);
        free(ignored);
        if (loaded && candidate.target_triple && strcmp(candidate.target_triple, target) == 0) {
            found = manifest;
            grove_toolchain_dispose(&candidate);
            free(profile);
            break;
        }
        grove_toolchain_dispose(&candidate);
        free(manifest);
        free(profile);
    }
    closedir(directory);
    free(root);
    if (!found && error_message) *error_message = grove_toolchain_errorf("no installed Grove toolchain supports target '%s'", target);
    return found;
}

static char *manifest_from_explicit_toolchain(const char *toolchain_path) {
    if (!toolchain_path || !*toolchain_path) return NULL;
    char *core = grove_path_join2(toolchain_path, "core");
    char *manifest = grove_path_join2(core, "CORE-MANIFEST.conf");
    free(core);
    return manifest;
}

bool grove_toolchain_resolve(GroveToolchain *out,
                             const GroveToolchainRequest *request,
                             const char *argv0,
                             char **error_message) {
    if (error_message) *error_message = NULL;
    if (!out) {
        if (error_message) *error_message = strdup("toolchain output is missing");
        return false;
    }

    const char *env_manifest = getenv("GROVE_CORE_MANIFEST");
    const char *env_toolchain = getenv("GROVE_TOOLCHAIN");
    const char *env_home = getenv("GROVE_HOME");
    const char *requested_manifest = request && request->manifest_path ? request->manifest_path : (env_manifest && *env_manifest ? env_manifest : NULL);
    const char *requested_toolchain = request && request->toolchain_path ? request->toolchain_path : (env_toolchain && *env_toolchain ? env_toolchain : NULL);
    const char *requested_target = request && request->target_triple ? request->target_triple : NULL;
    const char *requested_runtime = request && request->runtime_root ? request->runtime_root : (env_home && *env_home ? env_home : NULL);

    char *runtime = requested_runtime ? canonical_runtime(requested_runtime) : NULL;
    if (requested_runtime && !runtime) {
        if (error_message) *error_message = grove_toolchain_errorf("Grove runtime does not contain toolchain/DEFAULT.conf: %s", requested_runtime);
        return false;
    }
    if (!runtime) runtime = grove_toolchain_find_runtime_from_executable(argv0);

    char *manifest = NULL;
    if (requested_manifest) {
        manifest = realpath(requested_manifest, NULL);
        if (!manifest) manifest = strdup(requested_manifest);
    } else if (requested_toolchain) {
        manifest = manifest_from_explicit_toolchain(requested_toolchain);
    } else {
        if (!runtime) {
            if (error_message) *error_message = strdup("cannot discover Grove runtime; set GROVE_HOME, GROVE_TOOLCHAIN, or GROVE_CORE_MANIFEST");
            return false;
        }
        if (requested_target && *requested_target) {
            manifest = grove_toolchain_find_toolchain_for_target(runtime, requested_target, error_message);
            if (!manifest) { free(runtime); return false; }
        } else {
            char *name = NULL;
            if (!grove_toolchain_read_default_name(runtime, &name, error_message)) { free(runtime); return false; }
            char *profiles = grove_path_join2(runtime, "toolchain");
            char *profile = grove_path_join2(profiles, name);
            manifest = manifest_from_explicit_toolchain(profile);
            free(name); free(profiles); free(profile);
        }
    }

    GroveToolchain next = {0};
    if (!grove_toolchain_read_manifest(&next, manifest, error_message)) {
        free(runtime); free(manifest);
        return false;
    }
    free(manifest);

    if (requested_target && *requested_target && strcmp(requested_target, next.target_triple) != 0) {
        if (error_message) *error_message = grove_toolchain_errorf("toolchain '%s' targets %s, not requested %s", next.name, next.target_triple, requested_target);
        grove_toolchain_dispose(&next);
        free(runtime);
        return false;
    }
    if (runtime) {
        free(next.runtime_root);
        next.runtime_root = runtime;
    }
    grove_toolchain_dispose(out);
    *out = next;
    return true;
}

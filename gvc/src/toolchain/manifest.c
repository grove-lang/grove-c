#define _POSIX_C_SOURCE 200809L
#include "toolchain_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool assign_once(char **slot, const char *key, const char *value, char **error_message) {
    if (*slot) {
        if (error_message) *error_message = grove_toolchain_errorf("duplicate '%s' in core manifest", key);
        return false;
    }
    *slot = strdup(value);
    if (!*slot) abort();
    return true;
}

static bool parse_assignment(char *line, char **out_key, char **out_value) {
    char *equals = strchr(line, '=');
    if (!equals) return false;
    *equals = '\0';
    char *key = grove_toolchain_trim(line);
    char *value = grove_toolchain_unquote(equals + 1);
    if (!key || !*key || !value || !*value) return false;
    *out_key = key;
    *out_value = value;
    return true;
}

static char *manifest_parent(const char *path) {
    char *parent = grove_toolchain_parent(path);
    char *canonical = realpath(parent, NULL);
    if (canonical) { free(parent); return canonical; }
    return parent;
}

bool grove_toolchain_read_manifest(GroveToolchain *out, const char *manifest_path, char **error_message) {
    if (error_message) *error_message = NULL;
    if (!out || !manifest_path) {
        if (error_message) *error_message = strdup("core manifest path is missing");
        return false;
    }
    FILE *file = fopen(manifest_path, "rb");
    if (!file) {
        if (error_message) *error_message = grove_toolchain_errorf("cannot read core manifest: %s", manifest_path);
        return false;
    }

    char *format = NULL;
    char *name = NULL;
    char *version = NULL;
    char *target = NULL;
    char *prelude = NULL;
    char *std = NULL;
    char *targets = NULL;
    char *cache = NULL;
    bool ok = true;
    char line[4096];
    unsigned line_number = 0;
    while (ok && fgets(line, sizeof(line), file)) {
        line_number++;
        char *trimmed = grove_toolchain_trim(line);
        if (!*trimmed || *trimmed == '#') continue;
        char *comment = strchr(trimmed, '#');
        if (comment) *comment = '\0';
        trimmed = grove_toolchain_trim(trimmed);
        if (!*trimmed) continue;
        char *key = NULL;
        char *value = NULL;
        if (!parse_assignment(trimmed, &key, &value)) {
            if (error_message) *error_message = grove_toolchain_errorf("invalid core manifest assignment at line %u", line_number);
            ok = false;
            break;
        }
        if (strcmp(key, "format") == 0) ok = assign_once(&format, key, value, error_message);
        else if (strcmp(key, "name") == 0) ok = assign_once(&name, key, value, error_message);
        else if (strcmp(key, "version") == 0) ok = assign_once(&version, key, value, error_message);
        else if (strcmp(key, "target") == 0) ok = assign_once(&target, key, value, error_message);
        else if (strcmp(key, "prelude") == 0) ok = assign_once(&prelude, key, value, error_message);
        else if (strcmp(key, "std") == 0) ok = assign_once(&std, key, value, error_message);
        else if (strcmp(key, "targets") == 0) ok = assign_once(&targets, key, value, error_message);
        else if (strcmp(key, "cache") == 0) ok = assign_once(&cache, key, value, error_message);
        /* Unknown keys are intentionally ignored. This permits newer manifests
           to carry metadata that older compilers do not need to execute. */
    }
    fclose(file);

    if (ok && (!format || strcmp(format, "1") != 0)) {
        if (error_message) *error_message = strdup("core manifest requires format = \"1\"");
        ok = false;
    }
    if (ok && (!name || !version || !target || !prelude || !std || !targets || !cache)) {
        if (error_message) *error_message = strdup("core manifest must declare name, version, target, prelude, std, targets, and cache");
        ok = false;
    }
    if (!ok) {
        free(format); free(name); free(version); free(target); free(prelude); free(std); free(targets); free(cache);
        return false;
    }

    GroveToolchain next = {0};
    next.manifest_path = realpath(manifest_path, NULL);
    if (!next.manifest_path) next.manifest_path = strdup(manifest_path);
    next.core_path = manifest_parent(next.manifest_path);
    next.toolchain_root = grove_toolchain_parent(next.core_path);
    char *toolchains = grove_toolchain_parent(next.toolchain_root);
    next.runtime_root = grove_toolchain_parent(toolchains);
    free(toolchains);
    next.prelude_path = grove_toolchain_join_relative(next.core_path, prelude);
    next.std_path = grove_toolchain_join_relative(next.core_path, std);
    next.targets_path = grove_toolchain_join_relative(next.core_path, targets);
    next.cache_path = grove_toolchain_join_relative(next.core_path, cache);
    next.target_root = next.targets_path ? grove_path_join2(next.targets_path, target) : NULL;
    next.name = name; name = NULL;
    next.version = version; version = NULL;
    next.target_triple = target; target = NULL;

    free(format); free(prelude); free(std); free(targets); free(cache);
    char *validation = NULL;
    if (!grove_toolchain_is_valid(&next, &validation)) {
        if (error_message) *error_message = validation;
        else free(validation);
        grove_toolchain_dispose(&next);
        return false;
    }
    grove_toolchain_dispose(out);
    *out = next;
    return true;
}

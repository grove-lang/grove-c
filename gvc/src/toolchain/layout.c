#define _POSIX_C_SOURCE 200809L
#include "toolchain_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>


/* Canonicalize an absolute or relative lexical path even when its final
   directory has not been created yet. `realpath` alone cannot normalize the
   manifest's cache path during a first install. */
static char *normalize_lexical_path(const char *path) {
    if (!path || !*path) return NULL;
    bool absolute = path[0] == '/';
    char *copy = strdup(path);
    if (!copy) abort();
    size_t capacity = 8;
    size_t count = 0;
    char **parts = calloc(capacity, sizeof(*parts));
    if (!parts) abort();

    char *save = NULL;
    for (char *part = strtok_r(copy, "/", &save); part; part = strtok_r(NULL, "/", &save)) {
        if (strcmp(part, ".") == 0 || !*part) continue;
        if (strcmp(part, "..") == 0) {
            if (count && strcmp(parts[count - 1], "..") != 0) { count--; continue; }
            if (absolute) continue;
        }
        if (count == capacity) {
            capacity *= 2;
            char **next = realloc(parts, capacity * sizeof(*parts));
            if (!next) abort();
            parts = next;
        }
        parts[count++] = part;
    }

    size_t length = absolute ? 1 : 0;
    for (size_t i = 0; i < count; ++i) length += strlen(parts[i]) + (i ? 1 : 0);
    if (!length) length = absolute ? 1 : 1;
    char *out = malloc(length + 1);
    if (!out) abort();
    size_t at = 0;
    if (absolute) out[at++] = '/';
    for (size_t i = 0; i < count; ++i) {
        if (at && out[at - 1] != '/') out[at++] = '/';
        size_t part_len = strlen(parts[i]);
        memcpy(out + at, parts[i], part_len);
        at += part_len;
    }
    if (!at) out[at++] = absolute ? '/' : '.';
    out[at] = '\0';
    free(parts);
    free(copy);
    return out;
}

void grove_toolchain_init(GroveToolchain *toolchain) {
    if (toolchain) *toolchain = (GroveToolchain){0};
}

void grove_toolchain_dispose(GroveToolchain *toolchain) {
    if (!toolchain) return;
    free(toolchain->runtime_root);
    free(toolchain->toolchain_root);
    free(toolchain->manifest_path);
    free(toolchain->core_path);
    free(toolchain->prelude_path);
    free(toolchain->std_path);
    free(toolchain->targets_path);
    free(toolchain->target_root);
    free(toolchain->cache_path);
    free(toolchain->name);
    free(toolchain->target_triple);
    free(toolchain->version);
    *toolchain = (GroveToolchain){0};
}

char *grove_toolchain_trim(char *text) {
    if (!text) return NULL;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') text++;
    size_t length = strlen(text);
    while (length && (text[length - 1] == ' ' || text[length - 1] == '\t' ||
                      text[length - 1] == '\r' || text[length - 1] == '\n')) {
        text[--length] = '\0';
    }
    return text;
}

char *grove_toolchain_unquote(char *value) {
    value = grove_toolchain_trim(value);
    if (!value) return NULL;
    size_t length = strlen(value);
    if (length >= 2 && ((value[0] == '"' && value[length - 1] == '"') ||
                        (value[0] == '\'' && value[length - 1] == '\''))) {
        value[length - 1] = '\0';
        value++;
    }
    return value;
}

char *grove_toolchain_parent(const char *path) {
    if (!path || !*path) return strdup(".");
    size_t length = strlen(path);
    while (length > 1 && path[length - 1] == '/') length--;
    while (length && path[length - 1] != '/') length--;
    if (!length) return strdup(".");
    if (length == 1) return strdup("/");
    while (length > 1 && path[length - 1] == '/') length--;
    char *out = malloc(length + 1);
    if (!out) abort();
    memcpy(out, path, length);
    out[length] = '\0';
    return out;
}

char *grove_toolchain_join_relative(const char *base, const char *value) {
    if (!base || !value || !*value) return NULL;
    char *joined = value[0] == '/' ? strdup(value) : grove_path_join2(base, value);
    if (!joined) return NULL;
    char *canonical = realpath(joined, NULL);
    if (canonical) {
        free(joined);
        return canonical;
    }
    char *normalized = normalize_lexical_path(joined);
    free(joined);
    return normalized;
}

bool grove_toolchain_file_readable(const char *path) {
    return path && access(path, R_OK) == 0;
}

bool grove_toolchain_directory_readable(const char *path) {
    struct stat status;
    return path && stat(path, &status) == 0 && S_ISDIR(status.st_mode) && access(path, R_OK | X_OK) == 0;
}

char *grove_toolchain_errorf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    int size = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (size < 0) { va_end(args); return strdup("toolchain error"); }
    char *out = malloc((size_t)size + 1);
    if (!out) abort();
    vsnprintf(out, (size_t)size + 1, format, args);
    va_end(args);
    return out;
}

bool grove_toolchain_is_valid(const GroveToolchain *toolchain, char **error_message) {
    if (error_message) *error_message = NULL;
    if (!toolchain) {
        if (error_message) *error_message = strdup("toolchain is not initialized");
        return false;
    }
    if (!grove_toolchain_file_readable(toolchain->manifest_path)) {
        if (error_message) *error_message = grove_toolchain_errorf("core manifest is not readable: %s", toolchain->manifest_path ? toolchain->manifest_path : "<none>");
        return false;
    }
    if (!grove_toolchain_file_readable(toolchain->prelude_path)) {
        if (error_message) *error_message = grove_toolchain_errorf("manifest prelude is not readable: %s", toolchain->prelude_path ? toolchain->prelude_path : "<none>");
        return false;
    }
    if (!grove_toolchain_directory_readable(toolchain->std_path)) {
        if (error_message) *error_message = grove_toolchain_errorf("manifest std directory is not readable: %s", toolchain->std_path ? toolchain->std_path : "<none>");
        return false;
    }
    if (!toolchain->target_triple || !*toolchain->target_triple) {
        if (error_message) *error_message = strdup("manifest does not declare target");
        return false;
    }
    if (!toolchain->version || !*toolchain->version) {
        if (error_message) *error_message = strdup("manifest does not declare version");
        return false;
    }
    return true;
}

void grove_toolchain_print(const GroveToolchain *toolchain, FILE *out, bool verbose) {
    if (!toolchain || !out) return;
    fprintf(out, "toolchain: %s\n", toolchain->name ? toolchain->name : "<unknown>");
    fprintf(out, "target:    %s\n", toolchain->target_triple ? toolchain->target_triple : "<unknown>");
    fprintf(out, "version:   %s\n", toolchain->version ? toolchain->version : "<unknown>");
    fprintf(out, "manifest:  %s\n", toolchain->manifest_path ? toolchain->manifest_path : "<unknown>");
    fprintf(out, "prelude:   %s\n", toolchain->prelude_path ? toolchain->prelude_path : "<unknown>");
    fprintf(out, "std:       %s\n", toolchain->std_path ? toolchain->std_path : "<unknown>");
    if (verbose) {
        fprintf(out, "runtime:   %s\n", toolchain->runtime_root ? toolchain->runtime_root : "<unknown>");
        fprintf(out, "core:      %s\n", toolchain->core_path ? toolchain->core_path : "<unknown>");
        fprintf(out, "targets:   %s\n", toolchain->targets_path ? toolchain->targets_path : "<unknown>");
        fprintf(out, "target dir:%s\n", toolchain->target_root ? toolchain->target_root : "<unknown>");
        fprintf(out, "cache:     %s\n", toolchain->cache_path ? toolchain->cache_path : "<unknown>");
    }
}

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <grove/support/path.h>

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char *grove_path_join2(const char *left, const char *right) {
    size_t left_len = strlen(left);
    size_t right_len = strlen(right);
    bool slash = left_len && left[left_len - 1] != '/';
    char *path = malloc(left_len + slash + right_len + 1);
    if (!path) abort();
    memcpy(path, left, left_len);
    if (slash) path[left_len++] = '/';
    memcpy(path + left_len, right, right_len + 1);
    return path;
}

char *grove_path_replace_extension(const char *path, const char *extension) {
    const char *dot = strrchr(path, '.');
    const char *slash = strrchr(path, '/');
    size_t base = dot && (!slash || dot > slash) ? (size_t)(dot - path) : strlen(path);
    size_t ext_len = strlen(extension);
    char *out = malloc(base + ext_len + 1);
    if (!out) abort();
    memcpy(out, path, base);
    memcpy(out + base, extension, ext_len + 1);
    return out;
}

char *grove_path_parent(const char *path) {
    if (!path || !*path) return strdup(".");
    size_t length = strlen(path);
    while (length > 1 && path[length - 1] == '/') --length;
    while (length > 0 && path[length - 1] != '/') --length;
    if (!length) return strdup(".");
    if (length == 1) return strdup("/");
    while (length > 1 && path[length - 1] == '/') --length;
    char *out = malloc(length + 1);
    if (!out) abort();
    memcpy(out, path, length);
    out[length] = 0;
    return out;
}

const char *grove_path_base_name(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

bool grove_path_has_extension(const char *path, const char *extension) {
    size_t path_len = strlen(path);
    size_t ext_len = strlen(extension);
    return path_len >= ext_len && strcmp(path + path_len - ext_len, extension) == 0;
}

char *grove_path_canonical_existing(const char *path) {
    return realpath(path, NULL);
}

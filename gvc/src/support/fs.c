#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include <grove/support/fs.h>
#include <grove/support/path.h>

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

bool grove_fs_read_text(const char *path, char **out_text, size_t *out_length) {
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return false; }
    long end = ftell(file);
    if (end < 0 || fseek(file, 0, SEEK_SET) != 0) { fclose(file); return false; }
    char *text = malloc((size_t)end + 1);
    if (!text) abort();
    size_t read = fread(text, 1, (size_t)end, file);
    fclose(file);
    if (read != (size_t)end) { free(text); return false; }
    text[read] = 0;
    *out_text = text;
    if (out_length) *out_length = read;
    return true;
}

bool grove_fs_write_text(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    if (!file) return false;
    size_t length = strlen(text);
    bool ok = fwrite(text, 1, length, file) == length;
    ok = fclose(file) == 0 && ok;
    return ok;
}

bool grove_fs_is_directory(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool grove_fs_mkdir_p(const char *path) {
    if (!path || !*path) return false;
    char *copy = strdup(path);
    if (!copy) abort();
    for (char *cursor = copy + 1; *cursor; ++cursor) {
        if (*cursor != '/') continue;
        *cursor = 0;
        if (mkdir(copy, 0755) != 0 && errno != EEXIST) { free(copy); return false; }
        *cursor = '/';
    }
    bool ok = mkdir(copy, 0755) == 0 || errno == EEXIST;
    free(copy);
    return ok;
}

bool grove_fs_remove_tree(const char *path) {
    DIR *dir = opendir(path);
    if (!dir) return errno == ENOENT;
    struct dirent *entry;
    bool ok = true;
    while ((entry = readdir(dir))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        size_t need = strlen(path) + strlen(entry->d_name) + 2;
        char *child = malloc(need);
        if (!child) abort();
        snprintf(child, need, "%s/%s", path, entry->d_name);
        if (grove_fs_is_directory(child)) ok = grove_fs_remove_tree(child) && ok;
        else ok = unlink(child) == 0 && ok;
        free(child);
    }
    closedir(dir);
    return rmdir(path) == 0 && ok;
}


bool grove_fs_collect_files_with_extension(
    const char *directory,
    const char *extension,
    GroveVec *out_files) {
    if (!directory || !extension || !out_files) return false;

    DIR *dir = opendir(directory);
    if (!dir) return false;

    bool ok = true;
    struct dirent *entry = NULL;
    while ((entry = readdir(dir))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;

        char *path = grove_path_join2(directory, entry->d_name);
        struct stat status;
        if (lstat(path, &status) != 0) {
            free(path);
            ok = false;
            continue;
        }
        if (S_ISDIR(status.st_mode) && !S_ISLNK(status.st_mode)) {
            ok = grove_fs_collect_files_with_extension(path, extension, out_files) && ok;
            free(path);
            continue;
        }
        if (S_ISREG(status.st_mode) && grove_path_has_extension(path, extension)) {
            grove_vec_push(out_files, path);
            continue;
        }
        free(path);
    }
    closedir(dir);
    return ok;
}

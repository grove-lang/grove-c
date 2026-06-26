#include "cli_internal.h"

static int cache_usage(void) {
    fputs("usage: grove cache [path|stats|clean]\n", stderr);
    return 2;
}

static bool cache_ensure(const char *path) {
    if (!path) return false;
    if (mkdir(path, 0755) == 0 || errno == EEXIST) return true;
    return false;
}

static bool cache_stats(const char *path, unsigned long long *files, unsigned long long *bytes) {
    DIR *directory = opendir(path);
    if (!directory) return false;
    struct dirent *entry;
    bool ok = true;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char *child = grove_path_join2(path, entry->d_name);
        struct stat status = {0};
        if (lstat(child, &status) != 0) ok = false;
        else if (S_ISDIR(status.st_mode)) ok = cache_stats(child, files, bytes) && ok;
        else { (*files)++; *bytes += (unsigned long long)status.st_size; }
        free(child);
    }
    closedir(directory);
    return ok;
}

static bool cache_clean(const char *path) {
    DIR *directory = opendir(path);
    if (!directory) return false;
    bool ok = true;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char *child = grove_path_join2(path, entry->d_name);
        struct stat status = {0};
        if (lstat(child, &status) != 0) ok = false;
        else if (S_ISDIR(status.st_mode)) ok = grove_fs_remove_tree(child) && ok;
        else ok = unlink(child) == 0 && ok;
        free(child);
    }
    closedir(directory);
    return ok;
}

int grove_command_cache(GroveCompiler *compiler) {
    const char *subcommand = compiler->cfg.command_arg ? compiler->cfg.command_arg : "path";
    const char *path = compiler->cfg.cache_path;
    if (!cache_ensure(path)) {
        fprintf(stderr, "grove: cannot create cache directory %s: %s\n", path ? path : "<none>", strerror(errno));
        return 1;
    }
    if (strcmp(subcommand, "path") == 0) {
        puts(path);
        return 0;
    }
    if (strcmp(subcommand, "stats") == 0) {
        unsigned long long files = 0, bytes = 0;
        if (!cache_stats(path, &files, &bytes)) {
            fprintf(stderr, "grove: cannot read cache directory %s\n", path);
            return 1;
        }
        printf("path:  %s\nfiles: %llu\nbytes: %llu\n", path, files, bytes);
        return 0;
    }
    if (strcmp(subcommand, "clean") == 0) {
        if (!cache_clean(path)) {
            fprintf(stderr, "grove: cannot clean cache directory %s\n", path);
            return 1;
        }
        printf("cleaned: %s\n", path);
        return 0;
    }
    return cache_usage();
}

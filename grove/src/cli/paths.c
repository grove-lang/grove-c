/* Internal Grove CLI module. See grove/src/cli/README.md. */
#include "cli_internal.h"

bool file_exists(const char *path) { return path && access(path, F_OK) == 0; }

bool is_dir(const char *path) { struct stat st; return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode); }

bool ends_with(const char *text, const char *suffix) {
    size_t a = text ? strlen(text) : 0, b = suffix ? strlen(suffix) : 0;
    return a >= b && strcmp(text + a - b, suffix) == 0;
}

char *join2(const char *left, const char *right) {
    size_t a = strlen(left), b = strlen(right);
    bool slash = a && left[a - 1] != '/';
    char *out = malloc(a + (slash ? 1 : 0) + b + 1);
    if (!out) abort();
    memcpy(out, left, a);
    if (slash) out[a++] = '/';
    memcpy(out + a, right, b + 1);
    return out;
}

char *parent_dup(const char *path) {
    char *copy = strdup(path && *path ? path : ".");
    if (!copy) abort();
    char *parent = dirname(copy);
    char *out = strdup(parent);
    free(copy);
    return out;
}

bool mkdir_p(const char *path) {
    char *copy = strdup(path);
    if (!copy) return false;
    for (char *p = copy + 1; *p; ++p) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(copy, 0755) != 0 && errno != EEXIST) { free(copy); return false; }
        *p = '/';
    }
    bool ok = mkdir(copy, 0755) == 0 || errno == EEXIST;
    free(copy);
    return ok;
}

bool write_new_file(const char *path, const char *content) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) return false;
    size_t n = strlen(content);
    bool ok = write(fd, content, n) == (ssize_t)n && fsync(fd) == 0 && close(fd) == 0;
    if (!ok) unlink(path);
    return ok;
}

bool remove_tree(const char *path) {
    DIR *dir = opendir(path);
    if (!dir) return errno == ENOENT;
    bool ok = true;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char *child = join2(path, entry->d_name);
        if (is_dir(child)) ok = remove_tree(child) && ok;
        else ok = unlink(child) == 0 && ok;
        free(child);
    }
    closedir(dir);
    return rmdir(path) == 0 && ok;
}

char *host_target(void) {
    const char *forced = getenv("GROVE_TARGET");
    if (forced && *forced) return strdup(forced);
    struct utsname u;
    if (uname(&u) != 0 || strcmp(u.sysname, "Linux") != 0) return NULL;
    if (strcmp(u.machine, "x86_64") == 0 || strcmp(u.machine, "amd64") == 0) return strdup("x86_64-unknown-linux-gnu");
    if (strcmp(u.machine, "aarch64") == 0 || strcmp(u.machine, "arm64") == 0) return strdup("aarch64-unknown-linux-gnu");
    if (strcmp(u.machine, "riscv64") == 0) return strdup("riscv64-unknown-linux-gnu");
    size_t n = strlen(u.machine) + strlen("-unknown-linux-gnu") + 1;
    char *out = malloc(n);
    if (!out) abort();
    snprintf(out, n, "%s-unknown-linux-gnu", u.machine);
    return out;
}

char *grove_home_under_prefix(const char *prefix) {
    if (!prefix || !*prefix) return NULL;

    /* Do not assume CMAKE_INSTALL_LIBDIR. A runtime root is valid only when
       the toolchain registry exists; no frontend reconstructs core paths. */
    char *flat = join2(prefix, "lib/grove");
    char *registry = join2(flat, "toolchain/DEFAULT.conf");
    bool valid = access(registry, R_OK) == 0;
    free(registry);
    if (valid) return flat;
    free(flat);

    /* CMake may install into a multiarch directory such as
       lib/x86_64-unknown-linux-gnu. Discover the runtime root by its registry. */
    char *lib = join2(prefix, "lib");
    DIR *dir = opendir(lib);
    if (!dir) { free(lib); return NULL; }
    char *found = NULL;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char *multiarch = join2(lib, entry->d_name);
        char *candidate = join2(multiarch, "grove");
        free(multiarch);
        registry = join2(candidate, "toolchain/DEFAULT.conf");
        valid = access(registry, R_OK) == 0;
        free(registry);
        if (valid) { found = candidate; break; }
        free(candidate);
    }
    closedir(dir);
    free(lib);
    return found;
}

char *grove_home(void) {
    const char *override = getenv("GROVE_HOME");
    if (override && *override) {
        char *registry = join2(override, "toolchain/DEFAULT.conf");
        bool valid = access(registry, R_OK) == 0;
        free(registry);
        if (valid) return strdup(override);
        fprintf(stderr, "grove: GROVE_HOME is not a Grove runtime root: %s\\n", override);
        return NULL;
    }

    /* Resolve a staged install from the executable. The compiler itself will
       read CORE-MANIFEST.conf; this frontend only locates gvc. */
    char executable[PATH_MAX];
    ssize_t count = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    if (count > 0) {
        executable[count] = 0;
        char *bin_dir = parent_dup(executable);
        char *prefix = parent_dup(bin_dir);
        char *candidate = grove_home_under_prefix(prefix);
        if (candidate) {
            free(bin_dir);
            free(prefix);
            return candidate;
        }

        /* In-tree CMake builds use <checkout>/build/bin/grove. */
        char *source_root = parent_dup(prefix);
        char *registry = join2(source_root, "toolchain/DEFAULT.conf");
        bool source_tree = access(registry, R_OK) == 0;
        free(registry);
        free(bin_dir);
        free(prefix);
        if (source_tree) return source_root;
        free(source_root);
    }
    return NULL;
}

char *find_gvc(void) {
    const char *override = getenv("GROVE_GVC");
    if (override && *override && access(override, X_OK) == 0) return strdup(override);

    char *home = grove_home();
    char *target = host_target();
    if (home && target) {
        char *targets = join2(home, "targets");
        char *target_dir = join2(targets, target);
        char *bin = join2(target_dir, "bin");
        char *gvc = join2(bin, "gvc");
        free(home); free(target); free(targets); free(target_dir); free(bin);
        if (access(gvc, X_OK) == 0) return gvc;
        free(gvc);
    } else {
        free(home);
        free(target);
    }

    /* A source build places grove and gvc beside each other in build/bin. */
    char executable[PATH_MAX];
    ssize_t count = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    if (count <= 0) return NULL;
    executable[count] = 0;
    char *bin_dir = parent_dup(executable);
    char *gvc = join2(bin_dir, "gvc");
    free(bin_dir);
    if (access(gvc, X_OK) == 0) return gvc;
    free(gvc);
    return NULL;
}

int run_argv(char *const argv[], bool replace) {
    if (!argv || !argv[0]) return 127;
    if (replace) {
        execv(argv[0], argv);
        fprintf(stderr, "grove: cannot execute %s: %s\n", argv[0], strerror(errno));
        return 127;
    }
    pid_t pid = fork();
    if (pid < 0) { fprintf(stderr, "grove: fork failed: %s\n", strerror(errno)); return 127; }
    if (pid == 0) { execv(argv[0], argv); fprintf(stderr, "grove: cannot execute %s: %s\n", argv[0], strerror(errno)); _exit(127); }
    int status;
    while (waitpid(pid, &status, 0) < 0) if (errno != EINTR) return 127;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

char *cwd_dup(void) { return getcwd(NULL, 0); }

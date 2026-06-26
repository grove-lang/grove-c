#include "cli_internal.h"

static int toolchain_usage(void) {
    fputs("usage: grove toolchain [show|list|default|path|manifest|doctor]\n", stderr);
    return 2;
}

static char *profile_manifest_path(const GroveToolchain *toolchain, const char *profile) {
    char *root = grove_path_join2(toolchain->runtime_root, "toolchain");
    char *profile_root = grove_path_join2(root, profile);
    char *core = grove_path_join2(profile_root, "core");
    char *manifest = grove_path_join2(core, "CORE-MANIFEST.conf");
    free(root);
    free(profile_root);
    free(core);
    return manifest;
}

static int toolchain_list(const GroveToolchain *selected) {
    char *profiles = grove_path_join2(selected->runtime_root, "toolchain");
    DIR *directory = opendir(profiles);
    if (!directory) {
        fprintf(stderr, "grove: cannot open toolchain directory %s: %s\n", profiles, strerror(errno));
        free(profiles);
        return 1;
    }
    bool any = false;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char *manifest = profile_manifest_path(selected, entry->d_name);
        GroveToolchain item = {0};
        char *error = NULL;
        bool loaded = grove_toolchain_read_manifest(&item, manifest, &error);
        free(manifest);
        free(error);
        if (!loaded) {
            grove_toolchain_dispose(&item);
            continue;
        }
        printf("%c %-16s %-24s %s\n",
               selected->name && item.name && strcmp(selected->name, item.name) == 0 ? '*' : ' ',
               item.name, item.target_triple, item.version);
        grove_toolchain_dispose(&item);
        any = true;
    }
    closedir(directory);
    free(profiles);
    if (!any) fputs("(no readable toolchain profiles)\n", stdout);
    return 0;
}

int grove_command_toolchain(GroveCompiler *compiler) {
    const char *subcommand = compiler->cfg.command_arg ? compiler->cfg.command_arg : "show";
    const GroveToolchain *toolchain = &compiler->cfg.toolchain;

    if (strcmp(subcommand, "show") == 0) {
        grove_toolchain_print(toolchain, stdout, compiler->cfg.verbose);
        return 0;
    }
    if (strcmp(subcommand, "list") == 0) return toolchain_list(toolchain);
    if (strcmp(subcommand, "default") == 0) {
        char *name = NULL;
        char *error = NULL;
        if (!grove_toolchain_read_default_name(toolchain->runtime_root, &name, &error)) {
            fprintf(stderr, "grove: %s\n", error ? error : "cannot read toolchain registry");
            free(error);
            return 1;
        }
        puts(name);
        free(name);
        return 0;
    }
    if (strcmp(subcommand, "path") == 0) {
        puts(toolchain->toolchain_root);
        return 0;
    }
    if (strcmp(subcommand, "manifest") == 0) {
        puts(toolchain->manifest_path);
        return 0;
    }
    if (strcmp(subcommand, "doctor") == 0) {
        char *error = NULL;
        if (!grove_toolchain_is_valid(toolchain, &error)) {
            fprintf(stderr, "toolchain: invalid: %s\n", error ? error : "validation failed");
            free(error);
            return 1;
        }
        printf("toolchain: %s\n", toolchain->name);
        printf("manifest:  ok  %s\n", toolchain->manifest_path);
        printf("prelude:   ok  %s\n", toolchain->prelude_path);
        printf("std:       ok  %s\n", toolchain->std_path);

        struct stat status = {0};
        if (toolchain->target_root && stat(toolchain->target_root, &status) == 0 && S_ISDIR(status.st_mode)) {
            printf("target:    ok  %s\n", toolchain->target_root);
        } else {
            printf("target:    note target bundle is not staged at %s\n",
                   toolchain->target_root ? toolchain->target_root : "<none>");
        }
        if (toolchain->cache_path && mkdir(toolchain->cache_path, 0755) != 0 && errno != EEXIST) {
            fprintf(stderr, "cache:     cannot create %s: %s\n", toolchain->cache_path, strerror(errno));
            return 1;
        }
        printf("cache:     ok  %s\n", toolchain->cache_path);
        puts("status:    ready");
        return 0;
    }
    return toolchain_usage();
}

#include "cli_internal.h"

static bool target_dir(const char *path) {
    struct stat status;
    return path && stat(path, &status) == 0 && S_ISDIR(status.st_mode);
}

static int target_usage(void) {
    fputs("usage: grove target [show|path|list]\n", stderr);
    return 2;
}

int grove_command_target(GroveCompiler *compiler) {
    const char *subcommand = compiler->cfg.command_arg ? compiler->cfg.command_arg : "show";
    const GroveToolchain *toolchain = &compiler->cfg.toolchain;
    if (strcmp(subcommand, "show") == 0) {
        printf("target: %s\n", toolchain->target_triple);
        printf("root:   %s\n", toolchain->target_root);
        printf("status: %s\n", target_dir(toolchain->target_root) ? "staged" : "not staged");
        return 0;
    }
    if (strcmp(subcommand, "path") == 0) {
        puts(toolchain->target_root);
        return 0;
    }
    if (strcmp(subcommand, "list") == 0) {
        DIR *directory = opendir(toolchain->targets_path);
        if (!directory) {
            fprintf(stderr, "grove: cannot open target directory %s: %s\n",
                    toolchain->targets_path, strerror(errno));
            return 1;
        }
        bool any = false;
        struct dirent *entry;
        while ((entry = readdir(directory)) != NULL) {
            if (entry->d_name[0] == '.') continue;
            char *candidate = grove_path_join2(toolchain->targets_path, entry->d_name);
            bool is_target = target_dir(candidate);
            free(candidate);
            if (!is_target) continue;
            puts(entry->d_name);
            any = true;
        }
        closedir(directory);
        if (!any) fputs("(no staged targets)\n", stdout);
        return 0;
    }
    return target_usage();
}

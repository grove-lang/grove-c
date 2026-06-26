#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "module_internal.h"

bool grove_module_path_is_inside(const char *path, const char *dir) {
    if (!path || !dir) return false;
    size_t n = strlen(dir);
    return strncmp(path, dir, n) == 0 && (path[n] == '/' || path[n] == '\0');
}

char *grove_module_module_label_from_path(const char *path, const char *root, const char *prefix) {
    const char *relative = path;
    if (root && grove_module_path_is_inside(path, root)) {
        relative = path + strlen(root);
        if (*relative == '/') relative++;
    }
    size_t n = strlen(relative);
    if (n >= 3 && strcmp(relative + n - 3, ".gv") == 0) n -= 3;
    size_t prefix_len = prefix ? strlen(prefix) : 0;
    char *out = malloc(prefix_len + (prefix_len ? 1 : 0) + n + 1);
    if (!out) abort();
    size_t p = 0;
    if (prefix_len) {
        memcpy(out + p, prefix, prefix_len); p += prefix_len;
        out[p++] = '.';
    }
    for (size_t i = 0; i < n; ++i) out[p++] = relative[i] == '/' ? '.' : relative[i];
    out[p] = 0;
    return out;
}

bool grove_module_text_seen(GroveVec *seen, const char *text) {
    for (size_t i = 0; i < seen->len; ++i) if (strcmp(seen->items[i], text) == 0) return true;
    grove_vec_push(seen, strdup(text));
    return false;
}

void grove_module_print_import_entry(GroveCompiler *c, const char *name, const char *path) {
    if (c->cfg.color) {
        printf("    \033[1;36m%-22s\033[0m \033[2;37m->\033[0m \033[1;35m%s\033[0m\n", name, path);
    } else {
        printf("    %-22s -> %s\n", name, path);
    }
}

void grove_dump_imports(GroveCompiler *c, GroveAst *root) {
    const char *source = root && root->name.data ? root->name.data : "<input>";
    if (c->cfg.color) printf("\033[1;95mimports\033[0m \033[1;37m%s\033[0m\n\n", source);
    else printf("imports %s\n\n", source);

    if (c->cfg.color) fputs("\033[1;33msource:\033[0m\n", stdout); else fputs("source:\n", stdout);
    printf("    %s\n\n", source);

    if (c->cfg.color) fputs("\033[1;33mauto:\033[0m\n", stdout); else fputs("auto:\n", stdout);
    char *core_root = c->cfg.core_path ? realpath(c->cfg.core_path, NULL) : NULL;
    GroveVec seen = {0};
    for (size_t i = 0; i < c->modules.len; ++i) {
        GroveAst *module = c->modules.items[i];
        const char *path = module && module->name.data ? module->name.data : NULL;
        if (!path || !grove_module_path_is_inside(path, core_root ? core_root : c->cfg.core_path)) continue;
        char *label = grove_module_module_label_from_path(path, core_root ? core_root : c->cfg.core_path, "core");
        if (!grove_module_text_seen(&seen, label)) grove_module_print_import_entry(c, label, path);
        free(label);
    }
    if (seen.len == 0) fputs("    <none>\n", stdout);
    for (size_t i = 0; i < seen.len; ++i) free(seen.items[i]);
    grove_vec_free(&seen);
    free(core_root);

    fputc('\n', stdout);
    if (c->cfg.color) fputs("\033[1;33mexplicit:\033[0m\n", stdout); else fputs("explicit:\n", stdout);
    bool any = false;
    if (root) {
        for (size_t i = 0; i < root->children.len; ++i) {
            GroveAst *use = root->children.items[i];
            if (!use || use->kind != AST_USE || !use->extra.data) continue;
            char *name = grove_str_to_c(&c->arena, use->name);
            char *path = grove_str_to_c(&c->arena, use->extra);
            grove_module_print_import_entry(c, name, path);
            any = true;
        }
    }
    if (!any) fputs("    <none>\n", stdout);
}


static void grove_import_raw_text(const char *text) {
    if (!text) return;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        switch (*p) {
            case '\\': fputs("\\\\", stdout); break;
            case '\t': fputs("\\t", stdout); break;
            case '\n': fputs("\\n", stdout); break;
            case '\r': fputs("\\r", stdout); break;
            default:
                if (*p < 0x20 || *p == 0x7f) printf("\\x%02X", (unsigned)*p);
                else fputc(*p, stdout);
                break;
        }
    }
}

void grove_dump_imports_raw(GroveCompiler *c, GroveAst *root) {
    const char *source = root && root->name.data ? root->name.data : "<input>";
    fputs("source\t", stdout);
    grove_import_raw_text(source);
    fputc('\n', stdout);

    char *core_root = c->cfg.core_path ? realpath(c->cfg.core_path, NULL) : NULL;
    GroveVec seen = {0};
    for (size_t i = 0; i < c->modules.len; ++i) {
        GroveAst *module = c->modules.items[i];
        const char *path = module && module->name.data ? module->name.data : NULL;
        if (!path || !grove_module_path_is_inside(path, core_root ? core_root : c->cfg.core_path)) continue;
        char *label = grove_module_module_label_from_path(path,
            core_root ? core_root : c->cfg.core_path, "core");
        if (!grove_module_text_seen(&seen, label)) {
            fputs("import\tauto\t", stdout);
            grove_import_raw_text(label);
            fputc('\t', stdout);
            grove_import_raw_text(path);
            fputc('\n', stdout);
        }
        free(label);
    }
    for (size_t i = 0; i < seen.len; ++i) free(seen.items[i]);
    grove_vec_free(&seen);
    free(core_root);

    if (!root) return;
    for (size_t i = 0; i < root->children.len; ++i) {
        GroveAst *use = root->children.items[i];
        if (!use || use->kind != AST_USE || !use->extra.data) continue;
        char *name = grove_str_to_c(&c->arena, use->name);
        char *path = grove_str_to_c(&c->arena, use->extra);
        fputs("import\texplicit\t", stdout);
        grove_import_raw_text(name);
        fputc('\t', stdout);
        grove_import_raw_text(path);
        fputc('\n', stdout);
    }
}

/* Formatter implementation module. */
#include "fmt_internal.h"

bool grove_fmt_format_source_file(GroveCompiler *compiler, const char *path) {
    GroveSource source = {0};
    if (!grove_source_read(path, &source)) { fprintf(stderr, "grove: cannot read %s\n", path); return false; }
    size_t output_len = 0;
    char *output = grove_fmt_format_text(source.text, source.len, &output_len);
    if (!output) { grove_source_free(&source); return false; }
    bool changed = output_len != source.len || memcmp(output, source.text, output_len) != 0;
    bool ok = !changed || grove_fs_write_text(path, output);
    if (compiler->cfg.verbose || changed) {
        fputs(compiler->cfg.color ? "\033[1;32mformatted\033[0m " : "formatted ", stdout);
        printf("%s\n", path);
    }
    free(output);
    grove_source_free(&source);
    return ok;
}

int grove_format_path(GroveCompiler *compiler, const char *path) {
    GroveVec files = {0};
    if (grove_path_has_extension(path, ".gv")) grove_vec_push(&files, strdup(path));
    else grove_fs_collect_files_with_extension(path, ".gv", &files);
    bool ok = true;
    for (size_t i = 0; i < files.len; ++i) {
        ok = grove_fmt_format_source_file(compiler, files.items[i]) && ok;
        free(files.items[i]);
    }
    grove_vec_free(&files);
    if (ok && !compiler->cfg.verbose) {
        fputs(compiler->cfg.color ? "\033[1;95mfmt\033[0m completed\n" : "fmt completed\n", stdout);
    }
    return ok ? 0 : 1;
}

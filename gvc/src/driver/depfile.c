#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "driver_internal.h"
#include <grove/driver/depfile.h>

#include <fcntl.h>

static bool depfile_seen_path(const GroveVec *paths, const char *path) {
    for (size_t i = 0; i < paths->len; ++i) {
        const char *previous = paths->items[i];
        if (previous && strcmp(previous, path) == 0) return true;
    }
    return false;
}

static bool depfile_write_hex(FILE *out, const unsigned char *bytes, size_t len) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; ++i) {
        if (fputc(hex[bytes[i] >> 4], out) == EOF ||
            fputc(hex[bytes[i] & 15], out) == EOF) return false;
    }
    return fputc('\n', out) != EOF;
}

static bool depfile_write_error(GroveCompiler *compiler, const char *detail) {
    grove_diag(compiler, GROVE_DIAG_ERROR, "E542", (GroveSpan){0},
               "cannot write dependency file", "%s", detail ? detail : "unknown depfile error");
    return false;
}

bool grove_driver_write_depfile(GroveCompiler *compiler) {
    if (!compiler || !compiler->cfg.depfile_path || !*compiler->cfg.depfile_path) return true;

    const char *path = compiler->cfg.depfile_path;
    size_t temporary_len = strlen(path) + 64;
    char *temporary = malloc(temporary_len);
    if (!temporary) abort();
    snprintf(temporary, temporary_len, "%s.tmp.%ld", path, (long)getpid());

    int descriptor = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (descriptor < 0) {
        free(temporary);
        return depfile_write_error(compiler, strerror(errno));
    }
    FILE *out = fdopen(descriptor, "wb");
    if (!out) {
        int saved = errno;
        close(descriptor);
        unlink(temporary);
        free(temporary);
        return depfile_write_error(compiler, strerror(saved));
    }

    bool ok = fputs("gvc-depfile-v1\n", out) >= 0;
    GroveVec seen = {0};
    for (size_t i = 0; ok && i < compiler->sources.len; ++i) {
        GroveSource *source = compiler->sources.items[i];
        if (!source || !source->path) continue;
        char *canonical = realpath(source->path, NULL);
        const char *resolved = canonical ? canonical : source->path;
        if (!depfile_seen_path(&seen, resolved)) {
            grove_vec_push(&seen, strdup(resolved));
            ok = fputs("path ", out) >= 0 &&
                 depfile_write_hex(out, (const unsigned char *)resolved, strlen(resolved));
        }
        free(canonical);
    }
    for (size_t i = 0; i < seen.len; ++i) free(seen.items[i]);
    grove_vec_free(&seen);

    if (!ok || fflush(out) != 0 || fsync(descriptor) != 0) {
        int saved = errno;
        fclose(out);
        unlink(temporary);
        free(temporary);
        return depfile_write_error(compiler, strerror(saved));
    }
    if (fclose(out) != 0) {
        int saved = errno;
        unlink(temporary);
        free(temporary);
        return depfile_write_error(compiler, strerror(saved));
    }
    if (rename(temporary, path) == 0) {
        free(temporary);
        return true;
    }
    int saved = errno;
    unlink(temporary);
    free(temporary);
    return depfile_write_error(compiler, strerror(saved));
}

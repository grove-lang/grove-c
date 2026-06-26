/* Internal Grove CLI module. See grove/src/cli/README.md. */
#include "cli_internal.h"

void pretty_color(bool enabled, const char *style) {
    if (enabled) fputs(style, stdout);
}

void pretty_reset(bool enabled) {
    if (enabled) fputs("\033[0m", stdout);
}

char *protocol_unescape(const char *text) {
    size_t n = strlen(text);
    char *out = malloc(n + 1);
    if (!out) abort();
    size_t at = 0;
    for (size_t i = 0; i < n; ++i) {
        if (text[i] != '\\' || i + 1 >= n) { out[at++] = text[i]; continue; }
        char next = text[++i];
        switch (next) {
            case 'n': out[at++] = '\n'; break;
            case 'r': out[at++] = '\r'; break;
            case 't': out[at++] = '\t'; break;
            case '\\': out[at++] = '\\'; break;
            case 'x':
                if (i + 2 < n && isxdigit((unsigned char)text[i + 1]) &&
                    isxdigit((unsigned char)text[i + 2])) {
                    char digits[3] = { text[i + 1], text[i + 2], 0 };
                    out[at++] = (char)strtoul(digits, NULL, 16);
                    i += 2;
                } else out[at++] = 'x';
                break;
            default: out[at++] = next; break;
        }
    }
    out[at] = 0;
    return out;
}

const char *pretty_token_style(const char *klass) {
    if (strcmp(klass, "keyword") == 0) return "\033[1;33m";
    if (strcmp(klass, "ident") == 0) return "\033[1;36m";
    if (strcmp(klass, "number") == 0) return "\033[1;35m";
    if (strcmp(klass, "string") == 0) return "\033[1;32m";
    if (strcmp(klass, "operator") == 0) return "\033[1;31m";
    return "\033[1;34m";
}

int split_protocol_fields(char *line, char **fields, int max_fields) {
    int count = 0;
    char *at = line;
    while (at && count < max_fields) {
        fields[count++] = at;
        char *tab = strchr(at, '\t');
        if (!tab) break;
        *tab = 0;
        at = tab + 1;
    }
    return count;
}

void pretty_print_tokens(const char *path, const char *raw, bool color) {
    pretty_color(color, "\033[1;95m"); fputs("tokens", stdout); pretty_reset(color);
    fputc(' ', stdout); pretty_color(color, "\033[1;37m"); fputs(path, stdout); pretty_reset(color);
    fputs("\n\n", stdout);
    char *copy = strdup(raw ? raw : "");
    if (!copy) abort();
    char *cursor = copy;
    char *line;
    while ((line = strsep(&cursor, "\n")) != NULL) {
        if (!*line) continue;
        char *f[6] = {0};
        if (split_protocol_fields(line, f, 6) != 6 || strcmp(f[0], "token") != 0) continue;
        char *text = protocol_unescape(f[5]);
        pretty_color(color, "\033[2;37m"); printf("%4s:%-3s", f[1], f[2]); pretty_reset(color);
        fputs("  ", stdout);
        pretty_color(color, pretty_token_style(f[3])); printf("%-10s", f[3]); pretty_reset(color);
        fputs("  ", stdout);
        pretty_color(color, "\033[1;37m"); fputs(text, stdout); pretty_reset(color);
        fputc('\n', stdout);
        free(text);
    }
    free(copy);
}

static void pretty_print_tree(const char *title, const char *path, const char *raw, bool color) {
    pretty_color(color, "\033[1;95m"); fputs(title, stdout); pretty_reset(color);
    fputc(' ', stdout); pretty_color(color, "\033[1;37m"); fputs(path, stdout); pretty_reset(color);
    fputs("\n\n", stdout);
    char *copy = strdup(raw ? raw : "");
    if (!copy) abort();
    char *cursor = copy;
    char *line;
    while ((line = strsep(&cursor, "\n")) != NULL) {
        if (!*line) continue;
        char *f[4] = {0};
        if (split_protocol_fields(line, f, 4) != 4 || strcmp(f[0], "node") != 0) continue;
        unsigned long depth = strtoul(f[1], NULL, 10);
        char *detail = protocol_unescape(f[3]);
        for (unsigned long i = 0; i < depth; ++i) fputs("  ", stdout);
        pretty_color(color, "\033[1;36m"); fputs(f[2], stdout); pretty_reset(color);
        if (*detail) { fputc(' ', stdout); pretty_color(color, "\033[1;37m"); fputs(detail, stdout); pretty_reset(color); }
        fputc('\n', stdout);
        free(detail);
    }
    free(copy);
}

void pretty_print_ast(const char *path, const char *raw, bool color) {
    pretty_print_tree("ast", path, raw, color);
}

void pretty_print_macros(const char *path, const char *raw, bool color) {
    pretty_print_tree("macros", path, raw, color);
}

void pretty_print_imports(const char *path, const char *raw, bool color) {
    pretty_color(color, "\033[1;95m"); fputs("imports", stdout); pretty_reset(color);
    fputc(' ', stdout); pretty_color(color, "\033[1;37m"); fputs(path, stdout); pretty_reset(color);
    fputs("\n\n", stdout);
    char *copy = strdup(raw ? raw : "");
    if (!copy) abort();
    char *cursor = copy;
    char *line;
    while ((line = strsep(&cursor, "\n")) != NULL) {
        if (!*line) continue;
        char *f[4] = {0};
        int count = split_protocol_fields(line, f, 4);
        if (count == 2 && strcmp(f[0], "source") == 0) {
            char *source = protocol_unescape(f[1]);
            pretty_color(color, "\033[1;33m"); fputs("source", stdout); pretty_reset(color);
            printf(": %s\n", source);
            free(source);
        } else if (count == 4 && strcmp(f[0], "import") == 0) {
            char *name = protocol_unescape(f[2]);
            char *location = protocol_unescape(f[3]);
            fputs("  ", stdout); pretty_color(color, "\033[1;33m"); fputs(f[1], stdout); pretty_reset(color);
            fputs("  ", stdout); pretty_color(color, "\033[1;36m"); fputs(name, stdout); pretty_reset(color);
            fputs(" -> ", stdout); pretty_color(color, "\033[1;35m"); fputs(location, stdout); pretty_reset(color);
            fputc('\n', stdout);
            free(name); free(location);
        }
    }
    free(copy);
}

int invoke_gvc_capture(const char *mode, int argc, char **argv, const char *input, char **captured) {
    *captured = NULL;
    char *gvc = find_gvc();
    if (!gvc) {
        fputs("grove: gvc was not found; install the matching runtime or set GROVE_GVC\\n", stderr);
        return 2;
    }

    size_t cap = (size_t)argc + 6;
    char **call = calloc(cap, sizeof(*call));
    if (!call) abort();
    size_t at = 0;
    call[at++] = gvc;
    call[at++] = (char *)mode;
    if (input) call[at++] = (char *)input;
    for (int i = 0; i < argc; ++i) call[at++] = argv[i];
    call[at] = NULL;

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        fprintf(stderr, "grove: cannot create dump pipe: %s\\n", strerror(errno));
        free(call); free(gvc); return 127;
    }
    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "grove: fork failed: %s\\n", strerror(errno));
        close(pipefd[0]); close(pipefd[1]); free(call); free(gvc); return 127;
    }
    if (pid == 0) {
        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0) _exit(127);
        close(pipefd[1]);
        execv(gvc, call);
        fprintf(stderr, "grove: cannot execute %s: %s\\n", gvc, strerror(errno));
        _exit(127);
    }
    close(pipefd[1]);
    size_t len = 0, size = 4096;
    char *out = malloc(size);
    if (!out) abort();
    for (;;) {
        if (len + 2048 + 1 > size) {
            size *= 2;
            char *next = realloc(out, size);
            if (!next) abort();
            out = next;
        }
        ssize_t got = read(pipefd[0], out + len, size - len - 1);
        if (got == 0) break;
        if (got < 0) {
            if (errno == EINTR) continue;
            free(out);
            out = NULL;
            break;
        }
        len += (size_t)got;
    }
    close(pipefd[0]);
    int status = 1;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) { status = 1; break; }
    }
    free(call);
    free(gvc);
    if (!out) return 127;
    out[len] = 0;
    *captured = out;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

int command_inspect_frontend(const char *command, int argc, char **argv) {
    if (!argc || !ends_with(argv[0], ".gv")) { die_usage("tokens, ast, macros, imports, and ir require a .gv source file"); return 2; }
    const char *input = argv[0];
    if (strcmp(command, "ir") == 0)
        return invoke_gvc("ir", argc - 1, argv + 1, input, NULL);
    char *raw = NULL;
    int rc = invoke_gvc_capture(command, argc - 1, argv + 1, input, &raw);
    if (rc == 0) {
        bool color = !has_option(argc - 1, argv + 1, "--no-color", "--no-color");
        if (strcmp(command, "tokens") == 0) pretty_print_tokens(input, raw, color);
        else if (strcmp(command, "ast") == 0) pretty_print_ast(input, raw, color);
        else if (strcmp(command, "macros") == 0) pretty_print_macros(input, raw, color);
        else pretty_print_imports(input, raw, color);
    }
    free(raw);
    return rc;
}

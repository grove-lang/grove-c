#define _POSIX_C_SOURCE 200809L
#include <grove/toolchain/target.h>
#include <grove/support/path.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *target_errorf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    int length = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (length < 0) abort();
    char *message = malloc((size_t)length + 1);
    if (!message) abort();
    vsnprintf(message, (size_t)length + 1, format, args);
    va_end(args);
    return message;
}

static char *trim(char *text) {
    while (*text && isspace((unsigned char)*text)) text++;
    char *end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1])) *--end = '\0';
    return text;
}

static bool parse_value(char *text, char **out) {
    *out = NULL;
    char *value = trim(text);
    if (!*value) return false;
    if (*value == '"') {
        value++;
        char *end = value;
        bool escaped = false;
        while (*end) {
            if (!escaped && *end == '"') break;
            escaped = !escaped && *end == '\\';
            if (*end != '\\') escaped = false;
            end++;
        }
        if (*end != '"') return false;
        *end++ = '\0';
        if (*trim(end)) return false;
    } else {
        char *comment = strchr(value, '#');
        if (comment) *comment = '\0';
        value = trim(value);
        if (!*value || strpbrk(value, " \t\r\n")) return false;
    }
    *out = strdup(value);
    if (!*out) abort();
    return true;
}

static bool assign_once(char **slot, const char *value) {
    if (*slot) return false;
    *slot = strdup(value);
    if (!*slot) abort();
    return true;
}

static void free_string_vec(GroveVec *items) {
    for (size_t index = 0; index < items->len; ++index) free(items->items[index]);
    grove_vec_free(items);
}

void grove_target_spec_init(GroveTargetSpec *spec) {
    if (spec) *spec = (GroveTargetSpec){0};
}

void grove_target_spec_dispose(GroveTargetSpec *spec) {
    if (!spec) return;
    free(spec->root);
    free(spec->manifest_path);
    free(spec->triple);
    free(spec->assembler);
    free(spec->linker);
    free(spec->crt_start);
    free(spec->entry);
    free(spec->dynamic_linker);
    free_string_vec(&spec->assembler_args);
    free_string_vec(&spec->linker_args);
    free_string_vec(&spec->runtime_inputs);
    free_string_vec(&spec->libraries);
    *spec = (GroveTargetSpec){0};
}

static bool parse_assignment(GroveTargetSpec *spec, char *line, char **error) {
    char *text = trim(line);
    if (!*text || *text == '#') return true;
    char *equals = strchr(text, '=');
    if (!equals) { *error = target_errorf("expected key = value"); return false; }
    *equals = '\0';
    char *key = trim(text);
    char *raw_value = equals + 1;
    char *value = NULL;
    if (!parse_value(raw_value, &value)) {
        *error = target_errorf("invalid value for '%s'", key);
        return false;
    }

    bool ok = true;
    if (strcmp(key, "format") == 0) {
        if (spec->format_seen) {
            *error = target_errorf("duplicate target manifest format");
            ok = false;
        } else if (strcmp(value, "1") != 0) {
            *error = target_errorf("unsupported target manifest format '%s'", value);
            ok = false;
        } else {
            spec->format_seen = true;
        }
    } else if (strcmp(key, "triple") == 0) ok = assign_once(&spec->triple, value);
    else if (strcmp(key, "assembler") == 0) ok = assign_once(&spec->assembler, value);
    else if (strcmp(key, "assembler-arg") == 0) grove_vec_push(&spec->assembler_args, value), value = NULL;
    else if (strcmp(key, "linker") == 0) ok = assign_once(&spec->linker, value);
    else if (strcmp(key, "linker-arg") == 0) grove_vec_push(&spec->linker_args, value), value = NULL;
    else if (strcmp(key, "crt-start") == 0) ok = assign_once(&spec->crt_start, value);
    else if (strcmp(key, "runtime-input") == 0) grove_vec_push(&spec->runtime_inputs, value), value = NULL;
    else if (strcmp(key, "entry") == 0) ok = assign_once(&spec->entry, value);
    else if (strcmp(key, "dynamic-linker") == 0) ok = assign_once(&spec->dynamic_linker, value);
    else if (strcmp(key, "library") == 0) grove_vec_push(&spec->libraries, value), value = NULL;
    else { *error = target_errorf("unknown target manifest key '%s'", key); ok = false; }

    if (!ok && !*error) *error = target_errorf("duplicate or invalid target manifest key '%s'", key);
    free(value);
    return ok;
}

bool grove_target_spec_load(GroveTargetSpec *spec,
                            const char *target_root,
                            const char *expected_triple,
                            char **error_message) {
    if (error_message) *error_message = NULL;
    if (!spec || !target_root || !*target_root) {
        if (error_message) *error_message = target_errorf("target root is missing");
        return false;
    }

    GroveTargetSpec next;
    grove_target_spec_init(&next);
    next.root = strdup(target_root);
    if (!next.root) abort();
    next.manifest_path = grove_path_join2(target_root, "TARGET.conf");
    FILE *file = fopen(next.manifest_path, "rb");
    if (!file) {
        if (error_message) *error_message = target_errorf("cannot read target manifest: %s", next.manifest_path);
        grove_target_spec_dispose(&next);
        return false;
    }

    char line[4096];
    size_t line_number = 0;
    char *parse_error = NULL;
    while (fgets(line, sizeof(line), file)) {
        line_number++;
        if (strchr(line, '\n') == NULL && !feof(file)) {
            parse_error = target_errorf("line %zu exceeds 4095 bytes", line_number);
            break;
        }
        if (!parse_assignment(&next, line, &parse_error)) {
            char *detail = target_errorf("%s:%zu: %s", next.manifest_path, line_number,
                                         parse_error ? parse_error : "invalid assignment");
            free(parse_error);
            parse_error = detail;
            break;
        }
    }
    fclose(file);
    if (parse_error) {
        if (error_message) *error_message = parse_error; else free(parse_error);
        grove_target_spec_dispose(&next);
        return false;
    }

    if (!next.format_seen || !next.triple || !next.assembler || !next.linker ||
        !next.crt_start || !next.entry || !next.dynamic_linker) {
        if (error_message) *error_message = target_errorf("%s must declare format, triple, assembler, linker, crt-start, entry, and dynamic-linker", next.manifest_path);
        grove_target_spec_dispose(&next);
        return false;
    }
    if (expected_triple && *expected_triple && strcmp(next.triple, expected_triple) != 0) {
        if (error_message) *error_message = target_errorf("target manifest %s declares %s, but selected toolchain targets %s",
                                                           next.manifest_path, next.triple, expected_triple);
        grove_target_spec_dispose(&next);
        return false;
    }

    char *start = grove_path_join2(target_root, next.crt_start);
    free(next.crt_start);
    next.crt_start = start;
    for (size_t index = 0; index < next.runtime_inputs.len; ++index) {
        char *relative = next.runtime_inputs.items[index];
        char *resolved = grove_path_join2(target_root, relative);
        free(relative);
        next.runtime_inputs.items[index] = resolved;
    }
    grove_target_spec_dispose(spec);
    *spec = next;
    return true;
}

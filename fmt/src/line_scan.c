/* Formatter implementation module. */
#include "fmt_internal.h"

bool grove_fmt_scan_line_braces(const char *line, size_t length, bool *block_comment, int *depth) {
    bool in_string = false;
    bool escaped = false;
    for (size_t i = 0; i < length; ++i) {
        char current = line[i];
        char next = i + 1 < length ? line[i + 1] : 0;
        if (*block_comment) {
            if (current == '*' && next == '/') { *block_comment = false; ++i; }
            continue;
        }
        if (in_string) {
            if (!escaped && current == '"') in_string = false;
            escaped = !escaped && current == '\\';
            if (current != '\\') escaped = false;
            continue;
        }
        if (current == '/' && next == '/') break;
        if (current == '/' && next == '*') { *block_comment = true; ++i; continue; }
        if (current == '"') { in_string = true; continue; }
        if (current == '{') ++*depth;
        else if (current == '}' && *depth > 0) --*depth;
    }
    return true;
}

int grove_fmt_leading_close_braces(const char *line, size_t length) {
    size_t index = 0;
    while (index < length && (line[index] == ' ' || line[index] == '\t')) ++index;
    int count = 0;
    while (index < length && line[index] == '}') {
        ++count; ++index;
        while (index < length && (line[index] == ' ' || line[index] == '\t')) ++index;
    }
    return count;
}

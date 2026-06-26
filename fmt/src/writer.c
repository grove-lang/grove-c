/* Formatter implementation module. */
#include "fmt_internal.h"

void writer_init(GroveFmtWriter *writer, size_t capacity) {
    writer->cap = capacity ? capacity : 256;
    writer->data = malloc(writer->cap);
    if (!writer->data) abort();
    writer->len = 0;
    writer->indent = 0;
    writer->line_start = true;
}

void writer_dispose(GroveFmtWriter *writer) {
    free(writer->data);
    *writer = (GroveFmtWriter){0};
}

void writer_reserve(GroveFmtWriter *writer, size_t additional) {
    if (writer->len + additional + 1 <= writer->cap) return;
    size_t cap = writer->cap;
    while (writer->len + additional + 1 > cap) cap *= 2;
    char *next = realloc(writer->data, cap);
    if (!next) abort();
    writer->data = next;
    writer->cap = cap;
}

void writer_indent(GroveFmtWriter *writer) {
    if (!writer->line_start) return;
    writer_reserve(writer, (size_t)writer->indent * 4);
    for (int i = 0; i < writer->indent; ++i) {
        memcpy(writer->data + writer->len, "    ", 4);
        writer->len += 4;
    }
    writer->line_start = false;
}

void writer_text(GroveFmtWriter *writer, const char *text, size_t len) {
    if (!len) return;
    writer_indent(writer);
    writer_reserve(writer, len);
    memcpy(writer->data + writer->len, text, len);
    writer->len += len;
}

void writer_char(GroveFmtWriter *writer, char ch) { writer_text(writer, &ch, 1); }

void writer_trim_space(GroveFmtWriter *writer) {
    while (writer->len && (writer->data[writer->len - 1] == ' ' || writer->data[writer->len - 1] == '\t')) --writer->len;
}

void writer_space(GroveFmtWriter *writer) {
    if (writer->line_start || !writer->len) return;
    if (writer->data[writer->len - 1] != ' ' && writer->data[writer->len - 1] != '\n') writer_char(writer, ' ');
}

void writer_newline(GroveFmtWriter *writer) {
    writer_trim_space(writer);
    if (writer->line_start) return;
    writer_reserve(writer, 1);
    writer->data[writer->len++] = '\n';
    writer->line_start = true;
}

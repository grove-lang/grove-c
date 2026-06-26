#define _POSIX_C_SOURCE 200809L
#include "json.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void json_push(GroveJsonDoc *doc, GroveJsonType type, int start, int parent) {
    if (doc->len == doc->cap) {
        size_t cap = doc->cap ? doc->cap * 2 : 128;
        GroveJsonToken *next = realloc(doc->tokens, cap * sizeof(*next));
        if (!next) abort();
        doc->tokens = next;
        doc->cap = cap;
    }
    doc->tokens[doc->len++] = (GroveJsonToken){ .type = type, .start = start, .end = -1, .parent = parent };
}

static int json_hex(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

static bool json_string_end(const char *s, size_t len, size_t *at) {
    size_t i = *at + 1;
    while (i < len) {
        unsigned char ch = (unsigned char)s[i++];
        if (ch == '"') { *at = i; return true; }
        if (ch < 0x20) return false;
        if (ch == '\\') {
            if (i >= len) return false;
            char esc = s[i++];
            if (esc == 'u') {
                for (int j = 0; j < 4; ++j) if (i >= len || json_hex(s[i++]) < 0) return false;
            } else if (!strchr("\\\"/bfnrt", esc)) return false;
        }
    }
    return false;
}

bool grove_json_parse(GroveJsonDoc *doc, const char *text, size_t len) {
    if (!doc || !text) return false;
    grove_json_dispose(doc);
    doc->text = text;
    int stack[512];
    int top = -1;
    size_t i = 0;
    while (i < len) {
        unsigned char ch = (unsigned char)text[i];
        if (isspace(ch)) { ++i; continue; }
        int parent = top >= 0 ? stack[top] : -1;
        if (ch == '{' || ch == '[') {
            json_push(doc, ch == '{' ? GROVE_JSON_OBJECT : GROVE_JSON_ARRAY, (int)i, parent);
            int current = (int)doc->len - 1;
            if (parent >= 0) doc->tokens[parent].size++;
            if (++top >= (int)(sizeof(stack) / sizeof(stack[0]))) return false;
            stack[top] = current;
            ++i;
            continue;
        }
        if (ch == '}' || ch == ']') {
            if (top < 0) return false;
            GroveJsonToken *open = &doc->tokens[stack[top]];
            if ((ch == '}' && open->type != GROVE_JSON_OBJECT) || (ch == ']' && open->type != GROVE_JSON_ARRAY)) return false;
            open->end = (int)i + 1;
            --top;
            ++i;
            continue;
        }
        if (ch == '"') {
            size_t begin = i;
            if (!json_string_end(text, len, &i)) return false;
            json_push(doc, GROVE_JSON_STRING, (int)begin + 1, parent);
            doc->tokens[doc->len - 1].end = (int)i - 1;
            if (parent >= 0) doc->tokens[parent].size++;
            continue;
        }
        if (ch == ':' || ch == ',') { ++i; continue; }
        if (ch == '-' || isdigit(ch) || ch == 't' || ch == 'f' || ch == 'n') {
            size_t begin = i;
            while (i < len && !isspace((unsigned char)text[i]) && !strchr("{}[]:,", text[i])) ++i;
            if (begin == i) return false;
            json_push(doc, GROVE_JSON_PRIMITIVE, (int)begin, parent);
            doc->tokens[doc->len - 1].end = (int)i;
            if (parent >= 0) doc->tokens[parent].size++;
            continue;
        }
        return false;
    }
    if (top >= 0 || doc->len == 0) { grove_json_dispose(doc); return false; }
    return true;
}

void grove_json_dispose(GroveJsonDoc *doc) {
    if (!doc) return;
    free(doc->tokens);
    *doc = (GroveJsonDoc){0};
}

int grove_json_root(const GroveJsonDoc *doc) { return doc && doc->len ? 0 : -1; }

int grove_json_skip(const GroveJsonDoc *doc, int index) {
    if (!doc || index < 0 || (size_t)index >= doc->len) return index + 1;
    int end = index + 1;
    while ((size_t)end < doc->len && doc->tokens[end].parent >= index) ++end;
    return end;
}

bool grove_json_token_eq(const GroveJsonDoc *doc, int token, const char *text) {
    if (!doc || !text || token < 0 || (size_t)token >= doc->len) return false;
    const GroveJsonToken *t = &doc->tokens[token];
    size_t n = strlen(text);
    return (size_t)(t->end - t->start) == n && memcmp(doc->text + t->start, text, n) == 0;
}

int grove_json_object_get(const GroveJsonDoc *doc, int object, const char *key) {
    if (!doc || object < 0 || (size_t)object >= doc->len || doc->tokens[object].type != GROVE_JSON_OBJECT) return -1;
    int i = object + 1;
    while ((size_t)i < doc->len && doc->tokens[i].parent >= object) {
        if (doc->tokens[i].parent == object && doc->tokens[i].type == GROVE_JSON_STRING) {
            int value = i + 1;
            if ((size_t)value >= doc->len || doc->tokens[value].parent != object) return -1;
            if (grove_json_token_eq(doc, i, key)) return value;
            i = grove_json_skip(doc, value);
        } else {
            i = grove_json_skip(doc, i);
        }
    }
    return -1;
}

size_t grove_json_array_len(const GroveJsonDoc *doc, int array) {
    if (!doc || array < 0 || (size_t)array >= doc->len || doc->tokens[array].type != GROVE_JSON_ARRAY) return 0;
    size_t len = 0;
    for (int i = array + 1; (size_t)i < doc->len && doc->tokens[i].parent >= array; i = grove_json_skip(doc, i)) {
        if (doc->tokens[i].parent == array) ++len;
    }
    return len;
}

int grove_json_array_get(const GroveJsonDoc *doc, int array, size_t wanted) {
    if (!doc || array < 0 || (size_t)array >= doc->len || doc->tokens[array].type != GROVE_JSON_ARRAY) return -1;
    size_t current = 0;
    for (int i = array + 1; (size_t)i < doc->len && doc->tokens[i].parent >= array; i = grove_json_skip(doc, i)) {
        if (doc->tokens[i].parent != array) continue;
        if (current++ == wanted) return i;
    }
    return -1;
}

char *grove_json_raw_dup(const GroveJsonDoc *doc, int token) {
    if (!doc || token < 0 || (size_t)token >= doc->len) return NULL;
    const GroveJsonToken *t = &doc->tokens[token];
    size_t n = (size_t)(t->end - t->start);
    char *out = malloc(n + 1);
    if (!out) return NULL;
    memcpy(out, doc->text + t->start, n);
    out[n] = 0;
    return out;
}

static void json_utf8(char **out, uint32_t cp) {
    char *p = *out;
    if (cp <= 0x7f) *p++ = (char)cp;
    else if (cp <= 0x7ff) { *p++ = (char)(0xc0 | (cp >> 6)); *p++ = (char)(0x80 | (cp & 0x3f)); }
    else if (cp <= 0xffff) { *p++ = (char)(0xe0 | (cp >> 12)); *p++ = (char)(0x80 | ((cp >> 6) & 0x3f)); *p++ = (char)(0x80 | (cp & 0x3f)); }
    else { *p++ = (char)(0xf0 | (cp >> 18)); *p++ = (char)(0x80 | ((cp >> 12) & 0x3f)); *p++ = (char)(0x80 | ((cp >> 6) & 0x3f)); *p++ = (char)(0x80 | (cp & 0x3f)); }
    *out = p;
}

char *grove_json_string_dup(const GroveJsonDoc *doc, int token) {
    if (!doc || token < 0 || (size_t)token >= doc->len || doc->tokens[token].type != GROVE_JSON_STRING) return NULL;
    const GroveJsonToken *t = &doc->tokens[token];
    size_t n = (size_t)(t->end - t->start);
    char *out = malloc(n * 3 + 1);
    if (!out) return NULL;
    char *w = out;
    for (int i = t->start; i < t->end; ++i) {
        char ch = doc->text[i];
        if (ch != '\\') { *w++ = ch; continue; }
        if (++i >= t->end) { free(out); return NULL; }
        switch (doc->text[i]) {
            case '"': *w++ = '"'; break; case '\\': *w++ = '\\'; break; case '/': *w++ = '/'; break;
            case 'b': *w++ = '\b'; break; case 'f': *w++ = '\f'; break; case 'n': *w++ = '\n'; break;
            case 'r': *w++ = '\r'; break; case 't': *w++ = '\t'; break;
            case 'u': {
                if (i + 4 >= t->end) { free(out); return NULL; }
                uint32_t cp = 0;
                for (int j = 0; j < 4; ++j) { int v = json_hex(doc->text[++i]); if (v < 0) { free(out); return NULL; } cp = (cp << 4) | (uint32_t)v; }
                if (cp >= 0xd800 && cp <= 0xdbff && i + 6 < t->end && doc->text[i + 1] == '\\' && doc->text[i + 2] == 'u') {
                    uint32_t low = 0; bool valid = true;
                    for (int j = 0; j < 4; ++j) { int v = json_hex(doc->text[i + 3 + j]); if (v < 0) { valid = false; break; } low = (low << 4) | (uint32_t)v; }
                    if (valid && low >= 0xdc00 && low <= 0xdfff) { cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00); i += 6; }
                }
                json_utf8(&w, cp);
                break;
            }
            default: free(out); return NULL;
        }
    }
    *w = 0;
    return out;
}

bool grove_json_i64(const GroveJsonDoc *doc, int token, int64_t *out) {
    if (!out) return false;
    char *raw = grove_json_raw_dup(doc, token);
    if (!raw) return false;
    char *end = NULL;
    long long value = strtoll(raw, &end, 10);
    bool ok = end && *end == 0;
    free(raw);
    if (ok) *out = value;
    return ok;
}

bool grove_json_bool(const GroveJsonDoc *doc, int token, bool *out) {
    if (!out) return false;
    if (grove_json_token_eq(doc, token, "true")) { *out = true; return true; }
    if (grove_json_token_eq(doc, token, "false")) { *out = false; return true; }
    return false;
}

void grove_json_out_init(GroveJsonOut *out) { if (out) *out = (GroveJsonOut){0}; }
void grove_json_out_dispose(GroveJsonOut *out) { if (!out) return; free(out->data); *out = (GroveJsonOut){0}; }
void grove_json_out_reserve(GroveJsonOut *out, size_t need) {
    if (out->cap >= need) return;
    size_t cap = out->cap ? out->cap : 256;
    while (cap < need) cap *= 2;
    char *next = realloc(out->data, cap);
    if (!next) abort();
    out->data = next; out->cap = cap;
}
void grove_json_out_putn(GroveJsonOut *out, const char *text, size_t len) { grove_json_out_reserve(out, out->len + len + 1); memcpy(out->data + out->len, text, len); out->len += len; out->data[out->len] = 0; }
void grove_json_out_puts(GroveJsonOut *out, const char *text) { grove_json_out_putn(out, text, strlen(text)); }
void grove_json_out_putc(GroveJsonOut *out, char ch) { grove_json_out_putn(out, &ch, 1); }
void grove_json_out_printf(GroveJsonOut *out, const char *fmt, ...) { va_list ap; va_start(ap, fmt); va_list copy; va_copy(copy, ap); int needed = vsnprintf(NULL, 0, fmt, copy); va_end(copy); if (needed > 0) { grove_json_out_reserve(out, out->len + (size_t)needed + 1); vsnprintf(out->data + out->len, out->cap - out->len, fmt, ap); out->len += (size_t)needed; } va_end(ap); }
void grove_json_out_string(GroveJsonOut *out, const char *text) {
    grove_json_out_putc(out, '"');
    for (const unsigned char *p = (const unsigned char *)(text ? text : ""); *p; ++p) {
        switch (*p) { case '"': grove_json_out_puts(out, "\\\""); break; case '\\': grove_json_out_puts(out, "\\\\"); break; case '\b': grove_json_out_puts(out, "\\b"); break; case '\f': grove_json_out_puts(out, "\\f"); break; case '\n': grove_json_out_puts(out, "\\n"); break; case '\r': grove_json_out_puts(out, "\\r"); break; case '\t': grove_json_out_puts(out, "\\t"); break; default: if (*p < 0x20) grove_json_out_printf(out, "\\u%04x", *p); else grove_json_out_putc(out, (char)*p); }
    }
    grove_json_out_putc(out, '"');
}
void grove_json_out_send(FILE *stream, const GroveJsonOut *out) { if (!stream || !out) return; fprintf(stream, "Content-Length: %zu\r\n\r\n", out->len); if (out->len) fwrite(out->data, 1, out->len, stream); fflush(stream); }

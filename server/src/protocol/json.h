#ifndef GROVE_SERVER_PROTOCOL_JSON_H
#define GROVE_SERVER_PROTOCOL_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum GroveJsonType {
    GROVE_JSON_UNDEFINED = 0,
    GROVE_JSON_OBJECT,
    GROVE_JSON_ARRAY,
    GROVE_JSON_STRING,
    GROVE_JSON_PRIMITIVE,
} GroveJsonType;

typedef struct GroveJsonToken {
    GroveJsonType type;
    int start;
    int end;
    int size;
    int parent;
} GroveJsonToken;

typedef struct GroveJsonDoc {
    const char *text;
    GroveJsonToken *tokens;
    size_t len;
    size_t cap;
} GroveJsonDoc;

typedef struct GroveJsonOut {
    char *data;
    size_t len;
    size_t cap;
} GroveJsonOut;

bool grove_json_parse(GroveJsonDoc *doc, const char *text, size_t len);
void grove_json_dispose(GroveJsonDoc *doc);
int grove_json_root(const GroveJsonDoc *doc);
int grove_json_object_get(const GroveJsonDoc *doc, int object, const char *key);
int grove_json_array_get(const GroveJsonDoc *doc, int array, size_t index);
size_t grove_json_array_len(const GroveJsonDoc *doc, int array);
int grove_json_skip(const GroveJsonDoc *doc, int index);
bool grove_json_token_eq(const GroveJsonDoc *doc, int token, const char *text);
char *grove_json_string_dup(const GroveJsonDoc *doc, int token);
char *grove_json_raw_dup(const GroveJsonDoc *doc, int token);
bool grove_json_i64(const GroveJsonDoc *doc, int token, int64_t *out);
bool grove_json_bool(const GroveJsonDoc *doc, int token, bool *out);

void grove_json_out_init(GroveJsonOut *out);
void grove_json_out_dispose(GroveJsonOut *out);
void grove_json_out_reserve(GroveJsonOut *out, size_t need);
void grove_json_out_putn(GroveJsonOut *out, const char *text, size_t len);
void grove_json_out_puts(GroveJsonOut *out, const char *text);
void grove_json_out_putc(GroveJsonOut *out, char ch);
void grove_json_out_printf(GroveJsonOut *out, const char *fmt, ...);
void grove_json_out_string(GroveJsonOut *out, const char *text);
void grove_json_out_send(FILE *stream, const GroveJsonOut *out);

#endif

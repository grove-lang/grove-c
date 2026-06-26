#include <grove/support/buffer.h>

#include <stdlib.h>
#include <string.h>

static void grove_buffer_reserve(GroveBuffer *buffer, size_t required) {
    if (required <= buffer->cap) return;
    size_t cap = buffer->cap ? buffer->cap : 64;
    while (cap < required) cap *= 2;
    char *data = realloc(buffer->data, cap);
    if (!data) abort();
    buffer->data = data;
    buffer->cap = cap;
}

void grove_buffer_init(GroveBuffer *buffer) {
    *buffer = (GroveBuffer){0};
}

void grove_buffer_free(GroveBuffer *buffer) {
    free(buffer->data);
    *buffer = (GroveBuffer){0};
}

void grove_buffer_append(GroveBuffer *buffer, const char *data, size_t length) {
    grove_buffer_reserve(buffer, buffer->len + length + 1);
    memcpy(buffer->data + buffer->len, data, length);
    buffer->len += length;
    buffer->data[buffer->len] = 0;
}

void grove_buffer_append_c(GroveBuffer *buffer, const char *text) {
    grove_buffer_append(buffer, text, strlen(text));
}

char *grove_buffer_take(GroveBuffer *buffer) {
    if (!buffer->data) {
        buffer->data = calloc(1, 1);
        if (!buffer->data) abort();
    }
    char *result = buffer->data;
    *buffer = (GroveBuffer){0};
    return result;
}

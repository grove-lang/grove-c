#ifndef GROVE_SUPPORT_BUFFER_H
#define GROVE_SUPPORT_BUFFER_H

#include <grove/base/types.h>

typedef struct GroveBuffer {
    char *data;
    size_t len;
    size_t cap;
} GroveBuffer;

void grove_buffer_init(GroveBuffer *buffer);
void grove_buffer_free(GroveBuffer *buffer);
void grove_buffer_append(GroveBuffer *buffer, const char *data, size_t length);
void grove_buffer_append_c(GroveBuffer *buffer, const char *text);
char *grove_buffer_take(GroveBuffer *buffer);

#endif

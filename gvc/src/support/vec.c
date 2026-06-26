#include <grove/support/vec.h>

#include <stdlib.h>

void grove_vec_push(GroveVec *vec, void *item) {
    if (vec->len == vec->cap) {
        size_t next = vec->cap ? vec->cap * 2 : 8;
        void **items = realloc(vec->items, next * sizeof(*items));
        if (!items) abort();
        vec->items = items;
        vec->cap = next;
    }
    vec->items[vec->len++] = item;
}

void grove_vec_free(GroveVec *vec) {
    free(vec->items);
    vec->items = NULL;
    vec->len = 0;
    vec->cap = 0;
}

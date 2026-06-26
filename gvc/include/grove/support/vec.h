#ifndef GROVE_SUPPORT_VEC_H
#define GROVE_SUPPORT_VEC_H

#include <grove/base/types.h>

typedef struct GroveVec {
    void **items;
    size_t len;
    size_t cap;
} GroveVec;

void grove_vec_push(GroveVec *vec, void *item);
void grove_vec_free(GroveVec *vec);

#endif

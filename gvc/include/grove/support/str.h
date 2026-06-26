#ifndef GROVE_SUPPORT_STR_H
#define GROVE_SUPPORT_STR_H

#include <grove/base/types.h>
#include <grove/support/arena.h>

typedef struct GroveStr {
    const char *data;
    size_t len;
} GroveStr;

GroveStr grove_str(const char *text);
bool grove_str_eq(GroveStr left, GroveStr right);
bool grove_str_eq_c(GroveStr left, const char *right);
char *grove_str_to_c(GroveArena *arena, GroveStr text);

#endif

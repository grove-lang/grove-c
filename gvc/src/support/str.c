#include <grove/support/str.h>

#include <string.h>

GroveStr grove_str(const char *text) {
    return (GroveStr){ text, text ? strlen(text) : 0 };
}

bool grove_str_eq(GroveStr left, GroveStr right) {
    return left.len == right.len && (!left.len || memcmp(left.data, right.data, left.len) == 0);
}

bool grove_str_eq_c(GroveStr left, const char *right) {
    return grove_str_eq(left, grove_str(right));
}

char *grove_str_to_c(GroveArena *arena, GroveStr text) {
    return grove_arena_strndup(arena, text.data, text.len);
}

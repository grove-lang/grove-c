#ifndef GROVE_BASE_MACROS_H
#define GROVE_BASE_MACROS_H

#include <assert.h>

#define GROVE_ARRAY_LEN(items) (sizeof(items) / sizeof((items)[0]))
#define GROVE_UNUSED(value) ((void)(value))
#define GROVE_ASSERT(condition) assert(condition)

#endif

#ifndef GROVE_SOURCE_LOCATION_H
#define GROVE_SOURCE_LOCATION_H

#include <grove/base/types.h>

typedef struct GroveLocation {
    unsigned line;
    unsigned column;
} GroveLocation;

#endif

#ifndef GROVE_FRONTEND_H
#define GROVE_FRONTEND_H

#include <stdbool.h>
#include <stddef.h>

int grove_frontend_main(int argc, char **argv);
int grove_frontend_format_path(const char *path, bool verbose);

#endif

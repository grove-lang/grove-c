#ifndef GROVE_SUPPORT_PATH_H
#define GROVE_SUPPORT_PATH_H

#include <grove/base/types.h>

char *grove_path_join2(const char *left, const char *right);
char *grove_path_replace_extension(const char *path, const char *extension);
char *grove_path_parent(const char *path);
const char *grove_path_base_name(const char *path);
bool grove_path_has_extension(const char *path, const char *extension);
char *grove_path_canonical_existing(const char *path);

#endif

#ifndef GROVE_TOOLCHAIN_INTERNAL_H
#define GROVE_TOOLCHAIN_INTERNAL_H

#include <grove/toolchain/toolchain.h>
#include <grove/support/path.h>

#include <stdbool.h>

char *grove_toolchain_trim(char *text);
char *grove_toolchain_unquote(char *value);
char *grove_toolchain_join_relative(const char *base, const char *value);
char *grove_toolchain_parent(const char *path);
bool grove_toolchain_file_readable(const char *path);
bool grove_toolchain_directory_readable(const char *path);
char *grove_toolchain_errorf(const char *format, ...);

char *grove_toolchain_find_runtime_from_ancestor(const char *hint);
char *grove_toolchain_find_runtime_from_executable(const char *argv0);
char *grove_toolchain_find_runtime_from_prefix(const char *argv0);
char *grove_toolchain_find_toolchain_for_target(const char *runtime_root, const char *target, char **error_message);

#endif

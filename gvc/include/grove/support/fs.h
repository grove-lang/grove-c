#ifndef GROVE_SUPPORT_FS_H
#define GROVE_SUPPORT_FS_H

#include <grove/base/types.h>
#include <grove/support/vec.h>

bool grove_fs_read_text(const char *path, char **out_text, size_t *out_length);
bool grove_fs_write_text(const char *path, const char *text);
bool grove_fs_mkdir_p(const char *path);
bool grove_fs_remove_tree(const char *path);
bool grove_fs_is_directory(const char *path);
bool grove_fs_collect_files_with_extension(const char *directory, const char *extension, GroveVec *out_files);

#endif

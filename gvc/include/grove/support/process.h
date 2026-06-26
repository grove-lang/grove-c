#ifndef GROVE_SUPPORT_PROCESS_H
#define GROVE_SUPPORT_PROCESS_H

#include <grove/base/types.h>
#include <grove/toolchain/target.h>

int grove_process_run(const char *program);
int grove_process_exec(char *const argv[]);
int grove_process_assemble(const GroveTargetSpec *target,
                           const char *assembly_path,
                           const char *object_path);
int grove_process_link(const GroveTargetSpec *target,
                       const char *object_path,
                       const char *output_path,
                       bool shared,
                       char *const *arguments,
                       size_t argument_count);

#endif

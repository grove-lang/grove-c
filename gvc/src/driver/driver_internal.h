#ifndef GROVE_DRIVER_INTERNAL_H
#define GROVE_DRIVER_INTERNAL_H

#include <grove/backend/backend.h>
#include <grove/diag/diag.h>
#include <grove/diag/render.h>
#include <grove/driver/artifact.h>
#include <grove/driver/compile.h>
#include <grove/driver/depfile.h>
#include <grove/driver/session.h>
#include <grove/driver/toolchain.h>
#include <grove/ir/builder.h>
#include <grove/ir/dump.h>
#include <grove/lower/lower.h>
#include <grove/module/module.h>
#include <grove/module/report.h>
#include <grove/parse/parser.h>
#include <grove/sema/sema.h>
#include <grove/source/file.h>
#include <grove/support/path.h>
#include <grove/support/process.h>
#include <grove/version.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

int grove_driver_run_artifact(const char *path);

#endif


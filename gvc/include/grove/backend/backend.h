#ifndef GROVE_BACKEND_BACKEND_H
#define GROVE_BACKEND_BACKEND_H

#include <grove/ir/ir.h>

typedef struct GroveCompiler GroveCompiler;

typedef enum GroveArtifactKind {
    GROVE_ARTIFACT_EXECUTABLE,
    GROVE_ARTIFACT_OBJECT,
    GROVE_ARTIFACT_LLVM_IR,
} GroveArtifactKind;

bool grove_backend_emit(GroveCompiler *compiler, const GroveIrModule *module);

#endif

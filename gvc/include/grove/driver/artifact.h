#ifndef GROVE_DRIVER_ARTIFACT_H
#define GROVE_DRIVER_ARTIFACT_H

#include <grove/backend/backend.h>

typedef struct GroveArtifact {
    GroveArtifactKind kind;
    char *path;
    bool temporary;
} GroveArtifact;

void grove_artifact_dispose(GroveArtifact *artifact);

#endif

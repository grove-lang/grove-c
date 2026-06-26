#include <grove/driver/artifact.h>

#include <stdlib.h>
#include <unistd.h>

void grove_artifact_dispose(GroveArtifact *artifact) {
    if (!artifact) return;
    if (artifact->temporary && artifact->path) unlink(artifact->path);
    free(artifact->path);
    *artifact = (GroveArtifact){0};
}

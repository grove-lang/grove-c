# Build entry points

`bootstrap` selects a CMake generator. `build-scripts/make` and
`build-scripts/ninja` configure isolated CMake build trees; `common` owns their
shared validation and command construction.

These programs build only. They do not install Grove, modify editor settings,
fetch network content, or invoke `sudo`. See [BUILDING.md](../BUILDING.md).

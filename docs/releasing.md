# Releasing Grove C

This document describes the source release process for maintainers.

## Prerequisites

A release tag must correspond to the version in `VERSION`, the heading in
`CHANGELOG.md`, and the `project(... VERSION ...)` declaration in
`CMakeLists.txt`. The tree must not contain generated `build/`, `.cache/`,
editor packaging output, or local release archives.

## Validate

```sh
./scripts/release-check
./ci/run
```

`release-check` verifies metadata and source-tree release constraints.
`ci/run` validates both supported CMake generators, the installed runtime, LSP
contracts, and the extension package.

## Build the source archive

```sh
./scripts/source-archive --version "$(cat VERSION)"
```

The archive includes the vendored static LLVM SDK and source-build scripts, so
it can be extracted and installed without fetching a compiler dependency. It
never includes local build outputs or a Git metadata directory.

## Publish

1. Create and push an annotated tag such as `v1.0.0-beta`.
2. Confirm the GitHub release workflow completes.
3. Attach the generated source archive and its checksum.
4. Use the matching changelog section as the release notes.
5. Verify the release archive by extracting it in a clean directory and running
   `./bootstrap --release` followed by `./install --prefix <temporary-prefix>`.

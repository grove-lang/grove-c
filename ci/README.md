# Continuous integration

`ci/` contains non-interactive repository contracts. It is separate from
maintainer scripts so a normal build or install never silently runs a broad
validation suite.

```text
build/       CMake generator builds
extension/   editor integration packaging
install/     isolated-prefix installation checks
lib/         shared CI helpers
lsp/         JSON-RPC and editor-analysis contracts
smoke/       public compiler behavior
verify/      repository, tree, ABI, and vendor contracts
run          local aggregate entry point
```

Run `./ci/run` for the complete suite. Individual contracts accept `--help`.

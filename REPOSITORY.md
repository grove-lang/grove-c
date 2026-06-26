# Grove C repository structure

Grove C is organized by executable and compiler boundary. A directory owns one
responsibility; a subsystem does not reach across another subsystem's internal
state merely because the code is nearby.

```text
.
├── gvc/                 raw compiler and compiler analysis library
├── grove/               direct-source frontend
├── fmt/                 standalone syntax formatter
├── server/              language-server endpoint
├── toolchain/           core library and selected toolchain profiles
├── targets/             target runtime, CRT, and linker declarations
├── extensions/          editor integrations
├── tests/               language and runtime regressions
├── ci/                  non-interactive repository contracts
├── build-scripts/       source-build entry points
├── scripts/             maintainer utilities
├── cmake/               shared CMake configuration modules
├── docs/                user and maintainer documentation
└── examples/            small complete programs
```

## Component boundaries

`gvc` owns source loading, parsing, module resolution, semantic analysis,
lowering, IR, target emission, and the raw compiler command line. `grove` owns
direct-source commands and delegates compilation to `gvc`; it does not
reimplement language semantics. `fmt` remains syntax-only so it can format
incomplete editor text. `server` owns JSON-RPC, document snapshots, workspace
indexing, and editor-facing analysis. The Visual Studio Code extension is a
client of `grove server --stdio`.

`toolchain/<profile>/core/` defines the selected core surface. `prelude.gv` is
the only implicit library boundary. `core/std/` contains explicit public
modules. Target ABI code belongs below `core/internal/` and target-specific
runtime artifacts belong below `targets/<triple>/`; neither leaks into public
application APIs.

## Source organization

Within `gvc`, source directories follow the compilation pipeline:

```text
source → lex → parse → module → resolve → sema → lower → ir → backend
```

`driver`, `toolchain`, `cli`, `diag`, and `support` are adjacent
subsystems with explicit responsibilities. Public C headers live under
`<component>/include/grove/...`; private headers stay beside the implementation
that owns them. No generic `internal.h` exists at repository scope.

## Documentation and generated files

Repository-level documentation lives in `docs/`; component README files exist only at component boundaries. Source directories do not carry repeated
boilerplate README files. Generated build output belongs in `build/`, runtime
cache in `.cache/`, node packaging output in `extensions/vscode-grove/dist/`,
and release archives outside the checkout. None are source-controlled.

Beam is deliberately not vendored here. It is an external project at
https://github.com/grove-lang/beam and consumes the public raw compiler boundary.

## Validation

`ci/verify/repository-contract` guards this structure: root documentation,
component README boundaries, documentation links, generated-comment removal,
canonical function return syntax, and unsupported compatibility surfaces. The
remaining checks in `ci/verify/` validate executable files, target manifests,
public API boundaries, and the vendored LLVM SDK.

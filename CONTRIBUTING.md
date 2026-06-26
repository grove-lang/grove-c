# Contributing

## Before changing code

Read [REPOSITORY.md](REPOSITORY.md) and the relevant document in
[docs/](docs/README.md). Keep each change inside the subsystem that owns the
behavior. A CLI command must not duplicate semantic analysis; an editor client
must not own compiler rules; public library modules must not expose target ABI.

## Development loop

```sh
./dependencies.sh --check
./bootstrap
./ci/run
```

Run focused contracts while iterating. For compiler behavior, add or update a
fixture under `tests/`. For protocol behavior, update the relevant contract
under `ci/lsp/`. For documentation or layout work, run:

```sh
./ci/verify/repository-contract
./ci/verify/tree-layout
```

## Change rules

- Keep source files focused; do not add catch-all implementation files.
- Add a regression for every observable compiler, formatter, runtime, or LSP
  behavior change.
- Keep public diagnostics direct and present-tense. They describe the grammar
  or rule that is valid now; they do not describe a migration from an earlier
  Grove release.
- Keep `prelude.gv` intentionally small. Public optional APIs belong in
  `toolchain/<profile>/core/std/` and are imported with `use std:...`.
- Keep `core/internal/` and target ABI code behind the backend boundary.
- Do not vendor Beam or project-build policy into this repository; use the external
  `grove-lang/beam` repository for those changes.
- Run `./ci/run` before submitting a pull request.

Operational scripts are extensionless Ruby executables except
`dependencies.sh`, which remains POSIX shell because it is responsible for
checking or installing Ruby itself. Do not add shell wrappers for Ruby tools.

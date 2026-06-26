# Testing and CI

`tests/` contains focused language fixtures. `ci/` contains non-interactive
repository contracts that build, install, package, or exercise the server.

| Area | Contract |
| --- | --- |
| Repository structure | `ci/verify/repository-contract` and `ci/verify/tree-layout` |
| Toolchain payload | `ci/verify/vendored-llvm` |
| Public ABI boundary | `ci/verify/public-api-boundary` |
| Compiler behavior | `ci/smoke/compiler` |
| Installation | `ci/install/prefix` and `ci/install/fhs-layout` |
| Language server | `ci/lsp/stdio`, `ci/lsp/completion-flow`, `ci/lsp/manifest-layout` |
| VS Code integration | `ci/extension/vscode` |

`ci/run` executes the repository suite locally. Individual contracts are kept
separate so failures identify a broken boundary directly.

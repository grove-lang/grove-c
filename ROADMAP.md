# Grove C roadmap

Grove C is the first public implementation of Grove and the reference compiler
written in C. The language surface is being stabilized; work focuses on
correctness, diagnostics, standard-library depth, code generation, tooling,
and reliable distribution.

## 1.0 beta line

- Keep the direct compiler and toolchain installation contract reliable.
- Expand regression coverage for parsing, semantic analysis, lowering, LLVM
  emission, formatting, LSP behavior, and installed-runtime discovery.
- Harden diagnostics and remove implementation leaks from public APIs.
- Complete standard-library documentation and maintain `std:` modules as normal
  Grove source rather than compiler-special behavior.
- Improve build speed, release reproducibility, and target/runtime validation.

## Non-goals for this repository

- A package manager or project build system. That responsibility belongs to
  [Beam](https://github.com/grove-lang/beam).
- Multiple bundled targets before their runtime, linker and CI contracts are
  fully defined.
- A second public syntax surface for compatibility with removed language forms.

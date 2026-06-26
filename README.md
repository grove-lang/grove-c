# Grove C

**Grove C** is the reference C implementation of the Grove programming language.
It provides the raw compiler (`gvc`), the direct compiler frontend (`grove`),
the formatter, the Language Server Protocol endpoint, the standard library,
target runtime definitions, and the Visual Studio Code extension.

> **Status:** 1.0.0 Beta. Grove C is suitable for early adopters and language
> development. The command line, runtime layout, diagnostics, editor support,
> and standard library are still evolving before the first stable release.

Grove C is a production-oriented compiler implementation written in C. This
repository is the canonical source for the compiler, its runtime contracts,
editor tooling, and official source releases.

Source repository: [github.com/grove-lang/grove-c](https://github.com/grove-lang/grove-c).

## Quick start

Grove C builds on Linux from this checkout. The source distribution contains a
pinned static LLVM SDK, so it does not select an arbitrary system LLVM.

```sh
./dependencies.sh
./bootstrap --release
GROVE_HOME="$PWD" ./build/bin/grove --version
```

The build tree uses the source runtime while developing. An installed toolchain discovers its runtime automatically. Install system-wide, or choose a user prefix:

```sh
sudo ./install
# or
./install --prefix "$HOME/.local"
```

Create and run one source file directly:

```grove
fun main() -> I32 {
    println("Hello, Grove!")
    return 0
}
```

```sh
GROVE_HOME="$PWD" ./build/bin/grove run hello.gv
```

For project-oriented builds, use [Beam](https://github.com/grove-lang/beam),
which is maintained as a separate Grove repository and invokes the stable
explicit-file `gvc` interface.

## What is in this repository

| Path | Purpose |
| --- | --- |
| `gvc/` | Raw compiler, analysis library, lowering, IR, and LLVM backend. |
| `grove/` | Direct-source command-line frontend. |
| `fmt/` | Syntax-only formatter library. |
| `server/` | Language Server Protocol implementation. |
| `toolchain/` | Core library, standard library, and toolchain profiles. |
| `targets/` | Target runtime and linker contracts. |
| `extensions/vscode-grove/` | Visual Studio Code client. |
| `examples/` | Small complete programs. |
| `tests/` | Compiler, runtime, formatter, integration, and optimization regressions. |
| `ci/` | Reproducible repository contracts. |
| `docs/` | User and maintainer documentation. |

The supported bundled target is `x86_64-unknown-linux-gnu`. See
[docs/toolchains.md](docs/toolchains.md) and
[docs/compatibility.md](docs/compatibility.md) for the runtime contract.

## Documentation

- [Build and installation](BUILDING.md)
- [Language guide](docs/language.md)
- [CLI reference](docs/cli.md)
- [Standard library](docs/library.md)
- [Editor and tooling](docs/tooling.md)
- [Repository architecture](REPOSITORY.md)
- [Release process](docs/releasing.md)
- [Roadmap](ROADMAP.md)

## Contributing and support

Read [CONTRIBUTING.md](CONTRIBUTING.md), [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md),
and [SECURITY.md](SECURITY.md) before opening an issue or pull request. General
usage questions belong in GitHub Discussions; reproducible defects belong in
GitHub Issues.

## License

Grove C is licensed under [Apache-2.0](LICENSE). See [NOTICE](NOTICE) for
copyright and attribution notices.

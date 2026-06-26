# CLI reference

`grove` is the direct source frontend and `gvc` is the lower-level compiler endpoint. Both require an explicit `.gv` source for compilation-oriented commands.

| Command | Purpose |
|---|---|
| `grove build <file.gv>` | Build one source file. |
| `grove run <file.gv>` | Build and run one source file. |
| `grove check <file.gv>` | Parse, resolve, and type-check one source file. |
| `grove fmt [path]` | Format a file or directory. |
| `grove tokens|ast|macros|ir|imports <file.gv>` | Inspect compiler stages. |
| `grove server --stdio` | Run the language server. |

Compilation commands operate on the explicit source path supplied by the caller. `CORE-MANIFEST.conf` is selected toolchain metadata.

## Package builds

Project-oriented behavior lives in the separate [Beam](https://github.com/grove-lang/beam) repository, not in `grove` or `gvc`. Build
commands in the direct tools always require an explicit source file; Beam uses
that stable compiler boundary for `Beam.toml` packages.

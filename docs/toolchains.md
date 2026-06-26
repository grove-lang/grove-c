# Toolchains

A Grove runtime is relocatable. The compiler does not construct library paths from `/usr/lib/grove` or assumptions about the current directory. It resolves a toolchain, reads its core manifest, then loads source from paths declared there.

## Runtime contract

```text
<runtime>/
├── .cache/
├── targets/
│   └── <target>/
│       ├── bin/
│       ├── crt/
│       └── lib/
└── toolchain/
    ├── DEFAULT.conf
    └── <profile>/
        └── core/
            ├── CORE-MANIFEST.conf
            ├── prelude.gv
            └── std/
```

`targets/` contains staged executable, CRT and library inputs for a target. `.cache/` is the runtime cache namespace. The compiler exposes cache inspection and cleanup; distributed and remote build caching are outside this runtime contract.

## `DEFAULT.conf`

The registry selects the normal profile:

```conf
format = "1"
default = "x86_64-unknown-linux-gnu"
```

Only selection belongs here. Paths and target data belong to the selected core manifest.

## `CORE-MANIFEST.conf`

```conf
format = "1"
name = "x86_64-unknown-linux-gnu"
version = "1.0.0 Beta"
target = "x86_64-unknown-linux-gnu"
prelude = "prelude.gv"
std = "std"
targets = "../../../targets"
cache = "../../../.cache"
```

All relative paths are evaluated from the directory containing the manifest. Required fields are validated before parsing Grove source:

| Field | Meaning |
|---|---|
| `format` | Manifest format; this toolchain uses `"1"`. |
| `name` | Profile identifier. |
| `version` | Toolchain version; normal compilation checks it against the compiler version. |
| `target` | LLVM/runtime target triple represented by the profile. |
| `prelude` | The source file loaded implicitly for ordinary modules. |
| `std` | Directory used exclusively for `use std:...`. |
| `targets` | Runtime target-bundle root. |
| `cache` | Runtime cache directory. |

The compiler validates that the manifest, prelude and `std` directory are readable. It never infers `std` by appending a path to a fixed core root.

## Resolution order

1. `--core-manifest PATH` or `GROVE_CORE_MANIFEST`.
2. `--toolchain DIR` or `GROVE_TOOLCHAIN`.
3. `GROVE_HOME`, which must contain `toolchain/DEFAULT.conf`.
4. The runtime discovered from the `gvc` executable, followed by the profile named in `DEFAULT.conf`.

`--target TRIPLE` selects an installed profile whose manifest declares that target. The choice belongs solely to the direct compiler invocation.

## Commands

```sh
gvc toolchain show
gvc toolchain doctor
gvc target list
gvc cache stats
gvc cache clean
```

The high-level `grove` frontend forwards the same command surface. `doctor` reports manifest, prelude, standard library, target-bundle and cache status without mutating library paths.

## Adding a profile

1. Copy a profile under `toolchain/<profile>/core/`.
2. Set a distinct `name` and `target` in `CORE-MANIFEST.conf`.
3. Provide its `prelude.gv` and `std/` directory.
4. Stage the matching target payload under `targets/<target>/`.
5. Update `DEFAULT.conf` only when the new profile should be selected by default.

A profile is self-contained at the manifest boundary. Do not add target-specific compiler path branches when the manifest can express the location.

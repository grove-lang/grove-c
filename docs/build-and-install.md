# Build and installation

## Requirements

Grove source builds require Linux, Ruby, CMake 3.25 or newer, GNU Make, Ninja, a C compiler, a C++17 compiler, and one static LLVM SDK under `vendor/LLVM-*`.

Run the auditable Linux dependency program first:

```sh
./dependencies.sh
```

It checks `ruby`, `cmake`, `make`, `ninja`, `cc` and `c++`. Missing requirements are offered through the detected distribution package manager only after confirmation. An unknown distribution is shown the package requirements but is never modified. Full package tables and security boundaries are in [repository scripts](scripts.md).

## Build with Make

```sh
./bootstrap
```

On an interactive terminal, `bootstrap` asks whether to use Ninja. Choosing no
uses Unix Makefiles and `build/`; choosing yes delegates to the isolated Ninja
path under `build/ninja/`. `--make`, `--ninja`, and `--generator make|ninja`
select a generator non-interactively.

```sh
./bootstrap --release
./bootstrap --build-dir out/release --release
./bootstrap --clean --build-dir out/debug
./bootstrap --no-server
```

## Build with Ninja

```sh
./build-scripts/ninja
```

The Ninja program configures CMake with the `Ninja` generator and writes to `build/ninja/` by default, so it cannot collide with `bootstrap`'s cache.

```sh
./build-scripts/ninja --release
./build-scripts/ninja --build-dir out/ninja --release
./build-scripts/ninja --clean --build-dir build/ninja
```

Both build paths use the vendored static LLVM SDK only. `GROVE_VENDOR_LLVM_ROOT` may select a compatible SDK when the checkout contains more than one. The scripts validate the SDK before CMake runs.

## Install

```sh
sudo ./install
```

The default prefix is `/usr`. For a user installation:

```sh
./install --prefix "$HOME/.local"
```

To use Ninja during the install build:

```sh
sudo ./install --generator ninja
```

The installer audits dependencies, builds Release artifacts unless instructed otherwise, installs through CMake, then runs the installed `gvc toolchain doctor`. After that validation, an interactive installer asks whether to launch the separate editor-integration chooser. Under `sudo`, that chooser is started as the original desktop user, never root. Use `--without-editor-integration` to suppress the prompt or `--with-editor-integration` to request it in a scripted flow. To install an already completed tree:

```sh
sudo ./install --skip-build --build-dir build
sudo ./install --skip-build --generator ninja --build-dir build/ninja
```

## Installed runtime layout

```text
<prefix>/bin/grove
<prefix>/bin/gvc
<prefix>/lib/grove/
├── .cache/
├── targets/
│   └── x86_64-unknown-linux-gnu/
│       ├── bin/
│       ├── crt/
│       └── lib/
└── toolchain/
    ├── DEFAULT.conf
    └── x86_64-unknown-linux-gnu/
        └── core/
            ├── CORE-MANIFEST.conf
            ├── prelude.gv
            └── std/
```

`gvc` discovers the runtime from its executable, `GROVE_HOME`, `GROVE_TOOLCHAIN`, or `GROVE_CORE_MANIFEST`. It reads the selected manifest before loading the prelude or resolving `std:`. No compiler path is tied to `/usr/lib/grove`.

Validate an installation with:

```sh
gvc toolchain doctor
grove toolchain show
grove target show
```

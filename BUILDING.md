# Building Grove C

## Prerequisites

A source build requires Ruby, CMake, GNU Make or Ninja, a C compiler, a C++17
compiler, and the static LLVM SDK stored below `vendor/LLVM-*`.

Run the dependency audit before the first build:

```sh
./dependencies.sh
```

## Configure and build

`bootstrap` selects a CMake generator and delegates the build to the matching
entry point:

```sh
./bootstrap
./bootstrap --make
./bootstrap --ninja
```

The explicit build entry points are useful for automation:

```sh
./build-scripts/make
./build-scripts/ninja
```

Default output locations:

```text
build/bin/grove
build/bin/gvc
build/ninja/bin/grove
build/ninja/bin/gvc
```

Common build options are documented by `./build-scripts/make --help` and
`./build-scripts/ninja --help`. Build directories are generator-specific; do
not reuse a configured Make directory for Ninja, or the reverse.

A build-tree binary uses the checkout runtime explicitly during development:

```sh
GROVE_HOME="$PWD" build/bin/grove toolchain doctor --no-color
GROVE_HOME="$PWD" build/bin/grove run examples/hello.gv
```

Installed binaries discover their executable-relative runtime automatically and
do not require `GROVE_HOME`.

## Installation

Install the completed toolchain with:

```sh
sudo ./install
```

The default prefix is `/usr`. For an unprivileged installation:

```sh
./install --prefix "$HOME/.local"
```

The installer validates the staged executable, manifest, core library, target
runtime, and cache before reporting success. Editor integration is installed
separately by the desktop user through `./scripts/extension-install`.

## Validation

Run the complete source-tree suite before opening a pull request or publishing a release:

```sh
./ci/run
```

For the repository contract alone:

```sh
./ci/verify/repository-contract
./ci/verify/tree-layout
```

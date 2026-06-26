# Repository scripts

Grove's repository automation has one Linux bootstrap program in POSIX shell and Ruby for the remaining executable tools. Every executable has a shebang and no Ruby filename suffix, so it is invoked directly:

```sh
./dependencies.sh
./bootstrap
./build-scripts/ninja
./install
```

| Program | Language | Responsibility |
|---|---|---|
| `dependencies.sh` | POSIX `sh` | Linux distribution detection, dependency audit and optional package installation. |
| `bootstrap` | Ruby | Interactive generator selector; defaults to Unix Makefiles when Ninja is not chosen. |
| `build-scripts/make` | Ruby | Explicit Unix Makefiles build entry point used by `bootstrap`. |
| `build-scripts/ninja` | Ruby | Explicit Ninja build entry point. |
| `build-scripts/common` | Ruby source | Shared local implementation for generator selection, command execution and LLVM SDK validation. |
| `install` | Ruby | Build selection, CMake installation and installed runtime validation. |
| `scripts/extension-install` | Ruby | Runs editor-integration installation as the desktop user after the privileged install is complete. |

## Review and safety model

The scripts are designed to be read before they are run.

- The only shell file is `dependencies.sh`, because it must execute before Ruby is available.
- `dependencies.sh` reads `/etc/os-release` as text. It never uses `source`, `.`, or `eval` on that file.
- Package names and package-manager argument lists are fixed in the script for each supported distribution family. They are not constructed from path names, command-line values or os-release values.
- Before a package manager runs, the script prints the package list and exact plan, then requires `y`/`yes` or the explicit `--yes` option.
- No repository, key, PPA, third-party source, remote script or arbitrary URL is used. The only downloads are normal packages from the configured distribution package manager after authorization.
- Unknown distributions are never modified automatically. The script prints the required packages and exits.
- Ruby programs use `system(*argv)` with argument arrays. The displayed command is shell-escaped for inspection only; a shell does not parse it.
- `--clean` protects `/`, the checkout root and the caller's home directory from deletion.
- Make and Ninja use separate default build directories, and a generator mismatch in `CMakeCache.txt` is rejected before configuration.
- Installation validates the copied toolchain by running the installed `gvc toolchain doctor`.
- Editor integrations run only after that validation, in a separate child process
  owned by the desktop user rather than by the privileged installer.
- Automatic parallelism is capped at 12 jobs to stay safe on constrained CI and
  container hosts; an explicit `--jobs COUNT` is always honored.

## `dependencies.sh`

Run this first on a new Linux machine:

```sh
./dependencies.sh
```

It checks these commands:

```text
ruby  cmake  make  ninja  cc  c++
```

`make` is required by the default Unix Makefiles path. `ninja` is required by `build-scripts/ninja`. `cc` and `c++` compile Grove's native C/C++ sources and link the vendored static LLVM archives.

### Modes

```sh
./dependencies.sh --check
./dependencies.sh --yes
```

`--check` only reports state and never writes to the system. `--yes` is the explicit noninteractive authorization to use the selected package manager. Without it, missing tools produce a `y/N` prompt; a redirected standard input is never treated as approval.

### Supported distribution families

| Family | Detection | Package manager | Requested packages |
|---|---|---|---|
| Arch | `arch`, `manjaro`, `endeavouros` | `pacman` | `ruby cmake make ninja gcc` |
| Debian | `debian`, `ubuntu`, `linuxmint`, `pop` | `apt-get` | `ruby cmake make ninja-build build-essential` |
| Fedora/RHEL | `fedora`, `rhel`, `rocky`, `almalinux`, `centos` | `dnf` | `ruby cmake make ninja-build gcc gcc-c++` |
| SUSE | `opensuse`, `sles`, `suse` | `zypper` | `ruby cmake make ninja gcc gcc-c++` |
| Alpine | `alpine` | `apk` | `ruby cmake make ninja build-base` |
| Void | `void` | `xbps-install` | `ruby cmake make ninja base-devel` |
| Gentoo | `gentoo` | `emerge` | `dev-lang/ruby dev-build/cmake dev-build/ninja sys-devel/make sys-devel/gcc` |

The Debian plan includes `apt-get update` before installation. That refreshes package metadata; it does not perform an operating-system upgrade. All other plans run only the stated package installation command.

An unrecognized distribution receives this manual requirement set and no package-manager invocation:

```text
Ruby, CMake, GNU Make, Ninja, a C compiler, and a C++17 compiler
```

For test fixtures only, `GROVE_OS_RELEASE=/path/to/os-release` changes the file used for detection. Normal users do not need this variable.

## Make build path

```sh
./bootstrap
# Interactive terminals ask: Build Grove with Ninja? [y/N]
./bootstrap --release
./bootstrap --build-dir out/release --release
./bootstrap --clean --build-dir out/debug
```

`bootstrap` delegates unchanged arguments to `build-scripts/make`, which configures CMake with `Unix Makefiles`. Its default output directory is `build/`.

## Ninja build path

```sh
./build-scripts/ninja
./build-scripts/ninja --release
./build-scripts/ninja --build-dir out/ninja --release
./build-scripts/ninja --clean --build-dir build/ninja
```

The Ninja path configures CMake with the `Ninja` generator and defaults to `build/ninja/`. This avoids generator-cache collisions with the default Make tree.

### Build options

| Option | Effect |
|---|---|
| `--build-dir DIR` | CMake build directory; relative paths are rooted at the checkout. |
| `--release` / `--debug` | Select CMake `Release` or `Debug`; Debug is the build default. |
| `--clean` | Remove the selected build directory after path safety checks. |
| `--jobs COUNT` | Set the parallel build count; this overrides the automatic 12-job ceiling. |
| `--no-server` | Skip the language-server target. |
| `--no-gvc` | Skip the LLVM-backed raw compiler target. |

Both build paths choose exactly one validated static SDK from `vendor/LLVM-*`. Set `GROVE_VENDOR_LLVM_ROOT` only if the repository intentionally contains multiple valid SDKs. System LLVM discovery is not part of this build contract.

## `install`

```sh
sudo ./install
./install --prefix "$HOME/.local"
sudo ./install --generator ninja
sudo ./install --skip-build --build-dir build/ninja --generator ninja
```

The default prefix is `/usr`, producing `/usr/bin/grove`, `/usr/bin/gvc`, and `/usr/lib/grove/`. System paths require write permission. A prefix under `~/.local` is suitable for a user installation when its parent is writable.

| Option | Effect |
|---|---|
| `--prefix DIR` | Installation prefix; default `/usr`. |
| `--build-dir DIR` | Reuse or create this CMake build directory. |
| `--generator make\|ninja` | Select the build command; Make is the default. |
| `--release` / `--debug` | Select the configuration used when building; Release is the install default. |
| `--jobs COUNT` | Forward the parallel build count. |
| `--skip-build` | Install an existing complete build directory. |
| `--skip-dependencies` | Skip the dependency audit in a controlled environment. |
| `--with-editor-integration` | Run the editor-integration chooser after the runtime passes `toolchain doctor`. |
| `--without-editor-integration` | Do not ask about an editor integration. |

At the end, the installer runs:

```sh
gvc toolchain doctor --no-color
```

That proves the installed executable resolves its manifest, prelude, explicit `std` root, target directory and cache from the runtime layout.

## `scripts/extension-install`

```sh
./scripts/extension-install
./scripts/extension-install --list
./scripts/extension-install --editor vscode
```

This executable is Ruby source without a filename suffix and uses its shebang,
just like `install` and `bootstrap`. It is an editor-backend registry, not part
of CMake installation. Every backend owns its source directory, preflight and
CLI command; the system installer has no editor-specific package or command
logic.

When `sudo ./install` reaches its final prompt and consent is given, it first
finishes CMake installation and `gvc toolchain doctor`. It then starts this
helper with `SUDO_UID`/`SUDO_GID`, the original account HOME and that user's
identity. The helper rejects uid 0 itself. This prevents the root-profile error
from `code --install-extension`, avoids writing editor files under `/root`, and
keeps an editor-integration failure separate from the already-successful Grove
installation.

The helper prints each package and editor command as an argument list before
running it. Its Visual Studio Code backend packages the checked-out extension
with the repository's `npm run package`, then asks the discovered `code` CLI to
install the resulting VSIX. The package wrapper pins VSCE and runs its transient
install with lifecycle hooks disabled: Grove produces an unsigned VSIX and does
not need VSCE's optional signing-helper postinstall binary. This avoids an
unnecessary package postinstall while leaving VSCE itself responsible for the
artifact. No command is launched through a shell or through sudo.

## Editor integrations

`scripts/extension-install` is the unprivileged editor-integration entry point.

## Validation contracts

All repository build, installation, compiler, LSP and extension package checks live under `ci/`. Build and install commands do not run tests implicitly. Use `./ci/run` for the complete local validation sequence, or invoke a focused executable such as `./ci/lsp/stdio --build-dir build/ci/ninja`.

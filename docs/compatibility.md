# Compatibility

## Supported host and target

The first public Grove C release ships and tests one toolchain profile:

```text
x86_64-unknown-linux-gnu
```

The bundled target runtime, core library, linker configuration, and CI
contracts are written for a 64-bit GNU/Linux userspace on x86-64.

## What this means

- Build and install Grove C on Linux with a C/C++17 toolchain, Ruby, CMake,
  Make or Ninja, and the vendored LLVM SDK from the release archive.
- Use `gvc toolchain doctor --no-color` after installation to verify the
  executable-relative runtime layout.
- Do not rename the installed `toolchain/x86_64-unknown-linux-gnu` profile or
  the matching target pack; the selected profile is declared by
  `toolchain/DEFAULT.conf`.

Other triples are not silently aliased to the bundled profile. A target becomes
supported only after Grove C has a runtime, linker contract, installation
layout, and CI coverage for it.

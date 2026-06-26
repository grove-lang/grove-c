# Library reference

## Implicit core

The following are made available by the selected toolchain's `prelude.gv`:

| Surface | Purpose |
|---|---|
| `Vec<T>`, `vec(...)` | Owned growable vectors and type-inferred literals. |
| `String` | Owning string operations. |
| `Option`, `Result` | Optional and fallible values. |
| `println`, `eprintln`, formatting traits | Output and formatting. |
| numeric types and operations | Primitive values, bounds and arithmetic helpers. |
| `range(...)` | Zero-based range shorthand. |

The prelude is source code selected by the active toolchain.

## Explicit standard library

Use `std:` for the optional public library:

| Module | Scope |
|---|---|
| `std:fs` | Files, directories, semantic `OpenOptions`, full byte/text reads and complete writes. |
| `std:rng` | Pseudorandom generation and target-provided entropy. |
| `std:time`, `std:date`, `std:task` | Clocks, dates and scheduling helpers. |
| `std:process`, `std:env`, `std:path` | Processes, runtime arguments and lexical paths. |
| `std:math` | Numeric helpers and constants. |
| `std:slice` | Explicit slice utilities. |
| `std:text` | Growable `StringBuilder` for incremental text. |
| `std:arena` | Explicit resettable bump arena. |
| `std:diagnostic` | Structured compiler diagnostics. |
| `std:collections` | Deterministic `StringMap<V>` for identifier tables and caches. |
| [`std:any`](stdlib/any.md) | Rust-style explicit generic type metadata: `TypeId`, names and descriptors. |
| [`std:types`](stdlib/types.md) | Type layout and category helpers built on `std:any`. |
| [`std:toml`](stdlib/toml.md) | TOML 1.0 parser, ordered document values, diagnostics, and canonical writing. |
| [`std:utf8`](stdlib/utf8.md) | Strict UTF-8 validation, decoding and scalar encoding. |
| [`std:hash`](stdlib/hash.md) | FNV-1a, CRC-32, SHA-256, hexadecimal and digest helpers. |
| [`std:json`](stdlib/json.md) | RFC 8259 parser, ordered values, diagnostics and deterministic writing. |

```grove
use std:fs
use std:rng

fun main() {
    var generator = rng:Rng:seed(42)
    println("roll={}", generator.range_i32(1, 7))
}
```

## Platform boundary

Public `core:*` and `std:*` APIs describe Grove values and policies. They do not expose syscall numbers, Linux constants, libc ABI declarations or compiler intrinsics. Files are opened through `std:fs:OpenOptions` and `open_with`.

The selected target pack provides matching modules under `core:internal:backend:*`. A backend owns ABI encoding, pathname conversion, partial I/O, EINTR retry and platform error conventions. Adding a target replaces that internal module set rather than adding target conditionals to public library code.

## Runtime internals

The selected toolchain stores implementation modules below `core/internal/`, `core/builtins/` and `core/posix/`. They are not stable application imports. In particular, `core:internal:backend:*` is intentionally target-private and is selected by the active toolchain pack.

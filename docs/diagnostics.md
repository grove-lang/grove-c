# Diagnostics and warnings

Grove diagnostics have a stable severity, a short code and a source span. Errors
stop the current compilation. Warnings describe code that compiles but is likely
to be accidental. Color is presentation only; use `--no-color` for logs and
machine-readable terminal captures.

## Warning policy

Warnings do not fail a build by default. Pass `--Werror` to `grove` or `gvc` to
treat every compiler warning as an error. This is useful in CI once a project
has intentionally addressed its warning set.

```sh
grove check --Werror
grove build --release --Werror
```

A leading underscore explicitly suppresses unused-binding warnings. It documents
that a parameter or local is intentionally ignored; it does not disable other
checks.

```grove
fun decode(_reserved: I32, input: String)-> Result<I32, String> {
    return input.parse<I32>()
}
```

## Quality warnings

| Code | Meaning | Typical fix |
|---|---|---|
| `W101` | An ordinary local binding is never read. | Remove it, use it, or rename it with a leading `_` when it is intentional. |
| `W102` | A non-`self` function parameter is never read. | Remove it, use it, or rename it with a leading `_` when it is intentional. |
| `W103` | A statement follows control flow that always returns. | Remove the statement or move it before the terminating statement. |

These checks run after name resolution and type checking. The unused-binding
checks therefore follow the resolved declaration identity instead of matching
spelling: shadowed names and imports do not produce false use counts. Runtime
modules selected from the toolchain's `core/` and `core/std/` roots are excluded
from application-quality warnings.

## Toolchain and backend diagnostics

Toolchain discovery errors report the manifest, prelude, explicit `std` root,
target bundle or cache path that failed validation. Run the following before
reporting an installation issue:

```sh
gvc toolchain doctor --no-color
gvc toolchain manifest --no-color
```

For optimized builds, Grove normalizes the manifest target once and uses that
canonical triple for both LLVM and the object-emission boundary. A valid runtime
should not print a host warning about overriding the module target triple.

## Reporting an issue

Include the Grove version, command line, `gvc toolchain doctor --no-color`
output and the smallest `.gv` source that reproduces the diagnostic. Do not
include credentials, private project files or entire build directories.

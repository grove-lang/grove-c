# Modules and the prelude

Grove has two runtime library surfaces.

- `core/` is the selected toolchain's implementation root. Its public implicit surface is defined solely by `prelude.gv`.
- `std/` is the public explicit library. Import it with `use std:...`.

```grove
use std:fs
use std:process as proc
use std:types.{I32, USize}
use super:helpers
use root:shared:config
```

`std:` is resolved through the `std` field in `CORE-MANIFEST.conf`, not through the project directory and not through a fixed installation path. A local directory cannot shadow it.

## Local import roots

`super:` and `root:` are structural import namespaces, not manifests and not
package conventions.

```grove
// `super:` begins at the directory containing this source file.
use super:helpers

// `root:` begins at the directory containing the selected main source file.
use root:shared:config
```

The main source establishes the `root:` base once; imports loaded later do not
change it. This makes `root:shared:config` stable from every nested module. In
an editor session, the language server uses the first indexed
`workspaceFolders` root (falling back to `rootUri`) for the same namespace.
No source layout such as `src/` participates in this resolution.

## Prelude

The compiler loads the manifest's `prelude` path before an ordinary module. The prelude is ordinary Grove source, not a compiler whitelist. Every `use` in it is implicit; every symbol absent from it requires an explicit import.

The prelude supplies foundational types, `String`, `Result`, `Option`, `Vec`,
`vec(...)`, formatting traits, output macros, numeric helpers and `range(...)`.
Files, processes, time, randomness, scheduling and platform APIs remain
explicit under `std:`.

## Selective imports

A module path uses `:`. A dot begins an export selector; it is never an
alternate namespace separator.

```grove
use std:fs.read_to_string
use std:fs.*
use std:fs.{read_to_string, write_string_to}
use std:process as proc
```

The selector grammar keeps module traversal and symbol selection unambiguous.

## Aliases

```grove
use std:process as proc

var command = proc:Command:new("echo")
```

## Toolchain-private modules

`core:` remains reserved for toolchain implementation and prelude assembly. Application code should use the implicit surface or the documented `std:` API instead of relying on internal `core:` paths.

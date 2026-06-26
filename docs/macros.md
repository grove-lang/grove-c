# Macros

Grove has declarative macros and compiler-recognized intrinsic macros. A macro is expanded before semantic analysis.

```grove
pub macro twice {
    ($value:expr) => {
        $value + $value
    }
}
```

The built-in formatting macros (`print`, `println`, `eprint`, `eprintln`, `panic`) are defined by core source and use the `format_args` intrinsic beneath their public surface.

`vec(...)` and `range(...)` are prelude macros. Macros do not introduce a second function call convention; their replacement must be valid Grove syntax in the location where it expands.


## Inspecting expansion

`grove macros <file.gv>` expands declarative macros, removes macro-only declarations, and prints the resulting tree before semantic analysis and code generation. `gvc macros <file.gv>` exposes the same tree through the raw, tab-delimited AST protocol for editor and tooling integrations. Neither command emits an artifact or adds a language builtin.

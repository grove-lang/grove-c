# Attributes: metadata and compiler directives

Grove has two intentionally different annotation surfaces. The names are
intentional: **metadata** describes source for people and tools; **compiler
directives** are the small, closed set of annotations that may change code
shape, ABI, lowering, or macro expansion. A directive is never implied by a
metadata name, and a library cannot accidentally create a new compiler switch.

## Metadata: `@name(...)`

`@` attaches open source metadata. Libraries may invent metadata names without
changing compiler behavior. A small standard subset participates in diagnostics
when an annotated declaration is used:

```gv
@deprecated("prefer parse")
fun discouraged_parse(text: String)-> Result<Node, Error> { ... }

@warning("allocates a temporary buffer")
fun render(value: Value)-> String { ... }

@note("only valid on Linux")
fun open_direct(path: String)-> File { ... }
```

`@deprecated` and `@warning` emit warnings at the use site. `@note` adds a
note. Other metadata remains available to tools and documentation generators
without being a hidden compiler switch.

## Compiler directives: `@[name(...)]`

`@[]` is reserved for the closed directive registry. It has two independent
forms that use the same parser and validation path:

```grove
// one directive with two arguments
@[warn(unused, unreachable)]

// two directives in one attribute group
@[abi("C"), warn(unused)]
extern {
    pub fun native_log(message: *U8) -> ()
}
```

A comma inside `(...)` always belongs to that directive. A comma at the outer
`@[...]` level separates directives. The parser does not rewrite one form into
the other.

An attribute list can decorate any supported lexical target, including a
standalone block:

```grove
@[warn(unused)]
{
    const probe: I32 = 10
}

@[warn(unused), warn(unreachable)]
{
    var ignored: I32 = 0
    return
    var dead: I32 = 1
}
```

The list itself is generic: it applies directives in source order to the target
that follows it. Each directive registry entry declares the target classes it
accepts. A directive name that is unknown or invalid for that target remains a
compiler error.

Directives define compiler
contracts, ABI boundaries, or diagnostic policy and cannot be extended by
application code. Current directives are `abi`, `link_name`, `intrinsic`,
`macro_intrinsic`, `protocol`, and `warn`:

```gv
@[abi("C")]
extern fun malloc(size: USize)-> *U8

@[intrinsic("grove.mem.memcpy")]
extern fun memcpy(dst: *U8, src: *U8, count: USize)-> *U8

@[macro_intrinsic("format_args")]
macro format_args { ... }
```

The generic early-return protocol is declared once in `core:try`:

```gv
@[protocol(
    "try",
    branch = branch,
    flow = ControlFlow,
    failure = Break,
    success = Continue,
    residual = FromResidual,
    from = from_residual,
)]
pub trait Try { ... }

pub trait FromResidual<R> { ... }
```

The compiler reads this contract to lower `expr?`. It does not recognize the
names `Result`, `Option`, `Ok`, `Err`, `Some`, or `None`; those are ordinary
core-library types and variants. Implementations do not need compiler
attributes:

```gv
impl<T, E> Try for Result<T, E> {
    type Output = T
    type Residual = ResultResidual<E>

    fun branch(self)-> ControlFlow<ResultResidual<E>, T> { ... }
}
```

`protocol("try", ...)` is the only directive involved in postfix `?`. It
requires one `try` trait with the named `branch`, `flow`,
`failure`, `success`, `residual`, and `from` roles. That single directive is
the whole compiler-specific surface for `?`; `FromResidual` itself remains an
ordinary public trait.


## Diagnostic policy

`@[warn(...)]` configures compiler quality diagnostics for the declaration,
statement, or block it annotates. The policy is lexical and inherited by nested
scopes. On an extern block, it is inherited by every declaration in the block.
Categories may be listed together, across repeated `@[warn(...)]` directives,
or in a compiler-directive group.

```grove
@[abi("C"), warn(unused)]
extern {
    pub fun native_log(message: *U8) -> ()
}
```

Supported categories: `unused`, `unreachable`, `deprecated`, `annotated`, and
`all`. `unused` suppresses both unused-local and unused-parameter diagnostics
within that scope.

# Language guide

## Bindings

`var` creates a mutable binding. `const` creates a compile-time immutable binding.

```grove
var total = 0
const tax = 12
```

## Functions and data

```grove
struct Counter {
    pub value: I32,

    pub fun new(value: I32)-> Counter {
        return Counter { value: value }
    }

    pub fun increment(&self) {
        self.value += 1
    }
}
```

`struct` owns behavior. `data` is a field-only aggregate. `type` defines a union or signature family. `pub` exposes a declaration from its module.

## Errors, optional values and `?`

`Result<T, E>` represents success or failure; `Option<T>` represents presence or absence.

```grove
match divide(10, 2) {
    Result:Ok(value) => println("{}", value),
    Result:Err(error) => eprintln("{}", error),
}
```

Postfix `?` branches through the public `Try` protocol. It is not coupled to a
particular enum or variant spelling. An expression `value?` yields the
protocol's `Output`; when the value branches with a `Residual`, the current
function returns through the `FromResidual<Residual>` trait named by the
single `@[protocol("try", ...)]` directive on `Try`.

```grove
fun read_count(path: String)-> Result<I64, Error> {
    var text = fs:read_to_string(path)?
    return text:parse_i64()?
}
```

The core library implements the protocol for `Result` and `Option`. A library
can define another carrier by implementing `Try` and `FromResidual`. The
compiler contract is declared once by `core:try`; implementations stay ordinary
`impl` blocks. The compiler does not recognize `Ok`, `Err`, `Some`, `None`,
`Result`, or `Option` specially. See [attributes](attributes.md) for the
metadata/directive boundary. The standard library uses `?` in its fallible
filesystem, path, arena, text-builder and collection flows where propagation
needs no cleanup; explicit `match` remains where recovery or resource cleanup
is required.

## Traits

Traits describe statically resolved behavior.

```grove
trait Magnitude {
    fun magnitude(self)-> I32
}

pub impl Magnitude for Point {
    fun magnitude(self)-> I32 {
        return self.x + self.y
    }
}
```

There is no dynamic trait object or vtable in the language model.

## Generics

```grove
fun maximum<T: Number>(left: T, right: T)-> T {
    if left > right { return left }
    return right
}
```

## Pointers

`*T` is a raw pointer and `as` performs an explicit cast. Raw allocation and syscalls are exposed by explicit core modules; use them only when you own the relevant safety invariants.

See [control flow](control-flow.md), [macros](macros.md), and [types](types.md) for focused reference material.

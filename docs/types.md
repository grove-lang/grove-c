# Types

Grove has signed integers (`I8` through `I64`), unsigned integers (`U8` through `U64`), pointer-sized integers (`ISize`, `USize`), floating point values (`F32`, `F64`), `Bool`, `Bytes`, strings, raw pointers, arrays, tuples, structs, data aggregates, enum-like data variants, `Option`, `Result` and `()`.

Use `as` for explicit conversion:

```grove
var index = 12 as USize
```

Generic bounds include `Number`, `SignedInteger`, `UnsignedInteger`, `Integer`, `Float`, `Bytes` and `Pointer`.

Arrays use a fixed length. For owning growable storage, use `Vec<T>` and `vec(...)`; see [collections](collections.md).

## Type metadata

Use [`std:any`](stdlib/any.md) and [`std:types`](stdlib/types.md) for generic type metadata and target layout. Grove has no `typeof`, the removed hash-prefixed type queries expression syntax.

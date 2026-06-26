# `std:any`

`std:any` exposes metadata for a concrete generic type without a `typeof`
expression. Like Rust, the type is written explicitly as a generic argument.
The API is monomorphized with the surrounding code; it has no runtime registry,
allocation or source-file scan.

```grove
use std:any

fun same<T, U>()-> Bool {
    return any:TypeId:of<T>().equals(any:type_id<U>())
}

fun show<T>()-> () {
    var info = any:type_of<T>()
    println("{}: {} bytes", info.name(), info.size())
}
```

- `any:TypeId:of<T>()` and `any:type_id<T>()` return an opaque equality token.
- `any:type_name<T>()` returns a canonical qualified name.
- `any:type_of<T>()` returns `Type`, whose `id()`, `name()` and `size()` values
  describe the same concrete type.

`TypeId` is intended for equality during a compatible Grove build. Do not save
it as a durable external identifier; compiler and source changes may change it.

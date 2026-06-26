# Collections

## `Vec<T>` and `vec(...)`

`vec(...)` is the literal constructor for an owning growable vector. The element type is inferred from its values.

```grove
var numbers = vec(100, 200, 300) // Vec<I32>
numbers.push(400).unwrap()
```

There is no `Vec:from(...)` constructor. Empty vectors need an expected type:

```grove
var values: Vec<I32> = vec()
```

`vec(...)` expands to public `Vec` operations. It is not a compiler-only container path. `Vec` keeps contiguous storage, grows geometrically for ordinary pushes, and exposes `len`, `capacity`, `reserve`, `push`, `pop`, `get`, `at`, `set`, `insert`, `remove`, `reverse`, `clear`, `truncate` and `free`.

Use `get` when absence is normal and `at` only when the index is known valid.

```grove
match numbers.get(2) {
    Option:Some(value) => println("{}", value),
    Option:None() => eprintln("missing"),
}
```

## Slices and arrays

Use a fixed array when the length is part of the value’s shape. Use `Vec<T>` for owned, growable storage. Slice APIs live in `core:slice` and remain explicit.

# `std:types`

`std:types` provides layout and category helpers built entirely on
`std:any` metadata. They are ordinary generic functions; the former
hash-prefixed type queries and a `typeof` expression do not exist.

```grove
use std:types

fun reserve<T>(count: USize)-> USize {
    return count * types:size_of<T>()
}

fun parse_number<T: Number>(text: String)-> Result<T, String> {
    if types:is_float<T>() {
        return Result:Ok(text.parse_f64()? as T)
    }
    return Result:Ok(text.parse_i64()? as T)
}
```

`size_of<T>()` returns the target layout size in bytes for the fully resolved
concrete type. `is_float<T>()` compares `TypeId` values for Grove’s supported
floating types, so the category policy is visible in standard-library source.

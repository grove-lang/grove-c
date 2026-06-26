# `std:json`

`std:json` is a strict RFC 8259 data parser and deterministic writer. It is a
library only: it has no compiler, LSP, Beam, package or workspace policy.

```grove
use std:json

fun package_name(text: String)-> Result<String, json:JsonError> {
    var root = json:parse(text)?
    var object = json:as_object(root).unwrap()
    match object.get(str("name")) {
        Option:Some(value) => {
            match json:as_string(value) {
                Option:Some(name) => { return Result:Ok(name) }
                Option:None() => {}
            }
        }
        Option:None() => {}
    }
    return Result:Err(json:JsonError {
        kind: json:JsonErrorKind:UnexpectedToken(),
        message: str("missing string name"),
        offset: 0, line: 0, column: 0,
    })
}
```

## Data model

`JsonValue` represents `null`, booleans, `I64` integers, finite `F64` floats,
strings, arrays and objects. `JsonArray` keeps values in source order.
`JsonObject` keeps members in insertion order and rejects duplicate keys, so a
configuration never has parser-dependent duplicate-key behavior.

Use `value_kind`, `as_bool`, `as_integer`, `as_float`, `as_string`, `as_array`
and `as_object` for non-throwing inspection. `JsonObject:get`, `insert` and
`set` provide ordered lookup and mutation.

## Parsing and writing

- `parse(String)`, `parse_bytes([]U8)` and `parse_file(String)` read JSON.
- `stringify(JsonValue)` emits compact JSON.
- `pretty(JsonValue)` emits two-space-indented JSON plus a trailing newline.
- `stringify_with(JsonValue, JsonWriteOptions)` controls formatting.
- `write_file(String, JsonValue)` writes the pretty representation through
  `std:fs`.

The parser validates UTF-8, rejects unescaped controls, validates `\u` escapes
including surrogate pairs, rejects non-finite numbers and reports byte offset,
line and column in `JsonError`. The writer validates user-provided strings as
UTF-8 and never emits `NaN` or infinity.

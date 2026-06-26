# `std:toml`

`std:toml` is an ordinary data library for TOML 1.0 documents. It has no
compiler, workspace, or Beam policy. A future build tool can choose its own
schema while sharing the same parser and deterministic writer.

```grove
use std:toml

fun read_config(text: String)-> Result<String, toml:TomlError> {
    var document = toml:parse(text)?
    match document.get_dotted(String:from("build.name"))? {
        Option:Some(value) => {
            match toml:as_string(value) {
                Option:Some(name) => { return Result:Ok(name) }
                Option:None() => { return Result:Err(toml:TomlError {
                    kind: toml:TomlErrorKind:UnexpectedToken(),
                    message: String:from("build.name must be a string"),
                    offset: 0, line: 0, column: 0,
                }) }
            }
        }
        Option:None() => { return Result:Err(toml:TomlError {
            kind: toml:TomlErrorKind:UnexpectedToken(),
            message: String:from("missing build.name"),
            offset: 0, line: 0, column: 0,
        }) }
    }
}
```

## Data model

`TomlDocument` stores ordered `TomlNode` entries. A node is a key/value pair,
a table header, or an array-table header; key/value nodes carry their table
scope. This preserves source order and allows repeated array-table headers
without pretending TOML is a flat string map.

Values are represented by `TomlValue`: strings, signed integers, floats,
booleans, offset/local date-times, local dates, local times, arrays, and inline
tables. `value_kind`, `as_string`, `as_integer`, `as_float`, `as_boolean`,
`as_array`, and `as_inline_table` provide non-throwing inspection.

## Parse and write API

- `parse(String)` and `parse_bytes([]U8)` parse memory.
- `parse_file(String)` and `write_file(String, TomlDocument)` use `std:fs`.
- `key_from_dotted(String)` parses quoted and bare dotted keys.
- `stringify(TomlDocument)` produces canonical TOML text.
- `TomlArray:push`, `TomlInlineTable:insert`, and `TomlDocument:push` build
  documents with the existing `Vec`, `String`, `Result`, and `Option` APIs.

Errors are `TomlError` values with kind, byte offset, line, and column. File
errors are normalized as `TomlErrorKind:Io()`.

## Supported syntax

The parser handles comments and whitespace, bare/quoted/dotted keys, basic and
literal strings (including multiline forms), escapes and Unicode escapes,
arrays, inline tables, ordinary tables, array tables, decimal/binary/octal/hex
integers, floating-point exponents and `inf`/`nan`, plus local date/time and
RFC 3339-style offset date-time values.

Comments and original formatting are intentionally not retained: this is a
data parser and canonical writer, not a lossless source editor.

# `std:utf8`

`std:utf8` provides strict byte-level UTF-8 validation and Unicode scalar
encoding for data formats. It deliberately does not change Grove's `String`
representation: a `String` remains a byte string, and callers choose when a
format requires valid UTF-8.

`validate([]U8)` checks a full sequence. `decode_at([]U8, USize)` returns a
`Utf8Scalar` containing the scalar value and encoded width. `is_scalar(U32)`
rejects surrogate values and code points above U+10FFFF. `append_scalar` and
`encode` emit canonical UTF-8 or return `Utf8Error`.

`std:json` uses this module for RFC 8259 Unicode rules; other parsers can use
it without depending on JSON.

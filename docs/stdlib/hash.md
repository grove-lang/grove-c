# `std:hash`

`std:hash` provides deterministic byte hashing, checksums and SHA-256 without
compiler intrinsics, foreign calls or host-library bindings. Every algorithm is
ordinary Grove code and can be used by tools such as Beam without rebuilding
module resolution or byte encoders.

```grove
use std:hash

fun fingerprint(text: String)-> Result<String, hash:HashError> {
    var digest = hash:sha256_string(text)?
    return digest.hex()
}
```

## Algorithms

- `Fnv1a64` / `fnv1a64` are fast deterministic non-cryptographic hashes for
  table placement and stable local cache keys.
- `Crc32` / `crc32` implement IEEE CRC-32 for accidental-corruption checks.
- `Sha256` / `sha256` implement streaming SHA-256 from FIPS 180-4. `update`
  accepts arbitrarily chunked input; `finish` performs padding exactly once and
  returns `Sha256Digest`.

`sha256_file` hashes file bytes through `std:fs`; it does not depend on a shell
or external checksum program.

## Binary helpers

`hex_encode` emits lower-case hexadecimal, while `hex_decode` accepts either
case and rejects odd-length or malformed input. `constant_time_equals` compares
equal-length byte sequences without an early per-byte exit. `Sha256Digest:hex`
and `Sha256Digest:equals` provide the same operations for a digest.

CRC-32 and FNV-1a are not security primitives. Use SHA-256 for integrity and
use a protocol designed for authentication when an attacker can choose input.

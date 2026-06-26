# Control flow

## Conditions

```grove
if score >= 100 {
    println("complete")
} else {
    println("keep going")
}
```

`and`, `or`, and `not` are the canonical logical operators.

## Ranges and loops

Grove loops over ranges. Values are not generally iterable.

```grove
for index in 0..10 {
    println("{}", index)
}

for index in 0..=10 {
    println("{}", index)
}
```

`range(end)` is supplied by the prelude and expands to `0..end`.

## Match

```grove
match result {
    Result:Ok(value) => println("{}", value),
    Result:Err(error) => eprintln("{}", error),
}
```

## Generic type queries

Type metadata is available through ordinary standard-library calls.

```grove
use std:types

if types:is_float<F64>() {
    println("float")
} else {
    println("not a float")
}
```

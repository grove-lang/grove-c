# Tests

`tests/` contains source fixtures executed through the public compiler path.

- `core/` covers language and standard-library behavior.
- `fmt/` contains formatter input/output fixtures.
- `integration/` exercises multi-module, filesystem, process, collection and
  runtime behavior through complete Grove programs.
- `optimizations/` protects code-generation and optimization contracts.
- `warnings/` covers diagnostic quality rules.

Keep a fixture small enough to identify one observable behavior. Protocol and
installation checks belong in `ci/`, not here.

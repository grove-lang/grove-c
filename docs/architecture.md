# Architecture

Grove separates the compiler, direct frontend, formatter, language server,
runtime, and editor integration by responsibility. The public executables are
small boundaries over dedicated subsystems; no component reimplements the work
of another component.

```text
source → lex → parse → module → resolve → sema → lower → IR → backend → link
```

- [Compiler pipeline](architecture/compiler.md)
- [Direct frontend](architecture/driver.md)
- [Language server](architecture/language-server.md)
- [Runtime and targets](architecture/runtime.md)
- [Testing and CI](architecture/testing.md)

The repository tree and source ownership rules are described in
[REPOSITORY.md](../REPOSITORY.md).

# Compiler dependency files

`gvc compile` and `gvc check` accept:

```text
--depfile <path>
```

After the compiler has successfully resolved the complete module graph, it
atomically writes the selected path in `gvc-depfile-v1` format. Each `path`
record is a canonical source path encoded as lowercase hexadecimal bytes. This
makes the record binary-safe and prevents whitespace, `:`, or newline in a
POSIX pathname from changing the grammar.

The graph contains the entry source and every source actually loaded by the
compiler, including transitive imports and the selected prelude/core/std files.
No dependency file is published when module resolution fails.

Build tools should treat the file as compiler-owned data. In particular, they
must not infer dependencies by recursively searching a workspace.

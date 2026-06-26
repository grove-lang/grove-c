# gvc

`gvc` is the raw Grove compiler. It owns the compilation pipeline from source
text through target emission and linking. Its public C interfaces are under
`include/grove/`; its implementation is grouped by pipeline stage under `src/`.

The analysis library is intentionally separate from the LLVM-backed executable
so the formatter, direct frontend, and language server can reuse parsing,
resolution, and semantic state without linking a second compiler frontend.

Read [the compiler architecture](../docs/architecture/compiler.md) before
changing a pipeline stage.

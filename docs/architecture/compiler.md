# Compiler pipeline

`gvc` owns the language implementation. A compilation session owns source
buffers, diagnostics, arenas, semantic tables, and module state; AST nodes and
resolved symbols borrow from that session.

| Stage | Directory | Responsibility |
| --- | --- | --- |
| Source | `gvc/src/source/` | buffers, spans, locations, and line maps |
| Lexing | `gvc/src/lex/` | token stream and lexical diagnostics |
| Parsing | `gvc/src/parse/` | AST construction and recovery |
| Modules | `gvc/src/module/` | imports, prelude injection, and graph loading |
| Resolution | `gvc/src/resolve/` | scopes and symbols |
| Semantics | `gvc/src/sema/` | types, calls, traits, and diagnostics |
| Lowering | `gvc/src/lower/` | desugaring, constant folding, and IR preparation |
| IR | `gvc/src/ir/` | Grove IR construction, validation, and dumps |
| Backend | `gvc/src/backend/llvm/` | LLVM emission, optimization, assembly, and link |

`driver`, `project`, `toolchain`, `cli`, `diag`, `support`, and `test` support
those stages without absorbing their responsibilities. A source diagnostic is
the failure channel between stages; source errors do not become process aborts.

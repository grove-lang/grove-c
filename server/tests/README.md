# Server-focused tests

`workspace_lazy_index.c` asserts the workspace indexing boundary without requiring
LLVM: the editor root is a module anchor, while completion enumerates exactly one
requested module directory. It must not recursively ingest unrelated trees or
create documents merely while listing modules.

Run it from the repository root:

```sh
cc -std=c11 -D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L \
  -Iserver/include -Iserver/src -Igvc/include -Ifmt/include \
  server/tests/workspace_lazy_index.c server/src/workspace/document.c \
  -o /tmp/grove-workspace-lazy-index && /tmp/grove-workspace-lazy-index
```

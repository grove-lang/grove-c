# Language server

`server` speaks JSON-RPC over standard input and output. Standard output is
protocol-only. Workspace documents are retained as snapshots, indexed from
source, and analyzed tolerantly so incomplete editor buffers can still provide
completion, hover, navigation, formatting, and diagnostics.

```text
JSON-RPC frame → protocol → document snapshot → workspace index
  → compiler-derived analysis → LSP response or notification
```

The server indexes the selected prelude and standard library from the same
manifest contract used by the compiler. It does not maintain independent lists
of library APIs, directives, or primitive types.

## Workspace import root

The language server selects its module root from the editor's first
`workspaceFolders` entry, with `rootUri` used only when the client supplies no
workspace folder. That directory is the `root:` import anchor, rather than a
filesystem crawl target. User source enters the LSP index through open document
snapshots and exact `use` edges; `use root:pkg:config` loads precisely
`<workspace>/pkg/config.gv`. `super:` continues to resolve from the document
that contains the import.

Completion lists only the requested namespace directory. It never recursively
walks the workspace, follows a directory symlink, or applies a name-based
exclusion policy. The completion response itself has a fixed protocol budget,
so unrelated trees cannot turn an editor request into unbounded work. This
mirrors the direct compiler, whose `root:` namespace is the directory of its
selected main file; no manifest discovery or implicit `src/` convention is
involved.

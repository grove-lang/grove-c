# server

`server` implements the Grove Language Server Protocol endpoint. It owns
JSON-RPC framing, document snapshots, source-graph indexing, tolerant type flow,
and editor-facing diagnostics and navigation. It derives language and library
information from compiler and source indexes rather than maintaining a parallel
symbol catalogue.

Read [the language-server architecture](../docs/architecture/language-server.md)
before changing protocol or workspace behavior.


User workspace roots are module anchors, not recursive scan targets. The server
loads Grove source through open buffers and exact imports; completion enumerates
one requested module directory at a time.

# Tooling

## Formatter

`grove fmt` uses the formatter library in `fmt/`. The formatter tokenizes and
lays out syntax without resolver, semantic or LLVM state, so an editor can format
incomplete source without compiling it. It keeps module paths, export selectors,
generic arguments, postfix `?`, ternaries and control-flow blocks structurally
distinct, and its output is idempotent: formatting already formatted source does
not introduce another diff.

## Language server

```sh
grove server --stdio
```

The server provides diagnostics, completion, hover, definition, references,
rename, semantic tokens, document symbols, folding and formatting. It resolves
the same `CORE-MANIFEST.conf` as the compiler and indexes both the implicit
core and explicit `std` roots.

The stdio endpoint is protocol-only on stdout. Diagnostics or server logs are
sent as JSON-RPC notifications on stdout; implementation errors and optional
trace output use stderr or the editor output channel. Do not wrap the command
in a shell script that prints text to stdout.

### Installed runtime discovery

An installed `grove` binary lives in `<prefix>/bin`, while its runtime lives in
`<prefix>/lib/grove`. `grove server --stdio` discovers that runtime before it
starts the in-process server and supplies it to the analysis facade. That means
an editor started after a normal installation does not need `GROVE_HOME`.

For custom toolchains, the resolver precedence is:

1. `GROVE_CORE_MANIFEST` — exact `CORE-MANIFEST.conf`;
2. `GROVE_HOME` — runtime root containing `toolchain/DEFAULT.conf`;
3. executable-relative discovery.

## VS Code

The extension lives in `extensions/vscode-grove/`.

```sh
cd extensions/vscode-grove
npm run check
npm run package
code --install-extension grove-1.0.0-beta.0.vsix --force
```

Editor tooling is packaged and installed through its own directory; Grove
runtime installation does not mutate editor configuration.

### Runtime settings

The extension launches `grove server --stdio` and accepts these settings:

| Setting | Accepted value | Result |
| --- | --- | --- |
| `grove.server.path` | `grove` or executable path | Server command to start. |
| `grove.toolchain.manifestPath` | `.../CORE-MANIFEST.conf` | Exports `GROVE_CORE_MANIFEST`; highest configuration priority. |
| `grove.toolchain.runtimePath` | runtime root containing `toolchain/DEFAULT.conf` | Exports `GROVE_HOME`. |

An invalid optional path is shown in **Grove Language Server** output and is
ignored. It never replaces executable-relative discovery with an invalid
`GROVE_HOME`; that behavior prevents a stale workspace setting from disabling
diagnostics or goto-definition.

After changing a toolchain setting, run **Grove: Restart Language Server**. The
output channel logs the exact command and accepted runtime/manifest source.

## Validation

The real protocol contract is under `ci/lsp/stdio`. It initializes the server,
opens a valid document, checks a definition request, changes the document to an
unresolved call and requires a diagnostic. `ci/install/prefix` repeats that
contract against an installed runtime with no `GROVE_HOME` set.

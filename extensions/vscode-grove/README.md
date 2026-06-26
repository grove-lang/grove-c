# Grove for Visual Studio Code

The extension starts `grove server --stdio`, synchronizes open documents, and
registers Grove editor providers. The server remains the source of diagnostics,
completion, navigation, and formatting behavior.

## Development

```sh
npm run build
npm run check
npm run package
```

## Runtime settings

```json
{
  "grove.server.path": "grove",
  "grove.toolchain.runtimePath": "/usr/lib/grove",
  "grove.toolchain.manifestPath": ""
}
```

`grove.toolchain.manifestPath` selects one `CORE-MANIFEST.conf`.
`grove.toolchain.runtimePath` selects a runtime root containing
`toolchain/DEFAULT.conf`. The extension follows that registry to the selected
`toolchain/<profile>/core/CORE-MANIFEST.conf`; it never embeds an architecture
or legacy profile directory. When neither is set, the executable performs normal
runtime discovery.

Install a packaged extension through the unprivileged helper:

```sh
./scripts/extension-install
```

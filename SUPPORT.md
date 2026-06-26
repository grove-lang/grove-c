# Support

## Where to ask

- **Usage and design questions:** GitHub Discussions for
  `grove-lang/grove-c`.
- **Reproducible defects:** GitHub Issues, using the bug report template.
- **Security issues:** follow [SECURITY.md](SECURITY.md); do not publish a
  working exploit in a public issue.
- **Beam/project builds:** use [grove-lang/beam](https://github.com/grove-lang/beam).

## Useful diagnostics

When reporting a compiler, runtime, formatter, or editor issue, include:

```sh
grove --version
gvc --version
gvc toolchain doctor --no-color
```

Also include the smallest source reproducer, the exact command, full stdout and
stderr, host distribution, CPU architecture, and whether the installation was
built from a release archive or a Git checkout.

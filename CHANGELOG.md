# Changelog

All notable changes to Grove C are documented in this file. The project follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and uses semantic
versioning for public release tags.

## [Unreleased]

- Development toward the first stable Grove C release.

## [1.0.0-beta] - 2026-06-26

### Added

- The public C implementation of the Grove compiler (`gvc`) and direct
  frontend (`grove`).
- LLVM-backed code generation for `x86_64-unknown-linux-gnu`.
- Formatter, language server, Visual Studio Code extension, standard library,
  explicit toolchain profiles, target runtime, and source build/install flow.
- Public source-build documentation, reproducible CI contracts, and GitHub
  community files.

### Notes

- This is a beta release. The language surface is intentionally being frozen,
  while compiler quality, diagnostics, runtime behavior, standard library, and
  tooling continue to mature.
- Project builds belong to the separate [Beam](https://github.com/grove-lang/beam)
  repository; Grove C keeps the direct compiler interface.

[Unreleased]: https://github.com/grove-lang/grove-c/compare/v1.0.0-beta...HEAD
[1.0.0-beta]: https://github.com/grove-lang/grove-c/releases/tag/v1.0.0-beta

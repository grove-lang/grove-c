# Security policy

## Supported versions

Security fixes are evaluated for the current `main` branch and the newest
published Grove C beta release. Older archives may receive guidance, but are
not guaranteed to receive patches.

## Reporting a vulnerability

Do **not** open a public issue for a suspected vulnerability. Use GitHub's
private security-advisory flow for `grove-lang/grove-c` and include:

- the affected Grove C revision or release archive;
- host distribution and target triple;
- a minimal reproducer and exact command;
- observed impact and any mitigation already attempted; and
- whether the issue requires a malicious source file, toolchain layout, LSP
  message, extension input, or installed runtime artifact.

Maintainers will acknowledge the report, assess scope, and coordinate a fix or
public advisory. Please do not publish an exploit before that assessment.

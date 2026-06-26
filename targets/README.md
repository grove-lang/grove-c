# Target artifacts

A target pack stages target-specific files below `targets/<triple>/`.
`CORE-MANIFEST.conf` supplies the targets root; the frontend does not invent a
path from the executable prefix.

```text
targets/<triple>/
├── bin/    target-local compiler executables, when staged
├── crt/    startup and runtime objects
└── lib/    target-local libraries and linker inputs
```

The target pack owns assembler, linker, entry, runtime, and default library
contracts. Public library modules remain target-neutral.

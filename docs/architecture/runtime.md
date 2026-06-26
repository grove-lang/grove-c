# Runtime and targets

A toolchain profile owns `core/`, `std/`, `prelude.gv`, and
`CORE-MANIFEST.conf`. The prelude is the only implicit library surface.
`core/std/` contains optional public modules imported with `use std:...`.

Target-private ABI work stays below `core/internal/` and the selected target
pack. The target pack declares startup objects, libraries, assembler, linker,
and target ABI inputs. Public library modules describe Grove values and policies
without exposing host syscall or foreign ABI details.

The compiler resolves runtime paths through the selected manifest rather than a
hard-coded installation prefix.
